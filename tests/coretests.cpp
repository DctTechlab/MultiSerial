#include "core/frameparser.h"
#include "core/serialchannel.h"
#include <QFile>
#include <QSerialPortInfo>
#include <QSerialPort>
#include <QSignalBlocker>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <cstring>

using namespace ms;

namespace {
// Constructed and exercised only in SerialWorker's thread. It never opens a
// device; it provides deterministic state and serial-error signals.
class FakeSerialPort final : public QSerialPort {
public:
    explicit FakeSerialPort(QObject *parent) : QSerialPort(parent) {}
    bool open(OpenMode mode) override { return QIODevice::open(mode); }
    void close() override { QIODevice::close(); }
    qint64 bytesAvailable() const override { return pending_.size() + QIODevice::bytesAvailable(); }
    qint64 bytesToWrite() const override { return unsent_; }
    // Simulates data the driver has accepted but cannot transmit (flow control).
    void setUnsentBytes(qint64 bytes) { unsent_ = bytes; }
    void injectError(SerialPortError error, const QString &reason) {
        setErrorString(reason);
        emit errorOccurred(error);
    }
    void injectReceive(const QByteArray &data) { pending_.append(data); emit readyRead(); }
    void failNextWrite() { failWrite_ = true; }
protected:
    qint64 readData(char *data, qint64 maxSize) override {
        const qint64 count = qMin(maxSize, qint64(pending_.size()));
        if (count > 0) std::memcpy(data, pending_.constData(), size_t(count));
        pending_.remove(0, count);
        return count;
    }
    qint64 writeData(const char *, qint64 maxSize) override {
        if (failWrite_) {
            failWrite_ = false;
            injectError(QSerialPort::WriteError, QStringLiteral("write failure reason"));
            injectError(QSerialPort::ResourceError, QStringLiteral("secondary write error"));
            return -1;
        }
        return maxSize;
    }
private:
    QByteArray pending_;
    qint64 unsent_ = 0;
    bool failWrite_ = false;
};

// Feeds the data and then ends the wait for a longer cut, as the worker does
// when the line goes quiet.
ParseResult feedSettled(FrameParser &p, const QByteArray &data, qsizetype maxStoredFrames = std::numeric_limits<qsizetype>::max()) {
    ParseResult r = p.feed(data, maxStoredFrames);
    const ParseResult rest = p.flushPending(maxStoredFrames - r.frames.size());
    r.frames += rest.frames;
    r.frameCount += rest.frameCount;
    r.invalidFrames += rest.invalidFrames;
    r.droppedFrameBytes += rest.droppedFrameBytes;
    return r;
}

bool hasExpectedCom0comPair() {
    bool a = false, b = false;
    for (const auto &info : QSerialPortInfo::availablePorts()) {
        if (!info.description().contains(QStringLiteral("com0com"), Qt::CaseInsensitive)) continue;
        a |= info.portName().compare(QStringLiteral("CNCA0"), Qt::CaseInsensitive) == 0;
        b |= info.portName().compare(QStringLiteral("CNCB0"), Qt::CaseInsensitive) == 0;
    }
    return a && b;
}
}

class CoreTests : public QObject {
    Q_OBJECT
private slots:
    void cleanup();
    void delimiterAcrossChunks();
    void fixedFrames();
    void checksums();
    void overflowAndConfiguration();
    void limitedFrameStorage();
    void delimiterChecksumExtendsPastEmbeddedDelimiter();
    void corruptDelimiterFrameDoesNotSwallowNextFrame();
    void delimiterChecksumResultIgnoresReadBoundaries();
    void corruptFrameIsNotJoinedWithGoodFrame();
    void pendingFrameEndsAtSizeLimitAndOnFlush();
    void workerOutputsPendingFrameWhenLineIsQuiet();
    void frameSizeLimitBoundary();
    void overflowKeepsEarlierFramesAndReportsDiscardedBytes();
    void rawModeCountsReadBlocks();
    void delimiterCrc16();
    void fixedLengthAcrossInternalSegments();
    void overlappingDelimiter();
    void framesNeedPayloadBesideChecksum();
    void configurationErrorsAreChinese();
    void nonexistentPortAndShutdown();
    void simulatedConnectionFailuresAndGenerations();
    void doubleCloseDeliversPendingReceiveAndTxTotals();
    void errorsCarryCategoryAndChineseText();
    void recordingReachesFileWhileStillRecording();
    void batchCarriesWorkerReceiveTime();
    void framesCarryTheReadThatCompletedThem();
    void lineSettingsChangeWhileOpen();
    void closeReportsUnsentBytes();
    void destructionDoesNotWaitForBlockedWorker();
    void com0comFullDuplex();
    void com0comDtrDsrFlow();
};

// Channels close in the background; no test may leave a worker thread behind.
void CoreTests::cleanup() {
    QVERIFY(SerialChannel::waitForPendingShutdowns(5000));
    QCOMPARE(SerialChannel::pendingShutdowns(), 0);
}

void CoreTests::delimiterAcrossChunks() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    c.delimiter = "\r\n";
    QVERIFY(p.configure(c).isEmpty());
    QVERIFY(p.feed("abc\r").frames.isEmpty());
    auto r = p.feed("\ndef\r\nx");
    QVERIFY(r.error.isEmpty());
    QCOMPARE(r.frames.size(), 2);
    QCOMPARE(r.frames[0].data, QByteArray("abc\r\n"));
    QCOMPARE(r.frames[1].data, QByteArray("def\r\n"));
    QCOMPARE(p.feed("y\r\n").frames[0].data, QByteArray("xy\r\n"));
    c.delimiter = "XYZ";
    QVERIFY(p.configure(c).isEmpty());
    QVERIFY(p.feed("abX").frames.isEmpty());
    QVERIFY(p.feed("Y").frames.isEmpty());
    QCOMPARE(p.feed("Z").frames[0].data, QByteArray("abXYZ"));
}
void CoreTests::fixedFrames() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::FixedLength;
    c.frameLength = 3;
    QVERIFY(p.configure(c).isEmpty());
    QCOMPARE(p.feed("ab").frames.size(), 0);
    auto r = p.feed("cdefgh");
    QCOMPARE(r.frames.size(), 2);
    QCOMPARE(r.frames[0].data, QByteArray("abc"));
    QCOMPARE(r.frames[1].data, QByteArray("def"));
    QCOMPARE(p.feed("i").frames[0].data, QByteArray("ghi"));
}
void CoreTests::checksums() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::FixedLength;
    c.frameLength = 9;
    c.checksum = ChecksumMode::ModbusCrc16;
    QVERIFY(p.configure(c).isEmpty());
    const QByteArray modbus = QByteArray::fromHex("01030000000ac5cd");
    c.frameLength = 8;
    QVERIFY(p.configure(c).isEmpty());
    auto r = p.feed(modbus);
    QCOMPARE(r.frames.size(), 1);
    QVERIFY(r.frames[0].checksumChecked);
    QVERIFY(r.frames[0].checksumValid);
    QByteArray bad = modbus; bad[7] = 0;
    QVERIFY(!p.feed(bad).frames[0].checksumValid);
    c.framing = FramingMode::Delimiter;
    c.delimiter = "\r\n";
    c.checksum = ChecksumMode::Sum8;
    QVERIFY(p.configure(c).isEmpty());
    r = p.feed(QByteArray::fromHex("010203060d0a"));
    QVERIFY(r.frames[0].checksumValid);
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("010203060d0a"));
    c.checksum = ChecksumMode::Xor8;
    QVERIFY(p.configure(c).isEmpty());
    QVERIFY(p.feed(QByteArray::fromHex("010203000d0a")).frames[0].checksumValid);
    QVERIFY(!feedSettled(p, QByteArray::fromHex("010203010d0a")).frames[0].checksumValid);
    QVERIFY(!feedSettled(p, "\r\n").frames[0].checksumValid);
}
void CoreTests::overflowAndConfiguration() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    c.maxFrameBytes = 4;
    QVERIFY(p.configure(c).isEmpty());
    auto r = p.feed("1234");
    QVERIFY(!r.error.isEmpty());
    QCOMPARE(p.feed("ok\n").frames[0].data, QByteArray("ok\n"));
    r = p.feed("a\nb\nc\n");
    QCOMPARE(r.frames.size(), 3);
    QVERIFY(r.error.isEmpty());
    c.delimiter.clear();
    QVERIFY(!p.configure(c).isEmpty());
    QCOMPARE(p.feed("z\n").frames[0].data, QByteArray("z\n"));
    ProtocolConfig rawWithChecksum;
    rawWithChecksum.checksum = ChecksumMode::Sum8;
    QVERIFY(!p.configure(rawWithChecksum).isEmpty());
    ProtocolConfig invalid;
    invalid.framing = static_cast<FramingMode>(12345);
    QVERIFY(!p.configure(invalid).isEmpty());
    invalid.framing = FramingMode::FixedLength;
    invalid.checksum = static_cast<ChecksumMode>(12345);
    QVERIFY(!p.configure(invalid).isEmpty());
    invalid.checksum = ChecksumMode::ModbusCrc16;
    invalid.frameLength = 1;
    QVERIFY(!p.configure(invalid).isEmpty());
    p.feed("old");
    p.reset();
    QCOMPARE(p.feed("x\n").frames[0].data, QByteArray("x\n"));
}
void CoreTests::limitedFrameStorage() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    c.checksum = ChecksumMode::Sum8;
    QVERIFY(p.configure(c).isEmpty());
    QByteArray data;
    for (int i = 0; i < 100000; ++i)
        data.append(i % 2 ? QByteArray::fromHex("01020a") : QByteArray::fromHex("01010a"));
    const auto r = feedSettled(p, data, 3);
    QVERIFY(r.error.isEmpty());
    QCOMPARE(r.frameCount, quint64(100000));
    QCOMPARE(r.invalidFrames, quint64(50000));
    QCOMPARE(r.frames.size(), 3);
    QCOMPARE(r.droppedFrameBytes, quint64(99997 * 3));
    QVERIFY(r.frames[0].checksumValid);
    QVERIFY(!r.frames[1].checksumValid);
    const auto noneStored = feedSettled(p, QByteArray::fromHex("01020a"), 0);
    QCOMPARE(noneStored.frameCount, quint64(1));
    QCOMPARE(noneStored.invalidFrames, quint64(1));
    QCOMPARE(noneStored.frames.size(), 0);
    QCOMPARE(noneStored.droppedFrameBytes, quint64(3));
}

