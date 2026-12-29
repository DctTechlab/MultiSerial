#include "mainwindow.h"
#include "portpanel.h"
#include "mcp/diagnostics.h"
#include "mcp/server.h"
#include "core/language.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QSpinBox>
#include <QtTest>
#include "ui/theme.h"

using Object = QJsonObject;
using Array = QJsonArray;
static Object contents(const Object &result) {
    const auto text = result["content"].toArray().first().toObject()["text"].toString();
    return QJsonDocument::fromJson(text.toUtf8()).object();
}

class McpTests : public QObject {
    Q_OBJECT
private slots:
    void history() {
        PortPanel first(1), second(2);
        qint64 sequence = 0;
        first.appendLogMarker("[09:01:02.003] MARK #1");
        mcp::History a(&first,false,sequence,this), b(&second,false,sequence,this);
        QVERIFY(a.events.empty());
        auto *pause = first.findChild<QPushButton *>("pauseDisplay");
        QVERIFY(pause);
        pause->setChecked(true);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        ms::ReceiveBatch batch;
        auto *serial = first.findChild<ms::SerialChannel *>();
        QVERIFY(serial);
        batch.receivedAtMs = now;
        const auto utf8 = QStringLiteral("\033[31mE (42) 电源故障\033[0m\r\n").toUtf8();
        batch.raw = utf8.left(13);
        emit serial->received(batch);
        batch.raw = utf8.mid(13);
        batch.receivedAtMs += 20;
        emit serial->received(batch);
        batch.raw = "recovered\n";
        batch.rawDroppedBytes = 84;
        emit second.diagnosticBatch(batch, now+50, false);
        const auto search = [&](Object args) { return mcp::call({&a,&b}, "search_logs", args); };
        QCOMPARE(a.events.size(), size_t(1));
        QVERIFY(a.events.front().text.endsWith(QStringLiteral("E (42) 电源故障")));
        QCOMPARE(b.status()["omitted_bytes"].toInt(),84);
        QCOMPARE(contents(search({{"kind","issues"}}))["matched"].toInt(),2);
        QCOMPARE(contents(search({{"until_ms",now}}))["matched"].toInt(),1);
        QCOMPARE(contents(search({{"channel_ids",Array{2}},{"keywords",Array{"RECOVERED","unknown"}}}))["matched"].toInt(),1);
        auto context = contents(mcp::call({&a,&b},"get_context",{{"event_id",a.events.front().id}}));
        QCOMPARE(context["events"].toArray().size(),3);
        QCOMPARE(context["events"].toArray().at(1).toObject()["channel_id"].toInt(),2);
        QVERIFY(search({{"channel_ids",Array{3}}})["isError"].toBool());
        QVERIFY(search({{"limit",101}})["isError"].toBool());
        QVERIFY(search({{"path","arbitrary"}})["isError"].toBool());
        QVERIFY(mcp::call({&a},"send",{})["isError"].toBool());
        first.appendLogMarker("[10:07:01.234] MARK #2");
        QCOMPARE(contents(search({{"kind","markers"}}))["matched"].toInt(),1);
        mcp::History imported(&first,true,sequence,this);
        QVERIFY(!imported.events.empty() && imported.events.front().historical);
        auto *clear = first.findChild<QPushButton *>("clearView");
        QVERIFY(clear);
        clear->click();
        QVERIFY(a.events.empty() && imported.events.empty());
        QCOMPARE(a.status()["clears"].toInt(),1);
        batch.raw = QByteArray("log\n").repeated(3050);
        batch.rawDroppedBytes = 0;
        emit first.diagnosticBatch(batch,now+100,false);
        QCOMPARE(a.events.size(), size_t(3000));
        QCOMPARE(a.status()["evicted"].toInt(),50);
        QVERIFY(contents(search({{"limit",1}}))["truncated"].toBool());
    }

