#include "serialchannel.h"
#include "core/language.h"
#include "frameparser.h"
#include <QDateTime>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QFile>
#include <QList>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace ms {
namespace {
#ifdef Q_OS_WIN
bool dsrSettingsMatch(const DCB &dcb, bool enabled) {
    if (dcb.fDsrSensitivity || bool(dcb.fOutxDsrFlow) != enabled) return false;
    if (!enabled) return dcb.fDtrControl != DTR_CONTROL_HANDSHAKE;
    return dcb.fDtrControl == DTR_CONTROL_HANDSHAKE && !dcb.fOutxCtsFlow
        && dcb.fRtsControl != RTS_CONTROL_HANDSHAKE && !dcb.fInX && !dcb.fOutX;
}

QString applyDsrSettings(HANDLE handle, bool enabled) {
    const auto driverError = [](const char *chineseOperation, const char *englishOperation) {
        const DWORD code = GetLastError();
        return ms::localized("%1串口 DTR/DSR 配置失败（Windows 错误 %2）", "Could not %1 the DTR/DSR settings (Windows error %2).")
            .arg(ms::localized(chineseOperation, englishOperation)).arg(code);
    };
    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(handle, &dcb)) return driverError("读取", "read");
    if (dsrSettingsMatch(dcb, enabled)) return {};

    // DSR gates transmission. DSR sensitivity would discard incoming bytes.
    dcb.fOutxDsrFlow = enabled;
    dcb.fDsrSensitivity = FALSE;
    if (enabled) {
        dcb.fDtrControl = DTR_CONTROL_HANDSHAKE;
        dcb.fOutxCtsFlow = FALSE;
        dcb.fRtsControl = RTS_CONTROL_DISABLE;
        dcb.fInX = dcb.fOutX = FALSE;
    } else if (dcb.fDtrControl == DTR_CONTROL_HANDSHAKE) {
        dcb.fDtrControl = DTR_CONTROL_DISABLE;
    }
    if (!SetCommState(handle, &dcb)) return driverError("写入", "write");
    if (!GetCommState(handle, &dcb)) return driverError("验证", "verify");
    if (!dsrSettingsMatch(dcb, enabled)) return ms::localized("串口驱动未采用所选的 DTR/DSR 流控配置。", "The serial driver did not apply the selected DTR/DSR settings.");
    return {};
}
#endif

// Baud rate, character framing and flow control. Before open they are stored
// for the open call; on an open port the driver applies them immediately.
QString applyLineSettings(QSerialPort &port, const SerialConfig &c) {
    QSerialPort::FlowControl qtFlow;
    switch (c.flowControl) {
    case FlowControl::None: qtFlow = QSerialPort::NoFlowControl; break;
    case FlowControl::RtsCts: qtFlow = QSerialPort::HardwareControl; break;
    case FlowControl::XonXoff: qtFlow = QSerialPort::SoftwareControl; break;
    case FlowControl::DtrDsr:
#ifdef Q_OS_WIN
        qtFlow = QSerialPort::NoFlowControl;  // The native handshake is applied separately.
        break;
#else
        return ms::localized("DTR/DSR 硬件流控仅支持 Windows。", "DTR/DSR hardware flow control is available only on Windows.");
#endif
    default: return ms::localized("未知的串口流控模式。", "Unknown serial flow control mode.");
    }
    if (!port.setBaudRate(c.baudRate) || !port.setDataBits(c.dataBits)
        || !port.setParity(c.parity) || !port.setStopBits(c.stopBits)
        || !port.setFlowControl(qtFlow)) {
        const QString reason = port.errorString();
        return reason.isEmpty() ? ms::localized("无法应用串口参数。", "Could not apply the serial settings.") : reason;
    }
#ifdef Q_OS_WIN
    // Qt configures RTS/CTS and XON/XOFF but can inherit old DSR flags from the driver.
    if (port.isOpen()) return applyDsrSettings(port.handle(), c.flowControl == FlowControl::DtrDsr);
#endif
    return {};
}

