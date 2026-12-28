#include "mainwindow.h"
#include "core/language.h"
#include "core/serialchannel.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QDir>
#include <QFont>
#include <QStyleFactory>
#include <QTimer>
#include <QIcon>
#include <cstdlib>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName("MultiSerialQt");
    QApplication::setApplicationDisplayName(QStringLiteral("MultiSerial"));
    QCoreApplication::setOrganizationName("MultiCOMLab");
    // The version comes from the CMake project version (see CMakeLists.txt).
    QCoreApplication::setApplicationVersion(MainWindow::buildVersion());
    QIcon applicationIcon;
    for (const int size : {16, 20, 24, 32, 40, 48, 64, 128, 256})
        applicationIcon.addFile(QStringLiteral(":/branding/app-%1.png").arg(size), QSize(size, size));
    app.setWindowIcon(applicationIcon);

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({"demo", QStringLiteral("使用三路模拟数据展示界面，不打开真实串口。")});
    parser.addOption({"screenshot", QStringLiteral("保存界面截图后退出（配合 --demo）。"), "path"});
    parser.addOption({"preview-page", QStringLiteral("截图页：monitor 或 protocol；其他值回退至 monitor。"), "page", "monitor"});
    parser.addOption({"window-size", QStringLiteral("窗口大小，例如 1180x720。"), "size"});
    parser.addOption({{"log-fullscreen", "log-focus"}, QStringLiteral("启动时全屏显示当前通道的接收日志。")});
    parser.addOption({"show-config", QStringLiteral("启动时展开当前通道的配置。")});
    parser.addOption({"theme", QStringLiteral("本次启动使用的主题（light 或 dark）。"), "theme"});
    parser.addOption({"language", QStringLiteral("本次启动使用的界面语言（zh 或 en）。"), "language", "zh"});
    parser.process(app);
    const QString language = parser.value("language").toLower();
    if (language != QStringLiteral("zh") && language != QStringLiteral("en")) parser.showHelp(1);
    ms::setUiLanguage(language == QStringLiteral("en") ? ms::UiLanguage::English : ms::UiLanguage::Chinese);
    if (parser.isSet("theme")) {
        const QString theme = parser.value("theme").toLower();
        if (theme != QStringLiteral("light") && theme != QStringLiteral("dark")) parser.showHelp(1);
        ui::applyTheme(app, theme == QStringLiteral("dark") ? ui::Theme::Dark : ui::Theme::Light);
    } else {
        ui::applyTheme(app);
    }
    int exitCode = 0;
    {
    MainWindow window(parser.isSet("demo"));
    window.show();
    window.setPreviewPage(parser.value("preview-page"));
    if (parser.isSet("show-config")) window.setInspectorsVisible(true);
    if (parser.isSet("window-size")) {
        const QStringList dimensions = parser.value("window-size").split('x');
        if (dimensions.size() == 2) {
            bool widthOk = false, heightOk = false;
            const int width = dimensions[0].toInt(&widthOk), height = dimensions[1].toInt(&heightOk);
            if (widthOk && heightOk && width > 0 && height > 0) window.resize(width, height);
        }
    }
    if (parser.isSet("log-fullscreen")) window.setChannelFullscreen(true);
    if (parser.isSet("screenshot")) {
        const QString path = parser.value("screenshot");
        QTimer::singleShot(1300, &window, [&window, &app, path] {
            QDir().mkpath(QFileInfo(path).absolutePath());
            const bool saved = window.grab().save(path);
            app.exit(saved ? 0 : 2);
        });
    }
    exitCode = app.exec();
    }
    // The channels are gone; their workers close ports and recording files in
    // the background. Give them a bounded time so recordings reach the disk.
    if (!ms::SerialChannel::waitForPendingShutdowns(3000)) {
        // A driver or disk call is still stuck. Its thread must not keep
        // running while the application object is torn down, so end the
        // process here instead of unwinding.
#ifdef Q_OS_WIN
        TerminateProcess(GetCurrentProcess(), static_cast<UINT>(exitCode));
#endif
        std::_Exit(exitCode);
    }
    return exitCode;
}
