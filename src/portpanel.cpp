#include "portpanel.h"
#include "ui/language.h"
#include "ui/theme.h"
#include "ui/logexport.h"
#include "ui/portalias.h"
#include "ui/quickcommands.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFileDialog>
#include <QFont>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QScrollArea>
#include <QSerialPortInfo>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QTabBar>
#include <QTextBlock>
#include <QTextCursor>
#include <QFontMetricsF>
#include <QTextDocument>
#include <QTimer>
#include <QStyle>
#include <QVBoxLayout>
#include <algorithm>
#include <limits>

namespace {
enum class CellTone { Text, Success, Danger };
constexpr int CellToneRole = Qt::UserRole + 10;
constexpr int DefaultFieldNumberRole = Qt::UserRole + 11;
constexpr int PortAliasRole = Qt::UserRole + 20;
constexpr int PortBaseTooltipRole = Qt::UserRole + 21;
// Rolling history; a frame under manual inspection can occupy one extra row.
constexpr int FrameCapacity = 500;

QColor cellColor(CellTone tone) {
    const auto &colors = ui::colors();
    switch (tone) {
    case CellTone::Success: return QColor(colors.success);
    case CellTone::Danger: return QColor(colors.danger);
    case CellTone::Text: return QColor(colors.text);
    }
    return QColor(colors.text);
}

void setCellTone(QTableWidgetItem *item, CellTone tone) {
    item->setData(CellToneRole, static_cast<int>(tone));
    item->setForeground(cellColor(tone));
}

QString checksumLabel(CellTone tone) {
    switch (tone) {
    case CellTone::Success: return ms::localized("通过", "Passed");
    case CellTone::Danger: return ms::localized("失败", "Failed");
    default: return ms::localized("未校验", "Not checked");
    }
}

QString connectionLabel(bool open, bool demo) {
    if (!open) return ms::localized("未连接", "Disconnected");
    return demo ? ms::localized("模拟接收", "Simulating") : ms::localized("已连接", "Connected");
}

QString connectionLostText(const QString &reason) {
    return reason.trimmed().isEmpty() ? ms::localized("串口意外断开。", "Serial port disconnected unexpectedly.")
        : ms::localized("串口意外断开：%1", "Serial port disconnected unexpectedly: %1").arg(reason);
}

bool parseHex(QString text, QByteArray *result) {
    text.remove(QRegularExpression(QStringLiteral("\\s+")));
    if (text.isEmpty() || text.size() % 2 != 0 ||
        text.contains(QRegularExpression(QStringLiteral("[^0-9a-fA-F]")))) return false;
    *result = QByteArray::fromHex(text.toLatin1());
    return true;
}
// Time since the previous frame; a dash for the first frame.
QString frameIntervalText(qint64 ms) {
    if (ms < 0) return QStringLiteral("—");
    if (ms < 10000) return QStringLiteral("%1 ms").arg(ms);
    return QStringLiteral("%1 s").arg(double(ms) / 1000.0, 0, 'f', 1);
}

QString preview(const QByteArray &bytes, int limit = 120) {
    return QString::fromLatin1(bytes.left(limit).toHex(' ').toUpper())
        + (bytes.size() > limit ? QStringLiteral(" … (%1 bytes)").arg(bytes.size()) : QString());
}

std::function<QList<PortPanel::PortEntry>()> portLister;
std::function<ms::SerialChannel *(QObject *)> channelFactory;

QList<PortPanel::PortEntry> systemPorts() {
    QList<PortPanel::PortEntry> entries;
    auto ports = QSerialPortInfo::availablePorts();
    std::sort(ports.begin(), ports.end(), [](const auto &a, const auto &b) { return a.portName().localeAwareCompare(b.portName()) < 0; });
    for (const auto &info : ports) {
        QString device = info.description().trimmed();
        const QString maker = info.manufacturer().trimmed();
        if (device.isEmpty()) device = maker;
        QStringList identifiers;
        if (info.hasVendorIdentifier())
            identifiers << QStringLiteral("VID %1").arg(info.vendorIdentifier(), 4, 16, QLatin1Char('0')).toUpper();
        if (info.hasProductIdentifier())
            identifiers << QStringLiteral("PID %1").arg(info.productIdentifier(), 4, 16, QLatin1Char('0')).toUpper();
        const QString usbId = identifiers.join(QStringLiteral(" / "));
        if (device.isEmpty()) device = usbId;
        if (device.isEmpty()) device = ms::localized("未提供设备名称", "Device name unavailable");
        QStringList details{device};
        if (!maker.isEmpty() && !device.contains(maker, Qt::CaseInsensitive)) details << maker;
        if (!usbId.isEmpty() && usbId != device) details << usbId;
        if (!info.serialNumber().isEmpty()) details << ms::localized("序列号 %1", "Serial number %1").arg(info.serialNumber());
        details << info.systemLocation();
        entries.append({info.portName(), device, details.join(QLatin1Char('\n'))});
    }
    return entries;
}

void prepareChildWidgetsForDeletion(QWidget *owner) {
    if (qApp->styleSheet().isEmpty()) return;
    // Qt 6.8.3 caches render rules even for embedded editors, popups and
    // viewports it skips when connecting destroyed() to cache cleanup.
    // A comment-only local sheet opts those children into normal cleanup.
    // Do this at teardown so their appearance during use stays inherited.
    const auto children = owner->findChildren<QWidget *>();
    for (QWidget *child : children) {
        if (!child->testAttribute(Qt::WA_StyleSheet) && child->styleSheet().isEmpty()) {
            child->setStyleSheet(QStringLiteral("/* inherit */"));
            child->ensurePolished();
        }
    }
}

}

PortPanel::PortPanel(int number, QWidget *parent)
    : QWidget(parent), m_number(number), m_channel(channelFactory ? channelFactory(this) : new ms::SerialChannel(this)), m_textLog(nullptr) {
    buildUi();
    m_sendTimer = new QTimer(this);
    m_sendTimer->setObjectName("sendTimer");
    // The coarse default rounds short intervals up to the ~15.6 ms system tick.
    m_sendTimer->setTimerType(Qt::PreciseTimer);
    m_demoTimer = new QTimer(this);
    m_demoTimer->setObjectName("demoTimer");
    m_throttleTimer = new QTimer(this);
    m_throttleTimer->setObjectName("displayThrottleTimer");
    m_throttleTimer->setSingleShot(true);
    m_throttleTimer->setInterval(1000);
    connect(m_throttleTimer, &QTimer::timeout, this, [this] {
        if (!m_throttleNoticePending && !m_throttledRawBytes) return;
        reportDisplayThrottle();
        m_throttleTimer->start();
    });
    m_textLog = new ui::TextLogFile(this);
    connect(m_textLog, &ui::TextLogFile::failed, this, [this](const QString &error) {
        ++m_textLogFailures;
        stopTextLog(QString());
        showError(ms::localized("文本日志写入失败，已停止：%1", "Text logging stopped after a write error: %1").arg(error), ms::ErrorKind::Recording);
    });
    connect(m_textLogButton, &QPushButton::clicked, this, &PortPanel::toggleTextLog);
    // The frame table is filled in when its page is shown.
    m_frames->installEventFilter(this);
    connect(m_sendTimer, &QTimer::timeout, this, &PortPanel::sendData);
    connect(m_demoTimer, &QTimer::timeout, this, &PortPanel::demoTick);
    connect(m_connect, &QPushButton::clicked, this, &PortPanel::toggleConnection);
    connect(this, &PortPanel::stateChanged, this, &PortPanel::updateFocusContext);
    connect(m_port, &QComboBox::currentTextChanged, this, &PortPanel::updatePortSelection);
    // A device change that arrived while typing is applied when typing ends.
    connect(m_port->lineEdit(), &QLineEdit::editingFinished, this, [this] {
        if (!m_portRefreshDeferred) return;
        m_portRefreshDeferred = false;
        refreshPorts(true);
    });
    connect(m_portAliasInput, &QLineEdit::editingFinished, this, &PortPanel::commitPortAlias);
    connect(&ui::portAliases(), &ui::PortAliases::aliasChanged, this, [this](const QString &changedPort) {
        const bool selected = !m_demo && changedPort.compare(portName(), Qt::CaseInsensitive) == 0;
        const bool listed = m_port->findText(changedPort, Qt::MatchFixedString) >= 0;
        if (!selected && !listed) return;
        const QString alias = ui::portAliases().aliasFor(changedPort);
        if (listed) updateAliasModel(changedPort, alias);
        if (selected) {
            applyPortAlias(alias);
            emit stateChanged();
        }
    });
    for (auto *parameter : {m_baud, m_dataBits, m_parity, m_stopBits}) {
        connect(parameter, &QComboBox::currentTextChanged, this, [this] {
            updateChannelHeading();
            emit stateChanged();
        });
    }
    // A choice from a list applies at once; a typed baud rate when editing ends.
    for (auto *parameter : {m_baud, m_dataBits, m_parity, m_stopBits, m_flow})
        connect(parameter, &QComboBox::activated, this, &PortPanel::applyLiveSerialSettings);
    connect(m_baud->lineEdit(), &QLineEdit::editingFinished, this, &PortPanel::applyLiveSerialSettings);
    connect(m_channel, &ms::SerialChannel::settingsApplied, this, &PortPanel::handleSettingsApplied);
    connect(m_channel, &ms::SerialChannel::openedChanged, this, &PortPanel::updateStatus);
    connect(m_channel, &ms::SerialChannel::received, this, &PortPanel::appendBatch);
    connect(m_channel, &ms::SerialChannel::errorOccurred, this, &PortPanel::showError);
    connect(m_channel, &ms::SerialChannel::connectionLost, this, &PortPanel::handleConnectionLost);
    connect(m_channel, &ms::SerialChannel::unsentBytesDiscarded, this, [this](quint64 bytes) {
        const QString text = ms::localized("断开时有 %1 字节未发出，已丢弃。", "Disconnected with %1 unsent bytes. These bytes were discarded.").arg(bytes);
        appendAlertLog(ms::localized("提示", "Notice"), text);
        setNotice(text);
    });
    connect(m_channel, &ms::SerialChannel::txBytesChanged, this, [this](quint64 value) {
        m_tx = value;
        updateCounters();
    });
    connect(m_channel, &ms::SerialChannel::recordingChanged, this, [this](bool active, const QString &path) {
        m_recording = active;
        m_recordingPath = active ? path : QString();
        updateRecordLabels();
        m_record->setIcon(ui::icon(active ? ui::Icon::Stop : ui::Icon::Record,
                                   active ? ui::IconTone::Danger : ui::IconTone::Muted));
        setNotice(active ? ms::localized("正在录制 RX 原始字节：%1", "Recording raw RX bytes to %1").arg(path) : ms::localized("原始录制已停止。", "Raw recording stopped."));
    });
    connect(m_record, &QPushButton::clicked, this, &PortPanel::toggleRecording);
    connect(m_applyProtocol, &QPushButton::clicked, this, &PortPanel::updateProtocol);
    connect(m_framing, &QComboBox::currentIndexChanged, this, [this](int mode) {
        m_delimiter->setEnabled(mode == 1);
        m_frameLength->setEnabled(mode == 2);
        m_checksum->setEnabled(mode != 0);
        if (mode == 0) m_checksum->setCurrentIndex(0);
    });
    connect(m_display, &QComboBox::currentIndexChanged, this, [this] {
        resetReceiveText();
        // The file follows the display format; the new format starts a new line.
        m_textLog->breakReceived();
        emit diagnosticReset();
    });
    connect(m_pause, &QPushButton::toggled, this, [this](bool paused) {
        // While paused the button offers to resume.
        const auto glyph = paused ? ui::Icon::Play : ui::Icon::Pause;
        m_pause->setText(paused ? ms::localized("继续", "Resume") : ms::localized("暂停", "Pause"));
        m_pause->setProperty("_uiIcon", static_cast<int>(glyph));
        m_pause->setIcon(ui::icon(glyph, ui::IconTone::Muted));
        m_receive->setProperty("displayPaused", paused);
        m_receive->viewport()->update();
        if (paused) resetReceiveText();
    });
    connect(m_clearLog, &QPushButton::clicked, this, &PortPanel::clearLog);
    connect(m_saveLog, &QPushButton::clicked, this, &PortPanel::saveLog);
    connect(m_sendButton, &QPushButton::clicked, this, &PortPanel::sendData);
    connect(m_send, &QLineEdit::returnPressed, this, &PortPanel::sendData);
    connect(m_repeat, &QCheckBox::toggled, this, [this](bool enabled) {
        if (!enabled) { m_sendTimer->stop(); return; }
        if (!isOpen()) { const QSignalBlocker b(m_repeat); m_repeat->setChecked(false); showError(ms::localized("请先连接串口。", "Connect a port first.")); return; }
        m_sendTimer->start(m_interval->value());
    });
    // The box reports a value only once editing is finished (keyboard tracking
    // is off), so typing digits does not restart the running period.
    connect(m_interval, &QSpinBox::valueChanged, this, [this](int ms) {
        if (m_sendTimer->isActive() && m_sendTimer->interval() != ms) m_sendTimer->setInterval(ms);
    });
    connect(m_frames, &QTableWidget::itemSelectionChanged, this, [this] {
        m_frameSelectedByUser = selectedFrameRow() >= 0;
        updateFrameNavigation();
        decodeSelectedFrame();
    });
    // Clicking the row initially selected by the table is also an explicit choice.
    connect(m_frames, &QTableWidget::cellClicked, this, [this] {
        m_frameSelectedByUser = selectedFrameRow() >= 0;
    });
    connect(m_previousFrame, &QPushButton::clicked, this, [this] {
        m_frames->selectRow(selectedFrameRow() - 1);
    });
    connect(m_nextFrame, &QPushButton::clicked, this, [this] {
        m_frames->selectRow(selectedFrameRow() + 1);
    });
    connect(m_addField, &QPushButton::clicked, this, &PortPanel::addField);
    connect(m_removeField, &QPushButton::clicked, this, [this] {
        if (m_fields->selectionModel()->isSelected(m_fields->currentIndex()))
            removeFieldRow(m_fields->currentRow());
    });
    connect(m_fields, &QTableWidget::itemSelectionChanged, this, &PortPanel::updateFieldControls);
    connect(m_fields, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (item->column() == 4) return;
        if (item->column() == 0) {
            const QSignalBlocker block(m_fields);
            item->setData(DefaultFieldNumberRole, QVariant());
        }
        decodeSelectedFrame();
    });
    m_delimiter->setEnabled(false);
    m_frameLength->setEnabled(false);
    m_checksum->setEnabled(false);
    updateFieldControls();
    refreshPorts();
    updateStatus(false);
    updateTextLogLabels();
    refreshTheme();
}

