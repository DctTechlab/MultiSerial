#pragma once

#include <QString>

class QWidget;
class QPlainTextEdit;

namespace ui {
enum class LogSaveStatus { Saved, Cancelled, Failed };
struct LogSaveResult {
    LogSaveStatus status = LogSaveStatus::Cancelled;
    QString path;
    QString error;
};

// Non-empty logs receive a final LF; empty logs remain empty.
bool writeTextLog(const QString &path, const QString &text, QString *error = nullptr);
// Text of the blocks that are not hidden by a filter, one line per block.
QString visibleLogText(const QPlainTextEdit *view);
// The saved text is the view's content at the moment of the call, not at
// the moment the dialog is confirmed.
LogSaveResult saveVisibleLog(QWidget *parent, QPlainTextEdit *view, const QString &sourceName);
// Asks where a continuous text log should be appended. Empty when cancelled.
QString chooseContinuousLogPath(QWidget *parent, const QString &sourceName);
}
