#pragma once
#include "ui/textlogstream.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QStringDecoder>
#include <deque>

class PortPanel;

namespace mcp {
struct Event {
    qint64 id, ms;
    int channel;
    QString text;
    bool historical = false;
};

// Lifetime is limited to a single grant. Never touches the serial device.
class History final : public QObject {
public:
    History(PortPanel *panel, bool includeView, qint64 &sequence, QObject *parent);
    PortPanel *const channel;
    std::deque<Event> events;
    QJsonObject status() const;

private:
    void append(QString line, qint64 ms, bool historical = false);
    void reset();
    void trim();
    qint64 &sequence_;
    qint64 started_, omitted_ = 0, evicted_ = 0, clears_ = 0;
    qsizetype characters_ = 0;
    QStringDecoder decoder_{QStringDecoder::Utf8};
    ui::TextLogStream stream_;
    bool continuing_ = false;
};

QJsonArray tools();
QJsonObject call(const QList<History *> &histories, const QString &name, const QJsonObject &arguments);
}