PortPanel::~PortPanel() {
    // Close the text log while the controls a failure notice uses still exist.
    m_textLog->stop();
    prepareChildWidgetsForDeletion(this);
}

bool PortPanel::isOpen() const { return m_demo ? m_demoTimer->isActive() : m_channel->isOpen(); }
QString PortPanel::retainedLog() const { return m_receive->toPlainText(); }
QString PortPanel::portName() const { return m_port->currentText().trimmed(); }
QString PortPanel::portTitle() const {
    return m_currentAlias.isEmpty() ? portName() : QStringLiteral("%1 · %2").arg(m_currentAlias, portName());
}
QString PortPanel::displayName() const {
    const QString title = portTitle();
    return ms::localized("通道 %1 · %2", "Channel %1 · %2").arg(m_number).arg(title.isEmpty() ? ms::localized("未选择端口", "No port selected") : title);
}
QString PortPanel::deviceDescription() const {
    return m_demo ? ms::localized("模拟串口", "Simulated port") : m_portDescription->text();
}
QString PortPanel::connectionDescription() const {
    const QStringList parity{"N", "O", "E", "M", "S"};
    return QStringLiteral("%1 · %2%3%4")
        .arg(m_baud->currentText(), m_dataBits->currentText(), parity.value(m_parity->currentIndex()), m_stopBits->currentText());
}

void PortPanel::applyPortAlias(const QString &alias) {
    m_currentAlias = alias;
    m_aliasEditingPort = portName();
    m_aliasEditingDemo = m_demo;
    const QSignalBlocker block(m_portAliasInput);
    m_portAliasInput->setText(alias);
    m_portAliasInput->setEnabled(!m_aliasEditingPort.isEmpty());
    updateAliasTooltip();
    updateChannelHeading();
}

void PortPanel::updateAliasTooltip() {
    m_portAliasInput->setToolTip(m_demo
        ? ms::localized("仅对当前模拟通道生效。按回车或移开焦点应用，清空可移除。", "Applies to this demo channel. Press Enter or leave the field to apply. Clear it to remove the alias.")
        : ms::localized("别名仅在本次运行有效，同一 COM 口的通道共用别名。按回车或移开焦点应用，清空可移除。", "Channels using this COM port share its alias for this session. Press Enter or leave the field to apply. Clear it to remove the alias."));
}

void PortPanel::reloadPortAlias() {
    const QString port = portName();
    applyPortAlias(port.isEmpty() ? QString()
        : m_demo ? m_demoAliases.value(port.toCaseFolded()) : ui::portAliases().aliasFor(port));
}

