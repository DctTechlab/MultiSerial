#pragma once

#include <QHash>
#include <QObject>
#include <QString>

namespace ui {
class PortAliases final : public QObject {
    Q_OBJECT
public:
    QString aliasFor(const QString &portName) const;
    void setAlias(const QString &portName, const QString &alias);
signals:
    void aliasChanged(const QString &portName);
private:
    QHash<QString, QString> m_names;
};

PortAliases &portAliases();
QString normalizePortAlias(const QString &alias);
}
