#include "portpanel.h"
#include "ui/language.h"
#include "ui/motion.h"
#include "ui/theme.h"
#include "ui/logfilter.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QHelpEvent>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScreen>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QStyleOption>
#include <QSizePolicy>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <array>
#include <functional>

// A single accessible label holds all counters. Numeric columns reserve their
// typical width so neighbouring readings stay in place as traffic arrives.
class ChannelCounters final : public QLabel {
public:
    ChannelCounters() { refreshCaptions(); }

    void refreshCaptions() {
        m_captions = {QStringLiteral("RX"), QStringLiteral("TX"), ms::localized("帧", "Frames"),
                      ms::localized("错帧", "Invalid"), ms::localized("拆包丢弃", "Discarded")};
        clear();
        setReadings(m_readings[0], m_readings[1], m_readings[2], m_readings[3], m_readings[4]);
    }

    void setReadings(quint64 rx, quint64 tx, quint64 frames, quint64 invalid, quint64 discarded) {
        const std::array<quint64, 5> readings{rx, tx, frames, invalid, discarded};
        if (!text().isEmpty() && readings == m_readings) return;
        QStringList summary;
        for (size_t i = 0; i < readings.size(); ++i) {
            if (i == 4 && !discarded) break;
            if (text().isEmpty() || m_readings[i] != readings[i]) {
                m_values[i] = QString::number(readings[i]);
                if (i < 2 || i == 4) m_values[i] += QStringLiteral(" B");
            }
            summary.append(m_captions[i] + QLatin1Char(' ') + m_values[i]);
        }
        m_readings = readings;
        setText(summary.join(QStringLiteral("   ")));
    }

protected:
    bool event(QEvent *event) override {
        if (event->type() == QEvent::ToolTip) {
            auto *help = static_cast<QHelpEvent *>(event);
            QToolTip::showText(help->globalPos(), text(), this);
            return true;
        }
        return QLabel::event(event);
    }

    void paintEvent(QPaintEvent *) override {
        const QRect area = contentsRect();
        QPainter painter(this);
        QFont captionFont = font();
        captionFont.setPixelSize(11);
        const QFontMetrics captions(captionFont);
        QFont valueFont = font();
        valueFont.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"), QStringLiteral("Monospace")});
        valueFont.setPixelSize(12);
        valueFont.setWeight(QFont::Medium);
        const QFontMetrics values(valueFont);
        const auto &colors = ui::colors();
        const size_t count = m_readings[4] ? 5 : 4;
        constexpr int labelGap = 5;
        constexpr int cellGap = 16;
        std::array<int, 5> valueWidths{};
        int labelSpace = (static_cast<int>(count) - 1) * cellGap;
        int valueSpace = 0;
        for (size_t i = 0; i < count; ++i) {
            const QString reserve = i < 2 || i == 4 ? QStringLiteral("000000 B") : QStringLiteral("00000");
            valueWidths[i] = qMax(values.horizontalAdvance(reserve), values.horizontalAdvance(m_values[i]));
            labelSpace += captions.horizontalAdvance(m_captions[i]) + labelGap;
            valueSpace += valueWidths[i];
        }
        const int available = qBound(0, area.width() - labelSpace, valueSpace);
        int x = area.x();
        for (size_t i = 0; i < count; ++i) {
            const int captionWidth = captions.horizontalAdvance(m_captions[i]);
            const int width = valueWidths[i] * available / valueSpace;
            painter.setFont(captionFont);
            painter.setPen(QColor(colors.muted));
            painter.drawText(QRect(x, area.y(), captionWidth, area.height()), Qt::AlignLeft | Qt::AlignVCenter, m_captions[i]);
            x += captionWidth + labelGap;
            painter.setFont(valueFont);
            painter.setPen(QColor(i >= 3 && m_readings[i] ? colors.warning : colors.text));
            painter.drawText(QRect(x, area.y(), width, area.height()), Qt::AlignLeft | Qt::AlignVCenter,
                             values.elidedText(m_values[i], Qt::ElideRight, width));
            x += width + cellGap;
        }
    }

private:
    std::array<QString, 5> m_captions;
    std::array<quint64, 5> m_readings{};
    std::array<QString, 5> m_values;
};

namespace {
constexpr int PortAliasRole = Qt::UserRole + 20;

class FrameInspectorSplit final : public QSplitter {
public:
    FrameInspectorSplit() : QSplitter(Qt::Vertical) {
        setObjectName("frameInspectorSplit");
        setHandleWidth(7);
        setChildrenCollapsible(false);
    }

protected:
    void resizeEvent(QResizeEvent *event) override {
        QSplitter::resizeEvent(event);
        // Leave enough room for a byte preview alongside the five field columns.
        const auto next = event->size().width() >= 900 ? Qt::Horizontal : Qt::Vertical;
        if (next == orientation() || count() != 2) return;
        const auto previousSizes = sizes();
        if (previousSizes.value(0) > 0 && previousSizes.value(1) > 0) {
            if (orientation() == Qt::Horizontal) m_wideSizes = previousSizes;
            else m_narrowSizes = previousSizes;
        }
        setOrientation(next);
        setSizes(next == Qt::Horizontal ? m_wideSizes : m_narrowSizes);
    }

private:
    // The frame list has six columns; short binary frames need little preview width.
    QList<int> m_wideSizes{600, 400};
    QList<int> m_narrowSizes{300, 220};
};

class LogFindEdit final : public QLineEdit {
public:
    std::function<void(bool)> navigateMatch;
    std::function<void()> closeSearch;

protected:
    bool event(QEvent *event) override {
        if (event->type() == QEvent::ShortcutOverride && (m_composing || m_imeJustFinished)) {
            auto *keyEvent = static_cast<QKeyEvent *>(event);
            if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter
                || keyEvent->key() == Qt::Key_Escape) {
                keyEvent->accept();
                return true;
            }
        }
        return QLineEdit::event(event);
    }

    void keyPressEvent(QKeyEvent *event) override {
        const auto key = event->key();
        const bool inputMethodActive = m_composing || m_imeJustFinished;
        if (!inputMethodActive && (key == Qt::Key_Return || key == Qt::Key_Enter)
            && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
            if (navigateMatch) navigateMatch(event->modifiers().testFlag(Qt::ShiftModifier));
            event->accept();
            return;
        }
        if (!inputMethodActive && key == Qt::Key_Escape) {
            if (closeSearch) closeSearch();
            event->accept();
            return;
        }
        QLineEdit::keyPressEvent(event);
    }

    void inputMethodEvent(QInputMethodEvent *event) override {
        const bool wasComposing = m_composing;
        m_composing = !event->preeditString().isEmpty();
        if (wasComposing && !m_composing) {
            // Some IMEs deliver the confirming/cancelling key just after the
            // preedit commit. Leave that event to QLineEdit as well.
            m_imeJustFinished = true;
            QTimer::singleShot(0, this, [this] { m_imeJustFinished = false; });
        }
        QLineEdit::inputMethodEvent(event);
    }

private:
    bool m_composing = false;
    bool m_imeJustFinished = false;
};

class SingleLineLabel final : public QLabel {
public:
    using QLabel::QLabel;
    void setElideMode(Qt::TextElideMode mode) { m_elideMode = mode; }
    QSize minimumSizeHint() const override {
        auto hint = QLabel::minimumSizeHint();
        hint.setWidth(0);
        return hint;
    }
protected:
    void paintEvent(QPaintEvent *event) override {
        if (fontMetrics().horizontalAdvance(text()) <= contentsRect().width()) {
            QLabel::paintEvent(event);
            return;
        }
        QPainter painter(this);
        painter.setFont(font());
        QStyleOption option;
        option.initFrom(this);
        style()->drawPrimitive(QStyle::PE_Widget, &option, &painter, this);
        const QString visible = fontMetrics().elidedText(text(), m_elideMode, contentsRect().width());
        style()->drawItemText(&painter, contentsRect(), int(alignment()) | Qt::TextSingleLine,
                             palette(), isEnabled(), visible, foregroundRole());
    }
private:
    Qt::TextElideMode m_elideMode = Qt::ElideRight;
};

// Keep the editable/model value as the raw port name. Only the popup's first
// column presents the separately cached alias, including a visible COM suffix.
class PortNameDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        auto hint = QStyledItemDelegate::sizeHint(option, index);
        hint.setWidth(qMin(hint.width(), 320));
        return hint;
    }
protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override {
        QStyledItemDelegate::initStyleOption(option, index);
        const QString alias = index.data(PortAliasRole).toString();
        if (!alias.isEmpty()) option->text = QStringLiteral("%1 · %2").arg(alias, index.data().toString());
        option->textElideMode = Qt::ElideMiddle;
    }
};

