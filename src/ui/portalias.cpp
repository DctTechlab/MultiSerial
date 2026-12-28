#include "portalias.h"

namespace ui {
PortAliases &portAliases() {
    static PortAliases aliases;
    return aliases;
}

QString normalizePortAlias(const QString &alias) {
    QString name = alias;
    for (QChar &ch : name) {
        if (ch.category() == QChar::Other_Control || ch == QChar::LineSeparator || ch == QChar::ParagraphSeparator)
            ch = QLatin1Char(' ');
    }
    return name.trimmed();
}

QString PortAliases::aliasFor(const QString &portName) const {
    return m_names.value(portName.trimmed().toCaseFolded());
}

void PortAliases::setAlias(const QString &portName, const QString &alias) {
    const QString port = portName.trimmed();
    const QString key = port.toCaseFolded();
    if (key.isEmpty()) return;
    const QString name = normalizePortAlias(alias);
    if (m_names.value(key) == name) return;
    if (name.isEmpty())
        m_names.remove(key);
    else
        m_names.insert(key, name);
    emit aliasChanged(port);
}
}