QString openPort(QSerialPort &port, const SerialConfig &c) {
#ifdef Q_OS_WIN
    // Qt prefixes COM numbers itself, but a named virtual port also needs the device namespace.
    QString device = c.portName;
    if (!device.isEmpty() && !device.contains(QLatin1Char('\\')) && !device.contains(QLatin1Char('/')))
        device.prepend(QStringLiteral(R"(\\.\)"));
    port.setPortName(device);
#else
    port.setPortName(c.portName);
#endif
    const QString settingsError = applyLineSettings(port, c);
    if (!settingsError.isEmpty()) return settingsError;
    if (!port.open(QIODevice::ReadWrite)) {
        const QString reason = port.errorString();
        return reason.isEmpty() ? ms::localized("无法打开串口或应用串口参数。", "Could not open the port or apply the serial settings.") : reason;
    }
#ifdef Q_OS_WIN
    const QString error = applyDsrSettings(port.handle(), c.flowControl == FlowControl::DtrDsr);
    if (!error.isEmpty()) {
        port.close();
        return error;
    }
#endif
    return {};
}

// Worker threads whose SerialChannel is gone but which are still closing.
QMutex retiredMutex;
QList<QThread *> retiredThreads;
}

class SerialWorker : public QObject {
    Q_OBJECT
public:
    using Factory = std::function<QSerialPort *(QObject *)>;
    using Opener = std::function<QString(QSerialPort &, const SerialConfig &)>;
    SerialWorker(Factory factory, Opener opener, Opener configurer, std::shared_ptr<std::atomic<quint64>> closeRequests)
        : factory_(std::move(factory)), opener_(std::move(opener)), configurer_(std::move(configurer)),
          closeRequests_(std::move(closeRequests)) {}
    void initialize() {
        port_ = factory_ ? factory_(this) : new QSerialPort(this);
        port_->setReadBufferSize(1024 * 1024);
        timer_ = new QTimer(this);
        record_ = new QFile(this);
        timer_->setInterval(40);
        connect(timer_, &QTimer::timeout, this, [this] { flushPendingFrame(false); flush(); flushRecording(); });
        connect(port_, &QSerialPort::readyRead, this, &SerialWorker::read);
        connect(port_, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError error) {
            if (error == QSerialPort::NoError || suppressErrors_ || closing_ || fatalPending_ || fatalReported_) return;
            const QString reason = port_->errorString();
            if (writing_) {
                if (writeError_.isEmpty()) { writeError_ = reason; writeErrorCode_ = error; }
                return;
            }
            if (connected_ && isFatal(error)) scheduleFatal(reason);
            else emit errorOccurred(reason, ErrorKind::Port, generation_);
        });
        timer_->start();
    }
    void open(const SerialConfig &c, quint64 generation) {
        fatalPending_ = false;
        fatalReported_ = false;
        const bool wasConnected = connected_;
        if (wasConnected || port_->isOpen()) closeInternal(true, generation);
        generation_ = generation;
        // Do not mix a still-pending batch from an earlier connection with a
        // subsequent one, even if the GUI has not acknowledged the old batch.
        pending_ = {};
        dirty_ = false;
        FrameParser candidate;
        const QString validation = candidate.configure(c.protocol);
        if (!validation.isEmpty()) {
            if (!wasConnected) emit openedChanged(false, generation_);
            emit errorOccurred(validation, ErrorKind::Protocol, generation_);
            return;
        }
        parser_.configure(c.protocol);
        suppressErrors_ = true;
        const QString error = opener_ ? opener_(*port_, c) : openPort(*port_, c);
        suppressErrors_ = false;
        if (!error.isEmpty()) {
            if (port_->isOpen()) { suppressErrors_ = true; port_->close(); suppressErrors_ = false; }
            if (!wasConnected) emit openedChanged(false, generation_);
            emit errorOccurred(error, ErrorKind::Port, generation_);
            return;
        }
        connected_ = true;
        settings_ = c;
        emit txBytesChanged(tx_, generation_);
        emit openedChanged(true, generation_);
    }
    void close(quint64 generation) {
        generation_ = generation;
        fatalPending_ = false;
        closeInternal(true, generation);
    }
    void closeInternal(bool drain, quint64 stateGeneration) {
        if (closing_) return;
        closing_ = true;
        const bool wasConnected = connected_;
        qint64 unsent = 0;
        if (drain && port_->isOpen()) read();
        flushPendingFrame(true);
        if (port_->isOpen()) {
            // Closing discards whatever the driver has not transmitted yet.
            if (wasConnected) unsent = port_->bytesToWrite();
            suppressErrors_ = true;
            port_->close();
            suppressErrors_ = false;
        }
        connected_ = false;
        flush();
        parser_.reset();
        // A reopen drains the old device under its own generation. Close and
        // recording notifications still belong to the current open request.
        generation_ = stateGeneration;
        if (wasConnected) emit openedChanged(false, generation_);
        if (unsent > 0) emit unsentBytesDiscarded(static_cast<quint64>(unsent), generation_);
        stopRecording();
        closing_ = false;
    }
    void send(const QByteArray &data) {
        if (fatalPending_ || fatalReported_) return;
        if (!connected_ || !port_->isOpen()) { emit errorOccurred(ms::localized("串口未打开，数据未发送。", "No data sent. The port is closed."), ErrorKind::Send, generation_); return; }
        if (data.isEmpty()) return;
        constexpr qint64 maxQueuedBytes = 1024 * 1024;
        if (data.size() > maxQueuedBytes || port_->bytesToWrite() > maxQueuedBytes - data.size()) {
            emit errorOccurred(ms::localized("发送缓冲区已满（上限 1 MiB），本次数据未发送。", "No data sent. The 1 MiB transmit buffer is full."), ErrorKind::Send, generation_);
            return;
        }
        writing_ = true;
        writeError_.clear();
        const qint64 accepted = port_->write(data);
        writing_ = false;
        if (accepted < 0) { scheduleFatal(writeError_.isEmpty() ? port_->errorString() : writeError_); return; }
        tx_ += static_cast<quint64>(accepted);
        emit txBytesChanged(tx_, generation_);
        if (!writeError_.isEmpty()) {
            if (isFatal(writeErrorCode_)) scheduleFatal(writeError_);
            else emit errorOccurred(writeError_, ErrorKind::Send, generation_);
        }
        if (accepted != data.size() && !fatalPending_)
            emit errorOccurred(ms::localized("串口只接受了部分数据，其余未发送。", "The serial port accepted only part of the data. The rest was not sent."), ErrorKind::Send, generation_);
    }
    // Changes baud rate, framing and flow control without closing the port.
    // The port name and protocol of the connection stay as they are.
    void applySettings(const SerialConfig &requested) {
        if (!connected_) {
            emit settingsApplied(settings_, ms::localized("串口未打开。", "The port is closed."), generation_);
            return;
        }
        SerialConfig next = settings_;
        next.baudRate = requested.baudRate;
        next.dataBits = requested.dataBits;
        next.parity = requested.parity;
        next.stopBits = requested.stopBits;
        next.flowControl = requested.flowControl;
        // The result is reported once below, not also as a general port error.
        const auto apply = [this](const SerialConfig &c) {
            return configurer_ ? configurer_(*port_, c) : applyLineSettings(*port_, c);
        };
        suppressErrors_ = true;
        const QString error = apply(next);
        if (!error.isEmpty()) apply(settings_);  // Best effort: keep the old line working.
        suppressErrors_ = false;
        if (error.isEmpty()) settings_ = next;
        emit settingsApplied(settings_, error, generation_);
    }
    void setProtocol(const ProtocolConfig &config) {
        const QString error = parser_.configure(config);
        if (!error.isEmpty()) emit errorOccurred(error, ErrorKind::Protocol, generation_);
    }
    void startRecording(const QString &path) {
        if (!port_->isOpen()) {
            emit errorOccurred(ms::localized("请先连接串口再开始录制。", "Connect the serial port before recording."), ErrorKind::Recording, generation_);
            emit recordingChanged(false, path, generation_);
            return;
        }
        if (record_->isOpen()) stopRecording();
        record_->setFileName(path);
        if (!record_->open(QIODevice::WriteOnly | QIODevice::Append)) {
            emit errorOccurred(ms::localized("无法打开录制文件：%1", "Could not open the recording file: %1").arg(record_->errorString()), ErrorKind::Recording, generation_);
            emit recordingChanged(false, path, generation_);
            return;
        }
        recordDirty_ = false;
        emit recordingChanged(true, path, generation_);
    }
    void stopRecording(bool flushFirst = true) {
        if (!record_->isOpen()) return;
        const QString path = record_->fileName();
        recordDirty_ = false;
        if (flushFirst && !record_->flush())
            emit errorOccurred(ms::localized("录制文件写盘失败：%1", "Could not flush the recording file: %1").arg(record_->errorString()), ErrorKind::Recording, generation_);
        record_->close();
        emit recordingChanged(false, path, generation_);
    }
    void shutdown() { fatalPending_ = false; closeInternal(true, generation_); timer_->stop(); }
    void acknowledgeBatch() { inFlight_ = false; flush(); }
