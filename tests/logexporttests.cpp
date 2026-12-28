#include "ui/logexport.h"
#include "ui/textlogfile.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>
#include <QtTest>

namespace {
void cancelNextLogDialog(QString &openedDirectory, const QString &browseTo = {}) {
    QTimer::singleShot(0, [&openedDirectory, browseTo] {
        auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        openedDirectory = dialog->directory().absolutePath();
        if (!browseTo.isEmpty()) dialog->setDirectory(browseTo);
        dialog->reject();
    });
}
}

class LogExportTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void writeUtf8AndReplace();
    void snapshotProtectsActiveLog();
    void emptyAndInvalidPath();
    void dialogCancel();
    void dialogSavesSnapshotTakenBeforeOpening();
    void visibleTextSkipsHiddenBlocksInOnePass();
    void continuousLogDialogReturnsPathWithoutWriting();
    void dialogTextFilterAddsTxtSuffix();
private:
    QTemporaryDir directory_;
};

void LogExportTests::initTestCase() {
    QVERIFY(directory_.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("MultiSerialQt-test"));
    QCoreApplication::setApplicationName(QStringLiteral("LogExport-isolated"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory_.path());
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("logExport/lastDirectory"), directory_.path());
    settings.sync();
    QCOMPARE(settings.status(), QSettings::NoError);
}

void LogExportTests::writeUtf8AndReplace() {
    const QString path = directory_.filePath("replace.log");
    QFile old(path);
    QVERIFY(old.open(QIODevice::WriteOnly));
    QCOMPARE(old.write("old content"), qint64(11));
    old.close();
    QString error = QStringLiteral("stale error");
    QVERIFY2(ui::writeTextLog(path, QStringLiteral("接收 RX\n发送 TX"), &error), qPrintable(error));
    QVERIFY(error.isEmpty());
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QStringLiteral("接收 RX\n发送 TX\n").toUtf8());
    file.close();
    QVERIFY(ui::writeTextLog(path, QStringLiteral("already\n"), &error));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("already\n"));
}

void LogExportTests::snapshotProtectsActiveLog() {
    const QString path = directory_.filePath("active.log");
    ui::TextLogFile running;
    running.setOwnerName(QStringLiteral("通道 2"));
    QVERIFY(running.start(path));
    running.appendEntry(QStringLiteral("first"));
    QString error;
    QVERIFY(!ui::writeTextLog(directory_.filePath("./active.log"), QStringLiteral("snapshot"), &error));
    QVERIFY2(error.contains(QStringLiteral("通道 2")), qPrintable(error));
    running.appendEntry(QStringLiteral("second"));
    running.stop();
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("first\nsecond\n"));
    file.close();
    QVERIFY2(ui::writeTextLog(path, QStringLiteral("snapshot"), &error), qPrintable(error));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("snapshot\n"));
}

