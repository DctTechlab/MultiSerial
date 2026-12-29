#pragma once

#include "core/serialchannel.h"
#include "core/frameparser.h"
#include "core/fielddecoder.h"
#include "ui/textlogstream.h"
#include "ui/textlogfile.h"
#include <QWidget>
#include <QHash>
#include <QList>
#include <QStringDecoder>
#include <QStringList>
#include <QTextCharFormat>
#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QHBoxLayout;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QShortcut;
class QSpinBox;
class QSplitter;
class QTableWidget;
class QTimer;
class QTabWidget;
class QVBoxLayout;
class ChannelCounters;
namespace ui { class LogFilter; }

class PortPanel : public QWidget {
    Q_OBJECT
public:
    explicit PortPanel(int number, QWidget *parent = nullptr);
    ~PortPanel() override;
    bool isOpen() const;
    int channelId() const { return m_number; }
    QString retainedLog() const;
    quint64 invalidFrames() const { return m_invalid; }
    QString portName() const;
    QString portAlias() const { return m_currentAlias; }
    QString portTitle() const;
    QString displayName() const;
    quint64 rxBytes() const { return m_rx; }
    quint64 txBytes() const { return m_tx; }
    // The same timestamped entry is supplied to each participating channel.
    void appendLogMarker(const QString &entry);
    QString deviceDescription() const;
    QString connectionDescription() const;
    QString alertText() const { return m_alertText; }
    QString alertLabel() const;
    void refreshTheme();
    // Columns of the received-frame table.
    enum FrameColumn {
        FrameSequenceColumn, FrameTimeColumn, FrameIntervalColumn,
        FrameSizeColumn, FrameCheckColumn, FrameDataColumn, FrameColumnCount
    };
    // One row of the port list.
    struct PortEntry { QString name; QString device; QString tooltip; };
    // Replaces the system port enumeration (tests); an empty function restores it.
    static void setPortLister(std::function<QList<PortEntry>()> lister);
    // The ports of the system (or of the replaced enumeration).
    static QList<PortEntry> listPorts();
    // Replaces how a channel's SerialChannel is created (tests); an empty function restores it.
    static void setChannelFactory(std::function<ms::SerialChannel *(QObject *)> factory);
    // Skipped while connected. With onlyIfChanged the list is left alone when
    // the ports are the same as last time or the dropdown is open.
    void refreshPorts(bool onlyIfChanged = false);
    // The same with a list enumerated by the caller, shared by all channels.
    void refreshPorts(const QList<PortEntry> &ports, bool onlyIfChanged = false);
    // False while connected or connecting: refreshPorts would do nothing.
    bool acceptsPortRefresh() const;
    // After a device was plugged in or removed. Unlike refreshPorts(ports, true)
    // it waits until the user has finished typing in the port box.
    void refreshPortsAfterDeviceChange(const QList<PortEntry> &ports);
    // Does nothing while a connection is being made.
    void toggleConnection();
    void disconnectPort();
    void startDemo(int seed);
    void stopActivities();
    void setLogFocus(bool enabled);
    void editPortAlias();
    // Opens or closes the settings panel, like its button in the header.
    void setInspectorVisible(bool visible);
    // Shows the frame page and framing settings, or the monitor page and
    // connection settings (screenshots).
    void showPreviewPage(bool protocol);
    // Remembers a sent text for Up/Down in the send box.
    void recordSendHistory(const QString &text);
    static constexpr int SendHistoryLimit = 50;
    // Below this panel width the settings open over the log instead of beside it.
    static constexpr int DockedInspectorMinWidth = 870;
signals:
    void diagnosticBatch(const ms::ReceiveBatch &batch, qint64 timeMs, bool hex);
    void diagnosticEntry(const QString &text);
    void diagnosticReset();
    void diagnosticClear();
    void diagnosticPortChanged();
    void stateChanged();
    void fullscreenRequested(bool enabled);
    void noticeChanged(const QString &text, bool error);
protected:
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
private:
    void retranslateView();
    void refreshLanguageState();
    void updateRecordLabels();
    void updateTextLogLabels();
    void updateFullscreenLabels();
    void updateAliasTooltip();
    void buildUi();
    // buildUi() by area (portpanelview.cpp). Each returns the area's root widget.
    QWidget *buildHeader();
    QWidget *buildMonitorPage();
    QWidget *buildTerminalToolbar();
    QWidget *buildSearchBar();
    void buildTerminal();
    void connectSearch();
    QWidget *buildTerminalMeta();
    QWidget *buildParsePage();
    QWidget *buildSendComposer();
    QWidget *buildInspector();
    QWidget *buildConnectionPage();
    QWidget *buildProtocolPage();
    // Find bar.
    void showSearch(bool focus);
    void closeSearch();
    void navigateSearch(bool previous);
    void updateFindHint();
    void updateFindCount(int current, int total);
    void updateSendSummary();
    void updatePortSelection();
    void reloadPortAlias();
    void applyPortAlias(const QString &alias);
    void commitPortAlias();
    void updateAliasModel(const QString &portName, const QString &alias);
    void updateChannelHeading();
    void updateFocusContext();
    void setNotice(const QString &text, bool error = false);
    void setAlert(const QString &text);
    void clearAlert(const QString &notice, bool logRecovery = false);
    void appendAlertLog(const QString &kind, const QString &text);
    void handleConnectionLost(const QString &reason);
    ms::ProtocolConfig protocolConfig(bool *ok = nullptr, QString *error = nullptr) const;
    void updateCounters();
    void updateProtocol();
    void updateStatus(bool opened);
    // Reads baud rate, data bits, parity, stop bits and flow control from the
    // connection page. Returns false and an error for an invalid entry.
    bool readSerialSettings(ms::SerialConfig *config, QString *error) const;
    void showSerialSettings(const ms::SerialConfig &config);
    // Sends changed settings of an open port to the channel at once.
    void applyLiveSerialSettings();
    void handleSettingsApplied(const ms::SerialConfig &settings, const QString &error);
    void appendBatch(const ms::ReceiveBatch &batch);
    void insertLogText(const QString &text, bool startNewEntry, const QTextCharFormat &format = {});
    // An entry on its own line. Entries that only describe the view are not
    // copied to the continuous text log.
    void appendLogEntry(const QString &text, const QTextCharFormat &format = {}, bool toTextLog = true);
    void resetReceiveText();
    // Frames wait in m_recentFrames; the table is only touched while shown.
    void queueFrames(const QList<ms::ParsedFrame> &frames, qint64 batchTimeMs);
    void syncFrameTable();
    int selectedFrameRow() const;
    void updateFrameNavigation();
    void updateFieldControls();
    void updateFieldGuide();
    std::optional<ms::ByteRange> selectedTextByteRange() const;
    void setPreviewHexDump(bool hexDump);
    int fittingBytesPerLine() const;
    void noteDisplayThrottled(quint64 omittedRawBytes);
    void reportDisplayThrottle();
    void toggleTextLog();
    void stopTextLog(const QString &notice);
    // Toolbar actions drop their text and keep the icon when the toolbar is
    // too narrow for all labels (small window with the settings open).
    void setToolLabel(QPushButton *tool, const QString &label);
    void updateToolbarLabels();
    // Only send-class errors stop periodic sending.
    void showError(const QString &text, ms::ErrorKind kind = ms::ErrorKind::Send);
    void sendData();
    void toggleRecording();
    void clearLog();
    void saveLog();
    void addField();
    void addFieldFromRange(int offset, int length, ms::FieldType type);
    void insertField(int offset, ms::FieldType type, int length);
    void removeFieldRow(int row);
    void browseSendHistory(bool older);
    void showQuickCommands();
    void fillQuickCommandMenu();
    // Docks the settings beside the log, or lays them over it in a narrow window.
    void updateInspectorPlacement();
    void positionInspectorOverlay();
    void decodeSelectedFrame();
    QList<ms::FieldSpec> fieldSpecs() const;
    void demoTick();

