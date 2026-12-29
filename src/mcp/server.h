#pragma once
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <QUrl>

class PortPanel;
class QTcpServer;
class QTcpSocket;

namespace mcp {
class History;
enum class Authentication { Required, Disabled };
class Server final : public QObject {
    Q_OBJECT
public:
    explicit Server(QObject *parent = nullptr);
    ~Server() override;
    QString start(const QHostAddress &address, quint16 port,
                  const QList<PortPanel *> &panels, bool includeView,
                  Authentication authentication = Authentication::Required);
    void stop();
    bool active() const { return listener_ != nullptr; }
    bool requiresAuthentication() const { return authentication_ != Authentication::Disabled; }
    QUrl url() const;
    QByteArray token() const { return token_; }
    bool shared(PortPanel *panel) const;
    QStringList audit() const { return audit_; }
    static bool privateAddress(const QHostAddress &address);
signals:
    void activeChanged(bool active);
    void auditChanged();
private:
    void serve(QTcpSocket *socket);
    void record(const QString &peer, const QString &event);
    QTcpServer *listener_ = nullptr;
    QList<History *> histories_;
    Authentication authentication_ = Authentication::Required;
    QByteArray token_;
    QStringList audit_;
    qint64 sequence_ = 0;
    QTimer expiry_;
    int requests_ = 0;
    qint64 second_ = 0;
};
}
