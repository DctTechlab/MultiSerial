#include "core/fielddecoder.h"

#include <QSet>
#include <QtTest>

#include <cmath>
#include <limits>

class FieldDecoderTests : public QObject {
    Q_OBJECT

private slots:
    void numericFields_data();
    void numericFields();
    void byteFields();
    void utf8FrameAndField();
    void invalidAndTruncatedUtf8();
    void utf8SelectionRange_data();
    void utf8SelectionRange();
    void textOrBinaryFrame();
    void hexDumpLayout();
    void hexDumpSelectionRange_data();
    void hexDumpSelectionRange();
    void asciiDisplayIsSafe();
    void errorsAreChinese();
    void boundaries();
    void invalidDefinitions();
    void independentFields();
    void floatingPointSpecials();
    void typeCatalog();
};

void FieldDecoderTests::numericFields_data()
{
    QTest::addColumn<int>("type");
    QTest::addColumn<QByteArray>("bytes");
    QTest::addColumn<QString>("expected");
    const auto row = [](const char *name, ms::FieldType type, const char *hex, const char *expected) {
        QTest::newRow(name) << static_cast<int>(type) << QByteArray::fromHex(hex)
                            << QString::fromLatin1(expected);
    };
    row("u8", ms::FieldType::UInt8, "ff", "255");
    row("i8-min", ms::FieldType::Int8, "80", "-128");
    row("i8-minus-one", ms::FieldType::Int8, "ff", "-1");
    row("u16-le", ms::FieldType::UInt16LE, "3412", "4660");
    row("u16-be", ms::FieldType::UInt16BE, "1234", "4660");
    row("i16-le", ms::FieldType::Int16LE, "feff", "-2");
    row("i16-be", ms::FieldType::Int16BE, "fffe", "-2");
    row("i16-min", ms::FieldType::Int16BE, "8000", "-32768");
    row("u32-le", ms::FieldType::UInt32LE, "78563412", "305419896");
    row("u32-be", ms::FieldType::UInt32BE, "12345678", "305419896");
    row("u32-max", ms::FieldType::UInt32BE, "ffffffff", "4294967295");
    row("i32-le", ms::FieldType::Int32LE, "feffffff", "-2");
    row("i32-be", ms::FieldType::Int32BE, "fffffffe", "-2");
    row("i32-min", ms::FieldType::Int32LE, "00000080", "-2147483648");
    row("float-le", ms::FieldType::Float32LE, "0000c03f", "1.5");
    row("float-be", ms::FieldType::Float32BE, "3fc00000", "1.5");
    row("float-negative-le", ms::FieldType::Float32LE, "000048c1", "-12.5");
    row("float-negative-be", ms::FieldType::Float32BE, "c1480000", "-12.5");
    // Values without an exact binary form show the shortest text that reads
    // back as the same float, not nine significant digits.
    row("float-0.1-be", ms::FieldType::Float32BE, "3dcccccd", "0.1");
    row("float-0.1-le", ms::FieldType::Float32LE, "cdcccc3d", "0.1");
    row("float-3.3-be", ms::FieldType::Float32BE, "40533333", "3.3");
    row("float-3.3-le", ms::FieldType::Float32LE, "33335340", "3.3");
    row("float-negative-3.3", ms::FieldType::Float32BE, "c0533333", "-3.3");
    row("float-25.37", ms::FieldType::Float32BE, "41caf5c3", "25.37");
    row("float-zero", ms::FieldType::Float32BE, "00000000", "0");
    row("float-whole", ms::FieldType::Float32BE, "42c80000", "100");
    row("float-third", ms::FieldType::Float32BE, "3eaaaaab", "0.33333334");
}

void FieldDecoderTests::numericFields()
{
    QFETCH(int, type);
    QFETCH(QByteArray, bytes);
    QFETCH(QString, expected);
    // Deliberately unaligned offset, and length left at its default of one.
    const auto values = ms::decodeFields(QByteArray(1, '\x55') + bytes,
                                        {{QStringLiteral("field"), 1, static_cast<ms::FieldType>(type)}});
    QCOMPARE(values.size(), 1);
    QCOMPARE(values.first().name, QStringLiteral("field"));
    QVERIFY2(values.first().error.isEmpty(), qPrintable(values.first().error));
    QCOMPARE(values.first().value, expected);
}