void PortPanel::updateAliasModel(const QString &port, const QString &alias) {
    const QString currentText = m_port->currentText();
    const int currentIndex = m_port->currentIndex();
    const QSignalBlocker block(m_port);
    const QSignalBlocker editorBlock(m_port->lineEdit());
    for (int row = 0; row < m_port->count(); ++row) {
        const QString rawPort = m_port->itemText(row);
        if (rawPort.compare(port, Qt::CaseInsensitive) != 0) continue;
        m_port->setItemData(row, alias, PortAliasRole);
        QVariant base = m_port->itemData(row, PortBaseTooltipRole);
        if (!base.isValid()) {
            base = m_port->itemData(row, Qt::ToolTipRole).toString();
            m_port->setItemData(row, base, PortBaseTooltipRole);
        }
        const QString description = base.toString();
        const QString title = alias.isEmpty() ? rawPort : QStringLiteral("%1 · %2").arg(alias, rawPort);
        const QString tooltip = QStringLiteral("<qt>%1%2</qt>").arg(title.toHtmlEscaped(),
            description.isEmpty() ? QString() : QStringLiteral("<br>%1").arg(description.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"))));
        m_port->setItemData(row, tooltip, Qt::ToolTipRole);
        if (rawPort.compare(currentText.trimmed(), Qt::CaseInsensitive) == 0) {
            m_port->setToolTip(tooltip);
            m_portDescription->setToolTip(tooltip);
        }
    }
    // QComboBox can refresh an editable value when its model data changes;
    // alias metadata must never replace an in-progress raw port entry.
    if (m_port->currentIndex() != currentIndex) m_port->setCurrentIndex(currentIndex);
    if (m_port->currentText() != currentText) m_port->setEditText(currentText);
    m_port->view()->viewport()->update();
}

void PortPanel::commitPortAlias() {
    const QString port = m_aliasEditingPort;
    if (port.isEmpty() || m_aliasEditingDemo != m_demo
        || port.compare(portName(), Qt::CaseInsensitive) != 0) {
        reloadPortAlias();
        return;
    }
    const QString alias = ui::normalizePortAlias(m_portAliasInput->text());
    if (alias == m_currentAlias) {
        applyPortAlias(alias);
        return;
    }
    if (m_demo) {
        const QString key = port.toCaseFolded();
        if (alias.isEmpty()) m_demoAliases.remove(key);
        else m_demoAliases.insert(key, alias);
        applyPortAlias(alias);
        emit stateChanged();
        return;
    }
    ui::portAliases().setAlias(port, alias);
    // Normally the store's synchronous aliasChanged signal refreshed this
    // cache already. Keep the editor normalized even for unchanged store data.
    if (m_currentAlias != alias) {
        updateAliasModel(port, alias);
        applyPortAlias(alias);
        emit stateChanged();
    }
}

void PortPanel::editPortAlias() {
    if (m_logFocus) return;
    m_toggleInspector->setChecked(true);
    updateInspectorPlacement();
    m_inspector->show();
    m_inspectorTabs->setCurrentIndex(0);
    const auto focusEditor = [this] {
        if (m_logFocus || !m_inspector->isVisible()) return;
        m_connectionScroll->ensureWidgetVisible(m_portAliasInput, 8, 8);
        if (m_portAliasInput->isEnabled()) {
            m_portAliasInput->setFocus(Qt::ShortcutFocusReason);
            m_portAliasInput->selectAll();
        } else {
            m_port->setFocus(Qt::ShortcutFocusReason);
        }
    };
    focusEditor();
    QTimer::singleShot(0, this, focusEditor);
}

void PortPanel::setInspectorVisible(bool visible) { m_toggleInspector->setChecked(visible); }

void PortPanel::showPreviewPage(bool protocol) {
    m_sessionTabs->setCurrentIndex(protocol ? 1 : 0);
    m_inspectorTabs->setCurrentIndex(protocol ? 1 : 0);
}

QString PortPanel::alertLabel() const {
    return m_alertText.isEmpty() ? QString() : ms::localized("连接中断", "Connection lost");
}

void PortPanel::appendLogMarker(const QString &entry) {
    appendLogEntry(entry);
}

void PortPanel::appendAlertLog(const QString &kind, const QString &text) {
    QString line = text;
    line.replace(QLatin1Char('\r'), QLatin1Char(' '));
    line.replace(QLatin1Char('\n'), QLatin1Char(' '));
    appendLogEntry(QStringLiteral("[%1] %2  %3")
        .arg(QDateTime::currentDateTime().toString("HH:mm:ss.zzz"), kind, line));
}

void PortPanel::setAlert(const QString &text) {
    if (m_alertText == text) return;
    m_alertText = text;
    m_status->setText(alertLabel());
    m_status->setProperty("severity", "error");
    m_status->setToolTip(QStringLiteral("<qt>%1<br>%2</qt>").arg(portTitle().toHtmlEscaped(), text.toHtmlEscaped()));
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
    m_status->update();
    // Alerts are independent log entries even while ordinary display is paused.
    appendAlertLog(ms::localized("告警", "Alert"), text);
    setNotice(text, true);
    emit stateChanged();
}

void PortPanel::clearAlert(const QString &notice, bool logRecovery) {
    if (m_alertText.isEmpty()) return;
    m_disconnectReason.clear();
    m_alertText.clear();
    m_status->setText(connectionLabel(isOpen(), m_demo));
    m_status->setProperty("severity", QString());
    m_status->setToolTip({});
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
    m_status->update();
    if (logRecovery) appendAlertLog(ms::localized("恢复", "Recovered"), notice);
    setNotice(notice);
    emit stateChanged();
}

void PortPanel::handleConnectionLost(const QString &reason) {
    if (m_userDisconnectRequested) return;
    m_sendTimer->stop();
    m_repeat->setChecked(false);
    if (m_demo) {
        m_demoTimer->stop();
        updateStatus(false);
    }
    m_disconnectReason = reason;
    setAlert(connectionLostText(reason));
}

void PortPanel::updateChannelHeading() {
    const QString title = portTitle();
    m_sessionTitle->setText(title.isEmpty() ? ms::localized("当前通道", "Current channel") : title);
    m_sessionTitle->setToolTip(title.isEmpty() ? QString() : QStringLiteral("<qt>%1</qt>").arg(title.toHtmlEscaped()));
    const QString device = deviceDescription();
    m_sessionDevice->setText(device);
    m_sessionDevice->setVisible(!device.isEmpty());
    m_sessionDevice->setToolTip(m_portDescription->toolTip().isEmpty() ? device : m_portDescription->toolTip());
    m_serialDescription->setText(connectionDescription());
    if (!m_alertText.isEmpty())
        m_status->setToolTip(QStringLiteral("<qt>%1<br>%2</qt>").arg(title.toHtmlEscaped(), m_alertText.toHtmlEscaped()));
}

void PortPanel::refreshTheme() {
    for (auto *control : findChildren<QPushButton *>()) {
        const QVariant glyph = control->property("_uiIcon");
        if (!glyph.isValid()) continue;
        auto icon = static_cast<ui::Icon>(glyph.toInt());
        const auto role = control->property("role").toString();
        auto tone = role == QStringLiteral("primary") ? ui::IconTone::OnAccent
            : role == QStringLiteral("danger") ? ui::IconTone::Danger
            : role == QStringLiteral("quiet") ? ui::IconTone::Muted : ui::IconTone::Button;
        if (control == m_record) {
            icon = m_recording ? ui::Icon::Stop : ui::Icon::Record;
            tone = m_recording ? ui::IconTone::Danger : ui::IconTone::Muted;
        } else if (control == m_textLogButton) {
            icon = m_textLog->isActive() ? ui::Icon::Stop : ui::Icon::Terminal;
            tone = m_textLog->isActive() ? ui::IconTone::Danger : ui::IconTone::Muted;
        } else if (control == m_connect) {
            icon = role == QStringLiteral("primary") ? ui::Icon::Plug : ui::Icon::Close;
        }
        control->setIcon(ui::icon(icon, tone));
    }
    for (auto *label : findChildren<QLabel *>()) {
        const QVariant glyph = label->property("_uiIcon");
        if (!glyph.isValid()) continue;
        const int size = label->property("_uiIconSize").toInt();
        label->setPixmap(ui::icon(static_cast<ui::Icon>(glyph.toInt()), ui::IconTone::Muted).pixmap(size, size));
    }
    m_sessionTabs->setTabIcon(0, ui::icon(ui::Icon::Terminal, ui::IconTone::Muted));
    m_sessionTabs->setTabIcon(1, ui::icon(ui::Icon::Protocol, ui::IconTone::Muted));
    for (auto *view : {m_frames, m_fields}) {
        const QSignalBlocker block(view);
        const int column = view == m_frames ? FrameCheckColumn : 4;
        for (int row = 0; row < view->rowCount(); ++row) {
            if (auto *item = view->item(row, column))
                item->setForeground(cellColor(static_cast<CellTone>(item->data(CellToneRole).toInt())));
        }
        view->viewport()->update();
    }
    for (auto *indicator : {m_status, m_notice}) {
        indicator->style()->unpolish(indicator);
        indicator->style()->polish(indicator);
        indicator->update();
    }
    m_receive->viewport()->update();
}

void PortPanel::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() != QEvent::LanguageChange || !m_textLog) return;
    ms::translateUi(this);
    retranslateView();
    refreshLanguageState();
}

void PortPanel::refreshLanguageState() {
    const bool opened = isOpen();
    m_connect->setText(opened ? ms::localized("断开连接", "Disconnect") : ms::localized("连接串口", "Connect"));
    m_connect->setAccessibleName(m_connect->text());
    m_status->setText(!m_alertText.isEmpty() ? alertLabel() : m_connecting
        ? ms::localized("正在连接", "Connecting") : connectionLabel(opened, m_demo));
    if (!m_alertText.isEmpty()) {
        const QString oldAlert = m_alertText;
        m_alertText = connectionLostText(ms::translatedCaption(m_disconnectReason));
        QString notice = m_notice->text();
        if (notice == oldAlert) notice = m_alertText;
        else {
            for (const auto &prefix : {QStringLiteral("\n当前告警："), QStringLiteral("\nCurrent alert: ")}) {
                if (!notice.endsWith(prefix + oldAlert)) continue;
                notice.chop(prefix.size() + oldAlert.size());
                notice += ms::localized("\n当前告警：%1", "\nCurrent alert: %1").arg(m_alertText);
                break;
            }
        }
        m_notice->setText(notice);
        m_notice->setToolTip(notice);
    }
    updateAliasTooltip();
    updateChannelHeading();
    updateFullscreenLabels();
    updateRecordLabels();
    updateTextLogLabels();
    updateFocusContext();
    {
        const QSignalBlocker block(m_frames);
        for (int row = 0; row < m_frames->rowCount(); ++row) {
            if (auto *item = m_frames->item(row, FrameCheckColumn))
                item->setText(checksumLabel(static_cast<CellTone>(item->data(CellToneRole).toInt())));
        }
    }
    {
        const QSignalBlocker block(m_fields);
        for (int row = 0; row < m_fields->rowCount(); ++row) {
            auto *name = m_fields->item(row, 0);
            const QVariant number = name->data(DefaultFieldNumberRole);
            if (number.isValid()) name->setText(ms::localized("字段 %1", "Field %1").arg(number.toInt()));
        }
    }
    decodeSelectedFrame();
    m_receive->viewport()->update();
    emit stateChanged();
}

void PortPanel::updateFullscreenLabels() {
    m_channelFullscreen->setText(m_logFocus ? ms::localized("退出全屏", "Exit full screen") : ms::localized("全屏", "Full screen"));
    m_channelFullscreen->setAccessibleName(m_logFocus ? ms::localized("退出全屏", "Exit full screen")
        : ms::localized("全屏查看当前通道日志", "View this channel's log in full screen"));
    m_channelFullscreen->setToolTip(m_logFocus ? ms::localized("退出全屏（Esc 或 F11）", "Exit full screen (Esc or F11)")
        : ms::localized("全屏查看当前通道日志（F11）", "View this channel's log in full screen (F11)"));
}

void PortPanel::updateRecordLabels() {
    setToolLabel(m_record, m_recording ? ms::localized("停止录制", "Stop recording") : ms::localized("录制", "Record"));
    m_record->setAccessibleName(m_recording ? ms::localized("停止录制原始字节", "Stop raw recording")
        : ms::localized("录制原始字节", "Record raw bytes"));
    m_record->setToolTip(m_recording ? ms::localized("停止录制原始字节：%1", "Stop raw recording: %1").arg(m_recordingPath)
        : ms::localized("将接收到的原始字节录制到文件", "Record raw received bytes to a file"));
}

void PortPanel::updateTextLogLabels() {
    const bool active = m_textLog->isActive();
    setToolLabel(m_textLogButton, active ? ms::localized("停止写入", "Stop logging") : ms::localized("持续日志", "Text log"));
    m_textLogButton->setAccessibleName(active ? ms::localized("停止持续写入文本日志", "Stop continuous text logging")
        : ms::localized("持续写入文本日志", "Continuously write a text log"));
    m_textLogButton->setToolTip(active ? ms::localized("停止写入文本日志：%1", "Stop writing the text log: %1").arg(m_textLog->path())
        : ms::localized("将带时间和收发标记的文本追加到 UTF-8 文件。写入不受 %1 行显示上限、暂停和清屏影响。",
                        "Append timestamped RX/TX entries to a UTF-8 file. Logging continues when the view is paused, cleared, or reaches its %1-line limit.")
              .arg(ui::TextLogStream::MaxDisplayBlocks));
}

void PortPanel::setLogFocus(bool enabled) {
    if (m_logFocus == enabled) return;
    m_logFocus = enabled;
    const auto icon = enabled ? ui::Icon::ExitFullscreen : ui::Icon::Fullscreen;
    m_channelFullscreen->setProperty("_uiIcon", static_cast<int>(icon));
    m_channelFullscreen->setIcon(ui::icon(icon, ui::IconTone::Muted));
    updateFullscreenLabels();
    m_channelFullscreen->setEnabled(enabled || !portName().isEmpty());
    m_channelFullscreen->setChecked(enabled);
    if (enabled) {
        m_previousPage = m_sessionTabs->currentIndex();
        m_sessionTabs->setCurrentIndex(0);
    }
    m_sessionTabs->setTabVisible(1, !enabled);
    m_sessionTabs->tabBar()->setVisible(!enabled);
    m_sessionHeader->setVisible(!enabled);
    m_sendComposer->setVisible(!enabled);
    m_terminalMeta->setVisible(!enabled);
    m_notice->setVisible(!enabled && !m_notice->text().isEmpty());
    if (!enabled) updateInspectorPlacement();
    m_inspector->setVisible(!enabled && m_toggleInspector->isChecked());
    if (!enabled) m_sessionTabs->setCurrentIndex(m_previousPage);
    else m_receive->setFocus(Qt::OtherFocusReason);
    updateFocusContext();
}

