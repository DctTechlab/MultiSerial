#pragma once

#include <QList>
#include <QString>

namespace ui {
// A saved send text together with the send format and line ending it needs.
struct QuickCommand {
    QString text;
    int format = 0;      // index in the send format box: 0 UTF-8, 1 HEX
    int lineEnding = 0;  // index in the line ending box: none, CRLF, LF, CR
    bool operator==(const QuickCommand &other) const {
        return text == other.text && format == other.format && lineEnding == other.lineEnding;
    }
};

// All channels share this list for the lifetime of the application.
class QuickCommands final {
public:
    static constexpr int MaxCommands = 30;
    static constexpr int MaxTextLength = 2048;
    QList<QuickCommand> commands() const;
    // False when the text is empty or too long, already saved, or the list is full.
    bool canAdd(const QuickCommand &command) const;
    bool add(const QuickCommand &command);
    void removeAt(int index);
private:
    QList<QuickCommand> m_commands;
};

QuickCommands &quickCommands();
// Menu text for a command, for example "AT+GMR  (UTF-8 / CRLF)".
QString quickCommandLabel(const QuickCommand &command);
}