void FieldDecoderTests::byteFields()
{
    const QByteArray frame = QByteArray::fromHex("00ab0102410042");
    const auto values = ms::decodeFields(frame, {
        {QStringLiteral("hex"), 1, ms::FieldType::Hex, 3},
        {QStringLiteral("ascii"), 4, ms::FieldType::Ascii, 3}
    });
    QCOMPARE(values.at(0).value, QStringLiteral("AB 01 02"));
    QVERIFY(values.at(0).error.isEmpty());
    // An embedded NUL is written out instead of being put into the cell text.
    QCOMPARE(values.at(1).value, QStringLiteral("A\\x00B"));
    QVERIFY(values.at(1).error.isEmpty());
}

void FieldDecoderTests::utf8FrameAndField()
{
    const QString message = QStringLiteral("端口 OK \U0001F600\r\n温度\t25\u2028℃\\n");
    const QByteArray utf8 = message.toUtf8() + '\0';
    QCOMPARE(ms::decodeUtf8Text(utf8), message + QChar(u'\0'));
    QVERIFY(ms::decodeUtf8Text({}).isEmpty());

    const QByteArray frame = QByteArray::fromHex("aaff") + utf8;
    const int width = int(utf8.size());
    const auto fields = ms::decodeFields(frame, {
        {QStringLiteral("message"), 2, ms::FieldType::Utf8, width},
        {QStringLiteral("overrun"), 2, ms::FieldType::Utf8, width + 1},
        {QStringLiteral("negative-length"), 2, ms::FieldType::Utf8, -1}
    });
    QVERIFY(fields.at(0).error.isEmpty());
    QCOMPARE(fields.at(0).value, QStringLiteral("端口 OK \U0001F600\\r\\n温度\\t25\\u2028℃\\\\n\\x00"));
    QCOMPARE(fields.at(1).error, QStringLiteral("字段超出帧长度"));
    QCOMPARE(fields.at(2).error, QStringLiteral("长度须大于 0"));
}

void FieldDecoderTests::invalidAndTruncatedUtf8()
{
    // A bad byte between printable characters remains visible.
    const QByteArray bytes = QByteArray::fromHex("41ff42e4b8ad");
    QCOMPARE(ms::decodeUtf8Text(bytes), QStringLiteral("A\uFFFDB中"));
    const auto fields = ms::decodeFields(bytes, {
        {QStringLiteral("bad-byte"), 0, ms::FieldType::Utf8, 3},
        {QStringLiteral("cut-short"), 3, ms::FieldType::Utf8, 1},
        {QStringLiteral("starts-inside"), 5, ms::FieldType::Utf8, 1},
        {QStringLiteral("complete"), 3, ms::FieldType::Utf8, 3}
    });
    QCOMPARE(fields.at(0).value, QStringLiteral("A\uFFFDB"));
    QCOMPARE(fields.at(1).value, QStringLiteral("\uFFFD"));
    QCOMPARE(fields.at(2).value, QStringLiteral("\uFFFD"));
    QCOMPARE(fields.at(3).value, QStringLiteral("中"));
    QCOMPARE(ms::decodeUtf8Text(QByteArray::fromHex("41e4")), QStringLiteral("A\uFFFD"));
}

void FieldDecoderTests::utf8SelectionRange_data()
{
    QTest::addColumn<QByteArray>("frame");
    QTest::addColumn<int>("start");
    QTest::addColumn<int>("end");
    QTest::addColumn<int>("offset");
    QTest::addColumn<int>("length");
    // The preview contains A中, a paragraph break, an emoji, another break,
    // B中, a paragraph separator and é. Its leading UTF-8 BOM is invisible.
    const auto text = QByteArray::fromHex("efbbbf41e4b8ad0d0af09f98800d42e4b8ade280a9c3a9");
    QTest::newRow("first-glyph") << text << 0 << 1 << 3 << 1;
    QTest::newRow("whole-preview") << text << 0 << 10 << 3 << 20;
    QTest::newRow("second-occurrence") << text << 7 << 8 << 15 << 3;
    QTest::newRow("crlf-emoji-cr") << text << 2 << 6 << 7 << 7;
    QTest::newRow("unicode-separator-and-accent") << text << 8 << 10 << 18 << 5;
    QTest::newRow("end-between-surrogates") << text << 3 << 4 << -1 << 0;
    QTest::newRow("start-between-surrogates") << text << 4 << 5 << -1 << 0;
    QTest::newRow("empty") << text << 5 << 5 << -1 << 0;
    QTest::newRow("past-document-end") << text << 0 << 11 << -1 << 0;
    // FF and a truncated E2 82 each produce one replacement per byte.
    // EF BF BD produces the same visible character but consumes three bytes.
    const auto mixed = QByteArray::fromHex("ff41efbfbde4b8ade282");
    QTest::newRow("malformed-prefix") << mixed << 0 << 1 << 0 << 1;
    QTest::newRow("literal-replacement") << mixed << 2 << 3 << 2 << 3;
    QTest::newRow("text-amid-invalid-bytes") << mixed << 3 << 4 << 5 << 3;
    QTest::newRow("truncated-tail") << mixed << 4 << 6 << 8 << 2;
}

