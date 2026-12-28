#include "ui/textlogstream.h"
#include "ui/textlogfile.h"
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

class TextLogStreamTests : public QObject {
    Q_OBJECT
private slots:
    void partialLineAcrossBatches();
    void crLfAndEmptyLines();
    void resetsAndInterrupts();
    void interruptPreservesCrLf();
    void longLineSegments();
    void longLinePreservesSurrogatePair();
    void splitAnsiSgrKeepsLogContent();
    void ansiSgrRespectsCrLfAndPlainBrackets();
    void resetAndInterruptHandlePartialSgr();
    void unicodeCsiAndNonSgrAreDistinct();
    void ansiSgrDoesNotCountTowardLongLineLimit();
    void csiSequencesAreRemoved();
    void oscSequencesAreRemoved();
    void malformedSequencesStayVisibleAndBounded();
    void lineAndRetentionLimits();
    void fileGetsViewFormatIncrementally();
    void oneFileHasOneWriter();
};

void TextLogStreamTests::partialLineAcrossBatches() {
    ui::TextLogStream stream;
    QCOMPARE(stream.append(QStringLiteral("你"), QStringLiteral("10:00")), QStringLiteral("[10:00] RX  你"));
    QCOMPARE(stream.append(QStringLiteral("好"), QStringLiteral("10:01")), QStringLiteral("好"));
    QCOMPARE(stream.append(QString(), QStringLiteral("10:02")), QString());
    QCOMPARE(stream.append(QStringLiteral("\n新行\n再来"), QStringLiteral("10:03")),
             QStringLiteral("\n[10:03] RX  新行\n[10:03] RX  再来"));
}

void TextLogStreamTests::crLfAndEmptyLines() {
    ui::TextLogStream stream;
    QCOMPARE(stream.append(QStringLiteral("a\r"), QStringLiteral("t1")), QStringLiteral("[t1] RX  a\n"));
    QCOMPARE(stream.append(QString(), QStringLiteral("t2")), QString());
    QCOMPARE(stream.append(QStringLiteral("\nb\rc\n\n\rd\r\n"), QStringLiteral("t3")),
             QStringLiteral("[t3] RX  b\n[t3] RX  c\n\n\n[t3] RX  d\n"));
    QCOMPARE(stream.append(QStringLiteral("next"), QStringLiteral("t4")), QStringLiteral("[t4] RX  next"));
}

void TextLogStreamTests::resetsAndInterrupts() {
    ui::TextLogStream stream;
    QCOMPARE(stream.append(QStringLiteral("partial"), QStringLiteral("a")), QStringLiteral("[a] RX  partial"));
    stream.interrupt();
    QCOMPARE(stream.append(QStringLiteral("after TX"), QStringLiteral("b")), QStringLiteral("[b] RX  after TX"));
    QCOMPARE(stream.append(QStringLiteral("\r"), QStringLiteral("b")), QStringLiteral("\n"));
    stream.reset();
    QCOMPARE(stream.append(QStringLiteral("\nnext"), QStringLiteral("c")), QStringLiteral("\n[c] RX  next"));
}

void TextLogStreamTests::interruptPreservesCrLf() {
    ui::TextLogStream stream;
    QCOMPARE(stream.append(QStringLiteral("before\r"), QStringLiteral("a")), QStringLiteral("[a] RX  before\n"));
    stream.interrupt();
    QCOMPARE(stream.append(QStringLiteral("\nafter"), QStringLiteral("b")), QStringLiteral("[b] RX  after"));
    QCOMPARE(stream.append(QStringLiteral("\n"), QStringLiteral("c")), QStringLiteral("\n"));
}

void TextLogStreamTests::longLineSegments() {
    ui::TextLogStream stream;
    const QString data(ui::TextLogStream::MaxLineCharacters, QLatin1Char('x'));
    const QString first = stream.append(data, QStringLiteral("a"));
    QVERIFY(first.startsWith(QStringLiteral("[a] RX  ")));
    QVERIFY(!first.contains(QStringLiteral("长行分段")));
    QCOMPARE(stream.append(QStringLiteral("z"), QStringLiteral("b")), QStringLiteral(" [长行分段]\n[b] RX  z"));
    QCOMPARE(stream.append(QStringLiteral("\n"), QStringLiteral("c")), QStringLiteral("\n"));
    stream.reset();
    QCOMPARE(stream.append(data + QLatin1Char('\n'), QStringLiteral("t")), QStringLiteral("[t] RX  ") + data + QLatin1Char('\n'));
}

