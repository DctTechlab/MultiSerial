#include "mainwindow.h"
#include "portpanel.h"
#include "ui/language.h"
#include "ui/motion.h"
#include "ui/theme.h"
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QFile>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QShortcut>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTime>
#include <QTimer>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <algorithm>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dbt.h>
#include <dwmapi.h>
#endif

namespace {
enum ItemRole { TitleRole = Qt::UserRole + 1, DetailRole, ConnectedRole, RxRole, TxRole, AlertRole, AliasRole, PortNameRole, RxTrendRole };
constexpr int rxSampleCount = 8;
constexpr int minimumRailWidth = 180;
constexpr int maximumRailWidth = 340;
constexpr int minimumWorkspaceWidth = 640;

QString byteCount(quint64 count) {
    if (count < 1024) return QString::number(count) + QStringLiteral(" B");
    if (count < 1024 * 1024) return QString::number(double(count) / 1024.0, 'f', 1) + QStringLiteral(" KB");
    return QString::number(double(count) / (1024.0 * 1024.0), 'f', 1) + QStringLiteral(" MB");
}

class ChannelItem final : public QListWidgetItem {
public:
    void setPortName(const QString &name, quint64 total) {
        const QString previous = data(PortNameRole).toString();
        if (name == previous) return;
        if (previous.compare(name, Qt::CaseInsensitive) != 0) {
            m_previousRx = total;
            setData(RxTrendRole, {});
        }
        setData(PortNameRole, name);
    }

    void sampleRx(quint64 total, bool showTrend) {
        const quint64 delta = total >= m_previousRx ? total - m_previousRx : total;
        m_previousRx = total;
        auto samples = data(RxTrendRole).value<QList<quint64>>();
        if (!showTrend) {
            if (!samples.isEmpty()) setData(RxTrendRole, {});
            return;
        }
        if (samples.isEmpty()) {
            samples.fill(0, rxSampleCount);
        } else if (std::all_of(samples.cbegin(), samples.cend(), [delta](quint64 v) { return v == delta; })) {
            return;
        }
        std::rotate(samples.begin(), samples.begin() + 1, samples.end());
        samples.last() = delta;
        setData(RxTrendRole, QVariant::fromValue(samples));
    }
private:
    quint64 m_previousRx = 0;
};

void paintReceiveTrend(QPainter *p, const QRectF &area, const QList<quint64> &samples) {
    const quint64 peak = *std::max_element(samples.cbegin(), samples.cend());
    const auto &colors = ui::railColors();
    const qreal step = area.width() / qreal(samples.size());
    for (qsizetype i = 0; i < samples.size(); ++i) {
        const auto sample = samples.at(i);
        const int height = sample ? qMax(2, qRound(area.height() * (qreal(sample) / qreal(peak)))) : 1;
        p->fillRect(QRectF(area.left() + qreal(i) * step, area.bottom() - height,
                           step - 1, height), QColor(sample ? colors.accent : colors.border));
    }
}

class ChannelDelegate final : public QStyledItemDelegate {
public:
    explicit ChannelDelegate(QListWidget *list)
        : QStyledItemDelegate(list), m_reveal(new QVariantAnimation(this)) {
        m_reveal->setObjectName("channelMarkerReveal");
        m_reveal->setDuration(125);
        m_reveal->setStartValue(0.0);
        m_reveal->setEndValue(1.0);
        m_reveal->setEasingCurve(QEasingCurve::InOutSine);
        connect(m_reveal, &QVariantAnimation::valueChanged, list->viewport(), [list] {
            const auto current = list->currentIndex();
            if (!current.isValid()) return;
            const QRect row = list->visualRect(current);
            list->viewport()->update(QRect(row.left(), row.center().y() - 19, 9, 39));
        });
        connect(list->selectionModel(), &QItemSelectionModel::currentChanged, this,
                [this, list](const QModelIndex &current) {
            m_reveal->stop();
            if (current.isValid() && list->isVisible() && ui::motionEnabled()) m_reveal->start();
        });
    }
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override {
        return QSize(180, 70);
    }
    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        p->save();
        const auto &palette = ui::railColors();
        const QRect box = option.rect;
        const bool selected = option.state & QStyle::State_Selected;
        const bool hovered = option.state & QStyle::State_MouseOver;
        const char *surface = selected ? palette.selected : hovered ? palette.hover : palette.bg;
        p->fillRect(box, QColor(palette.bg));
        if (selected || hovered) {
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(surface));
            p->drawRoundedRect(box.adjusted(3, 1, -5, -1), 3, 3);
        }
        if (selected) {
            const qreal progress = m_reveal->state() != QAbstractAnimation::Stopped
                ? m_reveal->currentValue().toReal() : 1.0;
            const qreal height = 18.0 + 16.0 * progress;
            QColor ink(palette.accent);
            ink.setAlphaF(0.55 + 0.45 * progress);
            p->fillRect(QRectF(box.left() + 3, box.center().y() - height / 2, 4, height), ink);
        }
        QFont heading = option.font;
        heading.setPixelSize(14);
        heading.setWeight(QFont::DemiBold);
        QFont detailFont = option.font;
        detailFont.setPixelSize(12);
        const bool connected = index.data(ConnectedRole).toBool();
        const QString alert = index.data(AlertRole).toString();
        const QString state = !alert.isEmpty() ? alert : connected ? ms::localized("已连接", "Connected") : ms::localized("未连接", "Disconnected");
        const QColor stateColor(!alert.isEmpty() ? palette.danger : connected ? palette.success : palette.muted);
        const QFontMetrics detailMetrics(detailFont);
        const int stateWidth = qMin(detailMetrics.horizontalAdvance(state), box.width() / 2 - 12);
        const int left = box.left() + 15;
        const int right = box.right() - 12;
        p->setFont(heading);
        p->setPen(QColor(palette.text));
        const int titleWidth = qMax(1, right - left - stateWidth - 20);
        const QString fullTitle = index.data(TitleRole).toString();
        const QString alias = index.data(AliasRole).toString();
        QString detail = index.data(DetailRole).toString();
        const bool splitTitle = !alias.isEmpty() && p->fontMetrics().horizontalAdvance(fullTitle) > titleWidth;
        const QString title = p->fontMetrics().elidedText(splitTitle ? alias : fullTitle, Qt::ElideRight, titleWidth);
        if (splitTitle) detail = index.data(PortNameRole).toString() + QStringLiteral(" · ") + detail;
        p->drawText(QRect(left, box.top() + 4, titleWidth, 21), Qt::AlignLeft | Qt::AlignVCenter, title);
        const QRect lamp(right - stateWidth - 11, box.top() + 11, 6, 6);
        const bool lampOn = connected || !alert.isEmpty();
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(QPen(stateColor, 1));
        p->setBrush(lampOn ? stateColor : QColor(surface));
        p->drawEllipse(lamp);
        p->setFont(detailFont);
        p->setPen(stateColor);
        p->drawText(QRect(right - stateWidth, box.top() + 4, stateWidth + 1, 21), Qt::AlignRight | Qt::AlignVCenter,
                    detailMetrics.elidedText(state, Qt::ElideRight, stateWidth));
        p->setPen(QColor(palette.muted));
        const int contentWidth = right - left + 1;
        p->drawText(QRect(left, box.top() + 25, contentWidth, 17), Qt::AlignLeft | Qt::AlignVCenter,
                    detailMetrics.elidedText(detail, Qt::ElideRight, contentWidth));
        const auto samples = index.data(RxTrendRole).value<QList<quint64>>();
        const bool showTrend = samples.size() == rxSampleCount && contentWidth >= 160 && !index.data(PortNameRole).toString().isEmpty();
        constexpr int trendWidth = 24;
        const int column = (contentWidth - (showTrend ? trendWidth + 6 : 0)) / 2;
        const int counterTop = box.bottom() - 23;
        if (showTrend) paintReceiveTrend(p, QRectF(right - trendWidth + 1, counterTop + 3, trendWidth, 11), samples);
        for (int i = 0; i < 2; ++i) {
            const QString direction = i == 0 ? QStringLiteral("RX") : QStringLiteral("TX");
            const int x = left + i * column;
            p->setPen(QColor(palette.muted));
            p->drawText(QRect(x, counterTop, 19, 18), Qt::AlignVCenter, direction);
            p->setPen(QColor(palette.text));
            const QString value = byteCount(index.data(i == 0 ? RxRole : TxRole).toULongLong());
            const QRect valueRect(x + 20, counterTop, column - 23, 18);
            p->drawText(valueRect, Qt::AlignVCenter, detailMetrics.elidedText(value, Qt::ElideRight, valueRect.width()));
        }
        if ((option.state & QStyle::State_HasFocus) && (option.state & QStyle::State_KeyboardFocusChange)) {
            p->setPen(QPen(QColor(palette.accent), 1, Qt::DotLine));
            p->setBrush(Qt::NoBrush);
            p->drawRect(box.adjusted(9, 2, -3, -3));
        }
        p->restore();
    }