void FieldDecoderTests::utf8SelectionRange()
{
    QFETCH(QByteArray, frame);
    QFETCH(int, start);
    QFETCH(int, end);
    QFETCH(int, offset);
    QFETCH(int, length);
    const auto range = ms::utf8SelectionRange(frame, start, end);
    QCOMPARE(range.has_value(), offset >= 0);
    if (range) {
        QCOMPARE(range->offset, offset);
        QCOMPARE(range->length, length);
    }
}

void FieldDecoderTests::textOrBinaryFrame()
{
    QVERIFY(ms::looksLikeText(QByteArray()));
    QVERIFY(ms::looksLikeText(QByteArray("hello\tworld\r\n")));
    QVERIFY(ms::looksLikeText(QStringLiteral("温度 OK").toUtf8()));
    QVERIFY(ms::looksLikeText(QByteArray("\x1b[31mred\x1b[0m")));
    QVERIFY(!ms::looksLikeText(QByteArray::fromHex("010300000014 45c5")));
    QVERIFY(!ms::looksLikeText(QByteArray("abc\0", 4)));
    QVERIFY(!ms::looksLikeText(QByteArray("\x7f")));
    QVERIFY(!ms::looksLikeText(QByteArray("\xff\xfe")));
    // An incomplete final UTF-8 character.
    QVERIFY(!ms::looksLikeText(QByteArray("OK \xe6\xb8")));
}

void FieldDecoderTests::hexDumpLayout()
{
    QCOMPARE(ms::hexDumpText(QByteArray()), QString());
    QCOMPARE(ms::hexDumpText(QByteArray("AB\0", 3)),
             QStringLiteral("0000  41 42 00 ").leftJustified(56, u' ') + QStringLiteral("AB."));
    QByteArray bytes;
    for (int i = 0; i < 20; ++i) bytes.append(char(i));
    const QStringList lines = ms::hexDumpText(bytes).split(u'\n');
    QCOMPARE(lines.size(), 2);
    QCOMPARE(lines[0], QStringLiteral("0000  00 01 02 03 04 05 06 07  08 09 0A 0B 0C 0D 0E 0F  ................"));
    QCOMPARE(lines[1], QStringLiteral("0010  10 11 12 13 ").leftJustified(56, u' ') + QStringLiteral("...."));
    QCOMPARE(ms::hexDumpLineLength(16), 72);

    // The narrow layout: 8 bytes per line with the gap after the fourth.
    const QStringList narrow = ms::hexDumpText(bytes, 8).split(u'\n');
    QCOMPARE(narrow.size(), 3);
    QCOMPARE(narrow[0], QStringLiteral("0000  00 01 02 03  04 05 06 07  ........"));
    QCOMPARE(narrow[2], QStringLiteral("0010  10 11 12 13 ").leftJustified(32, u' ') + QStringLiteral("...."));
    QCOMPARE(ms::hexDumpLineLength(8), 40);
    // Byte 9 (line 1, cell 1) and the text characters of bytes 8-10.
    auto range = ms::hexDumpSelectionRange(int(bytes.size()), 41 + 9, 41 + 11, 8);
    QVERIFY(range && range->offset == 9 && range->length == 1);
    range = ms::hexDumpSelectionRange(int(bytes.size()), 41 + 32, 41 + 35, 8);
    QVERIFY(range && range->offset == 8 && range->length == 3);
    // Any other width falls back to 16 bytes per line.
    QCOMPARE(ms::hexDumpText(bytes, 5), ms::hexDumpText(bytes));
}