void PortPanel::updateFocusContext() {
    const QString title = portTitle();
    const QString context = QStringLiteral("%1  %2").arg(title.isEmpty() ? ms::localized("当前通道", "Current channel") : title,
        m_alertText.isEmpty() ? m_status->text() : alertLabel());
    m_focusContext->setText(context);
    m_focusContext->setToolTip(QStringLiteral("<qt>%1</qt>").arg(context.toHtmlEscaped()));
    m_focusContext->setVisible(m_logFocus);
    m_stopRepeat->setVisible(m_logFocus && m_repeat->isChecked());
    updateToolbarLabels();
}

void PortPanel::setPortLister(std::function<QList<PortEntry>()> lister) { portLister = std::move(lister); }

void PortPanel::setChannelFactory(std::function<ms::SerialChannel *(QObject *)> factory) { channelFactory = std::move(factory); }

QList<PortPanel::PortEntry> PortPanel::listPorts() { return portLister ? portLister() : systemPorts(); }

bool PortPanel::acceptsPortRefresh() const { return !isOpen() && !m_demo && m_port->isEnabled(); }

void PortPanel::refreshPorts(bool onlyIfChanged) {
    if (!acceptsPortRefresh()) return;
    // An automatic refresh must not rebuild a list the user is looking at.
    if (onlyIfChanged && m_port->view()->isVisible()) return;
    refreshPorts(listPorts(), onlyIfChanged);
}

void PortPanel::refreshPortsAfterDeviceChange(const QList<PortEntry> &ports) {
    if (!acceptsPortRefresh()) return;
    // Rebuilding the list resets the text, the cursor and the completion of
    // the port box. While the user is typing there it waits until they are
    // done; opening the dropdown refreshes the list as well.
    if (m_port->lineEdit()->hasFocus()) {
        m_portRefreshDeferred = true;
        return;
    }
    refreshPorts(ports, true);
}

void PortPanel::refreshPorts(const QList<PortEntry> &ports, bool onlyIfChanged) {
    if (!acceptsPortRefresh()) return;
    if (onlyIfChanged && m_port->view()->isVisible()) return;
    m_portRefreshDeferred = false;
    QString signature;
    for (const auto &entry : ports) signature += entry.name + QLatin1Char('\n') + entry.tooltip + QChar(0x1f);
    if (onlyIfChanged && m_portListKnown && signature == m_portListSignature) return;
    m_portListKnown = true;
    m_portListSignature = signature;
    const QString selected = portName();
    const QSignalBlocker blocker(m_port);
    m_port->clear();
    for (const auto &entry : ports) {
        m_port->addItem(entry.name);
        const int row = m_port->count() - 1;
        const QModelIndex modelCell = m_port->model()->index(row, 1);
        m_port->model()->setData(modelCell, entry.device);
        m_port->model()->setData(modelCell, entry.tooltip, Qt::ToolTipRole);
        m_port->setItemData(row, entry.tooltip, Qt::ToolTipRole);
        m_port->setItemData(row, entry.tooltip, PortBaseTooltipRole);
        m_port->setItemData(row, ui::portAliases().aliasFor(entry.name), PortAliasRole);
    }
    const int row = m_port->findText(selected);
    m_port->setCurrentIndex(row);
    if (row < 0) m_port->setEditText(selected);
    updatePortSelection();
}

void PortPanel::updatePortSelection() {
    const QString selectedPort = portName();
    m_channelFullscreen->setEnabled(m_logFocus || !selectedPort.isEmpty());
    if (selectedPort.compare(m_selectedPortName, Qt::CaseInsensitive) != 0) {
        emit diagnosticPortChanged();
        clearAlert(ms::localized("已切换串口。", "Port changed."));
    }
    m_selectedPortName = selectedPort;
    const int row = m_port->findText(portName(), Qt::MatchFixedString);
    const QString device = m_port->model()->index(row, 1).data().toString();
    const QString tooltip = m_port->itemData(row, Qt::ToolTipRole).toString();
    m_portDescription->setText(device);
    m_portDescription->setVisible(!device.isEmpty());
    m_portDescription->setToolTip(tooltip);
    m_port->setToolTip(tooltip);
    m_connect->setEnabled(!portName().isEmpty());
    const bool aliasContextChanged = selectedPort.compare(m_aliasEditingPort, Qt::CaseInsensitive) != 0
        || m_aliasEditingDemo != m_demo;
    if (aliasContextChanged) reloadPortAlias();
    else {
        m_aliasEditingPort = selectedPort;
        updateChannelHeading();
    }
    emit stateChanged();
}

ms::ProtocolConfig PortPanel::protocolConfig(bool *ok, QString *error) const {
    ms::ProtocolConfig c;
    c.framing = static_cast<ms::FramingMode>(m_framing->currentIndex());
    c.frameLength = m_frameLength->value();
    c.checksum = static_cast<ms::ChecksumMode>(m_checksum->currentIndex());
    QString reason;
    if (c.framing == ms::FramingMode::Delimiter && !(parseHex(m_delimiter->text(), &c.delimiter) && c.delimiter.size() <= 64))
        reason = ms::localized("分隔符须为 1–64 个 HEX 字节。", "Enter a delimiter of 1–64 hex bytes.");
    ms::FrameParser validator;
    if (reason.isEmpty()) reason = validator.configure(c);
    if (ok) *ok = reason.isEmpty();
    if (error) *error = reason;
    return c;
}

void PortPanel::toggleConnection() {
    // The button is disabled while connecting; the shortcut ends up here too.
    // A second request would close the port just opened and open it again.
    if (m_connecting) { setNotice(ms::localized("正在连接 %1，请等待驱动响应。", "Connecting to %1. Waiting for the driver.").arg(portName())); return; }
    if (isOpen()) { disconnectPort(); return; }
    if (m_demo) { m_userDisconnectRequested = false; m_demoTimer->start(140); updateStatus(true); return; }
    bool valid = false;
    ms::SerialConfig c;
    QString protocolError;
    c.protocol = protocolConfig(&valid, &protocolError);
    if (!valid) { showError(ms::localized("拆包设置无效：%1", "Invalid framing settings: %1").arg(protocolError), ms::ErrorKind::Protocol); return; }
    c.portName = portName();
    QString settingsError;
    if (c.portName.isEmpty()) settingsError = ms::localized("请输入有效的端口和波特率。", "Enter a valid port and baud rate.");
    else readSerialSettings(&c, &settingsError);
    if (!settingsError.isEmpty()) { showError(settingsError); return; }
    m_appliedSettings = m_requestedSettings = c;
    m_userDisconnectRequested = false;
    m_connect->setEnabled(false);
    for (auto *box : {m_port, m_baud, m_dataBits, m_parity, m_stopBits, m_flow}) box->setEnabled(false);
    m_status->setText(ms::localized("正在连接", "Connecting"));
    m_connecting = true;
    m_channel->open(c);
}

bool PortPanel::readSerialSettings(ms::SerialConfig *c, QString *error) const {
    bool baudOk = false;
    c->baudRate = m_baud->currentText().trimmed().toInt(&baudOk);
    if (!baudOk || c->baudRate <= 0) {
        *error = ms::localized("请输入有效的端口和波特率。", "Enter a valid port and baud rate.");
        return false;
    }
    c->dataBits = static_cast<QSerialPort::DataBits>(m_dataBits->currentText().toInt());
    const QSerialPort::Parity parity[]{QSerialPort::NoParity, QSerialPort::OddParity, QSerialPort::EvenParity, QSerialPort::MarkParity, QSerialPort::SpaceParity};
    const QSerialPort::StopBits stop[]{QSerialPort::OneStop, QSerialPort::OneAndHalfStop, QSerialPort::TwoStop};
    c->parity = parity[m_parity->currentIndex()];
    c->stopBits = stop[m_stopBits->currentIndex()];
    bool flowOk = false;
    const int flowValue = m_flow->currentData(Qt::UserRole).toInt(&flowOk);
    if (!flowOk) {
        *error = ms::localized("请选择有效的流控方式。", "Select a valid flow control mode.");
        return false;
    }
    c->flowControl = static_cast<ms::FlowControl>(flowValue);
    error->clear();
    return true;
}

void PortPanel::showSerialSettings(const ms::SerialConfig &c) {
    const QSignalBlocker blockBaud(m_baud), blockData(m_dataBits), blockParity(m_parity), blockStop(m_stopBits), blockFlow(m_flow);
    m_baud->setCurrentText(QString::number(c.baudRate));
    m_dataBits->setCurrentText(QString::number(int(c.dataBits)));
    const QList<QSerialPort::Parity> parity{QSerialPort::NoParity, QSerialPort::OddParity, QSerialPort::EvenParity, QSerialPort::MarkParity, QSerialPort::SpaceParity};
    const QList<QSerialPort::StopBits> stop{QSerialPort::OneStop, QSerialPort::OneAndHalfStop, QSerialPort::TwoStop};
    m_parity->setCurrentIndex(qMax(0, int(parity.indexOf(c.parity))));
    m_stopBits->setCurrentIndex(qMax(0, int(stop.indexOf(c.stopBits))));
    m_flow->setCurrentIndex(qMax(0, m_flow->findData(static_cast<int>(c.flowControl))));
    updateChannelHeading();
    emit stateChanged();
}

void PortPanel::applyLiveSerialSettings() {
    if (m_demo || m_connecting || !isOpen()) return;
    ms::SerialConfig requested = m_appliedSettings;
    QString error;
    if (!readSerialSettings(&requested, &error)) {
        showError(ms::localized("串口参数未更改：%1", "Serial settings not changed: %1").arg(error));
        showSerialSettings(m_appliedSettings);
        return;
    }
    // Enter in the baud box both activates it and ends editing.
    const auto &a = m_requestedSettings;
    if (requested.baudRate == a.baudRate && requested.dataBits == a.dataBits && requested.parity == a.parity
        && requested.stopBits == a.stopBits && requested.flowControl == a.flowControl) return;
    m_requestedSettings = requested;
    m_channel->applySettings(requested);
}