private:
    QVariantAnimation *const m_reveal;
};

// A DB9 socket identifies the serial workspace even before a port is selected.
class SerialSocket final : public QWidget {
public:
    SerialSocket() {
        setFixedSize(212, 84);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
protected:
    void paintEvent(QPaintEvent *) override {
        const auto &c = ui::colors();
        const auto &rail = ui::railColors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);

        // Show a serial signal on either side of the connector, at native DPI.
        p.setPen(QPen(QColor(c.controlBorder), 1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath trace;
        trace.moveTo(2, 44); trace.lineTo(10, 44); trace.lineTo(10, 34);
        trace.lineTo(22, 34); trace.lineTo(22, 44); trace.lineTo(43, 44);
        trace.moveTo(169, 44); trace.lineTo(186, 44); trace.lineTo(186, 34);
        trace.lineTo(198, 34); trace.lineTo(198, 44); trace.lineTo(210, 44);
        p.drawPath(trace);

        const QPolygonF flange{{42, 23}, {49, 16}, {163, 16}, {170, 23},
                               {170, 61}, {163, 68}, {49, 68}, {42, 61}};
        p.setBrush(QColor(c.surfaceAlt));
        p.setPen(QPen(QColor(c.controlBorder), 1.2));
        p.drawPolygon(flange);
        for (const int x : {54, 158}) {
            p.setBrush(QColor(c.surface));
            p.drawEllipse(QPointF(x, 42), 4, 4);
            p.drawLine(QPointF(x - 2, 44), QPointF(x + 2, 40));
        }

        QPainterPath shell;
        shell.moveTo(73, 25); shell.lineTo(139, 25);
        shell.quadTo(147, 25, 145, 33); shell.lineTo(140, 53);
        shell.quadTo(139, 59, 133, 59); shell.lineTo(79, 59);
        shell.quadTo(73, 59, 72, 53); shell.lineTo(67, 33);
        shell.quadTo(65, 25, 73, 25); shell.closeSubpath();
        p.setPen(QPen(QColor(c.controlHover), 2));
        p.setBrush(QColor(rail.bg));
        p.drawPath(shell);
        p.setPen(QPen(QColor(rail.muted), 1));
        p.setBrush(QColor(rail.accent));
        for (int row = 0; row < 2; ++row)
            for (int col = 0; col < 5 - row; ++col)
                p.drawEllipse(QPointF(82 + row * 6 + col * 12, 36 + row * 12), 2.2, 2.2);
    }
};

void setRoleIfChanged(QListWidgetItem *item, int role, const QVariant &value) {
    if (item->data(role) != value) item->setData(role, value);
}
}

MainWindow::MainWindow(bool demo, QWidget *parent) : QMainWindow(parent), m_demo(demo) {
    // Qt appends the display name to a distinct native Windows caption.
    setWindowTitle(demo ? ms::localized("%1 · 模拟模式", "%1 · Demo mode").arg(QApplication::applicationDisplayName()) : QApplication::applicationDisplayName());
    applyInitialSize();
    auto *root = new QWidget;
    root->setObjectName("appRoot");
    auto *layout = new QVBoxLayout(root);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_commandBar = buildCommandBar();
    layout->addWidget(m_commandBar);
    m_workspaceSplit = new QSplitter(Qt::Horizontal);
    m_workspaceSplit->setObjectName("workspaceSplit");
    m_workspaceSplit->setChildrenCollapsible(false);
    m_workspaceSplit->setHandleWidth(4);
    m_workspaceSplit->addWidget(buildSidebar());
    m_workspaceSplit->addWidget(buildChannelStack());
    m_workspaceSplit->setStretchFactor(0, 0);
    m_workspaceSplit->setStretchFactor(1, 1);
    fitSidebar(width());
    connect(m_workspaceSplit, &QSplitter::splitterMoved, this, [this] {
        m_requestedSidebarWidth = m_sidebar->width();
    });
    layout->addWidget(m_workspaceSplit, 1);
    setCentralWidget(root);
    buildAlertBar();
    connectChannelList();
    setupShortcuts();
    setupTimers();
    connect(&ui::themeNotifier(), &ui::ThemeNotifier::themeChanged, this, &MainWindow::syncTheme);
    syncTheme();
    connect(m_themeButton, &QPushButton::toggled, this, [](bool dark) {
        const auto theme = dark ? ui::Theme::Dark : ui::Theme::Light;
        ui::applyTheme(*qApp, theme);
    });
    if (demo) {
        for (int i = 0; i < 3; ++i) addChannel(true);
        m_channelList->setCurrentRow(0);
    } else {
        updateChannels();
    }
}

void MainWindow::applyInitialSize() {
    // Small enough for a scaled laptop screen, and never larger than the
    // screen itself: the send bar must not end up below its bottom edge.
    QSize minimumWindow(860, 520);
    QSize initialSize(1360, 820);
    if (const auto *screen = QGuiApplication::primaryScreen()) {
        const QSize available = screen->availableGeometry().size();
        minimumWindow = minimumWindow.boundedTo(available - QSize(16, 40)).expandedTo(QSize(320, 240));
        initialSize = initialSize.boundedTo(available - QSize(24, 48)).expandedTo(minimumWindow);
    }
    setMinimumSize(minimumWindow);
    resize(initialSize);
}

QWidget *MainWindow::buildCommandBar() {
    auto *bar = new QFrame;
    bar->setObjectName("workspaceCommandBar");
    bar->setAccessibleName(ms::localized("全局工具栏", "Main toolbar"));
    auto *layout = new QHBoxLayout(bar);
    layout->setContentsMargins(12, 4, 10, 4);
    layout->setSpacing(5);

    m_addChannel = new QPushButton(ui::icon(ui::Icon::Plus, ui::IconTone::OnAccent), ms::localized("添加通道", "Add channel"));
    m_addChannel->setObjectName("primary");
    m_addChannel->setProperty("role", "primary");
    m_addChannel->setToolTip(ms::localized("添加一个串口通道（Ctrl+N）", "Add a serial channel (Ctrl+N)"));
    layout->addWidget(m_addChannel);
    const auto action = [layout](ui::Icon glyph, const QString &name, const char *id) {
        auto *button = new QPushButton(ui::icon(glyph, ui::IconTone::Muted), name);
        button->setObjectName(id);
        button->setProperty("role", "quiet");
        layout->addWidget(button);
        return button;
    };
    auto *refresh = action(ui::Icon::Refresh, ms::localized("刷新端口", "Refresh ports"), "refreshPortsButton");
    refresh->setToolTip(ms::localized("重新读取串口列表；插拔设备或打开串口下拉框时也会自动更新", "Refresh available ports. The list also updates when a device changes or the port list opens."));
    m_disconnectAll = action(ui::Icon::Close, ms::localized("全部断开", "Disconnect all"), "disconnectAllButton");
    m_disconnectAll->setToolTip(ms::localized("断开所有已连接的通道", "Disconnect all open channels"));
    m_markChannels = action(ui::Icon::Bookmark, ms::localized("打标签", "Mark logs"), "markChannelsButton");
    m_markChannels->setToolTip(ms::localized("给所有已连接通道的日志打同一个标签（Ctrl+M）",
                                             "Mark all connected channel logs at the same time (Ctrl+M)"));
    connect(m_markChannels, &QPushButton::clicked, this, [this] { markConnectedChannels(); });
    layout->addStretch();
    buildUtilityActions(layout);

    connect(m_addChannel, &QPushButton::clicked, this, [this] { addChannel(m_demo); });
    connect(refresh, &QPushButton::clicked, this, [this] {
        const auto ports = PortPanel::listPorts();
        for (auto *p : m_channels) p->refreshPorts(ports);
    });
    connect(m_disconnectAll, &QPushButton::clicked, this, [this] { for (auto *p : m_channels) p->disconnectPort(); });
    return bar;
}

void MainWindow::buildUtilityActions(QHBoxLayout *layout) {
    const auto tool = [layout](const char *id, ui::Icon glyph, const QString &label) {
        auto *button = new QPushButton(ui::icon(glyph), QString());
        button->setObjectName(id);
        button->setProperty("role", "quiet");
        button->setProperty("utility", true);
        button->setAccessibleName(label);
        button->setToolTip(label);
        button->setIconSize(QSize(17, 17));
        button->setFixedSize(30, 29);
        layout->addWidget(button);
        return button;
    };
    const auto menuFor = [](QPushButton *button) {
        auto *menu = new QMenu(button);
        button->setMenu(menu);
        return menu;
    };
    m_paletteButton = tool("paletteButton", ui::Icon::Palette, ms::localized("强调色", "Accent color"));
    auto *palette = menuFor(m_paletteButton);
    auto *accents = new QActionGroup(palette);
    const auto addAccent = [this, palette, accents](const QString &label, ui::Accent accent) {
        auto *entry = palette->addAction(label);
        entry->setProperty("uiCaption", true);
        entry->setCheckable(true);
        entry->setData(static_cast<int>(accent));
        accents->addAction(entry);
        connect(entry, &QAction::triggered, this, [accent] { ui::applyAccent(*qApp, accent); });
    };
    addAccent(ms::localized("蓝色", "Blue"), ui::Accent::Blue);
    addAccent(ms::localized("青灰", "Teal"), ui::Accent::Teal);
    addAccent(ms::localized("石墨", "Slate"), ui::Accent::Slate);

    m_themeButton = tool("themeToggleButton", ui::Icon::Moon, ms::localized("深色模式", "Dark mode"));
    m_themeButton->setProperty("actionLabel", true);
    m_themeButton->setCheckable(true);

    m_languageButton = tool("languageButton", ui::Icon::ChevronDown, ms::localized("界面语言", "Interface language"));
    m_languageButton->setIcon(QIcon());
    auto *languages = menuFor(m_languageButton);
    auto *languageGroup = new QActionGroup(languages);
    for (const auto language : {ms::UiLanguage::Chinese, ms::UiLanguage::English}) {
        auto *entry = languages->addAction(language == ms::UiLanguage::Chinese ? QStringLiteral("中文") : QStringLiteral("English"));
        entry->setData(static_cast<int>(language));
        entry->setCheckable(true);
        languageGroup->addAction(entry);
        connect(entry, &QAction::triggered, this, [language] { ms::setUiLanguage(language); });
    }
    syncLanguageMenu();

    auto *more = menuFor(tool("moreMenuButton", ui::Icon::MoreVertical, ms::localized("更多", "More")));
    m_markWithNote = more->addAction(ui::icon(ui::Icon::Bookmark), ms::localized("带备注打标签…", "Mark logs with a note…"));
    m_markWithNote->setObjectName("markWithNoteAction");
    m_markWithNote->setProperty("uiCaption", true);
    connect(m_markWithNote, &QAction::triggered, this, &MainWindow::promptForMarkerNote);
    more->addSeparator();
    auto *about = more->addAction(ui::icon(ui::Icon::Info), ms::localized("关于", "About"));
    about->setObjectName("aboutAction");
    about->setProperty("uiCaption", true);
    connect(about, &QAction::triggered, this, &MainWindow::showAbout);
}

void MainWindow::syncLanguageMenu() {
    const bool english = ms::uiLanguage() == ms::UiLanguage::English;
    m_languageButton->setText(english ? QStringLiteral("English") : QStringLiteral("中文"));
    m_languageButton->setFixedWidth(m_languageButton->fontMetrics().horizontalAdvance(m_languageButton->text()) + 28);
    for (auto *action : m_languageButton->menu()->actions())
        action->setChecked(action->data().toInt() == static_cast<int>(ms::uiLanguage()));
}

QWidget *MainWindow::buildRailHeader() {
    auto *header = new QFrame;
    header->setObjectName("channelRailHeader");
    auto *layout = new QVBoxLayout(header);
    layout->setContentsMargins(15, 10, 12, 9);
    layout->setSpacing(2);
    auto *title = new QLabel(ms::localized("串口通道", "Serial channels"));
    title->setObjectName("channelRailTitle");
    layout->addWidget(title);
    m_summary = new QLabel;
    m_summary->setObjectName("connectionSummary");
    layout->addWidget(m_summary);
    return header;
}

QWidget *MainWindow::buildRailFooter() {
    auto *footer = new QFrame;
    footer->setObjectName("channelRailFooter");
    auto *layout = new QHBoxLayout(footer);
    layout->setContentsMargins(9, 5, 9, 5);
    m_removeChannel = new QPushButton(ui::icon(ui::Icon::Trash, ui::IconTone::Rail), ms::localized("移除所选通道", "Remove selected channel"));
    m_removeChannel->setObjectName("removeChannelButton");
    m_removeChannel->setProperty("role", "railAction");
    m_removeChannel->setToolTip(ms::localized("移除当前选中的串口通道", "Remove the selected serial channel"));
    m_removeChannel->setEnabled(false);
    layout->addWidget(m_removeChannel);
    connect(m_removeChannel, &QPushButton::clicked, this, &MainWindow::removeChannel);
    return footer;
}

QWidget *MainWindow::buildSidebar() {
    auto *sidebar = new QFrame;
    m_sidebar = sidebar;
    sidebar->setObjectName("workspaceSidebar");
    sidebar->setMinimumWidth(minimumRailWidth);
    sidebar->setMaximumWidth(maximumRailWidth);
    auto *layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(buildRailHeader());
    m_channelList = new QListWidget;
    m_channelList->setItemDelegate(new ChannelDelegate(m_channelList));
    m_channelList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_channelList->setUniformItemSizes(true);
    m_channelList->setObjectName("channelList");
    m_channelList->setAccessibleName(ms::localized("串口通道", "Serial channels"));
    m_channelList->setWhatsThis(ms::localized("Ctrl+Tab / Ctrl+Shift+Tab 切换通道，Ctrl+1 到 Ctrl+9 直接选择。", "Use Ctrl+Tab or Ctrl+Shift+Tab to switch channels, or Ctrl+1 through Ctrl+9 to select one directly."));
    m_channelList->setMouseTracking(true);
    m_channelList->setContextMenuPolicy(Qt::CustomContextMenu);
    m_channelList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(m_channelList, 1);
    layout->addWidget(buildRailFooter());
    return sidebar;
}

// The page stack: an empty page first, then one page per channel.
QWidget *MainWindow::buildChannelStack() {
    m_stack = new QStackedWidget;
    m_stack->setObjectName("workspaceStack");
    m_stack->setContentsMargins(0, 0, 0, 0);
    m_emptyPage = new QWidget;
    m_emptyPage->setObjectName("emptyChannelPage");
    auto *emptyLayout = new QVBoxLayout(m_emptyPage);
    emptyLayout->setAlignment(Qt::AlignCenter);
    emptyLayout->setSpacing(7);
    emptyLayout->addWidget(new SerialSocket, 0, Qt::AlignHCenter);
    emptyLayout->addSpacing(7);
    auto *emptyTitle = new QLabel(ms::localized("连接串口设备", "Connect a serial device"));
    emptyTitle->setObjectName("emptyChannelTitle");
    emptyTitle->setProperty("role", "heading");
    emptyTitle->setAlignment(Qt::AlignCenter);
    auto *emptyHint = new QLabel(ms::localized("为设备选择 COM 口和波特率，再开始接收日志。", "Select a COM port and baud rate to start receiving logs."));
    emptyHint->setObjectName("emptyChannelHint");
    emptyHint->setProperty("role", "muted");
    emptyHint->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(emptyTitle);
    emptyLayout->addWidget(emptyHint);
    emptyLayout->addSpacing(7);
    auto *emptyAdd = new QPushButton(ui::icon(ui::Icon::Plus, ui::IconTone::OnAccent), ms::localized("添加并配置通道", "Add and configure channel"));
    emptyAdd->setObjectName("emptyAddChannelButton");
    emptyAdd->setProperty("role", "primary");
    emptyLayout->addWidget(emptyAdd, 0, Qt::AlignHCenter);
    connect(emptyAdd, &QPushButton::clicked, this, [this] {
        addChannel(m_demo);
        m_channels.last()->setInspectorVisible(true);
    });
    m_stack->addWidget(m_emptyPage);
    connect(m_stack, &QStackedWidget::currentChanged, this, [this] {
        if (!m_fullscreenChannel || m_stack->currentWidget() == m_fullscreenChannel) return;
        // Fullscreen follows the selected channel; it ends only when the new
        // page has no port to show.
        auto *next = qobject_cast<PortPanel *>(m_stack->currentWidget());
        if (!next || next->portName().isEmpty()) {
            setChannelFullscreen(false);
            return;
        }
        PortPanel *previous = m_fullscreenChannel.data();
        m_fullscreenChannel = next;
        previous->setLogFocus(false);
        next->setLogFocus(true);
        statusBar()->clearMessage();
        updateChannels();
    });
    return m_stack;
}

// Channel alerts are shown in the status bar, with a button that jumps to the channel.
void MainWindow::buildAlertBar() {
    auto *status = statusBar();
    m_alertBanner = new QLabel;
    m_alertBanner->setObjectName("channelAlertBanner");
    m_alertBanner->setTextFormat(Qt::PlainText);
    m_alertBanner->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_locateAlert = new QPushButton(ms::localized("查看通道", "View channel"));
    m_locateAlert->setObjectName("locateAlertButton");
    status->addPermanentWidget(m_alertBanner, 1);
    status->addPermanentWidget(m_locateAlert);
    m_alertBanner->hide();
    m_locateAlert->hide();
    connect(m_locateAlert, &QPushButton::clicked, this, [this] {
        const int row = m_channels.indexOf(m_alertChannel.data());
        if (row >= 0) m_channelList->setCurrentRow(row);
    });
    status->hide();
    connect(status, &QStatusBar::messageChanged, this, [this, status](const QString &message) {
        status->setVisible(!m_alertBanner->isHidden() || !message.isEmpty());
    });
}

// Selection, the alias shortcut (F2) and the context menu of the channel list.
void MainWindow::connectChannelList() {
    connect(m_channelList, &QListWidget::currentRowChanged, this, [this](int row) {
        m_stack->setCurrentIndex(row >= 0 && row < m_channels.size() ? row + 1 : 0);
        m_removeChannel->setEnabled(row >= 0 && row < m_channels.size());
    });
    auto *renameShortcut = new QShortcut(QKeySequence(Qt::Key_F2), m_channelList);
    renameShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(renameShortcut, &QShortcut::activated, this, [this] {
        const int row = m_channelList->currentRow();
        if (auto *panel = m_channels.value(row); panel && !panel->portName().isEmpty()) panel->editPortAlias();
    });
    connect(m_channelList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        auto *item = m_channelList->itemAt(pos);
        if (!item) return;
        QPointer<PortPanel> panel = m_channels.value(m_channelList->row(item));
        if (!panel || panel->portName().isEmpty()) return;
        m_channelList->setCurrentItem(item);
        QMenu menu(this);
        auto *rename = menu.addAction(ms::localized("修改端口别名…\tF2", "Edit port alias…\tF2"));
        if (menu.exec(m_channelList->viewport()->mapToGlobal(pos)) == rename && panel) panel->editPortAlias();
    });
}