class PortSelector final : public QComboBox {
public:
    PortSelector() {
        setEditable(true);
        lineEdit()->setPlaceholderText(ms::localized("选择或输入串口", "Select or enter a port"));
        setInsertPolicy(QComboBox::NoInsert);
        setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        setMinimumContentsLength(4);
        auto *ports = new QStandardItemModel(0, 2, this);
        setModel(ports);
        refreshHeaders();
        auto *table = new QTableView;
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setShowGrid(false);
        table->setWordWrap(false);
        table->verticalHeader()->hide();
        table->verticalHeader()->setDefaultSectionSize(28);
        table->horizontalHeader()->setSectionsClickable(false);
        table->setItemDelegateForColumn(0, new PortNameDelegate(table));
        setView(table);
    }

    // Called before the list opens, so it can be brought up to date.
    std::function<void()> beforePopup;

    void refreshHeaders() {
        model()->setHeaderData(0, Qt::Horizontal, ms::localized("别名 / 串口", "Alias / Port"));
        model()->setHeaderData(1, Qt::Horizontal, ms::localized("设备名称 / 型号", "Device / Model"));
    }

    void showPopup() override {
        if (beforePopup) beforePopup();
        auto *table = static_cast<QTableView *>(view());
        table->resizeColumnsToContents();
        const int contentWidth = table->horizontalHeader()->length()
            + style()->pixelMetric(QStyle::PM_ScrollBarExtent) + 16;
        const QRect available = screen()->availableGeometry();
        table->setMinimumWidth(qMin(qMax(width(), contentWidth), available.width() - 8));
        QComboBox::showPopup();
        QWidget *popup = table->window();
        if (popup->isVisible() && popup->geometry().right() > available.right())
            popup->move(available.right() - popup->width() + 1, popup->y());
    }
};

QComboBox *combo(const QStringList &items, const QString &label) {
    auto *result = new QComboBox;
    result->addItems(items);
    result->setAccessibleName(label);
    return result;
}
QLabel *label(const QString &text, const char *role = "muted") {
    auto *result = new QLabel(text);
    result->setProperty("role", role);
    return result;
}
QPushButton *button(const QString &text, ui::Icon glyph, const char *objectName) {
    auto *result = new QPushButton(ui::icon(glyph, ui::IconTone::Button), text);
    result->setObjectName(objectName);
    result->setProperty("_uiIcon", static_cast<int>(glyph));
    result->setIconSize({16, 16});
    result->setAccessibleName(text);
    result->setCursor(Qt::PointingHandCursor);
    return result;
}
QFrame *commandDivider() {
    auto *rule = new QFrame;
    rule->setObjectName("commandDivider");
    rule->setFixedSize(1, 16);
    return rule;
}
void field(QGridLayout *grid, int row, int column, const QString &text, QWidget *control, int span = 1) {
    auto *caption = label(text);
    caption->setBuddy(control);
    control->setAccessibleName(text);
    grid->addWidget(caption, row, column, 1, span);
    grid->addWidget(control, row + 1, column, 1, span);
}
void table(QTableWidget *view) {
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    view->verticalHeader()->hide();
    view->verticalHeader()->setDefaultSectionSize(32);
    view->setShowGrid(false);
    view->setAlternatingRowColors(true);
    view->setWordWrap(false);
}
}

// The panel is built area by area. Each build function returns the root widget
// of its area and stores the controls other code needs in members; the caller
// puts the returned widget into its layout.
void PortPanel::buildUi() {
    auto *root = new QHBoxLayout(this);
    m_rootLayout = root;
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto *workspace = new QWidget;
    auto *main = new QVBoxLayout(workspace);
    main->setContentsMargins(0, 0, 0, 0);
    main->setSpacing(0);
    main->addWidget(buildHeader());

    m_sessionTabs = new QTabWidget;
    m_sessionTabs->setObjectName("sessionTabs");
    m_sessionTabs->addTab(buildMonitorPage(), ui::icon(ui::Icon::Terminal), ms::localized("接收监视", "Monitor"));
    m_sessionTabs->addTab(buildParsePage(), ui::icon(ui::Icon::Protocol), ms::localized("帧解析", "Frame Inspector"));
    main->addWidget(m_sessionTabs, 1);

    QWidget *sendComposer = buildSendComposer();
    main->addWidget(buildTerminalMeta());
    main->addWidget(sendComposer);
    m_notice = new QLabel;
    m_notice->setObjectName("notice");
    m_notice->setTextFormat(Qt::PlainText);
    m_notice->setWordWrap(true);
    m_notice->setMinimumHeight(16);
    m_notice->setMaximumHeight(34);
    main->addWidget(m_notice);
    m_notice->hide();
    root->addWidget(workspace, 1);

    root->addWidget(buildInspector());
    m_inspector->hide();
    // Anchor the narrow-window inspector to the active page's data area.
    // Showing the search controls moves the log independently of its tabs.
    m_sessionTabs->installEventFilter(this);
    m_receive->installEventFilter(this);
    m_terminalMeta->installEventFilter(this);
    connect(m_sessionTabs, &QTabWidget::currentChanged, this, [this] {
        updateToolbarLabels();
        positionInspectorOverlay();
    });
    updateSendSummary();
}

// Channel title, connection badge, device and serial description, and the
// "配置" and "连接串口" buttons.
QWidget *PortPanel::buildHeader() {
    auto *header = new QFrame;
    m_sessionHeader = header;
    header->setObjectName("sessionHeader");
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(14, 5, 12, 5);
    headerLayout->setSpacing(8);
    header->setMinimumHeight(46);
    auto *sessionTitle = new SingleLineLabel(ms::localized("当前通道", "Current channel"));
    sessionTitle->setElideMode(Qt::ElideMiddle);
    m_sessionTitle = sessionTitle;
    m_sessionTitle->setObjectName("sessionTitle");
    m_sessionTitle->setTextFormat(Qt::PlainText);
    m_sessionTitle->setMinimumWidth(64);
    m_sessionTitle->setMaximumWidth(300);
    headerLayout->addWidget(m_sessionTitle);
    m_status = new QLabel(ms::localized("未连接", "Disconnected"));
    m_status->setObjectName("connectionBadge");
    m_status->setProperty("connected", false);
    m_status->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    headerLayout->addWidget(m_status, 0, Qt::AlignVCenter);
    headerLayout->addWidget(commandDivider(), 0, Qt::AlignVCenter);
    m_sessionDevice = new SingleLineLabel;
    m_sessionDevice->setProperty("role", "muted");
    m_sessionDevice->setObjectName("sessionDeviceDescription");
    m_sessionDevice->setTextFormat(Qt::PlainText);
    m_sessionDevice->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    m_sessionDevice->setMinimumWidth(0);
    headerLayout->addWidget(m_sessionDevice);
    m_serialDescription = label({});
    m_serialDescription->setObjectName("sessionSerialDescription");
    m_serialDescription->setTextFormat(Qt::PlainText);
    m_serialDescription->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
    m_serialDescription->setToolTip(ms::localized("波特率 / 数据位、校验位与停止位", "Baud rate / data bits, parity and stop bits"));
    headerLayout->addWidget(m_serialDescription);
    headerLayout->addStretch();
    m_toggleInspector = button(ms::localized("配置", "Configure"), ui::Icon::Settings, "toggleInspectorButton");
    m_toggleInspector->setProperty("role", "quiet");
    m_toggleInspector->setCheckable(true);
    m_toggleInspector->setToolTip(ms::localized("展开或收起当前通道的连接与拆包配置", "Show or hide connection and framing settings for this channel"));
    headerLayout->addWidget(m_toggleInspector);
    m_connect = button(ms::localized("连接串口", "Connect"), ui::Icon::Plug, "connectButton");
    m_connect->setProperty("role", "primary");
    m_connect->setIcon(ui::icon(ui::Icon::Plug, ui::IconTone::OnAccent));
    m_connect->setMinimumWidth(88);
    m_connect->setToolTip(ms::localized("连接或断开当前通道（Ctrl+Shift+D）", "Connect or disconnect this channel (Ctrl+Shift+D)"));
    headerLayout->addWidget(m_connect);
    return header;
}

