#include "fielddecoder.h"
#include "core/language.h"

#include <QStringDecoder>
#include <QtEndian>

#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>

namespace ms {

int fixedFieldWidth(FieldType type)
{
    switch (type) {
    case FieldType::UInt8:
    case FieldType::Int8:
        return 1;
    case FieldType::UInt16LE:
    case FieldType::UInt16BE:
    case FieldType::Int16LE:
    case FieldType::Int16BE:
        return 2;
    case FieldType::UInt32LE:
    case FieldType::UInt32BE:
    case FieldType::Int32LE:
    case FieldType::Int32BE:
    case FieldType::Float32LE:
    case FieldType::Float32BE:
        return 4;
    case FieldType::Hex:
    case FieldType::Ascii:
    case FieldType::Utf8:
        return 0;
    }
    return -1;
}

namespace {

template<typename Signed, typename Unsigned>
Signed signedBits(Unsigned bits)
{
    static_assert(sizeof(Signed) == sizeof(Unsigned));
    Signed value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

QString floatBits(quint32 bits)
{
    static_assert(sizeof(float) == sizeof(quint32));
    static_assert(std::numeric_limits<float>::is_iec559);
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    if (std::isnan(value)) return QStringLiteral("nan");
    if (std::isinf(value)) return value < 0 ? QStringLiteral("-inf") : QStringLiteral("inf");
    // Shortest decimal text that reads back as the same float: 3.3f shows as
    // 3.3, not 3.29999995.
    char text[64];
    const auto result = std::to_chars(text, text + sizeof(text), value);
    if (result.ec != std::errc())
        return QString::number(value, 'g', std::numeric_limits<float>::max_digits10);
    return QString::fromLatin1(text, result.ptr - text);
}

void appendEscapedByte(QString &text, uchar byte)
{
    static const char digits[] = "0123456789ABCDEF";
    text.append(QLatin1String("\\x"));
    text.append(QLatin1Char(digits[byte >> 4]));
    text.append(QLatin1Char(digits[byte & 0x0f]));
}

// Text that is safe in a table cell: trailing NUL padding is dropped and every
// byte that is not printable ASCII is written as \xNN. A backslash in the
// data is doubled, so text that reads "\x01" cannot be taken for byte 0x01.
QString asciiText(const char *data, int width)
{
    while (width > 0 && data[width - 1] == '\0') --width;
    QString text;
    text.reserve(width);
    for (int i = 0; i < width; ++i) {
        const uchar byte = static_cast<uchar>(data[i]);
        if (byte == '\\') {
            text.append(QLatin1String("\\\\"));
        } else if (byte >= 0x20 && byte < 0x7f) {
            text.append(QLatin1Char(static_cast<char>(byte)));
        } else {
            appendEscapedByte(text, byte);
        }
    }
    return text;
}

QString utf8FieldText(QByteArrayView bytes)
{
    const QString decoded = decodeUtf8Text(bytes);
    QString text;
    text.reserve(decoded.size());
    for (const QChar ch : decoded) {
        switch (ch.unicode()) {
        case '\\': text.append(QLatin1String("\\\\")); break;
        case '\r': text.append(QLatin1String("\\r")); break;
        case '\n': text.append(QLatin1String("\\n")); break;
        case '\t': text.append(QLatin1String("\\t")); break;
        case QChar::LineSeparator: text.append(QLatin1String("\\u2028")); break;
        case QChar::ParagraphSeparator: text.append(QLatin1String("\\u2029")); break;
        default:
            if (ch.category() == QChar::Other_Control) {
                appendEscapedByte(text, static_cast<uchar>(ch.unicode()));
            } else {
                text.append(ch);
            }
        }
    }
    return text;
}

QString decodeValue(const QByteArray &frame, const FieldSpec &field, int width)
{
    const auto *bytes = reinterpret_cast<const uchar *>(frame.constData() + field.offset);
    switch (field.type) {
    case FieldType::UInt8:
        return QString::number(*bytes);
    case FieldType::Int8:
        return QString::number(signedBits<qint8>(*bytes));
    case FieldType::UInt16LE:
        return QString::number(qFromLittleEndian<quint16>(bytes));
    case FieldType::UInt16BE:
        return QString::number(qFromBigEndian<quint16>(bytes));
    case FieldType::Int16LE:
        return QString::number(signedBits<qint16>(qFromLittleEndian<quint16>(bytes)));
    case FieldType::Int16BE:
        return QString::number(signedBits<qint16>(qFromBigEndian<quint16>(bytes)));
    case FieldType::UInt32LE:
        return QString::number(qFromLittleEndian<quint32>(bytes));
    case FieldType::UInt32BE:
        return QString::number(qFromBigEndian<quint32>(bytes));
    case FieldType::Int32LE:
        return QString::number(signedBits<qint32>(qFromLittleEndian<quint32>(bytes)));
    case FieldType::Int32BE:
        return QString::number(signedBits<qint32>(qFromBigEndian<quint32>(bytes)));
    case FieldType::Float32LE:
        return floatBits(qFromLittleEndian<quint32>(bytes));
    case FieldType::Float32BE:
        return floatBits(qFromBigEndian<quint32>(bytes));
    case FieldType::Hex:
        return QString::fromLatin1(frame.mid(field.offset, width).toHex(' ').toUpper());
    case FieldType::Ascii:
        return asciiText(frame.constData() + field.offset, width);
    case FieldType::Utf8:
        return utf8FieldText(QByteArrayView(frame).sliced(field.offset, width));
    }
    return {};
}

} // namespace

QString decodeUtf8Text(QByteArrayView bytes)
{
    return QString::fromUtf8(bytes);
}

std::optional<ByteRange> utf8SelectionRange(QByteArrayView frame, int selectionStart, int selectionEnd)
{
    if (selectionStart < 0 || selectionEnd <= selectionStart || selectionEnd > frame.size()
        || frame.size() > std::numeric_limits<int>::max()) return std::nullopt;

    const QString decoded = decodeUtf8Text(frame);
    // QString::fromUtf8 consumes a leading BOM. QTextDocument consumes CRLF
    // as one paragraph break; all its other line/block separators take one position.
    int byte = frame.startsWith("\xef\xbb\xbf") ? 3 : 0;
    int cursor = 0;
    int firstByte = -1;
    for (int i = 0; i < decoded.size() && cursor < selectionEnd; ++i) {
        if (cursor == selectionStart) firstByte = byte;
        const QChar ch = decoded.at(i);
        if (ch == u'\r' && i + 1 < decoded.size() && decoded.at(i + 1) == u'\n') {
            ++i;
            byte += 2;
        } else if (ch.isHighSurrogate()) {
            ++i;
            ++cursor;
            byte += 4;
        } else if (ch == QChar::ReplacementCharacter) {
            // A literal U+FFFD occupies three bytes. Qt's stateless decoder
            // emits one U+FFFD per malformed source byte, including a truncated tail.
            byte += frame.sliced(byte).startsWith("\xef\xbf\xbd") ? 3 : 1;
        } else {
            byte += ch.unicode() < 0x80 ? 1 : ch.unicode() < 0x800 ? 2 : 3;
        }
        ++cursor;
    }
    if (firstByte < 0 || cursor != selectionEnd) return std::nullopt;
    return ByteRange{firstByte, byte - firstByte};
}

bool looksLikeText(QByteArrayView bytes)
{
    for (const char c : bytes) {
        const auto byte = static_cast<uchar>(c);
        if ((byte < 0x20 && byte != '\t' && byte != '\n' && byte != '\r' && byte != 0x1b) || byte == 0x7f)
            return false;
    }
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString decoded = decoder.decode(bytes);
    Q_UNUSED(decoded);
    return !decoder.hasError();
}

namespace {
// Column layout of one hex dump line: a 4-digit offset, two spaces, one
// "XX " cell per byte with one extra space after the first half, one more
// space, then one text character per byte.
struct DumpLayout {
    int bytesPerLine;
    static constexpr int hexColumn = 6;
    int textColumn() const { return hexColumn + bytesPerLine * 3 + 1 + 1; }
    int lineStride() const { return textColumn() + bytesPerLine + 1; }
    int cellColumn(int index) const { return hexColumn + 3 * index + (index >= bytesPerLine / 2 ? 1 : 0); }
};

int validBytesPerLine(int bytesPerLine)
{
    return bytesPerLine == 8 ? 8 : 16;
}
}

QString hexDumpText(QByteArrayView bytes, int bytesPerLine)
{
    static const char digits[] = "0123456789ABCDEF";
    const DumpLayout layout{validBytesPerLine(bytesPerLine)};
    const int perLine = layout.bytesPerLine;
    const qsizetype size = bytes.size();
    QString text;
    text.reserve((size + perLine - 1) / perLine * layout.lineStride());
    for (qsizetype line = 0; line < size; line += perLine) {
        if (line) text.append(QLatin1Char('\n'));
        const int count = int(qMin<qsizetype>(perLine, size - line));
        text.append(QStringLiteral("%1").arg(line, 4, 16, QLatin1Char('0')).toUpper());
        text.append(QLatin1String("  "));
        for (int i = 0; i < perLine; ++i) {
            if (i == perLine / 2) text.append(QLatin1Char(' '));
            if (i < count) {
                const auto byte = static_cast<uchar>(bytes[line + i]);
                text.append(QLatin1Char(digits[byte >> 4]));
                text.append(QLatin1Char(digits[byte & 0x0f]));
                text.append(QLatin1Char(' '));
            } else {
                text.append(QLatin1String("   "));
            }
        }
        text.append(QLatin1Char(' '));
        for (int i = 0; i < count; ++i) {
            const auto byte = static_cast<uchar>(bytes[line + i]);
            text.append(byte >= 0x20 && byte < 0x7f ? QLatin1Char(char(byte)) : QLatin1Char('.'));
        }
    }
    return text;
}

int hexDumpLineLength(int bytesPerLine)
{
    const DumpLayout layout{validBytesPerLine(bytesPerLine)};
    return layout.lineStride() - 1;
}

std::optional<ByteRange> hexDumpSelectionRange(int frameSize, int selectionStart, int selectionEnd, int bytesPerLine)
{
    if (frameSize <= 0 || selectionStart < 0 || selectionEnd <= selectionStart) return std::nullopt;
    const DumpLayout layout{validBytesPerLine(bytesPerLine)};
    const int perLine = layout.bytesPerLine;
    const int stride = layout.lineStride();
    const int textColumn = layout.textColumn();
    const int lines = (frameSize + perLine - 1) / perLine;
    const int lastLineBytes = frameSize - (lines - 1) * perLine;
    const int textLength = (lines - 1) * stride + textColumn + lastLineBytes;
    if (selectionEnd > textLength) return std::nullopt;

    const auto bytesOnLine = [&](int line) { return line == lines - 1 ? lastLineBytes : perLine; };
    const int startLine = selectionStart / stride;
    const int startColumn = selectionStart % stride;
    // The gap just before the text column belongs to the text side.
    const bool textSide = startColumn >= textColumn - 1;

    // First byte whose cell begins at or after the column (or contains it).
    const auto firstAtOrAfter = [&](int line, int column) {
        const int count = bytesOnLine(line);
        if (textSide) {
            const int index = qMax(0, column - textColumn);
            return index < count ? line * perLine + index : (line + 1) * perLine;
        }
        for (int i = 0; i < count; ++i) {
            if (column < layout.cellColumn(i) + 2) return line * perLine + i;
        }
        return (line + 1) * perLine;
    };
    // Last byte whose cell begins at or before the column.
    const auto lastAtOrBefore = [&](int line, int column) {
        const int count = bytesOnLine(line);
        if (textSide) {
            if (column < textColumn) return line * perLine - 1;
            return line * perLine + qMin(column - textColumn, count - 1);
        }
        for (int i = count - 1; i >= 0; --i) {
            if (column >= layout.cellColumn(i)) return line * perLine + i;
        }
        return line * perLine - 1;
    };

    const int lastChar = selectionEnd - 1;
    const int first = firstAtOrAfter(startLine, startColumn);
    const int last = qMin(frameSize - 1, lastAtOrBefore(lastChar / stride, lastChar % stride));
    if (first > last || first >= frameSize) return std::nullopt;
    return ByteRange{first, last - first + 1};
}

QList<FieldValue> decodeFields(const QByteArray &frame, const QList<FieldSpec> &fields)
{
    QList<FieldValue> values;
    values.reserve(fields.size());
    for (const auto &field : fields) {
        FieldValue result{field.name, {}, {}};
        const int fixedWidth = fixedFieldWidth(field.type);
        const int width = fixedWidth == 0 ? field.length : fixedWidth;
        if (fixedWidth < 0) {
            result.error = ms::localized("未知的字段类型", "Unknown field type");
        } else if (field.offset < 0) {
            result.error = ms::localized("偏移不能为负数", "Offset cannot be negative");
        } else if (field.length <= 0) {
            result.error = ms::localized("长度须大于 0", "Length must be greater than zero");
        } else if (field.offset > frame.size() || width > frame.size() - field.offset) {
            // Subtraction after checking offset avoids offset + width overflow.
            result.error = ms::localized("字段超出帧长度", "Field extends past the end of the frame");
        } else {
            result.value = decodeValue(frame, field, width);
        }
        values.append(result);
    }
    return values;
}

QString fieldTypeName(FieldType type)
{
    switch (type) {
    case FieldType::UInt8: return QStringLiteral("UInt8");
    case FieldType::Int8: return QStringLiteral("Int8");
    case FieldType::UInt16LE: return QStringLiteral("UInt16 LE");
    case FieldType::UInt16BE: return QStringLiteral("UInt16 BE");
    case FieldType::Int16LE: return QStringLiteral("Int16 LE");
    case FieldType::Int16BE: return QStringLiteral("Int16 BE");
    case FieldType::UInt32LE: return QStringLiteral("UInt32 LE");
    case FieldType::UInt32BE: return QStringLiteral("UInt32 BE");
    case FieldType::Int32LE: return QStringLiteral("Int32 LE");
    case FieldType::Int32BE: return QStringLiteral("Int32 BE");
    case FieldType::Float32LE: return QStringLiteral("Float32 LE");
    case FieldType::Float32BE: return QStringLiteral("Float32 BE");
    case FieldType::Hex: return QStringLiteral("Hex");
    case FieldType::Ascii: return QStringLiteral("ASCII");
    case FieldType::Utf8: return QStringLiteral("UTF-8");
    }
    return QStringLiteral("Unknown");
}

QList<FieldType> fieldTypes()
{
    return {
        FieldType::UInt8, FieldType::Int8,
        FieldType::UInt16LE, FieldType::UInt16BE,
        FieldType::Int16LE, FieldType::Int16BE,
        FieldType::UInt32LE, FieldType::UInt32BE,
        FieldType::Int32LE, FieldType::Int32BE,
        FieldType::Float32LE, FieldType::Float32BE,
        FieldType::Hex, FieldType::Ascii, FieldType::Utf8
    };
}

} // namespace ms