void LogExportTests::emptyAndInvalidPath() {
    const QString empty = directory_.filePath("empty.log");
    QString error;
    QVERIFY2(ui::writeTextLog(empty, QString(), &error), qPrintable(error));
    QCOMPARE(QFileInfo(empty).size(), qint64(0));
    QVERIFY(!ui::writeTextLog(directory_.filePath("missing/invalid.log"), QStringLiteral("数据"), &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!QFileInfo::exists(directory_.filePath("missing/invalid.log")));
    const QString folder = directory_.filePath("existing-directory");
    QVERIFY(QDir().mkpath(folder));
    QVERIFY(!ui::writeTextLog(folder, QStringLiteral("should fail"), &error));
    QVERIFY(QFileInfo(folder).isDir());
}

void LogExportTests::dialogCancel() {
    QPlainTextEdit view;
    view.setPlainText(QStringLiteral("不应更改"));
    const QStringList before = QDir(directory_.path()).entryList(QDir::Files);
    QString openedDirectory;
    cancelNextLogDialog(openedDirectory, directory_.path());
    const auto result = ui::saveVisibleLog(nullptr, &view, QStringLiteral("COM:1"));
    QVERIFY(!openedDirectory.isEmpty());
    QVERIFY(QDir(openedDirectory) != QDir(directory_.path())); // Ignore the legacy setting.
    QCOMPARE(result.status, ui::LogSaveStatus::Cancelled);
    QCOMPARE(view.toPlainText(), QStringLiteral("不应更改"));
    QString afterCancel;
    cancelNextLogDialog(afterCancel);
    QVERIFY(ui::chooseContinuousLogPath(nullptr, QStringLiteral("COM1")).isEmpty());
    QCOMPARE(afterCancel, openedDirectory);
    QCOMPARE(QDir(directory_.path()).entryList(QDir::Files), before);
}

void LogExportTests::dialogSavesSnapshotTakenBeforeOpening() {
    QPlainTextEdit view;
    view.setPlainText(QStringLiteral("对话框打开之前"));
    bool found = false;
    QString suggested;
    const QString outputDirectory = directory_.filePath("selected-folder");
    QVERIFY(QDir().mkpath(outputDirectory));
    const QString destination = QDir(outputDirectory).filePath("selected-without-suffix");
    QTimer::singleShot(0, [&] {
        for (QWidget *widget : QApplication::topLevelWidgets())
            if (auto *dialog = qobject_cast<QFileDialog *>(widget); dialog && dialog->isVisible()) {
                found = true;
                suggested = QFileInfo(dialog->selectedFiles().value(0)).fileName();
                view.setPlainText(QStringLiteral("实时接收中文\n第二行"));
                dialog->selectFile(destination);
                QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
                return;
            }
    });
    const auto result = ui::saveVisibleLog(nullptr, &view, QStringLiteral("COM:1<>?*"));
    QVERIFY(found);
    QVERIFY(!suggested.contains(QRegularExpression(QStringLiteral("[<>:\"/\\\\|?*]"))));
    QVERIFY(suggested.endsWith(QStringLiteral(".log")));
    QCOMPARE(result.status, ui::LogSaveStatus::Saved);
    QCOMPARE(result.path, destination + QStringLiteral(".log"));
    QFile file(result.path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    // What is saved is what the view held when saving was requested, not
    // what arrived (or was evicted) while the path was being chosen.
    QCOMPARE(file.readAll(), QStringLiteral("对话框打开之前\n").toUtf8());
    QCOMPARE(view.toPlainText(), QStringLiteral("实时接收中文\n第二行"));
    QCOMPARE(QSettings().value(QStringLiteral("logExport/lastDirectory")).toString(), directory_.path());
    QString nextDirectory;
    cancelNextLogDialog(nextDirectory);
    QVERIFY(ui::chooseContinuousLogPath(nullptr, QStringLiteral("COM1")).isEmpty());
    QCOMPARE(nextDirectory, outputDirectory);
}

void LogExportTests::visibleTextSkipsHiddenBlocksInOnePass() {
    QPlainTextEdit view;
    view.setPlainText(QStringLiteral("first\nhidden\nthird\u00a0nbsp\n"));
    // Without hidden blocks the result equals the document's plain text.
    QCOMPARE(ui::visibleLogText(&view), view.toPlainText());
    QCOMPARE(ui::visibleLogText(&view), QStringLiteral("first\nhidden\nthird nbsp\n"));
    view.document()->findBlockByNumber(1).setVisible(false);
    QCOMPARE(ui::visibleLogText(&view), QStringLiteral("first\nthird nbsp\n"));
    QPlainTextEdit empty;
    QCOMPARE(ui::visibleLogText(&empty), QString());
}

void LogExportTests::continuousLogDialogReturnsPathWithoutWriting() {
    bool found = false;
    QString suggested;
    const QString outputDirectory = directory_.filePath("continuous");
    QVERIFY(QDir().mkpath(outputDirectory));
    const QString destination = QDir(outputDirectory).filePath("run");
    QTimer::singleShot(0, [&] {
        for (QWidget *widget : QApplication::topLevelWidgets())
            if (auto *dialog = qobject_cast<QFileDialog *>(widget); dialog && dialog->isVisible()) {
                found = dialog->objectName() == QStringLiteral("continuousLogDialog");
                suggested = QFileInfo(dialog->selectedFiles().value(0)).fileName();
                dialog->selectFile(destination);
                QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
                return;
            }
    });
    const QString path = ui::chooseContinuousLogPath(nullptr, QStringLiteral("COM:7"));
    QVERIFY(found);
    QVERIFY(suggested.startsWith(QStringLiteral("COM_7_text_")) && suggested.endsWith(QStringLiteral(".log")));
    QCOMPARE(path, destination + QStringLiteral(".log"));
    QVERIFY(!QFileInfo::exists(path));
    QCOMPARE(QSettings().value(QStringLiteral("logExport/lastDirectory")).toString(), directory_.path());
    QString nextDirectory;
    cancelNextLogDialog(nextDirectory);
    QVERIFY(ui::chooseContinuousLogPath(nullptr, QStringLiteral("COM7")).isEmpty());
    QCOMPARE(nextDirectory, outputDirectory);
}

void LogExportTests::dialogTextFilterAddsTxtSuffix() {
    QPlainTextEdit view;
    view.setPlainText(QStringLiteral("文本日志"));
    bool found = false;
    const QString destination = directory_.filePath("text-output");
    QTimer::singleShot(0, [&] {
        for (QWidget *widget : QApplication::topLevelWidgets())
            if (auto *dialog = qobject_cast<QFileDialog *>(widget); dialog && dialog->isVisible()) {
                found = true;
                const QString filter = QStringLiteral("文本文件 (*.txt)");
                dialog->selectNameFilter(filter);
                QMetaObject::invokeMethod(dialog, "filterSelected", Qt::DirectConnection, Q_ARG(QString, filter));
                dialog->selectFile(destination);
                QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
                return;
            }
    });
    const auto result = ui::saveVisibleLog(nullptr, &view, QStringLiteral("port"));
    QVERIFY(found);
    QCOMPARE(result.status, ui::LogSaveStatus::Saved);
    QCOMPARE(result.path, destination + QStringLiteral(".txt"));
    QFile file(result.path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QStringLiteral("文本日志\n").toUtf8());
}

int main(int argc, char **argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    LogExportTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "logexporttests.moc"