void FieldDecoderTests::hexDumpSelectionRange_data()
{
    // A 20-byte frame: line 0 holds bytes 0-15 (72 characters plus the line
    // break), line 1 starts at position 73. Byte i of a line has its HEX
    // digits at column 6 + 3i (+1 from byte 8 on) and its character at 56 + i.
    QTest::addColumn<int>("start");
    QTest::addColumn<int>("end");
    QTest::addColumn<int>("offset");
    QTest::addColumn<int>("length");
    QTest::newRow("one-byte") << 12 << 14 << 2 << 1;
    QTest::newRow("partial-cells") << 10 << 17 << 1 << 3;
    QTest::newRow("across-middle-gap") << 27 << 33 << 7 << 2;
    QTest::newRow("across-lines") << 49 << 84 << 14 << 4;
    QTest::newRow("text-column") << 59 << 62 << 3 << 3;
    QTest::newRow("text-across-lines") << 71 << 131 << 15 << 3;
    QTest::newRow("whole-dump") << 0 << 133 << 0 << 20;
    QTest::newRow("offset-only") << 0 << 4 << -1 << 0;
    QTest::newRow("spacing-only") << 4 << 6 << -1 << 0;
    QTest::newRow("past-end") << 0 << 134 << -1 << 0;
    QTest::newRow("empty") << 12 << 12 << -1 << 0;
}

void FieldDecoderTests::hexDumpSelectionRange()
{
    QFETCH(int, start);
    QFETCH(int, end);
    QFETCH(int, offset);
    QFETCH(int, length);
    QByteArray bytes;
    for (int i = 0; i < 20; ++i) bytes.append(char(i));
    QCOMPARE(ms::hexDumpText(bytes).size(), 133);
    const auto range = ms::hexDumpSelectionRange(int(bytes.size()), start, end);
    QCOMPARE(range.has_value(), offset >= 0);
    if (range) {
        QCOMPARE(range->offset, offset);
        QCOMPARE(range->length, length);
    }
    QVERIFY(!ms::hexDumpSelectionRange(0, 0, 1));
}

void FieldDecoderTests::asciiDisplayIsSafe()
{
    const auto ascii = [](const QByteArray &bytes) {
        const auto values = ms::decodeFields(bytes, {{QStringLiteral("text"), 0, ms::FieldType::Ascii, int(bytes.size())}});
        return values.first().error.isEmpty() ? values.first().value : QStringLiteral("error: ") + values.first().error;
    };
    QCOMPARE(ascii("Plain text ~!"), QStringLiteral("Plain text ~!"));
    // NUL padding of a fixed-width string is dropped; the frame is unchanged.
    QCOMPARE(ascii(QByteArray("AB\0\0\0\0\0\0", 8)), QStringLiteral("AB"));
    QCOMPARE(ascii(QByteArray(4, '\0')), QString());
    // Only trailing NULs are padding.
    QCOMPARE(ascii(QByteArray("\0A\0", 3)), QStringLiteral("\\x00A"));
    // Line breaks and other control bytes do not reach the cell.
    QCOMPARE(ascii("OK\r\n"), QStringLiteral("OK\\x0D\\x0A"));
    QCOMPARE(ascii(QByteArray::fromHex("091b7f")), QStringLiteral("\\x09\\x1B\\x7F"));
    // Bytes from 0x80 show their value instead of a Latin-1 letter.
    QCOMPARE(ascii(QByteArray::fromHex("41e480ff")), QStringLiteral("A\\xE4\\x80\\xFF"));
    // A backslash is doubled: the text "\x01" and the byte 0x01 look different.
    QCOMPARE(ascii(QByteArray::fromHex("01")), QStringLiteral("\\x01"));
    QCOMPARE(ascii(QByteArray::fromHex("5c783031")), QStringLiteral("\\\\x01"));
    QCOMPARE(ascii("C:\\dir"), QStringLiteral("C:\\\\dir"));
    QCOMPARE(ascii(QByteArray::fromHex("5c5c")), QStringLiteral("\\\\\\\\"));
    for (const QChar ch : ascii(QByteArray::fromHex("000102417f80ff0d0a00")))
        QVERIFY(ch.unicode() >= 0x20 && ch.unicode() < 0x7f);
}

void FieldDecoderTests::errorsAreChinese()
{
    const auto values = ms::decodeFields(QByteArray(2, '\0'), {
        {QStringLiteral("negative-offset"), -1, ms::FieldType::UInt8},
        {QStringLiteral("zero-length"), 0, ms::FieldType::Hex, 0},
        {QStringLiteral("past-end"), 1, ms::FieldType::UInt16BE},
        {QStringLiteral("unknown"), 0, static_cast<ms::FieldType>(999)}
    });
    for (const auto &value : values) {
        bool cjk = false;
        for (const QChar ch : value.error) cjk |= ch.unicode() >= 0x4e00 && ch.unicode() <= 0x9fff;
        QVERIFY2(cjk, qPrintable(value.name));
    }
}

