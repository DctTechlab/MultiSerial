#include "textlogfile.h"
#include "core/language.h"
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QStringList>
#include <QTimer>

namespace ui {
namespace {
// Files being written right now, by the key below. Used from the GUI thread only.
QHash<QString, const TextLogFile *> &activeLogs() {
    static QHash<QString, const TextLogFile *> logs;
    return logs;
}

// The same file gives the same key whatever spelling the path has.
QString logFileKey(const QString &path) {
    const QFileInfo info(path);
    QString key = info.exists() ? info.canonicalFilePath() : QString();
    if (key.isEmpty()) {
        // Not created yet: resolve the folder, keep the name.
        const QString folder = QFileInfo(info.absolutePath()).canonicalFilePath();
        key = QDir::cleanPath((folder.isEmpty() ? info.absolutePath() : folder) + QLatin1Char('/') + info.fileName());
    }
#ifdef Q_OS_WIN
    key = key.toLower();
#endif
    return key;
}
}

QString hexLogLines(const QByteArray &bytes, const QString &timestamp) {
    QStringList lines;
    for (qsizetype i = 0; i < bytes.size(); i += 16)
        lines.append(QStringLiteral("[%1] RX  %2").arg(timestamp, QString::fromLatin1(bytes.mid(i, 16).toHex(' ').toUpper())));
    return lines.join(QLatin1Char('\n'));
}

TextLogFile::TextLogFile(QObject *parent) : QObject(parent), flushTimer_(new QTimer(this)) {
    flushTimer_->setObjectName(QStringLiteral("textLogFlushTimer"));
    flushTimer_->setInterval(FlushIntervalMs);
    connect(flushTimer_, &QTimer::timeout, this, [this] { flush(); });
}

TextLogFile::~TextLogFile() { stop(); }

QString TextLogFile::activeWriterError(const QString &path) {
    const auto *writer = activeLogs().value(logFileKey(path));
    if (!writer) return {};
    return writer->ownerName_.isEmpty()
        ? ms::localized("该文件正用于持续写入文本日志，请另选文件。", "This file is already open for continuous logging. Choose another file.")
        : ms::localized("该文件正被%1持续写入，请另选文件。", "%1 is already logging to this file. Choose another file.").arg(writer->ownerName_);
}

bool TextLogFile::start(const QString &path, QString *error) {
    stop();
    if (error) error->clear();
    const QString conflict = activeWriterError(path);
    if (!conflict.isEmpty()) {
        if (error) *error = conflict;
        return false;
    }
    file_.setFileName(path);
    if (!file_.open(QIODevice::WriteOnly | QIODevice::Append)) {
        if (error) *error = file_.errorString();
        return false;
    }
    activeKey_ = logFileKey(path);
    activeLogs().insert(activeKey_, this);
    decoder_.resetState();
    stream_.reset();
    // An existing file may end in the middle of a line; new text starts on its own.
    midLine_ = false;
    bool unfinished = false;
    if (file_.size() > 0) {
        QFile existing(path);
        if (existing.open(QIODevice::ReadOnly) && existing.seek(existing.size() - 1)) {
            char last = '\n';
            unfinished = existing.read(&last, 1) == 1 && last != '\n';
        }
    }
    dirty_ = false;
    flushTimer_->start();
    if (unfinished) write(QStringLiteral("\n"));
    if (!file_.isOpen()) {
        if (error) *error = file_.errorString();
        return false;
    }
    return true;
}

void TextLogFile::stop() {
    if (!file_.isOpen()) return;
    flushTimer_->stop();
    if (midLine_) write(QStringLiteral("\n"));
    if (!file_.isOpen()) return;
    const bool ok = file_.flush();
    const QString error = file_.errorString();
    file_.close();
    release();
    dirty_ = false;
    midLine_ = false;
    if (!ok) emit failed(error);
}

void TextLogFile::appendReceived(const QByteArray &bytes, const QString &timestamp, bool hex) {
    if (!file_.isOpen() || bytes.isEmpty()) return;
    if (hex) {
        // HEX lines are whole entries; a partial text line ends first.
        breakReceived();
        appendEntry(hexLogLines(bytes, timestamp));
        return;
    }
    write(stream_.append(decoder_.decode(bytes), timestamp));
}

void TextLogFile::appendEntry(const QString &text) {
    if (!file_.isOpen() || text.isEmpty()) return;
    write((midLine_ ? QStringLiteral("\n") : QString()) + text + QLatin1Char('\n'));
    stream_.interrupt();
}

void TextLogFile::breakReceived() {
    if (file_.isOpen() && midLine_) write(QStringLiteral("\n"));
    decoder_.resetState();
    stream_.reset();
}

bool TextLogFile::flush() {
    if (!file_.isOpen()) return false;
    if (!dirty_) return true;
    dirty_ = false;
    if (file_.flush()) return true;
    fail();
    return false;
}

void TextLogFile::write(const QString &text) {
    if (text.isEmpty()) return;
    const QByteArray utf8 = text.toUtf8();
    if (file_.write(utf8) != utf8.size()) {
        fail();
        return;
    }
    midLine_ = !utf8.endsWith('\n');
    dirty_ = true;
}

void TextLogFile::release() {
    if (activeKey_.isEmpty()) return;
    if (activeLogs().value(activeKey_) == this) activeLogs().remove(activeKey_);
    activeKey_.clear();
}

void TextLogFile::fail() {
    const QString error = file_.errorString();
    flushTimer_->stop();
    file_.close();
    release();
    dirty_ = false;
    midLine_ = false;
    emit failed(error);
}
}
