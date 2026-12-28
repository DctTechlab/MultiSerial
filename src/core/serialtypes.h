#pragma once

#include <QByteArray>
#include <QList>
#include <QMetaType>
#include <QSerialPort>
#include <QString>

namespace ms {
enum class FramingMode { Raw, Delimiter, FixedLength };
enum class ChecksumMode { None, ModbusCrc16, Sum8, Xor8 };
enum class FlowControl { None, RtsCts, XonXoff, DtrDsr };
// Category carried with every reported error. Only Send errors concern
// periodic sending; the others are shown without stopping it.
enum class ErrorKind { Port, Send, Protocol, Recording };

struct ProtocolConfig {
    FramingMode framing = FramingMode::Raw;
    QByteArray delimiter = "\n";
    int frameLength = 16;
    ChecksumMode checksum = ChecksumMode::None;
    int maxFrameBytes = 65536;
};
struct SerialConfig {
    QString portName;
    qint32 baudRate = 115200;
    QSerialPort::DataBits dataBits = QSerialPort::Data8;
    QSerialPort::Parity parity = QSerialPort::NoParity;
    QSerialPort::StopBits stopBits = QSerialPort::OneStop;
    FlowControl flowControl = FlowControl::None;
    ProtocolConfig protocol;
};
struct ParsedFrame {
    // Original bytes, including the checksum and (when configured) delimiter.
    QByteArray data;
    bool checksumValid = true;
    bool checksumChecked = false;
    quint64 sequence = 0;
    // Wall-clock time (ms since epoch) of the read that completed the frame.
    // Frames completed by the same read share it. 0 when unknown.
    qint64 receivedAtMs = 0;
};
struct ReceiveBatch {
    QByteArray raw;
    QList<ParsedFrame> frames;
    // Counters are cumulative over the SerialChannel lifetime, even across reopen.
    quint64 rxBytes = 0;
    quint64 frameCount = 0;
    quint64 invalidFrames = 0;
    // Bytes the frame parser discarded because no frame end was found within
    // the size limit. Cumulative like the counters above.
    quint64 discardedBytes = 0;
    // Sum of bytes omitted from raw and frame displays. This is not a
    // device/transport loss count; the two views can count the same bytes.
    quint64 displayDroppedBytes = 0;
    quint64 rawDroppedBytes = 0;
    quint64 frameDroppedBytes = 0;
    // Wall-clock time (ms since epoch) at which the worker read the first
    // bytes of this batch. 0 when the batch did not come from a worker.
    qint64 receivedAtMs = 0;
};
}
Q_DECLARE_METATYPE(ms::FramingMode)
Q_DECLARE_METATYPE(ms::ChecksumMode)
Q_DECLARE_METATYPE(ms::ErrorKind)
Q_DECLARE_METATYPE(ms::ProtocolConfig)
Q_DECLARE_METATYPE(ms::SerialConfig)
Q_DECLARE_METATYPE(ms::ParsedFrame)
Q_DECLARE_METATYPE(ms::ReceiveBatch)