// Window-wide shortcuts: channel switching, connect, add channel, fullscreen.
void MainWindow::setupShortcuts() {
    auto *nextChannel = new QShortcut(this);
    nextChannel->setObjectName("nextChannelShortcut");
    nextChannel->setKeys({QKeySequence(Qt::CTRL | Qt::Key_Tab), QKeySequence(Qt::CTRL | Qt::Key_PageDown)});
    connect(nextChannel, &QShortcut::activated, this, [this] { stepChannel(1); });
    auto *previousChannel = new QShortcut(this);
    previousChannel->setObjectName("previousChannelShortcut");
    previousChannel->setKeys({QKeySequence(QStringLiteral("Ctrl+Shift+Tab")), QKeySequence(Qt::CTRL | Qt::Key_PageUp)});
    connect(previousChannel, &QShortcut::activated, this, [this] { stepChannel(-1); });
    for (int digit = 1; digit <= 9; ++digit) {
        auto *pick = new QShortcut(QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_0 + digit)), this);
        connect(pick, &QShortcut::activated, this, [this, digit] {
            if (digit <= m_channels.size()) m_channelList->setCurrentRow(digit - 1);
        });
    }
    auto *connectShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+D")), this);
    connectShortcut->setObjectName("toggleConnectionShortcut");
    connectShortcut->setAutoRepeat(false);
    connect(connectShortcut, &QShortcut::activated, this, [this] {
        // toggleConnection() ignores the key while a connection is being made.
        if (auto *panel = qobject_cast<PortPanel *>(m_stack->currentWidget())) panel->toggleConnection();
    });
    auto *addShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_N), this);
    addShortcut->setObjectName("addChannelShortcut");
    addShortcut->setAutoRepeat(false);
    connect(addShortcut, &QShortcut::activated, m_addChannel, &QPushButton::click);
    auto *markShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_M), this);
    markShortcut->setAutoRepeat(false);
    connect(markShortcut, &QShortcut::activated, this, [this] { markConnectedChannels(); });
    auto *fullscreenShortcut = new QShortcut(this);
    fullscreenShortcut->setKeys({QKeySequence(Qt::Key_F11), QKeySequence(QStringLiteral("Ctrl+Shift+L"))});
    fullscreenShortcut->setAutoRepeat(false);
    connect(fullscreenShortcut, &QShortcut::activated, this, [this] {
        setChannelFullscreen(!m_fullscreenChannel);
    });
}

