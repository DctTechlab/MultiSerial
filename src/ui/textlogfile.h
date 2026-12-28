#pragma once

#include "textlogstream.h"
#include <QByteArray>
#include <QFile>
#include <QObject>
#include <QString>
#include <QStringDecoder>

class QTimer;

namespace ui {
// HEX lines as the receive view shows them: 16 bytes per line, each with the
// time and the RX marker.
QString hexLogLines(const QByteArray &bytes, const QString &timestamp);

// Appends a channel's text log to a UTF-8 file as it is produced, in the
// same line format as the receive view. It keeps its own decoding state, so
// the view's line limit, pause and clear do not affect the file.
class TextLogFile final : public QObject {
    Q_OBJECT
public:
    // Buffered text is written out this often while there is new data.
    static constexpr int FlushIntervalMs = 500;

    explicit TextLogFile(QObject *parent = nullptr);
    ~TextLogFile() override;
    // Empty if the path is available for a new writer in this process.
    static QString activeWriterError(const QString &path);
    // Opens the file for appending. Returns false and sets error on failure.
    // A file another TextLogFile is writing is refused: two writers would
    // each keep their own position and overwrite each other's lines.
    bool start(const QString &path, QString *error = nullptr);
    // Who writes this log (for example "通道 2"); named when another log
    // asks for the same file.
    void setOwnerName(const QString &name) { ownerName_ = name; }
    // Writes what is buffered, ends an unfinished line and closes the file.
    void stop();
    bool isActive() const { return file_.isOpen(); }
    QString path() const { return file_.fileName(); }

    // Received bytes, shown as text (UTF-8) or as HEX lines.
    void appendReceived(const QByteArray &bytes, const QString &timestamp, bool hex);
    // A complete entry of its own (TX request, alert, note): one line.
    void appendEntry(const QString &text);
    // Bytes are missing before the next received data: forget partial state.
    void breakReceived();
    // Writes buffered text to the file now. Returns false after a failure.
    bool flush();

signals:
    // A write failed. The file has been closed; nothing more is written.
    void failed(const QString &error);

private:
    void write(const QString &text);
    void fail();
    void release();

    QFile file_;
    // Key of the open file in the table of files being written; empty when stopped.
    QString activeKey_;
    QString ownerName_;
    QTimer *flushTimer_;
    QStringDecoder decoder_{QStringDecoder::Utf8};
    TextLogStream stream_;
    bool midLine_ = false;
    bool dirty_ = false;
};
}