signals:
    void received(const ms::ReceiveBatch &batch, quint64 generation);
    void openedChanged(bool open, quint64 generation);
    void errorOccurred(const QString &message, ms::ErrorKind kind, quint64 generation);
    void connectionLost(const QString &reason, quint64 generation, quint64 closeRequest);
    void unsentBytesDiscarded(quint64 bytes, quint64 generation);
    void txBytesChanged(quint64 bytes, quint64 generation);
    void recordingChanged(bool recording, const QString &path, quint64 generation);
    void settingsApplied(const ms::SerialConfig &settings, const QString &error, quint64 generation);
private:
    static bool isFatal(QSerialPort::SerialPortError error) {
        switch (error) {
        case QSerialPort::DeviceNotFoundError:
        case QSerialPort::PermissionError:
        case QSerialPort::OpenError:
        case QSerialPort::ReadError:
        case QSerialPort::WriteError:
        case QSerialPort::ResourceError:
        case QSerialPort::NotOpenError:
            return true;
        default:
            return false;
        }
    }
    void scheduleFatal(const QString &reason) {
        if (!connected_ || closing_ || fatalPending_ || fatalReported_) return;
        fatalPending_ = true;
        const quint64 generation = generation_;
        const quint64 closeRequest = closeRequests_->load(std::memory_order_relaxed);
        const QString savedReason = reason.isEmpty() ? ms::localized("串口连接已断开", "The serial port disconnected") : reason;
        QMetaObject::invokeMethod(this, [this, generation, closeRequest, savedReason] {
            if (!fatalPending_ || generation != generation_ || !connected_ ||
                closeRequest != closeRequests_->load(std::memory_order_relaxed)) return;
            fatalPending_ = false;
            fatalReported_ = true;
            closeInternal(false, generation);
            emit connectionLost(savedReason, generation, closeRequest);
        }, Qt::QueuedConnection);
    }
    void read() {
        const QByteArray data = port_->readAll();
        if (data.isEmpty()) return;
        // The batch time is when its first bytes were read, not when the UI draws them.
        lastReadAtMs_ = QDateTime::currentMSecsSinceEpoch();
        if (!dirty_) pending_.receivedAtMs = lastReadAtMs_;
        if (record_->isOpen()) {
            const qint64 written = record_->write(data);
            if (written != data.size()) {
                emit errorOccurred(ms::localized("录制写入失败：%1", "Could not write the recording: %1").arg(record_->errorString()), ErrorKind::Recording, generation_);
                stopRecording();
            } else if (!recordDirty_) {
                recordDirty_ = true;
                recordFlushClock_.start();
            }
        }
        rx_ += static_cast<quint64>(data.size());
        const qsizetype room = 128 * 1024 - pending_.raw.size();
        const qsizetype take = std::min(room, data.size());
        pending_.raw.append(data.constData(), take);
        const quint64 rawDropped = static_cast<quint64>(data.size() - take);
        pending_.rawDroppedBytes += rawDropped;
        pending_.displayDroppedBytes += rawDropped;
        lastReadClock_.start();
        absorb(parser_.feed(data, 256 - pending_.frames.size()));
    }
    void absorb(ParseResult result) {
        quint64 sequence = frames_;
        for (ParsedFrame &frame : result.frames) {
            frame.sequence = ++sequence;
            frame.receivedAtMs = lastReadAtMs_;
            pending_.frames.append(std::move(frame));
        }
        frames_ += result.frameCount;
        invalid_ += result.invalidFrames;
        discarded_ += result.discardedBytes;
        pending_.frameDroppedBytes += result.droppedFrameBytes;
        pending_.displayDroppedBytes += result.droppedFrameBytes;
        if (!result.error.isEmpty()) emit errorOccurred(result.error, ErrorKind::Protocol, generation_);
        dirty_ = true;
    }
    void flushPendingFrame(bool now) {
        // A frame whose checksum failed at the first delimiter waits for a
        // longer cut. When the line stays quiet it is output as it is.
        constexpr qint64 pendingFrameWaitMs = 100;
        if (!parser_.hasPendingFrame()) return;
        if (!now && lastReadClock_.isValid() && lastReadClock_.elapsed() < pendingFrameWaitMs) return;
        if (!dirty_) pending_.receivedAtMs = lastReadAtMs_;
        absorb(parser_.flushPending(256 - pending_.frames.size()));
    }
    void flush() {
        if (!dirty_ || inFlight_) return;
        pending_.rxBytes = rx_;
        pending_.frameCount = frames_;
        pending_.invalidFrames = invalid_;
        pending_.discardedBytes = discarded_;
        inFlight_ = true;
        emit received(pending_, generation_);
        pending_ = {};
        dirty_ = false;
    }
    void flushRecording() {
        // QFile buffers writes. Hand them to the system at most 0.5 s after
        // the first unflushed byte so a slow stream does not stay in memory.
        constexpr qint64 recordFlushIntervalMs = 500;
        if (!recordDirty_ || !record_->isOpen() || recordFlushClock_.elapsed() < recordFlushIntervalMs) return;
        recordDirty_ = false;
        if (record_->flush()) return;
        emit errorOccurred(ms::localized("录制文件写盘失败：%1", "Could not flush the recording file: %1").arg(record_->errorString()), ErrorKind::Recording, generation_);
        stopRecording(false);
    }
    QSerialPort *port_ = nullptr;
    QTimer *timer_ = nullptr;
    QFile *record_ = nullptr;
    FrameParser parser_;
    QElapsedTimer recordFlushClock_, lastReadClock_;
    qint64 lastReadAtMs_ = 0;
    ReceiveBatch pending_;
    SerialConfig settings_;
    quint64 rx_ = 0, frames_ = 0, invalid_ = 0, discarded_ = 0, tx_ = 0;
    quint64 generation_ = 0;
    Factory factory_;
    Opener opener_;
    Opener configurer_;
    std::shared_ptr<std::atomic<quint64>> closeRequests_;
    QString writeError_;
    QSerialPort::SerialPortError writeErrorCode_ = QSerialPort::NoError;
    bool dirty_ = false, suppressErrors_ = false, inFlight_ = false, closing_ = false;
    bool connected_ = false, fatalPending_ = false, fatalReported_ = false, writing_ = false;
    bool recordDirty_ = false;
};