namespace {
bool hasCjk(const QString &text) {
    for (const QChar ch : text)
        if (ch.unicode() >= 0x4e00 && ch.unicode() <= 0x9fff) return true;
    return false;
}
}

// The checksum or the payload may contain the delimiter byte. When the cut at
// the first delimiter fails its checksum, the parser tries the next delimiters.
void CoreTests::delimiterChecksumExtendsPastEmbeddedDelimiter() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    c.delimiter = QByteArray::fromHex("0a");
    c.checksum = ChecksumMode::Sum8;
    QVERIFY(p.configure(c).isEmpty());
    // Payload 01 09, SUM8 = 0A (equal to the delimiter), then the delimiter.
    auto r = p.feed(QByteArray::fromHex("01090a0a"));
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.invalidFrames, quint64(0));
    QCOMPARE(r.frames.size(), 1);
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("01090a0a"));
    QVERIFY(r.frames[0].checksumValid);
    // The following frames in the same read are still cut normally.
    r = p.feed(QByteArray::fromHex("01090a0a" "0202040a" "01090a0a"));
    QCOMPARE(r.frameCount, quint64(3));
    QCOMPARE(r.invalidFrames, quint64(0));
    QCOMPARE(r.frames[1].data, QByteArray::fromHex("0202040a"));
    QCOMPARE(r.frames[2].data, QByteArray::fromHex("01090a0a"));
    // Delimiter byte inside the payload: 01 0A 02, SUM8 = 0D.
    r = p.feed(QByteArray::fromHex("010a020d0a"));
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.invalidFrames, quint64(0));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("010a020d0a"));
    // A frame that already passes at the first delimiter is never extended.
    r = feedSettled(p, QByteArray::fromHex("0101020a" "0a"));
    QCOMPARE(r.frameCount, quint64(2));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("0101020a"));
    QVERIFY(r.frames[0].checksumValid);
    QVERIFY(!r.frames[1].checksumValid);
    // The read ends right after the checksum byte: the short cut waits for
    // the delimiter in the next read instead of being failed.
    r = p.feed(QByteArray::fromHex("01090a"));
    QCOMPARE(r.frameCount, quint64(0));
    QVERIFY(p.hasPendingFrame());
    r = p.feed(QByteArray::fromHex("0a"));
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.invalidFrames, quint64(0));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("01090a0a"));
    QVERIFY(!p.hasPendingFrame());

    c.checksum = ChecksumMode::ModbusCrc16;
    QVERIFY(p.configure(c).isEmpty());
    const char *crcFrames[] = {
        "010a0366a10a",   // delimiter byte in the payload
        "0164000ac00a",   // CRC low byte equals the delimiter
        "010018200a0a",   // CRC high byte equals the delimiter
        "00a7580a0a0a",   // both CRC bytes equal the delimiter: two extensions
    };
    QByteArray all;
    for (const char *hex : crcFrames) {
        const QByteArray frame = QByteArray::fromHex(hex);
        r = p.feed(frame);
        QVERIFY2(r.error.isEmpty(), hex);
        QVERIFY2(r.frameCount == 1 && r.invalidFrames == 0, hex);
        QCOMPARE(r.frames[0].data, frame);
        QVERIFY2(r.frames[0].checksumChecked && r.frames[0].checksumValid, hex);
        all += frame;
    }
    r = p.feed(all);
    QCOMPARE(r.frameCount, quint64(4));
    QCOMPARE(r.invalidFrames, quint64(0));
    // Multi-byte delimiter whose first byte also ends the frame: 01 AA | AB | AA AA.
    c.delimiter = QByteArray::fromHex("aaaa");
    c.checksum = ChecksumMode::Sum8;
    QVERIFY(p.configure(c).isEmpty());
    r = p.feed(QByteArray::fromHex("01a9aaaaaa"));
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.invalidFrames, quint64(0));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("01a9aaaaaa"));
}

void CoreTests::corruptDelimiterFrameDoesNotSwallowNextFrame() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    c.delimiter = QByteArray::fromHex("0a");
    c.checksum = ChecksumMode::Sum8;
    QVERIFY(p.configure(c).isEmpty());
    // 01 02 with a wrong checksum, then a good frame: no extension passes.
    auto r = p.feed(QByteArray::fromHex("0102050a" "0101020a"));
    QCOMPARE(r.frameCount, quint64(2));
    QCOMPARE(r.invalidFrames, quint64(1));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("0102050a"));
    QVERIFY(!r.frames[0].checksumValid);
    QCOMPARE(r.frames[1].data, QByteArray::fromHex("0101020a"));
    QVERIFY(r.frames[1].checksumValid);

    c.checksum = ChecksumMode::ModbusCrc16;
    QVERIFY(p.configure(c).isEmpty());
    r = p.feed(QByteArray::fromHex("112200000a" "334415730a" "010281e10a"));
    QCOMPARE(r.frameCount, quint64(3));
    QCOMPARE(r.invalidFrames, quint64(1));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("112200000a"));
    QVERIFY(!r.frames[0].checksumValid);
    QCOMPARE(r.frames[1].data, QByteArray::fromHex("334415730a"));
    QVERIFY(r.frames[1].checksumValid);
    QCOMPARE(r.frames[2].data, QByteArray::fromHex("010281e10a"));
    QVERIFY(r.frames[2].checksumValid);
}

// The same bytes give the same frames wherever the reads are split.
void CoreTests::delimiterChecksumResultIgnoresReadBoundaries() {
    struct Case { ChecksumMode checksum; const char *delimiter; const char *stream; int frames; int invalid; };
    const Case cases[] = {
        // Delimiter in the payload, checksum equal to the delimiter, a plain frame.
        {ChecksumMode::Sum8, "0a", "010a020d0a" "01090a0a" "0202040a", 3, 0},
        // A damaged frame between good ones.
        {ChecksumMode::Sum8, "0a", "0202040a" "0102050a" "010a020d0a", 3, 1},
        {ChecksumMode::Xor8, "0a", "050f0a" "1122330a", 2, 1},
        {ChecksumMode::ModbusCrc16, "0a", "010a0366a10a" "0164000ac00a" "010018200a0a" "00a7580a0a0a" "112200000a" "334415730a", 6, 1},
        {ChecksumMode::Sum8, "aaaa", "01a9aaaaaa" "0101aaaa", 2, 0},
    };
    for (const Case &item : cases) {
        ProtocolConfig c;
        c.framing = FramingMode::Delimiter;
        c.delimiter = QByteArray::fromHex(item.delimiter);
        c.checksum = item.checksum;
        const QByteArray stream = QByteArray::fromHex(item.stream);
        FrameParser whole;
        QVERIFY(whole.configure(c).isEmpty());
        const ParseResult expected = feedSettled(whole, stream);
        QVERIFY2(int(expected.frameCount) == item.frames && int(expected.invalidFrames) == item.invalid, item.stream);
        // Byte by byte (split 0), and every split into two reads.
        for (qsizetype split = 0; split < stream.size(); ++split) {
            FrameParser p;
            QVERIFY(p.configure(c).isEmpty());
            QList<ParsedFrame> frames;
            quint64 invalid = 0;
            const auto take = [&frames, &invalid](const ParseResult &r) {
                frames += r.frames;
                invalid += r.invalidFrames;
            };
            if (split == 0) {
                for (const char byte : stream) take(p.feed(QByteArray(1, byte)));
            } else {
                take(p.feed(stream.left(split)));
                take(p.feed(stream.mid(split)));
            }
            take(p.flushPending());
            const QByteArray where = QByteArray(item.stream) + " split " + QByteArray::number(split);
            QVERIFY2(frames.size() == expected.frames.size() && invalid == expected.invalidFrames, where.constData());
            for (qsizetype i = 0; i < frames.size(); ++i)
                QVERIFY2(frames[i].data == expected.frames[i].data && frames[i].checksumValid == expected.frames[i].checksumValid, where.constData());
        }
    }
    // The reported example: 01 0A | 02 0D 0A arrives in two reads.
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    c.delimiter = QByteArray::fromHex("0a");
    c.checksum = ChecksumMode::Sum8;
    QVERIFY(p.configure(c).isEmpty());
    auto r = p.feed(QByteArray::fromHex("010a"));
    QCOMPARE(r.frameCount, quint64(0));
    r = p.feed(QByteArray::fromHex("020d0a"));
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.invalidFrames, quint64(0));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("010a020d0a"));
}