void PortPanel::handleSettingsApplied(const ms::SerialConfig &settings, const QString &error) {
    m_appliedSettings = m_requestedSettings = settings;
    showSerialSettings(settings);
    if (!error.isEmpty()) {
        showError(ms::localized("串口参数未更改，仍使用 %1：%2", "Serial settings not changed. Still using %1: %2")
            .arg(connectionDescription(), error));
        return;
    }
    const QString text = ms::localized("串口参数已更改为 %1", "Serial settings changed to %1").arg(connectionDescription());
    appendAlertLog(ms::localized("提示", "Notice"), text);
    setNotice(text);
}

void PortPanel::disconnectPort() {
    m_userDisconnectRequested = true;
    clearAlert(ms::localized("正在断开连接。", "Disconnecting."));
    m_sendTimer->stop();
    m_repeat->setChecked(false);
    if (m_demo) { m_demoTimer->stop(); m_demoParser.reset(); updateStatus(false); }
    else { m_channel->close(); m_channel->stopRecording(); }
}

void PortPanel::stopActivities() {
    disconnectPort();
    m_channel->stopRecording();
    // Called when the channel is removed or the program exits.
    if (m_textLog->isActive()) stopTextLog(ms::localized("文本日志已停止写入。", "Text logging stopped."));
}

void PortPanel::updateStatus(bool opened) {
    emit diagnosticReset();
    m_connecting = false;
    m_receive->setProperty("channelOpen", opened);
    m_receive->viewport()->update();
    m_connect->setEnabled(opened || !portName().isEmpty());
    m_connect->setText(opened ? ms::localized("断开连接", "Disconnect") : ms::localized("连接串口", "Connect"));
    m_connect->setAccessibleName(m_connect->text());
    m_connect->setProperty("role", opened ? "secondary" : "primary");
    m_connect->setIcon(ui::icon(opened ? ui::Icon::Close : ui::Icon::Plug,
                              opened ? ui::IconTone::Button : ui::IconTone::OnAccent));
    m_connect->style()->unpolish(m_connect);
    m_connect->style()->polish(m_connect);
    m_connect->update();
    updateChannelHeading();
    m_status->setText(!m_alertText.isEmpty() ? alertLabel() : connectionLabel(opened, m_demo));
    m_status->setProperty("connected", opened);
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
    m_status->update();
    // Line settings can change on an open port; the port itself cannot.
    m_port->setEnabled(!opened && !m_demo);
    for (auto *box : {m_baud, m_dataBits, m_parity, m_stopBits, m_flow}) box->setEnabled(!m_demo);
    if (opened) {
        m_userDisconnectRequested = false;
        m_lastFrameAtMs = 0;
        // Connection state already has a dedicated indicator in the channel header.
        m_notice->clear();
        m_notice->setToolTip({});
        m_notice->hide();
        clearAlert(ms::localized("重新连接后通信已恢复。", "Reconnected. Communication restored."), true);
        resetReceiveText();
        // A new connection may even be a different device. Its first bytes
        // cannot complete a line, UTF-8 character or escape from the old one.
        m_textLog->breakReceived();
    } else {
        m_sendTimer->stop();
        m_repeat->setChecked(false);
        if (m_userDisconnectRequested) setNotice(ms::localized("已断开连接。", "Disconnected."));
    }
    updateCounters();
    emit stateChanged();
}

void PortPanel::updateProtocol() {
    bool ok = false;
    QString protocolError;
    const auto config = protocolConfig(&ok, &protocolError);
    if (!ok) { showError(ms::localized("拆包设置无效：%1", "Invalid framing settings: %1").arg(protocolError), ms::ErrorKind::Protocol); return; }
    if (m_demo) m_demoParser.configure(config);
    else m_channel->setProtocol(config);
    m_frameSelectedByUser = false;
    m_frames->setRowCount(0);
    m_recentFrames.clear();
    m_framesNotInTable = 0;
    m_lastFrameAtMs = 0;
    updateFrameNavigation();
    decodeSelectedFrame();
    setNotice(ms::localized("拆包设置已应用，未完成帧已清空。", "Framing settings applied. Incomplete frames cleared."));
}

void PortPanel::resetReceiveText() {
    m_decoder.resetState();
    m_textStream.reset();
    m_newTextEntry = true;
}

void PortPanel::insertLogText(const QString &text, bool startNewEntry, const QTextCharFormat &format) {
    if (text.isEmpty()) return;
    auto *document = m_receive->document();
    auto *bar = m_receive->verticalScrollBar();
    const int scroll = bar->value();
    const bool follow = scroll >= bar->maximum() - 4;
    // The scroll value is a line number counted from the first retained
    // line. Lines evicted at the top shift that numbering, so the line at
    // the top of the view is tracked through the insertion by two cursors.
    const QTextBlock topBlock = document->findBlockByLineNumber(scroll);
    const int topLineOffset = topBlock.isValid() ? scroll - topBlock.firstLineNumber() : 0;
    const bool topBlockEmpty = !topBlock.isValid() || topBlock.length() <= 1;
    QTextCursor topStart(document);
    QTextCursor topEnd(document);
    if (topBlock.isValid()) {
        topStart.setPosition(topBlock.position());
        topEnd.setPosition(topBlock.position() + topBlock.length() - 1);
    }
    QTextCursor end(document);
    end.movePosition(QTextCursor::End);
    end.beginEditBlock();
    if (startNewEntry && !end.atBlockStart()) end.insertBlock(QTextBlockFormat{}, format);
    end.insertText(text, format);
    end.endEditBlock();
    // Besides the block limit, bound the retained text by its total size.
    const qsizetype excess = qsizetype(document->characterCount()) - ui::TextLogStream::MaxRetainedCharacters;
    if (excess > 0) {
        const QTextBlock firstKept = document->findBlock(int(excess)).next();
        if (firstKept.isValid()) {
            QTextCursor oldest(document);
            oldest.setPosition(firstKept.position(), QTextCursor::KeepAnchor);
            oldest.removeSelectedText();
        }
    }
    if (follow) {
        bar->setValue(bar->maximum());
        return;
    }
    // A cursor inside an evicted line collapses onto the start of the text.
    const bool topEvicted = !topBlockEmpty && topEnd.position() <= topStart.position();
    const QTextBlock newTop = topStart.block();
    bar->setValue(topEvicted || !newTop.isValid() ? 0
        : newTop.firstLineNumber() + (topBlockEmpty ? 0 : qMin(topLineOffset, qMax(0, newTop.lineCount() - 1))));
}

void PortPanel::appendLogEntry(const QString &text, const QTextCharFormat &format, bool toTextLog) {
    insertLogText(text, true, format);
    m_textStream.interrupt();
    m_newTextEntry = true;
    if (toTextLog) {
        m_textLog->appendEntry(text);
        emit diagnosticEntry(text);
    }
}

void PortPanel::appendBatch(const ms::ReceiveBatch &batch) {
    m_rx = batch.rxBytes;
    m_frameCount = batch.frameCount;
    m_invalid = batch.invalidFrames;
    m_discarded = batch.discardedBytes;
    m_dropped += batch.displayDroppedBytes;
    updateCounters();
    // Worker batches carry the time their first bytes arrived; demo data does not.
    const QDateTime arrived = batch.receivedAtMs > 0 ? QDateTime::fromMSecsSinceEpoch(batch.receivedAtMs)
                                                     : QDateTime::currentDateTime();
    const QString time = arrived.toString("HH:mm:ss.zzz");
    const bool hex = m_display->currentIndex() == 0;
    emit diagnosticBatch(batch, arrived.toMSecsSinceEpoch(), hex);
    if (m_textLog->isActive()) {
        // The file gets the whole batch, independent of pause and of the
        // amount the view renders.
        m_textLog->appendReceived(batch.raw, time, hex);
        if (batch.rawDroppedBytes) {
            m_textLog->breakReceived();
            m_textLog->appendEntry(ms::localized("[%1] 日志省略  接收过快，%2 B 未写入本文件；完整数据请用“录制”。", "[%1] Log overrun  %2 B omitted at this receive rate. Use raw recording to capture all data.")
                .arg(time).arg(batch.rawDroppedBytes));
        }
    }
    constexpr qsizetype renderLimit = 16 * 1024;
    const bool paused = m_pause->isChecked();
    const quint64 omittedRaw = !paused && batch.raw.size() > renderLimit ? quint64(batch.raw.size() - renderLimit) : 0;
    m_dropped += omittedRaw;
    if (batch.displayDroppedBytes || omittedRaw) noteDisplayThrottled(omittedRaw);
    if (paused) return;
    if (!batch.raw.isEmpty()) {
        const QByteArray displayed = batch.raw.left(renderLimit);
        if (hex) {
            // The file already has these lines.
            appendLogEntry(ui::hexLogLines(displayed, time), ui::hexLogFormat(), false);
        } else {
            const QString delta = m_textStream.append(m_decoder.decode(displayed), time);
            if (!delta.isEmpty()) {
                insertLogText(delta, m_newTextEntry);
                m_newTextEntry = false;
            }
        }
    }
    if (batch.rawDroppedBytes || batch.raw.size() > renderLimit) resetReceiveText();
    queueFrames(batch.frames, arrived.toMSecsSinceEpoch());
}

void PortPanel::queueFrames(const QList<ms::ParsedFrame> &frames, qint64 batchTimeMs) {
    if (!frames.isEmpty()) {
        // Only the newest frames that fit the table are worth keeping, but
        // every frame advances the interval clock.
        const qsizetype skip = qMax<qsizetype>(0, frames.size() - FrameCapacity);
        const qsizetype overflow = m_recentFrames.size() + frames.size() - skip - FrameCapacity;
        if (overflow > 0) m_recentFrames.remove(0, overflow);
        for (qsizetype i = 0; i < frames.size(); ++i) {
            RecentFrame recent{frames.at(i)};
            if (recent.frame.receivedAtMs <= 0) recent.frame.receivedAtMs = batchTimeMs;
            if (m_lastFrameAtMs > 0) recent.intervalMs = qMax<qint64>(0, recent.frame.receivedAtMs - m_lastFrameAtMs);
            m_lastFrameAtMs = recent.frame.receivedAtMs;
            if (i >= skip) m_recentFrames.append(std::move(recent));
        }
        m_framesNotInTable = int(qMin<qsizetype>(FrameCapacity, m_framesNotInTable + frames.size() - skip));
    }
    // A hidden table is brought up to date when it is shown.
    if (m_frames->isVisible()) syncFrameTable();
}