void MainWindow::setupTimers() {
    // Windows reports plugged and removed devices in bursts; rescan once they settle.
    m_portRescan = new QTimer(this);
    m_portRescan->setObjectName("portRescanTimer");
    m_portRescan->setSingleShot(true);
    m_portRescan->setInterval(300);
    connect(m_portRescan, &QTimer::timeout, this, [this] {
        // Any device change gets here, not only serial ports. The ports are
        // enumerated once for all channels, and not at all when every
        // channel is connected.
        const bool wanted = std::any_of(m_channels.cbegin(), m_channels.cend(),
                                        [](const PortPanel *p) { return p->acceptsPortRefresh(); });
        if (!wanted) return;
        const auto ports = PortPanel::listPorts();
        for (auto *p : m_channels) p->refreshPortsAfterDeviceChange(ports);
    });
    // Counters and the receive trend in the channel list.
    auto *counterRefresh = new QTimer(this);
    counterRefresh->setObjectName("channelRefreshTimer");
    counterRefresh->setInterval(500);
    connect(counterRefresh, &QTimer::timeout, this, [this] {
        const bool showTrend = ui::motionEnabled();
        for (int i = 0; i < m_channels.size(); ++i) {
            auto *item = static_cast<ChannelItem *>(m_channelList->item(i));
            item->sampleRx(m_channels[i]->rxBytes(), showTrend);
        }
        updateChannels();
    });
    counterRefresh->start();
}