// A damaged frame whose bytes cancel out must not turn the next good frame
// into one long "passed" frame.
void CoreTests::corruptFrameIsNotJoinedWithGoodFrame() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    c.delimiter = QByteArray::fromHex("0a");
    c.checksum = ChecksumMode::Xor8;
    QVERIFY(p.configure(c).isEmpty());
    // 05 ^ 0F ^ 0A = 0, so 05 0F 0A 11 22 33 0A passes XOR8 as one frame.
    auto r = p.feed(QByteArray::fromHex("050f0a" "1122330a"));
    QCOMPARE(r.frameCount, quint64(2));
    QCOMPARE(r.invalidFrames, quint64(1));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("050f0a"));
    QVERIFY(!r.frames[0].checksumValid);
    QCOMPARE(r.frames[1].data, QByteArray::fromHex("1122330a"));
    QVERIFY(r.frames[1].checksumValid);
    // SUM8: F0 + 06 + 0A = 0x100, low byte 0.
    c.checksum = ChecksumMode::Sum8;
    QVERIFY(p.configure(c).isEmpty());
    r = p.feed(QByteArray::fromHex("f0060a" "0101020a"));
    QCOMPARE(r.frameCount, quint64(2));
    QCOMPARE(r.invalidFrames, quint64(1));
    QVERIFY(!r.frames[0].checksumValid);
    QCOMPARE(r.frames[1].data, QByteArray::fromHex("0101020a"));
    QVERIFY(r.frames[1].checksumValid);
}

void CoreTests::pendingFrameEndsAtSizeLimitAndOnFlush() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    c.delimiter = QByteArray::fromHex("0a");
    c.checksum = ChecksumMode::Sum8;
    c.maxFrameBytes = 8;
    QVERIFY(p.configure(c).isEmpty());
    // Nothing waits without a failed cut.
    QVERIFY(!p.hasPendingFrame());
    QCOMPARE(p.flushPending().frameCount, quint64(0));
    QVERIFY(p.feed(QByteArray::fromHex("0101")).frames.isEmpty());
    QVERIFY(!p.hasPendingFrame());
    QCOMPARE(p.flushPending().frameCount, quint64(0));
    auto r = p.feed(QByteArray::fromHex("020a"));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("0101020a"));
    // A failed cut waits; flushing outputs it once, as a failed frame.
    r = p.feed(QByteArray::fromHex("0102050a"));
    QCOMPARE(r.frameCount, quint64(0));
    QVERIFY(p.hasPendingFrame());
    r = p.flushPending();
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.invalidFrames, quint64(1));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("0102050a"));
    QVERIFY(!p.hasPendingFrame());
    QCOMPARE(p.flushPending().frameCount, quint64(0));
    // Limited storage counts the flushed frame instead of keeping it.
    QCOMPARE(p.feed(QByteArray::fromHex("0102050a")).frameCount, quint64(0));
    r = p.flushPending(0);
    QCOMPARE(r.frameCount, quint64(1));
    QVERIFY(r.frames.isEmpty());
    QCOMPARE(r.droppedFrameBytes, quint64(4));
    // The buffer fills up while the cut waits: the short frame is failed and
    // the bytes after it stay for the next frame. Nothing is discarded.
    r = p.feed(QByteArray::fromHex("0102050a" "01020304"));
    QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
    QCOMPARE(r.discardedBytes, quint64(0));
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.invalidFrames, quint64(1));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("0102050a"));
    r = p.feed(QByteArray::fromHex("0a0a"));
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.invalidFrames, quint64(0));
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("010203040a0a"));
    // reset() forgets a waiting cut.
    QCOMPARE(p.feed(QByteArray::fromHex("0102050a")).frameCount, quint64(0));
    p.reset();
    QVERIFY(!p.hasPendingFrame());
    QCOMPARE(p.feed(QByteArray::fromHex("0101020a")).frames[0].data, QByteArray::fromHex("0101020a"));
}

void CoreTests::frameSizeLimitBoundary() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    QCOMPARE(c.maxFrameBytes, 65536);
    QVERIFY(p.configure(c).isEmpty());
    // Exactly 65536 bytes including the delimiter is a legal frame.
    const QByteArray exact = QByteArray(65535, 'a') + '\n';
    auto r = p.feed(exact);
    QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.frames[0].data, exact);
    QCOMPARE(r.discardedBytes, quint64(0));
    // The same frame arriving in pieces.
    QCOMPARE(p.feed(exact.left(40000)).frameCount, quint64(0));
    r = p.feed(exact.mid(40000));
    QVERIFY(r.error.isEmpty());
    QCOMPARE(r.frames[0].data, exact);
    // One byte more: 65536 bytes without a delimiter is an error.
    r = p.feed(QByteArray(65536, 'a') + '\n');
    QVERIFY(!r.error.isEmpty());
    QCOMPARE(r.frameCount, quint64(0));
    QVERIFY(r.frames.isEmpty());
    QCOMPARE(r.discardedBytes, quint64(65537));
    QVERIFY2(hasCjk(r.error), qPrintable(r.error));
    QVERIFY2(r.error.contains(QStringLiteral("64 KiB")), qPrintable(r.error));
    QVERIFY2(r.error.contains(QStringLiteral("65537")), qPrintable(r.error));
    // The parser starts clean afterwards.
    r = p.feed("ok\n");
    QVERIFY(r.error.isEmpty());
    QCOMPARE(r.frames[0].data, QByteArray("ok\n"));
}

void CoreTests::overflowKeepsEarlierFramesAndReportsDiscardedBytes() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    c.maxFrameBytes = 8;
    QVERIFY(p.configure(c).isEmpty());
    // Two frames, then 8 bytes without a delimiter, then 8 more bytes.
    auto r = p.feed("ab\ncd\n12345678tail\nxyz");
    QVERIFY(!r.error.isEmpty());
    QCOMPARE(r.frameCount, quint64(2));
    QCOMPARE(r.frames.size(), 2);
    QCOMPARE(r.frames[0].data, QByteArray("ab\n"));
    QCOMPARE(r.frames[1].data, QByteArray("cd\n"));
    // The unfinished frame and the unread rest of this input are dropped.
    QCOMPARE(r.discardedBytes, quint64(16));
    QVERIFY2(r.error.contains(QStringLiteral("16")), qPrintable(r.error));
    QVERIFY2(r.error.contains(QStringLiteral("8 ")), qPrintable(r.error));
    // "tail\n" and "xyz" were not kept for the next read.
    r = p.feed("ok\n");
    QVERIFY(r.error.isEmpty());
    QCOMPARE(r.frames.size(), 1);
    QCOMPARE(r.frames[0].data, QByteArray("ok\n"));
    QCOMPARE(r.discardedBytes, quint64(0));
    // A partial frame from an earlier read counts as discarded too.
    QVERIFY(p.feed("12345").error.isEmpty());
    r = p.feed("678rest");
    QVERIFY(!r.error.isEmpty());
    QCOMPARE(r.discardedBytes, quint64(12));
}

void CoreTests::rawModeCountsReadBlocks() {
    FrameParser p;
    QVERIFY(p.configure(ProtocolConfig{}).isEmpty());
    auto r = p.feed("abc\ndef");
    QVERIFY(r.error.isEmpty());
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.invalidFrames, quint64(0));
    QCOMPARE(r.frames.size(), 1);
    QCOMPARE(r.frames[0].data, QByteArray("abc\ndef"));
    QVERIFY(!r.frames[0].checksumChecked);
    QCOMPARE(r.droppedFrameBytes, quint64(0));
    r = p.feed("abc", 0);
    QCOMPARE(r.frameCount, quint64(1));
    QVERIFY(r.frames.isEmpty());
    QCOMPARE(r.droppedFrameBytes, quint64(3));
    r = p.feed("abc", -5);
    QVERIFY(r.frames.isEmpty());
    QCOMPARE(r.droppedFrameBytes, quint64(3));
    r = p.feed(QByteArray());
    QCOMPARE(r.frameCount, quint64(0));
    QVERIFY(r.frames.isEmpty());
    // A read block larger than the frame limit is still one block.
    r = p.feed(QByteArray(70000, 'x'));
    QVERIFY(r.error.isEmpty());
    QCOMPARE(r.frames[0].data.size(), 70000);
}