    void dialog() {
        ui::applyTheme(*qApp, ui::Theme::Light);
        MainWindow w(true);
        auto *server = w.findChild<mcp::Server *>();
        auto *action = w.findChild<QPushButton *>("mcpStatus");
        QVERIFY(server && action && !server->active());
        w.resize(860, 580);
        w.show();
        auto *bar = w.findChild<QWidget *>("workspaceCommandBar");
        QVERIFY(bar && bar->isAncestorOf(action) && action->isVisible() && action->isEnabled());
        QCOMPARE(action->text(),QStringLiteral("MCP 诊断"));
        QVERIFY(!action->icon().isNull());
        if (qEnvironmentVariableIsSet("MS_MCP_SCREENSHOT")) bar->grab().save(qEnvironmentVariable("MS_MCP_SCREENSHOT") + ".toolbar.png");
        ms::setUiLanguage(ms::UiLanguage::English);
        QTRY_COMPARE(action->text(),QStringLiteral("MCP diagnostics"));
        ui::applyTheme(*qApp, ui::Theme::Dark);
        QCoreApplication::processEvents();
        if (qEnvironmentVariableIsSet("MS_MCP_SCREENSHOT")) bar->grab().save(qEnvironmentVariable("MS_MCP_SCREENSHOT") + ".english.png");
        auto *more = bar->findChild<QPushButton *>("moreMenuButton");
        QVERIFY(more && bar->rect().contains(more->geometry()));
        QVERIFY(bar->rect().contains(action->geometry()));
        ui::applyTheme(*qApp, ui::Theme::Light);
        ms::setUiLanguage(ms::UiLanguage::Chinese);
        QTRY_COMPARE(action->text(),QStringLiteral("MCP 诊断"));
        bool checked = false;
        QTimer::singleShot(0,&w,[&] {
            auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!d) return;
            auto *list = d->findChild<QListWidget *>("mcpChannels");
            auto *auth = d->findChild<QCheckBox *>("mcpAuthentication");
            checked = list && list->count() == 3 && list->item(0)->checkState() == Qt::Unchecked
                && auth && auth->isVisible() && auth->isChecked();
            if (qEnvironmentVariableIsSet("MS_MCP_SCREENSHOT")) d->grab().save(qEnvironmentVariable("MS_MCP_SCREENSHOT"));
            d->reject();
        });
        action->click();
        QVERIFY(checked && !server->active());
    }

    void http() {
        {
            MainWindow window(true);
            auto *diagnostics = window.findChild<mcp::Server *>();
            auto *action = window.findChild<QPushButton *>("mcpStatus");
            QVERIFY(diagnostics && action);
            bool success = false;
            QTimer::singleShot(0,&window,[&] {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog) return;
                auto *channels = dialog->findChild<QListWidget *>("mcpChannels");
                auto *address = dialog->findChild<QComboBox *>("mcpAddress");
                auto *toggle = dialog->findChild<QPushButton *>("mcpToggle");
                auto *auth = dialog->findChild<QCheckBox *>("mcpAuthentication");
                auto *token = dialog->findChild<QLineEdit *>("mcpToken");
                auto *port = dialog->findChild<QSpinBox *>();
                if (channels && address && toggle && port && auth && token && address->currentData() == "127.0.0.1") {
                    port->setMinimum(0);
                    port->setValue(0); // Always test with an ephemeral loopback port.
                    channels->item(0)->setCheckState(Qt::Checked);
                    QTest::mouseClick(auth,Qt::LeftButton);
                    toggle->click();
                    success = action->text() == QStringLiteral("MCP · 免认证") && diagnostics->active() && diagnostics->url().host() == "127.0.0.1"
                        && !diagnostics->requiresAuthentication() && !token->isVisible() && token->text().isEmpty();
                    toggle->click();
                    success = success && action->text() == QStringLiteral("MCP 诊断") && !diagnostics->active() && auth->isChecked();
                    toggle->click();
                    success = success && action->text() == QStringLiteral("MCP 共享中") && diagnostics->requiresAuthentication()
                        && token->isVisible() && token->text().size() == 64;
                }
                dialog->accept();
            });
            action->click();
            QVERIFY(success && diagnostics->active());
            window.close();
            QVERIFY(!diagnostics->active());
        }
        mcp::Server server;
        PortPanel one(1), two(2);
        one.startDemo(1);
        two.startDemo(2);
        QVERIFY(!mcp::Server::privateAddress(QHostAddress::AnyIPv4));
        QVERIFY(!mcp::Server::privateAddress(QHostAddress("203.0.113.7")));
        QVERIFY(mcp::Server::privateAddress(QHostAddress("192.168.1.12")));
        QVERIFY(!server.start(QHostAddress::LocalHost,0,{},false).isEmpty());
        auto error = server.start(QHostAddress::LocalHost,0,{&one},false);
        QVERIFY2(error.isEmpty(),qPrintable(error));
        QCOMPARE(server.url().scheme(), QStringLiteral("http"));
        QCOMPARE(server.url().path(), QStringLiteral("/mcp"));
        QVERIFY(!server.shared(&two));
        const auto secret = server.token();
        QVERIFY(secret.size() == 64);
        QNetworkAccessManager client;
        client.setProxy(QNetworkProxy::NoProxy);
        int status = 0;
        const auto post = [&](Object body, QByteArray token, QByteArray origin = {}, bool modern = false) {
            QNetworkRequest req(server.url());
            req.setTransferTimeout(5000);
            req.setRawHeader("Content-Type","application/json");
            req.setRawHeader("Accept","application/json, text/event-stream");
            if (!token.isEmpty()) req.setRawHeader("Authorization","Bearer " + token);
            if (!origin.isEmpty()) req.setRawHeader("Origin",origin);
            if (modern) {
                req.setRawHeader("MCP-Protocol-Version","2026-07-28");
                req.setRawHeader("Mcp-Method",body["method"].toString().toLatin1());
            }
            body.insert("jsonrpc","2.0");
            auto *r = client.post(req,QJsonDocument(body).toJson(QJsonDocument::Compact));
            QSignalSpy finished(r,&QNetworkReply::finished);
            if (!r->isFinished()) finished.wait(7000);
            status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (!status) qWarning() << r->errorString();
            const auto response = r->readAll();
            r->deleteLater();
            return QJsonDocument::fromJson(response).object();
        };
        Object init{{"id",1},{"method","initialize"},{"params",Object{{"protocolVersion","2025-11-25"}}}};
        post(init,{});
        QCOMPARE(status,401);
        post(init,"invalid");
        QCOMPARE(status,401);
        post(init,secret,"http://untrusted.example");
        QCOMPARE(status,403);
        const auto host = server.url().authority().toLatin1();
        post(init,secret,"https://" + host);
        QCOMPARE(status,403);
        const auto initialized = post(init,secret,"http://" + host);
        QCOMPARE(status,200);
        QCOMPARE(initialized["result"].toObject()["protocolVersion"].toString(),QString("2025-11-25"));
        post({{"method","notifications/initialized"}},secret);
        QCOMPARE(status,202);
        const auto list = post({{"id",2},{"method","tools/list"}},secret);
        QCOMPARE(list["result"].toObject()["tools"].toArray().size(),3);
        const auto modern = post({{"id",3},{"method","server/discover"},
            {"params",Object{{"_meta",Object{{"io.modelcontextprotocol/protocolVersion","2026-07-28"}}}}}},secret,{},true);
        QCOMPARE(modern["result"].toObject()["resultType"].toString(),QString("complete"));
        Object query{{"id","query"},{"method","tools/call"},{"params",Object{{"name","list_channels"}}}};
        const auto channels = contents(post(query,secret)["result"].toObject())["channels"].toArray();
        QCOMPARE(channels.size(),1);
        QCOMPARE(channels.first().toObject()["port"].toString(),QString("DEMO1"));
        QVERIFY(!server.audit().join('\n').contains(QString::fromLatin1(secret)));
        server.stop();
        QVERIFY(server.token().isEmpty() && !server.active());
        QVERIFY(server.start(QHostAddress::LocalHost,0,{&one},false,mcp::Authentication::Disabled).isEmpty());
        QVERIFY(!server.requiresAuthentication() && server.token().isEmpty());
        post(init,{},"http://untrusted.example");
        QCOMPARE(status,403);
        post(init,{});
        QCOMPARE(status,200);
        const auto anonymous = post(query,{});
        QCOMPARE(status,200);
        const auto visible = contents(anonymous["result"].toObject())["channels"].toArray();
        QCOMPARE(visible.size(),1);
        QCOMPARE(visible.first().toObject()["port"].toString(),QString("DEMO1"));
        server.stop();
        QVERIFY(server.requiresAuthentication());
        // Optional interoperability check with the official Python SDK, isolated from real ports.
        for (const auto mode : {mcp::Authentication::Required,mcp::Authentication::Disabled}) {
            if (!qEnvironmentVariableIsSet("MS_MCP_TEST_PYTHON")) break;
            QVERIFY(server.start(QHostAddress::LocalHost,0,{&one,&two},false,mode).isEmpty());
            const auto marker = "[" + QTime::currentTime().toString("HH:mm:ss.zzz") + "] MARK #73  测试";
            one.appendLogMarker(marker);
            two.appendLogMarker(marker);
            QProcess sdk;
            auto env = QProcessEnvironment::systemEnvironment();
            if (mode == mcp::Authentication::Required)
                env.insert("MS_MCP_TEST_TOKEN",QString::fromLatin1(server.token()));
            else env.remove("MS_MCP_TEST_TOKEN");
            sdk.setProcessEnvironment(env);
            sdk.start(qEnvironmentVariable("MS_MCP_TEST_PYTHON"),
                      {QStringLiteral(MULTISERIAL_SOURCE_DIR "/tests/mcp_client.py"),
                       server.url().toString()});
            QVERIFY(sdk.waitForStarted());
            QTRY_COMPARE_WITH_TIMEOUT(sdk.state(),QProcess::NotRunning,30000);
            QVERIFY2(sdk.exitCode()==0,sdk.readAllStandardError().constData());
            server.stop();
        }
        QVERIFY(server.start(QHostAddress::LocalHost,0,{&two},false).isEmpty());
        QVERIFY(server.token() != secret);
        post(init,{});
        QCOMPARE(status,401);
        post(init,secret);
        QCOMPARE(status,401);
        emit two.diagnosticPortChanged();
        QVERIFY(!server.active());
    }
};

QTEST_MAIN(McpTests)
#include "mcptests.moc"
