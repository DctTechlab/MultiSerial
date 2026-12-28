#pragma once
#include "serialtypes.h"
#include <QObject>
#include <atomic>
#include <functional>
#include <memory>

class CoreTests;
class UiTests;
class QThread;

namespace ms {
class SerialWorker;
class SerialChannel : public QObject {
    Q_OBJECT
public:
    explicit SerialChannel(QObject *parent = nullptr);
    // Never blocks: the worker closes the port and recording in its own
    // thread, which is then released in the background.
    ~SerialChannel() override;
    // Worker threads of destroyed channels that have not finished closing.
    static int pendingShutdowns();
    // Waits up to timeoutMs for those threads; false if one is still stuck
    // (for example inside a driver call). Call before the process exits.
    static bool waitForPendingShutdowns(int timeoutMs);
    bool isOpen() const { return open_; }
    void open(const SerialConfig &config);
    void close();
    void send(const QByteArray &data);
    // Baud rate, data bits, parity, stop bits and flow control of an open
    // port, applied without reconnecting. Reported by settingsApplied().
    void applySettings(const SerialConfig &config);
    void setProtocol(const ProtocolConfig &config);
    void startRecording(const QString &path);
    void stopRecording();
signals:
    void received(const ms::ReceiveBatch &batch);
    void openedChanged(bool open);
    void errorOccurred(const QString &message, ms::ErrorKind kind);
    // Emitted once for an unexpected failure of an established connection.
    void connectionLost(const QString &reason);
    // Bytes accepted for sending that were still unsent when the port closed.
    void unsentBytesDiscarded(quint64 bytes);
    void txBytesChanged(quint64 bytes);
    void recordingChanged(bool recording, const QString &path);
    // The settings now in effect. error is empty when the request was applied;
    // otherwise the previous settings were restored.
    void settingsApplied(const ms::SerialConfig &settings, const QString &error);
private:
    friend class ::CoreTests;
    friend class ::UiTests;
    using PortFactory = std::function<QSerialPort *(QObject *)>;
    using PortOpener = std::function<QString(QSerialPort &, const SerialConfig &)>;
    // Applies line settings to an open port; returns an error or an empty string.
    using PortConfigurer = std::function<QString(QSerialPort &, const SerialConfig &)>;
    // Private injectable transport for deterministic tests; production uses
    // the public constructor and the normal platform open path.
    SerialChannel(QObject *parent, PortFactory factory, PortOpener opener, PortConfigurer configurer = {});
    // Heap-allocated and parentless: both outlive this object until the
    // worker has finished closing (see the destructor).
    QThread *thread_ = nullptr;
    std::shared_ptr<std::atomic<quint64>> generation_ = std::make_shared<std::atomic<quint64>>(0);
    std::shared_ptr<std::atomic<quint64>> closeRequests_ = std::make_shared<std::atomic<quint64>>(0);
    SerialWorker *worker_ = nullptr;
    bool open_ = false;
    std::shared_ptr<std::atomic<qint64>> queuedSendBytes_ = std::make_shared<std::atomic<qint64>>(0);
};
}