void TextLogStreamTests::longLinePreservesSurrogatePair() {
    ui::TextLogStream stream;
    const QString start(ui::TextLogStream::MaxLineCharacters - 1, QLatin1Char('x'));
    const QString emoji = QString::fromUcs4(U"\U0001F600");
    QCOMPARE(emoji.size(), 2);
    stream.append(start + emoji.left(1), QStringLiteral("t"));
    QCOMPARE(stream.append(emoji.right(1), QStringLiteral("t")), emoji.right(1));
    QCOMPARE(stream.append(QStringLiteral("y"), QStringLiteral("t")), QStringLiteral(" [长行分段]\n[t] RX  y"));
}


void TextLogStreamTests::splitAnsiSgrKeepsLogContent() {
    ui::TextLogStream stream;
    QCOMPARE(stream.append(QStringLiteral("\x1b"), QStringLiteral("t1")), QString());
    QCOMPARE(stream.append(QStringLiteral("["), QStringLiteral("t2")), QString());
    QCOMPARE(stream.append(QStringLiteral("0;3"), QStringLiteral("t3")), QString());
    QCOMPARE(stream.append(QStringLiteral("2mI (18118) DemoNode: veri"), QStringLiteral("t4")),
             QStringLiteral("[t4] RX  I (18118) DemoNode: veri"));
    QCOMPARE(stream.append(QStringLiteral("fy profile=DEMO1"), QStringLiteral("t5")),
             QStringLiteral("fy profile=DEMO1"));
    QCOMPARE(stream.append(QStringLiteral("\x1b["), QStringLiteral("t6")), QString());
    QCOMPARE(stream.append(QStringLiteral("0m\r"), QStringLiteral("t7")), QStringLiteral("\n"));
    QCOMPARE(stream.append(QStringLiteral("\n\x1b[1;33mW (42) [meter] low\x1b[0m\n"), QStringLiteral("t8")),
             QStringLiteral("[t8] RX  W (42) [meter] low\n"));
}

void TextLogStreamTests::ansiSgrRespectsCrLfAndPlainBrackets() {
    ui::TextLogStream stream;
    QCOMPARE(stream.append(QStringLiteral("I [0m] [123] W\r"), QStringLiteral("a")),
             QStringLiteral("[a] RX  I [0m] [123] W\n"));
    // Formatting codes have no visible width and must not split CRLF.
    QCOMPARE(stream.append(QStringLiteral("\x1b[m"), QStringLiteral("b")), QString());
    QCOMPARE(stream.append(QStringLiteral("\nW [port] ready\nI [42] done"), QStringLiteral("c")),
             QStringLiteral("[c] RX  W [port] ready\n[c] RX  I [42] done"));
}

void TextLogStreamTests::resetAndInterruptHandlePartialSgr() {
    ui::TextLogStream stream;
    QCOMPARE(stream.append(QStringLiteral("before \x1b[31"), QStringLiteral("a")), QStringLiteral("[a] RX  before "));
    stream.reset();
    QCOMPARE(stream.append(QStringLiteral("I [normal]"), QStringLiteral("b")), QStringLiteral("[b] RX  I [normal]"));
    QCOMPARE(stream.append(QStringLiteral("\x1b[3"), QStringLiteral("c")), QString());
    stream.interrupt();
    QCOMPARE(stream.append(QStringLiteral("1mW [normal]"), QStringLiteral("d")), QStringLiteral("[d] RX  W [normal]"));
}

void TextLogStreamTests::unicodeCsiAndNonSgrAreDistinct() {
    ui::TextLogStream stream;
    QCOMPARE(stream.append(QString(QChar(0x009b)), QStringLiteral("a")), QString());
    QCOMPARE(stream.append(QStringLiteral("38:2:10:20:"), QStringLiteral("b")), QString());
    QCOMPARE(stream.append(QStringLiteral("30mI [tag] ok"), QStringLiteral("c")),
             QStringLiteral("[c] RX  I [tag] ok"));
    // Other complete control sequences are removed as well, also when split.
    QCOMPARE(stream.append(QStringLiteral("\x1b[2"), QStringLiteral("d")), QString());
    QCOMPARE(stream.append(QStringLiteral("K [literal]"), QStringLiteral("e")),
             QStringLiteral(" [literal]"));
    QCOMPARE(stream.append(QStringLiteral("\nW [port]"), QStringLiteral("f")),
             QStringLiteral("\n[f] RX  W [port]"));
}