void CoreTests::delimiterCrc16() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    c.delimiter = "\r\n";
    c.checksum = ChecksumMode::ModbusCrc16;
    QVERIFY(p.configure(c).isEmpty());
    // The delimiter is removed first, then the last two bytes are the CRC.
    const QByteArray good = QByteArray::fromHex("01030000000ac5cd0d0a");
    auto r = p.feed(good + good);
    QCOMPARE(r.frameCount, quint64(2));
    QCOMPARE(r.invalidFrames, quint64(0));
    QCOMPARE(r.frames[0].data, good);
    QVERIFY(r.frames[0].checksumChecked);
    QVERIFY(r.frames[0].checksumValid);
    QByteArray bad = good; bad[6] = '\xc4';
    r = feedSettled(p, bad);
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.invalidFrames, quint64(1));
    QVERIFY(!r.frames[0].checksumValid);
    // Split inside the CRC and inside the delimiter.
    QVERIFY(p.feed(good.left(7)).frames.isEmpty());
    QVERIFY(p.feed(good.mid(7, 2)).frames.isEmpty());
    r = p.feed(good.mid(9));
    QCOMPARE(r.frames.size(), 1);
    QVERIFY(r.frames[0].checksumValid);
}

void CoreTests::fixedLengthAcrossInternalSegments() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::FixedLength;
    c.frameLength = 3;
    QVERIFY(p.configure(c).isEmpty());
    // More than 64 KiB in one call; 65536 is not a multiple of 3, so frames
    // straddle the parser's internal segment boundary.
    QByteArray data(200000, '\0');
    for (qsizetype i = 0; i < data.size(); ++i) data[i] = char(i % 251);
    auto r = p.feed(data);
    QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
    QCOMPARE(r.discardedBytes, quint64(0));
    QCOMPARE(r.frameCount, quint64(66666));
    QCOMPARE(r.frames.size(), 66666);
    for (qsizetype i = 0; i < r.frames.size(); ++i)
        if (r.frames[i].data != data.mid(i * 3, 3)) QFAIL(qPrintable(QStringLiteral("frame %1 differs").arg(i)));
    // Two bytes are left over and complete with the next read.
    r = p.feed("Z");
    QCOMPARE(r.frames.size(), 1);
    QCOMPARE(r.frames[0].data, data.right(2) + 'Z');
    // With limited storage the rest is counted, not lost.
    r = p.feed(data.left(150000), 5);
    QVERIFY(r.error.isEmpty());
    QCOMPARE(r.frameCount, quint64(50000));
    QCOMPARE(r.frames.size(), 5);
    QCOMPARE(r.droppedFrameBytes, quint64(49995 * 3));
    // A frame as long as the limit itself.
    c.frameLength = 65536;
    QVERIFY(p.configure(c).isEmpty());
    r = p.feed(data.left(65536 + 10));
    QVERIFY(r.error.isEmpty());
    QCOMPARE(r.frames.size(), 1);
    QCOMPARE(r.frames[0].data, data.left(65536));
    c.frameLength = 65537;
    QVERIFY(!p.configure(c).isEmpty());
}

void CoreTests::overlappingDelimiter() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::Delimiter;
    c.delimiter = QByteArray::fromHex("aaaa");
    QVERIFY(p.configure(c).isEmpty());
    // AA AA AA: the first two bytes end a frame, the third waits for more.
    auto r = p.feed(QByteArray::fromHex("aaaaaa"));
    QCOMPARE(r.frames.size(), 1);
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("aaaa"));
    r = p.feed(QByteArray::fromHex("aa"));
    QCOMPARE(r.frames.size(), 1);
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("aaaa"));
    // The delimiter split over three reads, byte by byte.
    QVERIFY(p.feed(QByteArray::fromHex("01")).frames.isEmpty());
    QVERIFY(p.feed(QByteArray::fromHex("aa")).frames.isEmpty());
    r = p.feed(QByteArray::fromHex("aa02aaaa"));
    QCOMPARE(r.frames.size(), 2);
    QCOMPARE(r.frames[0].data, QByteArray::fromHex("01aaaa"));
    QCOMPARE(r.frames[1].data, QByteArray::fromHex("02aaaa"));
}

void CoreTests::framesNeedPayloadBesideChecksum() {
    FrameParser p;
    ProtocolConfig c;
    c.framing = FramingMode::FixedLength;
    c.frameLength = 4;
    QVERIFY(p.configure(c).isEmpty());
    const auto rejected = [&p](ChecksumMode mode, int length) {
        ProtocolConfig bad;
        bad.framing = FramingMode::FixedLength;
        bad.checksum = mode;
        bad.frameLength = length;
        return p.configure(bad);
    };
    // A frame as long as its checksum has no payload.
    for (const QString &error : {rejected(ChecksumMode::ModbusCrc16, 2), rejected(ChecksumMode::ModbusCrc16, 1),
                                 rejected(ChecksumMode::Sum8, 1), rejected(ChecksumMode::Xor8, 1)}) {
        QVERIFY(!error.isEmpty());
        QVERIFY2(hasCjk(error), qPrintable(error));
    }
    QVERIFY2(rejected(ChecksumMode::ModbusCrc16, 2).contains(QStringLiteral("2")), "length of the checksum is named");
    // The rejected settings did not replace the active 4-byte framing.
    QCOMPARE(p.feed("abcd").frames[0].data, QByteArray("abcd"));
    // One payload byte is enough; without a checksum one byte is a frame.
    QVERIFY(rejected(ChecksumMode::ModbusCrc16, 3).isEmpty());
    QVERIFY(rejected(ChecksumMode::Sum8, 2).isEmpty());
    QVERIFY(rejected(ChecksumMode::Xor8, 2).isEmpty());
    QVERIFY(rejected(ChecksumMode::None, 1).isEmpty());
    QCOMPARE(p.feed("xy").frames.size(), 2);
    // Delimiter framing: a frame holding only the checksum fails the same way.
    c.framing = FramingMode::Delimiter;
    c.delimiter = QByteArray::fromHex("0a");
    for (const ChecksumMode mode : {ChecksumMode::Sum8, ChecksumMode::Xor8}) {
        c.checksum = mode;
        QVERIFY(p.configure(c).isEmpty());
        auto r = feedSettled(p, QByteArray::fromHex("000a"));
        QCOMPARE(r.frameCount, quint64(1));
        QCOMPARE(r.invalidFrames, quint64(1));
        QVERIFY(!r.frames[0].checksumValid);
        r = p.feed(QByteArray::fromHex("05050a"));
        QCOMPARE(r.invalidFrames, quint64(0));
    }
    c.checksum = ChecksumMode::ModbusCrc16;
    QVERIFY(p.configure(c).isEmpty());
    // FF FF is the CRC of an empty payload; it no longer counts as a good frame.
    const auto r = feedSettled(p, QByteArray::fromHex("ffff0a"));
    QCOMPARE(r.frameCount, quint64(1));
    QCOMPARE(r.invalidFrames, quint64(1));

    // A checked delimiter configuration must leave room for a payload byte.
    c.maxFrameBytes = 3;
    QVERIFY(!p.configure(c).isEmpty());
    c.maxFrameBytes = 4;
    QVERIFY(p.configure(c).isEmpty());
    c.checksum = ChecksumMode::None;
    c.maxFrameBytes = 1;
    QVERIFY(p.configure(c).isEmpty());
    QCOMPARE(p.feed(c.delimiter).frameCount, quint64(1));
}