// The "接收监视" tab: toolbar, search bar and the receive log.
QWidget *PortPanel::buildMonitorPage() {
    auto *rawPage = new QWidget;
    auto *rawLayout = new QVBoxLayout(rawPage);
    rawLayout->setContentsMargins(0, 0, 0, 0);
    rawLayout->setSpacing(0);
    auto *terminalShell = new QFrame;
    terminalShell->setObjectName("terminalShell");
    auto *terminalLayout = new QVBoxLayout(terminalShell);
    terminalLayout->setContentsMargins(0, 0, 0, 0);
    terminalLayout->setSpacing(0);
    m_monitorLayout = terminalLayout;
    terminalLayout->addWidget(buildTerminalToolbar());
    terminalLayout->addWidget(buildSearchBar());
    m_searchBar->hide();
    setTabOrder(m_channelFullscreen, m_logFilterInput);
    buildTerminal();
    connectSearch();
    terminalLayout->addWidget(m_receive, 1);
    setTabOrder(m_findClose, m_receive);
    rawLayout->addWidget(terminalShell, 1);
    return rawPage;
}

// Display format, pause, wrap, find, and the record / log / save / clear /
// fullscreen actions above the receive log.
QWidget *PortPanel::buildTerminalToolbar() {
    auto *rawTools = new QFrame;
    rawTools->setObjectName("terminalToolbar");
    auto *rawToolbar = new QHBoxLayout(rawTools);
    rawToolbar->setContentsMargins(14, 4, 12, 4);
    rawToolbar->setSpacing(5);
    auto *focusContext = new SingleLineLabel;
    focusContext->setElideMode(Qt::ElideMiddle);
    m_focusContext = focusContext;
    m_focusContext->setProperty("role", "section");
    m_focusContext->setObjectName("focusContext");
    m_focusContext->setTextFormat(Qt::PlainText);
    m_focusContext->setMaximumWidth(260);
    m_focusContext->hide();
    rawToolbar->addWidget(m_focusContext);
    m_display = combo({"HEX", QStringLiteral("UTF-8")}, ms::localized("接收显示格式", "Receive format"));
    m_display->setCurrentText(QStringLiteral("UTF-8"));
    m_display->setObjectName("displayFormat");
    m_display->setFixedWidth(84);
    // Pause and wrap are toggle buttons beside the other log actions; the
    // highlighted state shows that they are on.
    m_pause = button(ms::localized("暂停", "Pause"), ui::Icon::Pause, "pauseDisplay");
    m_pause->setProperty("role", "quiet");
    m_pause->setCheckable(true);
    m_pause->setAccessibleName(ms::localized("暂停日志显示", "Pause log display"));
    m_pause->setToolTip(ms::localized("暂停常规显示时，接收、解析和原始录制继续运行；告警与恢复提示仍会写入日志。", "Pause the log display. Reception, decoding and raw recording continue. Alerts and recovery messages are still logged."));
    auto *wrap = button(ms::localized("自动换行", "Wrap lines"), ui::Icon::Wrap, "wrapDisplay");
    m_wrap = wrap;
    wrap->setProperty("role", "quiet");
    wrap->setCheckable(true);
    wrap->setChecked(true);
    wrap->setToolTip(ms::localized("长日志在窗口内自动换行，不改变保存内容", "Wrap long lines to fit the window. Saved logs keep their original line breaks."));
    m_record = button(ms::localized("录制", "Record"), ui::Icon::Record, "recordButton");
    m_record->setProperty("role", "quiet");
    m_record->setAccessibleName(ms::localized("录制原始字节", "Record raw bytes"));
    m_record->setToolTip(ms::localized("将接收到的原始字节录制到文件", "Record raw received bytes to a file"));
    m_textLogButton = button(ms::localized("持续日志", "Text log"), ui::Icon::Terminal, "textLogButton");
    m_textLogButton->setProperty("role", "quiet");
    m_textLogButton->setAccessibleName(ms::localized("持续写入文本日志", "Continuously write a text log"));
    m_textLogButton->setToolTip(ms::localized("把带时间和收发标记的文本日志持续写入文件（UTF-8，追加）；不受 3000 行显示上限、暂停和清屏影响。", "Append timestamped RX/TX entries to a UTF-8 text file. Logging continues when the view is paused, cleared, or reaches its 3,000-line limit."));
    auto *save = button(ms::localized("保存日志", "Save log"), ui::Icon::Save, "saveLogButton");
    m_saveLog = save;
    save->setProperty("role", "quiet");
    save->setToolTip(ms::localized("保存当前通道保留的完整日志（UTF-8）；普通查找不会限制保存内容。", "Save the full retained log for this channel as UTF-8, including lines outside the current search results."));
    auto *clear = button(ms::localized("清屏", "Clear"), ui::Icon::Trash, "clearView");
    m_clearLog = clear;
    clear->setProperty("role", "quiet");
    clear->setAccessibleName(ms::localized("日志清屏", "Clear log display"));
    clear->setToolTip(ms::localized("清除当前日志显示，继续接收并保留计数与解析帧", "Clear the log display and continue receiving. Counters and parsed frames are retained."));
    rawToolbar->addWidget(m_display);
    rawToolbar->addSpacing(3);
    rawToolbar->addWidget(m_pause);
    rawToolbar->addWidget(wrap);
    auto *findLog = button(ms::localized("查找", "Find"), ui::Icon::Search, "logFindButton");
    m_findLog = findLog;
    findLog->setProperty("role", "quiet");
    findLog->setCheckable(true);
    findLog->setChecked(false);
    findLog->setToolTip(ms::localized("展开查找条（Ctrl+F）", "Open the find bar (Ctrl+F)"));
    rawToolbar->addWidget(findLog);
    rawToolbar->addStretch();
    rawToolbar->addWidget(commandDivider(), 0, Qt::AlignVCenter);
    m_stopRepeat = button(ms::localized("停止定时", "Stop repeat"), ui::Icon::Stop, "stopRepeatButton");
    m_stopRepeat->setProperty("role", "danger");
    m_stopRepeat->hide();
    rawToolbar->addWidget(m_stopRepeat);
    rawToolbar->addWidget(m_record);
    rawToolbar->addWidget(m_textLogButton);
    rawToolbar->addWidget(save);
    rawToolbar->addWidget(clear);
    rawToolbar->addWidget(commandDivider(), 0, Qt::AlignVCenter);
    m_channelFullscreen = button(ms::localized("全屏", "Full screen"), ui::Icon::Fullscreen, "channelFullscreenButton");
    m_channelFullscreen->setProperty("role", "quiet");
    m_channelFullscreen->setProperty("actionLabel", true);
    m_channelFullscreen->setCheckable(true);
    m_channelFullscreen->setEnabled(false);
    m_channelFullscreen->setAccessibleName(ms::localized("全屏查看当前通道日志", "View this channel's log in full screen"));
    m_channelFullscreen->setToolTip(ms::localized("全屏查看当前通道日志（F11）", "View this channel's log in full screen (F11)"));
    rawToolbar->addWidget(m_channelFullscreen);
    connect(m_channelFullscreen, &QPushButton::clicked, this, &PortPanel::fullscreenRequested);
    setTabOrder(m_display, m_pause);
    setTabOrder(m_pause, wrap);
    setTabOrder(wrap, findLog);
    setTabOrder(findLog, m_stopRepeat);
    setTabOrder(m_stopRepeat, m_record);
    setTabOrder(m_record, m_textLogButton);
    setTabOrder(m_textLogButton, save);
    setTabOrder(save, clear);
    setTabOrder(clear, m_channelFullscreen);
    m_terminalToolbar = rawTools;
    m_labelledTools = {m_record, m_textLogButton, save, clear};
    for (auto *tool : std::as_const(m_labelledTools)) tool->setProperty("_label", tool->text());
    rawTools->installEventFilter(this);
    return rawTools;
}

