#include "mainwindow.h"
#include "portpanel.h"
#include "core/language.h"
#include "ui/theme.h"
#include "ui/motion.h"
#include "ui/logfilter.h"
#include "ui/logexport.h"
#include "ui/portalias.h"
#include "ui/quickcommands.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QDateTime>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QImage>
#include <QInputDialog>
#include <QDir>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollBar>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSerialPort>
#include <QSignalSpy>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabWidget>
#include <QTabBar>
#include <QPushButton>
#include <QSettings>
#include <QStandardItemModel>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantAnimation>
#include <QTableWidget>
#include <QTableView>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextLayout>
#include <QtTest>
#include <atomic>
#include <cmath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dbt.h>
#endif

class UiTests : public QObject {
    Q_OBJECT
    QTemporaryDir m_settingsDir;
    QSettings::Format m_previousFormat = QSettings::defaultFormat();
    QString m_previousOrganization;
    QString m_previousApplication;

    static bool addFirstManualField(PortPanel &panel) {
        auto *toggle = panel.findChild<QPushButton *>("toggleFrameFieldsButton");
        auto *add = panel.findChild<QPushButton *>("addFieldButton");
        auto *fields = panel.findChild<QTableWidget *>("fields");
        if (!toggle || !add || !fields || fields->rowCount() != 0) return false;
        panel.showPreviewPage(true);
        if (!toggle->isChecked()) toggle->click();
        add->click();
        return fields->rowCount() == 1 && fields->item(0, 4);
    }