void CoreTests::configurationErrorsAreChinese() {
    FrameParser p;
    QStringList errors;
    ProtocolConfig c;
    c.framing = static_cast<FramingMode>(77);
    errors << p.configure(c);
    c = {};
    c.checksum = static_cast<ChecksumMode>(77);
    errors << p.configure(c);
    c = {};
    c.maxFrameBytes = 0;
    errors << p.configure(c);
    c = {};
    c.checksum = ChecksumMode::Xor8;
    errors << p.configure(c);
    c = {};
    c.framing = FramingMode::Delimiter;
    c.delimiter.clear();
    errors << p.configure(c);
    c.delimiter = "abcd";
    c.maxFrameBytes = 4;
    c.checksum = ChecksumMode::Sum8;
    errors << p.configure(c);
    c = {};
    c.framing = FramingMode::FixedLength;
    c.frameLength = 0;
    errors << p.configure(c);
    c.frameLength = 65537;
    errors << p.configure(c);
    for (const QString &error : errors) {
        QVERIFY(!error.isEmpty());
        QVERIFY2(hasCjk(error), qPrintable(error));
    }
}
void CoreTests::nonexistentPortAndShutdown() {
    SerialChannel channel;
    QSignalSpy errors(&channel, &SerialChannel::errorOccurred);
    QSignalSpy opened(&channel, &SerialChannel::openedChanged);
    SerialConfig c;
    c.portName = QStringLiteral("__dsh_nonexistent_serial_port_23818__");
    channel.open(c);
    QTRY_VERIFY_WITH_TIMEOUT(!errors.isEmpty(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty(), 3000);
    QVERIFY(!channel.isOpen());
    QTemporaryDir recordingDir;
    QVERIFY(recordingDir.isValid());
    const QString unopenedPath = recordingDir.filePath("unopened.bin");
    QSignalSpy recording(&channel, &SerialChannel::recordingChanged);
    channel.startRecording(unopenedPath);
    QTRY_VERIFY_WITH_TIMEOUT(!recording.isEmpty(), 3000);
    QVERIFY(!recording.last()[0].toBool());
    QVERIFY(!QFile::exists(unopenedPath));
    const int count = errors.size();
    channel.send(QByteArray(1024 * 1024 + 1, 'x'));
    QCOMPARE(errors.size(), count + 1);
    QVERIFY(errors.last()[0].toString().contains(QStringLiteral("1 MiB")));
    channel.close();
    // Destruction returns at once; cleanup() checks that the worker, which
    // still has queued work, finishes in the background.
}

void CoreTests::simulatedConnectionFailuresAndGenerations() {
    FakeSerialPort *fake = nullptr;
    SerialChannel channel(nullptr,
        [&fake](QObject *parent) { fake = new FakeSerialPort(parent); return fake; },
        [](QSerialPort &port, const SerialConfig &config) {
            if (config.portName == QStringLiteral("fail")) return QStringLiteral("open failure reason");
            return port.open(QIODevice::ReadWrite) ? QString() : QStringLiteral("fake open failed");
        });
    QVERIFY(fake);
    QSignalSpy opened(&channel, &SerialChannel::openedChanged);
    QSignalSpy errors(&channel, &SerialChannel::errorOccurred);
    QSignalSpy lost(&channel, &SerialChannel::connectionLost);
    SerialConfig config;
    config.portName = QStringLiteral("fail");
    channel.open(config);
    QTRY_COMPARE(opened.size(), 1);
    QTRY_COMPARE(errors.size(), 1);
    QVERIFY(!opened.last()[0].toBool());
    QCOMPARE(errors.last()[0].toString(), QStringLiteral("open failure reason"));
    QVERIFY(lost.isEmpty());
    channel.close();
    channel.close();
    QTest::qWait(50);
    QCOMPARE(opened.size(), 1);

    config.portName = QStringLiteral("fake");
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    opened.clear(); errors.clear();
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] {
        fake->injectError(QSerialPort::TimeoutError, QStringLiteral("recoverable timeout"));
    }, Qt::BlockingQueuedConnection));
    QTRY_COMPARE(errors.size(), 1);
    QCOMPARE(errors.last()[0].toString(), QStringLiteral("recoverable timeout"));
    QVERIFY(channel.isOpen());
    errors.clear();
    QStringList order;
    connect(&channel, &SerialChannel::openedChanged, &channel, [&order](bool open) { if (!open) order.append(QStringLiteral("closed")); });
    connect(&channel, &SerialChannel::connectionLost, &channel, [&order](const QString &) { order.append(QStringLiteral("lost")); });
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] {
        fake->injectError(QSerialPort::ResourceError, QStringLiteral("device removed"));
        fake->injectError(QSerialPort::WriteError, QStringLiteral("secondary error"));
    }, Qt::BlockingQueuedConnection));
    QTRY_COMPARE(lost.size(), 1);
    QTRY_COMPARE(opened.size(), 1);
    QVERIFY(!channel.isOpen());
    QVERIFY(!opened.last()[0].toBool());
    QCOMPARE(lost.last()[0].toString(), QStringLiteral("device removed"));
    QCOMPARE(order, QStringList({QStringLiteral("closed"), QStringLiteral("lost")}));
    QVERIFY(errors.isEmpty());
    channel.close();
    channel.close();
    QTest::qWait(50);
    QCOMPARE(opened.size(), 1);
    QCOMPARE(lost.size(), 1);

    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    opened.clear(); lost.clear(); errors.clear();
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->failNextWrite(); }, Qt::BlockingQueuedConnection));
    channel.send(QByteArray("write test"));
    QTRY_COMPARE(lost.size(), 1);
    QVERIFY(!channel.isOpen());
    QCOMPARE(lost.last()[0].toString(), QStringLiteral("write failure reason"));
    QCOMPARE(opened.size(), 1);
    QVERIFY(errors.isEmpty());

    // A manually requested close must not discard a close notification already
    // queued from a fatal failure; it suppresses the stale lost notification.
    opened.clear();
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty() && opened.last()[0].toBool(), 3000);
    opened.clear(); lost.clear(); errors.clear();
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] {
        fake->injectError(QSerialPort::ReadError, QStringLiteral("read failed"));
    }, Qt::BlockingQueuedConnection));
    channel.close();
    channel.close();
    QTRY_VERIFY_WITH_TIMEOUT(!channel.isOpen(), 3000);
    QTest::qWait(50);
    QCOMPARE(opened.size(), 1);
    QVERIFY(!opened.last()[0].toBool());
    QVERIFY(lost.isEmpty());
    QVERIFY(errors.isEmpty());

    // Old queued errors belong to the previous open generation, not a new
    // connection. A worker barrier guarantees the old signal was enqueued.
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    errors.clear();
    QSignalSpy received(&channel, &SerialChannel::received);
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] {
        fake->injectError(QSerialPort::TimeoutError, QStringLiteral("stale old generation"));
        // These bytes are still in the old driver buffer when reopen drains it.
        const QSignalBlocker noReadyRead(fake);
        fake->injectReceive("old");
    }, Qt::BlockingQueuedConnection));
    opened.clear();
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty() && opened.last()[0].toBool(), 3000);
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->injectReceive("new"); }, Qt::BlockingQueuedConnection));
    QTRY_VERIFY_WITH_TIMEOUT(!received.isEmpty() && qvariant_cast<ReceiveBatch>(received.last()[0]).rxBytes == 6, 3000);
    QCOMPARE(received.size(), 1);
    QCOMPARE(qvariant_cast<ReceiveBatch>(received.first()[0]).raw, QByteArray("new"));
    QVERIFY(errors.isEmpty());
    QVERIFY(lost.isEmpty());
    channel.close();
    QTRY_VERIFY_WITH_TIMEOUT(!channel.isOpen(), 3000);
}