// The find bar under the toolbar. It starts hidden; connectSearch() wires it
// to the log once the log exists.
QWidget *PortPanel::buildSearchBar() {
    auto *searchBar = new QFrame;
    m_searchBar = searchBar;
    searchBar->setObjectName("logSearchBar");
    auto *searchLayout = new QHBoxLayout(searchBar);
    searchLayout->setContentsMargins(14, 3, 12, 5);
    searchLayout->setSpacing(5);
    auto *logFilterInput = new LogFindEdit;
    m_logFilterInput = logFilterInput;
    logFilterInput->navigateMatch = [this](bool previous) { navigateSearch(previous); };
    logFilterInput->closeSearch = [this] { closeSearch(); };
    logFilterInput->setObjectName("logFilterInput");
    logFilterInput->setAccessibleName(ms::localized("查找当前通道日志", "Search this channel's log"));
    logFilterInput->setClearButtonEnabled(true);
    logFilterInput->setMinimumWidth(80);
    logFilterInput->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    searchLayout->addWidget(logFilterInput, 1);
    auto *findCount = label(QStringLiteral("0 / 0"));
    m_findCount = findCount;
    findCount->setObjectName("logFindCount");
    findCount->setTextFormat(Qt::PlainText);
    findCount->setAlignment(Qt::AlignCenter);
    findCount->setMinimumWidth(60);
    findCount->setAccessibleName(ms::localized("查找结果", "Search results"));
    searchLayout->addWidget(findCount);
    auto *previousMatch = button({}, ui::Icon::ChevronUp, "findPreviousButton");
    m_findPrevious = previousMatch;
    previousMatch->setProperty("role", "quiet");
    previousMatch->setIconSize({14, 14});
    previousMatch->setFixedWidth(32);
    previousMatch->setAccessibleName(ms::localized("上一处匹配", "Previous match"));
    previousMatch->setToolTip(ms::localized("上一处匹配（Shift+Enter / Shift+F3）", "Previous match (Shift+Enter / Shift+F3)"));
    searchLayout->addWidget(previousMatch);
    auto *nextMatch = button({}, ui::Icon::ChevronDown, "findNextButton");
    m_findNext = nextMatch;
    nextMatch->setProperty("role", "quiet");
    nextMatch->setIconSize({14, 14});
    nextMatch->setFixedWidth(32);
    nextMatch->setAccessibleName(ms::localized("下一处匹配", "Next match"));
    nextMatch->setToolTip(ms::localized("下一处匹配（Enter / F3）", "Next match (Enter / F3)"));
    searchLayout->addWidget(nextMatch);
    auto *onlyMatches = new QCheckBox(ms::localized("只看匹配行", "Matching lines only"));
    m_onlyMatches = onlyMatches;
    onlyMatches->setObjectName("onlyMatchesCheck");
    onlyMatches->setAccessibleName(ms::localized("只看匹配日志行，多词按任意词匹配", "Show log lines matching any keyword"));
    onlyMatches->setToolTip(ms::localized("勾选后按半角逗号、中文逗号或 | 拆分关键词，显示含任意关键词的日志行。", "Show lines matching any keyword. Separate keywords with a comma, a Chinese comma, or a vertical bar (|)."));
    searchLayout->addWidget(onlyMatches);
    auto *closeFind = button({}, ui::Icon::Close, "closeFindBarButton");
    m_findClose = closeFind;
    closeFind->setProperty("role", "quiet");
    closeFind->setIconSize({14, 14});
    closeFind->setFixedWidth(32);
    closeFind->setAccessibleName(ms::localized("关闭查找并恢复全部日志", "Close search and show the full log"));
    closeFind->setToolTip(ms::localized("清空并关闭查找（Esc）", "Clear and close search (Esc)"));
    searchLayout->addWidget(closeFind);
    setTabOrder(logFilterInput, previousMatch);
    setTabOrder(previousMatch, nextMatch);
    setTabOrder(nextMatch, onlyMatches);
    setTabOrder(onlyMatches, closeFind);
    return searchBar;
}