QString MainWindow::buildVersion() { return QStringLiteral(MULTISERIAL_VERSION); }

void MainWindow::markConnectedChannels(const QString &note) {
    QList<PortPanel *> targets;
    for (auto *panel : m_channels)
        if (panel->isOpen()) targets.append(panel);
    if (targets.isEmpty()) return;

    const QString timestamp = QTime::currentTime().toString(QStringLiteral("HH:mm:ss.zzz"));
    QString entry = QStringLiteral("[%1] MARK #%2").arg(timestamp).arg(m_nextMarkerId++);
    // A pasted note stays on the same log line as its timestamp and number.
    const QString description = note.simplified();
    if (!description.isEmpty()) entry += QStringLiteral("  ") + description;
    for (auto *panel : targets) panel->appendLogMarker(entry);
}

void MainWindow::promptForMarkerNote() {
    QInputDialog dialog(this);
    dialog.setObjectName("channelMarkerDialog");
    dialog.setWindowTitle(ms::localized("带备注打标签", "Mark logs with a note"));
    dialog.setLabelText(ms::localized("标签备注", "Marker note"));
    dialog.setOkButtonText(ms::localized("打标签", "Mark logs"));
    dialog.setCancelButtonText(ms::localized("取消", "Cancel"));
    if (dialog.exec() == QDialog::Accepted) markConnectedChannels(dialog.textValue());
}

