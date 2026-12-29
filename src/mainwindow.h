#pragma once
#include <QMainWindow>
#include <QList>
#include <QPointer>

class QLabel;
class QAction;
class QHBoxLayout;
class QListWidget;
class QPushButton;
class QResizeEvent;
class QSplitter;
class QStackedWidget;
class QTimer;
class QShowEvent;
class QWidget;
class PortPanel;
namespace mcp { class Server; }

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(bool demo = false, QWidget *parent = nullptr);
    void setPreviewPage(const QString &page);
    // Opens or closes the settings panel of every channel (--show-config).
    void setInspectorsVisible(bool visible);
    void setChannelFullscreen(bool enabled);
    // The CMake project version this binary was built from. main() makes it
    // the application version, which the About dialog shows.
    static QString buildVersion();
protected:
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
private:
    // The constructor by area.
    void applyInitialSize();
    void fitSidebar(int windowWidth);
    QWidget *buildCommandBar();
    void buildMarkerActions(QHBoxLayout *layout);
    void buildDiagnosticsButton(QHBoxLayout *layout);
    void buildUtilityActions(QHBoxLayout *layout);
    void syncLanguageMenu();
    QWidget *buildSidebar();
    QWidget *buildRailHeader();
    QWidget *buildRailFooter();
    QWidget *buildChannelStack();
    void buildAlertBar();
    void connectChannelList();
    void setupShortcuts();
    void setupTimers();
    void showAbout();
    void showDiagnostics();
    mcp::Server *m_diagnostics = nullptr;
    void markConnectedChannels(const QString &note = {});
    void promptForMarkerNote();
    void syncTheme();
    void updateTitleBarTheme(bool refreshFrame);
    void addChannel(bool demo = false);
    void removeChannel();
    void stepChannel(int delta);
    void updateChannels();
    QList<PortPanel *> m_channels;
    QListWidget *m_channelList = nullptr;
    QStackedWidget *m_stack;
    QWidget *m_commandBar = nullptr;
    QSplitter *m_workspaceSplit = nullptr;
    QWidget *m_sidebar = nullptr;
    QWidget *m_emptyPage = nullptr;
    QLabel *m_summary;
    QPushButton *m_addChannel = nullptr;
    QPushButton *m_disconnectAll;
    QWidget *m_markerButtons = nullptr;
    QAction *m_quickMark = nullptr;
    QAction *m_markWithNote = nullptr;
    QPushButton *m_removeChannel;
    QPushButton *m_themeButton = nullptr;
    QPushButton *m_paletteButton = nullptr;
    QPushButton *m_languageButton = nullptr;
    QLabel *m_alertBanner = nullptr;
    QPushButton *m_locateAlert = nullptr;
    QPointer<PortPanel> m_alertChannel;
    QPointer<PortPanel> m_fullscreenChannel;
    QPointer<QWidget> m_focusBeforeFullscreen;
    QByteArray m_geometryBeforeFullscreen;
    int m_requestedSidebarWidth = 210;
    QTimer *m_portRescan = nullptr;
    bool m_demo;
    int m_nextChannelId = 1;
    quint64 m_nextMarkerId = 1;
};