// The receive log and the filter that searches it.
void PortPanel::buildTerminal() {
    m_receive = new ui::TerminalView;
    m_receive->setObjectName("receiveView");
    m_receive->setReadOnly(true);
    m_receive->setMaximumBlockCount(3000);
    m_receive->setMinimumHeight(120);
    m_receive->setAccessibleName(ms::localized("串口接收数据", "Serial receive log"));
    m_receive->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_logFilter = new ui::LogFilter(m_receive);
    connect(m_wrap, &QPushButton::toggled, m_receive, [this](bool enabled) {
        m_receive->setLineWrapMode(enabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    });
}

void PortPanel::updateFindHint() {
    if (m_onlyMatches->isChecked()) {
        m_logFilterInput->setPlaceholderText(ms::localized("关键词，用逗号或 | 分隔", "Keywords separated by commas or |"));
        m_logFilterInput->setToolTip(ms::localized("显示含任一关键词的日志行；支持半角逗号、中文逗号和 | 分隔，不区分大小写。", "Show lines matching any keyword, ignoring case. Separate keywords with commas, Chinese commas, or vertical bars (|)."));
        m_saveLog->setToolTip(!m_logFilter->hasQuery()
            ? ms::localized("保存当前通道全部可见日志（UTF-8）；尚未输入匹配关键词。", "Save all visible log lines as UTF-8. No filter keywords have been entered yet.")
            : ms::localized("仅保存当前可见的匹配日志行（UTF-8）；取消“只看匹配行”可保存全部日志。", "Save only visible matching lines as UTF-8. Clear Matching lines only to save the full log."));
    } else {
        m_logFilterInput->setPlaceholderText(ms::localized("查找文本（Ctrl+F）", "Find text (Ctrl+F)"));
        m_logFilterInput->setToolTip(ms::localized("按整串字面文本查找，不区分大小写；逗号和 | 保持原样。输入时不滚动日志，Enter 跳到下一处，Shift+Enter 上一处。", "Find the exact text, ignoring case. Commas and vertical bars (|) are literal. Press Enter for the next match or Shift+Enter for the previous one."));
        m_saveLog->setToolTip(ms::localized("保存当前通道保留的完整日志（UTF-8）；普通查找不会限制保存内容。", "Save the full retained log for this channel as UTF-8, including lines outside the current search results."));
    }
}

void PortPanel::updateFindCount(int current, int total) {
    const bool hasQuery = m_logFilter->hasQuery();
    const bool noMatch = hasQuery && total == 0;
    m_findCount->setText(noMatch ? ms::localized("无匹配", "No matches")
        : QStringLiteral("%1 / %2").arg(current).arg(total));
    m_findCount->setToolTip(hasQuery
        ? (noMatch ? ms::localized("当前日志中没有匹配内容。", "No matches in this log.")
                   : ms::localized("当前第 %1 处，共 %2 处匹配。", "Match %1 of %2.").arg(current).arg(total))
        : ms::localized("输入文本开始查找。", "Enter text to start searching."));
    m_findPrevious->setEnabled(total > 0);
    m_findNext->setEnabled(total > 0);
    const QString severity = noMatch ? QStringLiteral("error") : QString();
    if (m_findCount->property("severity").toString() != severity) {
        m_findCount->setProperty("severity", severity);
        m_findCount->style()->unpolish(m_findCount);
        m_findCount->style()->polish(m_findCount);
        m_findCount->update();
    }
}

void PortPanel::showSearch(bool focus) {
    m_sessionTabs->setCurrentIndex(0);
    if (m_searchBar->isHidden()) {
        m_searchBar->show();
        ui::reveal(m_searchBar);
    }
    m_findEscape->setEnabled(true);
    const QSignalBlocker block(m_findLog);
    m_findLog->setChecked(true);
    if (focus) {
        m_logFilterInput->setFocus(Qt::ShortcutFocusReason);
        m_logFilterInput->selectAll();
    }
}

void PortPanel::closeSearch() {
    m_logFilterInput->clear();
    m_onlyMatches->setChecked(false);
    m_searchBar->hide();
    m_findEscape->setEnabled(m_logFocus);
    const QSignalBlocker block(m_findLog);
    m_findLog->setChecked(false);
    m_receive->setFocus(Qt::ShortcutFocusReason);
}

void PortPanel::navigateSearch(bool previous) {
    showSearch(false);
    m_logFilter->flushPendingText();
    if (!m_logFilter->hasQuery()) {
        m_logFilterInput->setFocus(Qt::ShortcutFocusReason);
        return;
    }
    if (previous) m_logFilter->previousMatch();
    else m_logFilter->nextMatch();
}

// Connects the find bar, its toolbar button and the find shortcuts to the log
// filter. Needs the toolbar, the find bar and the log to exist.
void PortPanel::connectSearch() {
    connect(m_logFilter, &ui::LogFilter::matchesChanged, m_searchBar,
            [this](int current, int total) { updateFindCount(current, total); });
    // Typing is applied after a short pause; Enter, F3, the arrows and the
    // "only matches" box apply a waiting query at once.
    connect(m_logFilterInput, &QLineEdit::textChanged, m_logFilter, &ui::LogFilter::setTextDebounced);
    connect(m_logFilter, &ui::LogFilter::queryChanged, m_searchBar, [this] { updateFindHint(); });
    connect(m_onlyMatches, &QCheckBox::toggled, m_logFilter, &ui::LogFilter::setOnlyMatches);
    connect(m_onlyMatches, &QCheckBox::toggled, m_searchBar, [this] { updateFindHint(); });
    m_findEscape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    m_findEscape->setObjectName("logFindCloseShortcut");
    m_findEscape->setContext(Qt::WindowShortcut);
    m_findEscape->setEnabled(false);
    connect(m_channelFullscreen, &QPushButton::toggled, m_findEscape, [this](bool full) {
        m_findEscape->setEnabled(full || !m_searchBar->isHidden());
    });
    connect(m_findLog, &QPushButton::toggled, m_searchBar, [this](bool visible) {
        if (visible) showSearch(true);
        else closeSearch();
    });
    connect(m_findClose, &QPushButton::clicked, m_searchBar, [this] { closeSearch(); });
    connect(m_findPrevious, &QPushButton::clicked, m_searchBar, [this] { navigateSearch(true); });
    connect(m_findNext, &QPushButton::clicked, m_searchBar, [this] { navigateSearch(false); });
    auto *findShortcut = new QShortcut(QKeySequence::Find, this);
    findShortcut->setObjectName("logFindShortcut");
    findShortcut->setContext(Qt::WindowShortcut);
    connect(findShortcut, &QShortcut::activated, this, [this] { showSearch(true); });
    auto *nextShortcut = new QShortcut(QKeySequence(Qt::Key_F3), this);
    nextShortcut->setObjectName("logFindNextShortcut");
    nextShortcut->setContext(Qt::WindowShortcut);
    connect(nextShortcut, &QShortcut::activated, this, [this] { navigateSearch(false); });
    auto *previousShortcut = new QShortcut(QKeySequence(Qt::ShiftModifier | Qt::Key_F3), this);
    previousShortcut->setObjectName("logFindPreviousShortcut");
    previousShortcut->setContext(Qt::WindowShortcut);
    connect(previousShortcut, &QShortcut::activated, this, [this] { navigateSearch(true); });
    connect(m_findEscape, &QShortcut::activated, this, [this] {
        if (m_searchBar->isVisible()) closeSearch();
        else if (m_logFocus) emit fullscreenRequested(false);
    });
    updateFindHint();
    updateFindCount(m_logFilter->currentMatch(), m_logFilter->matchCount());
}

// Channel counters between the active view and the send bar.
QWidget *PortPanel::buildTerminalMeta() {
    auto *terminalMeta = new QFrame;
    m_terminalMeta = terminalMeta;
    terminalMeta->setObjectName("terminalMeta");
    auto *metaLayout = new QHBoxLayout(terminalMeta);
    metaLayout->setContentsMargins(14, 1, 12, 1);
    terminalMeta->setMinimumHeight(27);
    m_counters = new ChannelCounters;
    m_counters->setObjectName("counters");
    m_counters->setTextFormat(Qt::PlainText);
    m_counters->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    metaLayout->addWidget(m_counters, 1);
    return terminalMeta;
}

void PortPanel::updateCounters() {
    m_counters->setReadings(m_rx, m_tx, m_frameCount, m_invalid, m_discarded);
}

void PortPanel::retranslateView() {
    m_counters->refreshCaptions();
    m_frameUtf8Preview->setPlaceholderText(ms::localized("请选择一帧", "Select a frame"));
    // The heading and the accessible texts carry the frame number or mode.
    const bool hexDump = m_previewHexDump;
    m_previewHexDump = !hexDump;
    setPreviewHexDump(hexDump);
    decodeSelectedFrame();
    updateFieldControls();
    static_cast<PortSelector *>(m_port)->refreshHeaders();
    updateFindHint();
    updateFindCount(m_logFilter->currentMatch(), m_logFilter->matchCount());
    updateSendSummary();
    updateToolbarLabels();
}

QWidget *PortPanel::buildParsePage() {
    auto *parsePage = new QWidget;
    auto *parseLayout = new QVBoxLayout(parsePage);
    parseLayout->setContentsMargins(8, 4, 8, 4);
    auto *parseSplit = new FrameInspectorSplit;
    auto *framePage = new QWidget;
    auto *frameLayout = new QVBoxLayout(framePage);
    frameLayout->setContentsMargins(0, 0, 0, 0);
    frameLayout->setSpacing(0);
    auto *frameHeading = new QFrame;
    frameHeading->setObjectName("frameListHeading");
    frameHeading->setMinimumHeight(36);
    auto *frameToolbar = new QHBoxLayout(frameHeading);
    frameToolbar->setContentsMargins(8, 0, 4, 0);
    frameToolbar->addWidget(label(ms::localized("接收帧", "Received frames"), "section"));
    frameToolbar->addStretch();
    m_previousFrame = button(ms::localized("上一帧", "Previous frame"), ui::Icon::ChevronUp, "previousFrameButton");
    m_nextFrame = button(ms::localized("下一帧", "Next frame"), ui::Icon::ChevronDown, "nextFrameButton");
    for (auto *step : {m_previousFrame, m_nextFrame}) {
        step->setProperty("role", "quiet");
        step->setEnabled(false);
        frameToolbar->addWidget(step);
    }
    frameLayout->addWidget(frameHeading);
    m_frames = new QTableWidget(0, FrameColumnCount);
    m_frames->setObjectName("frames");
    m_frames->setAccessibleName(ms::localized("接收帧", "Received frames"));
    m_frames->setHorizontalHeaderLabels({ms::localized("帧号", "Frame #"), ms::localized("接收时间", "Received"), ms::localized("间隔", "Interval"),
                                         ms::localized("字节", "Bytes"), ms::localized("校验", "Check"), ms::localized("帧数据 HEX", "Frame data (HEX)")});
    m_frames->horizontalHeaderItem(FrameTimeColumn)->setToolTip(ms::localized("读到这一帧最后一段数据的时间，同一次读取的多帧时间相同", "When the read that completed the frame arrived. Frames from the same read share it."));
    m_frames->horizontalHeaderItem(FrameIntervalColumn)->setToolTip(ms::localized("与上一帧接收时间的差", "Time since the previous frame"));
    m_frames->horizontalHeaderItem(FrameIntervalColumn)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    table(m_frames);
    m_frames->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_frames->setColumnWidth(FrameSequenceColumn, 58);
    m_frames->setColumnWidth(FrameTimeColumn, 136);
    m_frames->setColumnWidth(FrameIntervalColumn, 74);
    m_frames->setColumnWidth(FrameSizeColumn, 52);
    m_frames->setColumnWidth(FrameCheckColumn, 80);
    m_frames->horizontalHeader()->setStretchLastSection(true);
    frameLayout->addWidget(m_frames, 1);
    parseSplit->addWidget(framePage);

    auto *details = new QSplitter(Qt::Vertical);
    m_frameDetailsSplit = details;
    details->setChildrenCollapsible(false);
    details->setHandleWidth(5);
    auto *previewPage = new QWidget;
    auto *previewLayout = new QVBoxLayout(previewPage);
    previewLayout->setContentsMargins(0, 0, 0, 0);
    previewLayout->setSpacing(0);
    auto *previewToolbar = new QHBoxLayout;
    previewToolbar->setContentsMargins(8, 2, 4, 2);
    previewToolbar->setSpacing(4);
    m_framePreviewHeading = label(ms::localized("整帧 UTF-8 文本", "Full frame · UTF-8"), "section");
    previewToolbar->addWidget(m_framePreviewHeading, 1);
    m_addSelectionField = button(ms::localized("选区建字段", "Field from selection"), ui::Icon::Plus, "addSelectionFieldButton");
    m_addSelectionField->setProperty("role", "secondary");
    previewToolbar->addWidget(m_addSelectionField);
    m_toggleFrameFields = button(ms::localized("字段解析", "Fields"), ui::Icon::ChevronDown, "toggleFrameFieldsButton");
    m_toggleFrameFields->setProperty("role", "quiet");
    m_toggleFrameFields->setCheckable(true);
    m_toggleFrameFields->setToolTip(ms::localized("展开或收起当前通道的字段规则", "Show or hide the field rules for this channel"));
    previewToolbar->addWidget(m_toggleFrameFields);
    previewLayout->addLayout(previewToolbar);
    m_frameUtf8Preview = new QPlainTextEdit;
    m_frameUtf8Preview->setObjectName("frameUtf8Preview");
    m_frameUtf8Preview->setAccessibleName(ms::localized("所选帧的 UTF-8 文本", "Selected frame as UTF-8 text"));
    m_frameUtf8Preview->setAccessibleDescription(ms::localized("选中一段文字后可创建 UTF-8 字段", "Select text to create a UTF-8 field"));
    m_frameUtf8Preview->setPlaceholderText(ms::localized("请选择一帧", "Select a frame"));
    m_frameUtf8Preview->setReadOnly(true);
    m_frameUtf8Preview->setUndoRedoEnabled(false);
    m_frameUtf8Preview->setTabChangesFocus(true);
    // Leave room for two text lines, the document margin and the styled frame.
    m_frameUtf8Preview->setMinimumHeight(2 * m_frameUtf8Preview->fontMetrics().lineSpacing() + 28);
    m_framePreviewHeading->setBuddy(m_frameUtf8Preview);
    m_frameUtf8Preview->viewport()->installEventFilter(this);
    previewLayout->addWidget(m_frameUtf8Preview, 1);
    details->addWidget(previewPage);
    auto *fieldPage = new QWidget;
    m_fieldDetailsPanel = fieldPage;
    auto *fieldLayout = new QVBoxLayout(fieldPage);
    fieldLayout->setContentsMargins(0, 0, 0, 0);
    fieldLayout->setSpacing(0);
    auto *fieldHeading = new QFrame;
    fieldHeading->setObjectName("fieldDetailsHeading");
    fieldHeading->setMinimumHeight(36);
    auto *fieldToolbar = new QHBoxLayout(fieldHeading);
    fieldToolbar->setContentsMargins(8, 0, 4, 0);
    fieldToolbar->setSpacing(4);
    fieldToolbar->addWidget(label(ms::localized("字段规则", "Field rules"), "section"));
    fieldToolbar->addStretch();
    auto *add = button(ms::localized("手动添加", "Add manually"), ui::Icon::Plus, "addFieldButton");
    auto *remove = button(ms::localized("删除", "Remove"), ui::Icon::Trash, "removeFieldButton");
    m_addField = add;
    m_removeField = remove;
    add->setProperty("role", "quiet");
    remove->setProperty("role", "quiet");
    fieldToolbar->addWidget(add);
    fieldToolbar->addWidget(remove);
    fieldLayout->addWidget(fieldHeading);
    m_fieldGuide = label({});
    m_fieldGuide->setObjectName("frameFieldGuide");
    m_fieldGuide->setTextFormat(Qt::PlainText);
    m_fieldGuide->setWordWrap(true);
    m_fieldGuide->setContentsMargins(8, 4, 8, 4);
    fieldLayout->addWidget(m_fieldGuide);
    m_fields = new QTableWidget(0, 5);
    m_fields->setObjectName("fields");
    m_fields->setAccessibleName(ms::localized("所选帧字段", "Selected frame fields"));
    m_fields->setHorizontalHeaderLabels({ms::localized("字段名", "Field name"), ms::localized("起始字节", "Start byte"), ms::localized("读取格式", "Read as"), ms::localized("字节数", "Byte count"), ms::localized("解码结果", "Decoded value")});
    table(m_fields);
    m_fields->horizontalHeaderItem(1)->setToolTip(ms::localized("从帧起始位置计算的字节偏移，从 0 开始", "Byte offset from the start of the frame, starting at 0"));
    m_fields->horizontalHeaderItem(3)->setToolTip(ms::localized("HEX、ASCII 和 UTF-8 字段的字节数", "Number of bytes in HEX, ASCII and UTF-8 fields"));
    m_fields->setColumnWidth(0, 82);
    m_fields->setColumnWidth(1, 86);
    m_fields->setColumnWidth(2, 112);
    m_fields->setColumnWidth(3, 86);
    m_fields->horizontalHeader()->setStretchLastSection(true);
    fieldLayout->addWidget(m_fields, 1);
    details->addWidget(fieldPage);
    details->setSizes({120, 280});
    connect(m_toggleFrameFields, &QPushButton::toggled, this, [this](bool expanded) {
        const auto glyph = expanded ? ui::Icon::ChevronUp : ui::Icon::ChevronDown;
        m_toggleFrameFields->setProperty("_uiIcon", static_cast<int>(glyph));
        m_toggleFrameFields->setIcon(ui::icon(glyph, ui::IconTone::Muted));
        updateFieldControls();
    });
    connect(m_frameUtf8Preview, &QPlainTextEdit::selectionChanged, this, [this] {
        if (m_frameUtf8Preview->textCursor().hasSelection() && selectedFrameRow() >= 0)
            m_frameSelectedByUser = true;
        updateFieldControls();
    });
    connect(m_addSelectionField, &QPushButton::clicked, this, [this] {
        if (const auto range = selectedTextByteRange()) {
            m_toggleFrameFields->setChecked(true);
            addFieldFromRange(range->offset, range->length, m_previewHexDump ? ms::FieldType::Hex : ms::FieldType::Utf8);
        }
    });
    updateFieldControls();
    parseSplit->addWidget(details);
    parseSplit->setSizes({300, 220});
    parseLayout->addWidget(parseSplit, 1);
    return parsePage;
}

std::optional<ms::ByteRange> PortPanel::selectedTextByteRange() const {
    const auto cursor = m_frameUtf8Preview->textCursor();
    if (!cursor.hasSelection() || !m_decodedFrameValid) return std::nullopt;
    if (m_previewHexDump)
        return ms::hexDumpSelectionRange(int(m_decodedFrame.size()), cursor.selectionStart(), cursor.selectionEnd(), m_previewBytesPerLine);
    return ms::utf8SelectionRange(m_decodedFrame, cursor.selectionStart(), cursor.selectionEnd());
}

void PortPanel::updateFieldControls() {
    const bool expanded = m_toggleFrameFields->isChecked();
    const bool hasFields = m_fields->rowCount() > 0;
    const bool firstField = hasFields && m_fields->isHidden();
    updateFieldGuide();
    m_fields->setVisible(hasFields);
    m_removeField->setVisible(hasFields);
    m_removeField->setEnabled(m_fields->selectionModel()->isSelected(m_fields->currentIndex()));
    // An empty editor only needs its toolbar and hint. Give the first rule
    // enough space to read its result, then honour the user's splitter sizes.
    const auto *layout = m_fieldDetailsPanel->layout();
    const int hintHeight = qMax(layout->sizeHint().height(), layout->totalHeightForWidth(m_fieldDetailsPanel->width()));
    m_fieldDetailsPanel->setMaximumHeight(hasFields ? QWIDGETSIZE_MAX : hintHeight);
    m_fieldDetailsPanel->setVisible(expanded);
    if (firstField && expanded) m_frameDetailsSplit->setSizes({200, 300});

    const bool hasSelection = m_frameUtf8Preview->textCursor().hasSelection();
    const auto range = selectedTextByteRange();
    m_addSelectionField->setVisible(expanded || hasSelection);
    m_addSelectionField->setEnabled(range.has_value());
    if (m_previewHexDump) {
        m_addSelectionField->setToolTip(range
            ? ms::localized("从字节 %1 开始读取 %2 个字节，作为 HEX 字段；可再改成数值格式", "Read %2 bytes starting at byte %1 as a HEX field. You can then change it to a numeric format.").arg(range->offset).arg(range->length)
            : ms::localized("在 HEX 视图中选中字节后即可添加字段", "Select bytes in the hex dump to create a field"));
    } else {
        m_addSelectionField->setToolTip(range
            ? ms::localized("从字节 %1 开始读取 %2 个字节，作为 UTF-8 字段", "Read %2 bytes starting at byte %1 as a UTF-8 field").arg(range->offset).arg(range->length)
            : ms::localized("在帧文本中选中完整字符后即可添加字段", "Select whole characters in the frame text to create a field"));
    }
}

void PortPanel::updateFieldGuide() {
    if (!m_toggleFrameFields->isChecked()) return;
    if (!m_fields->rowCount()) {
        m_fieldGuide->setText(ms::localized("在上方拖选文字或字节后点“选区建字段”，或点“手动添加”读取协议里的数值。",
            "Select text or bytes above and choose “Field from selection”, or use “Add manually” to read a numeric field."));
        return;
    }
    const int row = m_fields->currentRow();
    if (!m_decodedFrameValid || row < 0 || !m_fields->selectionModel()->isSelected(m_fields->currentIndex())) {
        m_fieldGuide->setText(ms::localized("选中一帧和一条字段规则，可核对读取的原始字节。", "Select a frame and a field rule to inspect its source bytes."));
        return;
    }
    const int offset = static_cast<QSpinBox *>(m_fields->cellWidget(row, 1))->value();
    const int length = static_cast<QSpinBox *>(m_fields->cellWidget(row, 3))->value();
    const qsizetype available = qMax<qsizetype>(0, m_decodedFrame.size() - offset);
    if (length > available) {
        m_fieldGuide->setText(ms::localized("这帧共 %1 字节，从起始字节 %2 最多还能读取 %3 字节。", "This frame has %1 bytes. Only %3 bytes are available from offset %2.")
            .arg(m_decodedFrame.size()).arg(offset).arg(available));
        return;
    }
    const int shown = qMin(12, length);
    auto hex = QString::fromLatin1(m_decodedFrame.mid(offset, shown).toHex(' ').toUpper());
    if (shown < length) hex += QStringLiteral(" …");
    m_fieldGuide->setText(ms::localized("从字节 %1 读取 %2 字节 · 原始 HEX  %3", "Read %2 bytes at offset %1 · Source HEX  %3").arg(offset).arg(length).arg(hex));
}

// The send box with its buttons, and the format / line ending / repeat
// options that open below it.
QWidget *PortPanel::buildSendComposer() {
    auto *sendComposer = new QFrame;
    m_sendComposer = sendComposer;
    sendComposer->setObjectName("sendComposer");
    auto *sendLayout = new QVBoxLayout(sendComposer);
    sendLayout->setContentsMargins(12, 5, 12, 5);
    sendLayout->setSpacing(6);
    auto *sendRow = new QHBoxLayout;
    sendRow->setSpacing(5);
    m_send = new QLineEdit;
    m_send->setObjectName("sendInput");
    m_send->setMaxLength(131072);
    m_send->setAccessibleName(ms::localized("发送内容", "Send data"));
    m_send->setPlaceholderText(ms::localized("输入发送内容", "Enter data to send"));
    m_send->setToolTip(ms::localized("按回车发送；按上、下方向键翻看最近发送过的内容。", "Press Enter to send. Use the Up and Down arrow keys to browse recent messages."));
    m_send->installEventFilter(this);
    connect(m_send, &QLineEdit::textEdited, this, [this] { m_historyIndex = -1; });
    auto *sendButton = button(ms::localized("发送", "Send"), ui::Icon::Send, "sendButton");
    m_sendButton = sendButton;
    sendButton->setProperty("role", "primary");
    sendButton->setIcon(ui::icon(ui::Icon::Send, ui::IconTone::OnAccent));
    sendButton->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return));
    sendButton->setToolTip(ms::localized("发送当前内容（Ctrl+Enter）", "Send this message (Ctrl+Enter)"));
    sendRow->addWidget(m_send, 1);
    m_quickButton = button(ms::localized("常用指令", "Commands"), ui::Icon::Grid, "quickCommandsButton");
    m_quickButton->setProperty("role", "quiet");
    m_quickButton->setToolTip(ms::localized("选用已保存的指令，或把当前内容连同格式和换行保存下来", "Use a saved command or save this message with its format and line ending"));
    m_quickMenu = new QMenu(m_quickButton);
    m_quickMenu->setObjectName("quickCommandsMenu");
    m_quickMenu->setToolTipsVisible(true);
    connect(m_quickMenu, &QMenu::aboutToShow, this, &PortPanel::fillQuickCommandMenu);
    connect(m_quickButton, &QPushButton::clicked, this, &PortPanel::showQuickCommands);
    sendRow->addWidget(m_quickButton);
    auto *toggleSendOptions = button(ms::localized("发送设置", "Send settings"), ui::Icon::Settings, "toggleSendOptionsButton");
    m_toggleSendOptions = toggleSendOptions;
    toggleSendOptions->setProperty("role", "quiet");
    toggleSendOptions->setCheckable(true);
    toggleSendOptions->setToolTip(ms::localized("展开格式、换行和定时发送选项", "Show format, line ending and repeat options"));
    sendRow->addWidget(toggleSendOptions);
    sendRow->addSpacing(3);
    sendRow->addWidget(sendButton);
    sendLayout->addLayout(sendRow);
    auto *sendOptionsPage = new QWidget;
    sendOptionsPage->setObjectName("sendOptions");
    auto *sendOptions = new QHBoxLayout(sendOptionsPage);
    sendOptions->setContentsMargins(0, 0, 0, 0);
    sendOptions->setSpacing(10);
    m_sendFormat = combo({QStringLiteral("UTF-8"), "HEX"}, ms::localized("发送格式", "Send format"));
    m_sendFormat->setFixedWidth(112);
    m_lineEnding = combo({ms::localized("无换行", "No line ending"), "CRLF", "LF", "CR"}, ms::localized("追加换行", "Line ending"));
    m_lineEnding->setMinimumWidth(98);
    m_lineEnding->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_repeat = new QCheckBox(ms::localized("定时发送", "Repeat"));
    m_repeat->setObjectName("repeatSend");
    m_interval = new QSpinBox;
    m_interval->setObjectName("sendInterval");
    m_interval->setAccessibleName(ms::localized("发送间隔（毫秒）", "Send interval (milliseconds)"));
    m_interval->setKeyboardTracking(false);
    m_interval->setToolTip(ms::localized("20–3600000 ms；输入后按回车或移开焦点生效。", "20–3600000 ms. Press Enter or leave the field to apply."));
    m_interval->setRange(20, 3600000);
    m_interval->setValue(1000);
    m_interval->setSuffix(" ms");
    m_interval->setFixedWidth(116);
    sendOptions->addWidget(m_sendFormat);
    sendOptions->addWidget(m_lineEnding);
    sendOptions->addStretch();
    sendOptions->addWidget(m_repeat);
    sendOptions->addWidget(m_interval);
    sendLayout->addWidget(sendOptionsPage);
    sendOptionsPage->hide();
    connect(toggleSendOptions, &QPushButton::toggled, sendOptionsPage, [this, toggleSendOptions, sendOptionsPage](bool expanded) {
        if (!expanded && m_repeat->isChecked()) {
            toggleSendOptions->setChecked(true);
            return;
        }
        const bool opening = expanded && sendOptionsPage->isHidden();
        sendOptionsPage->setVisible(expanded);
        if (opening) ui::reveal(sendOptionsPage);
    });
    connect(m_sendFormat, &QComboBox::currentIndexChanged, sendComposer, [this] { updateSendSummary(); });
    connect(m_lineEnding, &QComboBox::currentIndexChanged, sendComposer, [this] { updateSendSummary(); });
    connect(m_repeat, &QCheckBox::toggled, sendComposer, [this] { updateSendSummary(); });
    connect(m_stopRepeat, &QPushButton::clicked, m_repeat, [this] { m_repeat->setChecked(false); });
    return sendComposer;
}

