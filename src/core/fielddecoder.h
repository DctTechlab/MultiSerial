#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QString>
#include <optional>

namespace ms {

enum class FieldType {
    UInt8,
    Int8,
    UInt16LE,
    UInt16BE,
    Int16LE,
    Int16BE,
    UInt32LE,
    UInt32BE,
    Int32LE,
    Int32BE,
    Float32LE,
    Float32BE,
    Hex,
    Ascii,
    Utf8
};

struct FieldSpec {
    QString name;
    int offset = 0;
    FieldType type = FieldType::UInt8;
    // Byte arrays and text consume this many bytes. Scalar types use their own width.
    int length = 1;
};

struct FieldValue {
    QString name;
    QString value;
    QString error;
};

struct ByteRange {
    int offset;
    int length;
};

// Offsets are relative to the supplied frame. Each field is decoded independently;
// an invalid field returns an error and an empty value without aborting other fields.
// Float32 is the shortest decimal that reads back as the same value. Ascii drops
// trailing NUL padding and writes every non-printable byte as \xNN.
QList<FieldValue> decodeFields(const QByteArray &frame, const QList<FieldSpec> &fields);
// Decode one complete frame. Line breaks are preserved; malformed UTF-8
// (including an incomplete final character) is displayed as U+FFFD.
QString decodeUtf8Text(QByteArrayView bytes);
// Map the half-open selection in the plain-text frame preview to the source bytes.
// An empty selection, a split surrogate pair or an out-of-range position is invalid.
std::optional<ByteRange> utf8SelectionRange(QByteArrayView frame, int selectionStart, int selectionEnd);
// True when the frame reads as text: valid UTF-8 whose only control bytes are
// tab, CR, LF and ESC. Binary protocol frames are shown as a hex dump instead.
bool looksLikeText(QByteArrayView bytes);
// Classic hex dump, 16 (or 8) bytes per line: "0010  01 02 … 08  09 … 10  ..text..".
// Lines are separated by '\n' without a trailing newline. Any value other
// than 8 bytes per line means 16.
QString hexDumpText(QByteArrayView bytes, int bytesPerLine = 16);
// Characters in one full line of hexDumpText().
int hexDumpLineLength(int bytesPerLine = 16);
// Map the half-open selection in hexDumpText() of a frame of frameSize bytes to
// the bytes it covers. A selection starting in the HEX column is read by the
// HEX column, one starting in the text column by that column. A selection that
// covers no byte (only offsets or spacing) is invalid.
std::optional<ByteRange> hexDumpSelectionRange(int frameSize, int selectionStart, int selectionEnd, int bytesPerLine = 16);
QString fieldTypeName(FieldType type);
// Fixed size in bytes, 0 for a variable-width field, -1 for an unknown type.
int fixedFieldWidth(FieldType type);
QList<FieldType> fieldTypes();

} // namespace ms
