#pragma once
#include <QColor>
#include <QIcon>
#include <QPlainTextEdit>
class QApplication;
class QTextCharFormat;

namespace ui {
enum class Theme { Light, Dark };
enum class Accent { Blue, Teal, Slate };
class ThemeNotifier final : public QObject {
    Q_OBJECT
signals:
    void themeChanged();
};
ThemeNotifier &themeNotifier();
struct ThemeColors {
    const char *background, *surface, *surfaceAlt, *navigation, *text, *muted, *placeholder, *disabled;
    const char *border, *controlBorder, *controlHover, *buttonText, *hover, *pressed;
    const char *accent, *accentHover, *accentPressed, *accentTint, *selection, *selectionText, *focus;
    const char *success, *successTint, *warning, *danger, *scrollTrack, *scrollHandle;
    const char *terminal, *logText, *logSecondary, *channelReceive, *channelTransmit, *onAccent;
    const char *logInfo, *logFatal;
    const char *searchMatch, *searchMatchText;
};
struct RailColors {
    const char *bg, *panel, *hover, *selected, *text, *muted, *accent, *border, *success, *danger, *disabled;
};
Theme currentTheme();
Accent currentAccent();
const ThemeColors &colors();
const RailColors &railColors();
enum class Icon {
    Ports, Plus, Refresh, Close, Plug, Send, Record, Stop, Trash, Settings,
    ChevronDown, Grid, Terminal, Protocol, Check, Info, Pause, Save, Theme,
    Search, ChevronUp, Fullscreen, ExitFullscreen, Palette, Moon, Sun, MoreVertical, Bookmark,
    Play, Wrap, Download, External, Network
};
enum class IconTone { Muted, Button, OnAccent, Danger, Rail, Success, Accent, Warning };
QIcon icon(Icon glyph, IconTone tone = IconTone::Muted);
void applyTheme(QApplication &app, Theme theme = Theme::Light);
void applyAccent(QApplication &app, Accent accent);
void styleTerminal(QPlainTextEdit *view);
const QTextCharFormat &hexLogFormat();
class TerminalView : public QPlainTextEdit {
public:
    explicit TerminalView(QWidget *parent = nullptr);
protected:
    void paintEvent(QPaintEvent *event) override;
};
}