    int m_number;
    ms::SerialChannel *m_channel;
    QComboBox *m_port;
    QLineEdit *m_portAliasInput;
    QLabel *m_portDescription;
    QComboBox *m_baud;
    QComboBox *m_dataBits;
    QComboBox *m_parity;
    QComboBox *m_stopBits;
    QComboBox *m_flow;
    QPushButton *m_connect;
    QLabel *m_status;
    QLabel *m_sessionTitle;
    QLabel *m_sessionDevice;
    QLabel *m_serialDescription;
    ChannelCounters *m_counters;
    QLabel *m_notice;
    QComboBox *m_framing;
    QLineEdit *m_delimiter;
    QSpinBox *m_frameLength;
    QComboBox *m_checksum;
    QComboBox *m_display;
    QPushButton *m_pause;
    QPushButton *m_wrap;
    QPlainTextEdit *m_receive;
    QTableWidget *m_frames = nullptr;
    QPushButton *m_previousFrame;
    QPushButton *m_nextFrame;
    QTableWidget *m_fields;
    int m_nextFieldNumber = 1;
    QLabel *m_framePreviewHeading;
    QPlainTextEdit *m_frameUtf8Preview = nullptr;
    QWidget *m_fieldDetailsPanel;
    QSplitter *m_frameDetailsSplit;
    QLabel *m_fieldGuide;
    QPushButton *m_toggleFrameFields;
    QPushButton *m_addSelectionField;
    QLineEdit *m_send;
    QPushButton *m_quickButton;
    QMenu *m_quickMenu;
    QMenu *m_quickRemoveMenu = nullptr;
    // Oldest first, at most SendHistoryLimit. m_historyIndex is -1 while the
    // box holds text that is not being browsed.
    QStringList m_sendHistory;
    int m_historyIndex = -1;
    QString m_historyDraft;
    QComboBox *m_sendFormat;
    QComboBox *m_lineEnding;
    QCheckBox *m_repeat;
    QSpinBox *m_interval;
    QPushButton *m_record;
    QPushButton *m_textLogButton;
    QPushButton *m_saveLog;
    QPushButton *m_clearLog;
    QPushButton *m_sendButton;
    QPushButton *m_toggleSendOptions;
    QPushButton *m_addField;
    QPushButton *m_removeField;
    QPushButton *m_applyProtocol;
    // Find bar and the filter it drives.
    QWidget *m_searchBar;
    QLineEdit *m_logFilterInput;
    QLabel *m_findCount;
    QPushButton *m_findLog;
    QPushButton *m_findPrevious;
    QPushButton *m_findNext;
    QPushButton *m_findClose;
    QCheckBox *m_onlyMatches;
    QShortcut *m_findEscape;
    ui::LogFilter *m_logFilter;
    QTabWidget *m_inspectorTabs;
    QScrollArea *m_connectionScroll;
    QWidget *m_terminalToolbar = nullptr;
    QVBoxLayout *m_monitorLayout = nullptr;
    QList<QPushButton *> m_labelledTools;
    bool m_updatingToolbar = false;
    QPushButton *m_toggleInspector;
    QWidget *m_inspector;
    QHBoxLayout *m_rootLayout = nullptr;
    bool m_inspectorOverlay = false;
    QString m_portListSignature;
    bool m_portListKnown = false;
    // A device change arrived while the port box was being edited.
    bool m_portRefreshDeferred = false;
    // An open request is on its way to the worker and not answered yet.
    bool m_connecting = false;
    // Counts text log write failures, to tell whether stopping caused one.
    int m_textLogFailures = 0;
    QWidget *m_sessionHeader;
    QWidget *m_sendComposer;
    QWidget *m_terminalMeta;
    QTabWidget *m_sessionTabs;
    QLabel *m_focusContext;
    QPushButton *m_stopRepeat;
    QPushButton *m_channelFullscreen;
    bool m_logFocus = false;
    int m_previousPage = 0;
    QTimer *m_sendTimer;
    QTimer *m_demoTimer;
    bool m_userDisconnectRequested = false;
    QString m_selectedPortName;
    QString m_currentAlias;
    QString m_aliasEditingPort;
    bool m_aliasEditingDemo = false;
    QHash<QString, QString> m_demoAliases;
    QString m_alertText;
    QString m_recordingPath;
    QString m_disconnectReason;
    ms::FrameParser m_demoParser;
    quint64 m_rx = 0;
    quint64 m_tx = 0;
    quint64 m_frameCount = 0;
    quint64 m_invalid = 0;
    quint64 m_discarded = 0;
    quint64 m_dropped = 0;
    bool m_recording = false;
    bool m_demo = false;
    int m_demoSeed = 0;
    quint32 m_demoSequence = 0;
    QStringDecoder m_decoder{QStringDecoder::Utf8};
    ui::TextLogStream m_textStream;
    bool m_newTextEntry = true;
    // A received frame and the time since the frame before it (-1: none).
    struct RecentFrame {
        ms::ParsedFrame frame;
        qint64 intervalMs = -1;
    };
    // The most recent frames, at most FrameCapacity. The last
    // m_framesNotInTable of them have not been put into the table yet.
    QList<RecentFrame> m_recentFrames;
    // Arrival time of the newest frame, for the next interval. 0 after the
    // frame list is cleared or a new connection starts.
    qint64 m_lastFrameAtMs = 0;
    int m_framesNotInTable = 0;
    bool m_frameSelectedByUser = false;
    // Frame the field table currently shows; compared to skip repeat decoding.
    QByteArray m_decodedFrame;
    bool m_decodedFrameValid = false;
    // The preview shows a hex dump instead of UTF-8 text for a binary frame.
    bool m_previewHexDump = false;
    // Bytes per hex dump line: 16, or 8 when the preview is too narrow.
    int m_previewBytesPerLine = 16;
    // Serial settings of the open connection, as the driver reported them.
    ms::SerialConfig m_appliedSettings;
    // The newest settings sent to the channel, so one change is sent once.
    ms::SerialConfig m_requestedSettings;
    // Display-throttle reports are limited to about one per second.
    QTimer *m_throttleTimer;
    bool m_throttleNoticePending = false;
    quint64 m_throttledRawBytes = 0;
    ui::TextLogFile *m_textLog = nullptr;
};