void CoreTests::doubleCloseDeliversPendingReceiveAndTxTotals() {
    FakeSerialPort *fake = nullptr;
    SerialChannel channel(nullptr,
        [&fake](QObject *parent) { fake = new FakeSerialPort(parent); return fake; },
        [](QSerialPort &port, const SerialConfig &) {
            return port.open(QIODevice::ReadWrite) ? QString() : QStringLiteral("fake open failed");
        });
    QVERIFY(fake);
    SerialConfig config;
    config.portName = QStringLiteral("fake");
    QSignalSpy tx(&channel, &SerialChannel::txBytesChanged);
    QSignalSpy received(&channel, &SerialChannel::received);
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->injectReceive(QByteArray("old")); }, Qt::BlockingQueuedConnection));
    const int before = tx.size();
    channel.send(QByteArray("new"));
    QTRY_VERIFY_WITH_TIMEOUT(tx.size() > before, 3000);
    QCOMPARE(tx.last().at(0).toULongLong(), quint64(3));
    QTRY_VERIFY_WITH_TIMEOUT(!received.isEmpty(), 3000);
    QCOMPARE(qvariant_cast<ReceiveBatch>(received.last()[0]).rxBytes, quint64(3));
    // Queue receive and write signals without processing the GUI event queue,
    // then close twice. The current connection's data, count and final close
    // notification must still arrive once.
    QVERIFY(QMetaObject::invokeMethod(fake, [] {}, Qt::BlockingQueuedConnection));
    const int receivedBeforeClose = received.size();
    const int txBeforeClose = tx.size();
    QSignalSpy opened(&channel, &SerialChannel::openedChanged);
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->injectReceive(QByteArray("tail")); }, Qt::BlockingQueuedConnection));
    channel.send(QByteArray("end"));
    QVERIFY(QMetaObject::invokeMethod(fake, [] {}, Qt::BlockingQueuedConnection));
    channel.close();
    channel.close();
    QTRY_VERIFY_WITH_TIMEOUT(!channel.isOpen(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(received.size() > receivedBeforeClose, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(tx.size() > txBeforeClose, 3000);
    QCOMPARE(qvariant_cast<ReceiveBatch>(received.last()[0]).raw, QByteArray("tail"));
    QCOMPARE(qvariant_cast<ReceiveBatch>(received.last()[0]).rxBytes, quint64(7));
    QCOMPARE(tx.last().at(0).toULongLong(), quint64(6));
    QCOMPARE(opened.size(), 1);
    QVERIFY(!opened.last()[0].toBool());
}

namespace {
QString fakeOpen(QSerialPort &port, const SerialConfig &) {
    return port.open(QIODevice::ReadWrite) ? QString() : QStringLiteral("fake open failed");
}
}

void CoreTests::errorsCarryCategoryAndChineseText() {
    FakeSerialPort *fake = nullptr;
    SerialChannel channel(nullptr,
        [&fake](QObject *parent) { fake = new FakeSerialPort(parent); return fake; }, fakeOpen);
    QVERIFY(fake);
    QSignalSpy errors(&channel, &SerialChannel::errorOccurred);
    const auto kind = [&errors](int i) { return qvariant_cast<ErrorKind>(errors[i][1]); };
    const auto text = [&errors](int i) { return errors[i][0].toString(); };

    // Not connected: sending and recording are refused with their own category.
    channel.send(QByteArray("x"));
    QTRY_COMPARE(errors.size(), 1);
    QCOMPARE(kind(0), ErrorKind::Send);
    QVERIFY2(hasCjk(text(0)), qPrintable(text(0)));
    channel.startRecording(QStringLiteral("unused.bin"));
    QTRY_COMPARE(errors.size(), 2);
    QCOMPARE(kind(1), ErrorKind::Recording);
    QVERIFY2(hasCjk(text(1)), qPrintable(text(1)));
    channel.send(QByteArray(1024 * 1024 + 1, 'x'));
    QCOMPARE(errors.size(), 3);
    QCOMPARE(kind(2), ErrorKind::Send);
    QVERIFY2(hasCjk(text(2)), qPrintable(text(2)));

    SerialConfig config;
    config.portName = QStringLiteral("fake");
    config.protocol.framing = FramingMode::Delimiter;
    config.protocol.maxFrameBytes = 4;
    QSignalSpy received(&channel, &SerialChannel::received);
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    errors.clear();
    // An over-long frame is a protocol error; the connection stays usable.
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->injectReceive(QByteArray("123456")); }, Qt::BlockingQueuedConnection));
    QTRY_COMPARE(errors.size(), 1);
    QCOMPARE(kind(0), ErrorKind::Protocol);
    QVERIFY(channel.isOpen());
    // The text is Chinese and names the discarded byte count, which is also
    // carried in the cumulative statistics of the batch.
    QVERIFY2(hasCjk(text(0)), qPrintable(text(0)));
    QVERIFY2(text(0).contains(QStringLiteral("6")), qPrintable(text(0)));
    QTRY_VERIFY_WITH_TIMEOUT(!received.isEmpty(), 3000);
    QCOMPARE(qvariant_cast<ReceiveBatch>(received.last()[0]).discardedBytes, quint64(6));
    QCOMPARE(qvariant_cast<ReceiveBatch>(received.last()[0]).rxBytes, quint64(6));
    // The count is cumulative: later batches keep reporting it.
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->injectReceive(QByteArray("ok\n")); }, Qt::BlockingQueuedConnection));
    QTRY_COMPARE_WITH_TIMEOUT(qvariant_cast<ReceiveBatch>(received.last()[0]).frameCount, quint64(1), 3000);
    QCOMPARE(qvariant_cast<ReceiveBatch>(received.last()[0]).discardedBytes, quint64(6));
    QCOMPARE(errors.size(), 1);
    // A recoverable driver error is a port error.
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] {
        fake->injectError(QSerialPort::TimeoutError, QStringLiteral("recoverable timeout"));
    }, Qt::BlockingQueuedConnection));
    QTRY_COMPARE(errors.size(), 2);
    QCOMPARE(kind(1), ErrorKind::Port);
    // A recording file that cannot be opened is a recording error.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    channel.startRecording(dir.filePath(QStringLiteral("missing/sub/rx.bin")));
    QTRY_COMPARE(errors.size(), 3);
    QCOMPARE(kind(2), ErrorKind::Recording);
    QVERIFY2(hasCjk(text(2)), qPrintable(text(2)));
    QVERIFY(channel.isOpen());
    channel.close();
    QTRY_VERIFY_WITH_TIMEOUT(!channel.isOpen(), 3000);
}

void CoreTests::recordingReachesFileWhileStillRecording() {
    FakeSerialPort *fake = nullptr;
    SerialChannel channel(nullptr,
        [&fake](QObject *parent) { fake = new FakeSerialPort(parent); return fake; }, fakeOpen);
    QVERIFY(fake);
    SerialConfig config;
    config.portName = QStringLiteral("fake");
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("slow.bin"));
    QSignalSpy recording(&channel, &SerialChannel::recordingChanged);
    QSignalSpy errors(&channel, &SerialChannel::errorOccurred);
    channel.startRecording(path);
    QTRY_VERIFY_WITH_TIMEOUT(!recording.isEmpty() && recording.last()[0].toBool(), 3000);
    const auto fileBytes = [&path] {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    // A few bytes from a slow device must not wait in memory until recording stops.
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->injectReceive(QByteArray("slow")); }, Qt::BlockingQueuedConnection));
    QTRY_COMPARE_WITH_TIMEOUT(fileBytes(), QByteArray("slow"), 3000);
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->injectReceive(QByteArray(" data")); }, Qt::BlockingQueuedConnection));
    QTRY_COMPARE_WITH_TIMEOUT(fileBytes(), QByteArray("slow data"), 3000);
    QCOMPARE(recording.size(), 1);  // Still recording.
    QVERIFY(errors.isEmpty());
    channel.close();
    QTRY_VERIFY_WITH_TIMEOUT(recording.size() == 2 && !recording.last()[0].toBool(), 3000);
    QCOMPARE(fileBytes(), QByteArray("slow data"));
}

void CoreTests::batchCarriesWorkerReceiveTime() {
    FakeSerialPort *fake = nullptr;
    SerialChannel channel(nullptr,
        [&fake](QObject *parent) { fake = new FakeSerialPort(parent); return fake; }, fakeOpen);
    QVERIFY(fake);
    SerialConfig config;
    config.portName = QStringLiteral("fake");
    QSignalSpy received(&channel, &SerialChannel::received);
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    const qint64 before = QDateTime::currentMSecsSinceEpoch();
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->injectReceive(QByteArray("first")); }, Qt::BlockingQueuedConnection));
    const qint64 after = QDateTime::currentMSecsSinceEpoch();
    // Bytes added to the same pending batch later do not move its time, and
    // neither does a GUI thread that is slow to pick the batch up.
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { QThread::msleep(30); fake->injectReceive(QByteArray("+more")); }, Qt::BlockingQueuedConnection));
    QThread::msleep(150);
    QTRY_VERIFY_WITH_TIMEOUT(!received.isEmpty(), 3000);
    const auto batch = qvariant_cast<ReceiveBatch>(received.first()[0]);
    QVERIFY(batch.raw.startsWith("first"));
    QVERIFY2(batch.receivedAtMs >= before && batch.receivedAtMs <= after,
             qPrintable(QStringLiteral("%1 not in [%2, %3]").arg(batch.receivedAtMs).arg(before).arg(after)));
    channel.close();
    QTRY_VERIFY_WITH_TIMEOUT(!channel.isOpen(), 3000);
}

void CoreTests::framesCarryTheReadThatCompletedThem() {
    FakeSerialPort *fake = nullptr;
    SerialChannel channel(nullptr,
        [&fake](QObject *parent) { fake = new FakeSerialPort(parent); return fake; }, fakeOpen);
    QVERIFY(fake);
    SerialConfig config;
    config.portName = QStringLiteral("fake");
    config.protocol.framing = FramingMode::Delimiter;
    config.protocol.delimiter = "\n";
    QList<ParsedFrame> seen;
    connect(&channel, &SerialChannel::received, &channel, [&](const ReceiveBatch &batch) { seen += batch.frames; });
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    // The first frame starts in one read and ends in a later one, within one batch.
    const qint64 start = QDateTime::currentMSecsSinceEpoch();
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] {
        fake->injectReceive(QByteArray("a1\nb"));
        QThread::msleep(25);
        fake->injectReceive(QByteArray("2\n"));
    }, Qt::BlockingQueuedConnection));
    const qint64 end = QDateTime::currentMSecsSinceEpoch();
    QTRY_COMPARE_WITH_TIMEOUT(seen.size(), 2, 3000);
    QCOMPARE(seen[0].data, QByteArray("a1\n"));
    QCOMPARE(seen[1].data, QByteArray("b2\n"));
    QVERIFY(seen[0].receivedAtMs >= start && seen[1].receivedAtMs <= end);
    QVERIFY2(seen[1].receivedAtMs - seen[0].receivedAtMs >= 20,
             qPrintable(QStringLiteral("%1 -> %2").arg(seen[0].receivedAtMs).arg(seen[1].receivedAtMs)));
    channel.close();
    QTRY_VERIFY_WITH_TIMEOUT(!channel.isOpen(), 3000);
}