    // Drive only our named Qt dialog, and close it on timeout so a broken test
    // cannot leave a modal dialog hanging indefinitely.
    static bool driveSaveDialog(QPushButton *button, const QString &fileName, bool accept,
                                const QString &dialogName = QStringLiteral("logSaveDialog")) {
        bool completed = false;
        QPointer<QFileDialog> selectedDialog;
        const QFileInfo target(fileName);
        const QString targetDirectory = target.absolutePath();
        const QString targetPath = QDir::cleanPath(target.absoluteFilePath());
        QTimer poll;
        poll.setInterval(10);
        QObject::connect(&poll, &QTimer::timeout, [&] {
            if (!selectedDialog) {
                for (QWidget *widget : QApplication::topLevelWidgets()) {
                    auto *dialog = qobject_cast<QFileDialog *>(widget);
                    if (dialog && dialog->isVisible() && dialog->objectName() == dialogName) {
                        selectedDialog = dialog;
                        break;
                    }
                }
            }
            if (!selectedDialog) return;
            if (!accept) {
                completed = true;
                poll.stop();
                selectedDialog->reject();
                return;
            }
            if (QDir::cleanPath(selectedDialog->directory().absolutePath()).compare(
                    QDir::cleanPath(targetDirectory), Qt::CaseInsensitive) != 0) {
                selectedDialog->setDirectory(targetDirectory);
                return;
            }
            auto *nameEdit = selectedDialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit"));
            if (!nameEdit) return;
            nameEdit->setText(target.fileName());
            const QStringList selected = selectedDialog->selectedFiles();
            if (selected.size() != 1 ||
                QDir::cleanPath(QFileInfo(selected.first()).absoluteFilePath()).compare(targetPath, Qt::CaseInsensitive) != 0)
                return;
            completed = true;
            poll.stop();
            QMetaObject::invokeMethod(selectedDialog.data(), "accept", Qt::DirectConnection);
        });
        QTimer watchdog;
        watchdog.setSingleShot(true);
        QObject::connect(&watchdog, &QTimer::timeout, [&] {
            if (selectedDialog) selectedDialog->reject();
            else for (QWidget *widget : QApplication::topLevelWidgets())
                if (auto *dialog = qobject_cast<QDialog *>(widget); dialog && dialog->isVisible()) dialog->reject();
        });
        poll.start();
        watchdog.start(3000);
        button->click();
        poll.stop();
        watchdog.stop();
        return completed;
    }

private slots:
    void initTestCase() {
        QVERIFY(m_settingsDir.isValid());
        m_previousOrganization = QCoreApplication::organizationName();
        m_previousApplication = QCoreApplication::applicationName();
        QCoreApplication::setOrganizationName(QStringLiteral("MultiSerialQtUiTests"));
        QCoreApplication::setApplicationName(QStringLiteral("Isolated"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
        ui::applyTheme(*qobject_cast<QApplication *>(QCoreApplication::instance()));
    }

    void cleanupTestCase() {
        QSettings::setDefaultFormat(m_previousFormat);
        QCoreApplication::setOrganizationName(m_previousOrganization);
        QCoreApplication::setApplicationName(m_previousApplication);
    }

    // Animated paths must run the same on every machine, whatever the system
    // "animation effects" switch says; a test that needs them off says so itself.
    void init() { ui::setMotionOverride(ui::MotionOverride::On); }

    // Removed channels close in the background; none may outlive its test.
    void cleanup() {
        QVERIFY(ms::SerialChannel::waitForPendingShutdowns(5000));
    }

    void onlySendErrorsStopPeriodicSending() {
        PortPanel panel(1);
        panel.resize(900, 700);
        panel.show();
        panel.startDemo(1);
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *repeat = panel.findChild<QCheckBox *>("repeatSend");
        auto *interval = panel.findChild<QSpinBox *>("sendInterval");
        auto *sendTimer = panel.findChild<QTimer *>("sendTimer");
        auto *notice = panel.findChild<QLabel *>("notice");
        QVERIFY(channel && repeat && interval && sendTimer && notice);
        // Long enough that the timer never fires here (demo mode refuses to send).
        interval->setValue(600000);
        repeat->setChecked(true);
        QVERIFY(repeat->isChecked());
        QVERIFY(sendTimer->isActive());
        const struct { ms::ErrorKind kind; QString text; } unrelated[] = {
            {ms::ErrorKind::Protocol, QStringLiteral("拆包超长")},
            {ms::ErrorKind::Recording, QStringLiteral("录制写入失败")},
            {ms::ErrorKind::Port, QStringLiteral("帧错误")},
        };
        for (const auto &error : unrelated) {
            emit channel->errorOccurred(error.text, error.kind);
            QVERIFY2(notice->text().contains(error.text), qPrintable(notice->text()));
            QVERIFY2(repeat->isChecked(), qPrintable(error.text));
            QVERIFY2(sendTimer->isActive(), qPrintable(error.text));
        }
        emit channel->errorOccurred(QStringLiteral("发送缓冲区已满"), ms::ErrorKind::Send);
        QVERIFY(notice->text().contains(QStringLiteral("发送缓冲区已满")));
        QVERIFY(!repeat->isChecked());
        QVERIFY(!sendTimer->isActive());
    }

    void periodicSendTimerIsPreciseAndKeepsPeriodWhileTyping() {
        PortPanel panel(1);
        panel.resize(900, 700);
        panel.show();
        panel.startDemo(1);
        auto *repeat = panel.findChild<QCheckBox *>("repeatSend");
        auto *interval = panel.findChild<QSpinBox *>("sendInterval");
        auto *sendTimer = panel.findChild<QTimer *>("sendTimer");
        QVERIFY(repeat && interval && sendTimer);
        QCOMPARE(sendTimer->timerType(), Qt::PreciseTimer);
        QCOMPARE(interval->minimum(), 20);
        auto *edit = interval->findChild<QLineEdit *>();
        QVERIFY(edit);
        interval->setValue(600000);
        repeat->setChecked(true);
        QVERIFY(sendTimer->isActive());
        QCOMPARE(sendTimer->interval(), 600000);
        const int timerId = sendTimer->timerId();

        // Each keystroke used to apply an intermediate value and restart the period.
        QSignalSpy changes(interval, &QSpinBox::valueChanged);
        interval->setFocus();
        edit->selectAll();
        QTest::keyClicks(edit, QStringLiteral("2500"));
        QCOMPARE(changes.size(), 0);
        QCOMPARE(sendTimer->interval(), 600000);
        QCOMPARE(sendTimer->timerId(), timerId);
        QVERIFY(sendTimer->isActive());
        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(changes.size(), 1);
        QCOMPARE(interval->value(), 2500);
        QCOMPARE(sendTimer->interval(), 2500);
        QVERIFY(sendTimer->isActive());
        // Confirming the same value again leaves the running period alone.
        const int appliedId = sendTimer->timerId();
        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(sendTimer->timerId(), appliedId);
        repeat->setChecked(false);
        QVERIFY(!sendTimer->isActive());
    }

    void receiveLogUsesWorkerTimestampAndReportsUnsentBytes() {
        PortPanel panel(1);
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *display = panel.findChild<QComboBox *>("displayFormat");
        auto *view = panel.findChild<QPlainTextEdit *>("receiveView");
        auto *notice = panel.findChild<QLabel *>("notice");
        QVERIFY(channel && display && view && notice);
        const QDateTime arrived(QDate(2024, 1, 2), QTime(3, 4, 5, 678));
        quint64 total = 0;
        const auto feed = [&](const QByteArray &bytes, qint64 receivedAtMs) {
            ms::ReceiveBatch batch;
            batch.raw = bytes;
            total += quint64(bytes.size());
            batch.rxBytes = total;
            batch.receivedAtMs = receivedAtMs;
            emit channel->received(batch);
        };
        display->setCurrentIndex(0);
        feed(QByteArray::fromHex("a1b2"), arrived.toMSecsSinceEpoch());
        QVERIFY2(view->toPlainText().contains(QStringLiteral("[03:04:05.678] RX  A1 B2")), qPrintable(view->toPlainText()));
        display->setCurrentIndex(1);
        feed("text line\n", arrived.addMSecs(111).toMSecsSinceEpoch());
        QVERIFY2(view->toPlainText().contains(QStringLiteral("[03:04:05.789] RX")), qPrintable(view->toPlainText()));
        // Batches without a worker time (demo data) fall back to the current time.
        feed("later\n", 0);
        QVERIFY(view->toPlainText().contains(QStringLiteral("later")));
        QVERIFY(!view->toPlainText().contains(QDateTime::fromMSecsSinceEpoch(0).toString(QStringLiteral("[HH:mm:ss.zzz]"))));

        emit channel->unsentBytesDiscarded(1234);
        QVERIFY2(notice->text().contains(QStringLiteral("1234 字节未发出")), qPrintable(notice->text()));
        QVERIFY(view->toPlainText().contains(QStringLiteral("断开时有 1234 字节未发出")));
    }

    void sessionThemeAndOpenChannels() {
        auto *app = qobject_cast<QApplication *>(QCoreApplication::instance());
        QVERIFY(app);
        QSettings settings;
        const QString legacyKey = QStringLiteral("appearance/theme");
        settings.setValue(legacyKey, QStringLiteral("dark"));
        const auto reset = qScopeGuard([&] { settings.remove(legacyKey); ui::applyTheme(*app); });
        ui::applyTheme(*app);
        QCOMPARE(ui::currentTheme(), ui::Theme::Light);
        QCOMPARE(app->palette().color(QPalette::Window), QColor(ui::colors().background));

        MainWindow window(true);
        window.show();
        auto *toggle = window.findChild<QPushButton *>("themeToggleButton");
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        auto *add = window.findChild<QPushButton *>("primary");
        QVERIFY(toggle && list && stack && add);
        QVERIFY(toggle->isCheckable());
        QVERIFY(!toggle->isChecked());
        QVERIFY(toggle->text().isEmpty() && !toggle->icon().isNull());
        QCOMPARE(toggle->accessibleName(), QStringLiteral("深色模式"));
        QCOMPARE(toggle->toolTip(), QStringLiteral("切换到深色模式"));
        list->setCurrentRow(0);
        auto *panel = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(panel && panel->isOpen());
        auto *log = panel->findChild<QPlainTextEdit *>("receiveView");
        auto *pause = panel->findChild<QAbstractButton *>("pauseDisplay");
        auto *send = panel->findChild<QLineEdit *>("sendInput");
        auto *frames = panel->findChild<QTableWidget *>("frames");
        auto *sessionTabs = panel->findChild<QTabWidget *>("sessionTabs");
        QVERIFY(log && pause && send && frames && sessionTabs);
        QTRY_VERIFY_WITH_TIMEOUT(log->toPlainText().contains(QStringLiteral("RX")), 3000);
        // The frame table is only filled while its page is shown.
        sessionTabs->setCurrentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(frames->item(0, PortPanel::FrameCheckColumn), 3000);
        sessionTabs->setCurrentIndex(0);
        QCOMPARE(frames->item(0, PortPanel::FrameCheckColumn)->foreground().color(), QColor(ui::colors().success));
        pause->setChecked(true);
        // Real formatting on an existing document, without sending data.
        log->appendPlainText(QStringLiteral("[12:34:56.789] TX test record"));
        send->setText(QStringLiteral("unfinished input"));
        QTextCursor selection(log->document());
        selection.setPosition(0);
        selection.setPosition(8, QTextCursor::KeepAnchor);
        log->setTextCursor(selection);
        const QString snapshot = log->toPlainText();
        const QString selectedText = log->textCursor().selectedText();
        const quint64 bytesBefore = panel->rxBytes();

        auto formattedColor = [log](const QString &token) {
            for (QTextBlock block = log->document()->begin(); block.isValid(); block = block.next()) {
                const int start = block.text().indexOf(token);
                if (start < 0 || !block.layout()) continue;
                const auto ranges = block.layout()->formats();
                for (const auto &range : ranges)
                    if (range.start <= start && range.start + range.length >= start + token.size())
                        return range.format.foreground().color();
            }
            return QColor();
        };
        QTRY_COMPARE(formattedColor(QStringLiteral("RX")), QColor(ui::colors().logSecondary));
        QTRY_COMPARE(formattedColor(QStringLiteral("TX")), QColor(ui::colors().logSecondary));
        const QColor lightBackground = app->palette().color(QPalette::Window);
        const QColor lightRx = formattedColor(QStringLiteral("RX"));
        const QColor lightTx = formattedColor(QStringLiteral("TX"));

        const auto checkRail = [&] {
            const auto &rail = ui::railColors();
            const QColor background(rail.bg);
            QVERIFY(ui::currentTheme() == ui::Theme::Light ? background.lightness() >= 180 : background.lightness() <= 100);
            const QImage frame = window.grab().toImage();
            auto *header = window.findChild<QWidget *>("channelRailHeader");
            auto *footer = window.findChild<QWidget *>("channelRailFooter");
            QVERIFY(header && footer);
            for (auto *part : {header, list->viewport(), footer}) {
                // At the left edge the panel background is visible even on a selected row.
                const QPoint point = part->mapTo(&window, QPoint(1, 2));
                QCOMPARE(frame.pixelColor(point * frame.devicePixelRatio()), background);
            }
            const auto luminance = [](const QColor &color) {
                const auto linear = [](double s) { return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4); };
                return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
            };
            for (const char *surface : {rail.bg, rail.selected}) {
                for (const char *ink : {rail.text, rail.muted}) {
                    const double bg = luminance(QColor(surface)), fg = luminance(QColor(ink));
                    QVERIFY((qMax(bg, fg) + 0.05) / (qMin(bg, fg) + 0.05) >= 4.5);
                }
            }
        };
        checkRail();
        toggle->click();
        QCOMPARE(ui::currentTheme(), ui::Theme::Dark);
        checkRail();
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        if (app->platformName() == QStringLiteral("windows"))
            QCOMPARE(app->styleHints()->colorScheme(), Qt::ColorScheme::Dark);
#endif
        QVERIFY(toggle->isChecked());
        QVERIFY(toggle->text().isEmpty() && !toggle->icon().isNull());
        QCOMPARE(toggle->toolTip(), QStringLiteral("切换到浅色模式"));
        QTRY_COMPARE(frames->item(0, PortPanel::FrameCheckColumn)->foreground().color(), QColor(ui::colors().success));
        QCOMPARE(app->palette().color(QPalette::Window), QColor(ui::colors().background));
        QVERIFY(app->palette().color(QPalette::Window) != lightBackground);
        QTRY_COMPARE(formattedColor(QStringLiteral("RX")), QColor(ui::colors().logSecondary));
        QTRY_COMPARE(formattedColor(QStringLiteral("TX")), QColor(ui::colors().logSecondary));
        QVERIFY(formattedColor(QStringLiteral("RX")) != lightRx);
        QVERIFY(formattedColor(QStringLiteral("TX")) != lightTx);
        QCOMPARE(log->toPlainText(), snapshot);
        QCOMPARE(log->textCursor().selectedText(), selectedText);
        QCOMPARE(send->text(), QStringLiteral("unfinished input"));
        QVERIFY(pause->isChecked());
        QVERIFY(panel->isOpen());
        QCOMPARE(list->currentRow(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(panel->rxBytes() > bytesBefore, 2000);
        QCOMPARE(log->toPlainText(), snapshot);

        add->click();
        auto *added = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(added && added != panel);
        auto *addedLog = added->findChild<QPlainTextEdit *>("receiveView");
        QVERIFY(addedLog && added->isOpen());
        QCOMPARE(ui::currentTheme(), ui::Theme::Dark);
        MainWindow anotherWindow;
        auto *anotherToggle = anotherWindow.findChild<QPushButton *>("themeToggleButton");
        QVERIFY(anotherToggle && anotherToggle->isChecked());

        // Toggle the original window twice and verify the existing document's
        // syntax formats follow both changes without altering the text.
        list->setCurrentRow(0);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(panel));
        toggle->click();
        QTRY_VERIFY(!anotherToggle->isChecked());
        QCOMPARE(ui::currentTheme(), ui::Theme::Light);
        QCOMPARE(settings.value(legacyKey).toString(), QStringLiteral("dark"));
        checkRail();
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        if (app->platformName() == QStringLiteral("windows"))
            QCOMPARE(app->styleHints()->colorScheme(), Qt::ColorScheme::Light);
#endif
        QTRY_COMPARE(formattedColor(QStringLiteral("RX")), QColor(ui::colors().logSecondary));
        QTRY_COMPARE(formattedColor(QStringLiteral("TX")), QColor(ui::colors().logSecondary));
        toggle->click();
        QTRY_VERIFY(anotherToggle->isChecked());
        QCOMPARE(ui::currentTheme(), ui::Theme::Dark);
        QTRY_COMPARE(formattedColor(QStringLiteral("RX")), QColor(ui::colors().logSecondary));
        QTRY_COMPARE(formattedColor(QStringLiteral("TX")), QColor(ui::colors().logSecondary));
        QCOMPARE(log->toPlainText(), snapshot);
        QCOMPARE(log->textCursor().selectedText(), selectedText);
        QCOMPARE(send->text(), QStringLiteral("unfinished input"));
        QVERIFY(pause->isChecked());
        pause->setChecked(false);
        QTRY_VERIFY_WITH_TIMEOUT(log->toPlainText() != snapshot, 2000);
        QVERIFY(panel->isOpen());
    }

    void toolbarMenusPaintLegibleCheckmarks() {
        const auto originalTheme = ui::currentTheme();
        const auto restore = qScopeGuard([&] { ui::applyTheme(*qApp, originalTheme); });
        MainWindow window;
        window.show();
        for (const auto theme : {ui::Theme::Light, ui::Theme::Dark}) {
            ui::applyTheme(*qApp, theme);
            for (const char *name : {"languageButton", "paletteButton"}) {
                auto *button = window.findChild<QPushButton *>(name);
                QVERIFY2(button && button->menu(), name);
                QMenu *menu = button->menu();
                const auto entries = menu->actions();
                QVERIFY(entries.size() >= 2);
                QAction *first = entries.first();
                QAction *other = entries.at(1);
                QVERIFY(first->isCheckable() && other->isCheckable());
                menu->popup(button->mapToGlobal(QPoint(0, button->height())));
                QTRY_VERIFY(menu->isVisible());
                for (QAction *active : {other, first}) {
                    menu->setActiveAction(active);
                    const QRect row = menu->actionGeometry(first);
                    first->setChecked(true);
                    const QImage checked = menu->grab(row).toImage();
                    other->setChecked(true);
                    QVERIFY(!first->isChecked());
                    const QImage blank = menu->grab(row).toImage();
                    QCOMPARE(checked.size(), blank.size());

                    // Compare the same row with the same hover state so only check ink remains.
                    const auto inkAt = [&](int x, int y) {
                        return qAbs(qGray(checked.pixel(x, y)) - qGray(blank.pixel(x, y))) > 55;
                    };
                    QRect ink;
                    for (int y = 0; y < checked.height(); ++y)
                        for (int x = 0; x < checked.width(); ++x)
                            if (inkAt(x, y)) ink |= QRect(x, y, 1, 1);
                    const qreal scale = checked.devicePixelRatio();
                    QVERIFY2(ink.width() >= qRound(9 * scale) && ink.height() >= qRound(6 * scale), name);
                    QVERIFY2(ink.width() <= 2.2 * ink.height(), name);
                    QVERIFY2(ink.right() < checked.width() / 2, name);
                    QVERIFY2(qAbs(ink.center().y() - checked.height() / 2) <= 3 * scale, name);
                    // The long stroke rises to the right; a solid square or radio dot fails this.
                    const int x = ink.right() - qRound(scale);
                    for (int y = ink.center().y() + 1; y <= ink.bottom(); ++y)
                        QVERIFY2(!inkAt(x, y), name);
                }
                menu->hide();
            }
        }
    }

    void paletteSelectionSurvivesThemeSwitch() {
        const auto previousAccent = ui::currentAccent();
        const auto previousTheme = ui::currentTheme();
        const auto restore = qScopeGuard([&] {
            ui::applyTheme(*qApp, previousTheme);
            ui::applyAccent(*qApp, previousAccent);
        });
        ui::applyTheme(*qApp, ui::Theme::Light);
        ui::applyAccent(*qApp, ui::Accent::Blue);
        const QColor blue(ui::colors().accent);
        MainWindow window;
        window.show();
        auto *palette = window.findChild<QPushButton *>("paletteButton");
        auto *mode = window.findChild<QPushButton *>("themeToggleButton");
        QVERIFY(palette && palette->menu() && mode);
        QMenu *menu = palette->menu();
        menu->popup(palette->mapToGlobal(QPoint(0, palette->height())));
        QTRY_VERIFY(menu->isVisible());
        QAction *teal = nullptr;
        for (auto *entry : menu->actions())
            if (entry->data().isValid() && entry->data().toInt() == static_cast<int>(ui::Accent::Teal)) teal = entry;
        QVERIFY(teal && teal->isCheckable());
        menu->setActiveAction(teal);
        QTest::keyClick(menu, Qt::Key_Return);
        QTRY_COMPARE(ui::currentAccent(), ui::Accent::Teal);
        QVERIFY(QColor(ui::colors().accent) != blue);
        mode->click();
        QCOMPARE(ui::currentTheme(), ui::Theme::Dark);
        QCOMPARE(ui::currentAccent(), ui::Accent::Teal);
    }

    void switchingLanguagePreservesActiveChannelState() {
        QCOMPARE(ms::uiLanguage(), ms::UiLanguage::Chinese);
        const QString port = QStringLiteral("COM76543");
        const auto oldAlias = ui::portAliases().aliasFor(port);
        const auto restore = qScopeGuard([&] {
            ui::portAliases().setAlias(port, oldAlias);
            ms::setUiLanguage(ms::UiLanguage::Chinese);
        });
        MainWindow window;
        window.show();
        auto *language = window.findChild<QPushButton *>("languageButton");
        auto *add = window.findChild<QPushButton *>("primary");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        QVERIFY(language && language->menu() && add && stack);
        QCOMPARE(language->text(), QStringLiteral("中文"));
        const auto chooseLanguage = [language](const QString &caption) {
            auto *menu = language->menu();
            menu->popup(language->mapToGlobal(QPoint(0, language->height())));
            for (auto *entry : menu->actions()) {
                if (entry->text() != caption) continue;
                menu->setActiveAction(entry);
                QTest::keyClick(menu, Qt::Key_Return);
                return true;
            }
            menu->hide();
            return false;
        };

        add->click();
        auto *panel = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(panel);
        auto *portBox = panel->findChild<QComboBox *>("portSelector");
        auto *alias = panel->findChild<QLineEdit *>("portAliasInput");
        auto *send = panel->findChild<QLineEdit *>("sendInput");
        auto *interval = panel->findChild<QSpinBox *>("sendInterval");
        auto *tabs = panel->findChild<QTabWidget *>("sessionTabs");
        auto *counter = panel->findChild<QLabel *>("counters");
        auto *log = panel->findChild<QPlainTextEdit *>("receiveView");
        auto *channel = panel->findChild<ms::SerialChannel *>();
        QVERIFY(portBox && alias && send && interval && tabs && counter && log && channel);
        // These strings happen to be UI captions, but they belong to the user and device.
        const QString userText = QStringLiteral("发送");
        portBox->setEditText(port);
        alias->setText(userText);
        QVERIFY(QMetaObject::invokeMethod(alias, "editingFinished", Qt::DirectConnection));
        QCOMPARE(panel->portAlias(), userText);
        send->setText(userText);
        interval->setValue(723);
        ms::ReceiveBatch batch;
        batch.raw = userText.toUtf8() + '\n';
        batch.rxBytes = static_cast<quint64>(batch.raw.size());
        batch.frameCount = 17;
        channel->received(batch);
        const auto snapshot = log->toPlainText();
        QVERIFY(snapshot.contains(userText));
        tabs->setCurrentIndex(1);

        QVERIFY(chooseLanguage(QStringLiteral("English")));
        QTRY_COMPARE(ms::uiLanguage(), ms::UiLanguage::English);
        QTRY_COMPARE(language->text(), QStringLiteral("English"));
        auto *options = window.findChild<QPushButton *>("markMenuButton");
        QVERIFY(options && options->menu());
        QCOMPARE(options->accessibleName(), QStringLiteral("Marker options"));
        const auto markerActions = options->menu()->actions();
        QCOMPARE(markerActions.size(), 2);
        QCOMPARE(markerActions[0]->text(), QStringLiteral("Quick mark"));
        QCOMPARE(markerActions[1]->text(), QStringLiteral("Mark logs with a note…"));
        QTRY_COMPARE(tabs->tabText(0), QStringLiteral("Monitor"));
        QVERIFY(counter->text().contains(QStringLiteral("Frames 17")));
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(panel));
        QCOMPARE(tabs->currentIndex(), 1);
        QCOMPARE(panel->rxBytes(), batch.rxBytes);
        QCOMPARE(interval->value(), 723);
        QCOMPARE(portBox->currentText(), port);
        QCOMPARE(alias->text(), userText);
        QCOMPARE(panel->portAlias(), userText);
        QCOMPARE(send->text(), userText);
        QCOMPARE(log->toPlainText(), snapshot);

        add->click();
        auto *newPanel = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(newPanel && newPanel != panel);
        auto *newTabs = newPanel->findChild<QTabWidget *>("sessionTabs");
        QVERIFY(newTabs);
        QCOMPARE(newTabs->tabText(0), QStringLiteral("Monitor"));
        QVERIFY(chooseLanguage(QStringLiteral("中文")));
        QTRY_COMPARE(tabs->tabText(0), QStringLiteral("接收监视"));
        QCOMPARE(options->accessibleName(), QStringLiteral("打标签选项"));
        QCOMPARE(markerActions[0]->text(), QStringLiteral("快速打标签"));
        QCOMPARE(markerActions[1]->text(), QStringLiteral("带备注打标签…"));
        QCOMPARE(newTabs->tabText(0), QStringLiteral("接收监视"));
        QVERIFY(counter->text().contains(QStringLiteral("帧 17")));
        QCOMPARE(send->text(), userText);
        QCOMPARE(log->toPlainText(), snapshot);
    }

    void filteredLogRemainsIncrementalAndSavesVisibleRecords() {
        QPlainTextEdit view;
        view.resize(420, 200);
        view.setLineWrapMode(QPlainTextEdit::WidgetWidth);
        view.setMaximumBlockCount(ui::TextLogStream::MaxDisplayBlocks);
        view.show();
        ui::LogFilter filter(&view);
        view.setPlainText(QStringLiteral("noise\nfirst TaR"));
        filter.setText(QStringLiteral("TARGET"));
        QVERIFY(view.document()->begin().isVisible());
        QVERIFY(view.document()->lastBlock().isVisible());
        filter.setOnlyMatches(true);
        QVERIFY(!view.document()->begin().isVisible());
        QVERIFY(!view.document()->lastBlock().isVisible());
        QTextCursor cursor(view.document());
        cursor.movePosition(QTextCursor::End);
        cursor.insertText(QStringLiteral("get\nother\ntarget second"));
        auto visibleLines = [&] {
            QStringList result;
            for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next())
                if (block.isVisible()) result.append(block.text());
            return result;
        };
        QCOMPARE(visibleLines(), QStringList({QStringLiteral("first TaRget"), QStringLiteral("target second")}));
        const QString fullText = view.toPlainText();
        QVERIFY(fullText.contains(QStringLiteral("noise")) && fullText.contains(QStringLiteral("other")));

        QTemporaryDir output;
        QVERIFY(output.isValid());
        QPushButton save;
        ui::LogSaveResult result;
        connect(&save, &QPushButton::clicked, &view, [&] {
            result = ui::saveVisibleLog(&view, &view, QStringLiteral("filter-test"));
        });
        const QString path = output.filePath(QStringLiteral("filtered.log"));
        QVERIFY(driveSaveDialog(&save, path, true));
        QCOMPARE(result.status, ui::LogSaveStatus::Saved);
        QFile exported(path);
        QVERIFY(exported.open(QIODevice::ReadOnly));
        QCOMPARE(exported.readAll(), QByteArray("first TaRget\ntarget second\n"));
        QCOMPARE(view.toPlainText(), fullText);

        filter.setText(QString());
        for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next())
            QVERIFY(block.isVisible());
        QCOMPARE(view.toPlainText(), fullText);
        filter.setText(QStringLiteral("target"));
        view.clear();
        QVERIFY(view.toPlainText().isEmpty());
        QString batch;
        for (int i = 0; i < ui::TextLogStream::MaxDisplayBlocks + 20; ++i)
            batch += (i % 150 == 0 ? QStringLiteral("target ") : QStringLiteral("noise ")) + QString::number(i) + QLatin1Char('\n');
        QTextCursor end(view.document());
        end.movePosition(QTextCursor::End);
        end.insertText(batch);
        QCOMPARE(view.document()->blockCount(), ui::TextLogStream::MaxDisplayBlocks);
        int visibleCount = 0;
        for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next()) {
            const bool expected = block.text().contains(QStringLiteral("target"), Qt::CaseInsensitive);
            QCOMPARE(block.isVisible(), expected);
            if (expected) ++visibleCount;
        }
        QVERIFY(visibleCount > 0);
        QCOMPARE(filter.matchCount(), visibleCount);
        QCOMPARE(filter.matchingLineCount(), visibleCount);
        // Repeated front eviction must keep the navigation index aligned with
        // the rolling document, even when one line contains several matches.
        for (int batchNo = 0; batchNo < 10; ++batchNo) {
            QString extra;
            for (int row = 0; row < 37; ++row)
                extra += (row == batchNo) ? QStringLiteral("target target\n") : QStringLiteral("other\n");
            end.movePosition(QTextCursor::End);
            end.insertText(extra);
            const QString buffer = view.toPlainText();
            QCOMPARE(filter.matchCount(), int(buffer.count(QStringLiteral("target"), Qt::CaseInsensitive)));
        }
        // A wrapped record is one block, and remaining at the bottom while new
        // matching content arrives should not require horizontal scrolling.
        view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum());
        QTextCursor tail(view.document());
        tail.movePosition(QTextCursor::End);
        tail.insertText(QStringLiteral("target ") + QString(350, QLatin1Char('x')));
        QCoreApplication::processEvents();
        QVERIFY(view.document()->lastBlock().isVisible());
        QCOMPARE(view.horizontalScrollBar()->maximum(), 0);
        QTRY_COMPARE(view.verticalScrollBar()->value(), view.verticalScrollBar()->maximum());
        filter.setText(QString());
        for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next())
            QVERIFY(block.isVisible());
    }

    void searchLiteralAndOnlyMatchingOrTerms() {
        QPlainTextEdit view;
        view.resize(700, 350);
        view.setPlainText(QStringLiteral("context\nliteral a,b|c\nalpha beta matched\nalpha and beta apart\nERROR code\n错误 report\ntime out done\nsafe"));
        view.show();
        ui::LogFilter filter(&view);

        // Ordinary find treats separators as literal characters, not OR.
        filter.setText(QStringLiteral("a,b|c"));
        QTRY_COMPARE(filter.matchCount(), 1);
        QCOMPARE(filter.matchingLineCount(), 1);
        for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next())
            QVERIFY(block.isVisible());
        QTRY_VERIFY(!view.extraSelections().isEmpty());
        bool highlightedLiteral = false;
        for (const auto &selection : view.extraSelections())
            highlightedLiteral |= selection.cursor.selectedText() == QStringLiteral("a,b|c");
        QVERIFY(highlightedLiteral);

        const QString expression = QStringLiteral("alpha beta,error，错误|time out");
        filter.setText(expression);
        QTRY_COMPARE(filter.matchCount(), 0);
        QCOMPARE(filter.currentMatch(), 0);
        for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next())
            QVERIFY(block.isVisible());

        // Only-matches splits on ASCII/Chinese comma and pipe; spaces inside
        // each phrase are retained rather than treated as separators.
        filter.setOnlyMatches(true);
        QTRY_COMPARE(filter.matchingLineCount(), 4);
        QStringList visible;
        for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next())
            if (block.isVisible()) visible.append(block.text());
        QCOMPARE(visible, QStringList({QStringLiteral("alpha beta matched"), QStringLiteral("ERROR code"),
                                      QStringLiteral("错误 report"), QStringLiteral("time out done")}));
        filter.setOnlyMatches(false);
        QTRY_COMPARE(filter.matchCount(), 0);
        for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next())
            QVERIFY(block.isVisible());
    }

    void findControlsStreamNavigationAndChannelIsolation() {
        MainWindow window;
        window.resize(1200, 760);
        window.show();
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        QPushButton *add = nullptr;
        for (auto *button : window.findChildren<QPushButton *>())
            if (button->text().contains(QStringLiteral("添加通道"))) add = button;
        QVERIFY(list && stack && add);
        add->click();
        auto *first = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(first);
        add->click();
        auto *second = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(second && second != first);
        QCOMPARE(list->count(), 2);

        auto *firstView = first->findChild<QPlainTextEdit *>("receiveView");
        auto *secondView = second->findChild<QPlainTextEdit *>("receiveView");
        auto *firstChannel = first->findChild<ms::SerialChannel *>();
        auto *secondChannel = second->findChild<ms::SerialChannel *>();
        auto *firstDisplay = first->findChild<QComboBox *>("displayFormat");
        auto *secondDisplay = second->findChild<QComboBox *>("displayFormat");
        auto *tabs = first->findChild<QTabWidget *>("sessionTabs");
        auto *bar = first->findChild<QWidget *>("logSearchBar");
        auto *input = first->findChild<QLineEdit *>("logFilterInput");
        auto *secondInput = second->findChild<QLineEdit *>("logFilterInput");
        auto *previous = first->findChild<QPushButton *>("findPreviousButton");
        auto *next = first->findChild<QPushButton *>("findNextButton");
        auto *count = first->findChild<QLabel *>("logFindCount");
        auto *only = first->findChild<QCheckBox *>("onlyMatchesCheck");
        auto *secondOnly = second->findChild<QCheckBox *>("onlyMatchesCheck");
        auto *clear = first->findChild<QPushButton *>("clearView");
        auto *save = first->findChild<QPushButton *>("saveLogButton");
        QVERIFY(firstView && secondView && firstChannel && secondChannel && firstDisplay && secondDisplay);
        QVERIFY(tabs && bar && input && secondInput && previous && next && count && only && secondOnly && clear && save);
        auto *filter = firstView->findChild<ui::LogFilter *>();
        auto *secondFilter = secondView->findChild<ui::LogFilter *>();
        QVERIFY(filter && secondFilter);
        firstDisplay->setCurrentIndex(1);
        secondDisplay->setCurrentIndex(1);
        quint64 firstBytes = 0, secondBytes = 0;
        auto feed = [](ms::SerialChannel *channel, quint64 &total, const QByteArray &raw) {
            ms::ReceiveBatch batch;
            batch.raw = raw;
            total += quint64(raw.size());
            batch.rxBytes = total;
            channel->received(batch);
        };
        feed(firstChannel, firstBytes, "alpha error\ncontext line\nerror again\n");
        feed(secondChannel, secondBytes, "second channel separate\n");
        list->setCurrentRow(0);
        QCoreApplication::processEvents();
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(first));
        QVERIFY(!only->isChecked());

        // Ctrl+F in the protocol page returns to the monitor and focuses find.
        tabs->setCurrentIndex(1);
        tabs->tabBar()->setFocus();
        QTest::keyClick(tabs->tabBar(), Qt::Key_F, Qt::ControlModifier);
        QTRY_COMPARE(tabs->currentIndex(), 0);
        QTRY_VERIFY(bar->isVisible() && input->hasFocus());
        input->setText(QStringLiteral("error"));
        QTRY_COMPARE(filter->matchCount(), 2);
        QCOMPARE(filter->currentMatch(), 1);
        for (QTextBlock block = firstView->document()->begin(); block.isValid(); block = block.next())
            QVERIFY(block.isVisible());
        QVERIFY(firstView->toPlainText().contains(QStringLiteral("context line")));
        QTRY_VERIFY(!firstView->extraSelections().isEmpty());
        QTemporaryDir output;
        QVERIFY(output.isValid());
        const QString fullPath = output.filePath(QStringLiteral("full.log"));
        QVERIFY(driveSaveDialog(save, fullPath, true));
        QFile fullFile(fullPath);
        QVERIFY(fullFile.open(QIODevice::ReadOnly));
        const QString savedFull = QString::fromUtf8(fullFile.readAll());
        QVERIFY(savedFull.contains(QStringLiteral("alpha error")));
        QVERIFY(savedFull.contains(QStringLiteral("context line")));
        QVERIFY(savedFull.contains(QStringLiteral("error again")));

        // Typing does not move the view; the first step selects the first match.
        QVERIFY(!firstView->textCursor().hasSelection());
        next->click();
        QTRY_COMPARE(filter->currentMatch(), 1);
        QCOMPARE(firstView->textCursor().selectedText(), QStringLiteral("error"));
        next->click();
        QTRY_COMPARE(filter->currentMatch(), 2);
        QCOMPARE(firstView->textCursor().selectedText(), QStringLiteral("error"));
        next->click();
        QTRY_COMPARE(filter->currentMatch(), 1); // Wrap to first.
        previous->click();
        QTRY_COMPARE(filter->currentMatch(), 2); // Wrap back to last.
        window.activateWindow();
        input->setFocus();
        QTRY_VERIFY(input->hasFocus());
        QTest::keyClick(input, Qt::Key_Return);
        QTRY_COMPARE(filter->currentMatch(), 1);
        QTest::keyClick(input, Qt::Key_Return, Qt::ShiftModifier);
        QTRY_COMPARE(filter->currentMatch(), 2);
        QTest::keyClick(input, Qt::Key_F3);
        QTRY_COMPARE(filter->currentMatch(), 1);
        QTest::keyClick(input, Qt::Key_F3, Qt::ShiftModifier);
        QTRY_COMPARE(filter->currentMatch(), 2);
        feed(firstChannel, firstBytes, "stream er");
        QTRY_COMPARE(filter->matchCount(), 2);
        feed(firstChannel, firstBytes, "ror arrives\n");
        QTRY_COMPARE(filter->matchCount(), 3);
        QVERIFY(firstView->toPlainText().contains(QStringLiteral("stream error arrives")));

        list->setCurrentRow(1);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(second));
        QVERIFY(secondInput->text().isEmpty());
        secondInput->setText(QStringLiteral("separate"));
        QTRY_COMPARE(secondFilter->matchCount(), 1);
        list->setCurrentRow(0);
        QCOMPARE(input->text(), QStringLiteral("error"));
        QTRY_COMPARE(filter->matchCount(), 3);
        QCOMPARE(secondInput->text(), QStringLiteral("separate"));

        clear->click();
        feed(firstChannel, firstBytes, QStringLiteral("alpha beta matched\nalpha and beta apart\nERROR code\n错误 report\ntime out done\nsafe\n").toUtf8());
        const QString expression = QStringLiteral("alpha beta,error，错误|time out");
        input->setText(expression);
        QTRY_COMPARE(filter->matchCount(), 0); // Literal search in normal mode.
        QTRY_VERIFY(count->text().contains(QStringLiteral("无匹配")));
        QCOMPARE(count->property("severity").toString(), QStringLiteral("error"));
        QVERIFY(!next->isEnabled() && !previous->isEnabled());
        only->setChecked(true);
        QTRY_COMPARE(filter->matchingLineCount(), 4);
        QVERIFY(next->isEnabled() && previous->isEnabled());
        const QString fullText = firstView->toPlainText();
        QVERIFY(fullText.contains(QStringLiteral("alpha and beta apart")));
        QVERIFY(!secondOnly->isChecked());

        const QString path = output.filePath(QStringLiteral("matches.log"));
        QVERIFY(driveSaveDialog(save, path, true));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString saved = QString::fromUtf8(file.readAll());
        QVERIFY(saved.contains(QStringLiteral("alpha beta matched")));
        QVERIFY(saved.contains(QStringLiteral("ERROR code")));
        QVERIFY(saved.contains(QStringLiteral("错误 report")));
        QVERIFY(saved.contains(QStringLiteral("time out done")));
        QVERIFY(!saved.contains(QStringLiteral("alpha and beta apart")));
        QVERIFY(!saved.contains(QStringLiteral("safe")));
        QCOMPARE(firstView->toPlainText(), fullText);

        window.activateWindow();
        input->setFocus();
        QTRY_VERIFY(input->hasFocus());
        QTest::keyClick(input, Qt::Key_Escape);
        QTRY_VERIFY(!bar->isVisible());
        QVERIFY(input->text().isEmpty());
        for (QTextBlock block = firstView->document()->begin(); block.isValid(); block = block.next())
            QVERIFY(block.isVisible());
        QCOMPARE(secondInput->text(), QStringLiteral("separate"));
    }

    void buttonMouseStatesAndToggles_data() {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }

    void buttonMouseStatesAndToggles() {
        QFETCH(bool, dark);
        auto *app = qobject_cast<QApplication *>(QCoreApplication::instance());
        QVERIFY(app);
        const auto restore = qScopeGuard([app, current = ui::currentTheme()] { ui::applyTheme(*app, current); });
        const auto theme = dark ? ui::Theme::Dark : ui::Theme::Light;
        ui::applyTheme(*app, theme);
        MainWindow window;
        window.resize(1080, 680);
        window.show();
        window.activateWindow();
        auto *refresh = window.findChild<QPushButton *>("refreshPortsButton");
        auto *add = window.findChild<QPushButton *>("primary");
        auto *disabled = window.findChild<QPushButton *>("disconnectAllButton");
        auto *remove = window.findChild<QPushButton *>("removeChannelButton");
        auto *themeToggle = window.findChild<QPushButton *>("themeToggleButton");
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        QVERIFY(refresh && add && disabled && remove && themeToggle && list && stack);
        QVERIFY(!remove->isEnabled());
        const QImage disabledRemove = remove->grab().toImage();
        QVERIFY(!disabled->isEnabled());
        QSignalSpy disabledClicks(disabled, &QPushButton::clicked);
        QTest::mouseClick(disabled, Qt::LeftButton);
        QCOMPARE(disabledClicks.size(), 0);
        QVERIFY(!disabled->isDown());

        // A visible focus cue and a distinct, momentary pressed appearance
        // must survive a complete real mouse interaction in either theme.
        themeToggle->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(themeToggle->hasFocus());
        QTest::mouseMove(refresh, refresh->rect().center());
        QCoreApplication::processEvents();
        const QImage unfocused = refresh->grab().toImage();
        refresh->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(refresh->hasFocus());
        QCoreApplication::processEvents();
        const QImage focused = refresh->grab().toImage();
        QVERIFY2(focused != unfocused, "A focused button needs a visible focus cue");
        QSignalSpy pressed(refresh, &QPushButton::pressed);
        QSignalSpy released(refresh, &QPushButton::released);
        QSignalSpy clicked(refresh, &QPushButton::clicked);
        QTest::mousePress(refresh, Qt::LeftButton, Qt::NoModifier, refresh->rect().center());
        QVERIFY(refresh->isDown());
        QCOMPARE(pressed.size(), 1);
        QCOMPARE(clicked.size(), 0);
        const QImage pressedImage = refresh->grab().toImage();
        QVERIFY2(pressedImage != focused && pressedImage != unfocused, "Pressed state must differ from the focused hover state");
        if (ui::motionEnabled()) {
            auto *feedback = refresh->findChild<QWidget *>("pressFeedback");
            QVERIFY(feedback && feedback->isVisible());
            QVERIFY(feedback->testAttribute(Qt::WA_TransparentForMouseEvents));
        }
        QTest::mouseRelease(refresh, Qt::LeftButton, Qt::NoModifier, refresh->rect().center());
        QVERIFY(!refresh->isDown());
        QCOMPARE(released.size(), 1);
        QCOMPARE(clicked.size(), 1);
        QCoreApplication::processEvents();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->grab().toImage() == unfocused, 600);

        // Real checkable controls remain down only during the press, then
        // preserve their chosen checked state and update the associated UI.
        const bool initialTheme = themeToggle->isChecked();
        QSignalSpy themeToggled(themeToggle, &QPushButton::toggled);
        QTest::mousePress(themeToggle, Qt::LeftButton, Qt::NoModifier, themeToggle->rect().center());
        QVERIFY(themeToggle->isDown());
        QCOMPARE(themeToggle->isChecked(), initialTheme);
        QTest::mouseRelease(themeToggle, Qt::LeftButton, Qt::NoModifier, themeToggle->rect().center());
        QVERIFY(!themeToggle->isDown());
        QCOMPARE(themeToggle->isChecked(), !initialTheme);
        QCOMPARE(themeToggled.size(), 1);
        QCOMPARE(ui::currentTheme(), initialTheme ? ui::Theme::Light : ui::Theme::Dark);
        QTest::mouseClick(themeToggle, Qt::LeftButton);
        QVERIFY(!themeToggle->isDown());
        QCOMPARE(themeToggle->isChecked(), initialTheme);
        QCOMPARE(themeToggled.size(), 2);

        const int initialChannels = list->count();
        QTest::mousePress(add, Qt::LeftButton, Qt::NoModifier, add->rect().center());
        QVERIFY(add->isDown());
        QCOMPARE(list->count(), initialChannels);
        QTest::mouseRelease(add, Qt::LeftButton, Qt::NoModifier, add->rect().center());
        QVERIFY(!add->isDown());
        QCOMPARE(list->count(), initialChannels + 1);
        QVERIFY(remove->isEnabled());
        const QImage enabledRemove = remove->grab().toImage();
        QVERIFY(enabledRemove != disabledRemove);
        remove->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(remove->hasFocus());
        QVERIFY(remove->grab().toImage() != enabledRemove);
        auto *panel = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(panel && !panel->isOpen());
        auto *config = panel->findChild<QPushButton *>("toggleInspectorButton");
        auto *inspector = panel->findChild<QWidget *>("connectionInspector");
        QVERIFY(config && inspector);
        QVERIFY(!config->isChecked());
        QVERIFY(!inspector->isVisible());
        QTest::mousePress(config, Qt::LeftButton, Qt::NoModifier, config->rect().center());
        QVERIFY(config->isDown());
        QVERIFY(!config->isChecked());
        QTest::mouseRelease(config, Qt::LeftButton, Qt::NoModifier, config->rect().center());
        QVERIFY(!config->isDown());
        QVERIFY(config->isChecked());
        QVERIFY(inspector->isVisible());
        auto *reveal = inspector->findChild<QWidget *>("panelReveal");
        if (ui::motionEnabled()) QVERIFY(reveal && reveal->isVisible());
        QTest::mouseClick(config, Qt::LeftButton);
        QVERIFY(!config->isDown());
        QVERIFY(!config->isChecked());
        QVERIFY(!inspector->isVisible());
        if (reveal) QVERIFY(reveal->isHidden());
        QTest::mouseClick(config, Qt::LeftButton);
        QVERIFY(inspector->isVisible());
        if (reveal) {
            QCOMPARE(inspector->findChild<QWidget *>("panelReveal"), reveal);
            QTRY_VERIFY_WITH_TIMEOUT(reveal->isHidden(), 600);
        }
    }

    void flowControlChoicesPreserveSelection() {
        PortPanel panel(1);
        auto *flow = panel.findChild<QComboBox *>("flowControlSelector");
        QVERIFY(flow);
        QCOMPARE(flow->currentIndex(), 0);
        QVERIFY(flow->currentData(Qt::UserRole).isValid());
        QCOMPARE(flow->currentData(Qt::UserRole).toInt(), static_cast<int>(ms::FlowControl::None));
        QCOMPARE(flow->itemText(0), QStringLiteral("无"));
        QCOMPARE(flow->itemText(1), QStringLiteral("RTS/CTS"));
        QCOMPARE(flow->itemData(1, Qt::UserRole).toInt(), static_cast<int>(ms::FlowControl::RtsCts));
        QCOMPARE(flow->itemText(2), QStringLiteral("XON/XOFF"));
        QCOMPARE(flow->itemData(2, Qt::UserRole).toInt(), static_cast<int>(ms::FlowControl::XonXoff));
#ifdef Q_OS_WIN
        QCOMPARE(flow->count(), 4);
        QCOMPARE(flow->itemText(3), QStringLiteral("DTR/DSR"));
        QCOMPARE(flow->itemData(3, Qt::UserRole).toInt(), static_cast<int>(ms::FlowControl::DtrDsr));
        QVERIFY(!flow->itemData(3, Qt::ToolTipRole).toString().isEmpty());
#else
        QCOMPARE(flow->count(), 3);
        QCOMPARE(flow->findData(static_cast<int>(ms::FlowControl::DtrDsr)), -1);
#endif
        // Refresh only enumerates port metadata; it must preserve this setting
        // without opening a serial device.
        for (int row = 0; row < flow->count(); ++row) {
            flow->setCurrentIndex(row);
            const QVariant selected = flow->currentData(Qt::UserRole);
            QVERIFY(selected.isValid());
            panel.refreshPorts();
            QCOMPARE(flow->currentIndex(), row);
            QCOMPARE(flow->currentData(Qt::UserRole), selected);
        }
    }

    void layoutAtWindowSizes_data() {
        QTest::addColumn<QSize>("windowSize");
        QTest::newRow("minimum workspace") << QSize(1080, 680);
        QTest::newRow("standard workspace") << QSize(1360, 820);
    }

    void layoutAtWindowSizes() {
        QFETCH(QSize, windowSize);
        MainWindow window;
        window.resize(windowSize);
        window.show();
        QTest::qWait(50);
        QCOMPARE(window.size(), windowSize);
        auto *list = window.findChild<QListWidget *>("channelList");
        QVERIFY(list);
        QPushButton *add = nullptr;
        for (auto *button : window.findChildren<QPushButton *>())
            if (button->text().contains(QStringLiteral("添加通道"))) add = button;
        QVERIFY(add);
        add->click();
        list->setCurrentRow(0);
        auto *panel = window.findChild<PortPanel *>();
        QVERIFY(panel);
        auto *tabs = panel->findChild<QTabWidget *>("sessionTabs");
        auto *inspector = panel->findChild<QTabWidget *>("inspectorTabs");
        auto *title = panel->findChild<QLabel *>("sessionTitle");
        auto *badge = panel->findChild<QLabel *>("connectionBadge");
        auto *receive = panel->findChild<QPlainTextEdit *>("receiveView");
        auto *toggleInspector = panel->findChild<QPushButton *>("toggleInspectorButton");
        auto *inspectorFrame = panel->findChild<QWidget *>("connectionInspector");
        auto *wrap = panel->findChild<QAbstractButton *>("wrapDisplay");
        auto *frames = panel->findChild<QTableWidget *>("frames");
        auto *fields = panel->findChild<QTableWidget *>("fields");
        QVERIFY(tabs && inspector && title && badge && receive && frames && fields && toggleInspector && inspectorFrame && wrap);
        QVERIFY(tabs->count() >= 2);
        QVERIFY(inspector->count() >= 2);
        auto inside = [&window](QWidget *widget) {
            if (!widget->isVisible() || widget->size().isEmpty()) return false;
            const QRect area(widget->mapTo(&window, QPoint(0, 0)), widget->size());
            return window.rect().contains(area) && widget->parentWidget()
                && widget->parentWidget()->rect().contains(widget->geometry());
        };
        tabs->setCurrentIndex(0);
        inspector->setCurrentIndex(0);
        QCoreApplication::processEvents();
        QVERIFY(!inspectorFrame->isVisible());
        QVERIFY(inside(receive));
        QVERIFY2(receive->width() * 10 >= panel->width() * 7, "Default log area should occupy at least 70% of panel width");
        QVERIFY2(receive->height() * 10 >= panel->height() * 4, "Default log area should occupy at least 40% of panel height");
        QVERIFY(wrap->isChecked());
        QCOMPARE(receive->lineWrapMode(), QPlainTextEdit::WidgetWidth);
        wrap->click();
        QCOMPARE(receive->lineWrapMode(), QPlainTextEdit::NoWrap);
        wrap->click();
        QCOMPARE(receive->lineWrapMode(), QPlainTextEdit::WidgetWidth);
        auto *toolbar = panel->findChild<QWidget *>("terminalToolbar");
        auto *textLogTool = panel->findChild<QPushButton *>("textLogButton");
        auto *recordTool = panel->findChild<QPushButton *>("recordButton");
        QVERIFY(toolbar && textLogTool && recordTool);
        QCOMPARE(textLogTool->text(), QStringLiteral("持续日志"));
        const int fullToolbarWidth = toolbar->layout()->minimumSize().width();
        toggleInspector->click();
        QCoreApplication::processEvents();
        QVERIFY(inspectorFrame->isVisible());
        QVERIFY(inside(list));
        QVERIFY(inside(title));
        QVERIFY(inside(badge));
        QVERIFY(inside(tabs));
        QVERIFY(inside(inspector));
        QVERIFY(inside(receive));
        QVERIFY(receive->width() >= 200 && receive->height() >= 100);
        // The toolbar, including the text log toggle, still fits beside the open settings.
        QCOMPARE(window.size(), windowSize);
        for (const char *name : {"recordButton", "textLogButton", "saveLogButton", "clearView", "channelFullscreenButton"}) {
            auto *tool = panel->findChild<QPushButton *>(name);
            QVERIFY2(tool && inside(tool), name);
            QVERIFY2(tool->width() >= tool->minimumSizeHint().width(), name);
            QVERIFY2(!tool->toolTip().isEmpty() && !tool->icon().isNull(), name);
        }
        // The pane width depends on the rail and whether the inspector docks or overlays.
        const bool labelsFit = toolbar->width() >= fullToolbarWidth;
        QCOMPARE(textLogTool->text(), labelsFit ? QStringLiteral("持续日志") : QString());
        QCOMPARE(recordTool->text(), labelsFit ? QStringLiteral("录制") : QString());
        QVERIFY(!badge->text().isEmpty());
        QVERIFY(badge->fontMetrics().horizontalAdvance(badge->text()) <= badge->contentsRect().width());
        tabs->setCurrentIndex(1);
        inspector->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QCOMPARE(tabs->currentIndex(), 1);
        QCOMPARE(inspector->currentIndex(), 1);
        QVERIFY(inside(frames));
        QVERIFY(addFirstManualField(*panel));
        QVERIFY(inside(fields));
        tabs->setCurrentIndex(0);
        inspector->setCurrentIndex(0);
        QCoreApplication::processEvents();
        QVERIFY(inside(receive));
        toggleInspector->click();
        QCoreApplication::processEvents();
        QVERIFY(!inspectorFrame->isVisible());
        // With the settings closed there is room for the labels again.
        QTRY_COMPARE(textLogTool->text(), QStringLiteral("持续日志"));
        QCOMPARE(recordTool->text(), QStringLiteral("录制"));
    }

    void wideMonitorToolsFitBesideTabs() {
        MainWindow window(true);
        window.resize(1280, 760);
        window.show();
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        QVERIFY(stack && stack->currentWidget());
        auto *panel = stack->currentWidget();
        auto *tabs = panel->findChild<QTabWidget *>("sessionTabs");
        auto *toolbar = panel->findChild<QWidget *>("terminalToolbar");
        auto *format = panel->findChild<QComboBox *>("displayFormat");
        auto *save = panel->findChild<QPushButton *>("saveLogButton");
        QVERIFY(tabs && toolbar && format && save);
        QTRY_COMPARE(tabs->cornerWidget(), toolbar);
        for (QWidget *control : {static_cast<QWidget *>(format), static_cast<QWidget *>(save)}) {
            QVERIFY2(control->height() >= control->minimumSizeHint().height(), qPrintable(control->objectName()));
            const QRect inToolbar(control->mapTo(toolbar, QPoint()), control->size());
            QVERIFY2(toolbar->rect().contains(inToolbar), qPrintable(control->objectName()));
            for (int y : {0, control->height() - 1}) {
                auto *hit = window.childAt(control->mapTo(&window, QPoint(control->width() / 2, y)));
                QVERIFY2(hit == control || control->isAncestorOf(hit), qPrintable(control->objectName()));
            }
        }
    }

    void fullscreenBelongsToTheCurrentChannel() {
        MainWindow window(true);
        window.resize(1080, 680);
        window.show();
        window.activateWindow();
        window.setPreviewPage(QStringLiteral("monitor"));
        QCoreApplication::processEvents();
        auto *sidebar = window.findChild<QWidget *>("workspaceSidebar");
        auto *commandBar = window.findChild<QWidget *>("workspaceCommandBar");
        auto *split = window.findChild<QSplitter *>("workspaceSplit");
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        auto *add = window.findChild<QPushButton *>("primary");
        QVERIFY(sidebar && commandBar && split && list && stack && add);
        const int initialWidth = sidebar->width();
        split->setSizes({initialWidth + 24, split->width() - initialWidth - 24 - split->handleWidth()});
        const int chosenWidth = sidebar->width();
        QVERIFY(chosenWidth > initialWidth);
        QVERIFY(!window.findChild<QPushButton *>("logFocusButton"));
        list->setCurrentRow(1);
        auto *other = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(other);
        auto *otherFullscreen = other->findChild<QPushButton *>("channelFullscreenButton");
        QVERIFY(otherFullscreen);
        list->setCurrentRow(0);
        auto *panel = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(panel && panel != other);
        auto *fullscreen = panel->findChild<QPushButton *>("channelFullscreenButton");
        auto *receive = panel->findChild<QPlainTextEdit *>("receiveView");
        auto *tabs = panel->findChild<QTabWidget *>("sessionTabs");
        auto *inspector = panel->findChild<QWidget *>("connectionInspector");
        auto *composer = panel->findChild<QWidget *>("sendComposer");
        auto *toggle = panel->findChild<QPushButton *>("toggleInspectorButton");
        auto *sessionHeader = panel->findChild<QWidget *>("sessionHeader");
        auto *terminalMeta = panel->findChild<QWidget *>("terminalMeta");
        auto *notice = panel->findChild<QWidget *>("notice");
        QVERIFY(fullscreen && receive && tabs && inspector && composer && toggle && sessionHeader && terminalMeta && notice);
        QVERIFY(fullscreen->isVisible() && fullscreen->isEnabled());
        QVERIFY(!fullscreen->isChecked());
        QVERIFY(sidebar->isVisible());
        QVERIFY(!inspector->isVisible());
        QVERIFY(composer->isVisible());
        toggle->click();
        QCoreApplication::processEvents();
        QVERIFY(inspector->isVisible());
        const quint64 backgroundRx = other->rxBytes();
        QTest::mouseClick(fullscreen, Qt::LeftButton);
        QTRY_VERIFY(window.isFullScreen());
        QVERIFY(fullscreen->isVisible() && fullscreen->isChecked());
        QVERIFY(!otherFullscreen->isChecked());
        QVERIFY(!add->isVisible());
        QVERIFY(!sidebar->isVisible());
        QVERIFY(!commandBar->isVisible());
        QVERIFY(!inspector->isVisible());
        QVERIFY(!composer->isVisible());
        QVERIFY(!sessionHeader->isVisible());
        QVERIFY(!terminalMeta->isVisible());
        QVERIFY(!notice->isVisible());
        QVERIFY(!tabs->tabBar()->isVisible());
        QCOMPARE(tabs->currentIndex(), 0);
        QVERIFY(receive->isVisible());
        const QString before = receive->toPlainText();
        QTRY_VERIFY_WITH_TIMEOUT(receive->toPlainText() != before, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(other->rxBytes() > backgroundRx, 2000);
        QVERIFY(panel->isOpen());

        auto *context = panel->findChild<QLabel *>("focusContext");
        auto *repeat = panel->findChild<QCheckBox *>("repeatSend");
        auto *stopRepeat = panel->findChild<QPushButton *>("stopRepeatButton");
        auto *sendOptions = panel->findChild<QWidget *>("sendOptions");
        auto *toggleSendOptions = panel->findChild<QPushButton *>("toggleSendOptionsButton");
        auto *save = panel->findChild<QPushButton *>("saveLogButton");
        auto *pause = panel->findChild<QAbstractButton *>("pauseDisplay");
        QVERIFY(context && repeat && stopRepeat && sendOptions && toggleSendOptions && save && pause);
        QVERIFY(context->isVisible());
        QVERIFY(context->text().contains(QStringLiteral("DEMO1")));
        QVERIFY(!stopRepeat->isVisible());
        // Do not process events between starting and stopping: demo mode must
        // not reach the periodic send handler.
        repeat->setChecked(true);
        QVERIFY(repeat->isChecked());
        QVERIFY(stopRepeat->isVisible());
        QVERIFY(!sendOptions->isHidden());
        QVERIFY(toggleSendOptions->isChecked());
        toggleSendOptions->click();
        QVERIFY(toggleSendOptions->isChecked());
        QVERIFY(!sendOptions->isHidden());
        stopRepeat->click();
        QVERIFY(!repeat->isChecked());
        QVERIFY(!stopRepeat->isVisible());

        QTemporaryDir output;
        QVERIFY(output.isValid());
        pause->setChecked(true);
        const QString savedFile = output.filePath(QStringLiteral("fullscreen.log"));
        QVERIFY(driveSaveDialog(save, savedFile, true));
        QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("日志已保存")));
        QVERIFY(window.statusBar()->currentMessage().contains(savedFile));
        QFile saved(savedFile);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QVERIFY(!saved.readAll().isEmpty());
        pause->setChecked(false);

        QTest::mouseClick(fullscreen, Qt::LeftButton);
        QTRY_VERIFY(!window.isFullScreen());
        QVERIFY(!window.isMaximized());
        QVERIFY(!fullscreen->isChecked());
        QVERIFY(sidebar->isVisible());
        QVERIFY(commandBar->isVisible());
        // Restoring an oversized normal window can constrain it to the current screen.
        QTRY_COMPARE(sidebar->width(), qMin(chosenWidth, sidebar->maximumWidth()));
        window.resize(1080, 680);
        QTRY_COMPARE(sidebar->width(), chosenWidth);
        QVERIFY(add->isVisible());
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(panel));
        QCOMPARE(tabs->currentIndex(), 0);
        QVERIFY(inspector->isVisible());
        QVERIFY(composer->isVisible());
        QVERIFY(sessionHeader->isVisible());
        QVERIFY(notice->isVisible());
        QVERIFY(tabs->tabBar()->isVisible());

        // Enter from the protocol page using the shortcut, then restore that
        // exact page and the maximized window. Search gets first use of Esc.
        window.showMaximized();
        window.activateWindow();
        QTRY_VERIFY(window.isMaximized());
        tabs->setCurrentIndex(1);
        tabs->tabBar()->setFocus();
        QTRY_VERIFY(tabs->tabBar()->hasFocus());
        QTest::keyClick(tabs->tabBar(), Qt::Key_F11);
        QTRY_VERIFY(window.isFullScreen());
        QCOMPARE(tabs->currentIndex(), 0);
        auto *find = panel->findChild<QPushButton *>("logFindButton");
        auto *search = panel->findChild<QLineEdit *>("logFilterInput");
        QVERIFY(find && search);
        find->click();
        QTRY_VERIFY(search->isVisible());
        QTest::keyClick(search, Qt::Key_Escape);
        QTRY_VERIFY(!search->isVisible());
        QVERIFY(window.isFullScreen());
        receive->setFocus();
        QTest::keyClick(receive, Qt::Key_Escape);
        QTRY_VERIFY(!window.isFullScreen() && window.isMaximized());
        QCOMPARE(tabs->currentIndex(), 1);
        QVERIFY(inspector->isVisible());

        list->setCurrentRow(1);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(other));
        QVERIFY(otherFullscreen->isVisible() && !otherFullscreen->isChecked());
        QTest::mouseClick(otherFullscreen, Qt::LeftButton);
        QTRY_VERIFY(window.isFullScreen());
        QVERIFY(!fullscreen->isChecked());
        QVERIFY(otherFullscreen->isChecked());
        auto *backgroundChannel = panel->findChild<ms::SerialChannel *>();
        auto *banner = window.findChild<QLabel *>("channelAlertBanner");
        QVERIFY(backgroundChannel && banner);
        backgroundChannel->connectionLost(QStringLiteral("后台通道测试断开"));
        QTRY_VERIFY(!panel->alertText().isEmpty());
        QVERIFY(!banner->isVisible());
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(other));
        QTest::mouseClick(otherFullscreen, Qt::LeftButton);
        QTRY_VERIFY(!window.isFullScreen() && window.isMaximized());
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(other));
        QTRY_VERIFY(banner->isVisible() && banner->text().contains(panel->portName()));
    }

    void connectionBadgeStates() {
        PortPanel panel(1);
        panel.resize(800, 600);
        panel.show();
        auto *badge = panel.findChild<QLabel *>("connectionBadge");
        QVERIFY(badge);
        const QString disconnected = badge->text();
        QVERIFY(!disconnected.trimmed().isEmpty());
        QVERIFY(disconnected.contains(QStringLiteral("未连接")));
        QCOMPARE(badge->property("connected").toBool(), false);
        QVERIFY(badge->fontMetrics().horizontalAdvance(disconnected) <= badge->contentsRect().width());
        panel.startDemo(1);
        QTRY_VERIFY(panel.isOpen());
        QCoreApplication::processEvents();
        const QString connected = badge->text();
        QVERIFY(!connected.trimmed().isEmpty());
        QVERIFY(connected != disconnected);
        QVERIFY(connected.contains(QStringLiteral("已连接")) || connected.contains(QStringLiteral("模拟接收")));
        QCOMPARE(badge->property("connected").toBool(), true);
        QVERIFY(badge->fontMetrics().horizontalAdvance(connected) <= badge->contentsRect().width());
        panel.disconnectPort();
        QTRY_VERIFY(!panel.isOpen());
        QCOMPARE(badge->text(), disconnected);
        QCOMPARE(badge->property("connected").toBool(), false);
    }

    void unansweredSendAndManualDisconnectDoNotRaiseAlerts() {
        PortPanel panel(1);
        panel.startDemo(1);
        auto *demo = panel.findChild<QTimer *>("demoTimer");
        auto *channel = panel.findChild<ms::SerialChannel *>();
        QVERIFY(demo && channel && panel.isOpen());
        demo->setInterval(120000);
        QVERIFY(!panel.findChild<QPushButton *>("responseWatchToggle"));
        QVERIFY(!panel.findChild<QTimer *>("responseWatchTimer"));
        QSignalSpy notices(&panel, &PortPanel::noticeChanged);

        // Neither an idle port nor a completed TX should arm a reply timer.
        const auto activeTimers = [&panel] {
            QList<QTimer *> active;
            for (auto *timer : panel.findChildren<QTimer *>(QString(), Qt::FindDirectChildrenOnly))
                if (timer->isActive()) active.append(timer);
            return active;
        };
        const auto idleTimers = activeTimers();
        QVERIFY(idleTimers.contains(demo));
        emit channel->txBytesChanged(4);
        QCoreApplication::processEvents();
        QCOMPARE(panel.txBytes(), quint64(4));
        QCOMPARE(activeTimers(), idleTimers);
        QVERIFY(panel.alertText().isEmpty());

        panel.disconnectPort();
        QVERIFY(!panel.isOpen());
        QVERIFY(panel.alertText().isEmpty());
        for (const auto &notice : notices) QVERIFY(!notice.at(1).toBool());
    }

    void backgroundChannelFaultIsPersistentAndLocatable() {
        MainWindow window(true);
        window.show();
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        auto *banner = window.findChild<QLabel *>("channelAlertBanner");
        auto *locate = window.findChild<QPushButton *>("locateAlertButton");
        QVERIFY(list && stack && banner && locate);
        QCOMPARE(list->count(), 3);
        list->setCurrentRow(0);
        auto *first = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(first);
        list->setCurrentRow(1);
        auto *second = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(second && second != first);
        for (auto *panel : window.findChildren<PortPanel *>()) {
            auto *timer = panel->findChild<QTimer *>("demoTimer");
            QVERIFY(timer);
            timer->setInterval(120000);
        }
        auto *channel = first->findChild<ms::SerialChannel *>();
        auto *pause = first->findChild<QAbstractButton *>("pauseDisplay");
        auto *log = first->findChild<QPlainTextEdit *>("receiveView");
        auto *clearFirst = first->findChild<QPushButton *>("clearView");
        auto *clearSecond = second->findChild<QPushButton *>("clearView");
        QVERIFY(channel && pause && log && clearFirst && clearSecond);
        pause->setChecked(true);
        const QString reason = QStringLiteral("模拟设备断开");
        channel->openedChanged(false);
        channel->connectionLost(reason);
        QTRY_VERIFY(first->alertText().contains(reason));
        QTRY_VERIFY(banner->text().contains(reason));
        QCOMPARE(log->toPlainText().count(reason), 1);
        QVERIFY(second->alertText().isEmpty());
        QVERIFY(banner->text().contains(first->portName()));
        QCOMPARE(list->currentRow(), 1);
        QVERIFY(list->item(0)->data(Qt::AccessibleTextRole).toString().contains(reason));

        // Harmless notices on either channel must not replace the fault.
        clearSecond->click();
        clearFirst->click();
        QCoreApplication::processEvents();
        QVERIFY(first->alertText().contains(reason));
        QVERIFY(banner->text().contains(reason));
        QVERIFY(locate->isVisible());
        QVERIFY(locate->isEnabled());
        locate->click();
        QCOMPARE(list->currentRow(), 0);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(first));
        QVERIFY(banner->text().contains(reason));
    }

    void rapidChannelSwitchesKeepTheLastMonitorActive() {
        MainWindow window(true);
        window.show();
        auto *channels = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        QVERIFY(channels && stack);
        QCoreApplication::processEvents();
        const QColor accent(ui::railColors().accent);
        const QColor card(ui::railColors().selected);
        const auto markerHeightOnCurrentRow = [&] {
            const QRect row = channels->visualItemRect(channels->currentItem());
            // Grab the composited window: a transparent viewport on its own
            // need not contain the sidebar background behind its empty rows.
            const QImage frame = window.grab().toImage();
            const QPoint origin = channels->viewport()->mapTo(&window, QPoint(row.left() + 5, 0));
            const qreal scale = frame.devicePixelRatio();
            const int px = int((origin.x() + 0.5) * scale);
            int first = channels->viewport()->height(), last = -1;
            for (int y = 0; y < channels->viewport()->height(); ++y) {
                const int py = int((origin.y() + y + 0.5) * scale);
                const QColor pixel = frame.pixelColor(px, py);
                const qreal fraction = qreal(pixel.red() - card.red()) / (accent.red() - card.red());
                if (fraction < 0.45 || fraction > 1.02) continue;
                if (qAbs(pixel.green() - (card.green() + fraction * (accent.green() - card.green()))) > 5
                    || qAbs(pixel.blue() - (card.blue() + fraction * (accent.blue() - card.blue()))) > 5) continue;
                first = qMin(first, y);
                last = y;
            }
            if (last < first || qAbs((first + last) / 2 - row.center().y()) > 2) return 0;
            return last - first + 1;
        };

        const bool animate = ui::motionEnabled();
        auto *reveal = channels->findChild<QVariantAnimation *>("channelMarkerReveal");
        for (int row : {1, 2, 0, 2}) {
            channels->setCurrentRow(row);
            QCOMPARE(stack->currentIndex(), row + 1);
            const int initialHeight = markerHeightOnCurrentRow();
            QVERIFY2(initialHeight >= 15 && initialHeight <= 36, "The marker must appear at the new row immediately");
            if (animate) {
                QVERIFY(reveal);
                QCOMPARE(reveal->state(), QAbstractAnimation::Running);
                reveal->setCurrentTime(reveal->duration() / 2);
                const int middleHeight = markerHeightOnCurrentRow();
                QVERIFY2(middleHeight > initialHeight && middleHeight < 34, "Only the marker length should change");
            }
        }
        if (animate) QTRY_COMPARE_WITH_TIMEOUT(reveal->state(), QAbstractAnimation::Stopped, 600);
        QVERIFY(qAbs(markerHeightOnCurrentRow() - 34) <= 2);
        channels->setFixedHeight(channels->sizeHintForRow(0) * 2);
        QCoreApplication::processEvents();
        auto *scroll = channels->verticalScrollBar();
        QVERIFY(scroll->maximum() > 0);
        scroll->setValue(scroll->maximum() - 12);
        QVERIFY2(qAbs(markerHeightOnCurrentRow() - 34) <= 2, "The marker must stay attached to its card while scrolling");
        auto *panel = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(panel && panel->isOpen());
        QCOMPARE(panel->portName(), QStringLiteral("DEMO3"));
        const auto bytes = panel->rxBytes();
        QTRY_VERIFY_WITH_TIMEOUT(panel->rxBytes() > bytes, 1500);
    }

    void channelTrendSamplesReceivedBytesOnRefreshOnly() {
        MainWindow window(true);
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        auto *refresh = window.findChild<QTimer *>("channelRefreshTimer");
        QVERIFY(list && stack && refresh);
        refresh->stop();
        auto *panel = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(panel);
        auto *channel = panel->findChild<ms::SerialChannel *>();
        QVERIFY(channel);
        constexpr int trendRole = Qt::UserRole + 9;
        auto samples = [list] { return list->currentItem()->data(trendRole).value<QList<quint64>>(); };
        QVERIFY(QMetaObject::invokeMethod(refresh, "timeout", Qt::DirectConnection));
        const auto before = samples();
        ms::ReceiveBatch batch;
        batch.raw = QByteArray("serial");
        batch.rxBytes = panel->rxBytes() + batch.raw.size();
        channel->received(batch);
        panel->stateChanged();
        QCOMPARE(samples(), before);
        QVERIFY(QMetaObject::invokeMethod(refresh, "timeout", Qt::DirectConnection));
        if (ui::motionEnabled()) {
            QCOMPARE(samples().size(), 8);
            QCOMPARE(samples().last(), quint64(6));
            for (int i = 0; i < 8; ++i)
                QVERIFY(QMetaObject::invokeMethod(refresh, "timeout", Qt::DirectConnection));
            QCOMPARE(samples(), QList<quint64>(8, 0));
        } else {
            QVERIFY(samples().isEmpty());
        }
    }

    // The .qrc is compiled outside the static UI library; it must still reach every executable.
    void resourcesAreLinkedIntoTheUiLibraryUsers() {
        QVERIFY(QFile::exists(QStringLiteral(":/controls/check.png")));
        QVERIFY(QFile::exists(QStringLiteral(":/branding/app-32.png")));
    }

    void motionSwitchIsHonouredInBothDirections() {
        ui::setMotionOverride(ui::MotionOverride::Off);
        QVERIFY(!ui::motionEnabled());
        MainWindow window(true);
        window.resize(1080, 680);
        window.show();
        QCoreApplication::processEvents();
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        auto *refresh = window.findChild<QTimer *>("channelRefreshTimer");
        auto *button = window.findChild<QPushButton *>("refreshPortsButton");
        QVERIFY(list && stack && refresh && button);
        refresh->stop();
        auto *reveal = list->findChild<QVariantAnimation *>("channelMarkerReveal");
        QVERIFY(reveal);
        constexpr int trendRole = Qt::UserRole + 9;
        auto samples = [list] { return list->currentItem()->data(trendRole).value<QList<quint64>>(); };

        // Off: nothing animates and no overlay is created, but every control still works.
        list->setCurrentRow(1);
        QCOMPARE(stack->currentIndex(), 2);
        QCOMPARE(reveal->state(), QAbstractAnimation::Stopped);
        QVERIFY(QMetaObject::invokeMethod(refresh, "timeout", Qt::DirectConnection));
        QVERIFY(samples().isEmpty());
        QSignalSpy clicked(button, &QPushButton::clicked);
        QTest::mousePress(button, Qt::LeftButton, Qt::NoModifier, button->rect().center());
        QVERIFY(button->isDown());
        QVERIFY(!button->findChild<QWidget *>("pressFeedback"));
        QTest::mouseRelease(button, Qt::LeftButton, Qt::NoModifier, button->rect().center());
        QCOMPARE(clicked.size(), 1);
        auto *panel = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(panel);
        auto *config = panel->findChild<QPushButton *>("toggleInspectorButton");
        auto *inspector = panel->findChild<QWidget *>("connectionInspector");
        QVERIFY(config && inspector);
        if (config->isChecked()) config->click();
        QVERIFY(!inspector->isVisible());
        config->click();
        QVERIFY(inspector->isVisible());
        QVERIFY(!inspector->findChild<QWidget *>("panelReveal"));
        config->click();
        QVERIFY(!inspector->isVisible());

        // On: the same window animates from the next interaction onwards.
        ui::setMotionOverride(ui::MotionOverride::On);
        QVERIFY(ui::motionEnabled());
        list->setCurrentRow(2);
        QCOMPARE(reveal->state(), QAbstractAnimation::Running);
        QVERIFY(QMetaObject::invokeMethod(refresh, "timeout", Qt::DirectConnection));
        QCOMPARE(samples().size(), 8);
        QTest::mousePress(button, Qt::LeftButton, Qt::NoModifier, button->rect().center());
        auto *feedback = button->findChild<QWidget *>("pressFeedback");
        QVERIFY(feedback && feedback->isVisible());
        QTest::mouseRelease(button, Qt::LeftButton, Qt::NoModifier, button->rect().center());
        panel = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(panel);
        config = panel->findChild<QPushButton *>("toggleInspectorButton");
        inspector = panel->findChild<QWidget *>("connectionInspector");
        QVERIFY(config && inspector);
        if (config->isChecked()) config->click();
        config->click();
        QVERIFY(inspector->isVisible());
        auto *panelReveal = inspector->findChild<QWidget *>("panelReveal");
        QVERIFY(panelReveal && panelReveal->isVisible());

        // Off again: the trend is dropped and the marker stops animating.
        ui::setMotionOverride(ui::MotionOverride::Off);
        list->setCurrentRow(0);
        QCOMPARE(reveal->state(), QAbstractAnimation::Stopped);
        QVERIFY(QMetaObject::invokeMethod(refresh, "timeout", Qt::DirectConnection));
        QVERIFY(samples().isEmpty());
    }

    void normalStartupHasNoChannelOrSelectedPort() {
        MainWindow window;
        window.resize(1080, 680);
        window.show();
        QCoreApplication::processEvents();
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        auto *empty = window.findChild<QWidget *>("emptyChannelPage");
        auto *remove = window.findChild<QPushButton *>("removeChannelButton");
        auto *disconnectAll = window.findChild<QPushButton *>("disconnectAllButton");
        auto *add = window.findChild<QPushButton *>("emptyAddChannelButton");
        QVERIFY(list && stack && empty && add && remove && disconnectAll);
        QCOMPARE(window.findChildren<PortPanel *>().size(), 0);
        QCOMPARE(list->count(), 0);
        QCOMPARE(list->currentRow(), -1);
        QCOMPARE(stack->count(), 1);
        QCOMPARE(stack->currentWidget(), empty);
        QVERIFY(empty->isVisible());
        QVERIFY(!remove->isEnabled());
        QVERIFY(!disconnectAll->isEnabled());

        QTest::mouseClick(add, Qt::LeftButton);
        QCOMPARE(window.findChildren<PortPanel *>().size(), 1);
        auto *inspector = window.findChild<QWidget *>("connectionInspector");
        QVERIFY(inspector && inspector->isVisible());
        QCOMPARE(list->count(), 1);
        QCOMPARE(list->currentRow(), 0);
        QCOMPARE(stack->count(), 2);
        QVERIFY(remove->isEnabled());
        auto *panel = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(panel);
        auto *selector = panel->findChild<QComboBox *>("portSelector");
        auto *device = panel->findChild<QLabel *>("portDeviceDescription");
        auto *connectButton = panel->findChild<QPushButton *>("connectButton");
        auto *notice = panel->findChild<QLabel *>("notice");
        auto *channel = panel->findChild<ms::SerialChannel *>();
        QVERIFY(selector && device && connectButton && notice && channel);
        QCOMPARE(panel->portName(), QString());
        QCOMPARE(selector->currentText(), QString());
        QVERIFY(device->text().isEmpty());
        QVERIFY(!panel->isOpen());

        // An empty port is rejected in the UI without dispatching an open
        // operation to the worker, even when ports exist on the machine.
        QSignalSpy opened(channel, &ms::SerialChannel::openedChanged);
        if (connectButton->isEnabled()) {
            connectButton->click();
            QVERIFY(notice->text().contains(QStringLiteral("端口")));
        }
        QVERIFY(!panel->isOpen());
        QTest::qWait(150);
        QCOMPARE(opened.size(), 0);

        panel->refreshPorts();
        QCOMPARE(panel->portName(), QString());
        QCOMPARE(selector->currentText(), QString());
        QVERIFY(device->text().isEmpty());
        QVERIFY(!panel->isOpen());
        add->click();
        QCOMPARE(list->count(), 2);
        QCOMPARE(list->currentRow(), 1);
        QCOMPARE(stack->count(), 3);
        auto *second = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(second && second != panel);
        QCOMPARE(second->portName(), QString());
        QVERIFY(!second->isOpen());
    }

    void portSelectorKeepsPortNameAndDescriptionSeparate() {
        PortPanel panel(1);
        panel.resize(1000, 700);
        panel.show();
        auto *toggle = panel.findChild<QPushButton *>("toggleInspectorButton");
        auto *selector = panel.findChild<QComboBox *>("portSelector");
        auto *description = panel.findChild<QLabel *>("portDeviceDescription");
        QVERIFY(toggle && selector && description);
        QVERIFY(selector->isEditable());
        QVERIFY(selector->lineEdit());
        toggle->setChecked(true);
        QCoreApplication::processEvents();
        QVERIFY(selector->isVisible());
        auto *model = qobject_cast<QStandardItemModel *>(selector->model());
        auto *table = qobject_cast<QTableView *>(selector->view());
        QVERIFY(model && table);
        QVERIFY(model->columnCount() >= 2);
        for (int row = 0; row < model->rowCount(); ++row) {
            QVERIFY(!model->index(row, 0).data().toString().isEmpty());
            QVERIFY(!model->index(row, 1).data().toString().isEmpty());
        }

        const QString firstPort = QStringLiteral("COM65401");
        const QString secondPort = QStringLiteral("COM65402");
        const QString firstDescription = QStringLiteral("模拟 USB 串口设备 A");
        const QString secondDescription = QStringLiteral("模拟 USB 串口设备 B");
        const int firstRow = model->rowCount();
        model->appendRow({new QStandardItem(firstPort), new QStandardItem(firstDescription)});
        model->appendRow({new QStandardItem(secondPort), new QStandardItem(secondDescription)});
        QCOMPARE(model->index(firstRow, 0).data().toString(), firstPort);
        QCOMPARE(model->index(firstRow, 1).data().toString(), firstDescription);

        // Selecting the description column must still select the pure port
        // name, rather than placing the device description into the editor.
        selector->showPopup();
        QCoreApplication::processEvents();
        const QModelIndex descriptionIndex = model->index(firstRow, 1);
        table->scrollTo(descriptionIndex);
        QCoreApplication::processEvents();
        const QRect target = table->visualRect(descriptionIndex);
        QVERIFY(!target.isEmpty());
        QVERIFY(table->viewport()->rect().contains(target.center()));
        QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier, target.center());
        QTRY_COMPARE(panel.portName(), firstPort);
        QTRY_VERIFY(description->text().contains(firstDescription));
        QCOMPARE(selector->currentText(), firstPort);

        // Keyboard navigation must also select the name from column zero.
        selector->showPopup();
        QCoreApplication::processEvents();
        QTest::keyClick(table, Qt::Key_Down);
        QTest::keyClick(table, Qt::Key_Return);
        QTRY_COMPARE(panel.portName(), secondPort);
        QTRY_VERIFY(description->text().contains(secondDescription));
        QCOMPARE(selector->currentText(), secondPort);

        // Unknown manual entries are retained on refresh and must not carry
        // over the selected device's description.
        selector->lineEdit()->setFocus();
        selector->lineEdit()->selectAll();
        QTest::keyClicks(selector->lineEdit(), "COM65409");
        QTRY_COMPARE(panel.portName(), QStringLiteral("COM65409"));
        QVERIFY(!description->text().contains(firstDescription));
        QVERIFY(!description->text().contains(secondDescription));
        panel.refreshPorts();
        QCOMPARE(panel.portName(), QStringLiteral("COM65409"));
        QCOMPARE(selector->currentText(), QStringLiteral("COM65409"));
        QVERIFY(!description->text().contains(firstDescription));
        QVERIFY(!description->text().contains(secondDescription));
    }

    void portAliasesAreSharedOnlyForThisSession() {
        // Numbers exceed the real Windows COM range; tests never open a port.
        const quint32 number = 100000 + QRandomGenerator::global()->bounded(800000000u);
        const QString primaryPort = QStringLiteral("COM%1").arg(number);
        const QString otherPort = QStringLiteral("COM%1").arg(number + 1);
        const QString firstAlias = QStringLiteral("主控板");
        const QString updatedAlias = QStringLiteral("充电主控");
        const QString otherAlias = QStringLiteral("电表");
        // Seed the exact on-disk format used by the previous release.
        QSettings legacy;
        legacy.beginGroup(QStringLiteral("portAliases"));
        const QString legacyKey = QString::fromLatin1(primaryPort.toCaseFolded().toUtf8().toHex());
        const QString oldAlias = QStringLiteral("上次运行的别名");
        legacy.setValue(legacyKey, oldAlias);
        legacy.sync();
        const QStringList initialKeys = legacy.allKeys();
        {
            MainWindow window;
            window.show();
            auto *add = window.findChild<QPushButton *>("primary");
            auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
            auto *list = window.findChild<QListWidget *>("channelList");
            QVERIFY(add && stack && list);
            add->click();
            auto *first = qobject_cast<PortPanel *>(stack->currentWidget());
            QVERIFY(first);
            auto *firstPort = first->findChild<QComboBox *>("portSelector");
            auto *firstEdit = first->findChild<QLineEdit *>("portAliasInput");
            QVERIFY(firstPort && firstEdit);
            QVERIFY(first->portName().isEmpty());
            QVERIFY(!firstEdit->isEnabled());
            firstPort->setEditText(primaryPort);
            QTRY_VERIFY(firstEdit->isEnabled());
            QVERIFY(first->portAlias().isEmpty());
            QVERIFY(firstEdit->text().isEmpty());
            window.activateWindow();
            list->setFocus();
            QTRY_VERIFY(list->hasFocus());
            QTest::keyClick(list, Qt::Key_F2);
            QTRY_VERIFY(firstEdit->isVisible() && firstEdit->hasFocus());
            firstEdit->setText(firstAlias);
            QTest::keyClick(firstEdit, Qt::Key_Return);
            QTRY_COMPARE(first->portAlias(), firstAlias);
            QVERIFY(first->portTitle().contains(firstAlias));
            QVERIFY(first->portTitle().contains(primaryPort, Qt::CaseInsensitive));
            QTRY_VERIFY(list->item(0)->text().contains(firstAlias));
            QVERIFY(list->item(0)->text().contains(primaryPort, Qt::CaseInsensitive));
            QVERIFY(list->item(0)->data(Qt::AccessibleTextRole).toString().contains(firstAlias));

            add->click();
            auto *second = qobject_cast<PortPanel *>(stack->currentWidget());
            QVERIFY(second && second != first);
            auto *secondPort = second->findChild<QComboBox *>("portSelector");
            auto *secondEdit = second->findChild<QLineEdit *>("portAliasInput");
            QVERIFY(secondPort && secondEdit);
            secondPort->setEditText(primaryPort.toLower());
            QTRY_COMPARE(second->portAlias(), firstAlias);
            QVERIFY(second->portTitle().contains(primaryPort, Qt::CaseInsensitive));
            secondEdit->setText(updatedAlias);
            QVERIFY(QMetaObject::invokeMethod(secondEdit, "editingFinished", Qt::DirectConnection));
            QTRY_COMPARE(first->portAlias(), updatedAlias);
            QTRY_COMPARE(second->portAlias(), updatedAlias);
            QVERIFY(first->portName().compare(primaryPort, Qt::CaseInsensitive) == 0);
            QVERIFY(second->portName().compare(primaryPort, Qt::CaseInsensitive) == 0);

            firstPort->setEditText(otherPort);
            QTRY_VERIFY(first->portAlias().isEmpty());
            firstEdit->setText(otherAlias);
            QVERIFY(QMetaObject::invokeMethod(firstEdit, "editingFinished", Qt::DirectConnection));
            QTRY_COMPARE(first->portAlias(), otherAlias);
            QCOMPARE(second->portAlias(), updatedAlias);
        }
        legacy.sync();
        QCOMPARE(legacy.value(legacyKey).toString(), oldAlias);
        QCOMPARE(legacy.allKeys(), initialKeys);
        {
            // Recreating channels within the same application keeps the aliases.
            PortPanel first(1), samePort(2), other(3);
            auto *port1 = first.findChild<QComboBox *>("portSelector");
            auto *port2 = samePort.findChild<QComboBox *>("portSelector");
            auto *port3 = other.findChild<QComboBox *>("portSelector");
            auto *edit1 = first.findChild<QLineEdit *>("portAliasInput");
            QVERIFY(port1 && port2 && port3 && edit1);
            port1->setEditText(primaryPort.toLower());
            port2->setEditText(primaryPort);
            port3->setEditText(otherPort);
            QTRY_COMPARE(first.portAlias(), updatedAlias);
            QTRY_COMPARE(samePort.portAlias(), updatedAlias);
            QTRY_COMPARE(other.portAlias(), otherAlias);
            edit1->clear();
            QVERIFY(QMetaObject::invokeMethod(edit1, "editingFinished", Qt::DirectConnection));
            QTRY_VERIFY(first.portAlias().isEmpty());
            QTRY_VERIFY(samePort.portAlias().isEmpty());
            QCOMPARE(other.portAlias(), otherAlias);
            QVERIFY(first.portTitle().contains(primaryPort, Qt::CaseInsensitive));
        }
        legacy.sync();
        QCOMPARE(legacy.value(legacyKey).toString(), oldAlias);
        QCOMPARE(legacy.allKeys(), initialKeys);

        ui::PortAliases freshSession;
        QVERIFY(freshSession.aliasFor(primaryPort).isEmpty());
        QVERIFY(freshSession.aliasFor(otherPort).isEmpty());
        QCOMPARE(ui::portAliases().aliasFor(otherPort.toLower()), otherAlias);
        ui::portAliases().setAlias(otherPort, QString());
    }

    void demoAliasChangesWhileConnectedAndAppearsInAlerts() {
        {
            MainWindow window(true);
            window.show();
            auto *list = window.findChild<QListWidget *>("channelList");
            auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
            auto *banner = window.findChild<QLabel *>("channelAlertBanner");
            QVERIFY(list && stack && banner);
            list->setCurrentRow(0);
            auto *first = qobject_cast<PortPanel *>(stack->currentWidget());
            QVERIFY(first && first->isOpen());
            QCOMPARE(first->portName(), QStringLiteral("DEMO1"));
            auto *alias = first->findChild<QLineEdit *>("portAliasInput");
            auto *channel = first->findChild<ms::SerialChannel *>();
            QVERIFY(alias && channel);
            QVERIFY(alias->isEnabled());
            alias->setText(QStringLiteral("模拟主控"));
            QVERIFY(QMetaObject::invokeMethod(alias, "editingFinished", Qt::DirectConnection));
            QTRY_COMPARE(first->portAlias(), QStringLiteral("模拟主控"));
            QVERIFY(first->portTitle().contains(QStringLiteral("DEMO1")));
            QTRY_VERIFY(list->item(0)->text().contains(QStringLiteral("模拟主控")));
            QVERIFY(list->item(0)->text().contains(QStringLiteral("DEMO1")));
            list->setCurrentRow(1);
            channel->connectionLost(QStringLiteral("模拟故障"));
            QTRY_VERIFY(banner->text().contains(QStringLiteral("模拟故障")));
            QVERIFY(banner->text().contains(QStringLiteral("模拟主控")));
            QVERIFY(banner->text().contains(QStringLiteral("DEMO1")));
            const QString accessible = list->item(0)->data(Qt::AccessibleTextRole).toString();
            QVERIFY(accessible.contains(QStringLiteral("模拟主控")));
            QVERIFY(accessible.contains(QStringLiteral("DEMO1")));
            QVERIFY(accessible.contains(QStringLiteral("模拟故障")));
        }
        // Demo aliases are local to their panel and are never persisted.
        PortPanel nextDemo(1);
        nextDemo.startDemo(1);
        QVERIFY(nextDemo.portAlias().isEmpty());
        QCOMPARE(nextDemo.portName(), QStringLiteral("DEMO1"));
        nextDemo.disconnectPort();
    }
    void logTypographySurvivesFormatAndThemeChanges() {
        const auto originalTheme = ui::currentTheme();
        const auto restoreTheme = qScopeGuard([originalTheme] { ui::applyTheme(*qApp, originalTheme); });
        PortPanel panel(1);
        panel.show();
        panel.startDemo(1);
        auto *timer = panel.findChild<QTimer *>("demoTimer");
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *display = panel.findChild<QComboBox *>("displayFormat");
        auto *view = panel.findChild<QPlainTextEdit *>("receiveView");
        QVERIFY(timer && channel && display && view);
        timer->setInterval(120000);
        const auto receive = [&](const QByteArray &bytes) {
            ms::ReceiveBatch batch;
            batch.raw = bytes;
            batch.rxBytes = panel.rxBytes() + bytes.size();
            channel->received(batch);
        };
        display->setCurrentIndex(0);
        receive(QByteArray::fromHex("ff0081"));
        display->setCurrentIndex(1);
        const QString mixed = QStringLiteral("温度 Temp 26°C");
        receive(mixed.toUtf8());
        display->setCurrentIndex(0);
        receive(QByteArray::fromHex("a5c342"));

        auto *doc = view->document();
        const QString originalText = doc->toPlainText();
        QVERIFY(originalText.contains(mixed));
        for (const auto theme : {ui::Theme::Light, ui::Theme::Dark}) {
            ui::applyTheme(*qApp, theme);
            QCOMPARE(doc->toPlainText(), originalText);
            for (const auto &token : {QStringLiteral("FF 00 81"), QStringLiteral("A5 C3 42")}) {
                const auto match = doc->find(token);
                QVERIFY(!match.isNull());
                const auto font = match.charFormat().font().resolve(doc->defaultFont());
                QCOMPARE(int(font.weight()), 350);
                const QFontMetricsF metrics(font);
                QVERIFY(qAbs(metrics.horizontalAdvance(QLatin1Char('i')) -
                             metrics.horizontalAdvance(QLatin1Char('W'))) < 0.1);
            }
            const auto match = doc->find(mixed);
            QVERIFY(!match.isNull());
            const auto font = match.charFormat().font().resolve(doc->defaultFont());
            QVERIFY(font.families().contains(QStringLiteral("Microsoft YaHei UI")));
            QCOMPARE(font.weight(), QFont::Light);
            const QFontMetricsF metrics(font);
            QVERIFY(metrics.horizontalAdvance(QLatin1Char('W')) > metrics.horizontalAdvance(QLatin1Char('i')));
        }
    }

    void receivedLogSeverityColors() {
        const auto originalTheme = ui::currentTheme();
        const auto restoreTheme = qScopeGuard([originalTheme] { ui::applyTheme(*qApp, originalTheme); });
        ui::applyTheme(*qApp, ui::Theme::Light);
        PortPanel panel(1);
        panel.show();
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *display = panel.findChild<QComboBox *>("displayFormat");
        auto *view = panel.findChild<QPlainTextEdit *>("receiveView");
        QVERIFY(channel && display && view);
        const auto feed = [&](const QByteArray &bytes) {
            ms::ReceiveBatch batch;
            batch.raw = bytes;
            batch.rxBytes = panel.rxBytes() + bytes.size();
            channel->received(batch);
        };
        feed("D (26-11-19 10:26:09.393) [t34] debug sample\r\n"
             "I (26-11-19 10:26:10.391) [t34] info sample\r\n"
             "W (26-11-19 10:26:11.914) [t09] warning sample\r\n"
             "E (26-11-19 10:26:12.112) [t09] error sample\r\n"
             "\x1b[0;3");
        feed("3m[WA");
        feed("RN] split marker\x1b[0m\r\n"
             "INFO ready\nDEBUG idle\nWARNING retry\nERROR timeout\n"
             "TRACE checking link\nFATAL link lost\n"
             "[dbg] poll\nInfo: attached\nW/driver: delay\n[err] read failed\n"
             "[12:34:56.789] [info] link up\n2026-12-08 12:34:56 [Warning] slow link\n"
             "[critical] reset\nI am ready\nresponse contains ERROR\n[DEVICE] error count=3\n");
        panel.appendLogMarker(QStringLiteral("[12:34:56.000] MARK #7  FATAL in note"));
        const qsizetype limit = ui::TextLogStream::MaxLineCharacters;
        // A surrogate pair straddling the limit stays on the first segment.
        feed(QByteArray("WARN long line ").leftJustified(limit - 1, 'x') + QByteArray::fromHex("f09f9880"));
        feed("ERROR inside warning continuation\nordinary line after warning\n");
        feed(QByteArray(limit, 'x') + "WARN inside plain continuation\n");
        display->setCurrentText(QStringLiteral("HEX"));
        feed(QByteArray::fromHex("de0dfe"));

        auto *doc = view->document();
        const auto checkColor = [&](const QString &sample, const char *expected, bool infoLine = false) {
            const auto cursor = doc->find(sample, 0, QTextDocument::FindCaseSensitively);
            QVERIFY2(!cursor.isNull(), qPrintable(sample));
            const auto block = cursor.block();
            QVERIFY(block.layout());
            const auto formats = block.layout()->formats();
            for (const int offset : {cursor.selectionStart(), cursor.selectionEnd() - 1}) {
                const int column = offset - block.position();
                QColor actual(ui::colors().logText);
                int weight = doc->defaultFont().weight();
                for (const auto &range : formats) {
                    if (range.start <= column && column < range.start + range.length &&
                        range.format.hasProperty(QTextFormat::ForegroundBrush)) {
                        actual = range.format.foreground().color();
                        if (range.format.hasProperty(QTextFormat::FontWeight))
                            weight = range.format.fontWeight();
                        break;
                    }
                }
                QCOMPARE(actual, QColor(expected));
                if (infoLine) QCOMPARE(weight, QFont::Light);
            }
        };
        const QString snapshot = doc->toPlainText();
        QVERIFY(!snapshot.contains(QChar(0x1b)));
        const auto checkLog = [&] {
            QCoreApplication::processEvents();
            QCOMPARE(doc->toPlainText(), snapshot);
            const auto &c = ui::colors();
            QCOMPARE(QColor(c.logText).saturation(), 0);
            QCOMPARE(QColor(c.logSecondary).saturation(), 0);
            checkColor("RX", c.logSecondary);
            checkColor("D (26-11-19 10:26:09.393) [t34] debug sample", c.logSecondary);
            checkColor("I (26-11-19 10:26:10.391) [t34] info sample", c.logInfo, true);
            checkColor("W (26-11-19 10:26:11.914) [t09] warning sample", c.warning);
            checkColor("E (26-11-19 10:26:12.112) [t09] error sample", c.danger);
            checkColor("[WARN] split marker", c.warning);
            QVERIFY(QColor(c.logInfo) != QColor(c.logText));
            QVERIFY(QColor(c.logInfo) != QColor(c.logSecondary));
            QVERIFY(QColor(c.logFatal) != QColor(c.danger));
            checkColor("INFO ready", c.logInfo, true);
            checkColor("DEBUG idle", c.logSecondary);
            checkColor("WARNING retry", c.warning);
            checkColor("ERROR timeout", c.danger);
            checkColor("TRACE checking link", c.logSecondary);
            checkColor("FATAL link lost", c.logFatal);
            checkColor("[dbg] poll", c.logSecondary);
            checkColor("Info: attached", c.logInfo, true);
            checkColor("W/driver: delay", c.warning);
            checkColor("[err] read failed", c.danger);
            checkColor("[12:34:56.789] [info] link up", c.logInfo, true);
            checkColor("2026-12-08 12:34:56 [Warning] slow link", c.warning);
            checkColor("[critical] reset", c.logFatal);
            checkColor("I am ready", c.logText);
            checkColor("response contains ERROR", c.logText);
            checkColor("[DEVICE] error count=3", c.logText);
            checkColor("MARK #7", c.accent);
            checkColor("FATAL in note", c.logText);
            checkColor("ERROR inside warning continuation", c.warning);
            checkColor("ordinary line after warning", c.logText);
            checkColor("WARN inside plain continuation", c.logText);
            checkColor("DE 0D FE", c.logText);
        };
        checkLog();
        ui::applyTheme(*qApp, ui::Theme::Dark);
        checkLog();
    }

    void receivedTextStreamAcrossBatches() {
        PortPanel panel(1);
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *display = panel.findChild<QComboBox *>("displayFormat");
        auto *receive = panel.findChild<QPlainTextEdit *>("receiveView");
        auto *pause = panel.findChild<QAbstractButton *>("pauseDisplay");
        auto *clear = panel.findChild<QPushButton *>("clearView");
        QVERIFY(channel && display && receive && pause && clear);
        display->setCurrentIndex(1);
        quint64 receivedBytes = 0;
        auto feed = [&](const QByteArray &data) {
            ms::ReceiveBatch batch;
            batch.raw = data;
            receivedBytes += quint64(data.size());
            batch.rxBytes = receivedBytes;
            channel->received(batch);
        };
        const QRegularExpression prefix(QStringLiteral(R"(^\[\d{2}:\d{2}:\d{2}\.\d{3}\] RX\s+)") );
        auto checkLines = [&](const QStringList &expected) {
            QStringList lines = receive->toPlainText().split(QLatin1Char('\n'));
            if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
            QCOMPARE(lines.size(), expected.size());
            for (int i = 0; i < lines.size(); ++i) {
                const auto match = prefix.match(lines.at(i));
                QVERIFY2(match.hasMatch(), qPrintable(QStringLiteral("Missing RX prefix in line: %1").arg(lines.at(i))));
                QCOMPARE(lines.at(i).mid(match.capturedLength()), expected.at(i));
            }
        };

        const QByteArray coloredLine("\x1b[0;32mI [42]\x1b[0m");
        feed(coloredLine.left(4));
        feed(coloredLine.mid(4) + "\r\n");
        checkLines({QStringLiteral("I [42]")});
        QCOMPARE(panel.rxBytes(), quint64(coloredLine.size() + 2));
        clear->click();
        display->setCurrentIndex(0);
        feed(coloredLine);
        QVERIFY(receive->toPlainText().contains(QStringLiteral("1B 5B 30 3B 33 32 6D")));
        clear->click();
        display->setCurrentIndex(1);
        feed("I (18118) DemoNode: veri");
        checkLines({QStringLiteral("I (18118) DemoNode: veri")});
        feed("fy profile=DEMO1\r");
        feed("\nnext");
        feed(" line\n");
        checkLines({QStringLiteral("I (18118) DemoNode: verify profile=DEMO1"), QStringLiteral("next line")});

        clear->click();
        QVERIFY(receive->toPlainText().isEmpty());
        const QByteArray chinese = QStringLiteral("中文").toUtf8();
        feed(chinese.left(2));
        QVERIFY(!receive->toPlainText().contains(QChar(0xfffd)));
        feed(chinese.mid(2) + QByteArray("\n"));
        checkLines({QStringLiteral("中文")});

        clear->click();
        feed("alpha\nbeta\ngamma\n");
        checkLines({QStringLiteral("alpha"), QStringLiteral("beta"), QStringLiteral("gamma")});
        clear->click();
        feed("old partial");
        clear->click();
        feed("after clear\n");
        checkLines({QStringLiteral("after clear")});

        clear->click();
        feed("before pause");
        pause->setChecked(true);
        feed("not displayed");
        QSignalSpy resumeNotices(&panel, &PortPanel::noticeChanged);
        pause->setChecked(false);
        QCOMPARE(resumeNotices.count(), 0);
        feed("after pause\n");
        checkLines({QStringLiteral("before pause"), QStringLiteral("after pause")});

        clear->click();
        feed("before format");
        display->setCurrentIndex(0);
        display->setCurrentIndex(1);
        feed("after format\n");
        checkLines({QStringLiteral("before format"), QStringLiteral("after format")});
    }

    void clearAndSaveChannelLog() {
        QTemporaryDir output;
        QVERIFY(output.isValid());
        PortPanel panel(1);
        panel.resize(800, 600);
        panel.show();
        panel.startDemo(1);
        auto *receive = panel.findChild<QPlainTextEdit *>("receiveView");
        auto *pause = panel.findChild<QAbstractButton *>("pauseDisplay");
        auto *counters = panel.findChild<QLabel *>("counters");
        auto *frames = panel.findChild<QTableWidget *>("frames");
        auto *clear = panel.findChild<QPushButton *>("clearView");
        auto *save = panel.findChild<QPushButton *>("saveLogButton");
        auto *notice = panel.findChild<QLabel *>("notice");
        auto *sessionTabs = panel.findChild<QTabWidget *>("sessionTabs");
        QVERIFY(receive && pause && counters && frames && clear && save && notice && sessionTabs);
        QVERIFY(clear->text().contains(QStringLiteral("清屏")));
        // The frame table is only filled while its page is shown.
        sessionTabs->setCurrentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(!receive->toPlainText().isEmpty() && frames->rowCount() >= 2, 3000);
        pause->setChecked(true);
        const QString counterBefore = counters->text();
        const int framesBefore = frames->rowCount();
        QVERIFY(frames->item(0, PortPanel::FrameDataColumn));
        const QByteArray firstFrame = frames->item(0, PortPanel::FrameDataColumn)->data(Qt::UserRole).toByteArray();
        QVERIFY(!firstFrame.isEmpty());
        clear->click();
        QVERIFY(receive->toPlainText().isEmpty());
        QVERIFY(panel.isOpen());
        QCOMPARE(counters->text(), counterBefore);
        QCOMPARE(frames->rowCount(), framesBefore);
        QVERIFY(frames->item(0, PortPanel::FrameDataColumn));
        QCOMPARE(frames->item(0, PortPanel::FrameDataColumn)->data(Qt::UserRole).toByteArray(), firstFrame);
        QTRY_VERIFY_WITH_TIMEOUT(counters->text() != counterBefore, 2000);
        QVERIFY(panel.isOpen());
        QVERIFY(frames->rowCount() >= framesBefore);
        QVERIFY(receive->toPlainText().isEmpty());
        pause->setChecked(false);
        QTRY_VERIFY_WITH_TIMEOUT(!receive->toPlainText().isEmpty(), 2000);
        pause->setChecked(true);
        const QString snapshot = receive->toPlainText();
        QVERIFY(!snapshot.isEmpty());
        const QString fileName = output.filePath(QStringLiteral("channel.log"));
        QVERIFY(driveSaveDialog(save, fileName, true));
        QFile file(fileName);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(file.readAll()).contains(snapshot));
        QCOMPARE(receive->toPlainText(), snapshot);
        QVERIFY(notice->text().contains(QStringLiteral("日志已保存")));
        QVERIFY(notice->text().contains(fileName));
        const QString savedNotice = notice->text();
        QVERIFY(driveSaveDialog(save, QString(), false));
        QCOMPARE(receive->toPlainText(), snapshot);
        QCOMPARE(notice->text(), savedNotice);
        panel.disconnectPort();
    }

    void channelLogsAndClearingAreIndependent() {
        MainWindow window;
        auto *add = window.findChild<QPushButton *>("primary");
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        QVERIFY(add && list && stack);
        add->click();
        auto *first = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(first);
        add->click();
        auto *second = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(second && second != first);
        QCOMPARE(list->count(), 2);
        QVERIFY(!first->isOpen() && !second->isOpen());

        auto *firstChannel = first->findChild<ms::SerialChannel *>();
        auto *secondChannel = second->findChild<ms::SerialChannel *>();
        auto *firstFormat = first->findChild<QComboBox *>("displayFormat");
        auto *secondFormat = second->findChild<QComboBox *>("displayFormat");
        auto *firstLog = first->findChild<QPlainTextEdit *>("receiveView");
        auto *secondLog = second->findChild<QPlainTextEdit *>("receiveView");
        auto *firstClear = first->findChild<QPushButton *>("clearView");
        QVERIFY(firstChannel && secondChannel && firstFormat && secondFormat && firstLog && secondLog && firstClear);
        QCOMPARE(firstFormat->currentText(), QStringLiteral("UTF-8"));
        QCOMPARE(secondFormat->currentText(), QStringLiteral("UTF-8"));

        // Inject receive notifications without opening a serial device. The
        // first channel's partial UTF-8 character must survive activity in the second.
        quint64 firstBytes = 0, secondBytes = 0;
        const auto feed = [](ms::SerialChannel *channel, quint64 &total, const QByteArray &data) {
            ms::ReceiveBatch batch;
            batch.raw = data;
            total += quint64(data.size());
            batch.rxBytes = total;
            channel->received(batch);
        };
        const QByteArray chinese = QStringLiteral("中").toUtf8();
        feed(firstChannel, firstBytes, chinese.left(2));
        QVERIFY(firstLog->toPlainText().isEmpty());
        feed(secondChannel, secondBytes, QByteArray("B-only\n"));
        feed(firstChannel, firstBytes, chinese.mid(2) + QByteArray("A-only\n"));
        QVERIFY(firstLog->toPlainText().contains(QStringLiteral("中A-only")));
        QVERIFY(!firstLog->toPlainText().contains(QStringLiteral("B-only")));
        QVERIFY(secondLog->toPlainText().contains(QStringLiteral("B-only")));
        QVERIFY(!secondLog->toPlainText().contains(QStringLiteral("A-only")));
        QCOMPARE(first->rxBytes(), firstBytes);
        QCOMPARE(second->rxBytes(), secondBytes);

        const QString secondSnapshot = secondLog->toPlainText();
        firstClear->click();
        QVERIFY(firstLog->toPlainText().isEmpty());
        QCOMPARE(secondLog->toPlainText(), secondSnapshot);
        QCOMPARE(first->rxBytes(), firstBytes);
        QCOMPARE(second->rxBytes(), secondBytes);
        feed(firstChannel, firstBytes, QByteArray("A-after-clear\n"));
        QVERIFY(firstLog->toPlainText().contains(QStringLiteral("A-after-clear")));
        QVERIFY(!firstLog->toPlainText().contains(QStringLiteral("A-only")));
        QCOMPARE(secondLog->toPlainText(), secondSnapshot);
        QCOMPARE(second->rxBytes(), secondBytes);

        list->setCurrentRow(0);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(first));
        auto *saveLog = first->findChild<QPushButton *>("saveLogButton");
        QVERIFY(saveLog && saveLog->isEnabled());
        QTemporaryDir output;
        QVERIFY(output.isValid());
        const QString path = output.filePath(QStringLiteral("current.log"));
        QVERIFY(driveSaveDialog(saveLog, path, true));
        QFile saved(path);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const QByteArray data = saved.readAll();
        QVERIFY(data.contains("A-after-clear"));
        QVERIFY(!data.contains("B-only"));
        list->setCurrentRow(1);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(second));
    }

    void sharedMarkersReachOpenLogsAndContinuousFile() {
        MainWindow window;
        window.show();
        auto *mark = window.findChild<QPushButton *>("markChannelsButton");
        auto *options = window.findChild<QPushButton *>("markMenuButton");
        auto *quick = window.findChild<QAction *>("quickMarkAction");
        auto *note = window.findChild<QAction *>("markWithNoteAction");
        QVERIFY(options && options->menu() && quick && note);
        QCOMPARE(options->menu()->actions(), QList<QAction *>({quick, note}));
        QVERIFY(!options->isEnabled() && !quick->isEnabled() && !note->isEnabled());
        auto *add = window.findChild<QPushButton *>("primary");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        auto *list = window.findChild<QListWidget *>("channelList");
        QVERIFY(mark && add && stack && list);
        QVERIFY(!mark->isEnabled());
        for (int i = 0; i < 3; ++i) add->click();
        auto *first = qobject_cast<PortPanel *>(stack->widget(1));
        auto *second = qobject_cast<PortPanel *>(stack->widget(2));
        auto *closed = qobject_cast<PortPanel *>(stack->widget(3));
        QVERIFY(first && second && closed);
        first->startDemo(1);
        second->startDemo(2);
        for (auto *panel : {first, second}) {
            auto *timer = panel->findChild<QTimer *>("demoTimer");
            QVERIFY(timer);
            timer->setInterval(600000); // Keep the channel open and its counters stable.
        }
        QTRY_VERIFY(mark->isEnabled());
        QVERIFY(options->isEnabled() && quick->isEnabled() && note->isEnabled());
        auto *firstView = first->findChild<QPlainTextEdit *>("receiveView");
        auto *secondView = second->findChild<QPlainTextEdit *>("receiveView");
        auto *closedView = closed->findChild<QPlainTextEdit *>("receiveView");
        auto *pause = second->findChild<QAbstractButton *>("pauseDisplay");
        auto *logging = second->findChild<QPushButton *>("textLogButton");
        auto *filter = second->findChild<ui::LogFilter *>();
        QVERIFY(firstView && secondView && closedView && pause && logging && filter);
        pause->setChecked(true);
        QTemporaryDir output;
        QVERIFY(output.isValid());
        const QString path = output.filePath("markers.log");
        list->setCurrentRow(1);
        QVERIFY(driveSaveDialog(logging, path, true, QStringLiteral("continuousLogDialog")));
        const quint64 rxBefore[] = {first->rxBytes(), second->rxBytes()};
        const quint64 txBefore[] = {first->txBytes(), second->txBytes()};
        // The selected channel is disconnected; both hidden, open channels still receive the marker.
        list->setCurrentRow(2);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(closed));
        mark->click();
        const QStringList entries = firstView->toPlainText().split('\n').filter(QStringLiteral("MARK #1"));
        QCOMPARE(entries.size(), 1);
        const QString firstMarker = entries.first();
        QVERIFY(QRegularExpression(QStringLiteral(R"(^\[\d{2}:\d{2}:\d{2}\.\d{3}\] MARK #1$)"))
                    .match(firstMarker).hasMatch());
        QCOMPARE(secondView->toPlainText().split('\n').filter(QStringLiteral("MARK #1")), entries);
        QCOMPARE(first->rxBytes(), rxBefore[0]);
        QCOMPARE(second->rxBytes(), rxBefore[1]);
        QCOMPARE(first->txBytes(), txBefore[0]);
        QCOMPARE(second->txBytes(), txBefore[1]);
        filter->setText(QStringLiteral("MARK #1"));
        QTRY_COMPARE(filter->matchCount(), 1);
        auto *send = closed->findChild<QLineEdit *>("sendInput");
        QVERIFY(send);
        window.activateWindow();
        send->setFocus();
        QTRY_VERIFY(send->hasFocus());
        QTest::keyClick(send, Qt::Key_M, Qt::ControlModifier);
        QTRY_COMPARE(firstView->toPlainText().count(QStringLiteral("MARK #2")), 1);
        const QStringList next = firstView->toPlainText().split('\n').filter(QStringLiteral("MARK #2"));
        QCOMPARE(secondView->toPlainText().split('\n').filter(QStringLiteral("MARK #2")), next);
        QVERIFY(!closedView->toPlainText().contains(QStringLiteral("MARK #")));
        logging->click();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString content = QString::fromUtf8(file.readAll());
        QCOMPARE(content.count(firstMarker), 1);
        QCOMPARE(content.count(next.first()), 1);
        options->menu()->popup(options->mapToGlobal(QPoint(0, options->height())));
        options->menu()->setActiveAction(quick);
        QTest::keyClick(options->menu(), Qt::Key_Return);
        QCOMPARE(firstView->toPlainText().count(QStringLiteral("MARK #3")), 1);
        QCOMPARE(secondView->toPlainText().count(QStringLiteral("MARK #3")), 1);
        first->disconnectPort();
        second->disconnectPort();
        QTRY_VERIFY(!mark->isEnabled());
        QVERIFY(!options->isEnabled() && !quick->isEnabled() && !note->isEnabled());
    }

    void sharedMarkerNoteIsLiteralAndCancelSkipsInsertion() {
        MainWindow window(true);
        window.show();
        auto *note = window.findChild<QAction *>("markWithNoteAction");
        const auto panels = window.findChildren<PortPanel *>();
        QVERIFY(note && note->isEnabled());
        QCOMPARE(panels.size(), 3);
        const QString text = QStringLiteral("电源 <复测> & 50%");
        const auto enterNote = [&](bool accept, bool viaShortcut) {
            bool handled = false;
            QTimer::singleShot(0, &window, [&] {
                auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
                if (dialog && dialog->objectName() == QStringLiteral("channelMarkerDialog")) {
                    dialog->setTextValue(text);
                    handled = true;
                    dialog->done(accept ? QDialog::Accepted : QDialog::Rejected);
                } else if (auto *unexpected = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                    unexpected->reject();
                }
            });
            if (viaShortcut)
                QTest::keyClick(&window, Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
            else
                note->trigger();
            QCoreApplication::processEvents();
            return handled;
        };
        QVERIFY(enterNote(false, false));
        window.setChannelFullscreen(true);
        window.activateWindow();
        QTRY_VERIFY(window.isActiveWindow());
        auto *mark = window.findChild<QPushButton *>("markChannelsButton");
        QVERIFY(mark && !mark->isVisible());
        QVERIFY(enterNote(true, true));
        // The offscreen platform does not restore activation after the modal dialog.
        window.activateWindow();
        QTRY_VERIFY(window.isActiveWindow());
        QTest::keyClick(&window, Qt::Key_M, Qt::ControlModifier);
        const QString suffix = QStringLiteral("MARK #1  ") + text;
        QStringList shared;
        for (auto *panel : panels) {
            auto *view = panel->findChild<QPlainTextEdit *>("receiveView");
            QVERIFY(view);
            const QStringList entries = view->toPlainText().split('\n').filter(QStringLiteral("MARK #"));
            QCOMPARE(entries.size(), 2);
            QVERIFY(entries.first().endsWith(suffix));
            QVERIFY(entries.last().endsWith(QStringLiteral("MARK #2")));
            if (shared.isEmpty()) shared = entries;
            QCOMPARE(entries, shared);
        }
    }

    void parallelDemoAndPause() {
        MainWindow window(true);
        auto panels = window.findChildren<PortPanel *>();
        QCOMPARE(panels.size(), 3);
        auto *list = window.findChild<QListWidget *>("channelList");
        QVERIFY(list);
        QCOMPARE(list->count(), 3);
        QCOMPARE(list->currentRow(), 0);
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        QVERIFY(stack);
        auto *selected = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(selected);
        QCOMPARE(selected->portName(), QStringLiteral("DEMO1"));
        QStringList demoPorts;
        // The frame table is only filled while its page is shown; frames
        // received before that are kept and appear when it is.
        window.show();
        for (int row = 0; row < list->count(); ++row) {
            list->setCurrentRow(row);
            auto *shown = qobject_cast<PortPanel *>(stack->currentWidget());
            QVERIFY(shown);
            demoPorts.append(shown->portName());
            QVERIFY(shown->isOpen());
            auto *frames = shown->findChild<QTableWidget *>("frames");
            auto *sessionTabs = shown->findChild<QTabWidget *>("sessionTabs");
            QVERIFY(frames && sessionTabs);
            sessionTabs->setCurrentIndex(1);
            QTRY_VERIFY_WITH_TIMEOUT(frames->rowCount() >= 2, 3000);
            QCOMPARE(frames->item(0, 0)->text(), QString("1"));
            QCOMPARE(frames->item(0, PortPanel::FrameCheckColumn)->text(), QStringLiteral("通过"));
            sessionTabs->setCurrentIndex(0);
        }
        list->setCurrentRow(0);
        demoPorts.sort();
        QCOMPARE(demoPorts, QStringList({QStringLiteral("DEMO1"), QStringLiteral("DEMO2"), QStringLiteral("DEMO3")}));
        auto *panel = panels.first();
        auto *pause = panel->findChild<QAbstractButton *>("pauseDisplay");
        auto *receive = panel->findChild<QPlainTextEdit *>("receiveView");
        auto *counters = panel->findChild<QLabel *>("counters");
        QVERIFY(pause && receive && counters);
        const QString frozenText = receive->toPlainText();
        const QString beforeCounters = counters->text();
        pause->setChecked(true);
        QTRY_VERIFY_WITH_TIMEOUT(counters->text() != beforeCounters, 2000);
        QCOMPARE(receive->toPlainText(), frozenText);
        pause->setChecked(false);
        QTRY_VERIFY_WITH_TIMEOUT(receive->toPlainText() != frozenText, 2000);
        panel->disconnectPort();
        QVERIFY(!panel->isOpen());
        const QString afterDisconnect = counters->text();
        QTest::qWait(250);
        QCOMPARE(counters->text(), afterDisconnect);
    }
    void protocolAndFieldSelection() {
        PortPanel panel(1);
        panel.startDemo(1);
        auto *frames = panel.findChild<QTableWidget *>("frames");
        auto *fields = panel.findChild<QTableWidget *>("fields");
        auto *sessionTabs = panel.findChild<QTabWidget *>("sessionTabs");
        QVERIFY(frames && fields && sessionTabs);
        // The frame table is only filled while its page is shown.
        panel.show();
        sessionTabs->setCurrentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(frames->rowCount() >= 1, 2000);
        frames->selectRow(0);
        QVERIFY(addFirstManualField(panel));
        QCOMPARE(fields->item(0, 4)->text(), QString("1"));
        auto *framing = panel.findChild<QComboBox *>("framing");
        auto *checksum = panel.findChild<QComboBox *>("checksum");
        framing->setCurrentIndex(0);
        QCOMPARE(checksum->currentIndex(), 0);
        QVERIFY(!checksum->isEnabled());
        panel.disconnectPort();
    }
    void framingSettingsExplainLimitsAndCountDiscardedBytes() {
        PortPanel panel(1);
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *framing = panel.findChild<QComboBox *>("framing");
        auto *checksum = panel.findChild<QComboBox *>("checksum");
        auto *frameLength = panel.findChild<QSpinBox *>("frameLength");
        auto *apply = panel.findChild<QPushButton *>("applyProtocol");
        auto *notice = panel.findChild<QLabel *>("notice");
        auto *counters = panel.findChild<QLabel *>("counters");
        auto *hint = panel.findChild<QLabel *>("framingBinaryHint");
        QVERIFY(channel && framing && checksum && frameLength && apply && notice && counters && hint);
        // The settings page recommends fixed-length framing for binary protocols.
        QVERIFY2(hint->text().contains(QStringLiteral("定长拆包")), qPrintable(hint->text()));
        QVERIFY(hint->wordWrap());

        // A fixed frame as long as its checksum is refused with the reason.
        framing->setCurrentIndex(2);
        checksum->setCurrentIndex(2);  // SUM8
        frameLength->setValue(1);
        apply->click();
        QVERIFY2(notice->text().contains(QStringLiteral("帧长度须大于校验尾长度")), qPrintable(notice->text()));
        checksum->setCurrentIndex(1);  // CRC16
        frameLength->setValue(2);
        apply->click();
        QVERIFY2(notice->text().contains(QStringLiteral("帧长度须大于校验尾长度")), qPrintable(notice->text()));
        frameLength->setValue(3);
        apply->click();
        QVERIFY2(notice->text().contains(QStringLiteral("拆包设置已应用")), qPrintable(notice->text()));

        // Bytes the parser discarded appear in the counters once there are any.
        ms::ReceiveBatch batch;
        batch.raw = "abc";
        batch.rxBytes = 3;
        emit channel->received(batch);
        QVERIFY2(!counters->text().contains(QStringLiteral("拆包丢弃")), qPrintable(counters->text()));
        batch.rxBytes = 70000;
        batch.discardedBytes = 65537;
        emit channel->received(batch);
        QVERIFY2(counters->text().contains(QStringLiteral("拆包丢弃 65537 B")), qPrintable(counters->text()));
        // The worker's Chinese message is shown as it is.
        emit channel->errorOccurred(QStringLiteral("连续 64 KiB 未找到分隔符，已丢弃 65537 字节，请检查拆包设置。"), ms::ErrorKind::Protocol);
        QVERIFY2(notice->text().contains(QStringLiteral("已丢弃 65537 字节")), qPrintable(notice->text()));
    }
    void removingChannelsAndFieldsKeepsOtherMonitorLive() {
        MainWindow window;
        window.show();
        auto *add = window.findChild<QPushButton *>("primary");
        auto *remove = window.findChild<QPushButton *>("removeChannelButton");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        QVERIFY(add && remove && stack);
        add->click();
        auto *active = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(active);
        active->startDemo(1);
        auto *view = active->findChild<QPlainTextEdit *>("receiveView");
        auto *find = active->findChild<QPushButton *>("logFindButton");
        auto *query = active->findChild<QLineEdit *>("logFilterInput");
        auto *filter = active->findChild<ui::LogFilter *>();
        QVERIFY(view && find && query && filter);
        find->click();
        query->setText(QStringLiteral("RX"));
        QTRY_VERIFY(filter->matchCount() > 0);
        QCoreApplication::processEvents();

        // A cleanup that reapplies the application stylesheet sends this event
        // to the surviving monitor as well as to the channel being removed.
        class StyleObserver final : public QObject {
        public:
            int changes = 0;
            bool eventFilter(QObject *, QEvent *event) override {
                if (event->type() == QEvent::StyleChange) ++changes;
                return false;
            }
        } styleObserver;
        view->installEventFilter(&styleObserver);
        const int matches = filter->matchCount();
        for (int i = 0; i < 3; ++i) {
            add->click();
            QPointer<PortPanel> temporary = qobject_cast<PortPanel *>(stack->currentWidget());
            QVERIFY(temporary && temporary.data() != active);
            auto *fields = temporary->findChild<QTableWidget *>("fields");
            auto *removeField = temporary->findChild<QPushButton *>("removeFieldButton");
            QVERIFY(fields && removeField);
            QVERIFY(addFirstManualField(*temporary));
            const int row = fields->rowCount() - 1;
            QPointer<QWidget> offset = fields->cellWidget(row, 1);
            QPointer<QWidget> type = fields->cellWidget(row, 2);
            QPointer<QWidget> length = fields->cellWidget(row, 3);
            QVERIFY(offset && type && length);
            fields->setCurrentCell(row, 0);
            removeField->click();
            QCOMPARE(fields->rowCount(), row);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QVERIFY(!offset && !type && !length);
            remove->click();
            QVERIFY(!temporary);
            QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(active));
        }
        QVERIFY(active->isOpen());
        QCOMPARE(query->text(), QStringLiteral("RX"));
        QTRY_VERIFY(filter->matchCount() > matches);
        QTRY_VERIFY(!view->extraSelections().isEmpty());
        QCOMPARE(styleObserver.changes, 0);
    }
    void freshWindowIgnoresLegacySession() {
        QSettings legacy;
        const auto cleanup = qScopeGuard([&legacy] {
            legacy.remove(QStringLiteral("session"));
            legacy.remove(QStringLiteral("window"));
        });
        QWidget maximized;
        maximized.setWindowState(Qt::WindowMaximized);
        const auto oldGeometry = maximized.saveGeometry();
        const QString oldPort = QStringLiteral("COM65501");
        legacy.setValue(QStringLiteral("window/geometry"), oldGeometry);
        legacy.beginWriteArray(QStringLiteral("session/channels"), 1);
        legacy.setArrayIndex(0);
        legacy.setValue(QStringLiteral("port"), oldPort);
        legacy.setValue(QStringLiteral("displayFormat"), 0);
        legacy.endArray();
        legacy.setValue(QStringLiteral("session/currentChannel"), 0);
        legacy.sync();
        const QStringList oldKeys = legacy.allKeys();

        for (int launch = 0; launch < 2; ++launch) {
            MainWindow window;
            window.show();
            auto *list = window.findChild<QListWidget *>("channelList");
            auto *add = window.findChild<QPushButton *>("primary");
            QVERIFY(list && add);
            QCOMPARE(list->count(), 0);
            QVERIFY(!window.isMaximized());

            add->click();
            auto *panel = window.findChild<PortPanel *>();
            QVERIFY(panel);
            QVERIFY(panel->portName().isEmpty());
            QVERIFY(!panel->isOpen());
            auto *display = panel->findChild<QComboBox *>("displayFormat");
            auto *port = panel->findChild<QComboBox *>("portSelector");
            QVERIFY(display && port);
            QCOMPARE(display->currentText(), QStringLiteral("UTF-8"));
            port->setEditText(QStringLiteral("COM65502"));
            display->setCurrentText(QStringLiteral("HEX"));
            add->click();
            QVERIFY(window.close());
        }

        legacy.sync();
        QCOMPARE(legacy.allKeys(), oldKeys);
        QCOMPARE(legacy.value(QStringLiteral("window/geometry")).toByteArray(), oldGeometry);
        QCOMPARE(legacy.beginReadArray(QStringLiteral("session/channels")), 1);
        legacy.setArrayIndex(0);
        QCOMPARE(legacy.value(QStringLiteral("port")).toString(), oldPort);
        legacy.endArray();
    }

    void sendHistoryAndQuickCommands() {
        QSettings legacy;
        const QString oldCommandKey = QStringLiteral("quickCommands/1/text");
        legacy.setValue(QStringLiteral("quickCommands/size"), 1);
        legacy.setValue(oldCommandKey, QStringLiteral("AT+OLD"));
        const auto removeFixture = qScopeGuard([&] { legacy.remove(QStringLiteral("quickCommands")); });
        QVERIFY(ui::QuickCommands{}.commands().isEmpty());
        const auto clearCommands = [] {
            while (!ui::quickCommands().commands().isEmpty()) ui::quickCommands().removeAt(0);
        };
        clearCommands();
        const auto cleanup = qScopeGuard(clearCommands);
        PortPanel panel(1);
        panel.resize(900, 700);
        panel.show();
        auto *send = panel.findChild<QLineEdit *>("sendInput");
        auto *quick = panel.findChild<QPushButton *>("quickCommandsButton");
        auto *menu = panel.findChild<QMenu *>("quickCommandsMenu");
        QVERIFY(send && quick && menu);
        QVERIFY(quick->isVisible() && !quick->toolTip().isEmpty());

        // With no history the keys leave the text alone.
        send->setText(QStringLiteral("draft"));
        QTest::keyClick(send, Qt::Key_Up);
        QCOMPARE(send->text(), QStringLiteral("draft"));
        panel.recordSendHistory(QStringLiteral("AT"));
        panel.recordSendHistory(QStringLiteral("AT+GMR"));
        panel.recordSendHistory(QStringLiteral("AT+GMR"));
        panel.recordSendHistory(QString());
        panel.recordSendHistory(QStringLiteral("AT+RST"));
        QTest::keyClick(send, Qt::Key_Up);
        QCOMPARE(send->text(), QStringLiteral("AT+RST"));
        QTest::keyClick(send, Qt::Key_Up);
        QCOMPARE(send->text(), QStringLiteral("AT+GMR"));
        QTest::keyClick(send, Qt::Key_Up);
        // The repeated command was stored once.
        QCOMPARE(send->text(), QStringLiteral("AT"));
        QTest::keyClick(send, Qt::Key_Up);
        QCOMPARE(send->text(), QStringLiteral("AT"));
        QTest::keyClick(send, Qt::Key_Down);
        QCOMPARE(send->text(), QStringLiteral("AT+GMR"));
        QTest::keyClick(send, Qt::Key_Down);
        QTest::keyClick(send, Qt::Key_Down);
        // Past the newest entry the unsent text comes back.
        QCOMPARE(send->text(), QStringLiteral("draft"));
        QTest::keyClick(send, Qt::Key_Down);
        QCOMPARE(send->text(), QStringLiteral("draft"));
        // The box keeps the text just sent, so Up skips to the one before it.
        send->setText(QStringLiteral("AT+RST"));
        QTest::keyClick(send, Qt::Key_Up);
        QCOMPARE(send->text(), QStringLiteral("AT+GMR"));

        // Only the newest entries are kept.
        for (int i = 0; i < PortPanel::SendHistoryLimit + 10; ++i)
            panel.recordSendHistory(QStringLiteral("cmd %1").arg(i));
        send->clear();
        for (int i = 0; i < PortPanel::SendHistoryLimit + 20; ++i) QTest::keyClick(send, Qt::Key_Up);
        QCOMPARE(send->text(), QStringLiteral("cmd 10"));

        // Quick commands keep the send format and line ending.
        QComboBox *sendFormat = nullptr, *lineEnding = nullptr;
        for (auto *box : panel.findChildren<QComboBox *>()) {
            if (box->accessibleName() == QStringLiteral("发送格式")) sendFormat = box;
            else if (box->accessibleName() == QStringLiteral("追加换行")) lineEnding = box;
        }
        QVERIFY(sendFormat && lineEnding);
        const auto addAction = [menu]() -> QAction * {
            emit menu->aboutToShow();
            return menu->findChild<QAction *>("quickCommandAdd");
        };
        send->clear();
        QVERIFY(addAction() && !addAction()->isEnabled());
        send->setText(QStringLiteral("01 03 00 00 00 0A C5 CD"));
        sendFormat->setCurrentIndex(1);
        lineEnding->setCurrentIndex(0);
        QVERIFY(addAction()->isEnabled());
        addAction()->trigger();
        QCOMPARE(ui::quickCommands().commands().size(), 1);
        // The same text with other settings is a different command.
        QVERIFY(!addAction()->isEnabled());
        send->setText(QStringLiteral("AT&W"));
        sendFormat->setCurrentIndex(0);
        lineEnding->setCurrentIndex(1);
        addAction()->trigger();
        QCOMPARE(ui::quickCommands().commands().size(), 2);
        QCOMPARE(legacy.value(oldCommandKey).toString(), QStringLiteral("AT+OLD"));
        QCOMPARE(ui::quickCommands().commands().at(0),
                 (ui::QuickCommand{QStringLiteral("01 03 00 00 00 0A C5 CD"), 1, 0}));
        QCOMPARE(ui::quickCommands().commands().at(1), (ui::QuickCommand{QStringLiteral("AT&W"), 0, 1}));

        // Another channel sees the same list; choosing fills the box only.
        PortPanel other(2);
        auto *otherSend = other.findChild<QLineEdit *>("sendInput");
        auto *otherMenu = other.findChild<QMenu *>("quickCommandsMenu");
        auto *otherToggle = other.findChild<QPushButton *>("toggleSendOptionsButton");
        QVERIFY(otherSend && otherMenu && otherToggle);
        QTest::keyClick(otherSend, Qt::Key_Up);
        QVERIFY(otherSend->text().isEmpty());
        emit otherMenu->aboutToShow();
        QVERIFY(otherMenu->actions().size() >= 5);
        QVERIFY(otherMenu->actions().at(0)->text().contains(QStringLiteral("HEX")));
        QVERIFY(otherMenu->actions().at(1)->text().contains(QStringLiteral("AT&&W")));
        QVERIFY(otherMenu->actions().at(1)->text().contains(QStringLiteral("CRLF")));
        otherMenu->actions().at(0)->trigger();
        QCOMPARE(otherSend->text(), QStringLiteral("01 03 00 00 00 0A C5 CD"));
        QVERIFY2(otherToggle->text().startsWith(QStringLiteral("HEX / 无换行")), qPrintable(otherToggle->text()));
        emit otherMenu->aboutToShow();
        otherMenu->actions().at(1)->trigger();
        QCOMPARE(otherSend->text(), QStringLiteral("AT&W"));
        QVERIFY2(otherToggle->text().startsWith(QStringLiteral("UTF-8 / CRLF")), qPrintable(otherToggle->text()));
        QCOMPARE(other.txBytes(), quint64(0));

        auto *removeMenu = otherMenu->findChild<QMenu *>("quickCommandsRemoveMenu");
        QVERIFY(removeMenu && removeMenu->isEnabled());
        emit otherMenu->aboutToShow();
        QCOMPARE(removeMenu->actions().size(), 2);
        removeMenu->actions().at(0)->trigger();
        QCOMPARE(ui::quickCommands().commands().size(), 1);
        QCOMPARE(ui::quickCommands().commands().at(0).text, QStringLiteral("AT&W"));
        emit otherMenu->aboutToShow();
        removeMenu->actions().at(0)->trigger();
        emit otherMenu->aboutToShow();
        QVERIFY(!removeMenu->isEnabled());
        QVERIFY(ui::quickCommands().commands().isEmpty());
        QCOMPARE(legacy.value(oldCommandKey).toString(), QStringLiteral("AT+OLD"));
    }

    void portListFollowsDropdownAndDeviceChanges() {
        QList<PortPanel::PortEntry> ports{{QStringLiteral("COM65601"), QStringLiteral("测试设备 A"), QStringLiteral("测试设备 A")}};
        int enumerations = 0;
        PortPanel::setPortLister([&] { ++enumerations; return ports; });
        const auto restoreLister = qScopeGuard([] { PortPanel::setPortLister({}); });
        struct Window : MainWindow { using MainWindow::nativeEvent; } window;
        window.resize(1200, 760);
        window.show();
        auto *add = window.findChild<QPushButton *>("primary");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        auto *rescan = window.findChild<QTimer *>("portRescanTimer");
        QVERIFY(add && stack && rescan);
        QVERIFY(rescan->isSingleShot());
        QCOMPARE(rescan->interval(), 300);
        add->click();
        auto *first = qobject_cast<PortPanel *>(stack->currentWidget());
        add->click();
        auto *second = qobject_cast<PortPanel *>(stack->currentWidget());
        add->click();
        auto *third = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(first && second && third);
        auto *firstPort = first->findChild<QComboBox *>("portSelector");
        auto *secondPort = second->findChild<QComboBox *>("portSelector");
        auto *thirdPort = third->findChild<QComboBox *>("portSelector");
        QVERIFY(firstPort && secondPort && thirdPort);
        QCOMPARE(thirdPort->count(), 1);
        third->findChild<QPushButton *>("toggleInspectorButton")->setChecked(true);
        QCoreApplication::processEvents();
        QVERIFY(thirdPort->isVisible());

        // A device plugged in later appears when the dropdown is opened.
        ports.append({QStringLiteral("COM65602"), QStringLiteral("测试设备 B"), QStringLiteral("测试设备 B")});
        thirdPort->showPopup();
        QCOMPARE(thirdPort->count(), 2);
        QCOMPARE(thirdPort->itemText(1), QStringLiteral("COM65602"));
        QCOMPARE(thirdPort->model()->index(1, 1).data().toString(), QStringLiteral("测试设备 B"));
        thirdPort->hidePopup();
        // Opening it again with the same ports leaves the list as it is.
        QSignalSpy resets(thirdPort->model(), &QAbstractItemModel::rowsRemoved);
        thirdPort->showPopup();
        thirdPort->hidePopup();
        QCOMPARE(resets.size(), 0);
        QCOMPARE(firstPort->count(), 1);

#ifdef Q_OS_WIN
        // A channel that is connecting or connected has its selector disabled
        // and must be left alone; the others follow the device change.
        firstPort->setEditText(QStringLiteral("COM65601"));
        firstPort->setEnabled(false);
        secondPort->setEditText(QStringLiteral("COM65777"));
        ports.removeFirst();
        ports.append({QStringLiteral("COM65603"), QStringLiteral("测试设备 C"), QStringLiteral("测试设备 C")});
        MSG message{};
        message.message = WM_DEVICECHANGE;
        message.wParam = DBT_DEVNODES_CHANGED;
        qintptr result = 0;
        const int before = enumerations;
        // Windows sends a burst of these for one plug; it is handled once.
        for (int i = 0; i < 5; ++i) window.nativeEvent(QByteArrayLiteral("windows_generic_MSG"), &message, &result);
        QVERIFY(rescan->isActive());
        QCOMPARE(enumerations, before);
        QCOMPARE(secondPort->count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(secondPort->count(), 2, 2000);
        // One enumeration serves every channel.
        QCOMPARE(enumerations, before + 1);
        QCOMPARE(secondPort->itemText(0), QStringLiteral("COM65602"));
        QCOMPARE(secondPort->itemText(1), QStringLiteral("COM65603"));
        // A typed port name survives the refresh.
        QCOMPARE(second->portName(), QStringLiteral("COM65777"));
        QCOMPARE(thirdPort->count(), 2);
        QCOMPARE(thirdPort->itemText(1), QStringLiteral("COM65603"));
        QCOMPARE(firstPort->count(), 1);
        QCOMPARE(firstPort->itemText(0), QStringLiteral("COM65601"));
        QCOMPARE(first->portName(), QStringLiteral("COM65601"));

        const auto deviceChange = [&] {
            window.nativeEvent(QByteArrayLiteral("windows_generic_MSG"), &message, &result);
            // Fire the settle delay now instead of waiting for it.
            rescan->stop();
            QMetaObject::invokeMethod(rescan, "timeout", Qt::DirectConnection);
        };
        // While the port box is being edited, a device change leaves it alone:
        // text, cursor and list stay as they are.
        window.activateWindow();
        auto *editor = thirdPort->lineEdit();
        editor->setFocus();
        QTRY_VERIFY(editor->hasFocus());
        editor->setText(QStringLiteral("COM6577"));
        editor->setCursorPosition(3);
        ports.append({QStringLiteral("COM65604"), QStringLiteral("测试设备 D"), QStringLiteral("测试设备 D")});
        int counted = enumerations;
        deviceChange();
        QCOMPARE(enumerations, counted + 1);
        QCOMPARE(secondPort->count(), 3);
        QCOMPARE(thirdPort->count(), 2);
        QCOMPARE(editor->text(), QStringLiteral("COM6577"));
        QCOMPARE(editor->cursorPosition(), 3);
        QTest::keyClicks(editor, QStringLiteral("9"));
        QCOMPARE(editor->text(), QStringLiteral("COM96577"));
        // Typing is over: the list catches up and the typed name stays.
        auto *thirdSend = third->findChild<QLineEdit *>("sendInput");
        QVERIFY(thirdSend);
        thirdSend->setFocus();
        QTRY_COMPARE(thirdPort->count(), 3);
        QCOMPARE(thirdPort->itemText(2), QStringLiteral("COM65604"));
        QCOMPARE(third->portName(), QStringLiteral("COM96577"));
        // No channel can take a new list (all connecting or connected):
        // the ports are not enumerated at all.
        secondPort->setEnabled(false);
        thirdPort->setEnabled(false);
        counted = enumerations;
        deviceChange();
        QCOMPARE(enumerations, counted);
        secondPort->setEnabled(true);
        thirdPort->setEnabled(true);
        // The toolbar button enumerates once for all channels too.
        auto *refreshButton = window.findChild<QPushButton *>("refreshPortsButton");
        QVERIFY(refreshButton);
        ports.removeLast();
        refreshButton->click();
        QCOMPARE(enumerations, counted + 1);
        QCOMPARE(secondPort->count(), 2);
        QCOMPARE(thirdPort->count(), 2);
        // Other device messages do not trigger a rescan.
        message.wParam = DBT_QUERYCHANGECONFIG;
        window.nativeEvent(QByteArrayLiteral("windows_generic_MSG"), &message, &result);
        QVERIFY(!rescan->isActive());
#endif
    }

    void smallWindowKeepsSendBarVisible() {
        MainWindow window;
        QVERIFY(window.minimumWidth() <= 860 && window.minimumHeight() <= 520);
        if (const auto *screen = QGuiApplication::primaryScreen()) {
            // The initial size never exceeds the screen.
            const QSize available = screen->availableGeometry().size();
            QVERIFY(window.width() <= available.width() && window.height() <= available.height());
        }
        const QSize compact(860, 520);
        window.resize(compact);
        window.show();
        QTest::qWait(50);
        QCOMPARE(window.size(), compact);
        auto *add = window.findChild<QPushButton *>("primary");
        QVERIFY(add);
        add->click();
        auto *panel = window.findChild<PortPanel *>();
        QVERIFY(panel);
        auto *send = panel->findChild<QLineEdit *>("sendInput");
        auto *sendButton = panel->findChild<QPushButton *>("sendButton");
        auto *quick = panel->findChild<QPushButton *>("quickCommandsButton");
        auto *sendOptions = panel->findChild<QPushButton *>("toggleSendOptionsButton");
        auto *composer = panel->findChild<QWidget *>("sendComposer");
        auto *header = panel->findChild<QWidget *>("sessionHeader");
        auto *connectButton = panel->findChild<QPushButton *>("connectButton");
        auto *toggle = panel->findChild<QPushButton *>("toggleInspectorButton");
        auto *inspector = panel->findChild<QWidget *>("connectionInspector");
        auto *inspectorTabs = panel->findChild<QTabWidget *>("inspectorTabs");
        auto *receive = panel->findChild<QPlainTextEdit *>("receiveView");
        auto *notice = panel->findChild<QLabel *>("notice");
        auto *selector = panel->findChild<QComboBox *>("portSelector");
        auto *apply = panel->findChild<QPushButton *>("applyProtocol");
        QVERIFY(send && sendButton && quick && sendOptions && composer && header && connectButton && toggle
                && inspector && inspectorTabs && receive && notice && selector && apply);
        const auto area = [&window](QWidget *widget) {
            return QRect(widget->mapTo(&window, QPoint(0, 0)), widget->size());
        };
        // Fully inside the window and not covered by another widget.
        const auto usable = [&window, &area](QWidget *widget) {
            if (!widget->isVisible() || widget->size().isEmpty() || !window.rect().contains(area(widget))) return false;
            QWidget *top = window.childAt(area(widget).center());
            return top && (top == widget || widget->isAncestorOf(top));
        };
        const auto sendBarUsable = [&] {
            return usable(send) && usable(sendButton) && usable(quick) && usable(sendOptions)
                && usable(connectButton) && usable(toggle) && send->width() >= 120;
        };
        QCoreApplication::processEvents();
        auto *rail = window.findChild<QWidget *>("workspaceSidebar");
        auto *commandBar = window.findChild<QWidget *>("workspaceCommandBar");
        QVERIFY(rail && commandBar);
        QCOMPARE(area(commandBar).width(), window.centralWidget()->width());
        QCOMPARE(area(commandBar).top(), area(window.centralWidget()).top());
        QVERIFY(area(rail).top() > area(commandBar).bottom());
        auto *remove = rail->findChild<QPushButton *>("removeChannelButton");
        QVERIFY(remove && usable(remove));
        int previousRight = -1;
        QVERIFY(!commandBar->findChild<QPushButton *>("exportChannelLogButton"));
        for (const char *name : {"primary", "refreshPortsButton", "disconnectAllButton", "markChannelsButton", "markMenuButton", "mcpStatus", "paletteButton",
                                 "themeToggleButton", "languageButton", "moreMenuButton"}) {
            auto *action = commandBar->findChild<QPushButton *>(name);
            QVERIFY2(action && usable(action), name);
            QVERIFY2(area(action).left() > previousRight, name);
            previousRight = area(action).right();
        }
        auto *language = commandBar->findChild<QPushButton *>("languageButton");
        QCOMPARE(language->text(), QStringLiteral("中文"));
        QVERIFY(sendBarUsable());
        QVERIFY(usable(receive));
        QVERIFY(!notice->isVisible());
        auto *clear = panel->findChild<QPushButton *>("clearView");
        QVERIFY(clear && usable(clear));
        clear->click();
        QTRY_VERIFY(usable(notice));
        QVERIFY(receive->height() >= 100);

        // The settings open over the log; the window does not grow and the
        // header and the send bar stay clear of them.
        toggle->click();
        QCoreApplication::processEvents();
        QVERIFY(inspector->isVisible());
        QCOMPARE(window.size(), compact);
        QVERIFY(window.rect().contains(area(inspector)));
        QVERIFY(!area(inspector).intersects(area(composer)));
        QVERIFY(!area(inspector).intersects(area(header)));
        QVERIFY(inspector->height() >= 200);
        QVERIFY(sendBarUsable());
        QVERIFY(usable(selector));
        selector->setEditText(QStringLiteral("COM100009"));
        for (const char *name : {"recordButton", "textLogButton", "saveLogButton", "clearView", "channelFullscreenButton"}) {
            auto *tool = panel->findChild<QPushButton *>(name);
            QVERIFY2(tool && tool->isEnabled() && usable(tool), name);
        }
        auto *find = panel->findChild<QPushButton *>("logFindButton");
        auto *closeFind = panel->findChild<QPushButton *>("closeFindBarButton");
        auto *query = panel->findChild<QLineEdit *>("logFilterInput");
        QVERIFY(find && closeFind && query && usable(find));
        QTest::mouseClick(window.childAt(area(find).center()), Qt::LeftButton);
        QTRY_VERIFY(usable(query) && usable(closeFind));
        QTest::mouseClick(window.childAt(area(closeFind).center()), Qt::LeftButton);
        QTRY_VERIFY(!query->isVisible());
        // The log keeps its full width underneath.
        QVERIFY(area(receive).intersects(area(inspector)));
        inspectorTabs->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QVERIFY(sendBarUsable());
        QVERIFY(window.rect().contains(area(inspector)));
        QVERIFY(apply->isVisible());
        // Expanding the send options moves the settings up with the send bar.
        sendOptions->click();
        QTRY_VERIFY(!area(inspector).intersects(area(composer)));
        QVERIFY(sendBarUsable());
        QCOMPARE(window.size(), compact);
        sendOptions->click();
        QTRY_VERIFY(sendBarUsable());

        // With room to spare the settings dock beside the log again.
        window.resize(1200, 700);
        QTRY_VERIFY(inspector->isVisible() && !area(receive).intersects(area(inspector)));
        QVERIFY(usable(receive));
        QVERIFY(sendBarUsable());
        QCOMPARE(area(inspector).right(), window.rect().right());
        window.resize(compact);
        QTRY_VERIFY(area(receive).intersects(area(inspector)));
        QVERIFY(sendBarUsable());
        toggle->click();
        QCoreApplication::processEvents();
        QVERIFY(!inspector->isVisible());
        QVERIFY(usable(receive));
    }

    void channelShortcutsWorkInFullscreen() {
        MainWindow window(true);
        window.resize(1080, 680);
        window.show();
        window.activateWindow();
        QCoreApplication::processEvents();
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        auto *sidebar = window.findChild<QWidget *>("workspaceSidebar");
        auto *add = window.findChild<QPushButton *>("primary");
        QVERIFY(list && stack && sidebar && add);
        QVERIFY(add->toolTip().contains(QStringLiteral("Ctrl+N")));
        QCOMPARE(list->count(), 3);
        list->setCurrentRow(0);
        const auto panelAt = [&window, list, stack](int row) {
            Q_UNUSED(window);
            Q_UNUSED(list);
            return qobject_cast<PortPanel *>(stack->widget(row + 1));
        };
        const auto key = [&window](Qt::Key code, Qt::KeyboardModifiers modifiers) {
            QWidget *target = QApplication::focusWidget();
            QTest::keyClick(target ? target : &window, code, modifiers);
        };
        // The focus is in the send box, as it usually is while working.
        auto *send = panelAt(0)->findChild<QLineEdit *>("sendInput");
        QVERIFY(send);
        send->setFocus();
        QTRY_VERIFY(send->hasFocus());
        key(Qt::Key_Tab, Qt::ControlModifier);
        QCOMPARE(list->currentRow(), 1);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(panelAt(1)));
        key(Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(list->currentRow(), 0);
        key(Qt::Key_PageUp, Qt::ControlModifier);
        QCOMPARE(list->currentRow(), 2);
        key(Qt::Key_PageDown, Qt::ControlModifier);
        QCOMPARE(list->currentRow(), 0);
        key(Qt::Key_3, Qt::ControlModifier);
        QCOMPARE(list->currentRow(), 2);
        key(Qt::Key_9, Qt::ControlModifier);
        QCOMPARE(list->currentRow(), 2);
        key(Qt::Key_1, Qt::ControlModifier);
        QCOMPARE(list->currentRow(), 0);

        // Connect and disconnect the current channel.
        QVERIFY(panelAt(0)->isOpen());
        QVERIFY(panelAt(0)->findChild<QPushButton *>("connectButton")->toolTip().contains(QStringLiteral("Ctrl+Shift+D")));
        key(Qt::Key_D, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(!panelAt(0)->isOpen());
        QVERIFY(panelAt(1)->isOpen());
        key(Qt::Key_D, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(panelAt(0)->isOpen());

        // Fullscreen follows the channel instead of ending.
        window.setChannelFullscreen(true);
        QTRY_VERIFY(window.isFullScreen());
        auto *firstFullscreen = panelAt(0)->findChild<QPushButton *>("channelFullscreenButton");
        auto *secondFullscreen = panelAt(1)->findChild<QPushButton *>("channelFullscreenButton");
        auto *firstComposer = panelAt(0)->findChild<QWidget *>("sendComposer");
        auto *secondComposer = panelAt(1)->findChild<QWidget *>("sendComposer");
        auto *secondContext = panelAt(1)->findChild<QLabel *>("focusContext");
        auto *secondReceive = panelAt(1)->findChild<QPlainTextEdit *>("receiveView");
        QVERIFY(firstFullscreen && secondFullscreen && firstComposer && secondComposer && secondContext && secondReceive);
        QVERIFY(firstFullscreen->isChecked());
        QVERIFY(!sidebar->isVisible());
        key(Qt::Key_Tab, Qt::ControlModifier);
        QCOMPARE(list->currentRow(), 1);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(panelAt(1)));
        QVERIFY(window.isFullScreen());
        QVERIFY(!sidebar->isVisible());
        QVERIFY(secondFullscreen->isChecked());
        QVERIFY(!firstFullscreen->isChecked());
        QVERIFY(secondReceive->isVisible());
        QVERIFY(!secondComposer->isVisible());
        QVERIFY(secondContext->isVisible() && secondContext->text().contains(QStringLiteral("DEMO2")));
        // The channel left behind has its normal layout back.
        QVERIFY(!firstComposer->isHidden());
        key(Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(list->currentRow(), 0);
        QVERIFY(window.isFullScreen() && firstFullscreen->isChecked() && !secondFullscreen->isChecked());
        key(Qt::Key_2, Qt::ControlModifier);
        QVERIFY(window.isFullScreen() && secondFullscreen->isChecked());
        // Esc leaves fullscreen on the channel now shown.
        secondReceive->setFocus();
        QTest::keyClick(secondReceive, Qt::Key_Escape);
        QTRY_VERIFY(!window.isFullScreen());
        QVERIFY(sidebar->isVisible());
        QVERIFY(!secondFullscreen->isChecked());
        QVERIFY(secondComposer->isVisible());
        QCOMPARE(list->currentRow(), 1);

        key(Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(list->count(), 4);
        QCOMPARE(list->currentRow(), 3);
    }
    void shrinkingWindowWithSettingsOpenInEveryChannel() {
        // The settings of all channels are open and docked; shrinking the
        // window moves them over the log while the layout is being applied.
        MainWindow window(true);
        window.resize(1360, 820);
        window.show();
        QCoreApplication::processEvents();
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        QVERIFY(list && stack);
        for (auto *button : window.findChildren<QPushButton *>("toggleInspectorButton")) button->setChecked(true);
        window.resize(900, 560);
        QTest::qWait(50);
        for (int row = 0; row < list->count(); ++row) {
            list->setCurrentRow(row);
            QCoreApplication::processEvents();
            auto *panel = qobject_cast<PortPanel *>(stack->currentWidget());
            QVERIFY(panel);
            auto *inspector = panel->findChild<QWidget *>("connectionInspector");
            auto *composer = panel->findChild<QWidget *>("sendComposer");
            auto *sendButton = panel->findChild<QPushButton *>("sendButton");
            QVERIFY(inspector && composer && sendButton);
            QTRY_VERIFY(inspector->isVisible());
            QTRY_VERIFY(inspector->geometry().bottom() < composer->mapTo(panel, QPoint(0, 0)).y());
            QCOMPARE(inspector->geometry().right(), panel->rect().right());
            const QPoint center = sendButton->mapTo(&window, sendButton->rect().center());
            QVERIFY(window.rect().contains(center));
            QCOMPARE(window.childAt(center), static_cast<QWidget *>(sendButton));
        }
        window.resize(1360, 820);
        QTest::qWait(50);
        auto *panel = qobject_cast<PortPanel *>(stack->currentWidget());
        auto *receive = panel->findChild<QPlainTextEdit *>("receiveView");
        auto *inspector = panel->findChild<QWidget *>("connectionInspector");
        QTRY_VERIFY(receive->mapTo(panel, QPoint(receive->width(), 0)).x() <= inspector->geometry().left());
    }
    void channelRemovalKeepsUniqueIds() {
        MainWindow window;
        window.show();
        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        auto *empty = window.findChild<QWidget *>("emptyChannelPage");
        auto *add = window.findChild<QPushButton *>("primary");
        auto *remove = window.findChild<QPushButton *>("removeChannelButton");
        auto *disconnectAll = window.findChild<QPushButton *>("disconnectAllButton");
        auto *sidebar = window.findChild<QWidget *>("workspaceSidebar");
        QVERIFY(list && stack && empty && add && remove && disconnectAll && sidebar);
        QCOMPARE(list->count(), 0);
        QVERIFY(!remove->isEnabled());
        add->click();
        QPointer<PortPanel> first = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(first);
        add->click();
        QPointer<PortPanel> second = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(second && second != first);
        QCOMPARE(list->count(), 2);
        QCOMPARE(list->currentRow(), 1);
        list->setCurrentRow(0);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(first.data()));
        remove->click();
        QVERIFY(first.isNull());
        QVERIFY(second);
        QCOMPARE(list->count(), 1);
        QCOMPARE(list->currentRow(), 0);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(second.data()));
        QVERIFY(remove->isEnabled());

        add->click();
        QPointer<PortPanel> third = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(third && third != second);
        QCOMPARE(list->count(), 2);
        QVERIFY(list->item(0)->text().startsWith(QStringLiteral("通道 2")));
        QVERIFY(list->item(1)->text().startsWith(QStringLiteral("通道 3")));
        list->setCurrentRow(0);
        remove->click();
        QVERIFY(second.isNull());
        QVERIFY(third);
        QCOMPARE(list->count(), 1);
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(third.data()));

        remove->click();
        QVERIFY(third.isNull());
        QCOMPARE(window.findChildren<PortPanel *>().size(), 0);
        QCOMPARE(list->count(), 0);
        QCOMPARE(list->currentRow(), -1);
        QCOMPARE(stack->count(), 1);
        QCOMPARE(stack->currentWidget(), empty);
        QVERIFY(!remove->isEnabled());
        QVERIFY(!disconnectAll->isEnabled());
        QCoreApplication::processEvents();
        QVERIFY(empty->isVisible());

        // Empty workspaces and unconfigured channels cannot start fullscreen.
        window.setChannelFullscreen(true);
        QCoreApplication::processEvents();
        QVERIFY(!window.isFullScreen());
        QVERIFY(sidebar->isVisible());
        QCOMPARE(stack->currentWidget(), empty);
        add->click();
        auto *fourth = qobject_cast<PortPanel *>(stack->currentWidget());
        QVERIFY(fourth);
        QCOMPARE(list->count(), 1);
        QCOMPARE(list->currentRow(), 0);
        QVERIFY(list->item(0)->text().startsWith(QStringLiteral("通道 4")));
        auto *header = fourth->findChild<QWidget *>("sessionHeader");
        auto *receive = fourth->findChild<QPlainTextEdit *>("receiveView");
        auto *fullscreen = fourth->findChild<QPushButton *>("channelFullscreenButton");
        auto *port = fourth->findChild<QComboBox *>("portSelector");
        QVERIFY(header && receive && fullscreen && port);
        QCoreApplication::processEvents();
        QVERIFY(header->isVisible());
        QVERIFY(receive->isVisible());
        QVERIFY(fullscreen->isVisible() && !fullscreen->isEnabled());
        window.setChannelFullscreen(true);
        QVERIFY(!window.isFullScreen());
        port->setEditText(QStringLiteral("COM65409"));
        QVERIFY(fullscreen->isEnabled());
        QVERIFY(!fourth->isOpen());
        QTest::mouseClick(fullscreen, Qt::LeftButton);
        QTRY_VERIFY(window.isFullScreen());
        QTest::mouseClick(fullscreen, Qt::LeftButton);
        QTRY_VERIFY(!window.isFullScreen() && sidebar->isVisible());
        QVERIFY(header->isVisible());
    }
    void frameInspectorReflowsWithTheSelectedFrame() {
        PortPanel panel(1);
        panel.resize(1160, 650);
        panel.showPreviewPage(true);
        panel.show();
        auto *split = panel.findChild<QSplitter *>("frameInspectorSplit");
        auto *frames = panel.findChild<QTableWidget *>("frames");
        auto *fields = panel.findChild<QTableWidget *>("fields");
        auto *channel = panel.findChild<ms::SerialChannel *>();
        QVERIFY(split && frames && fields && channel);
        QTRY_COMPARE(split->orientation(), Qt::Horizontal);
        QVERIFY(split->handle(1)->isVisible());
        QVERIFY(addFirstManualField(panel));

        ms::ReceiveBatch batch;
        ms::ParsedFrame first, second;
        first.sequence = 1;
        first.data = QByteArray(1, char(42));
        second.sequence = 2;
        second.data = QByteArray(1, char(97));
        batch.frames = {first, second};
        batch.frameCount = 2;
        batch.rxBytes = 2;
        emit channel->received(batch);
        QTRY_COMPARE(frames->rowCount(), 2);
        frames->selectRow(0);
        QCOMPARE(fields->item(0, 4)->text(), QStringLiteral("42"));

        panel.resize(750, 650);
        QTRY_COMPARE(split->orientation(), Qt::Vertical);
        QCOMPARE(frames->currentRow(), 0);
        QCOMPARE(fields->item(0, 4)->text(), QStringLiteral("42"));
        panel.resize(1160, 650);
        QTRY_COMPARE(split->orientation(), Qt::Horizontal);
        QCOMPARE(frames->currentRow(), 0);
        QVERIFY(frames->isVisible() && fields->isVisible());
    }

    void selectedFrameUtf8TextFollowsNavigationAndSurvivesEviction() {
        PortPanel panel(1);
        panel.resize(1160, 650);
        panel.showPreviewPage(true);
        panel.show();
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *frames = panel.findChild<QTableWidget *>("frames");
        auto *fields = panel.findChild<QTableWidget *>("fields");
        auto *preview = panel.findChild<QPlainTextEdit *>("frameUtf8Preview");
        auto *previous = panel.findChild<QPushButton *>("previousFrameButton");
        auto *next = panel.findChild<QPushButton *>("nextFrameButton");
        QVERIFY(channel && frames && fields && preview && previous && next);
        QVERIFY(preview->isReadOnly() && preview->toPlainText().isEmpty());
        QVERIFY(!previous->isEnabled() && !next->isEnabled());

        ms::ReceiveBatch batch;
        ms::ParsedFrame first, second;
        const QString longLog = QString(256, u'x') + QStringLiteral("\n完成 OK");
        const QString prefix = QStringLiteral("头|");
        const QString field = QStringLiteral("温度 OK");
        const QString log = prefix + field + QStringLiteral("\nDone");
        first.sequence = 1;
        first.data = longLog.toUtf8();
        second.sequence = 2;
        second.data = log.toUtf8();
        batch.frames = {first, second};
        batch.frameCount = 2;
        batch.rxBytes = first.data.size() + second.data.size();
        emit channel->received(batch);
        QTRY_COMPARE(frames->rowCount(), 2);
        auto *cell = frames->item(1, 0);
        QVERIFY(cell);
        QTest::mouseClick(frames->viewport(), Qt::LeftButton, Qt::NoModifier, frames->visualItemRect(cell).center());
        QCOMPARE(preview->toPlainText(), log);
        QVERIFY(previous->isEnabled() && !next->isEnabled());

        QVERIFY(addFirstManualField(panel));
        auto *offset = qobject_cast<QSpinBox *>(fields->cellWidget(0, 1));
        auto *type = qobject_cast<QComboBox *>(fields->cellWidget(0, 2));
        auto *length = qobject_cast<QSpinBox *>(fields->cellWidget(0, 3));
        QVERIFY(offset && type && length);
        const int utf8 = type->findText(QStringLiteral("UTF-8"));
        QVERIFY(utf8 >= 0);
        type->setCurrentIndex(utf8);
        offset->setValue(prefix.toUtf8().size());
        length->setValue(field.toUtf8().size());
        QCOMPARE(fields->item(0, 4)->text(), field);

        previous->click();
        QCOMPARE(frames->currentRow(), 0);
        QCOMPARE(preview->toPlainText(), longLog);
        QVERIFY(!previous->isEnabled() && next->isEnabled());
        next->click();
        QCOMPARE(frames->currentRow(), 1);
        QCOMPARE(preview->toPlainText(), log);
        QCOMPARE(fields->item(0, 4)->text(), field);

        // Roll the entire live window while the user is reading frame 2.
        batch.frames.clear();
        for (quint64 sequence = 3; sequence <= 503; ++sequence) {
            ms::ParsedFrame frame;
            frame.sequence = sequence;
            frame.data = "Frame " + QByteArray::number(sequence);
            batch.rxBytes += frame.data.size();
            batch.frames.append(frame);
        }
        batch.frameCount = 503;
        emit channel->received(batch);
        QTRY_COMPARE(frames->rowCount(), 501);
        QCOMPARE(frames->item(500, 0)->text(), QStringLiteral("503"));
        QCOMPARE(frames->currentRow(), 0);
        QCOMPARE(frames->item(0, 0)->text(), QStringLiteral("2"));
        QCOMPARE(preview->toPlainText(), log);
        QCOMPARE(fields->item(0, 4)->text(), field);
        QVERIFY(!previous->isEnabled() && next->isEnabled());
        next->click();
        QVERIFY(frames->currentRow() >= 0);
        QCOMPARE(frames->item(frames->currentRow(), 0)->text(), QStringLiteral("4"));
        QCOMPARE(preview->toPlainText(), QStringLiteral("Frame 4"));
    }

    void selectedUtf8TextCreatesAFieldAtItsOriginalByteOffset() {
        PortPanel panel(1);
        panel.resize(750, 650);
        panel.showPreviewPage(true);
        panel.show();
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *preview = panel.findChild<QPlainTextEdit *>("frameUtf8Preview");
        auto *fields = panel.findChild<QTableWidget *>("fields");
        auto *toggle = panel.findChild<QPushButton *>("toggleFrameFieldsButton");
        auto *fromSelection = panel.findChild<QPushButton *>("addSelectionFieldButton");
        auto *remove = panel.findChild<QPushButton *>("removeFieldButton");
        QVERIFY(channel && preview && fields && toggle && fromSelection && remove);
        QVERIFY(preview->isVisible() && toggle->isVisible() && !toggle->isChecked());
        QVERIFY(!fields->isVisible());
        QCOMPARE(fields->rowCount(), 0);
        QVERIFY(!fromSelection->isEnabled());

        // The same word appears twice. The CRLF and emoji before the second
        // occurrence make its document position differ from its byte offset.
        const QString word = QStringLiteral("温度");
        ms::ParsedFrame frame;
        frame.sequence = 23;
        frame.data = (word + QStringLiteral(" OK\r\n\U0001F600 ") + word).toUtf8();
        ms::ReceiveBatch batch;
        batch.frames = {frame};
        batch.frameCount = 1;
        batch.rxBytes = frame.data.size();
        emit channel->received(batch);
        QTRY_COMPARE(preview->toPlainText(), word + QStringLiteral(" OK\n\U0001F600 ") + word);
        QVERIFY(!fromSelection->isEnabled());
        QTextCursor cursor = preview->textCursor();
        cursor.movePosition(QTextCursor::End);
        cursor.setPosition(cursor.position() - int(word.size()), QTextCursor::KeepAnchor);
        preview->setTextCursor(cursor);
        QTRY_VERIFY(fromSelection->isVisible() && fromSelection->isEnabled());
        QTest::mouseClick(fromSelection, Qt::LeftButton);
        QTRY_VERIFY(toggle->isChecked() && fields->isVisible());
        QCOMPARE(fields->rowCount(), 1);
        QCOMPARE(fields->currentRow(), 0);
        auto *offset = qobject_cast<QSpinBox *>(fields->cellWidget(0, 1));
        auto *type = qobject_cast<QComboBox *>(fields->cellWidget(0, 2));
        auto *length = qobject_cast<QSpinBox *>(fields->cellWidget(0, 3));
        QVERIFY(offset && type && length);
        QCOMPARE(type->currentData().toInt(), int(ms::FieldType::Utf8));
        QCOMPARE(offset->value(), int(frame.data.lastIndexOf(word.toUtf8())));
        QCOMPARE(length->value(), int(word.toUtf8().size()));
        QCOMPARE(fields->item(0, 4)->text(), word);

        auto *guide = panel.findChild<QLabel *>("frameFieldGuide");
        QVERIFY(guide && guide->isVisible());
        QVERIFY(guide->text().contains(QStringLiteral("E6 B8 A9 E5 BA A6")));
        length->setValue(length->value() + 1);
        QVERIFY(guide->text().contains(QStringLiteral("6 字节")));
        length->setValue(int(word.toUtf8().size()));

        type->setCurrentIndex(type->findData(int(ms::FieldType::UInt16LE)));
        QCOMPARE(length->value(), 2);
        QVERIFY(!length->isEnabled() || length->isReadOnly());
        type->setCurrentIndex(type->findData(int(ms::FieldType::Utf8)));
        QVERIFY(length->isEnabled() && !length->isReadOnly());
        QCOMPARE(length->value(), int(word.toUtf8().size()));
        QCOMPARE(fields->item(0, 4)->text(), word);

        QTest::mouseClick(toggle, Qt::LeftButton);
        QTRY_VERIFY(!fields->isVisible());
        QVERIFY(preview->isVisible());
        QTest::mouseClick(toggle, Qt::LeftButton);
        QTRY_VERIFY(fields->isVisible());
        QCOMPARE(fields->rowCount(), 1);
        QCOMPARE(fields->item(0, 4)->text(), word);

        const auto originalLanguage = ms::uiLanguage();
        const auto restoreLanguage = qScopeGuard([originalLanguage] { ms::setUiLanguage(originalLanguage); });
        const QString toggleCaption = toggle->accessibleName();
        const QString actionCaption = fromSelection->accessibleName();
        QVERIFY(!toggleCaption.isEmpty() && !actionCaption.isEmpty());
        ms::setUiLanguage(originalLanguage == ms::UiLanguage::Chinese ? ms::UiLanguage::English : ms::UiLanguage::Chinese);
        QTRY_VERIFY(!toggle->accessibleName().isEmpty() && toggle->accessibleName() != toggleCaption);
        QTRY_VERIFY(!fromSelection->accessibleName().isEmpty() && fromSelection->accessibleName() != actionCaption);
        QCOMPARE(fields->item(0, 4)->text(), word);
        QVERIFY(remove->isEnabled());
        remove->click();
        QCOMPARE(fields->rowCount(), 0);
        QVERIFY(!remove->isEnabled());
    }

    void binaryFrameShowsHexDumpAndCreatesHexField() {
        PortPanel panel(1);
        panel.resize(1160, 650);
        panel.showPreviewPage(true);
        panel.show();
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *frames = panel.findChild<QTableWidget *>("frames");
        auto *preview = panel.findChild<QPlainTextEdit *>("frameUtf8Preview");
        auto *fields = panel.findChild<QTableWidget *>("fields");
        auto *fromSelection = panel.findChild<QPushButton *>("addSelectionFieldButton");
        QLabel *heading = nullptr;
        for (auto *label : panel.findChildren<QLabel *>()) {
            if (label->buddy() == preview) heading = label;
        }
        QVERIFY(channel && frames && preview && fields && fromSelection && heading);

        ms::ParsedFrame binary, text;
        binary.sequence = 1;
        binary.data = QByteArray::fromHex("01030000001445c5");
        text.sequence = 2;
        text.data = QByteArray("T=21.5 OK");
        ms::ReceiveBatch batch;
        batch.frames = {binary, text};
        batch.frameCount = 2;
        batch.rxBytes = binary.data.size() + text.data.size();
        emit channel->received(batch);
        QTRY_COMPARE(frames->rowCount(), 2);

        frames->selectRow(0);
        QTRY_VERIFY(preview->property("hexDump").toBool());
        QVERIFY2(preview->toPlainText() == ms::hexDumpText(binary.data, 16)
                 || preview->toPlainText() == ms::hexDumpText(binary.data, 8), qPrintable(preview->toPlainText()));
        QVERIFY2(heading->text().contains(QStringLiteral("HEX")), qPrintable(heading->text()));
        QCOMPARE(preview->lineWrapMode(), QPlainTextEdit::NoWrap);
        QVERIFY(QFontInfo(preview->font()).fixedPitch());

        // A narrow preview switches to 8 bytes per line and back, so the
        // text column is never cut off.
        auto *split = panel.findChild<QSplitter *>("frameInspectorSplit");
        QVERIFY(split && split->orientation() == Qt::Horizontal);
        split->setSizes({900, 200});
        QTRY_COMPARE(preview->toPlainText(), ms::hexDumpText(binary.data, 8));
        split->setSizes({200, 900});
        QTRY_COMPARE(preview->toPlainText(), ms::hexDumpText(binary.data, 16));

        // Select the HEX digits of bytes 4 and 5 ("00 14").
        QTextCursor cursor = preview->textCursor();
        cursor.setPosition(6 + 3 * 4 + 1);
        cursor.setPosition(6 + 3 * 5 + 1 + 2, QTextCursor::KeepAnchor);
        preview->setTextCursor(cursor);
        QTRY_VERIFY(fromSelection->isVisible() && fromSelection->isEnabled());
        QTest::mouseClick(fromSelection, Qt::LeftButton);
        QTRY_COMPARE(fields->rowCount(), 1);
        auto *offset = qobject_cast<QSpinBox *>(fields->cellWidget(0, 1));
        auto *type = qobject_cast<QComboBox *>(fields->cellWidget(0, 2));
        auto *length = qobject_cast<QSpinBox *>(fields->cellWidget(0, 3));
        QVERIFY(offset && type && length);
        QCOMPARE(type->currentData().toInt(), int(ms::FieldType::Hex));
        QCOMPARE(offset->value(), 4);
        QCOMPARE(length->value(), 2);
        QCOMPARE(fields->item(0, 4)->text(), QStringLiteral("00 14"));
        type->setCurrentIndex(type->findData(int(ms::FieldType::UInt16BE)));
        QCOMPARE(fields->item(0, 4)->text(), QStringLiteral("20"));

        // A text frame goes back to the UTF-8 view.
        frames->selectRow(1);
        QTRY_COMPARE(preview->toPlainText(), QString::fromUtf8(text.data));
        QVERIFY(!preview->property("hexDump").toBool());
        QCOMPARE(preview->lineWrapMode(), QPlainTextEdit::WidgetWidth);
        QVERIFY2(heading->text().contains(QStringLiteral("UTF-8")), qPrintable(heading->text()));
    }

    void frameTableShowsArrivalTimeAndInterval() {
        PortPanel panel(1);
        panel.resize(1160, 650);
        panel.showPreviewPage(true);
        panel.show();
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *frames = panel.findChild<QTableWidget *>("frames");
        QVERIFY(channel && frames);
        QCOMPARE(frames->columnCount(), int(PortPanel::FrameColumnCount));
        const qint64 t0 = QDateTime(QDate(2026, 12, 11), QTime(9, 30, 15, 120)).toMSecsSinceEpoch();
        const auto frame = [](quint64 sequence, qint64 at) {
            ms::ParsedFrame f;
            f.sequence = sequence;
            f.data = "x";
            f.receivedAtMs = at;
            return f;
        };
        ms::ReceiveBatch batch;
        batch.frames = {frame(1, t0), frame(2, t0 + 15), frame(3, t0 + 15)};
        batch.frameCount = 3;
        batch.rxBytes = 3;
        emit channel->received(batch);
        QTRY_COMPARE(frames->rowCount(), 3);
        // The interval carries over to the next batch.
        batch.frames = {frame(4, t0 + 12015)};
        batch.frameCount = 4;
        batch.rxBytes = 4;
        emit channel->received(batch);
        QTRY_COMPARE(frames->rowCount(), 4);
        QCOMPARE(frames->item(0, PortPanel::FrameTimeColumn)->text(), QStringLiteral("09:30:15.120"));
        QCOMPARE(frames->item(1, PortPanel::FrameTimeColumn)->text(), QStringLiteral("09:30:15.135"));
        QCOMPARE(frames->item(0, PortPanel::FrameIntervalColumn)->text(), QStringLiteral("—"));
        QCOMPARE(frames->item(1, PortPanel::FrameIntervalColumn)->text(), QStringLiteral("15 ms"));
        QCOMPARE(frames->item(2, PortPanel::FrameIntervalColumn)->text(), QStringLiteral("0 ms"));
        QCOMPARE(frames->item(3, PortPanel::FrameIntervalColumn)->text(), QStringLiteral("12.0 s"));
        QCOMPARE(frames->item(3, PortPanel::FrameSequenceColumn)->text(), QStringLiteral("4"));
        QCOMPARE(frames->item(3, PortPanel::FrameSizeColumn)->text(), QStringLiteral("1"));
        QCOMPARE(frames->item(3, PortPanel::FrameDataColumn)->text(), QStringLiteral("78"));

        // A frame without a worker time takes the time of its batch.
        batch.frames = {frame(5, 0)};
        batch.frameCount = 5;
        batch.rxBytes = 5;
        batch.receivedAtMs = t0 + 12515;
        emit channel->received(batch);
        QTRY_COMPARE(frames->rowCount(), 5);
        QCOMPARE(frames->item(4, PortPanel::FrameTimeColumn)->text(), QStringLiteral("09:30:27.635"));
        QCOMPARE(frames->item(4, PortPanel::FrameIntervalColumn)->text(), QStringLiteral("500 ms"));
    }

    void serialSettingsChangeWhileConnected() {
        struct FakePort final : QSerialPort {
            explicit FakePort(QObject *parent) : QSerialPort(parent) {}
            bool open(OpenMode mode) override { return QIODevice::open(mode); }
            void close() override { QIODevice::close(); }
        protected:
            qint64 readData(char *, qint64) override { return 0; }
            qint64 writeData(const char *, qint64 size) override { return size; }
        };
        std::atomic<int> applied{0};
        std::atomic<int> lastBaud{0};
        PortPanel::setChannelFactory([&applied, &lastBaud](QObject *parent) {
            return new ms::SerialChannel(parent,
                [](QObject *owner) -> QSerialPort * { return new FakePort(owner); },
                [](QSerialPort &port, const ms::SerialConfig &) {
                    return port.open(QIODevice::ReadWrite) ? QString() : QStringLiteral("open failed");
                },
                [&applied, &lastBaud](QSerialPort &, const ms::SerialConfig &c) {
                    ++applied;
                    lastBaud = c.baudRate;
                    return c.baudRate == 1200 ? QStringLiteral("driver refused") : QString();
                });
        });
        const auto restoreFactory = qScopeGuard([] { PortPanel::setChannelFactory({}); });
        PortPanel panel(1);
        panel.resize(1160, 650);
        panel.setInspectorVisible(true);
        panel.show();
        auto *port = panel.findChild<QComboBox *>("portSelector");
        auto *notice = panel.findChild<QLabel *>("notice");
        auto *description = panel.findChild<QLabel *>("sessionSerialDescription");
        QComboBox *baud = nullptr, *parity = nullptr;
        for (auto *box : panel.findChildren<QComboBox *>()) {
            if (box->accessibleName() == QStringLiteral("波特率")) baud = box;
            if (box->accessibleName() == QStringLiteral("校验位")) parity = box;
        }
        QVERIFY(port && notice && description && baud && parity);
        port->setEditText(QStringLiteral("COM65812"));
        panel.toggleConnection();
        QTRY_VERIFY_WITH_TIMEOUT(panel.isOpen(), 3000);
        QVERIFY(!port->isEnabled());
        QVERIFY(baud->isEnabled() && parity->isEnabled());

        const auto choose = [](QComboBox *box, const QString &text) {
            const int index = box->findText(text);
            QVERIFY(index >= 0);
            box->setCurrentIndex(index);
            emit box->activated(index);
        };
        choose(baud, QStringLiteral("9600"));
        QTRY_COMPARE_WITH_TIMEOUT(applied.load(), 1, 3000);
        QCOMPARE(lastBaud.load(), 9600);
        QTRY_VERIFY2(notice->text().contains(QStringLiteral("串口参数已更改为")), qPrintable(notice->text()));
        QVERIFY2(description->text().contains(QStringLiteral("9600")), qPrintable(description->text()));
        QVERIFY(panel.isOpen());
        // The same choice again is not sent twice.
        emit baud->activated(baud->currentIndex());
        choose(parity, parity->itemText(2));
        QTRY_COMPARE_WITH_TIMEOUT(applied.load(), 2, 3000);
        QTRY_VERIFY(description->text().contains(QStringLiteral("8E1")));

        // A refused value is reported and the controls show what is in effect.
        choose(baud, QStringLiteral("1200"));
        QTRY_VERIFY2(notice->text().contains(QStringLiteral("串口参数未更改")), qPrintable(notice->text()));
        QCOMPARE(baud->currentText(), QStringLiteral("9600"));
        QVERIFY2(description->text().contains(QStringLiteral("9600")), qPrintable(description->text()));
        // A typed value that is not a number is not sent at all.
        const int before = applied.load();
        baud->setEditText(QStringLiteral("fast"));
        emit baud->lineEdit()->editingFinished();
        QCOMPARE(baud->currentText(), QStringLiteral("9600"));
        QTest::qWait(50);
        QCOMPARE(applied.load(), before);
        QVERIFY(panel.isOpen());
        panel.toggleConnection();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isOpen(), 3000);
        QVERIFY(port->isEnabled());
    }

    void frameTableUpdatesInBulkAndOnlyWhileShown() {
        PortPanel panel(1);
        panel.resize(900, 700);
        panel.show();
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *tabs = panel.findChild<QTabWidget *>("sessionTabs");
        auto *frames = panel.findChild<QTableWidget *>("frames");
        auto *fields = panel.findChild<QTableWidget *>("fields");
        QVERIFY(channel && tabs && frames && fields);
        QVERIFY(addFirstManualField(panel));
        panel.showPreviewPage(false);
        quint64 sequence = 0;
        const auto feed = [&](int count) {
            ms::ReceiveBatch batch;
            for (int i = 0; i < count; ++i) {
                ms::ParsedFrame frame;
                frame.sequence = ++sequence;
                frame.data = QByteArray(1, char(sequence & 0xff)) + "x";
                batch.frames.append(frame);
            }
            batch.frameCount = sequence;
            batch.rxBytes = sequence * 2;
            emit channel->received(batch);
        };
        QSignalSpy inserted(frames->model(), &QAbstractItemModel::rowsInserted);
        QSignalSpy removed(frames->model(), &QAbstractItemModel::rowsRemoved);
        // The first field decodes byte 0 as UInt8, i.e. the low sequence byte.
        const auto decoded = [&] { return fields->item(0, 4)->text(); };

        // While the frame page is hidden the table is left alone.
        QCOMPARE(tabs->currentIndex(), 0);
        feed(600);
        feed(30);
        QCOMPARE(frames->rowCount(), 0);
        QCOMPARE(inserted.size(), 0);
        QCOMPARE(decoded(), QStringLiteral("请先选择一帧"));

        // Showing it brings in the newest 500 frames with one insertion.
        tabs->setCurrentIndex(1);
        QCOMPARE(frames->rowCount(), 500);
        QCOMPARE(inserted.size(), 1);
        QCOMPARE(removed.size(), 0);
        QCOMPARE(frames->item(0, 0)->text(), QStringLiteral("131"));
        QCOMPARE(frames->item(499, 0)->text(), QStringLiteral("630"));
        QCOMPARE(frames->currentRow(), 499);
        QCOMPARE(decoded(), QString::number(630 & 0xff));

        // A batch while shown: one removal of the oldest rows, one insertion.
        feed(30);
        QCOMPARE(frames->rowCount(), 500);
        QCOMPARE(removed.size(), 1);
        QCOMPARE(removed.last().at(1).toInt(), 0);
        QCOMPARE(removed.last().at(2).toInt(), 29);
        QCOMPARE(inserted.size(), 2);
        QCOMPARE(inserted.last().at(1).toInt(), 470);
        QCOMPARE(inserted.last().at(2).toInt(), 499);
        QCOMPARE(frames->item(0, 0)->text(), QStringLiteral("161"));
        QCOMPARE(frames->item(499, 0)->text(), QStringLiteral("660"));
        // The selected frame moved up with its row and keeps its decoding.
        QCOMPARE(frames->currentRow(), 469);
        QCOMPARE(frames->item(469, 0)->text(), QStringLiteral("630"));
        QCOMPARE(decoded(), QString::number(630 & 0xff));

        // A batch larger than the table only puts its last 500 frames in.
        feed(700);
        QCOMPARE(frames->rowCount(), 500);
        QCOMPARE(removed.size(), 2);
        QCOMPARE(removed.last().at(2).toInt(), 499);
        QCOMPARE(inserted.size(), 3);
        QCOMPARE(inserted.last().at(1).toInt(), 0);
        QCOMPARE(inserted.last().at(2).toInt(), 499);
        QCOMPARE(frames->item(0, 0)->text(), QStringLiteral("861"));
        QCOMPARE(frames->item(499, 0)->text(), QStringLiteral("1360"));
        // The selected frame was evicted: the newest one is selected and decoded.
        QCOMPARE(frames->currentRow(), 499);
        QCOMPARE(decoded(), QString::number(1360 & 0xff));

        // Hidden again: nothing changes until the page comes back.
        tabs->setCurrentIndex(0);
        feed(10);
        QCOMPARE(inserted.size(), 3);
        QCOMPARE(frames->item(499, 0)->text(), QStringLiteral("1360"));
        tabs->setCurrentIndex(1);
        QCOMPARE(inserted.size(), 4);
        QCOMPARE(removed.size(), 3);
        QCOMPARE(frames->rowCount(), 500);
        QCOMPARE(frames->item(499, 0)->text(), QStringLiteral("1370"));
        QCOMPARE(frames->currentRow(), 489);
        QCOMPARE(decoded(), QString::number(1360 & 0xff));

        // Selecting another frame decodes it.
        frames->selectRow(0);
        QCOMPARE(decoded(), QString::number(871 & 0xff));
    }

    void readingPositionSurvivesEvictionAndRetainedTextIsBounded() {
        PortPanel panel(1);
        panel.resize(900, 700);
        panel.show();
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *display = panel.findChild<QComboBox *>("displayFormat");
        auto *view = panel.findChild<QPlainTextEdit *>("receiveView");
        auto *clear = panel.findChild<QPushButton *>("clearView");
        QVERIFY(channel && display && view && clear);
        display->setCurrentIndex(1);
        auto *bar = view->verticalScrollBar();
        quint64 total = 0;
        int nextLine = 0;
        const auto feedRaw = [&](const QByteArray &raw) {
            ms::ReceiveBatch batch;
            batch.raw = raw;
            total += quint64(raw.size());
            batch.rxBytes = total;
            emit channel->received(batch);
        };
        const auto feedLines = [&](int count) {
            QByteArray raw;
            for (int i = 0; i < count; ++i) raw += "line " + QByteArray::number(nextLine++) + "\n";
            feedRaw(raw);
        };
        const auto topLine = [&] { return view->cursorForPosition(QPoint(6, 8)).block().text(); };
        QCOMPARE(view->maximumBlockCount(), 10000);
        for (int i = 0; i < 25; ++i) feedLines(400);
        QCOMPARE(view->document()->blockCount(), 10000);
        QVERIFY(view->document()->firstBlock().text().endsWith(QStringLiteral("line 1")));
        QVERIFY(view->document()->lastBlock().previous().text().endsWith(QStringLiteral("line 9999")));
        QCoreApplication::processEvents();
        QTRY_VERIFY(bar->maximum() > 2000);
        QCOMPARE(bar->value(), bar->maximum());

        // Reading in the middle: lines evicted at the top must not move the text.
        bar->setValue(bar->maximum() / 2);
        QCoreApplication::processEvents();
        const QString reading = topLine();
        const int before = bar->value();
        QVERIFY(reading.contains(QStringLiteral("line ")));
        feedLines(100);
        QCoreApplication::processEvents();
        QCOMPARE(topLine(), reading);
        QCOMPARE(bar->value(), before - 100);
        for (int i = 0; i < 5; ++i) feedLines(37);
        QCoreApplication::processEvents();
        QCOMPARE(topLine(), reading);
        QCOMPARE(bar->value(), before - 100 - 5 * 37);
        // HEX entries and notes go through the same path.
        display->setCurrentIndex(0);
        feedRaw(QByteArray(16 * 20, 'h'));
        display->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QCOMPARE(topLine(), reading);
        // Once the line being read is evicted itself, the view stays at the top.
        for (int i = 0; i < 14; ++i) feedLines(400);
        QCoreApplication::processEvents();
        QCOMPARE(bar->value(), 0);
        QVERIFY(bar->maximum() > 2000);
        // At the end, the view keeps following.
        bar->setValue(bar->maximum());
        feedLines(50);
        QCoreApplication::processEvents();
        QCOMPARE(bar->value(), bar->maximum());

        // Text without line breaks: segments are short, and the retained
        // text is limited by its total size, not only by the block count.
        clear->click();
        const QByteArray chunk(16 * 1024, 'x');
        for (int i = 0; i < 160; ++i) feedRaw(chunk);
        feedRaw("\nEND\n");
        const auto *document = view->document();
        QVERIFY2(document->characterCount() <= ui::TextLogStream::MaxRetainedCharacters,
                 qPrintable(QString::number(document->characterCount())));
        QVERIFY(document->characterCount() > ui::TextLogStream::MaxRetainedCharacters / 2);
        QVERIFY(document->blockCount() < ui::TextLogStream::MaxDisplayBlocks);
        for (QTextBlock block = document->begin(); block.isValid(); block = block.next())
            QVERIFY(block.length() <= ui::TextLogStream::MaxLineCharacters + 64);
        QVERIFY(view->toPlainText().endsWith(QStringLiteral("END\n")));
    }

    void typingAFilterKeepsFollowingAndIsDebounced() {
        PortPanel panel(1);
        panel.resize(900, 700);
        panel.show();
        panel.activateWindow();
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *display = panel.findChild<QComboBox *>("displayFormat");
        auto *view = panel.findChild<QPlainTextEdit *>("receiveView");
        auto *find = panel.findChild<QPushButton *>("logFindButton");
        auto *input = panel.findChild<QLineEdit *>("logFilterInput");
        auto *only = panel.findChild<QCheckBox *>("onlyMatchesCheck");
        QVERIFY(channel && display && view && find && input && only);
        auto *filter = view->findChild<ui::LogFilter *>();
        QVERIFY(filter);
        auto *debounce = filter->findChild<QTimer *>("logFilterDebounce");
        QVERIFY(debounce);
        QCOMPARE(debounce->interval(), 120);
        QVERIFY(debounce->isSingleShot());
        display->setCurrentIndex(1);
        auto *bar = view->verticalScrollBar();
        quint64 total = 0;
        int nextLine = 0;
        const auto feedLines = [&](int count) {
            QByteArray raw;
            for (int i = 0; i < count; ++i, ++nextLine)
                raw += (nextLine % 50 == 0 ? "target " : "noise ") + QByteArray::number(nextLine) + "\n";
            ms::ReceiveBatch batch;
            batch.raw = raw;
            total += quint64(raw.size());
            batch.rxBytes = total;
            emit channel->received(batch);
        };
        feedLines(400);
        find->click();
        QCoreApplication::processEvents();
        QTRY_VERIFY(bar->maximum() > 100);
        bar->setValue(bar->maximum());

        // Typing waits for a pause; nothing is searched per key press.
        input->setText(QStringLiteral("tar"));
        QVERIFY(debounce->isActive());
        QCOMPARE(filter->matchCount(), 0);
        input->setText(QStringLiteral("target"));
        QVERIFY(debounce->isActive());
        QCOMPARE(filter->matchCount(), 0);
        // Fire the pause now instead of waiting for it.
        QVERIFY(QMetaObject::invokeMethod(debounce, "timeout", Qt::DirectConnection));
        QVERIFY(!debounce->isActive());
        QCOMPARE(filter->matchCount(), 8);
        // The view was following the newest lines and still is; no old
        // match was selected or scrolled to.
        QCoreApplication::processEvents();
        QCOMPARE(bar->value(), bar->maximum());
        QVERIFY(!view->textCursor().hasSelection());
        only->setChecked(true);
        QCoreApplication::processEvents();
        QTRY_COMPARE(bar->value(), bar->maximum());
        QVERIFY(!view->textCursor().hasSelection());
        feedLines(100);
        QCoreApplication::processEvents();
        QTRY_COMPARE(bar->value(), bar->maximum());
        QCOMPARE(filter->matchCount(), 10);
        only->setChecked(false);
        QCoreApplication::processEvents();
        // All lines are back, the scroll range with them, and the view is at the end.
        QTRY_VERIFY(bar->maximum() > 100);
        QTRY_COMPARE(bar->value(), bar->maximum());

        // Reading older lines: a new query leaves the position alone.
        bar->setValue(bar->maximum() / 2);
        QCoreApplication::processEvents();
        const int reading = bar->value();
        QVERIFY(reading > 50);
        input->setText(QStringLiteral("noise 1"));
        QVERIFY(QMetaObject::invokeMethod(debounce, "timeout", Qt::DirectConnection));
        QVERIFY(filter->matchCount() > 0);
        QCoreApplication::processEvents();
        QCOMPARE(bar->value(), reading);
        QVERIFY(!view->textCursor().hasSelection());

        // Enter applies a waiting query at once and goes to its first match.
        input->setFocus();
        QTRY_VERIFY(input->hasFocus());
        input->setText(QStringLiteral("target"));
        QVERIFY(debounce->isActive());
        QTest::keyClick(input, Qt::Key_Return);
        QVERIFY(!debounce->isActive());
        QCOMPARE(filter->matchCount(), 10);
        QCOMPARE(filter->currentMatch(), 1);
        QCOMPARE(view->textCursor().selectedText(), QStringLiteral("target"));
        QVERIFY(bar->value() < reading);
        QTest::keyClick(input, Qt::Key_Return);
        QCOMPARE(filter->currentMatch(), 2);
        // A new query drops the selection the old one made: that text is not
        // a match of the new query. The view stays where it is.
        QCOMPARE(view->textCursor().selectedText(), QStringLiteral("target"));
        const int beforeNewQuery = bar->value();
        input->setText(QStringLiteral("noise 2"));
        QVERIFY(QMetaObject::invokeMethod(debounce, "timeout", Qt::DirectConnection));
        QVERIFY(filter->matchCount() > 0);
        QVERIFY(!view->textCursor().hasSelection());
        QCoreApplication::processEvents();
        QCOMPARE(bar->value(), beforeNewQuery);
        // The same when the query changes through the "only matches" box.
        QTest::keyClick(input, Qt::Key_Return);
        QVERIFY(view->textCursor().hasSelection());
        only->setChecked(true);
        QVERIFY(!view->textCursor().hasSelection());
        only->setChecked(false);
        // Shift+Enter on a fresh query goes to the last match.
        input->setText(QStringLiteral("target 4"));
        QTest::keyClick(input, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(filter->matchCount(), 2);
        QCOMPARE(filter->currentMatch(), 2);
        QCOMPARE(view->textCursor().block().text().section(QLatin1String("RX  "), 1), QStringLiteral("target 450"));
        // Ticking the box applies a waiting query too.
        input->setText(QStringLiteral("noise 49"));
        only->setChecked(true);
        QVERIFY(!debounce->isActive());
        QVERIFY(filter->matchCount() > 0);
        only->setChecked(false);
        // Clearing is applied at once.
        input->clear();
        QVERIFY(!debounce->isActive());
        QCOMPARE(filter->matchCount(), 0);
        QVERIFY(!filter->hasQuery());
    }

    void displayThrottleReportsAtMostOncePerSecond() {
        PortPanel panel(1);
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *display = panel.findChild<QComboBox *>("displayFormat");
        auto *view = panel.findChild<QPlainTextEdit *>("receiveView");
        auto *notice = panel.findChild<QLabel *>("notice");
        auto *timer = panel.findChild<QTimer *>("displayThrottleTimer");
        QVERIFY(channel && display && view && notice && timer);
        QCOMPARE(timer->interval(), 1000);
        display->setCurrentIndex(1);
        quint64 total = 0;
        const auto overload = [&] {
            ms::ReceiveBatch batch;
            batch.raw = QByteArray(20000, 'a');   // 3616 bytes over the render limit
            total += 20000;
            batch.rxBytes = total;
            batch.displayDroppedBytes = 100;
            emit channel->received(batch);
        };
        const auto throttleLines = [&] { return view->toPlainText().count(QStringLiteral("[视图限流]")); };
        QSignalSpy notices(&panel, &PortPanel::noticeChanged);
        // The first overloaded batch is reported at once.
        overload();
        QCOMPARE(notices.size(), 1);
        QVERIFY2(notice->text().contains(QStringLiteral("累计省略 3716 字节")), qPrintable(notice->text()));
        QCOMPARE(throttleLines(), 1);
        QVERIFY(view->toPlainText().contains(QStringLiteral("原始显示省略 3616 B")));
        QVERIFY(timer->isActive());
        // Further batches within the second neither restyle the notice nor add lines.
        for (int i = 0; i < 10; ++i) overload();
        QCOMPARE(notices.size(), 1);
        QCOMPARE(throttleLines(), 1);
        // One update per period carries the totals.
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QCOMPARE(notices.size(), 2);
        QVERIFY2(notice->text().contains(QStringLiteral("累计省略 %1 字节").arg(11 * 3716)), qPrintable(notice->text()));
        QCOMPARE(throttleLines(), 2);
        QVERIFY(view->toPlainText().contains(QStringLiteral("原始显示省略 36160 B")));
        QCOMPARE(notice->property("severity").toString(), QStringLiteral("info"));
        // A period without overload reports nothing.
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QCOMPARE(notices.size(), 2);
        QCOMPARE(throttleLines(), 2);
    }

    void continuousTextLogWritesEverythingToAFile() {
        QTemporaryDir output;
        QVERIFY(output.isValid());
        const QString path = output.filePath(QStringLiteral("run.log"));
        const auto contents = [&path] {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QStringLiteral("<unreadable>");
        };
        {
            PortPanel panel(1);
            panel.resize(900, 700);
            panel.show();
            auto *channel = panel.findChild<ms::SerialChannel *>();
            auto *display = panel.findChild<QComboBox *>("displayFormat");
            auto *view = panel.findChild<QPlainTextEdit *>("receiveView");
            auto *pause = panel.findChild<QAbstractButton *>("pauseDisplay");
            auto *clear = panel.findChild<QPushButton *>("clearView");
            auto *record = panel.findChild<QPushButton *>("recordButton");
            auto *save = panel.findChild<QPushButton *>("saveLogButton");
            auto *button = panel.findChild<QPushButton *>("textLogButton");
            auto *notice = panel.findChild<QLabel *>("notice");
            auto *flushTimer = panel.findChild<QTimer *>("textLogFlushTimer");
            QVERIFY(channel && display && view && pause && clear && record && save && button && notice && flushTimer);
            // The toggle sits with the recording and save controls and uses the same button role.
            QCOMPARE(button->parentWidget(), record->parentWidget());
            QCOMPARE(button->property("role"), record->property("role"));
            QVERIFY(button->isVisible());
            QVERIFY(record->geometry().right() < button->geometry().left());
            QVERIFY(button->geometry().right() < save->geometry().left());
            QCOMPARE(button->text(), QStringLiteral("持续日志"));
            display->setCurrentIndex(1);

            // Cancelling the dialog starts nothing.
            QVERIFY(driveSaveDialog(button, QString(), false, QStringLiteral("continuousLogDialog")));
            QCOMPARE(button->text(), QStringLiteral("持续日志"));
            QVERIFY(!flushTimer->isActive());
            QVERIFY(driveSaveDialog(button, path, true, QStringLiteral("continuousLogDialog")));
            QCOMPARE(button->text(), QStringLiteral("停止写入"));
            QCOMPARE(button->accessibleName(), QStringLiteral("停止持续写入文本日志"));
            QVERIFY2(notice->text().contains(path), qPrintable(notice->text()));
            QVERIFY(flushTimer->isActive());

            const QDateTime arrived(QDate(2024, 1, 2), QTime(3, 4, 5, 678));
            quint64 total = 0;
            const auto feed = [&](const QByteArray &raw, quint64 rawDropped = 0) {
                ms::ReceiveBatch batch;
                batch.raw = raw;
                total += quint64(raw.size());
                batch.rxBytes = total;
                batch.rawDroppedBytes = rawDropped;
                batch.displayDroppedBytes = rawDropped;
                batch.receivedAtMs = arrived.toMSecsSinceEpoch();
                emit channel->received(batch);
            };
            feed("first line\n\x1b[32mpart");
            // The periodic flush makes the text readable while logging goes on.
            QVERIFY(QMetaObject::invokeMethod(flushTimer, "timeout", Qt::DirectConnection));
            QVERIFY2(contents().contains(QStringLiteral("[03:04:05.678] RX  first line\n[03:04:05.678] RX  part")), qPrintable(contents()));
            // Pause and clear concern the view only.
            pause->setChecked(true);
            feed("ial while paused\x1b[0m\n");
            clear->click();
            pause->setChecked(false);
            // More lines than the view keeps.
            for (int batchNo = 0; batchNo < 21; ++batchNo) {
                QByteArray raw;
                for (int i = 0; i < 500; ++i) raw += "n " + QByteArray::number(batchNo * 500 + i) + "\n";
                feed(raw);
            }
            QCOMPARE(view->document()->blockCount(), 10000);
            // More in one batch than the view renders.
            feed(QByteArray(20000, 'z') + "\n");
            QVERIFY(view->toPlainText().contains(QStringLiteral("[视图限流]")));
            // HEX display gives HEX lines; notes and alerts are entries of their own.
            display->setCurrentIndex(0);
            feed(QByteArray::fromHex("01ab"));
            display->setCurrentIndex(1);
            emit channel->unsentBytesDiscarded(5);
            // Bytes the worker left out of the batch are noted.
            feed("after gap\n", 77);
            feed("old session\x1b[");
            emit channel->openedChanged(false);
            emit channel->openedChanged(true);
            feed("Knew session\n");
            button->click();
            QCOMPARE(button->text(), QStringLiteral("持续日志"));
            QVERIFY(!flushTimer->isActive());
            QVERIFY2(notice->text().contains(QStringLiteral("已停止写入")), qPrintable(notice->text()));

            const QString text = contents();
            QVERIFY(text.contains(QStringLiteral("RX  old session\n[03:04:05.678] RX  Knew session\n")));
            QVERIFY(text.contains(QStringLiteral("] 开始记录  ")));
            QVERIFY(text.contains(QStringLiteral("[03:04:05.678] RX  first line\n[03:04:05.678] RX  partial while paused\n")));
            QCOMPARE(text.count(QRegularExpression(QStringLiteral("\\[03:04:05\\.678\\] RX  n \\d+\n"))), 10500);
            QVERIFY(text.contains(QStringLiteral("RX  n 0\n")) && text.contains(QStringLiteral("RX  n 10499\n")));
            QCOMPARE(text.count(QLatin1Char('z')), 20000);
            QVERIFY(text.contains(QStringLiteral("[03:04:05.678] RX  01 AB\n")));
            QVERIFY(text.contains(QStringLiteral("断开时有 5 字节未发出")));
            QVERIFY(text.contains(QStringLiteral("77 B 未写入本文件")));
            QVERIFY(text.contains(QStringLiteral("[03:04:05.678] RX  after gap\n")));
            QVERIFY(!text.contains(QStringLiteral("[视图限流]")));
            QVERIFY(!text.contains(QChar(0x1b)));
            QVERIFY(text.endsWith(QStringLiteral(" 停止记录\n")));
            // Nothing is written after it was stopped.
            feed("after stop\n");
            QCOMPARE(contents(), text);

            // Logging again appends to the same file and goes on until the channel is removed.
            QVERIFY(driveSaveDialog(button, path, true, QStringLiteral("continuousLogDialog")));
            feed("second run, unfinished");
            QVERIFY(contents().startsWith(text));
        }
        // Removing the channel closed the file: complete, and free to delete.
        const QString finalText = contents();
        QVERIFY2(finalText.endsWith(QStringLiteral("[03:04:05.678] RX  second run, unfinished\n")), qPrintable(finalText.right(200)));
        QVERIFY(QFile::remove(path));

        // The same when the channel's activities are stopped (removal, exit).
        PortPanel panel(2);
        auto *channel = panel.findChild<ms::SerialChannel *>();
        auto *button = panel.findChild<QPushButton *>("textLogButton");
        QVERIFY(channel && button);
        QVERIFY(driveSaveDialog(button, path, true, QStringLiteral("continuousLogDialog")));
        ms::ReceiveBatch batch;
        batch.raw = "x\n";
        batch.rxBytes = 2;
        emit channel->received(batch);
        panel.stopActivities();
        QCOMPARE(button->accessibleName(), QStringLiteral("持续写入文本日志"));
        QVERIFY(contents().contains(QStringLiteral("RX  x\n")));
        QVERIFY(QFile::remove(path));
    }

    // Two channels appending to one file would overwrite each other's lines.
    void textLogFileIsNotSharedBetweenChannels() {
        QTemporaryDir output;
        QVERIFY(output.isValid());
        const QString path = output.filePath(QStringLiteral("shared.log"));
        PortPanel first(1), second(2);
        auto *firstButton = first.findChild<QPushButton *>("textLogButton");
        auto *secondButton = second.findChild<QPushButton *>("textLogButton");
        auto *secondNotice = second.findChild<QLabel *>("notice");
        auto *secondTimer = second.findChild<QTimer *>("textLogFlushTimer");
        QVERIFY(firstButton && secondButton && secondNotice && secondTimer);
        QVERIFY(driveSaveDialog(firstButton, path, true, QStringLiteral("continuousLogDialog")));
        QCOMPARE(firstButton->accessibleName(), QStringLiteral("停止持续写入文本日志"));
        // The second channel picks the same file: refused, with the reason.
        QVERIFY(driveSaveDialog(secondButton, path, true, QStringLiteral("continuousLogDialog")));
        QCOMPARE(secondButton->accessibleName(), QStringLiteral("持续写入文本日志"));
        QVERIFY(!secondTimer->isActive());
        QVERIFY2(secondNotice->text().contains(QStringLiteral("通道 1")), qPrintable(secondNotice->text()));
        QCOMPARE(secondNotice->property("severity").toString(), QStringLiteral("error"));
        // The first channel's log is untouched and still running.
        QCOMPARE(firstButton->accessibleName(), QStringLiteral("停止持续写入文本日志"));
        // Once the first channel has stopped, the file is free again.
        firstButton->click();
        QCOMPARE(firstButton->accessibleName(), QStringLiteral("持续写入文本日志"));
        QVERIFY(driveSaveDialog(secondButton, path, true, QStringLiteral("continuousLogDialog")));
        QCOMPARE(secondButton->accessibleName(), QStringLiteral("停止持续写入文本日志"));
        secondButton->click();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        QCOMPARE(text.count(QStringLiteral("开始记录")), 2);
        QCOMPARE(text.count(QStringLiteral("停止记录")), 2);
    }

#ifdef Q_OS_WIN
    // The last write happens when logging stops. If it fails, the error must
    // stay on screen instead of the ordinary "stopped" notice.
    void textLogStopFailureKeepsTheErrorVisible() {
        QTemporaryDir output;
        QVERIFY(output.isValid());
        for (const bool byRemoval : {false, true}) {
            const QString path = output.filePath(byRemoval ? QStringLiteral("removed.log") : QStringLiteral("stopped.log"));
            PortPanel panel(1);
            auto *button = panel.findChild<QPushButton *>("textLogButton");
            auto *notice = panel.findChild<QLabel *>("notice");
            auto *flushTimer = panel.findChild<QTimer *>("textLogFlushTimer");
            QVERIFY(button && notice && flushTimer);
            QVERIFY(driveSaveDialog(button, path, true, QStringLiteral("continuousLogDialog")));
            QCOMPARE(button->accessibleName(), QStringLiteral("停止持续写入文本日志"));
            QVERIFY(QMetaObject::invokeMethod(flushTimer, "timeout", Qt::DirectConnection));
            // Another handle locks the whole file, as a full or removed disk
            // would: what is still buffered cannot be written any more.
            const QString native = QDir::toNativeSeparators(path);
            HANDLE handle = CreateFileW(reinterpret_cast<const wchar_t *>(native.utf16()), GENERIC_READ | GENERIC_WRITE,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
            QVERIFY(handle != INVALID_HANDLE_VALUE);
            const auto closeHandle = qScopeGuard([handle] { CloseHandle(handle); });
            QVERIFY(LockFile(handle, 0, 0, MAXDWORD, MAXDWORD));
            if (byRemoval) panel.stopActivities();
            else button->click();
            QCOMPARE(button->accessibleName(), QStringLiteral("持续写入文本日志"));
            QVERIFY(!flushTimer->isActive());
            QVERIFY2(notice->text().contains(QStringLiteral("文本日志写入失败")), qPrintable(notice->text()));
            QVERIFY2(!notice->text().contains(QStringLiteral("已停止写入")), qPrintable(notice->text()));
            QCOMPARE(notice->property("severity").toString(), QStringLiteral("error"));
        }
    }
#endif

    // The shortcut reaches toggleConnection() although the button is disabled
    // while connecting. It must not queue a second open.
    void shortcutWhileConnectingDoesNotOpenAgain() {
        struct FakePort final : QSerialPort {
            explicit FakePort(QObject *parent) : QSerialPort(parent) {}
            bool open(OpenMode mode) override { return QIODevice::open(mode); }
            void close() override { QIODevice::close(); }
        protected:
            qint64 readData(char *, qint64) override { return 0; }
            qint64 writeData(const char *, qint64 size) override { return size; }
        };
        std::atomic<int> opens{0};
        QSemaphore gate;
        PortPanel::setChannelFactory([&opens, &gate](QObject *parent) {
            return new ms::SerialChannel(parent,
                [](QObject *owner) -> QSerialPort * { return new FakePort(owner); },
                [&opens, &gate](QSerialPort &port, const ms::SerialConfig &) {
                    ++opens;
                    gate.acquire();  // A driver that is slow to answer.
                    return port.open(QIODevice::ReadWrite) ? QString() : QStringLiteral("open failed");
                });
        });
        const auto restoreFactory = qScopeGuard([&gate] {
            PortPanel::setChannelFactory({});
            gate.release(100);
        });
        {
            MainWindow window;
            window.resize(1080, 680);
            window.show();
            window.activateWindow();
            QCoreApplication::processEvents();
            auto *add = window.findChild<QPushButton *>("primary");
            auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
            QVERIFY(add && stack);
            add->click();
            auto *panel = qobject_cast<PortPanel *>(stack->currentWidget());
            QVERIFY(panel);
            auto *port = panel->findChild<QComboBox *>("portSelector");
            auto *connectButton = panel->findChild<QPushButton *>("connectButton");
            auto *notice = panel->findChild<QLabel *>("notice");
            auto *channel = panel->findChild<ms::SerialChannel *>();
            QVERIFY(port && connectButton && notice && channel);
            port->setEditText(QStringLiteral("COM65811"));
            QVERIFY(connectButton->isEnabled());
            QSignalSpy opened(channel, &ms::SerialChannel::openedChanged);
            const auto shortcut = [&window] {
                QWidget *target = QApplication::focusWidget();
                QTest::keyClick(target ? target : &window, Qt::Key_D, Qt::ControlModifier | Qt::ShiftModifier);
            };
            shortcut();
            QTRY_COMPARE_WITH_TIMEOUT(opens.load(), 1, 3000);
            QVERIFY(!connectButton->isEnabled());
            QVERIFY(!panel->isOpen());
            // Pressed again, and once more, while the driver has not answered.
            shortcut();
            shortcut();
            panel->toggleConnection();
            QVERIFY2(notice->text().contains(QStringLiteral("正在连接")), qPrintable(notice->text()));
            QVERIFY(!connectButton->isEnabled());
            gate.release(10);
            QTRY_VERIFY_WITH_TIMEOUT(panel->isOpen(), 3000);
            // Requests queued behind the first open would have run by now.
            QTest::qWait(100);
            QCOMPARE(opens.load(), 1);
            QCOMPARE(opened.size(), 1);
            QVERIFY(opened.first().at(0).toBool());
            QVERIFY(panel->isOpen());
            // Connected: the shortcut disconnects as before, and connects again.
            shortcut();
            QTRY_VERIFY_WITH_TIMEOUT(!panel->isOpen(), 3000);
            shortcut();
            QTRY_VERIFY_WITH_TIMEOUT(panel->isOpen(), 3000);
            QCOMPARE(opens.load(), 2);
        }
    }

    // The version has one source: the project() line of CMakeLists.txt.
    void aboutShowsTheCMakeProjectVersion() {
        const auto readText = [](const QString &name) {
            QFile file(QStringLiteral(MULTISERIAL_SOURCE_DIR) + QLatin1Char('/') + name);
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        };
        const auto projectLine = QRegularExpression(QStringLiteral("project\\(\\s*MultiSerialQt\\s+VERSION\\s+([0-9]+(?:\\.[0-9]+){1,3})"))
            .match(readText(QStringLiteral("CMakeLists.txt")));
        QVERIFY(projectLine.hasMatch());
        const QString version = projectLine.captured(1);
        QCOMPARE(MainWindow::buildVersion(), version);

        // main() does the same before the window is created.
        const QString previousVersion = QCoreApplication::applicationVersion();
        QCoreApplication::setApplicationVersion(MainWindow::buildVersion());
        const auto restoreVersion = qScopeGuard([&] { QCoreApplication::setApplicationVersion(previousVersion); });

        const auto savedTheme = ui::currentTheme();
        const auto restoreTheme = qScopeGuard([savedTheme] { ui::applyTheme(*qApp, savedTheme); });
        ui::applyTheme(*qApp, ui::Theme::Light);
        MainWindow window;
        window.show();
        auto *more = window.findChild<QPushButton *>("moreMenuButton");
        auto *about = window.findChild<QAction *>("aboutAction");
        QVERIFY(more && more->menu() && about);
        QCOMPARE(more->menu()->actions(), QList<QAction *>{about});
        QString shown, qtNotice;
        QStringList captions, pages, sourceLinks;
        QString sourceLabels;
        bool seen = false;
        QTimer poll;
        poll.setInterval(10);
        connect(&poll, &QTimer::timeout, &window, [&] {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                auto *dialog = qobject_cast<QDialog *>(widget);
                if (!dialog || !dialog->isVisible() || dialog->objectName() != QStringLiteral("aboutDialog")) continue;
                seen = true;
                if (auto *label = dialog->findChild<QLabel *>("aboutVersion")) shown = label->text();
                if (auto *label = dialog->findChild<QLabel *>("qtNotice")) qtNotice = label->text();
                if (auto *tabs = dialog->findChild<QTabWidget *>("aboutTabs")) {
                    for (int i = 0; i < tabs->count(); ++i) {
                        tabs->setCurrentIndex(i);
                        captions << tabs->tabText(i);
                        if (i == 0) {
                            sourceLabels.clear();
                            sourceLinks.clear();
                            for (auto *label : tabs->currentWidget()->findChildren<QLabel *>())
                                sourceLabels += label->text() + '\n';
                            for (auto *button : tabs->currentWidget()->findChildren<QPushButton *>()) {
                                sourceLabels += button->text() + '\n';
                                sourceLinks << button->toolTip();
                            }
                        } else if (auto *view = qobject_cast<QTextBrowser *>(tabs->currentWidget())) {
                            pages << view->toPlainText();
                        }
                    }
                }
                poll.stop();
                dialog->accept();
                return;
            }
        });
        // A broken test must not leave the modal dialog open.
        QTimer watchdog;
        watchdog.setSingleShot(true);
        connect(&watchdog, &QTimer::timeout, &window, [] {
            for (QWidget *widget : QApplication::topLevelWidgets())
                if (auto *dialog = qobject_cast<QDialog *>(widget); dialog && dialog->isVisible()) dialog->reject();
        });
        poll.start();
        watchdog.start(3000);
        about->trigger();
        poll.stop();
        watchdog.stop();
        QVERIFY(seen);
        QCOMPARE(shown, QStringLiteral("版本 V") + version);
        QVERIFY(qtNotice.contains(QString::fromLatin1(qVersion())));
        QVERIFY(qtNotice.contains("The Qt Company Ltd."));
        QVERIFY(qtNotice.contains("GNU LGPL v3"));
        QCOMPARE(captions, QStringList({"源代码", "第三方声明", "GPL v3", "LGPL v3"}));
        QCOMPARE(pages.size(), 3);
        QVERIFY(sourceLabels.contains("下载源码"));
        QVERIFY(!sourceLabels.contains("Download") && !sourceLabels.contains("SHA-256"));
        QFile manifest(":/legal/SOURCES.md");
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        const auto sources = QString::fromUtf8(manifest.readAll());
        QVERIFY(sources.contains("56001b905601bb90") && sources.contains("c164a0392dc7cab3"));
        for (const QString &module : {QStringLiteral("qtbase"), QStringLiteral("qtserialport")})
            QVERIFY(sourceLinks.contains("https://download.qt.io/archive/qt/6.8/6.8.3/submodules/" + module + "-everywhere-src-6.8.3.tar.xz"));
        const auto revision = QRegularExpression("Git · ([a-f0-9]{40})").match(sources);
        if (revision.hasMatch())
            QVERIFY(sourceLinks.contains("https://github.com/usejuyotemu82-boop/MultiSerial/archive/" + revision.captured(1) + ".tar.gz"));
        else
            QVERIFY(sourceLabels.contains("开发构建") && sourceLinks.size() == 2);
        QVERIFY(sourceLabels.contains("Qt Base") && sourceLabels.contains("Qt Serial Port"));
        QVERIFY(!sourceLabels.contains("56001b905601bb90") && !sourceLabels.contains("c164a0392dc7cab3"));
        const auto chineseLinks = sourceLinks;
        QVERIFY(pages[0].contains("LGPL-3.0-only") && pages[0].contains("逆向工程"));
        QVERIFY(!pages[0].contains("reverse engineer"));
        QCOMPARE(pages[1].simplified(), readText("LICENSE").simplified());
        QCOMPARE(pages[2].simplified(), readText("licenses/qtbase/LICENSES/LGPL-3.0-only.txt").simplified());
        const auto language = ms::uiLanguage();
        const auto restoreLanguage = qScopeGuard([language] { ms::setUiLanguage(language); });
        ms::setUiLanguage(ms::UiLanguage::English);
        ui::applyTheme(*qApp, ui::Theme::Dark);
        captions.clear();
        pages.clear();
        poll.start();
        watchdog.start(3000);
        about->trigger();
        poll.stop();
        watchdog.stop();
        QCOMPARE(shown, QStringLiteral("Version V") + version);
        QCOMPARE(captions, QStringList({"Source code", "Third-party notices", "GPL v3", "LGPL v3"}));
        QCOMPARE(pages.size(), 3);
        QCOMPARE(sourceLinks, chineseLinks);
        QVERIFY(sourceLabels.contains("Download") && !sourceLabels.contains("下载源码"));
        QVERIFY(!sourceLabels.contains("SHA-256"));
        QVERIFY(pages[0].contains("reverse engineer") && !pages[0].contains("逆向工程"));

        // The README names the current version once, and no other version.
        const QString readme = readText(QStringLiteral("README.md"));
        QVERIFY(!readme.isEmpty());
        QStringList named;
        auto versions = QRegularExpression(QStringLiteral("\\b[vV]([0-9]+(?:\\.[0-9]+){2,3})\\b")).globalMatch(readme);
        while (versions.hasNext()) named << versions.next().captured(1);
        QCOMPARE(named, QStringList{version});
    }

    // Screenshot options reach the panels through functions, not object names.
    void previewPageAndConfigOptionsReachEveryChannel() {
        MainWindow window;
        window.resize(784, 752);
        window.show();
        auto *add = window.findChild<QPushButton *>("primary");
        QVERIFY(add);
        add->click();
        add->click();
        const auto toggles = window.findChildren<QPushButton *>("toggleInspectorButton");
        QCOMPARE(toggles.size(), 2);
        window.setInspectorsVisible(true);
        for (auto *toggle : toggles) QVERIFY(toggle->isChecked());
        window.setInspectorsVisible(false);
        for (auto *toggle : toggles) QVERIFY(!toggle->isChecked());

        auto *list = window.findChild<QListWidget *>("channelList");
        auto *stack = window.findChild<QStackedWidget *>("workspaceStack");
        QVERIFY(list && stack);
        list->setCurrentRow(1);
        auto *tabs = stack->currentWidget()->findChild<QTabWidget *>("sessionTabs");
        auto *inspectorTabs = stack->currentWidget()->findChild<QTabWidget *>("inspectorTabs");
        QVERIFY(tabs && inspectorTabs);
        window.setPreviewPage(QStringLiteral("protocol"));
        QCOMPARE(list->currentRow(), 1);
        QCOMPARE(tabs->currentIndex(), 1);
        QCOMPARE(inspectorTabs->currentIndex(), 1);
        window.setPreviewPage(QStringLiteral("monitor"));
        QCOMPARE(tabs->currentIndex(), 0);
        QCOMPARE(inspectorTabs->currentIndex(), 0);
    }
};
QTEST_MAIN(UiTests)
#include "uitests.moc"