SerialChannel::SerialChannel(QObject *parent) : SerialChannel(parent, {}, {}) {}
SerialChannel::SerialChannel(QObject *parent, PortFactory factory, PortOpener opener, PortConfigurer configurer)
    : QObject(parent), thread_(new QThread),
      worker_(new SerialWorker(std::move(factory), std::move(opener), std::move(configurer), closeRequests_)) {
    qRegisterMetaType<ms::ReceiveBatch>();
    qRegisterMetaType<ms::ErrorKind>();
    qRegisterMetaType<ms::SerialConfig>();
    worker_->moveToThread(thread_);
    // Runs in the worker thread itself, after its event loop has ended.
    connect(thread_, &QThread::finished, worker_, &QObject::deleteLater);
    connect(worker_, &SerialWorker::received, this, [this](const ReceiveBatch &batch, quint64 generation) {
        QPointer<SerialChannel> self(this);
        if (generation == generation_->load(std::memory_order_relaxed)) emit received(batch);
        if (self) QMetaObject::invokeMethod(worker_, [w = worker_] { w->acknowledgeBatch(); });
    });
    connect(worker_, &SerialWorker::openedChanged, this, [this](bool open, quint64 generation) {
        if (generation != generation_->load(std::memory_order_relaxed)) return;
        open_ = open;
        emit openedChanged(open);
    });
    connect(worker_, &SerialWorker::errorOccurred, this, [this](const QString &message, ErrorKind kind, quint64 generation) {
        if (generation == generation_->load(std::memory_order_relaxed)) emit errorOccurred(message, kind);
    });
    connect(worker_, &SerialWorker::unsentBytesDiscarded, this, [this](quint64 bytes, quint64 generation) {
        if (generation == generation_->load(std::memory_order_relaxed)) emit unsentBytesDiscarded(bytes);
    });
    connect(worker_, &SerialWorker::connectionLost, this, [this](const QString &reason, quint64 generation, quint64 closeRequest) {
        if (generation == generation_->load(std::memory_order_relaxed) &&
            closeRequest == closeRequests_->load(std::memory_order_relaxed)) emit connectionLost(reason);
    });
    connect(worker_, &SerialWorker::txBytesChanged, this, [this](quint64 bytes, quint64 generation) {
        if (generation == generation_->load(std::memory_order_relaxed)) emit txBytesChanged(bytes);
    });
    connect(worker_, &SerialWorker::recordingChanged, this, [this](bool recording, const QString &path, quint64 generation) {
        if (generation == generation_->load(std::memory_order_relaxed)) emit recordingChanged(recording, path);
    });
    connect(worker_, &SerialWorker::settingsApplied, this, [this](const SerialConfig &settings, const QString &error, quint64 generation) {
        if (generation == generation_->load(std::memory_order_relaxed)) emit settingsApplied(settings, error);
    });
    thread_->start();
    QMetaObject::invokeMethod(worker_, [w = worker_] { w->initialize(); }, Qt::BlockingQueuedConnection);
}
SerialChannel::~SerialChannel() {
    // Teardown must not wait for the worker: a driver open or a disk write
    // may be stuck for seconds and this runs in the GUI thread.
    //
    // After this destructor neither the worker nor its thread refers to this
    // object: the worker reaches it only through the connections cut here,
    // and every call still queued for the worker captures the worker pointer
    // and shared counters, never this object.
    QThread *thread = thread_;
    SerialWorker *worker = worker_;
    disconnect(worker, nullptr, this, nullptr);
    // Calls queued earlier (open, send, ...) check the generation and are
    // skipped, so the worker goes straight to closing once it is free.
    generation_->fetch_add(1, std::memory_order_relaxed);
    closeRequests_->fetch_add(1, std::memory_order_relaxed);
    {
        const QMutexLocker lock(&retiredMutex);
        retiredThreads.append(thread);
    }
    // Delivered in the thread that owns the QThread object (this one).
    connect(thread, &QThread::finished, thread, [thread] {
        {
            const QMutexLocker lock(&retiredMutex);
            if (!retiredThreads.removeOne(thread)) return;  // waitForPendingShutdowns() owns it now.
        }
        thread->wait();  // finished() precedes the real end of the thread by a moment.
        thread->deleteLater();
    });
    // Closes the port and the recording file (flushing it), then ends the
    // worker's event loop. The worker deletes itself in its own thread.
    QMetaObject::invokeMethod(worker, [worker, thread] {
        worker->shutdown();
        thread->quit();
    });
}
int SerialChannel::pendingShutdowns() {
    const QMutexLocker lock(&retiredMutex);
    return int(retiredThreads.size());
}
bool SerialChannel::waitForPendingShutdowns(int timeoutMs) {
    const QDeadlineTimer deadline(timeoutMs);
    for (;;) {
        QThread *thread = nullptr;
        {
            const QMutexLocker lock(&retiredMutex);
            if (retiredThreads.isEmpty()) return true;
            thread = retiredThreads.first();
        }
        // A thread that is stuck stays registered and keeps its worker; both
        // are simply left alive, so nothing it touches is ever deleted.
        if (!thread->wait(deadline)) return false;
        bool owned = false;
        {
            const QMutexLocker lock(&retiredMutex);
            owned = retiredThreads.removeOne(thread);
        }
        if (owned) delete thread;
    }
}
void SerialChannel::open(const SerialConfig &c) {
    const auto generation = generation_;
    const quint64 id = generation->fetch_add(1, std::memory_order_relaxed) + 1;
    QMetaObject::invokeMethod(worker_, [w = worker_, c, generation, id] {
        if (generation->load(std::memory_order_relaxed) == id) w->open(c, id);
    });
}
void SerialChannel::close() {
    const auto generation = generation_;
    const quint64 id = generation->load(std::memory_order_relaxed);
    closeRequests_->fetch_add(1, std::memory_order_relaxed);
    QMetaObject::invokeMethod(worker_, [w = worker_, generation, id] {
        if (generation->load(std::memory_order_relaxed) == id) w->close(id);
    });
}
void SerialChannel::send(const QByteArray &d) {
    if (d.isEmpty()) return;
    constexpr qint64 maxQueuedBytes = 1024 * 1024;
    const qint64 size = d.size();
    if (size > maxQueuedBytes) {
        emit errorOccurred(ms::localized("待发送队列已满（上限 1 MiB），本次数据未发送。", "No data sent. The 1 MiB transmit queue is full."), ErrorKind::Send);
        return;
    }
    const auto counter = queuedSendBytes_;
    qint64 current = counter->load(std::memory_order_relaxed);
    do {
        if (current > maxQueuedBytes - size) {
            emit errorOccurred(ms::localized("待发送队列已满（上限 1 MiB），本次数据未发送。", "No data sent. The 1 MiB transmit queue is full."), ErrorKind::Send);
            return;
        }
    } while (!counter->compare_exchange_weak(current, current + size, std::memory_order_relaxed));
    const auto generation = generation_;
    const quint64 id = generation->load(std::memory_order_relaxed);
    if (!QMetaObject::invokeMethod(worker_, [w = worker_, d, counter, size, generation, id] {
        if (generation->load(std::memory_order_relaxed) == id) w->send(d);
        counter->fetch_sub(size, std::memory_order_relaxed);
    })) counter->fetch_sub(size, std::memory_order_relaxed);
}
void SerialChannel::applySettings(const SerialConfig &c) {
    const auto generation = generation_;
    const quint64 id = generation->load(std::memory_order_relaxed);
    QMetaObject::invokeMethod(worker_, [w = worker_, c, generation, id] {
        if (generation->load(std::memory_order_relaxed) == id) w->applySettings(c);
    });
}
void SerialChannel::setProtocol(const ProtocolConfig &c) {
    const auto generation = generation_;
    const quint64 id = generation->load(std::memory_order_relaxed);
    QMetaObject::invokeMethod(worker_, [w = worker_, c, generation, id] {
        if (generation->load(std::memory_order_relaxed) == id) w->setProtocol(c);
    });
}
void SerialChannel::startRecording(const QString &p) {
    const auto generation = generation_;
    const quint64 id = generation->load(std::memory_order_relaxed);
    QMetaObject::invokeMethod(worker_, [w = worker_, p, generation, id] {
        if (generation->load(std::memory_order_relaxed) == id) w->startRecording(p);
    });
}
void SerialChannel::stopRecording() {
    const auto generation = generation_;
    const quint64 id = generation->load(std::memory_order_relaxed);
    QMetaObject::invokeMethod(worker_, [w = worker_, generation, id] {
        if (generation->load(std::memory_order_relaxed) == id) w->stopRecording();
    });
}
}
#include "serialchannel.moc"