void PortPanel::syncFrameTable() {
    bool selectedAutomatically = false;
    if (m_framesNotInTable > 0) {
        const QSignalBlocker block(m_frames);
        auto *model = m_frames->model();
        // The last 'kept' rows are still in the rolling history.
        const int added = m_framesNotInTable;
        const int kept = int(m_recentFrames.size()) - added;
        const int stale = m_frames->rowCount() - kept;
        m_framesNotInTable = 0;
        const int selected = selectedFrameRow();
        if (m_frameSelectedByUser && selected >= 0 && selected < stale) {
            // Leave the selected item itself in the model. It keeps both its
            // payload and selection when the surrounding history rolls over.
            const int after = stale - selected - 1;
            if (after > 0) model->removeRows(selected + 1, after);
            if (selected > 0) model->removeRows(0, selected);
        } else if (stale > 0) {
            model->removeRows(0, stale);
        }
        const int firstNewRow = m_frames->rowCount();
        model->insertRows(firstNewRow, added);
        for (int i = 0; i < added; ++i) {
            const int row = firstNewRow + i;
            const auto &recent = m_recentFrames.at(kept + i);
            const auto &frame = recent.frame;
            m_frames->setItem(row, FrameSequenceColumn, new QTableWidgetItem(QString::number(frame.sequence)));
            m_frames->setItem(row, FrameTimeColumn, new QTableWidgetItem(
                QDateTime::fromMSecsSinceEpoch(frame.receivedAtMs).toString(QStringLiteral("HH:mm:ss.zzz"))));
            auto *interval = new QTableWidgetItem(frameIntervalText(recent.intervalMs));
            interval->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_frames->setItem(row, FrameIntervalColumn, interval);
            m_frames->setItem(row, FrameSizeColumn, new QTableWidgetItem(QString::number(frame.data.size())));
            const auto tone = !frame.checksumChecked ? CellTone::Text
                : frame.checksumValid ? CellTone::Success : CellTone::Danger;
            auto *check = new QTableWidgetItem(checksumLabel(tone));
            setCellTone(check, tone);
            // An icon beside the word reads as a status, not as a link.
            if (tone != CellTone::Text)
                check->setIcon(ui::icon(tone == CellTone::Success ? ui::Icon::Check : ui::Icon::Close,
                                        tone == CellTone::Success ? ui::IconTone::Success : ui::IconTone::Danger));
            m_frames->setItem(row, FrameCheckColumn, check);
            auto *frameData = new QTableWidgetItem(preview(frame.data));
            frameData->setData(Qt::UserRole, frame.data);
            m_frames->setItem(row, FrameDataColumn, frameData);
        }
        if (selectedFrameRow() < 0 || (!m_frameSelectedByUser && selected < stale)) {
            m_frames->selectRow(m_frames->rowCount() - 1);
            selectedAutomatically = true;
        }
    }
    // Decode again only if a different frame is selected now.
    updateFrameNavigation();
    const int selected = selectedFrameRow();
    const auto *item = selected >= 0 ? m_frames->item(selected, FrameDataColumn) : nullptr;
    const bool valid = item != nullptr;
    const QByteArray frameBytes = valid ? item->data(Qt::UserRole).toByteArray() : QByteArray();
    if (selectedAutomatically || valid != m_decodedFrameValid || frameBytes != m_decodedFrame) decodeSelectedFrame();
}

int PortPanel::selectedFrameRow() const {
    return m_frames->selectionModel()->isSelected(m_frames->currentIndex()) ? m_frames->currentRow() : -1;
}

void PortPanel::updateFrameNavigation() {
    const int row = selectedFrameRow();
    m_previousFrame->setEnabled(row > 0);
    m_nextFrame->setEnabled(row >= 0 && row + 1 < m_frames->rowCount());
}

