#include "quickcommands.h"

namespace ui {
QuickCommands &quickCommands() {
    static QuickCommands commands;
    return commands;
}

QString quickCommandLabel(const QuickCommand &command) {
    static const char *const endings[] = {"", " / CRLF", " / LF", " / CR"};
    QString text = command.text;
    if (text.size() > 48) text = text.left(47) + QChar(0x2026);
    // A single & would be read as a menu mnemonic.
    text.replace(QLatin1Char('&'), QStringLiteral("&&"));
    return QStringLiteral("%1  (%2%3)").arg(text, command.format == 1 ? QStringLiteral("HEX") : QStringLiteral("UTF-8"),
                                           QLatin1String(endings[qBound(0, command.lineEnding, 3)]));
}

QList<QuickCommand> QuickCommands::commands() const {
    return m_commands;
}

bool QuickCommands::canAdd(const QuickCommand &command) const {
    return !command.text.isEmpty() && command.text.size() <= MaxTextLength
        && !m_commands.contains(command) && m_commands.size() < MaxCommands;
}

bool QuickCommands::add(const QuickCommand &command) {
    if (!canAdd(command)) return false;
    m_commands.append(command);
    return true;
}

void QuickCommands::removeAt(int index) {
    if (index < 0 || index >= m_commands.size()) return;
    m_commands.removeAt(index);
}
}