void TextLogStreamTests::csiSequencesAreRemoved() {
    ui::TextLogStream stream;
    // Erase line, clear screen, cursor home, hide/show cursor, cursor style
    // (with an intermediate byte) and a private-mode sequence.
    QCOMPARE(stream.append(QStringLiteral("\x1b[2J\x1b[Hboot\x1b[K\x1b[?25l>\x1b[1 q \x1b[?1049h\x1b[10;20Hok\x1b[?25h\n"), QStringLiteral("a")),
             QStringLiteral("[a] RX  boot> ok\n"));
    // Bracketed text without ESC is ordinary log content.
    QCOMPARE(stream.append(QStringLiteral("[K] [2J] [?25l]\n"), QStringLiteral("b")),
             QStringLiteral("[b] RX  [K] [2J] [?25l]\n"));
    // A sequence may arrive one character at a time.
    const QString split = QStringLiteral("x\x1b[?25ly");
    QString out;
    for (const QChar ch : split) out += stream.append(QString(ch), QStringLiteral("c"));
    QCOMPARE(out, QStringLiteral("[c] RX  xy"));
}

void TextLogStreamTests::oscSequencesAreRemoved() {
    ui::TextLogStream stream;
    // Window title ended by BEL, hyperlink ended by ESC backslash.
    QCOMPARE(stream.append(QStringLiteral("\x1b]0;my title\x07prompt$ \x1b]8;;http://x\x1b\\link\x1b]8;;\x1b\\\n"), QStringLiteral("a")),
             QStringLiteral("[a] RX  prompt$ link\n"));
    // Split across batches, including between ESC and the backslash.
    QCOMPARE(stream.append(QStringLiteral("A\x1b]2;ti"), QStringLiteral("b")), QStringLiteral("[b] RX  A"));
    QCOMPARE(stream.append(QStringLiteral("tle\x1b"), QStringLiteral("b")), QString());
    QCOMPARE(stream.append(QStringLiteral("\\B\n"), QStringLiteral("b")), QStringLiteral("B\n"));
    // C1 forms of OSC and its terminator.
    QCOMPARE(stream.append(QString(QChar(0x009d)) + QStringLiteral("0;t") + QChar(0x009c) + QStringLiteral("C\n"), QStringLiteral("c")),
             QStringLiteral("[c] RX  C\n"));
    // An ESC inside an OSC that starts a CSI: the CSI is still removed.
    QCOMPARE(stream.append(QStringLiteral("\x1b]0;t\x1b[31mD\n"), QStringLiteral("d")),
             QStringLiteral("[d] RX  \x1b]0;tD\n"));
}

void TextLogStreamTests::malformedSequencesStayVisibleAndBounded() {
    ui::TextLogStream stream;
    // A line break is not part of any sequence: what was held back is shown.
    QCOMPARE(stream.append(QStringLiteral("\x1b[12\nnext\n"), QStringLiteral("a")),
             QStringLiteral("[a] RX  \x1b[12\n[a] RX  next\n"));
    QCOMPARE(stream.append(QStringLiteral("\x1b]0;title\nnext\n"), QStringLiteral("b")),
             QStringLiteral("[b] RX  \x1b]0;title\n[b] RX  next\n"));
    // A lone ESC followed by ordinary text is kept.
    QCOMPARE(stream.append(QStringLiteral("\x1bZ\n"), QStringLiteral("c")), QStringLiteral("[c] RX  \x1bZ\n"));
    // Endless parameters or an unterminated OSC cannot hold text back forever.
    const QString digits(400, QLatin1Char('1'));
    const QString csi = stream.append(QStringLiteral("\x1b[") + digits, QStringLiteral("d"));
    QVERIFY(csi.size() >= 400 - 128);
    QVERIFY(csi.startsWith(QStringLiteral("[d] RX  \x1b[111")));
    stream.reset();
    const QString letters(1000, QLatin1Char('t'));
    const QString osc = stream.append(QStringLiteral("\x1b]") + letters, QStringLiteral("e"));
    QVERIFY(osc.size() >= 1000 - 256);
    QVERIFY(osc.startsWith(QStringLiteral("[e] RX  \x1b]ttt")));
    // reset() forgets an unfinished sequence.
    stream.reset();
    QCOMPARE(stream.append(QStringLiteral("\x1b]0;half"), QStringLiteral("f")), QString());
    stream.reset();
    QCOMPARE(stream.append(QStringLiteral("plain\n"), QStringLiteral("g")), QStringLiteral("[g] RX  plain\n"));
}