// The "发送设置" button doubles as a summary of the current send options.
void PortPanel::updateSendSummary() {
    const QString format = m_sendFormat->currentIndex() == 0 ? QStringLiteral("UTF-8") : QStringLiteral("HEX");
    m_toggleSendOptions->setText(QStringLiteral("%1 / %2%3").arg(format, m_lineEnding->currentText(),
        m_repeat->isChecked() ? ms::localized(" / 定时中", " / repeating") : QString()));
    m_toggleSendOptions->setToolTip(ms::localized("展开格式、换行和定时发送选项；定时发送运行时保持展开，取消勾选可停止", "Show format, line ending and repeat options. Clear Repeat to stop periodic sending."));
    if (m_repeat->isChecked()) m_toggleSendOptions->setChecked(true);
    updateFocusContext();
}

// The settings panel on the right: heading, "连接" tab and "拆包" tab.
QWidget *PortPanel::buildInspector() {
    auto *inspector = new QFrame;
    m_inspector = inspector;
    inspector->setObjectName("connectionInspector");
    inspector->setFixedWidth(244);
    auto *inspectorLayout = new QVBoxLayout(inspector);
    inspectorLayout->setContentsMargins(14, 10, 12, 10);
    inspectorLayout->setSpacing(8);
    auto *inspectorHeading = new QHBoxLayout;
    auto *settingsIcon = new QLabel;
    settingsIcon->setObjectName("inspectorSettingsIcon");
    settingsIcon->setProperty("_uiIcon", static_cast<int>(ui::Icon::Settings));
    settingsIcon->setProperty("_uiIconSize", 18);
    settingsIcon->setPixmap(ui::icon(ui::Icon::Settings).pixmap(18, 18));
    inspectorHeading->addWidget(settingsIcon);
    inspectorHeading->addWidget(label(ms::localized("通道配置", "Channel settings"), "section"));
    inspectorHeading->addStretch();
    auto *closeInspector = button(ms::localized("收起", "Close"), ui::Icon::Close, "closeInspectorButton");
    closeInspector->setProperty("role", "quiet");
    inspectorHeading->addWidget(closeInspector);
    connect(closeInspector, &QPushButton::clicked, m_toggleInspector, [this] { m_toggleInspector->setChecked(false); });
    connect(m_toggleInspector, &QPushButton::toggled, inspector, [this](bool visible) {
        updateInspectorPlacement();
        m_inspector->setVisible(visible && !m_logFocus);
        if (visible && !m_logFocus) ui::reveal(m_inspector);
    });
    inspectorLayout->addLayout(inspectorHeading);
    m_inspectorTabs = new QTabWidget;
    m_inspectorTabs->setObjectName("inspectorTabs");
    m_inspectorTabs->addTab(buildConnectionPage(), ms::localized("连接", "Connection"));
    m_inspectorTabs->addTab(buildProtocolPage(), ms::localized("拆包", "Framing"));
    inspectorLayout->addWidget(m_inspectorTabs, 1);
    return inspector;
}

