#include "theme.h"
#include "core/language.h"
#include "motion.h"
#include "textlogstream.h"
#include <QAbstractButton>
#include <QApplication>
#include <QFocusEvent>
#include <QFont>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QStyleHints>
#include <QStyleFactory>
#include <QStyle>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QToolButton>

namespace ui {
namespace {
class ButtonFocusFilter final : public QObject {
public:
    explicit ButtonFocusFilter(QObject *parent) : QObject(parent) {}
protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        auto *button = qobject_cast<QAbstractButton *>(watched);
        if (!button || (!qobject_cast<QPushButton *>(button) && !qobject_cast<QToolButton *>(button))) return false;
        bool keyboardFocus = button->property("keyboardFocus").toBool();
        if (event->type() == QEvent::FocusIn) {
            const auto reason = static_cast<QFocusEvent *>(event)->reason();
            keyboardFocus = reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason ||
                            reason == Qt::ShortcutFocusReason;
        } else if (event->type() == QEvent::FocusOut || event->type() == QEvent::MouseButtonPress) {
            keyboardFocus = false;
        } else if (event->type() == QEvent::KeyPress && button->hasFocus()) {
            keyboardFocus = true;
        } else {
            return false;
        }
        if (button->property("keyboardFocus").toBool() != keyboardFocus) {
            button->setProperty("keyboardFocus", keyboardFocus);
            button->style()->unpolish(button);
            button->style()->polish(button);
            button->update();
        }
        return false;
    }
};
// Neutral zinc greys with one restrained accent. Both themes keep the
// channel rail and the workspace in the same grey family; colour is kept for
// the accent, selection and status.
constexpr ThemeColors lightColors{
    "#f7f7f8", "#ffffff", "#f7f7f8", "#f1f1f3", "#18181b", "#5f5f68", "#71717a", "#a1a1aa",
    "#e7e7ea", "#d4d4d8", "#a1a1aa", "#27272a", "#f1f1f3", "#e7e7ea",
    "#3451d1", "#2c45b8", "#253a9c", "#eef1fd", "#e6eaf9", "#1e2a6b", "#f6f7ff",
    "#1f7a52", "#ecf6f0", "#8a5a00", "#b42318", "#f4f4f5", "#c4c4cc",
    // Log ink stays pure grey so device severity colours stand out.
    "#ffffff", "#292929", "#6e6e6e", "#3d5675", "#52525b", "#ffffff",
    "#3e5a7a", "#8e3563",
    "#f6da91", "#302715"
};
constexpr ThemeColors darkColors{
    "#141416", "#1a1a1d", "#202024", "#1f1f23", "#ececef", "#a1a1aa", "#8b8b94", "#63636b",
    "#2a2a2f", "#3a3a41", "#52525b", "#d4d4d8", "#26262b", "#2e2e34",
    "#5b6ad8", "#6877e0", "#4f5dc4", "#24273d", "#2a2f4a", "#eef0ff", "#1f2236",
    "#6cc49a", "#1c2e25", "#e0b062", "#f08a80", "#1a1a1d", "#3f3f46",
    "#161618", "#dedede", "#8f8f8f", "#9fb4d8", "#b4b4bc", "#ffffff",
    "#a9bedb", "#e0a2c4",
    "#66562c", "#fff1cc"
};
constexpr RailColors lightRail{
    "#f1f1f3", lightColors.surface, "#e7e7ea", lightColors.selection,
    lightColors.text, lightColors.muted, lightColors.accent, lightColors.controlBorder,
    lightColors.success, lightColors.danger, lightColors.disabled
};
constexpr RailColors darkRail{
    "#111113", "#1a1a1d", "#1f1f23", "#2a2f4a", "#f0f0f2", "#a1a1aa", "#8b9bff",
    "#2a2a2f", "#6cc49a", "#f08a80", "#63636b"
};
Theme activeTheme = Theme::Light;
Accent activeAccent = Accent::Blue;

struct Palette {
    ThemeColors controls;
    RailColors rail;
    const char *checkFill;
};
struct AccentColors {
    const char *normal, *hover, *pressed, *tint, *selection, *selectionText, *focus, *checkFill, *onAccent;
};
constexpr Palette withAccent(Palette palette, AccentColors accent) {
    palette.controls.accent = palette.rail.accent = accent.normal;
    palette.controls.accentHover = accent.hover;
    palette.controls.accentPressed = accent.pressed;
    palette.controls.accentTint = accent.tint;
    palette.controls.selection = palette.rail.selected = accent.selection;
    palette.controls.selectionText = accent.selectionText;
    palette.controls.focus = accent.focus;
    palette.checkFill = accent.checkFill;
    palette.controls.onAccent = accent.onAccent;
    return palette;
}
const Palette &currentPalette() {
    static constexpr Palette light{lightColors, lightRail, lightColors.accent};
    static constexpr Palette dark{darkColors, darkRail, "#5b6ad8"};
    static constexpr Palette lightTeal = withAccent(light, {
        "#2f6b66", "#285c58", "#204b48", "#edf5f4", "#dfeeec", "#163c39", "#f4faf9", "#2f6b66", "#ffffff"});
    static constexpr Palette darkTeal = withAccent(dark, {
        "#0d7f72", "#11907f", "#0b6f64", "#1d2e2c", "#223836", "#e6f6f3", "#1b2a28", "#0d7f72", "#ffffff"});
    // Graphite: monochrome, near-black controls in light, near-white in dark.
    static constexpr Palette lightSlate = withAccent(light, {
        "#27272a", "#3f3f46", "#18181b", "#f1f1f3", "#e7e7ea", "#18181b", "#fafafa", "#27272a", "#ffffff"});
    static constexpr Palette darkSlate = withAccent(dark, {
        "#d4d4d8", "#e4e4e7", "#a1a1aa", "#26262b", "#2e2e34", "#f4f4f5", "#202024", "#71717a", "#18181b"});
    const bool isDark = activeTheme == Theme::Dark;
    switch (activeAccent) {
    case Accent::Teal: return isDark ? darkTeal : lightTeal;
    case Accent::Slate: return isDark ? darkSlate : lightSlate;
    default: return isDark ? dark : light;
    }
}

enum class DeviceLevel { Plain, Debug, Info, Warning, Error, Fatal };

DeviceLevel deviceLogLevel(QStringView level) {
    const auto is = [level](QStringView name) { return level.compare(name, Qt::CaseInsensitive) == 0; };
    if (is(u"I") || is(u"INFO") || is(u"INF")) return DeviceLevel::Info;
    if (is(u"W") || is(u"WARN") || is(u"WARNING") || is(u"WRN")) return DeviceLevel::Warning;
    if (is(u"E") || is(u"ERROR") || is(u"ERR")) return DeviceLevel::Error;
    if (is(u"F") || is(u"FATAL") || is(u"CRIT") || is(u"CRITICAL")) return DeviceLevel::Fatal;
    if (is(u"D") || is(u"DEBUG") || is(u"DBG") || is(u"V") || is(u"VERBOSE") || is(u"T") || is(u"TRACE"))
        return DeviceLevel::Debug;
    return DeviceLevel::Plain;
}

bool endsWithSegmentBreak(QStringView payload) {
    qsizetype end = TextLogStream::MaxLineCharacters;
    if (payload.size() <= end) return false;
    if (payload[end - 1].isHighSurrogate() && payload[end].isLowSurrogate()) ++end;
    const QStringView suffix = payload.sliced(end);
    return suffix == u" [长行分段]" || suffix == u" [long line continued]";
}

class TerminalHighlight : public QSyntaxHighlighter {
public:
    explicit TerminalHighlight(QTextDocument *document) : QSyntaxHighlighter(document) {}
protected:
    void highlightBlock(const QString &text) override {
        setCurrentBlockState(-1);
        if (!text.startsWith('[')) return;
        const int end = text.indexOf(']');
        if (end < 0) return;
        setFormat(0, end + 1, QColor(colors().logSecondary));
        static const QRegularExpression direction(QStringLiteral(R"(\G\s+(RX|TX请求|TX request|TX|告警|恢复|错误|Alert|Recovered|Error|MARK #[0-9]+)(?=\s|$))"));
        const auto match = direction.match(text, end + 1);
        if (!match.hasMatch()) return;
        const auto token = match.capturedView(1);
        if (token.startsWith(u"MARK #")) {
            setFormat(match.capturedStart(1), match.capturedLength(1), QColor(colors().accent));
            return;
        }
        const bool alert = token == u"告警" || token == u"错误" || token == u"Alert" || token == u"Error";
        const char *color = alert ? colors().danger : colors().logSecondary;
        setFormat(match.capturedStart(1), match.capturedLength(1), QColor(color));
        if (token != u"RX") return;

        // Only the start of the device line can supply the level. It may start
        // with its own clock or ISO timestamp; a bare "I am ready" is plain text.
        static const QRegularExpression levelPrefix(QStringLiteral(
            R"(\G[ \t]*(?:\[?(?:[0-9]{4}-[0-9]{2}-[0-9]{2}[ T])?[0-9]{2}:[0-9]{2}:[0-9]{2}(?:[.,][0-9]{1,9})?Z?\]?[ \t]*)?)"
            R"((?:\[([a-zA-Z]{1,8})\]|([a-zA-Z]{2,8})(?=[ \t:/]|$)|([DIWEFVTdiwefvt])(?=[ \t]*[\(\[:/])))"));
        // TextLogStream prefixes every RX segment with the direction and two spaces.
        const qsizetype payloadStart = match.capturedEnd(1) + 2;
        if (payloadStart >= text.size()) return;
        DeviceLevel severity = DeviceLevel::Plain;
        if (previousBlockState() >= 0) {
            severity = static_cast<DeviceLevel>(previousBlockState());
        } else {
            const auto level = levelPrefix.match(text, payloadStart);
            if (level.hasMatch()) severity = deviceLogLevel(level.capturedView(level.lastCapturedIndex()));
        }
        // Even an unclassified line can be segmented. Its continuation must
        // not reinterpret a word in the middle of the payload as a new level.
        if (endsWithSegmentBreak(QStringView(text).sliced(payloadStart)))
            setCurrentBlockState(static_cast<int>(severity));
        const auto &palette = colors();
        const char *colorByLevel = nullptr;
        switch (severity) {
        case DeviceLevel::Plain: return;
        case DeviceLevel::Debug: colorByLevel = palette.logSecondary; break;
        case DeviceLevel::Info: colorByLevel = palette.logInfo; break;
        case DeviceLevel::Warning: colorByLevel = palette.warning; break;
        case DeviceLevel::Error: colorByLevel = palette.danger; break;
        case DeviceLevel::Fatal: colorByLevel = palette.logFatal; break;
        }
        setFormat(payloadStart, text.size() - payloadStart, QColor(colorByLevel));
    }
};
}
Theme currentTheme() { return activeTheme; }
Accent currentAccent() { return activeAccent; }
ThemeNotifier &themeNotifier() {
    static ThemeNotifier notifier;
    return notifier;
}
const ThemeColors &colors() { return currentPalette().controls; }
const RailColors &railColors() { return currentPalette().rail; }