void MainWindow::showAbout() {
    QDialog dialog(this);
    dialog.setObjectName("aboutDialog");
    dialog.setWindowTitle(ms::localized("关于 · 多串口监视与协议分析", "About · Multi-port serial monitor and protocol analyzer"));
    dialog.resize(610, 480);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(18, 16, 18, 14);
    layout->setSpacing(10);
    auto *header = new QHBoxLayout;
    auto *logo = new QLabel;
    logo->setPixmap(windowIcon().pixmap(44, 44));
    header->addWidget(logo);
    auto *identity = new QVBoxLayout;
    auto *title = new QLabel(QApplication::applicationDisplayName());
    title->setObjectName("sessionTitle");
    identity->addWidget(title);
    auto *version = new QLabel(ms::localized("版本 V%1", "Version V%1").arg(QCoreApplication::applicationVersion()));
    version->setObjectName("aboutVersion");
    version->setProperty("role", "muted");
    identity->addWidget(version);
    header->addLayout(identity, 1);
    header->addWidget(new QLabel(QStringLiteral("© MultiCOMLab  ·  GPL-3.0-only")));
    layout->addLayout(header);

    auto *notice = new QLabel(ms::localized(
        "本程序使用 Qt %1，按 GNU LGPL v3 授权。许可全文见下方 GPL 和 LGPL 页签。",
        "This app uses Qt %1 under GNU LGPL v3. See the GPL and LGPL tabs below.")
        .arg(QString::fromLatin1(qVersion())) + QStringLiteral("\nQt © The Qt Company Ltd. and other contributors."));
    notice->setObjectName("qtNotice");
    notice->setWordWrap(true);
    notice->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(notice);

    auto *tabs = new QTabWidget;
    tabs->setObjectName("aboutTabs");
    layout->addWidget(tabs, 1);
    const auto addPage = [&](const QString &caption, const QString &resource, bool markdown) {
        auto *view = new QTextBrowser;
        view->setOpenLinks(false);
        view->setFrameShape(QFrame::NoFrame);
        QFile file(QStringLiteral(":/legal/") + resource);
        if (!file.open(QIODevice::ReadOnly)) {
            view->setPlainText(ms::localized("无法读取 %1，请检查程序目录中的许可文件。",
                                             "Cannot read %1. Check the notices beside the executable.").arg(resource));
        } else if (markdown) {
            view->document()->setMarkdown(QString::fromUtf8(file.readAll()), QTextDocument::MarkdownNoHTML);
            // The Markdown importer hardcodes blue links even on dark backgrounds.
            QList<QTextEdit::ExtraSelection> links;
            for (auto block = view->document()->begin(); block.isValid(); block = block.next()) {
                for (auto it = block.begin(); !it.atEnd(); ++it) {
                    const auto part = it.fragment();
                    if (!part.charFormat().isAnchor()) continue;
                    QTextEdit::ExtraSelection link;
                    link.cursor = QTextCursor(block);
                    link.cursor.setPosition(part.position());
                    link.cursor.setPosition(part.position() + part.length(), QTextCursor::KeepAnchor);
                    link.format.setForeground(ui::currentTheme() == ui::Theme::Dark
                                                  ? QColor("#a6c8ff") : QColor("#274da6"));
                    link.format.setFontUnderline(true);
                    links.append(link);
                }
            }
            view->setExtraSelections(links);
        } else {
            view->setPlainText(QString::fromUtf8(file.readAll()));
        }
        view->document()->setDocumentMargin(14);
        view->moveCursor(QTextCursor::Start);
        connect(view, &QTextBrowser::anchorClicked, &dialog, [&dialog](const QUrl &url) {
            if (url.scheme() == QStringLiteral("https") && !QDesktopServices::openUrl(url))
                QMessageBox::information(&dialog, ms::localized("请在浏览器中打开", "Open in a browser"), url.toString());
        });
        tabs->addTab(view, caption);
    };
    addPage(ms::localized("源代码", "Source code"), QStringLiteral("SOURCES.md"), true);
    addPage(ms::localized("第三方声明", "Third-party notices"), QStringLiteral("notices.md"), true);
    addPage(QStringLiteral("GPL v3"), QStringLiteral("GPL.txt"), false);
    addPage(QStringLiteral("LGPL v3"), QStringLiteral("LGPL.txt"), false);
    auto *close = new QPushButton(ms::localized("关闭", "Close"));
    close->setDefault(true);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    layout->addWidget(close, 0, Qt::AlignRight);
    dialog.exec();
}