void TextLogStreamTests::lineAndRetentionLimits() {
    // One block stays cheap to lay out, highlight and search.
    QCOMPARE(ui::TextLogStream::MaxLineCharacters, qsizetype(4096));
    QVERIFY(ui::TextLogStream::MaxRetainedCharacters >= 256 * ui::TextLogStream::MaxLineCharacters);
    ui::TextLogStream stream;
    const QString out = stream.append(QString(3 * 4096 + 5, QLatin1Char('x')), QStringLiteral("t"));
    const QStringList lines = out.split(QLatin1Char('\n'));
    QCOMPARE(lines.size(), 4);
    for (int i = 0; i < 3; ++i)
        QCOMPARE(lines.at(i).size(), QStringLiteral("[t] RX  ").size() + 4096 + QStringLiteral(" [长行分段]").size());
    QCOMPARE(lines.at(3), QStringLiteral("[t] RX  xxxxx"));
}

void TextLogStreamTests::fileGetsViewFormatIncrementally() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("channel.log"));
    const auto contents = [&path] {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<unreadable>");
    };
    ui::TextLogFile log;
    QSignalSpy failures(&log, &ui::TextLogFile::failed);
    QVERIFY(!log.isActive());
    log.appendEntry(QStringLiteral("ignored while stopped"));
    QString error = QStringLiteral("stale");
    QVERIFY2(log.start(path, &error), qPrintable(error));
    QVERIFY(error.isEmpty());
    QVERIFY(log.isActive());
    QCOMPARE(log.path(), path);
    auto *timer = log.findChild<QTimer *>(QStringLiteral("textLogFlushTimer"));
    QVERIFY(timer && timer->isActive());
    QCOMPARE(timer->interval(), ui::TextLogFile::FlushIntervalMs);

    // Text lines: split UTF-8, split colour code, partial line continued.
    const QByteArray chinese = QStringLiteral("中文").toUtf8();
    log.appendReceived("I boot " + chinese.left(2), QStringLiteral("10:00:00.000"), false);
    log.appendReceived(chinese.mid(2) + "\r\n\x1b[3", QStringLiteral("10:00:00.040"), false);
    log.appendReceived("1mE fail\x1b[0m\npart", QStringLiteral("10:00:00.080"), false);
    // The periodic flush makes it readable by other programs while running.
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(contents(), QStringLiteral("[10:00:00.000] RX  I boot 中文\n[10:00:00.080] RX  E fail\n[10:00:00.080] RX  part").toUtf8());
    // Another entry ends the partial line; received text then starts a new one.
    log.appendEntry(QStringLiteral("[10:00:01.000] TX请求  41 54"));
    log.appendReceived("ial\n", QStringLiteral("10:00:01.040"), false);
    // HEX lines, 16 bytes each.
    QByteArray bytes;
    for (int i = 0; i < 18; ++i) bytes.append(char(i));
    log.appendReceived(bytes, QStringLiteral("10:00:02.000"), true);
    // A gap forgets a half-received character and line.
    log.appendReceived("tail " + chinese.left(1), QStringLiteral("10:00:03.000"), false);
    log.breakReceived();
    log.appendReceived("after gap", QStringLiteral("10:00:04.000"), false);
    QVERIFY(log.flush());
    log.stop();
    QVERIFY(!log.isActive());
    QVERIFY(!timer->isActive());
    const QByteArray expected = QStringLiteral(
        "[10:00:00.000] RX  I boot 中文\n"
        "[10:00:00.080] RX  E fail\n"
        "[10:00:00.080] RX  part\n"
        "[10:00:01.000] TX请求  41 54\n"
        "[10:00:01.040] RX  ial\n"
        "[10:00:02.000] RX  00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F\n"
        "[10:00:02.000] RX  10 11\n"
        "[10:00:03.000] RX  tail \n"
        "[10:00:04.000] RX  after gap\n").toUtf8();
    QCOMPARE(contents(), expected);
    QVERIFY(!contents().startsWith("\xef\xbb\xbf"));

    // Starting again on the same file appends; an unfinished last line is closed first.
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Append));
        file.write("no newline");
    }
    QVERIFY(log.start(path));
    log.appendReceived("more\n", QStringLiteral("10:00:05.000"), false);
    log.stop();
    QCOMPARE(contents(), expected + QByteArray("no newline\n[10:00:05.000] RX  more\n"));
    // Nothing is written after stop.
    log.appendReceived("late\n", QStringLiteral("10:00:06.000"), false);
    log.appendEntry(QStringLiteral("late"));
    QVERIFY(!contents().contains("late"));

    // A path that cannot be opened is reported and leaves the log stopped.
    QVERIFY(!log.start(directory.path(), &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!log.isActive());
    QCOMPARE(failures.size(), 0);
}

