#pragma once

#include <QString>

namespace ui {
// Stateful formatter for decoded text. The returned text is incremental;
// the caller owns the document and may discard it independently.
class TextLogStream {
public:
    // A line without a line break is cut into segments of this size, which
    // bounds the cost of laying out, highlighting and searching one block.
    static constexpr qsizetype MaxLineCharacters = 4096;
    static constexpr int MaxDisplayBlocks = 10'000;
    // Upper bound for the text a view keeps, in addition to its block limit.
    static constexpr qsizetype MaxRetainedCharacters = 2 * 1024 * 1024;

    QString append(const QString &decoded, const QString &timestamp);
    void reset();
    // Reset visible line state after another log entry, while retaining CRLF
    // continuity. The caller must put the other entry on its own line.
    void interrupt();

private:
    enum class Escape { None, Introducer, Csi, Osc, OscEscape };
    QString stripControlSequences(const QString &decoded);
    QString pendingSequence_;
    Escape escape_ = Escape::None;
    bool csiIntermediate_ = false;
    qsizetype charactersOnLine_ = 0;
    bool atLineStart_ = true;
    bool afterCarriageReturn_ = false;
    bool lastWasHighSurrogate_ = false;
};
}