// "连接" tab: port, alias, serial parameters and the response watch.
QWidget *PortPanel::buildConnectionPage() {
    auto *connectionPage = new QWidget;
    auto *connectionLayout = new QVBoxLayout(connectionPage);
    connectionLayout->setContentsMargins(0, 10, 0, 0);
    connectionLayout->setSpacing(10);
    auto *serial = new QGridLayout;
    serial->setHorizontalSpacing(10);
    serial->setVerticalSpacing(7);
    auto *portSelector = new PortSelector;
    // Ports plugged in or removed since the last look show up when the list opens.
    portSelector->beforePopup = [this] { refreshPorts(true); };
    m_port = portSelector;
    m_port->setObjectName("portSelector");
    m_portDescription = label({});
    m_portDescription->setObjectName("portDeviceDescription");
    m_portDescription->setTextFormat(Qt::PlainText);
    m_portDescription->setWordWrap(true);
    m_portDescription->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_portAliasInput = new QLineEdit;
    m_portAliasInput->setObjectName("portAliasInput");
    m_portAliasInput->setAccessibleName(ms::localized("端口别名", "Port alias"));
    m_portAliasInput->setPlaceholderText(ms::localized("例如：主控板（可选）", "e.g. Main board (optional)"));
    m_portAliasInput->setClearButtonEnabled(true);
    m_portAliasInput->setEnabled(false);
    m_portAliasInput->setToolTip(ms::localized("选择串口后可设置别名，仅在本次运行有效。", "Select a port to set an alias for this session."));
    m_baud = combo({"1200", "2400", "4800", "9600", "19200", "38400", "57600", "115200", "230400", "460800", "921600"}, ms::localized("波特率", "Baud rate"));
    m_baud->setEditable(true);
    m_baud->setCurrentText("115200");
    m_dataBits = combo({"8", "7", "6", "5"}, ms::localized("数据位", "Data bits"));
    m_parity = combo({ms::localized("无", "None"), ms::localized("奇", "Odd"), ms::localized("偶", "Even"), "Mark", "Space"}, ms::localized("校验位", "Parity"));
    m_stopBits = combo({"1", "1.5", "2"}, ms::localized("停止位", "Stop bits"));
    m_flow = combo({}, ms::localized("流控", "Flow control"));
    m_flow->setObjectName("flowControlSelector");
    m_flow->addItem(ms::localized("无", "None"), static_cast<int>(ms::FlowControl::None));
    m_flow->addItem(QStringLiteral("RTS/CTS"), static_cast<int>(ms::FlowControl::RtsCts));
    m_flow->addItem(QStringLiteral("XON/XOFF"), static_cast<int>(ms::FlowControl::XonXoff));
#ifdef Q_OS_WIN
    m_flow->addItem(QStringLiteral("DTR/DSR"), static_cast<int>(ms::FlowControl::DtrDsr));
    m_flow->setItemData(m_flow->count() - 1,
        ms::localized("DTR/DSR 硬件流控（Windows），需要设备和串口驱动支持。", "DTR/DSR hardware flow control (Windows). Requires support from the device and serial driver."), Qt::ToolTipRole);
#endif
    m_flow->setCurrentIndex(0);
    field(serial, 0, 0, ms::localized("串口", "Serial port"), m_port, 2);
    serial->addWidget(m_portDescription, 2, 0, 1, 2);
    field(serial, 3, 0, ms::localized("端口别名", "Port alias"), m_portAliasInput, 2);
    field(serial, 6, 0, ms::localized("波特率", "Baud rate"), m_baud, 2);
    field(serial, 9, 0, ms::localized("数据位", "Data bits"), m_dataBits);
    field(serial, 9, 1, ms::localized("停止位", "Stop bits"), m_stopBits);
    field(serial, 12, 0, ms::localized("校验位", "Parity"), m_parity);
    field(serial, 12, 1, ms::localized("流控", "Flow control"), m_flow);
    serial->setColumnStretch(0, 1);
    serial->setColumnStretch(1, 1);
    connectionLayout->addLayout(serial);
    auto *connectionHint = label(ms::localized("连接中可直接修改波特率、数据位、停止位、校验位和流控，选好即生效；更换串口需先断开。",
                                               "While connected, baud rate, data bits, stop bits, parity and flow control apply as soon as you change them. Disconnect to change the port."));
    connectionHint->setWordWrap(true);
    connectionLayout->addWidget(connectionHint);
    connectionLayout->addStretch();
    m_connectionScroll = new QScrollArea;
    m_connectionScroll->setObjectName("connectionSettingsScroll");
    m_connectionScroll->setWidgetResizable(true);
    m_connectionScroll->setFrameShape(QFrame::NoFrame);
    m_connectionScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_connectionScroll->setWidget(connectionPage);
    return m_connectionScroll;
}

