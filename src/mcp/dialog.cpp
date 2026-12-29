#include "mainwindow.h"
#include "server.h"
#include "core/language.h"
#include "portpanel.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkInterface>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {
class AuthenticationSwitch final : public QCheckBox {
public:
    AuthenticationSwitch() {
        setObjectName("mcpAuthentication");
        setAccessibleName(ms::localized("访问认证", "Access authentication"));
        setCursor(Qt::PointingHandCursor);
        setFixedSize(42, 26);
        setChecked(true);
    }
protected:
    bool hitButton(const QPoint &pos) const override { return rect().contains(pos); }
    void paintEvent(QPaintEvent *) override {
        const auto &c = ui::colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(isChecked() ? (underMouse() ? c.accentHover : c.accent) : c.muted));
        p.drawRoundedRect(QRectF(3, 4, 36, 18), 9, 9);
        p.setBrush(QColor(isChecked() ? c.onAccent : c.surface));
        p.drawEllipse(QPointF(isChecked() ? 30 : 12, 13), 6, 6);
        if (hasFocus()) {
            p.setPen(QPen(QColor(c.focus), 1, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(1, 2, 40, 22), 11, 11);
        }
    }
};
}

void MainWindow::showDiagnostics() {
    using ms::localized;
    QDialog dialog(this);
    dialog.setObjectName("mcpDialog");
    dialog.setWindowTitle(localized("MCP 局域网诊断", "MCP LAN diagnostics"));
    dialog.resize(560, 454);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20,16,20,16);
    layout->setSpacing(10);
    auto *heading = new QLabel;
    heading->setObjectName("mcpHeading");
    layout->addWidget(heading);
    auto *hint = new QLabel;
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *stack = new QStackedWidget;
    layout->addWidget(stack, 1);
    auto *settings = new QWidget;
    auto *form = new QFormLayout(settings);
    form->setContentsMargins(0,4,0,0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    stack->addWidget(settings);
    auto *address = new QComboBox;
    address->setObjectName("mcpAddress");
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp)) continue;
        for (const auto &entry : iface.addressEntries()) {
            const QHostAddress ip = entry.ip();
            if (!ip.isLoopback() && mcp::Server::privateAddress(ip) && address->findData(ip.toString()) < 0)
                address->addItem(ip.toString() + "    " + iface.humanReadableName(), ip.toString());
        }
    }
    address->insertItem(0,localized("127.0.0.1    仅本机", "127.0.0.1    Local only"), "127.0.0.1");
    address->setCurrentIndex(0);
    auto *port = new QSpinBox;
    port->setRange(1024,65535);
    port->setValue(8765);
    auto *endpoint = new QHBoxLayout;
    endpoint->addWidget(address, 1);
    endpoint->addWidget(port);
    form->addRow(localized("网卡及端口","Address / port"), endpoint);

    auto *auth = new AuthenticationSwitch;
    auto *authLabel = new QLabel;
    auto *authRow = new QHBoxLayout;
    authRow->addWidget(auth);
    authRow->addWidget(authLabel);
    authRow->addStretch();
    form->addRow(auth->accessibleName(),authRow);

    auto *list = new QListWidget;
    list->setObjectName("mcpChannels");
    list->setMinimumHeight(92);
    for (auto *panel : m_channels) {
        auto *item = new QListWidgetItem(QStringLiteral("  ") + panel->displayName(), list);
        item->setCheckState(m_diagnostics->shared(panel) ? Qt::Checked : Qt::Unchecked);
        item->setData(Qt::UserRole, panel->channelId());
        if (panel->portName().isEmpty()) item->setFlags(Qt::NoItemFlags);
    }
    form->addRow(localized("共享通道","Channels"), list);
    auto *existing = new QCheckBox(localized("包含当前保留的日志（含筛选隐藏行）","Include current history, including filtered rows"));
    existing->setToolTip(localized("包括本通道切换串口前仍保留的内容。","Includes retained entries from earlier ports in the same channel."));
    form->addRow(QString(), existing);

    auto *details = new QWidget;
    auto *detail = new QFormLayout(details);
    detail->setContentsMargins(0,4,0,0);
    detail->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    stack->addWidget(details);
    const auto copyField = [&](const QString &title, bool secret) {
        auto *field = new QLineEdit;
        field->setReadOnly(true);
        if (secret) field->setEchoMode(QLineEdit::Password);
        auto *button = new QPushButton(localized("复制","Copy"));
        connect(button, &QPushButton::clicked, &dialog, [button,field] {
            QApplication::clipboard()->setText(field->text());
            button->setText(ms::localized("已复制","Copied"));
            QTimer::singleShot(1400,button,[button]{button->setText(ms::localized("复制","Copy"));});
        });
        auto *row = new QHBoxLayout;
        row->addWidget(field,1);
        row->addWidget(button);
        detail->addRow(title,row);
        return field;
    };
    auto *url = copyField(localized("服务地址","MCP URL"),false);
    const int tokenRow = detail->rowCount();
    auto *token = copyField(localized("访问令牌","Bearer token"),true);
    token->setObjectName("mcpToken");
    auto *shared = new QLabel;
    shared->setTextFormat(Qt::PlainText);
    shared->setWordWrap(true);
    detail->addRow(localized("共享通道","Channels"),shared);
    auto *audit = new QListWidget;
    audit->setObjectName("mcpAudit");
    audit->setMinimumHeight(100);
    detail->addRow(localized("最近访问","Recent access"),audit);
    const auto refreshAudit = [&] {
        audit->clear();
        audit->addItems(m_diagnostics->audit());
        if (audit->count() == 0) audit->addItem(localized("等待客户端查询…","Waiting for queries…"));
    };
    connect(m_diagnostics,&mcp::Server::auditChanged,&dialog,refreshAudit);
    auto *status = new QLabel;
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QHBoxLayout;
    buttons->addStretch();
    auto *close = new QPushButton(localized("关闭","Close"));
    auto *toggle = new QPushButton;
    toggle->setObjectName("mcpToggle");
    toggle->setProperty("role","primary");
    buttons->addWidget(close);
    buttons->addWidget(toggle);
    layout->addLayout(buttons);
    connect(close,&QPushButton::clicked,&dialog,&QDialog::accept);
    const auto refresh = [&] {
        const bool on = m_diagnostics->active();
        const bool required = on ? m_diagnostics->requiresAuthentication() : auth->isChecked();
        const bool local = (on ? m_diagnostics->url().host() : address->currentData().toString()) == "127.0.0.1";
        authLabel->setText(required ? localized("已开启 · 需要令牌","On · Token required")
                                    : localized("已关闭 · 仅需服务地址","Off · URL only"));
        QString warning = localized("HTTP 明文传输令牌和日志，仅限可信网络使用。",
                                    "HTTP sends tokens and logs in plain text. Use a trusted network.");
        if (!required) {
            warning = local
                ? localized("访问认证已关闭，本机程序无需令牌即可读取所选日志。","Authentication is off. Local apps can read selected logs without a token.")
                : localized("访问认证已关闭，同网段内能连接此地址的设备均可直接读取所选日志。HTTP 明文传输。",
                            "Authentication is off. Any reachable device on this subnet can read selected logs over unencrypted HTTP.");
        }
        hint->setText(warning + localized("客户端可能将日志发给外部模型。共享将在 1 小时后自动停止。",
                                         " Clients may send logs to external models. Sharing stops after one hour."));
        heading->setText(on ? localized("正在共享 · 只读","Sharing · Read only") : localized("未开启 · 只读","Off · Read only"));
        stack->setCurrentWidget(on ? details : settings);
        toggle->setText(on ? localized("停止共享","Stop sharing") : localized("开启共享","Start sharing"));
        toggle->setEnabled(on || !m_channels.isEmpty());
        url->setText(m_diagnostics->url().toString());
        token->setText(QString::fromLatin1(m_diagnostics->token()));
        detail->setRowVisible(tokenRow,required);
        QStringList names;
        for (auto *panel : m_channels) if (m_diagnostics->shared(panel)) names << panel->displayName();
        shared->setText(names.join("  ·  "));
        refreshAudit();
        if (on) status->setText(required
            ? localized("关闭此窗口后仍会共享。停止共享将立即撤销令牌并清除诊断缓存。","Closing this dialog keeps sharing active. Stop to revoke the token and clear the diagnostic buffer.")
            : localized("客户端只需填写服务地址。关闭窗口后仍会共享，停止共享后将恢复默认认证。","Clients need only the URL. Closing this dialog keeps sharing active. Stopping restores authentication."));
        else if (local && !m_channels.isEmpty())
            status->setText(localized("跨电脑连接时，请将网卡改为与诊断电脑同网段的局域网 IP。","For another computer, choose a LAN adapter on the same subnet as the client."));
        else status->setText(m_channels.isEmpty() ? localized("请先添加串口通道。","Add a serial channel first.") :
            localized("默认仅共享开启后的数据。暂停显示不影响共享，清屏会清除该通道的诊断缓存。","New data only by default. Pause affects the screen only. Clear also removes that channel’s diagnostic history."));
    };
    connect(m_diagnostics,&mcp::Server::activeChanged,&dialog,[&](bool active) {
        if (!active) {
            const QSignalBlocker blocker(auth);
            auth->setChecked(true);
        }
        refresh();
    });
    connect(auth,&QCheckBox::toggled,&dialog,refresh);
    connect(address,&QComboBox::currentIndexChanged,&dialog,refresh);
    connect(toggle,&QPushButton::clicked,&dialog,[&] {
        if (m_diagnostics->active()) { m_diagnostics->stop(); return; }
        QList<PortPanel *> panels;
        for (int i = 0; i < list->count(); ++i) {
            auto *item = list->item(i);
            if (item->checkState() == Qt::Checked)
                for (auto *p : m_channels) if (p->channelId() == item->data(Qt::UserRole).toInt() && !p->portName().isEmpty()) panels << p;
        }
        if (panels.isEmpty() || panels.size() > 8) {
            status->setText(localized("请勾选 1 至 8 个已有端口的通道。","Select 1 to 8 channels with a port."));
            return;
        }
        const auto error = m_diagnostics->start(QHostAddress(address->currentData().toString()), quint16(port->value()),
                                                 panels, existing->isChecked(), auth->isChecked()
                                                     ? mcp::Authentication::Required : mcp::Authentication::Disabled);
        if (!error.isEmpty()) status->setText(error);
    });
    refresh();
    dialog.exec();
}