void CoreTests::lineSettingsChangeWhileOpen() {
    FakeSerialPort *fake = nullptr;
    QList<SerialConfig> applied;
    QMutex appliedMutex;
    SerialChannel channel(nullptr,
        [&fake](QObject *parent) { fake = new FakeSerialPort(parent); return fake; }, fakeOpen,
        [&](QSerialPort &, const SerialConfig &c) {
            const QMutexLocker lock(&appliedMutex);
            applied.append(c);
            return c.baudRate == 7 ? QStringLiteral("unsupported baud rate") : QString();
        });
    QVERIFY(fake);
    QSignalSpy results(&channel, &SerialChannel::settingsApplied);
    QSignalSpy opened(&channel, &SerialChannel::openedChanged);
    QSignalSpy errors(&channel, &SerialChannel::errorOccurred);
    SerialConfig config;
    config.portName = QStringLiteral("fake");
    config.baudRate = 9600;

    // A closed port reports its (default) settings with an error.
    channel.applySettings(config);
    QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 3000);
    QVERIFY(!results.last()[1].toString().isEmpty());

    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    SerialConfig changed = config;
    changed.portName = QStringLiteral("ignored");
    changed.baudRate = 115200;
    changed.parity = QSerialPort::EvenParity;
    changed.flowControl = FlowControl::RtsCts;
    channel.applySettings(changed);
    QTRY_COMPARE_WITH_TIMEOUT(results.size(), 2, 3000);
    auto now = qvariant_cast<SerialConfig>(results.last()[0]);
    QVERIFY(results.last()[1].toString().isEmpty());
    QCOMPARE(now.portName, QStringLiteral("fake"));
    QCOMPARE(now.baudRate, 115200);
    QCOMPARE(now.parity, QSerialPort::EvenParity);
    QCOMPARE(now.flowControl, FlowControl::RtsCts);

    // A rejected change restores the settings in effect and reports them.
    SerialConfig bad = now;
    bad.baudRate = 7;
    channel.applySettings(bad);
    QTRY_COMPARE_WITH_TIMEOUT(results.size(), 3, 3000);
    now = qvariant_cast<SerialConfig>(results.last()[0]);
    QCOMPARE(results.last()[1].toString(), QStringLiteral("unsupported baud rate"));
    QCOMPARE(now.baudRate, 115200);
    {
        const QMutexLocker lock(&appliedMutex);
        QCOMPARE(applied.size(), 3);
        QCOMPARE(applied.last().baudRate, 115200);
    }
    // The connection stayed up and no separate port error was raised.
    QCOMPARE(opened.size(), 1);
    QVERIFY(channel.isOpen());
    QCOMPARE(errors.size(), 0);
    channel.close();
    QTRY_VERIFY_WITH_TIMEOUT(!channel.isOpen(), 3000);
}

// A damaged last frame is not held back for ever: after a short quiet time
// the worker reports it, and closing reports it at once.
void CoreTests::workerOutputsPendingFrameWhenLineIsQuiet() {
    FakeSerialPort *fake = nullptr;
    SerialChannel channel(nullptr,
        [&fake](QObject *parent) { fake = new FakeSerialPort(parent); return fake; }, fakeOpen);
    QVERIFY(fake);
    SerialConfig config;
    config.portName = QStringLiteral("fake");
    config.protocol.framing = FramingMode::Delimiter;
    config.protocol.delimiter = QByteArray::fromHex("0a");
    config.protocol.checksum = ChecksumMode::Sum8;
    quint64 frames = 0, invalid = 0;
    QList<ParsedFrame> seen;
    connect(&channel, &SerialChannel::received, &channel, [&](const ReceiveBatch &batch) {
        frames = batch.frameCount;
        invalid = batch.invalidFrames;
        seen += batch.frames;
    });
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    // 01 0A | 02 0D 0A in two reads close together is one good frame.
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] {
        fake->injectReceive(QByteArray::fromHex("010a"));
        fake->injectReceive(QByteArray::fromHex("020d0a"));
    }, Qt::BlockingQueuedConnection));
    QTRY_COMPARE_WITH_TIMEOUT(frames, quint64(1), 3000);
    QCOMPARE(invalid, quint64(0));
    QCOMPARE(seen.last().data, QByteArray::fromHex("010a020d0a"));
    // A damaged frame followed by silence appears as a failed frame.
    QSignalSpy delayed(&channel, &SerialChannel::received);
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->injectReceive(QByteArray::fromHex("0102050a")); }, Qt::BlockingQueuedConnection));
    QTRY_COMPARE_WITH_TIMEOUT(frames, quint64(2), 3000);
    QCOMPARE(invalid, quint64(1));
    QCOMPARE(seen.last().data, QByteArray::fromHex("0102050a"));
    QVERIFY(!seen.last().checksumValid);
    QCOMPARE(seen.last().sequence, quint64(2));
    const auto bytes = qvariant_cast<ReceiveBatch>(delayed.first()[0]);
    const auto settled = qvariant_cast<ReceiveBatch>(delayed.last()[0]);
    QCOMPARE(bytes.raw, QByteArray::fromHex("0102050a"));
    QCOMPARE(settled.receivedAtMs, bytes.receivedAtMs);
    // Closing does not lose a frame that is still waiting.
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->injectReceive(QByteArray::fromHex("0102060a")); }, Qt::BlockingQueuedConnection));
    channel.close();
    QTRY_COMPARE_WITH_TIMEOUT(frames, quint64(3), 3000);
    QCOMPARE(invalid, quint64(2));
    QCOMPARE(seen.last().data, QByteArray::fromHex("0102060a"));
    QTRY_VERIFY_WITH_TIMEOUT(!channel.isOpen(), 3000);
}

void CoreTests::closeReportsUnsentBytes() {
    FakeSerialPort *fake = nullptr;
    SerialChannel channel(nullptr,
        [&fake](QObject *parent) { fake = new FakeSerialPort(parent); return fake; }, fakeOpen);
    QVERIFY(fake);
    SerialConfig config;
    config.portName = QStringLiteral("fake");
    QSignalSpy unsent(&channel, &SerialChannel::unsentBytesDiscarded);
    QSignalSpy opened(&channel, &SerialChannel::openedChanged);
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    // Nothing pending: a normal close stays silent.
    channel.close();
    QTRY_VERIFY_WITH_TIMEOUT(!channel.isOpen(), 3000);
    QTest::qWait(50);
    QVERIFY(unsent.isEmpty());

    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(channel.isOpen(), 3000);
    opened.clear();
    QVERIFY(QMetaObject::invokeMethod(fake, [fake] { fake->setUnsentBytes(1234); }, Qt::BlockingQueuedConnection));
    QStringList order;
    connect(&channel, &SerialChannel::openedChanged, &channel, [&order](bool) { order.append(QStringLiteral("closed")); });
    connect(&channel, &SerialChannel::unsentBytesDiscarded, &channel, [&order](quint64) { order.append(QStringLiteral("unsent")); });
    channel.close();
    QTRY_COMPARE(unsent.size(), 1);
    QCOMPARE(unsent.last()[0].toULongLong(), quint64(1234));
    QVERIFY(!channel.isOpen());
    QCOMPARE(order, QStringList({QStringLiteral("closed"), QStringLiteral("unsent")}));
    QTest::qWait(50);
    QCOMPARE(unsent.size(), 1);
}

void CoreTests::destructionDoesNotWaitForBlockedWorker() {
    // Stands in for a driver whose open call does not return.
    QSemaphore entered, release;
    std::atomic<bool> portDestroyed{false};
    QElapsedTimer clock;
    {
        SerialChannel channel(nullptr,
            [&portDestroyed](QObject *parent) {
                auto *port = new FakeSerialPort(parent);
                QObject::connect(port, &QObject::destroyed, [&portDestroyed] { portDestroyed = true; });
                return port;
            },
            [&entered, &release](QSerialPort &port, const SerialConfig &) {
                entered.release();
                release.acquire();
                return port.open(QIODevice::ReadWrite) ? QString() : QStringLiteral("fake open failed");
            });
        QSignalSpy opened(&channel, &SerialChannel::openedChanged);
        SerialConfig config;
        config.portName = QStringLiteral("stuck");
        channel.open(config);
        QVERIFY(entered.tryAcquire(1, 3000));
        // Requests queued behind the stuck call are dropped with the channel.
        channel.send(QByteArray("never sent"));
        channel.close();
        QVERIFY(opened.isEmpty());
        clock.start();
    }
    // The destructor returned while the worker is still inside the open call.
    QVERIFY2(clock.elapsed() < 500, qPrintable(QString::number(clock.elapsed())));
    QCOMPARE(SerialChannel::pendingShutdowns(), 1);
    QVERIFY(!SerialChannel::waitForPendingShutdowns(100));
    QCOMPARE(SerialChannel::pendingShutdowns(), 1);
    QVERIFY(!portDestroyed);
    // Other channels keep working meanwhile.
    {
        FakeSerialPort *fake = nullptr;
        SerialChannel other(nullptr,
            [&fake](QObject *parent) { fake = new FakeSerialPort(parent); return fake; }, fakeOpen);
        SerialConfig config;
        config.portName = QStringLiteral("fake");
        other.open(config);
        QTRY_VERIFY_WITH_TIMEOUT(other.isOpen(), 3000);
    }
    // Once the driver call returns, the worker closes and is released.
    release.release();
    QVERIFY(SerialChannel::waitForPendingShutdowns(5000));
    QCOMPARE(SerialChannel::pendingShutdowns(), 0);
    QVERIFY(portDestroyed);

    // With a running event loop the finished threads are released on their own.
    {
        SerialChannel idle;
    }
    QTRY_COMPARE_WITH_TIMEOUT(SerialChannel::pendingShutdowns(), 0, 3000);
}