void styleTerminal(QPlainTextEdit *view) {
    QFont body = view->font();
    body.setFamilies({"Microsoft YaHei UI", "Microsoft YaHei", "Noto Sans CJK SC", "Segoe UI"});
    body.setStyleHint(QFont::SansSerif);
    body.setWeight(QFont::Light);
    view->setFont(body);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    new TerminalHighlight(view->document());
}

const QTextCharFormat &hexLogFormat() {
    static const QTextCharFormat format = [] {
        QTextCharFormat hex;
        hex.setFontFamilies({"Cascadia Mono", "Consolas", "monospace"});
        hex.setFontWeight(350); // Cascadia Mono SemiLight
        hex.setFontStyleHint(QFont::Monospace);
        return hex;
    }();
    return format;
}

TerminalView::TerminalView(QWidget *parent) : QPlainTextEdit(parent) { styleTerminal(this); }
void TerminalView::paintEvent(QPaintEvent *event) {
    QPlainTextEdit::paintEvent(event);
    if (!document()->isEmpty()) return;
    QPainter p(viewport());
    const int centerX = viewport()->width() / 2, centerY = viewport()->height() / 2;
    icon(Icon::Terminal).paint(&p, QRect(centerX - 16, centerY - 52, 32, 32));
    QFont title = font(); title.setFamilies({"Segoe UI", "Microsoft YaHei UI"}); title.setPixelSize(16); title.setWeight(QFont::DemiBold);
    p.setFont(title); p.setPen(QColor(colors().text));
    const bool paused = property("displayPaused").toBool();
    p.drawText(QRect(0, centerY - 8, viewport()->width(), 24), Qt::AlignCenter,
               paused ? ms::localized("日志显示已暂停", "Log display paused") : ms::localized("等待接收数据", "Waiting for data"));
    title.setPixelSize(12); title.setWeight(QFont::Normal); p.setFont(title); p.setPen(QColor(colors().muted));
    QString hint;
    if (paused) hint = ms::localized("取消勾选“暂停”可继续查看新数据", "Clear Pause to resume the live log");
    else if (!property("channelOpen").toBool()) hint = ms::localized("打开“配置”，选择串口并连接", "Open settings, choose a port and connect");
    p.drawText(QRect(0, centerY + 18, viewport()->width(), 22), Qt::AlignCenter, hint);
}
namespace {
void paintIcon(QPainter &p, Icon glyph, const QColor &color) {
        p.setPen(QPen(color, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        switch (glyph) {
        case Icon::Ports:
            p.drawRoundedRect(QRectF(3, 5, 18, 14), 3, 3);
            p.drawLine(7, 9, 17, 9); p.drawLine(8, 14, 8, 15); p.drawLine(12, 14, 12, 15); p.drawLine(16, 14, 16, 15);
            break;
        case Icon::Plus: p.drawLine(12, 5, 12, 19); p.drawLine(5, 12, 19, 12); break;
        case Icon::Refresh: {
            p.drawArc(QRectF(4, 4, 16, 16), 40 * 16, 290 * 16);
            QPainterPath path; path.moveTo(20, 4); path.lineTo(20, 10); path.lineTo(14, 10); p.drawPath(path); break;
        }
        case Icon::Close: p.drawLine(6, 6, 18, 18); p.drawLine(18, 6, 6, 18); break;
        case Icon::Plug:
            p.drawLine(9, 3, 9, 8); p.drawLine(15, 3, 15, 8);
            p.drawRoundedRect(QRectF(6, 8, 12, 8), 2, 2); p.drawLine(12, 16, 12, 21); break;
        case Icon::Send: {
            QPainterPath path; path.moveTo(3, 4); path.lineTo(21, 12); path.lineTo(3, 20); path.lineTo(6, 12); path.closeSubpath();
            p.drawPath(path); p.drawLine(6, 12, 14, 12); break;
        }
        case Icon::Record: p.drawEllipse(QRectF(5, 5, 14, 14)); p.setBrush(color); p.drawEllipse(QRectF(9, 9, 6, 6)); break;
        case Icon::Stop: p.drawRoundedRect(QRectF(6, 6, 12, 12), 1, 1); break;
        case Icon::Trash:
            p.drawLine(4, 6, 20, 6); p.drawLine(9, 3, 15, 3); p.drawRoundedRect(QRectF(6, 6, 12, 15), 2, 2);
            p.drawLine(10, 10, 10, 17); p.drawLine(14, 10, 14, 17); break;
        case Icon::Settings:
            p.drawLine(4, 6, 20, 6); p.drawLine(4, 12, 20, 12); p.drawLine(4, 18, 20, 18);
            p.setBrush(QColor(colors().surface));
            p.drawEllipse(QPointF(9, 6), 2, 2); p.drawEllipse(QPointF(16, 12), 2, 2); p.drawEllipse(QPointF(10, 18), 2, 2); break;
        case Icon::ChevronDown: p.drawLine(6, 9, 12, 15); p.drawLine(12, 15, 18, 9); break;
        case Icon::ChevronUp: p.drawLine(6, 15, 12, 9); p.drawLine(12, 9, 18, 15); break;
        case Icon::Search: p.drawEllipse(QPointF(10, 10), 6, 6); p.drawLine(15, 15, 21, 21); break;
        case Icon::Grid:
            for (int x : {4, 14}) for (int y : {4, 14}) p.drawRoundedRect(QRectF(x, y, 6, 6), 1, 1); break;
        case Icon::Terminal:
            p.drawRoundedRect(QRectF(3, 4, 18, 16), 2, 2); p.drawLine(7, 9, 10, 12); p.drawLine(10, 12, 7, 15); p.drawLine(13, 15, 17, 15); break;
        case Icon::Network:
            p.drawRoundedRect(QRectF(9, 2, 6, 6), 1, 1);
            p.drawLine(12, 8, 12, 12);
            p.drawPolyline(QPolygonF{{5, 16}, {5, 12}, {19, 12}, {19, 16}});
            for (int x : {2, 16}) p.drawRoundedRect(QRectF(x, 16, 6, 6), 1, 1);
            break;
        case Icon::Protocol:
            p.drawRoundedRect(QRectF(3, 3, 7, 7), 1, 1); p.drawRoundedRect(QRectF(14, 14, 7, 7), 1, 1);
            p.drawLine(10, 6, 17, 6); p.drawLine(17, 6, 17, 14); p.drawLine(7, 10, 7, 17); p.drawLine(7, 17, 14, 17); break;
        case Icon::Check: p.drawLine(4, 12, 9, 17); p.drawLine(9, 17, 20, 6); break;
        case Icon::Info: p.drawEllipse(QRectF(3, 3, 18, 18)); p.drawPoint(QPointF(12, 7)); p.drawLine(12, 11, 12, 17); break;
        case Icon::Pause: p.drawLine(8, 5, 8, 19); p.drawLine(16, 5, 16, 19); break;
        case Icon::Play: p.drawPolygon(QPolygonF{{7, 5}, {19, 12}, {7, 19}}); break;
        case Icon::Wrap: {
            // A long line, a line that turns back, and a short line.
            p.drawLine(4, 6, 20, 6);
            QPainterPath turn;
            turn.moveTo(4, 12);
            turn.lineTo(17, 12);
            turn.arcTo(QRectF(14, 12, 6, 6), 90, -180);
            turn.lineTo(12, 18);
            p.drawPath(turn);
            p.drawLine(12, 18, 14.5, 15.5);
            p.drawLine(12, 18, 14.5, 20.5);
            p.drawLine(4, 18, 8, 18);
            break;
        }
        case Icon::Bookmark:
            p.drawPolygon(QPolygonF{{6, 4}, {18, 4}, {18, 20}, {12, 16}, {6, 20}});
            break;
        case Icon::Download:
            p.drawLine(12, 3, 12, 15);
            p.drawPolyline(QPolygonF{{7, 10}, {12, 15}, {17, 10}});
            p.drawPolyline(QPolygonF{{4, 15}, {4, 20}, {20, 20}, {20, 15}});
            break;
        case Icon::External:
            p.drawLine(6, 18, 18, 6);
            p.drawPolyline(QPolygonF{{7, 6}, {18, 6}, {18, 17}});
            break;
        case Icon::Save:
            p.drawRoundedRect(QRectF(4, 3, 16, 18), 2, 2);
            p.drawRect(QRectF(8, 3, 8, 6));
            p.drawRect(QRectF(8, 14, 8, 7));
            break;
        case Icon::Palette: {
            QPainterPath outline;
            outline.moveTo(12, 3);
            outline.cubicTo(7, 3, 3, 7, 3, 12);
            outline.cubicTo(3, 17, 7, 21, 12, 21);
            outline.cubicTo(15, 21, 16, 19, 14.5, 17);
            outline.cubicTo(13, 15, 14, 13.5, 16, 13.5);
            outline.lineTo(18, 13.5);
            outline.cubicTo(23, 13.5, 21.5, 3, 12, 3);
            outline.closeSubpath();
            p.drawPath(outline);
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            for (const auto center : {QPointF(7.5, 11), QPointF(11.5, 7.5), QPointF(16.5, 8.5)})
                p.drawEllipse(center, 1.25, 1.25);
            break;
        }
        case Icon::Moon: {
            QPainterPath crescent;
            crescent.moveTo(13, 3);
            crescent.cubicTo(7.5, 2.7, 3.5, 7.2, 3.5, 12);
            crescent.cubicTo(3.5, 17, 7.5, 21, 12.5, 21);
            crescent.cubicTo(16.5, 21, 20, 18.3, 21, 14.5);
            crescent.cubicTo(13, 18, 7.8, 9.5, 13, 3);
            crescent.closeSubpath();
            p.drawPath(crescent);
            break;
        }
        case Icon::Sun:
            p.drawEllipse(QPointF(12, 12), 4.25, 4.25);
            p.save();
            p.translate(12, 12);
            for (int ray = 0; ray < 8; ++ray) {
                p.drawLine(0, -7, 0, -9);
                p.rotate(45);
            }
            p.restore();
            break;
        case Icon::MoreVertical:
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            for (int y : {5, 12, 19}) p.drawEllipse(QPointF(12, y), 1.6, 1.6);
            break;
        case Icon::Fullscreen:
        case Icon::ExitFullscreen: {
            p.save();
            p.translate(12, 12);
            const int corner = glyph == Icon::Fullscreen ? 8 : 3;
            const int tip = glyph == Icon::Fullscreen ? 3 : 8;
            for (int i = 0; i < 4; ++i) {
                p.drawLine(corner, corner, corner, tip);
                p.drawLine(corner, corner, tip, corner);
                p.rotate(90);
            }
            p.restore();
            break;
        }
        case Icon::Theme: {
            const QRectF circle(3.5, 3.5, 17, 17);
            QPainterPath half;
            half.moveTo(12, 3.5);
            half.arcTo(circle, 90, -180);
            half.closeSubpath();
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawPath(half);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(color, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawEllipse(circle);
            break;
        }
        }
}
QColor iconColor(IconTone tone, QIcon::Mode mode) {
    if (mode == QIcon::Disabled) return QColor(tone == IconTone::Rail ? railColors().disabled : colors().disabled);
    switch (tone) {
    case IconTone::Button: return QColor(colors().buttonText);
    case IconTone::OnAccent: return QColor(colors().onAccent);
    case IconTone::Danger: return QColor(colors().danger);
    case IconTone::Accent: return QColor(currentTheme() == Theme::Dark ? colors().selectionText : colors().accent);
    case IconTone::Warning: return QColor(colors().warning);
    case IconTone::Success: return QColor(colors().success);
    case IconTone::Muted: return QColor(colors().muted);
    case IconTone::Rail: return QColor(railColors().text);
    }
    return QColor(colors().muted);
}
class ThemedIconEngine final : public QIconEngine {
public:
    ThemedIconEngine(Icon glyph, IconTone tone) : glyph_(glyph), tone_(tone) {}
    QIconEngine *clone() const override { return new ThemedIconEngine(glyph_, tone_); }
    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State) override {
        if (rect.isEmpty()) return;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const qreal side = qMin(rect.width(), rect.height());
        painter->translate(rect.center().x() - side / 2.0 + 0.5,
                           rect.center().y() - side / 2.0 + 0.5);
        painter->scale(side / 24.0, side / 24.0);
        paintIcon(*painter, glyph_, iconColor(tone_, mode));
        painter->restore();
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        if (size.isEmpty()) return {};
        QPixmap image(size);
        image.fill(Qt::transparent);
        QPainter p(&image);
        paint(&p, image.rect(), mode, state);
        return image;
    }
private:
    Icon glyph_;
    IconTone tone_;
};
}
QIcon icon(Icon glyph, IconTone tone) {
    return QIcon(new ThemedIconEngine(glyph, tone));
}

void applyAccent(QApplication &app, Accent accent) {
    if (activeAccent == accent) return;
    activeAccent = accent;
    applyTheme(app, activeTheme);
}

void applyTheme(QApplication &app, Theme theme) {
    activeTheme = theme;
    installMotion(app);
    static QPointer<QApplication> initializedApp;
    if (initializedApp != &app) {
        app.setStyle(QStyleFactory::create("Fusion"));
        app.installEventFilter(new ButtonFocusFilter(&app));
        QFont font;
        font.setFamilies({"Segoe UI", "Microsoft YaHei UI"});
        font.setPixelSize(13);
        app.setFont(font);
        initializedApp = &app;
    }
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(colors().background));
    palette.setColor(QPalette::Base, QColor(colors().surface));
    palette.setColor(QPalette::AlternateBase, QColor(colors().surfaceAlt));
    palette.setColor(QPalette::WindowText, QColor(colors().text));
    palette.setColor(QPalette::Text, QColor(colors().text));
    palette.setColor(QPalette::Button, QColor(colors().surface));
    palette.setColor(QPalette::ButtonText, QColor(colors().text));
    palette.setColor(QPalette::Highlight, QColor(colors().accent));
    palette.setColor(QPalette::HighlightedText, QColor(colors().onAccent));
    palette.setColor(QPalette::PlaceholderText, QColor(colors().placeholder));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor(colors().disabled));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(colors().disabled));
    palette.setColor(QPalette::ToolTipBase, QColor(colors().surface));
    palette.setColor(QPalette::ToolTipText, QColor(colors().text));
    palette.setColor(QPalette::Light, QColor(colors().surface));
    palette.setColor(QPalette::Midlight, QColor(colors().surfaceAlt));
    palette.setColor(QPalette::Mid, QColor(colors().border));
    palette.setColor(QPalette::Dark, QColor(colors().controlBorder));
    palette.setColor(QPalette::Shadow, QColor(colors().border));
    app.setPalette(palette);
    QString style = QStringLiteral(R"(
        QWidget { color: @{text}; font-size: 13px; }
        QMainWindow, #appRoot, #workspaceStack { background: @{background}; }
        QLabel { background: transparent; }
        QLabel[role="muted"], QLabel[role="subtitle"], QLabel#subtitle, QLabel#connectionSummary { color: @{muted}; }
        QLabel[role="heading"] { color: @{text}; font-size: 18px; font-weight: 600; }
        QLabel#sessionTitle { color: @{text}; font-size: 18px; font-weight: 600; }
        QLabel#sessionSerialDescription { color: @{muted}; font-size: 13px; }
        QLabel[role="section"], QLabel#section { color: @{text}; font-size: 14px; font-weight: 600; }
        QLabel#counters { color: @{muted}; font-size: 12px; }
        QLabel#notice { color: @{muted}; background: @{surfaceAlt}; font-size: 12px; padding: 1px 10px; }
        QLabel#notice[severity="error"], QLabel#logFindCount[severity="error"] { color: @{danger}; }
        QLabel#connectionBadge { color: @{muted}; background: @{surfaceAlt}; border: none; border-radius: 5px; padding: 2px 7px; font-size: 12px; }
        QLabel#connectionBadge[connected="true"] { color: @{success}; background: @{successTint}; }
        QLabel#connectionBadge[severity="error"] { color: @{danger}; background: @{alertTint}; }
        QFrame#workspaceSidebar, QFrame#channelRailHeader, QFrame#channelRailFooter { background: @{railBg}; border: none; }
        QFrame#workspaceCommandBar { background: @{commandBar}; border: none; border-bottom: 1px solid @{border}; }
        QFrame#commandDivider { background: @{border}; border: none; }
        QFrame#workspaceCommandBar QPushButton { min-height: 21px; padding: 3px 6px; }
        QFrame#workspaceCommandBar QPushButton:pressed { padding: 4px 5px 2px 7px; }
        QFrame#workspaceCommandBar QPushButton[utility="true"] { padding: 0; border-radius: 4px; }
        QFrame#workspaceCommandBar QPushButton[utility="true"]:pressed { padding: 1px 0 0 1px; }
        QFrame#workspaceCommandBar QPushButton#markChannelsButton {
            padding-right: 3px; border-top-right-radius: 0; border-bottom-right-radius: 0;
        }
        QFrame#workspaceCommandBar QPushButton#markChannelsButton:pressed { padding-right: 2px; }
        QFrame#workspaceCommandBar QPushButton#markMenuButton {
            border-top-left-radius: 0; border-bottom-left-radius: 0;
        }
        QPushButton[utility="true"]::menu-indicator { width: 0; height: 0; image: none; }
        QFrame#workspaceCommandBar QPushButton#languageButton { padding: 0 17px 0 3px; }
        QPushButton#languageButton::menu-indicator {
            image: url(:/controls/@{downArrow}); width: 10px; height: 10px;
            subcontrol-origin: border; subcontrol-position: center right; right: 4px;
        }
        QFrame#channelRailFooter { border-top: 1px solid @{border}; }
        QLabel#channelRailTitle { color: @{railText}; font-size: 15px; font-weight: 600; }
        QLabel#connectionSummary { color: @{railMuted}; font-size: 12px; }
        QFrame#sessionHeader { background: @{surface}; border: none; }
        QFrame#terminalToolbar { background: @{surfaceAlt}; border: none; border-bottom: 1px solid @{border}; }
        QFrame#logSearchBar { background: @{accentTint}; border: none; border-bottom: 1px solid @{border}; }
        QFrame#terminalShell { background: @{terminal}; border: none; }
        QFrame#terminalMeta { background: @{surfaceAlt}; border: none; border-top: 1px solid @{border}; }
        QFrame#terminalMeta QLabel { color: @{buttonText}; font-size: 12px; }
        QFrame#terminalMeta QLabel#counters { font-family: "Cascadia Mono", "Consolas", "Microsoft YaHei UI"; }
        QFrame#connectionInspector, QScrollArea#connectionSettingsScroll, QScrollArea#protocolSettingsScroll { background: @{surfaceAlt}; border: none; }
        QFrame#connectionInspector { border-left: 1px solid @{border}; }
        QScrollArea#connectionSettingsScroll > QWidget > QWidget, QScrollArea#protocolSettingsScroll > QWidget > QWidget { background: @{surfaceAlt}; }
        QFrame#subtleRule { background: @{border}; border: none; max-height: 1px; }
        QFrame#sendComposer { background: @{surface}; border: none; border-top: 1px solid @{border}; }
        QPushButton, QToolButton {
            color: @{buttonText}; background: @{surface}; border: 1px solid @{controlBorder};
            border-radius: 5px; padding: 5px 11px; min-height: 22px;
        }
        QFrame#terminalToolbar QPushButton { padding: 4px 6px; }
        QFrame#logSearchBar QPushButton { padding: 3px; }
        QPushButton:hover, QToolButton:hover { background: @{hover}; border-color: @{controlHover}; }
        QPushButton:pressed, QToolButton:pressed { background: @{pressed}; border-color: @{controlHover}; padding: 6px 10px 4px 12px; }
        QFrame#terminalToolbar QPushButton:pressed { padding: 5px 5px 3px 7px; }
        QFrame#logSearchBar QPushButton:pressed { padding: 4px 2px 2px 4px; }
        QPushButton:checked, QToolButton:checked { color: @{buttonText}; background: @{accentTint}; border-color: @{controlBorder}; }
        QPushButton:checked:hover, QToolButton:checked:hover { background: @{selection}; }
        QPushButton:checked:pressed, QToolButton:checked:pressed { background: @{pressed}; }
        QPushButton:disabled, QToolButton:disabled { color: @{disabled}; background: @{surfaceAlt}; border-color: @{border}; }
        QPushButton#primary, QPushButton[role="primary"] { background: @{accent}; color: @{onAccent}; border-color: @{accent}; font-weight: 600; }
        QPushButton#primary:hover, QPushButton[role="primary"]:hover { background: @{accentHover}; border-color: @{accentHover}; }
        QPushButton#primary:pressed, QPushButton[role="primary"]:pressed { background: @{primaryPressed}; border-color: @{primaryPressed}; }
        QPushButton#primary:disabled, QPushButton[role="primary"]:disabled { color: @{disabled}; background: @{surfaceAlt}; border-color: @{border}; }
        QPushButton[role="quiet"] { background: transparent; border-color: transparent; }
        QPushButton[role="quiet"]:hover { background: @{hover}; }
        QPushButton[role="quiet"]:pressed { background: @{pressed}; border-color: transparent; }
        QPushButton[role="quiet"]:checked { color: @{buttonText}; background: @{accentTint}; border-color: transparent; }
        QPushButton[role="quiet"]:checked:hover { background: @{selection}; }
        QPushButton[role="quiet"]:checked:pressed { background: @{pressed}; }
        QPushButton#mcpStatus { background: @{accentTint}; color: @{diagnosticText}; border-color: @{selection}; font-weight: 600; }
        QPushButton#mcpStatus[sharing="authenticated"] { color: @{success}; background: @{successTint}; border-color: @{success}; }
        QPushButton#mcpStatus[sharing="anonymous"] { color: @{warning}; background: @{surface}; border-color: @{warning}; }
        QPushButton#mcpStatus:hover { background: @{hover}; border-color: @{railAccent}; }
        QPushButton#mcpStatus:pressed { background: @{pressed}; }
        QPushButton#mcpStatus[keyboardFocus="true"]:focus { border-color: @{railAccent}; }
        QPushButton[role="secondary"] { color: @{buttonText}; background: @{surface}; border-color: @{controlBorder}; }
        QPushButton[role="secondary"]:hover { background: @{hover}; border-color: @{controlHover}; }
        QPushButton[role="secondary"]:pressed { background: @{pressed}; border-color: @{controlHover}; }
        QPushButton[role="secondary"]:disabled { color: @{disabled}; background: @{surfaceAlt}; border-color: @{border}; }
        QPushButton[role="quiet"]:disabled { color: @{disabled}; background: transparent; border-color: transparent; }
        QPushButton[role="danger"] { color: @{danger}; }
        QPushButton[role="danger"]:pressed { background: @{pressed}; border-color: @{controlHover}; }
        QPushButton[role="danger"]:disabled { color: @{disabled}; }
        QPushButton[actionLabel="true"]:checked { color: @{buttonText}; background: transparent; border-color: transparent; }
        QPushButton[actionLabel="true"]:checked:hover { background: @{hover}; }
        QPushButton[actionLabel="true"]:checked:pressed { background: @{pressed}; }
        QPushButton[keyboardFocus="true"]:focus, QToolButton[keyboardFocus="true"]:focus,
        QPushButton[role="quiet"][keyboardFocus="true"]:focus,
        QPushButton[role="secondary"][keyboardFocus="true"]:focus,
        QPushButton[role="primary"][keyboardFocus="true"]:focus,
        QPushButton[actionLabel="true"][keyboardFocus="true"]:focus { border-color: @{accent}; }
        QPushButton#primary[keyboardFocus="true"]:focus, QPushButton[role="primary"][keyboardFocus="true"]:focus { border: 1px dashed @{onAccent}; }
        QFrame#workspaceSidebar QPushButton[role="railAction"] {
            color: @{railText}; background: transparent; border: 1px solid transparent;
            text-align: left; padding: 3px 6px; border-radius: 4px;
        }
        QFrame#workspaceSidebar QPushButton[role="railAction"]:hover { background: @{railHover}; }
        QFrame#workspaceSidebar QPushButton[role="railAction"]:pressed { background: @{railSelected}; padding: 4px 5px 2px 7px; }
        QFrame#workspaceSidebar QPushButton[role="railAction"]:disabled { color: @{railDisabled}; background: transparent; }
        QFrame#workspaceSidebar QPushButton[role="railAction"][keyboardFocus="true"]:focus { border-color: @{railAccent}; }
        QFrame#workspaceSidebar QPushButton#removeChannelButton:hover:enabled { color: @{railDanger}; }
    )");
    style += QStringLiteral(R"(
        QLineEdit, QComboBox, QSpinBox {
            color: @{text}; background: @{surface}; border: 1px solid @{controlBorder};
            border-radius: 5px; padding: 4px 9px; min-height: 22px;
            selection-background-color: @{accent}; selection-color: @{onAccent};
        }
        QLineEdit:hover, QComboBox:hover, QSpinBox:hover { border-color: @{controlHover}; }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border-color: @{accent}; background: @{focus}; }
        QComboBox::drop-down { width: 22px; border: none; }
        QComboBox::down-arrow { image: url(:/controls/@{downArrow}); width: 12px; height: 12px; }
        QComboBox::down-arrow:disabled { image: url(:/controls/@{downArrowDisabled}); }
        QSpinBox { padding-right: 23px; }
        QTableWidget#fields QSpinBox { padding: 2px 20px 2px 4px; min-height: 18px; }
        QTableWidget#fields QSpinBox QLineEdit { border: none; background: transparent; padding: 0; min-height: 0; }
        QSpinBox::up-button { subcontrol-origin: border; subcontrol-position: top right; width: 20px; border-left: 1px solid @{border}; border-top-right-radius: 2px; background: @{surfaceAlt}; }
        QSpinBox::down-button { subcontrol-origin: border; subcontrol-position: bottom right; width: 20px; border-left: 1px solid @{border}; border-bottom-right-radius: 2px; background: @{surfaceAlt}; }
        QSpinBox::up-button:hover, QSpinBox::down-button:hover { background: @{selection}; }
        QSpinBox::up-arrow { image: url(:/controls/@{upArrow}); width: 10px; height: 10px; }
        QSpinBox::down-arrow { image: url(:/controls/@{downArrow}); width: 10px; height: 10px; }
        QSpinBox::up-arrow:disabled { image: url(:/controls/@{upArrowDisabled}); }
        QSpinBox::down-arrow:disabled { image: url(:/controls/@{downArrowDisabled}); }
        QComboBox QAbstractItemView { background: @{surface}; color: @{text}; selection-background-color: @{selection}; selection-color: @{selectionText}; border: 1px solid @{controlBorder}; border-radius: 4px; padding: 3px; outline: none; }
        QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled { color: @{disabled}; background: @{background}; border-color: @{border}; }
        QLineEdit#sendInput { padding: 5px 9px; }
        QCheckBox { spacing: 6px; background: transparent; }
        QCheckBox:focus { color: @{accentPressed}; }
        QCheckBox::indicator { width: 15px; height: 15px; border: 1px solid @{controlHover}; border-radius: 2px; background: @{surface}; }
        QCheckBox::indicator:hover { border-color: @{accent}; background: @{accentTint}; }
        QCheckBox::indicator:checked { background: @{checkFill}; border-color: @{accent}; image: url(:/controls/check.png); }
        QCheckBox::indicator:disabled { border-color: @{border}; background: @{scrollTrack}; }
        QPlainTextEdit { color: @{text}; background: @{surface}; border: 1px solid @{border}; border-radius: 2px; padding: 8px; }
        QPlainTextEdit#receiveView {
            color: @{logText}; background: @{terminal}; border: none; border-bottom: 1px solid transparent; border-radius: 0px;
            padding: 8px; font-size: 15px; selection-background-color: @{selection}; selection-color: @{selectionText};
        }
        QPlainTextEdit#receiveView:focus { background: @{terminal}; border-bottom-color: @{accent}; }
        QTableView { color: @{text}; background: @{surface}; border: none; gridline-color: @{border}; selection-background-color: @{selection}; selection-color: @{selectionText}; alternate-background-color: @{surfaceAlt}; }
        QTableView::item { padding: 4px 6px; border: none; }
        QTableView::item:selected { background: @{selection}; color: @{selectionText}; }
        QTableView#frames { font-family: "Cascadia Mono", "Consolas", "Microsoft YaHei UI"; }
        QPlainTextEdit#frameUtf8Preview[hexDump="true"] { font-family: "Cascadia Mono", "Consolas", monospace; }
        QHeaderView::section { color: @{muted}; background: @{surfaceAlt}; border: none; border-bottom: 1px solid @{border}; padding: 5px 9px; font-weight: 600; }
        QListWidget#channelList { background: @{railBg}; border: none; outline: none; }
        QLabel#mcpHeading { color: @{text}; font-size: 16px; font-weight: 600; }
        QListWidget#mcpChannels, QListWidget#mcpAudit {
            color: @{text}; background: @{surface}; border: 1px solid @{border}; border-radius: 4px;
            padding: 3px; outline: none;
        }
        QListWidget#mcpChannels::item, QListWidget#mcpAudit::item { padding: 5px; }
        QListWidget#mcpChannels::item:selected, QListWidget#mcpAudit::item:selected {
            color: @{selectionText}; background: @{selection};
        }
        QListWidget#mcpChannels::indicator {
            width: 14px; height: 14px; border: 1px solid @{controlHover}; border-radius: 3px; background: @{surface};
        }
        QListWidget#mcpChannels::indicator:checked { background: @{checkFill}; border-color: @{accent}; image: url(:/controls/check.png); }
        QListWidget#mcpChannels::item:disabled { color: @{disabled}; }
        QListWidget#channelList QScrollBar:vertical, QListWidget#channelList QScrollBar::add-page:vertical, QListWidget#channelList QScrollBar::sub-page:vertical { background: @{railBg}; }
        QListWidget#channelList QScrollBar::handle:vertical { background: @{railBorder}; }
        QTabWidget::pane { background: @{surface}; border: none; }
        QTabWidget#aboutTabs::pane { border-top: 1px solid @{border}; }
        QFrame#aboutSources { background: @{surface}; }
        QFrame#aboutSources QPushButton { min-height: 18px; }
        QDialog#aboutDialog QLabel[role="muted"] { font-size: 12px; }
        QTabWidget#sessionTabs { background: @{surface}; }
        QTabWidget#sessionTabs::pane { border-top: 1px solid @{border}; }
        QTabWidget#sessionTabs::tab-bar { left: 12px; }
        QTabBar::tab { color: @{muted}; background: @{surface}; border: none; border-bottom: 2px solid transparent; padding: 5px 11px; margin: 0 3px; }
        QTabWidget#sessionTabs > QTabBar::tab { min-height: 28px; }
        QTabBar::tab:selected { color: @{text}; border-bottom-color: @{accent}; font-weight: 600; }
        QTabBar::tab:!selected:hover { color: @{buttonText}; background: @{hover}; }
        QTabBar::tab:focus { color: @{text}; }
        QTabWidget#inspectorTabs::pane { background: @{surfaceAlt}; border-top: 1px solid @{border}; }
        QTabWidget#inspectorTabs QTabBar::tab { padding: 4px 9px; margin: 0; border: none; border-bottom: 2px solid transparent; background: transparent; }
        QTabWidget#inspectorTabs QTabBar::tab:selected { color: @{text}; border-bottom-color: @{accent}; }
        QScrollArea { background: transparent; border: none; }
        QSplitter::handle { background: transparent; }
        QSplitter#workspaceSplit::handle { background: @{railBg}; border-right: 1px solid @{border}; }
        QSplitter#frameInspectorSplit::handle { background: @{surfaceAlt}; }
        QSplitter#frameInspectorSplit::handle:horizontal { border-left: 1px solid @{border}; }
        QSplitter#frameInspectorSplit::handle:vertical { border-top: 1px solid @{border}; }
        QSplitter#frameInspectorSplit::handle:hover, QSplitter#workspaceSplit::handle:hover { background: @{selection}; }
        QFrame#frameListHeading, QFrame#fieldDetailsHeading { background: @{surface}; border-bottom: 1px solid @{border}; }
        QAbstractScrollArea::corner { background: @{scrollTrack}; border: none; }
        QScrollBar:vertical { background: @{scrollTrack}; width: 10px; margin: 0; border: none; }
        QScrollBar:horizontal { background: @{scrollTrack}; height: 10px; margin: 0; border: none; }
        QScrollBar::handle:vertical { background: @{scrollHandle}; min-height: 32px; margin: 2px; border-radius: 3px; }
        QScrollBar::handle:horizontal { background: @{scrollHandle}; min-width: 32px; margin: 2px; border-radius: 3px; }
        QScrollBar::handle:vertical:hover, QScrollBar::handle:horizontal:hover { background: @{controlHover}; }
        QScrollBar::handle:vertical:pressed, QScrollBar::handle:horizontal:pressed { background: @{muted}; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; border: none; background: @{scrollTrack}; }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; border: none; background: @{scrollTrack}; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical,
        QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: @{scrollTrack}; }
        QScrollBar::up-arrow, QScrollBar::down-arrow, QScrollBar::left-arrow, QScrollBar::right-arrow { width: 0; height: 0; image: none; }
        QStatusBar { color: @{muted}; background: @{surfaceAlt}; border-top: 1px solid @{border}; font-size: 12px; }
        QStatusBar::item { border: none; }
        QLabel#channelAlertBanner { color: @{danger}; background: @{alertTint}; font-weight: 600; padding: 4px 8px; }
        QToolTip { color: @{text}; background: @{surface}; border: 1px solid @{controlBorder}; border-radius: 4px; padding: 5px 8px; }
        QMenu { color: @{text}; background: @{surface}; border: 1px solid @{controlBorder}; padding: 4px; }
        QMenu::item { background: transparent; padding: 5px 24px 5px 12px; border-radius: 4px; }
        QMenu::item:selected { color: @{selectionText}; background: @{selection}; }
        QMenu::item:disabled { color: @{disabled}; background: transparent; }
        QMenu::indicator {
            width: 16px; height: 16px; background: transparent; border: none;
            subcontrol-origin: padding; subcontrol-position: center left; left: 3px;
        }
        QMenu::indicator:unchecked { image: none; }
        QMenu::indicator:checked { image: url(:/controls/@{menuCheck}); }
        QMenu::separator { height: 1px; background: @{border}; margin: 4px 6px; }
    )");
    const QByteArray primaryPressed = QColor(colors().accent).darker(125).name().toLatin1();
    const struct { const char *name; const char *value; } tokens[] = {
        {"background", colors().background},
        {"surface", colors().surface},
        {"surfaceAlt", colors().surfaceAlt},
        {"railBg", railColors().bg},
        {"railBorder", railColors().border},
        {"railText", railColors().text},
        {"railMuted", railColors().muted},
        {"railAccent", railColors().accent},
        {"railHover", railColors().hover},
        {"railSelected", railColors().selected},
        {"railDanger", railColors().danger},
        {"railDisabled", railColors().disabled},
        {"text", colors().text},
        {"muted", colors().muted},
        {"border", colors().border},
        {"accent", colors().accent},
        {"terminal", colors().terminal},
        {"danger", colors().danger},
        {"selectionText", colors().selectionText},
        {"accentTint", colors().accentTint},
        {"scrollTrack", colors().scrollTrack},
        {"diagnosticText", theme == Theme::Dark ? colors().selectionText : colors().accent},
        {"warning", colors().warning},
        {"success", colors().success},
        {"successTint", colors().successTint},
        {"alertTint", theme == Theme::Dark ? "#442c30" : "#fbe9e9"},
        // Light: a white command bar above the tinted channel rail. Dark keeps its raised bar.
        {"commandBar", theme == Theme::Dark ? colors().surfaceAlt : colors().surface},
        {"checkFill", currentPalette().checkFill},
        {"menuCheck", theme == Theme::Dark ? "menu-check-dark.png" : "menu-check.png"},
        {"buttonText", colors().buttonText},
        {"controlBorder", colors().controlBorder},
        {"hover", colors().hover},
        {"controlHover", colors().controlHover},
        {"pressed", colors().pressed},
        {"disabled", colors().disabled},
        {"accentHover", colors().accentHover},
        {"accentPressed", colors().accentPressed},
        {"primaryPressed", primaryPressed.constData()},
        {"selection", colors().selection},
        {"focus", colors().focus},
        {"logText", colors().logText},
        {"scrollHandle", colors().scrollHandle},
        {"onAccent", colors().onAccent},
        {"downArrow", theme == Theme::Dark ? "down-dark.png" : "down.png"},
        {"upArrow", theme == Theme::Dark ? "up-dark.png" : "up.png"},
        {"downArrowDisabled", theme == Theme::Dark ? "down-dark-disabled.png" : "down-disabled.png"},
        {"upArrowDisabled", theme == Theme::Dark ? "up-dark-disabled.png" : "up-disabled.png"}
    };
    for (const auto &token : tokens)
        style.replace(QStringLiteral("@{%1}").arg(QLatin1String(token.name)), QLatin1String(token.value));
    app.setStyleSheet(style);
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // Qt reapplies the native title bar scheme when the application palette changes.
    if (app.platformName() == QStringLiteral("windows"))
        app.styleHints()->setColorScheme(theme == Theme::Dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
#endif
    for (QWidget *widget : QApplication::allWidgets()) {
        if (auto *view = qobject_cast<QPlainTextEdit *>(widget))
            for (auto *highlighter : view->document()->findChildren<QSyntaxHighlighter *>()) highlighter->rehighlight();
        widget->update();
    }
    emit themeNotifier().themeChanged();
}
}