void MainWindow::addChannel(bool demo) {
    const int channelId = m_nextChannelId++;
    auto *panel = new PortPanel(channelId);
    m_channels.append(panel);
    m_stack->addWidget(panel);
    m_channelList->addItem(new ChannelItem);
    connect(panel, &PortPanel::stateChanged, this, &MainWindow::updateChannels);
    connect(panel, &PortPanel::fullscreenRequested, this, [this, panel](bool enabled) {
        if (m_stack->currentWidget() == panel) setChannelFullscreen(enabled);
    });
    connect(panel, &PortPanel::noticeChanged, this, [this, panel](const QString &text, bool error) {
        if (error && !panel->alertText().isEmpty())
            m_alertChannel = panel;
        else if (m_fullscreenChannel == panel && panel->alertText().isEmpty())
            statusBar()->showMessage(panel->portTitle() + QStringLiteral("：") + text, error ? 0 : 10000);
    });
    if (demo) panel->startDemo(channelId);
    updateChannels();
    m_channelList->setCurrentRow(m_channelList->count() - 1);
    m_stack->setCurrentWidget(panel);
    m_removeChannel->setEnabled(true);
}

void MainWindow::stepChannel(int delta) {
    const int count = int(m_channels.size());
    if (count < 2) return;
    const int row = qMax(0, m_channelList->currentRow());
    m_channelList->setCurrentRow((row + delta % count + count) % count);
}

bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result) {
#ifdef Q_OS_WIN
    if (const auto *msg = static_cast<const MSG *>(message); msg && msg->message == WM_DEVICECHANGE
        && (msg->wParam == DBT_DEVNODES_CHANGED || msg->wParam == DBT_DEVICEARRIVAL
            || msg->wParam == DBT_DEVICEREMOVECOMPLETE)) {
        m_portRescan->start();
    }
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

void MainWindow::removeChannel() {
    const int index = m_channelList->currentRow();
    if (index < 0 || index >= m_channels.size()) return;
    auto *panel = m_channels[index];
    if (panel->isOpen()) {
        QMessageBox confirm(QMessageBox::Question, ms::localized("移除通道", "Remove channel"),
            ms::localized("断开 %1 并停止该通道的发送和录制？", "Disconnect %1 and stop sending and recording on this channel?").arg(panel->displayName()),
            QMessageBox::Yes | QMessageBox::No, this);
        confirm.setTextFormat(Qt::PlainText);
        confirm.button(QMessageBox::Yes)->setText(ms::localized("是", "Yes"));
        confirm.button(QMessageBox::No)->setText(ms::localized("否", "No"));
        if (confirm.exec() != QMessageBox::Yes) return;
    }
    if (m_fullscreenChannel == panel) setChannelFullscreen(false);
    panel->stopActivities();
    {
        const QSignalBlocker block(m_channelList);
        m_channels.removeAt(index);
        m_stack->removeWidget(panel);
        delete m_channelList->takeItem(index);
    }
    delete panel;
    if (m_channels.isEmpty()) {
        m_channelList->setCurrentRow(-1);
        m_stack->setCurrentWidget(m_emptyPage);
        m_removeChannel->setEnabled(false);
    } else {
        const int next = qMin(index, static_cast<int>(m_channels.size()) - 1);
        m_channelList->setCurrentRow(next);
        m_stack->setCurrentWidget(m_channels[next]);
        m_removeChannel->setEnabled(true);
    }
    updateChannels();
}

void MainWindow::updateChannels() {
    int connected = 0;
    int alerts = 0;
    PortPanel *alertChannel = nullptr;
    for (int i = 0; i < m_channels.size(); ++i) {
        auto *p = m_channels[i];
        if (p->isOpen()) ++connected;
        if (!p->alertText().isEmpty()) {
            ++alerts;
            if (!alertChannel || m_alertChannel == p) alertChannel = p;
        }
        auto *item = static_cast<ChannelItem *>(m_channelList->item(i));
        const QString port = p->portName();
        setRoleIfChanged(item, Qt::DisplayRole, p->displayName());
        setRoleIfChanged(item, TitleRole, port.isEmpty() ? ms::localized("未选择端口", "No port selected") : p->portTitle());
        item->setPortName(port, p->rxBytes());
        setRoleIfChanged(item, AliasRole, p->portAlias());
        const QString device = p->deviceDescription();
        setRoleIfChanged(item, DetailRole, device.isEmpty() ? p->connectionDescription() : device);
        setRoleIfChanged(item, ConnectedRole, p->isOpen());
        if (!p->alertLabel().isEmpty() && item->data(AlertRole).toString() != p->alertLabel()) {
            alertChannel = p;
            m_alertChannel = p;
            if (!isActiveWindow()) QApplication::alert(this, 6000);
        }
        setRoleIfChanged(item, AlertRole, p->alertLabel());
        setRoleIfChanged(item, RxRole, QVariant::fromValue(p->rxBytes()));
        setRoleIfChanged(item, TxRole, QVariant::fromValue(p->txBytes()));
        QString accessible = ms::localized("%1，%2，%3，RX %4，TX %5", "%1, %2, %3, RX %4, TX %5")
            .arg(p->displayName(), p->isOpen() ? ms::localized("已连接", "Connected") : ms::localized("未连接", "Disconnected"),
                 p->connectionDescription(), byteCount(p->rxBytes()), byteCount(p->txBytes()));
        if (!p->alertText().isEmpty()) accessible += ms::localized("，", ", ") + p->alertText();
        setRoleIfChanged(item, Qt::AccessibleTextRole, accessible);
        QString tip = device.isEmpty() ? accessible : device + QLatin1Char('\n') + accessible;
        if (item->data(RxTrendRole).isValid() && !port.isEmpty())
            tip += ms::localized("\n接收趋势：最近约 4 秒，每 0.5 秒的接收字节数。", "\nReceived bytes per half second over the last four seconds.");
        setRoleIfChanged(item, Qt::ToolTipRole, tip);
    }
    m_summary->setText(ms::localized("%1 个通道   %2 已连接", "Channels: %1   Connected: %2").arg(m_channels.size()).arg(connected));
    m_disconnectAll->setEnabled(connected > 0);
    m_markChannels->setEnabled(connected > 0);
    m_markWithNote->setEnabled(connected > 0);
    m_alertChannel = alertChannel;
    PortPanel *visibleAlert = m_fullscreenChannel ? m_fullscreenChannel.data() : alertChannel;
    const bool showAlert = visibleAlert && !visibleAlert->alertText().isEmpty();
    if (showAlert) {
        QString message = visibleAlert->displayName() + QStringLiteral("  ·  ") + visibleAlert->alertText();
        if (!m_fullscreenChannel && alerts > 1) message.prepend(ms::localized("%1 个通道告警  |  ", "Channels with alerts: %1  |  ").arg(alerts));
        if (m_alertBanner->text() != message) {
            m_alertBanner->setText(message);
            m_alertBanner->setToolTip(message);
        }
        statusBar()->clearMessage();
    } else if (!m_alertBanner->text().isEmpty()) {
        m_alertBanner->clear();
        m_alertBanner->setToolTip({});
    }
    m_alertBanner->setVisible(showAlert);
    m_locateAlert->setVisible(showAlert && !m_fullscreenChannel);
    statusBar()->setVisible(showAlert || !statusBar()->currentMessage().isEmpty());
}

void MainWindow::setChannelFullscreen(bool enabled) {
    if (enabled) {
        if (m_fullscreenChannel) return;
        auto *panel = qobject_cast<PortPanel *>(m_stack->currentWidget());
        if (!panel || panel->portName().isEmpty()) return;
        m_geometryBeforeFullscreen = saveGeometry();
        m_focusBeforeFullscreen = focusWidget();
        if (m_sidebar->width() < m_sidebar->maximumWidth() || m_requestedSidebarWidth < m_sidebar->width())
            m_requestedSidebarWidth = m_sidebar->width();
        m_commandBar->hide();
        m_sidebar->hide();
        panel->setLogFocus(true);
        showFullScreen();
        // Windows can report an intermediate normal state while leaving maximized mode.
        m_fullscreenChannel = panel;
    } else {
        if (!m_fullscreenChannel) return;
        auto *panel = m_fullscreenChannel.data();
        m_fullscreenChannel.clear();
        panel->setLogFocus(false);
        m_commandBar->show();
        if (isFullScreen()) {
            setWindowState(windowState() & ~Qt::WindowFullScreen);
            restoreGeometry(m_geometryBeforeFullscreen);
        }
        m_sidebar->show();
        fitSidebar(width());
        if (m_focusBeforeFullscreen && m_focusBeforeFullscreen->isVisible())
            m_focusBeforeFullscreen->setFocus(Qt::OtherFocusReason);
        m_focusBeforeFullscreen.clear();
    }
    statusBar()->clearMessage();
    updateChannels();
}

void MainWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && m_languageButton && m_channelList) {
        ms::translateUi(this);
        syncLanguageMenu();
        setWindowTitle(m_demo ? ms::localized("%1 · 模拟模式", "%1 · Demo mode").arg(QApplication::applicationDisplayName()) : QApplication::applicationDisplayName());
        updateChannels();
        m_channelList->viewport()->update();
    }
    if (event->type() == QEvent::WindowStateChange && m_fullscreenChannel && !isFullScreen() && !isMinimized())
        setChannelFullscreen(false);
}

