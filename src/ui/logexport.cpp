#include "logexport.h"
#include "core/language.h"
#include "textlogfile.h"
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextBlock>
#include <QTextDocument>

namespace ui {
namespace {
QString sessionLogDirectory;

QString safeSourceName(QString source) {
    source.replace(QRegularExpression(QStringLiteral("[\\x00-\\x1f<>:\"/\\\\|?*]")), QStringLiteral("_"));
    source = source.trimmed();
    while (source.endsWith(QLatin1Char('.')) || source.endsWith(QLatin1Char(' '))) source.chop(1);
    if (source.isEmpty()) source = QStringLiteral("log");
    return source.left(100);
}

QString initialDirectory() {
    if (!sessionLogDirectory.isEmpty() && QDir(sessionLogDirectory).exists()) return sessionLogDirectory;
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (!documents.isEmpty() && QDir(documents).exists()) return documents;
    return QDir::homePath();
}

QFileDialog::DialogCode runLogDialog(QFileDialog &dialog, const QString &sourceName, const QString &nameSuffix) {
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    const QString logFilter = ms::localized("日志文件 (*.log)", "Log files (*.log)");
    const QString textFilter = ms::localized("文本文件 (*.txt)", "Text files (*.txt)");
    dialog.setNameFilters({logFilter, textFilter, ms::localized("所有文件 (*)", "All files (*)")});
    dialog.setDefaultSuffix(QStringLiteral("log"));
    QObject::connect(&dialog, &QFileDialog::filterSelected, &dialog, [&dialog, logFilter, textFilter](const QString &filter) {
        dialog.setDefaultSuffix(filter == logFilter ? QStringLiteral("log") :
                                filter == textFilter ? QStringLiteral("txt") : QString());
    });
    dialog.setDirectory(initialDirectory());
    const QString name = safeSourceName(sourceName) + nameSuffix + QLatin1Char('_') +
                         QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")) + QStringLiteral(".log");
    dialog.selectFile(name);
    return static_cast<QFileDialog::DialogCode>(dialog.exec());
}
}

QString visibleLogText(const QPlainTextEdit *view) {
    const QTextDocument *document = view->document();
    QString result;
    result.reserve(document->characterCount());
    bool first = true;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        if (!block.isVisible()) continue;
        if (!first) result += QLatin1Char('\n');
        first = false;
        const qsizetype start = result.size();
        result += block.text();
        // Match QTextDocument::toPlainText's conversion of line separators
        // and non-breaking spaces while retaining visible block boundaries.
        for (qsizetype i = start; i < result.size(); ++i) {
            const QChar ch = result.at(i);
            if (ch == QChar::LineSeparator) result[i] = QLatin1Char('\n');
            else if (ch == QChar::Nbsp) result[i] = QLatin1Char(' ');
        }
    }
    return result;
}

bool writeTextLog(const QString &path, const QString &text, QString *error) {
    if (error) error->clear();
    const QString conflict = TextLogFile::activeWriterError(path);
    if (!conflict.isEmpty()) {
        if (error) *error = conflict;
        return false;
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    QByteArray utf8 = text.toUtf8();
    if (!utf8.isEmpty() && !utf8.endsWith('\n')) utf8.append('\n');
    if (file.write(utf8) != utf8.size()) {
        if (error) *error = file.errorString();
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

LogSaveResult saveVisibleLog(QWidget *parent, QPlainTextEdit *view, const QString &sourceName) {
    if (!view) return {LogSaveStatus::Failed, {}, ms::localized("无法读取日志视图。", "The log view could not be read.")};
    // Reception continues while the dialog is open and old lines are evicted,
    // so the text the user asked to save is captured first.
    const QString snapshot = visibleLogText(view);
    QFileDialog dialog(parent, ms::localized("保存可见日志", "Save visible log"));
    dialog.setObjectName(QStringLiteral("logSaveDialog"));
    if (runLogDialog(dialog, sourceName, QString()) != QDialog::Accepted) return {};
    const QStringList files = dialog.selectedFiles();
    if (files.isEmpty() || files.first().isEmpty())
        return {LogSaveStatus::Failed, {}, ms::localized("未选择有效的保存路径。", "Choose a valid path to save the file.")};
    const QString path = files.first();
    QString error;
    if (!writeTextLog(path, snapshot, &error)) return {LogSaveStatus::Failed, path, error};
    sessionLogDirectory = QFileInfo(path).absolutePath();
    return {LogSaveStatus::Saved, path, {}};
}

QString chooseContinuousLogPath(QWidget *parent, const QString &sourceName) {
    QFileDialog dialog(parent, ms::localized("持续写入文本日志（选择已有文件会追加）", "Continuous logging (select an existing file to append)"));
    dialog.setObjectName(QStringLiteral("continuousLogDialog"));
    // The file is appended to, never replaced.
    dialog.setOption(QFileDialog::DontConfirmOverwrite, true);
    if (runLogDialog(dialog, sourceName, QStringLiteral("_text")) != QDialog::Accepted) return {};
    const QStringList files = dialog.selectedFiles();
    if (files.isEmpty() || files.first().isEmpty()) return {};
    sessionLogDirectory = QFileInfo(files.first()).absolutePath();
    return files.first();
}
}