// "拆包" tab: framing mode, delimiter, frame length, checksum and the apply button.
QWidget *PortPanel::buildProtocolPage() {
    auto *protocolPage = new QWidget;
    auto *protocolLayout = new QVBoxLayout(protocolPage);
    protocolLayout->setContentsMargins(0, 10, 0, 0);
    protocolLayout->setSpacing(10);
    auto *protocol = new QGridLayout;
    protocol->setVerticalSpacing(7);
    m_framing = combo({ms::localized("原始数据块", "Raw chunks"), ms::localized("分隔符拆包", "Delimited"), ms::localized("定长拆包", "Fixed length")}, ms::localized("拆包方式", "Framing mode"));
    m_framing->setObjectName("framing");
    m_delimiter = new QLineEdit("0A");
    m_delimiter->setPlaceholderText("0D 0A");
    m_delimiter->setMaxLength(192);
    m_delimiter->setToolTip(ms::localized("输入 HEX 字节。分隔符保留在完整帧中，例如 0D 0A。", "Enter HEX bytes such as 0D 0A. The complete frame retains the delimiter."));
    m_frameLength = new QSpinBox;
    m_frameLength->setObjectName("frameLength");
    m_frameLength->setRange(1, 65536);
    m_frameLength->setValue(16);
    m_frameLength->setSuffix(ms::localized(" 字节", " bytes"));
    m_checksum = combo({ms::localized("不校验", "No checksum"), "CRC16 / Modbus", "SUM8", "XOR8"}, ms::localized("帧尾校验", "Checksum"));
    m_checksum->setObjectName("checksum");
    m_checksum->setToolTip(ms::localized("CRC16 为 Modbus 算法，低字节在前。SUM8/XOR8 用末字节校验。分隔符不参与校验。", "CRC16 uses Modbus, low byte first. SUM8 and XOR8 use the last byte. Delimiters are excluded from the checksum."));
    field(protocol, 0, 0, ms::localized("拆包方式", "Framing mode"), m_framing);
    field(protocol, 3, 0, ms::localized("分隔符 HEX", "Delimiter (HEX)"), m_delimiter);
    field(protocol, 6, 0, ms::localized("完整帧长度", "Frame length"), m_frameLength);
    field(protocol, 9, 0, ms::localized("帧尾校验", "Checksum"), m_checksum);
    protocolLayout->addLayout(protocol);
    auto *apply = button(ms::localized("应用拆包设置", "Apply framing"), ui::Icon::Check, "applyProtocol");
    m_applyProtocol = apply;
    protocolLayout->addWidget(apply);
    auto *protocolHint = label(ms::localized("应用会清空未完成帧；分隔符不参与校验。", "Applying clears any partial frame. Delimiters are excluded from the checksum."));
    protocolHint->setWordWrap(true);
    protocolLayout->addWidget(protocolHint);
    auto *binaryHint = label(ms::localized("二进制协议的载荷或校验值可能等于分隔符，帧可能被切错，建议用定长拆包。带校验时，帧长度须大于校验尾长度。", "Binary payloads and checksums can contain the delimiter and split a frame early. Use fixed-length framing for this case. The frame must be longer than its checksum."));
    binaryHint->setObjectName("framingBinaryHint");
    binaryHint->setWordWrap(true);
    protocolLayout->addWidget(binaryHint);
    protocolLayout->addStretch();
    // Scrolls in a low window instead of pushing the send bar out of view.
    auto *protocolScroll = new QScrollArea;
    protocolScroll->setObjectName("protocolSettingsScroll");
    protocolScroll->setWidgetResizable(true);
    protocolScroll->setFrameShape(QFrame::NoFrame);
    protocolScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    protocolScroll->setWidget(protocolPage);
    return protocolScroll;
}