void FieldDecoderTests::boundaries()
{
    const QByteArray frame = QByteArray::fromHex("001234");
    const auto values = ms::decodeFields(frame, {
        {QStringLiteral("exact-end"), 1, ms::FieldType::UInt16BE},
        {QStringLiteral("past-end"), 2, ms::FieldType::UInt16BE},
        {QStringLiteral("empty-tail"), 3, ms::FieldType::UInt8},
        {QStringLiteral("huge-offset"), std::numeric_limits<int>::max(), ms::FieldType::UInt32LE},
        {QStringLiteral("huge-length"), 1, ms::FieldType::Hex, std::numeric_limits<int>::max()}
    });
    QCOMPARE(values.first().value, QStringLiteral("4660"));
    QVERIFY(values.first().error.isEmpty());
    for (int i = 1; i < values.size(); ++i) {
        QVERIFY(!values.at(i).error.isEmpty());
        QVERIFY(values.at(i).value.isEmpty());
    }
    const auto empty = ms::decodeFields({}, {{QStringLiteral("empty"), 0, ms::FieldType::UInt8}});
    QVERIFY(!empty.first().error.isEmpty());
    QVERIFY(ms::decodeFields(frame, {}).isEmpty());
}

void FieldDecoderTests::invalidDefinitions()
{
    const auto values = ms::decodeFields(QByteArray(8, '\0'), {
        {QStringLiteral("negative-offset"), -1, ms::FieldType::UInt8},
        {QStringLiteral("negative-length"), 0, ms::FieldType::Hex, -1},
        {QStringLiteral("negative-ascii-length"), 0, ms::FieldType::Ascii, -4},
        {QStringLiteral("zero-length"), 0, ms::FieldType::Hex, 0},
        {QStringLiteral("negative-numeric-length"), 0, ms::FieldType::UInt16LE, -1},
        {QStringLiteral("unknown"), 0, static_cast<ms::FieldType>(999)}
    });
    for (const auto &value : values) {
        QVERIFY2(!value.error.isEmpty(), qPrintable(value.name));
        QVERIFY(value.value.isEmpty());
    }
    QCOMPARE(ms::fieldTypeName(static_cast<ms::FieldType>(999)), QStringLiteral("Unknown"));
}

void FieldDecoderTests::independentFields()
{
    const auto values = ms::decodeFields(QByteArray::fromHex("2a"), {
        {QStringLiteral("bad"), 4, ms::FieldType::UInt32LE},
        {QStringLiteral("good"), 0, ms::FieldType::UInt8}
    });
    QCOMPARE(values.size(), 2);
    QVERIFY(!values.at(0).error.isEmpty());
    QCOMPARE(values.at(1).value, QStringLiteral("42"));
    QVERIFY(values.at(1).error.isEmpty());
}

void FieldDecoderTests::floatingPointSpecials()
{
    const auto values = ms::decodeFields(QByteArray::fromHex("7f8000007fc00000"), {
        {QStringLiteral("infinity"), 0, ms::FieldType::Float32BE},
        {QStringLiteral("nan"), 4, ms::FieldType::Float32BE}
    });
    QCOMPARE(values.at(0).value, QStringLiteral("inf"));
    QCOMPARE(values.at(1).value, QStringLiteral("nan"));
    const auto negative = ms::decodeFields(QByteArray::fromHex("ff800000ffc00000"), {
        {QStringLiteral("negative-infinity"), 0, ms::FieldType::Float32BE},
        {QStringLiteral("negative-nan"), 4, ms::FieldType::Float32BE}
    });
    QCOMPARE(negative.at(0).value, QStringLiteral("-inf"));
    QCOMPARE(negative.at(1).value, QStringLiteral("nan"));
    QVERIFY(values.at(0).error.isEmpty());
    QVERIFY(values.at(1).error.isEmpty());
}

void FieldDecoderTests::typeCatalog()
{
    const auto types = ms::fieldTypes();
    QCOMPARE(types.size(), 15);
    QCOMPARE(ms::fieldTypeName(ms::FieldType::Utf8), QStringLiteral("UTF-8"));
    QVERIFY(types.contains(ms::FieldType::Utf8));
    QSet<int> seen;
    QSet<QString> names;
    for (const auto type : types) {
        QVERIFY(!seen.contains(static_cast<int>(type)));
        seen.insert(static_cast<int>(type));
        const auto name = ms::fieldTypeName(type);
        QVERIFY(!name.isEmpty());
        QVERIFY(name != QStringLiteral("Unknown"));
        QVERIFY(!names.contains(name));
        names.insert(name);
    }
}

QTEST_APPLESS_MAIN(FieldDecoderTests)
#include "fielddecodertests.moc"