bool PortPanel::eventFilter(QObject *object, QEvent *event) {
    if ((event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonPress)
        && object->property("fieldCellEditor").toBool()) {
        auto *editor = static_cast<QWidget *>(object);
        const auto cell = m_fields->indexAt(editor->mapTo(m_fields->viewport(), editor->rect().center()));
        if (cell.isValid() && !m_fields->selectionModel()->isSelected(cell))
            m_fields->setCurrentCell(cell.row(), cell.column(), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    if (object == m_frames && event->type() == QEvent::Show) syncFrameTable();
    // A narrow preview shows 8 bytes per line so the text column stays visible.
    if (event->type() == QEvent::Resize && m_frameUtf8Preview && object == m_frameUtf8Preview->viewport()
        && m_previewHexDump && m_decodedFrameValid && fittingBytesPerLine() != m_previewBytesPerLine) {
        m_previewBytesPerLine = fittingBytesPerLine();
        m_frameUtf8Preview->setPlainText(ms::hexDumpText(m_decodedFrame, m_previewBytesPerLine));
        updateFieldControls();
    }
    if ((object == m_terminalToolbar || object == m_sessionTabs)
        && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        updateToolbarLabels();
    if ((object == m_sessionTabs || object == m_receive || object == m_frames || object == m_terminalMeta)
        && (event->type() == QEvent::Resize || event->type() == QEvent::Move || event->type() == QEvent::Show))
        positionInspectorOverlay();
    if (object == m_send && event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        const bool plain = !(key->modifiers() & ~Qt::KeypadModifier);
        if (plain && (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down)) {
            browseSendHistory(key->key() == Qt::Key_Up);
            return true;
        }
    }
    return QWidget::eventFilter(object, event);
}

void PortPanel::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    updateInspectorPlacement();
}

void PortPanel::updateInspectorPlacement() {
    const bool overlay = width() < DockedInspectorMinWidth;
    if (overlay != m_inspectorOverlay) {
        m_inspectorOverlay = overlay;
        if (overlay) m_rootLayout->removeWidget(m_inspector);
        else m_rootLayout->addWidget(m_inspector);
    }
    positionInspectorOverlay();
}

void PortPanel::positionInspectorOverlay() {
    // Runs while the panel layout is placing its widgets, so it only moves
    // the overlay and never changes what the layout holds.
    if (!m_inspectorOverlay) return;
    QWidget *body = m_sessionTabs->currentIndex() == 0 ? static_cast<QWidget *>(m_receive) : m_sessionTabs->currentWidget();
    if (!body) return;
    const int top = body->mapTo(this, QPoint(0, 0)).y();
    const int bottom = m_terminalMeta->mapTo(this, QPoint(0, 0)).y();
    const QRect area(width() - m_inspector->width(), top, m_inspector->width(), qMax(0, bottom - top));
    if (m_inspector->geometry() != area) m_inspector->setGeometry(area);
    m_inspector->raise();
}

void PortPanel::recordSendHistory(const QString &text) {
    if (text.isEmpty() || (!m_sendHistory.isEmpty() && m_sendHistory.constLast() == text)) return;
    m_sendHistory.append(text);
    while (m_sendHistory.size() > SendHistoryLimit) m_sendHistory.removeFirst();
    m_historyIndex = -1;
}

void PortPanel::browseSendHistory(bool older) {
    if (m_sendHistory.isEmpty()) return;
    int index = m_historyIndex;
    if (older) {
        if (index < 0) {
            m_historyDraft = m_send->text();
            index = int(m_sendHistory.size()) - 1;
            // The box keeps the text just sent; go straight to the one before it.
            if (index > 0 && m_sendHistory.at(index) == m_historyDraft) --index;
        } else if (index > 0) {
            --index;
        } else {
            return;
        }
    } else {
        if (index < 0) return;
        if (++index >= m_sendHistory.size()) {
            m_historyIndex = -1;
            m_send->setText(m_historyDraft);
            return;
        }
    }
    m_historyIndex = index;
    m_send->setText(m_sendHistory.at(index));
}

void PortPanel::fillQuickCommandMenu() {
    if (!m_quickRemoveMenu) {
        m_quickRemoveMenu = new QMenu(m_quickMenu);
        m_quickRemoveMenu->setObjectName("quickCommandsRemoveMenu");
    }
    m_quickRemoveMenu->setTitle(ms::localized("删除", "Remove"));
    m_quickMenu->clear();
    m_quickRemoveMenu->clear();
    const QList<ui::QuickCommand> commands = ui::quickCommands().commands();
    for (int i = 0; i < commands.size(); ++i) {
        const ui::QuickCommand command = commands.at(i);
        const QString label = ui::quickCommandLabel(command);
        auto *use = m_quickMenu->addAction(label);
        use->setToolTip(ms::localized("填入发送框，不会立即发送", "Insert into the send box"));
        connect(use, &QAction::triggered, this, [this, command] {
            m_send->setText(command.text);
            m_sendFormat->setCurrentIndex(qBound(0, command.format, m_sendFormat->count() - 1));
            m_lineEnding->setCurrentIndex(qBound(0, command.lineEnding, m_lineEnding->count() - 1));
            m_historyIndex = -1;
            m_send->setFocus(Qt::OtherFocusReason);
            setNotice(ms::localized("已填入常用指令，按回车发送。", "Command inserted. Press Enter to send."));
        });
        auto *remove = m_quickRemoveMenu->addAction(label);
        connect(remove, &QAction::triggered, this, [this, command] {
            ui::quickCommands().removeAt(int(ui::quickCommands().commands().indexOf(command)));
            setNotice(ms::localized("已删除常用指令。", "Saved command removed."));
        });
    }
    if (commands.isEmpty()) m_quickMenu->addAction(ms::localized("还没有保存的指令", "No saved commands"))->setEnabled(false);
    m_quickMenu->addSeparator();
    const ui::QuickCommand current{m_send->text(), m_sendFormat->currentIndex(), m_lineEnding->currentIndex()};
    const bool full = commands.size() >= ui::QuickCommands::MaxCommands;
    auto *add = m_quickMenu->addAction(full
        ? ms::localized("保存当前内容（已满 %1 条）", "Save current command (%1-command limit reached)").arg(ui::QuickCommands::MaxCommands)
        : commands.contains(current) ? ms::localized("保存当前内容（已保存）", "Save current command (already saved)") : ms::localized("保存当前内容", "Save current command"));
    add->setObjectName("quickCommandAdd");
    add->setToolTip(ms::localized("把发送框里的内容连同发送格式和换行一起保存", "Save this command with its format and line ending"));
    add->setEnabled(ui::quickCommands().canAdd(current));
    connect(add, &QAction::triggered, this, [this, current] {
        if (ui::quickCommands().add(current)) setNotice(ms::localized("已保存到常用指令。", "Command saved."));
    });
    m_quickMenu->addMenu(m_quickRemoveMenu);
    m_quickRemoveMenu->setEnabled(!commands.isEmpty());
}

void PortPanel::showQuickCommands() {
    // The send bar sits at the bottom of the window, so the menu opens upwards.
    fillQuickCommandMenu();
    m_quickMenu->popup(m_quickButton->mapToGlobal(QPoint(0, -m_quickMenu->sizeHint().height())));
}

void PortPanel::setToolLabel(QPushButton *tool, const QString &label) {
    tool->setProperty("_label", label);
    updateToolbarLabels();
}

void PortPanel::updateToolbarLabels() {
    if (m_updatingToolbar) return;
    m_updatingToolbar = true;
    for (auto *tool : std::as_const(m_labelledTools)) {
        const QString label = tool->property("_label").toString();
        if (tool->text() != label) tool->setText(label);
    }
    // Put the monitor tools alongside the page tabs only when their full labels fit.
    // In fullscreen the tabs are hidden, so the tools belong above the log again.
    const int fullWidth = m_terminalToolbar->layout()->minimumSize().width();
    const int pageWidth = m_sessionTabs->contentsRect().width();
    const bool inlineTabs = !m_logFocus && m_sessionTabs->currentIndex() == 0
        && pageWidth >= m_sessionTabs->tabBar()->sizeHint().width() + fullWidth + 32;
    if (inlineTabs != (m_sessionTabs->cornerWidget() == m_terminalToolbar)) {
        QWidget *focused = m_terminalToolbar->focusWidget();
        const bool restoreFocus = focused && focused->hasFocus();
        if (inlineTabs) {
            m_monitorLayout->removeWidget(m_terminalToolbar);
            m_sessionTabs->setCornerWidget(m_terminalToolbar);
        } else {
            m_sessionTabs->setCornerWidget(nullptr);
            m_monitorLayout->insertWidget(0, m_terminalToolbar);
        }
        m_terminalToolbar->layout()->setContentsMargins(14, inlineTabs ? 0 : 3, 12, inlineTabs ? 0 : 3);
        m_terminalToolbar->show();
        if (restoreFocus && focused->isVisible()) focused->setFocus(Qt::OtherFocusReason);
    }
    if (!inlineTabs && m_terminalToolbar->isVisible() && fullWidth + 2 > pageWidth) {
        for (auto *tool : std::as_const(m_labelledTools)) tool->setText(QString());
    }
    m_updatingToolbar = false;
}

void PortPanel::noteDisplayThrottled(quint64 omittedRawBytes) {
    // While overloaded, every batch gets here. Report at once the first
    // time, then at most once per second.
    m_throttleNoticePending = true;
    m_throttledRawBytes += omittedRawBytes;
    if (m_throttleTimer->isActive()) return;
    reportDisplayThrottle();
    m_throttleTimer->start();
}

void PortPanel::reportDisplayThrottle() {
    if (m_throttleNoticePending) {
        m_throttleNoticePending = false;
        setNotice(ms::localized("显示已限流，累计省略 %1 字节视图数据（原始视图与帧视图分别计数）；录制不受显示限流影响。", "Display throttled. %1 bytes omitted across the raw and frame views. Recording continues independently.").arg(m_dropped));
    }
    if (m_throttledRawBytes) {
        const quint64 omitted = m_throttledRawBytes;
        m_throttledRawBytes = 0;
        // Describes the view only, so it is not copied to the text log file.
        appendLogEntry(ms::localized("[视图限流] 原始显示省略 %1 B；原始录制独立运行。", "[Display throttled] %1 B omitted from the raw view. Raw recording continues independently.").arg(omitted), {}, false);
    }
}

void PortPanel::setNotice(const QString &text, bool error) {
    QString displayed = text;
    if (!m_alertText.isEmpty()) {
        if (text == m_alertText) {
            error = true;
        } else {
            if (!error) return;
            QString errorLine = text;
            const QString prefix = ms::localized("错误：", "Error: ");
            if (errorLine.startsWith(prefix)) errorLine.remove(0, prefix.size());
            appendAlertLog(ms::localized("错误", "Error"), errorLine);
            displayed += ms::localized("\n当前告警：%1", "\nCurrent alert: %1").arg(m_alertText);
        }
    }
    m_notice->setText(displayed);
    m_notice->setToolTip(displayed);
    m_notice->setVisible(!m_logFocus && !displayed.isEmpty());
    // Recomputing the style is only needed when the severity changes.
    const QString severity = error ? QStringLiteral("error") : QStringLiteral("info");
    if (m_notice->property("severity").toString() != severity) {
        m_notice->setProperty("severity", severity);
        m_notice->style()->unpolish(m_notice);
        m_notice->style()->polish(m_notice);
    }
    m_notice->update();
    emit noticeChanged(displayed, error);
}

void PortPanel::showError(const QString &text, ms::ErrorKind kind) {
    setNotice(ms::localized("错误：%1", "Error: %1").arg(text), true);
    // Protocol, recording and port notices do not concern the data being sent.
    if (kind == ms::ErrorKind::Send) {
        m_sendTimer->stop();
        m_repeat->setChecked(false);
    }
    if (!isOpen() && m_alertText.isEmpty()) m_status->setText(ms::localized("未连接", "Disconnected"));
}

void PortPanel::sendData() {
    if (!isOpen()) { showError(ms::localized("请先连接串口。", "Connect a port first.")); return; }
    if (m_demo) { showError(ms::localized("模拟模式仅用于演示接收，不向设备发送数据。", "Demo mode only simulates received data.")); return; }
    QByteArray bytes;
    if (m_sendFormat->currentIndex() == 1) {
        if (!parseHex(m_send->text(), &bytes)) { showError(ms::localized("HEX 格式无效：请输入偶数个十六进制数字，可用空白分隔。", "Invalid HEX. Enter an even number of hex digits, optionally separated by spaces.")); return; }
    } else bytes = m_send->text().toUtf8();
    const QByteArray endings[]{QByteArray(), QByteArray("\r\n"), QByteArray("\n"), QByteArray("\r")};
    bytes += endings[m_lineEnding->currentIndex()];
    if (bytes.isEmpty()) { showError(ms::localized("发送内容为空。", "Enter data to send.")); return; }
    m_channel->send(bytes);
    recordSendHistory(m_send->text());
    appendLogEntry(ms::localized("[%1] TX请求  %2", "[%1] TX request  %2").arg(QDateTime::currentDateTime().toString("HH:mm:ss.zzz"), preview(bytes)),
                   ui::hexLogFormat());
}

void PortPanel::toggleRecording() {
    if (m_demo) { showError(ms::localized("请在真实串口通道中使用原始字节录制。", "Raw recording requires a physical serial channel."), ms::ErrorKind::Recording); return; }
    if (m_recording) { m_channel->stopRecording(); return; }
    if (!isOpen()) { showError(ms::localized("请先连接串口再开始录制。", "Connect the serial port before recording."), ms::ErrorKind::Recording); return; }
    const QString path = QFileDialog::getSaveFileName(this, ms::localized("录制原始 RX 字节（选择已有文件会追加）", "Record raw RX bytes (appends to existing files)"),
        QStringLiteral("%1_rx_%2.bin").arg(portName(), QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")), ms::localized("原始二进制 (*.bin);;所有文件 (*)", "Raw binary (*.bin);;All files (*)"));
    if (!path.isEmpty()) m_channel->startRecording(path);
}

void PortPanel::toggleTextLog() {
    if (m_textLog->isActive()) {
        stopTextLog(ms::localized("文本日志已停止写入：%1", "Text logging stopped: %1").arg(m_textLog->path()));
        return;
    }
    const QString path = ui::chooseContinuousLogPath(this,
        portName().isEmpty() ? QStringLiteral("channel_%1").arg(m_number) : portName());
    if (path.isEmpty()) return;
    QString error;
    m_textLog->setOwnerName(ms::localized("通道 %1", "Channel %1").arg(m_number));
    if (!m_textLog->start(path, &error)) {
        showError(ms::localized("无法写入文本日志：%1", "Unable to write the text log: %1").arg(error), ms::ErrorKind::Recording);
        return;
    }
    updateTextLogLabels();
    m_textLogButton->setIcon(ui::icon(ui::Icon::Stop, ui::IconTone::Danger));
    m_textLog->appendEntry(ms::localized("[%1] 开始记录  %2", "[%1] Logging started  %2")
        .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss.zzz"), portTitle()));
    if (m_textLog->isActive()) setNotice(ms::localized("正在持续写入文本日志：%1", "Writing the text log to %1").arg(path));
}

void PortPanel::stopTextLog(const QString &notice) {
    const int failuresBefore = m_textLogFailures;
    m_textLog->appendEntry(ms::localized("[%1] 停止记录", "[%1] Logging stopped")
        .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss.zzz")));
    m_textLog->stop();
    updateTextLogLabels();
    m_textLogButton->setIcon(ui::icon(ui::Icon::Terminal, ui::IconTone::Muted));
    // The last write failed: the error just shown stays instead of "stopped".
    if (!notice.isEmpty() && m_textLogFailures == failuresBefore) setNotice(notice);
}

void PortPanel::clearLog() {
    emit diagnosticClear();
    m_receive->clear();
    resetReceiveText();
    setNotice(ms::localized("日志已清屏，收发计数与解析帧保留。", "Log cleared. Counters and parsed frames retained."));
}

void PortPanel::saveLog() {
    const auto result = ui::saveVisibleLog(this, m_receive,
        portName().isEmpty() ? QStringLiteral("channel_%1").arg(m_number) : portName());
    if (result.status == ui::LogSaveStatus::Saved)
        setNotice(ms::localized("日志已保存：%1", "Log saved to %1").arg(result.path));
    else if (result.status == ui::LogSaveStatus::Failed)
        setNotice(ms::localized("日志保存失败：%1", "Could not save log: %1").arg(result.error), true);
}

void PortPanel::addField() {
    int nextOffset = 0;
    const int lastRow = m_fields->rowCount() - 1;
    if (lastRow >= 0) {
        const auto *offset = qobject_cast<QSpinBox *>(m_fields->cellWidget(lastRow, 1));
        const auto *length = qobject_cast<QSpinBox *>(m_fields->cellWidget(lastRow, 3));
        nextOffset = int(qMin<qint64>(offset->maximum(), qint64(offset->value()) + length->value()));
    }
    insertField(nextOffset, ms::FieldType::UInt8, 1);
}

void PortPanel::addFieldFromRange(int offset, int length, ms::FieldType type) {
    insertField(offset, type, length);
}

void PortPanel::insertField(int byteOffset, ms::FieldType initialType, int byteCount) {
    const QSignalBlocker block(m_fields);
    const int row = m_fields->rowCount();
    m_fields->insertRow(row);
    const int number = m_nextFieldNumber++;
    auto *name = new QTableWidgetItem(ms::localized("字段 %1", "Field %1").arg(number));
    name->setData(DefaultFieldNumberRole, number);
    m_fields->setItem(row, 0, name);
    auto *offset = new QSpinBox;
    offset->setRange(0, std::numeric_limits<int>::max());
    offset->setValue(byteOffset);
    offset->setAccessibleName(ms::localized("起始字节", "Start byte"));
    offset->setToolTip(ms::localized("从哪一个字节开始读。第一字节填 0，第二字节填 1。", "Where to start reading. Use 0 for the first byte, 1 for the second."));
    m_fields->setCellWidget(row, 1, offset);
    auto *type = new QComboBox;
    for (const auto t : ms::fieldTypes()) type->addItem(ms::fieldTypeName(t), static_cast<int>(t));
    type->setCurrentIndex(type->findData(static_cast<int>(initialType)));
    type->setAccessibleName(ms::localized("字段类型", "Field type"));
    type->setToolTip(ms::localized("UTF-8 读取中英文，Hex 显示原始字节。UInt 是无符号整数，Int 是有符号整数，Float 是浮点数。LE 为小端，BE 为大端。",
                                   "UTF-8 reads text. Hex shows raw bytes. UInt is unsigned, Int is signed, and Float is floating point. LE is little-endian and BE is big-endian."));
    m_fields->setCellWidget(row, 2, type);
    auto *length = new QSpinBox;
    length->setRange(1, std::numeric_limits<int>::max());
    length->setValue(byteCount);
    length->setAccessibleName(ms::localized("字段字节数", "Field byte count"));
    m_fields->setCellWidget(row, 3, length);
    auto *value = new QTableWidgetItem(ms::localized("请先选择一帧", "Select a frame"));
    value->setFlags(value->flags() & ~Qt::ItemIsEditable);
    m_fields->setItem(row, 4, value);

    // Embedded editors take mouse and keyboard focus independently of the table.
    for (int column = 1; column <= 3; ++column) {
        auto *editor = m_fields->cellWidget(row, column);
        editor->setProperty("fieldCellEditor", true);
        editor->installEventFilter(this);
        if (auto *text = editor->findChild<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)) {
            text->setProperty("fieldCellEditor", true);
            text->installEventFilter(this);
        }
    }
    auto applyType = [this, length, type, variableLength = byteCount]() mutable {
        if (length->isEnabledTo(m_fields)) variableLength = length->value();
        const int width = ms::fixedFieldWidth(static_cast<ms::FieldType>(type->currentData().toInt()));
        const QSignalBlocker blockLength(length);
        length->setValue(width ? width : variableLength);
        length->setEnabled(width == 0);
        length->setToolTip(width ? ms::localized("字节数由数值类型决定。", "The numeric type determines the byte count.")
                                 : ms::localized("从起始字节读取的字节数。UTF-8 中文通常每字占 3 个字节。",
                                                 "Number of bytes to read from the start byte. A Chinese character in UTF-8 usually takes 3 bytes."));
    };
    applyType();
    connect(offset, &QSpinBox::valueChanged, this, &PortPanel::decodeSelectedFrame);
    connect(type, &QComboBox::currentIndexChanged, this, [this, applyType]() mutable {
        applyType();
        decodeSelectedFrame();
    });
    connect(length, &QSpinBox::valueChanged, this, &PortPanel::decodeSelectedFrame);
    m_fields->selectRow(row);
    m_fields->scrollToItem(name);
    decodeSelectedFrame();
    updateFieldControls();
}

void PortPanel::removeFieldRow(int row) {
    if (row < 0 || row >= m_fields->rowCount()) return;
    const QSignalBlocker block(m_fields);
    for (int column = 0; column < m_fields->columnCount(); ++column) {
        if (auto *editor = m_fields->cellWidget(row, column))
            prepareChildWidgetsForDeletion(editor);
    }
    m_fields->removeRow(row);
    if (m_fields->rowCount()) m_fields->selectRow(qMin(row, m_fields->rowCount() - 1));
    updateFieldControls();
}

QList<ms::FieldSpec> PortPanel::fieldSpecs() const {
    QList<ms::FieldSpec> fields;
    for (int row = 0; row < m_fields->rowCount(); ++row) {
        ms::FieldSpec f;
        f.name = m_fields->item(row, 0)->text();
        f.offset = qobject_cast<QSpinBox *>(m_fields->cellWidget(row, 1))->value();
        f.type = static_cast<ms::FieldType>(qobject_cast<QComboBox *>(m_fields->cellWidget(row, 2))->currentData().toInt());
        f.length = qobject_cast<QSpinBox *>(m_fields->cellWidget(row, 3))->value();
        fields.append(f);
    }
    return fields;
}

void PortPanel::decodeSelectedFrame() {
    const QSignalBlocker block(m_fields);
    const int selected = selectedFrameRow();
    if (selected < 0 || !m_frames->item(selected, FrameDataColumn)) {
        if (m_decodedFrameValid) m_frameUtf8Preview->clear();
        setPreviewHexDump(false);
        m_framePreviewHeading->setText(ms::localized("整帧 UTF-8 文本", "Full frame · UTF-8"));
        m_decodedFrameValid = false;
        m_decodedFrame.clear();
        updateFieldGuide();
        for (int row = 0; row < m_fields->rowCount(); ++row) {
            if (auto *value = m_fields->item(row, 4)) {
                value->setText(ms::localized("请先选择一帧", "Select a frame"));
                setCellTone(value, CellTone::Text);
            }
        }
        return;
    }
    const auto bytes = m_frames->item(selected, FrameDataColumn)->data(Qt::UserRole).toByteArray();
    if (!m_decodedFrameValid || bytes != m_decodedFrame) {
        // Binary protocol frames would show as boxes and replacement marks.
        const bool hexDump = !ms::looksLikeText(bytes);
        setPreviewHexDump(hexDump);
        if (hexDump) m_previewBytesPerLine = fittingBytesPerLine();
        m_frameUtf8Preview->setPlainText(hexDump ? ms::hexDumpText(bytes, m_previewBytesPerLine) : ms::decodeUtf8Text(bytes));
    }
    const QString number = m_frames->item(selected, FrameSequenceColumn)->text();
    m_framePreviewHeading->setText(m_previewHexDump
        ? ms::localized("帧 %1 · HEX", "Frame %1 · HEX").arg(number)
        : ms::localized("帧 %1 · UTF-8 文本", "Frame %1 · UTF-8").arg(number));
    m_decodedFrame = bytes;
    m_decodedFrameValid = true;
    updateFieldGuide();
    const auto values = ms::decodeFields(m_decodedFrame, fieldSpecs());
    for (int row = 0; row < values.size(); ++row) {
        auto *item = m_fields->item(row, 4);
        item->setText(values[row].error.isEmpty() ? values[row].value : values[row].error);
        setCellTone(item, values[row].error.isEmpty() ? CellTone::Text : CellTone::Danger);
    }
}

void PortPanel::setPreviewHexDump(bool hexDump) {
    if (m_previewHexDump == hexDump) return;
    m_previewHexDump = hexDump;
    m_frameUtf8Preview->setProperty("hexDump", hexDump);
    m_frameUtf8Preview->setLineWrapMode(hexDump ? QPlainTextEdit::NoWrap : QPlainTextEdit::WidgetWidth);
    m_frameUtf8Preview->setAccessibleName(hexDump
        ? ms::localized("所选帧的 HEX 视图", "Selected frame as hex dump")
        : ms::localized("所选帧的 UTF-8 文本", "Selected frame as UTF-8 text"));
    m_frameUtf8Preview->setAccessibleDescription(hexDump
        ? ms::localized("选中一段字节后可创建 HEX 字段", "Select bytes to create a HEX field")
        : ms::localized("选中一段文字后可创建 UTF-8 字段", "Select text to create a UTF-8 field"));
    m_frameUtf8Preview->style()->unpolish(m_frameUtf8Preview);
    m_frameUtf8Preview->style()->polish(m_frameUtf8Preview);
}

int PortPanel::fittingBytesPerLine() const {
    const QFontMetricsF metrics(m_frameUtf8Preview->font());
    const qreal margins = 2 * m_frameUtf8Preview->document()->documentMargin() + 4;
    const qreal fullLine = metrics.horizontalAdvance(QLatin1Char('0')) * ms::hexDumpLineLength(16) + margins;
    return fullLine <= m_frameUtf8Preview->viewport()->width() ? 16 : 8;
}

void PortPanel::startDemo(int seed) {
    m_demo = true;
    m_userDisconnectRequested = false;
    m_demoSeed = seed;
    m_port->setCurrentText(QStringLiteral("DEMO%1").arg(seed));
    m_display->setCurrentText(QStringLiteral("HEX"));
    reloadPortAlias();
    m_framing->setCurrentIndex(2);
    m_frameLength->setValue(8);
    m_checksum->setCurrentIndex(1);
    updateProtocol();
    m_demoTimer->start(120 + seed * 30);
    updateStatus(true);
}

void PortPanel::demoTick() {
    QByteArray bytes;
    bytes.append(char(m_demoSeed));
    bytes.append(char(0x03));
    bytes.append(char((m_demoSequence >> 8) & 0xff));
    bytes.append(char(m_demoSequence & 0xff));
    bytes.append(char(0x00));
    bytes.append(char(20 + m_demoSequence % 60));
    quint16 crc = 0xffff;
    for (const char b : bytes) {
        crc ^= quint8(b);
        for (int i = 0; i < 8; ++i) crc = (crc & 1) ? quint16((crc >> 1) ^ 0xa001) : quint16(crc >> 1);
    }
    bytes.append(char(crc & 0xff));
    bytes.append(char(crc >> 8));
    ++m_demoSequence;
    const auto result = m_demoParser.feed(bytes);
    ms::ReceiveBatch batch;
    batch.raw = bytes;
    batch.frames = result.frames;
    batch.rxBytes = m_rx + quint64(bytes.size());
    batch.frameCount = m_frameCount + quint64(result.frames.size());
    batch.invalidFrames = m_invalid;
    batch.discardedBytes = m_discarded + result.discardedBytes;
    quint64 sequence = m_frameCount;
    for (auto &frame : batch.frames) {
        frame.sequence = ++sequence;
        if (frame.checksumChecked && !frame.checksumValid) ++batch.invalidFrames;
    }
    appendBatch(batch);
    if (!result.error.isEmpty()) showError(result.error, ms::ErrorKind::Protocol);
}