void CoreTests::com0comFullDuplex() {
    if (qEnvironmentVariable("MS_TEST_COM0COM") != QStringLiteral("1"))
        QSKIP("Set MS_TEST_COM0COM=1 to test only the CNCA0/CNCB0 virtual pair");
#ifndef Q_OS_WIN
    QSKIP("The com0com integration tests require Windows");
#endif
    if (!hasExpectedCom0comPair()) QSKIP("The named com0com virtual pair is unavailable");
    SerialChannel a, b;
    QSignalSpy aOpen(&a, &SerialChannel::openedChanged), bOpen(&b, &SerialChannel::openedChanged);
    QSignalSpy aErrors(&a, &SerialChannel::errorOccurred), bErrors(&b, &SerialChannel::errorOccurred);
    QSignalSpy aRx(&a, &SerialChannel::received), bRx(&b, &SerialChannel::received);
    SerialConfig ca, cb;
    ca.portName = QStringLiteral("CNCA0");
    cb.portName = QStringLiteral("CNCB0");
    ca.protocol.framing = cb.protocol.framing = FramingMode::Delimiter;
    a.open(ca); b.open(cb);
    QTRY_VERIFY_WITH_TIMEOUT(!aOpen.isEmpty() && !bOpen.isEmpty(), 5000);
    if (!a.isOpen() || !b.isOpen()) {
        const QString reason = QStringLiteral("CNCA0/CNCB0 could not be opened: %1; %2")
            .arg(aErrors.isEmpty() ? QStringLiteral("no A error") : aErrors.last()[0].toString(),
                 bErrors.isEmpty() ? QStringLiteral("no B error") : bErrors.last()[0].toString());
        QSKIP(qPrintable(reason));
    }
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = dir.filePath("received.bin");
    QSignalSpy recordSpy(&b, &SerialChannel::recordingChanged);
    b.startRecording(recording);
    QTRY_VERIFY_WITH_TIMEOUT(!recordSpy.isEmpty() && recordSpy.last()[0].toBool(), 3000);
    a.send("hello\n"); b.send("world\n");
    QTRY_VERIFY_WITH_TIMEOUT(!aRx.isEmpty() && !bRx.isEmpty(), 5000);
    auto framesOf = [](const QSignalSpy &spy) {
        QList<ParsedFrame> frames;
        for (const auto &args : spy) frames.append(qvariant_cast<ReceiveBatch>(args[0]).frames);
        return frames;
    };
    QTRY_VERIFY_WITH_TIMEOUT(!framesOf(aRx).isEmpty() && !framesOf(bRx).isEmpty(), 5000);
    QCOMPARE(framesOf(aRx).first().data, QByteArray("world\n"));
    QCOMPARE(framesOf(bRx).first().data, QByteArray("hello\n"));
    QCOMPARE(framesOf(aRx).first().sequence, quint64(1));
    QCOMPARE(framesOf(bRx).first().sequence, quint64(1));
    b.stopRecording();
    QTRY_VERIFY_WITH_TIMEOUT(recordSpy.size() >= 2 && !recordSpy.last()[0].toBool(), 3000);
    QFile f(recording); QVERIFY(f.open(QIODevice::ReadOnly)); QCOMPARE(f.readAll(), QByteArray("hello\n"));
    a.send("partial");
    QTRY_VERIFY_WITH_TIMEOUT(bRx.size() >= 2, 5000);
    b.close();
    QTRY_VERIFY_WITH_TIMEOUT(!b.isOpen(), 3000);
    b.open(cb);
    QTRY_VERIFY_WITH_TIMEOUT(b.isOpen(), 3000);
    const int before = bRx.size();
    a.send("after\n");
    QTRY_VERIFY_WITH_TIMEOUT(bRx.size() > before, 5000);
    const auto last = qvariant_cast<ReceiveBatch>(bRx.last()[0]);
    QVERIFY(!last.frames.isEmpty());
    QCOMPARE(last.frames.last().data, QByteArray("after\n"));
    QCOMPARE(last.frames.last().sequence, quint64(2));
    a.close(); b.close();
    QTRY_VERIFY_WITH_TIMEOUT(!a.isOpen() && !b.isOpen(), 3000);
}

void CoreTests::com0comDtrDsrFlow() {
#ifndef Q_OS_WIN
    QSKIP("The com0com DTR/DSR integration test requires Windows");
#else
    if (qEnvironmentVariable("MS_TEST_COM0COM") != QStringLiteral("1"))
        QSKIP("Set MS_TEST_COM0COM=1 to test only the CNCA0/CNCB0 virtual pair");
    if (!hasExpectedCom0comPair()) QSKIP("The named com0com virtual pair is unavailable");
    const QString aName = QStringLiteral(R"(\\.\CNCA0)");
    const QString bName = QStringLiteral(R"(\\.\CNCB0)");

    // Exclusively acquire only the identified pair. Prove both ends are
    // openable before exercising the production DTR/DSR mode.
    QSerialPort peer(bName);
    if (!peer.open(QIODevice::ReadWrite))
        QSKIP(qPrintable(QStringLiteral("Cannot acquire virtual CNCB0: %1").arg(peer.errorString())));
    QSerialPort probe(aName);
    if (!probe.open(QIODevice::ReadWrite))
        QSKIP(qPrintable(QStringLiteral("Cannot acquire virtual CNCA0: %1").arg(probe.errorString())));
    probe.close();

    SerialChannel channel;
    QSignalSpy opened(&channel, &SerialChannel::openedChanged);
    QSignalSpy errors(&channel, &SerialChannel::errorOccurred);
    QSignalSpy received(&channel, &SerialChannel::received);
    QSignalSpy tx(&channel, &SerialChannel::txBytesChanged);
    SerialConfig config;
    config.portName = QStringLiteral("CNCA0");  // Same name that the port selector supplies.
    config.flowControl = ms::FlowControl::DtrDsr;
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty(), 3000);
    QVERIFY2(channel.isOpen(), qPrintable(errors.isEmpty() ? QStringLiteral("DTR/DSR open failed without error") : errors.last()[0].toString()));

    // The peer's DSR is wired to the production channel's DTR.
    QTRY_VERIFY_WITH_TIMEOUT(peer.pinoutSignals().testFlag(QSerialPort::DataSetReadySignal), 3000);
    QVERIFY2(peer.setDataTerminalReady(false), qPrintable(peer.errorString()));
    // DSR is now low on A. Incoming traffic must still be delivered to A.
    const QByteArray inbound("receive-while-dsr-low");
    QCOMPARE(peer.write(inbound), qint64(inbound.size()));
    auto rawReceived = [&] {
        QByteArray data;
        for (const auto &args : received) data += qvariant_cast<ReceiveBatch>(args[0]).raw;
        return data;
    };
    QTRY_VERIFY_WITH_TIMEOUT(rawReceived().contains(inbound), 3000);

    const QByteArray blocked("dsr-gated-marker");
    channel.send(blocked);
    QTRY_VERIFY_WITH_TIMEOUT(!tx.isEmpty() && tx.last()[0].toULongLong() >= quint64(blocked.size()), 3000);
    QTest::qWait(400);
    QVERIFY2(peer.readAll().isEmpty(), "Data arrived at the peer while its DTR (A DSR) was low");
    QVERIFY2(peer.setDataTerminalReady(true), qPrintable(peer.errorString()));
    QByteArray transmitted;
    QTRY_VERIFY_WITH_TIMEOUT((transmitted += peer.readAll()).size() >= blocked.size(), 3000);
    QCOMPARE(transmitted, blocked);

    channel.close();
    QTRY_VERIFY_WITH_TIMEOUT(!channel.isOpen(), 3000);
    QVERIFY2(peer.setDataTerminalReady(false), qPrintable(peer.errorString()));
    opened.clear();
    config.flowControl = ms::FlowControl::None;
    channel.open(config);
    QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty(), 3000);
    QVERIFY2(channel.isOpen(), qPrintable(errors.isEmpty() ? QStringLiteral("No-flow reconnect failed") : errors.last()[0].toString()));
    const QByteArray unrestricted("no-flow-marker");
    channel.send(unrestricted);
    QByteArray noFlowData;
    QTRY_VERIFY_WITH_TIMEOUT((noFlowData += peer.readAll()).size() >= unrestricted.size(), 3000);
    QCOMPARE(noFlowData, unrestricted);
    channel.close();
    QTRY_VERIFY_WITH_TIMEOUT(!channel.isOpen(), 3000);
#endif
}
QTEST_GUILESS_MAIN(CoreTests)
#include "coretests.moc"