// Two logs appending to one file would each keep their own write position
// and overwrite each other, so the second one is refused.
void TextLogStreamTests::oneFileHasOneWriter() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("shared.log"));
    ui::TextLogFile first, second;
    first.setOwnerName(QStringLiteral("通道 1"));
    QSignalSpy failures(&second, &ui::TextLogFile::failed);
    QVERIFY(first.start(path));
    first.appendEntry(QStringLiteral("from first"));
    QString error;
    QVERIFY(!second.start(path, &error));
    QVERIFY2(error.contains(QStringLiteral("通道 1")), qPrintable(error));
    QVERIFY(!second.isActive());
    // Another spelling of the same file is still the same file.
    const QFileInfo info(path);
    const QString detour = info.absolutePath() + QStringLiteral("/./") + info.fileName();
    QVERIFY(!second.start(detour, &error));
#ifdef Q_OS_WIN
    QVERIFY(!second.start(info.absolutePath() + QStringLiteral("/SHARED.LOG"), &error));
    QVERIFY(!second.start(QDir::toNativeSeparators(path), &error));
#endif
    // A different file is fine, also one that does not exist yet.
    const QString other = directory.filePath(QStringLiteral("other.log"));
    QVERIFY2(second.start(other, &error), qPrintable(error));
    // ... and is then taken as well.
    ui::TextLogFile third;
    QVERIFY(!third.start(other, &error));
    QVERIFY(!error.isEmpty());
    second.stop();
    QVERIFY(third.start(other));
    third.stop();
    // Restarting a log on its own file is allowed.
    QVERIFY(first.start(path));
    first.appendEntry(QStringLiteral("again"));
    first.stop();
    // Stopping released the file for others.
    QVERIFY2(second.start(path, &error), qPrintable(error));
    second.appendEntry(QStringLiteral("from second"));
    second.stop();
    QCOMPARE(failures.size(), 0);
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("from first\nagain\nfrom second\n"));
    // A destroyed log releases its file too.
    {
        ui::TextLogFile temporary;
        QVERIFY(temporary.start(path));
    }
    QVERIFY(second.start(path));
    second.stop();
}

void TextLogStreamTests::ansiSgrDoesNotCountTowardLongLineLimit() {
    ui::TextLogStream stream;
    const QString almostFull(ui::TextLogStream::MaxLineCharacters - 1, QLatin1Char('x'));
    QCOMPARE(stream.append(almostFull + QStringLiteral("\x1b[32m"), QStringLiteral("a")),
             QStringLiteral("[a] RX  ") + almostFull);
    QCOMPARE(stream.append(QStringLiteral("y\x1b[0m"), QStringLiteral("b")), QStringLiteral("y"));
    QCOMPARE(stream.append(QStringLiteral("z"), QStringLiteral("c")), QStringLiteral(" [长行分段]\n[c] RX  z"));
}

QTEST_GUILESS_MAIN(TextLogStreamTests)
#include "textlogstreamtests.moc"