void MainWindow::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    if (m_workspaceSplit) fitSidebar(event->size().width());
}

void MainWindow::fitSidebar(int windowWidth) {
    const int available = windowWidth - m_workspaceSplit->handleWidth();
    const int limit = qBound(minimumRailWidth, available - minimumWorkspaceWidth, maximumRailWidth);
    m_sidebar->setMaximumWidth(limit);
    if (m_sidebar->isHidden()) return;
    const int railWidth = qMin(m_requestedSidebarWidth, limit);
    m_workspaceSplit->setSizes({railWidth, available - railWidth});
}

void MainWindow::setPreviewPage(const QString &page) {
    if (m_channels.isEmpty()) { m_stack->setCurrentWidget(m_emptyPage); return; }
    const int row = m_channelList->currentRow() >= 0 ? m_channelList->currentRow() : 0;
    if (row >= m_channels.size()) return;
    m_channelList->setCurrentRow(row);
    m_channels[row]->showPreviewPage(page == QStringLiteral("protocol") && !m_fullscreenChannel);
}

void MainWindow::setInspectorsVisible(bool visible) {
    for (auto *panel : m_channels) panel->setInspectorVisible(visible);
}

void MainWindow::closeEvent(QCloseEvent *event) {
    for (auto *p : m_channels) p->stopActivities();
    QMainWindow::closeEvent(event);
}

void MainWindow::syncTheme() {
    const QSignalBlocker block(m_themeButton);
    const bool dark = ui::currentTheme() == ui::Theme::Dark;
    m_themeButton->setChecked(dark);
    m_themeButton->setIcon(ui::icon(dark ? ui::Icon::Sun : ui::Icon::Moon));
    for (auto *action : m_paletteButton->menu()->actions())
        action->setChecked(action->data().toInt() == static_cast<int>(ui::currentAccent()));
    m_themeButton->setToolTip(dark ? ms::localized("切换到浅色模式", "Switch to light mode") : ms::localized("切换到深色模式", "Switch to dark mode"));
    m_channelList->viewport()->update();
    for (auto *panel : m_channels) panel->refreshTheme();
    updateTitleBarTheme(isVisible() && !isFullScreen() && !isMinimized());
}

void MainWindow::showEvent(QShowEvent *event) {
    QMainWindow::showEvent(event);
    updateTitleBarTheme(false);
}

void MainWindow::updateTitleBarTheme(bool refreshFrame) {
#ifdef Q_OS_WIN
    if (!internalWinId() || QGuiApplication::platformName() != QStringLiteral("windows")) return;
    const auto hwnd = reinterpret_cast<HWND>(internalWinId());
    const BOOL dark = ui::currentTheme() == ui::Theme::Dark;
    const HRESULT darkModeResult = DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    const QColor surface(ui::colors().surfaceAlt);
    const QColor text(ui::colors().text);
    const COLORREF caption = RGB(surface.red(), surface.green(), surface.blue());
    const COLORREF foreground = RGB(text.red(), text.green(), text.blue());
    const HRESULT captionResult = DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &foreground, sizeof(foreground));
    if (refreshFrame && FAILED(captionResult) && SUCCEEDED(darkModeResult)) {
        // Windows 10 caches the caption until its active appearance changes.
        const bool active = GetActiveWindow() == hwnd;
        DefWindowProcW(hwnd, WM_NCACTIVATE, !active, 0);
        DefWindowProcW(hwnd, WM_NCACTIVATE, active, 0);
    }
#else
    Q_UNUSED(refreshFrame);
#endif
}
