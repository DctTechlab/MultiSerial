#include "textlogstream.h"
#include "core/language.h"

namespace ui {
QString TextLogStream::stripControlSequences(const QString &decoded) {
    constexpr QChar escape{0x1b};
    constexpr QChar bell{0x07};
    constexpr QChar c1Csi{0x9b};
    constexpr QChar c1Osc{0x9d};
    constexpr QChar c1Terminator{0x9c};
    if (escape_ == Escape::None && !decoded.contains(escape) && !decoded.contains(c1Csi) && !decoded.contains(c1Osc))
        return decoded;

    // Complete CSI and OSC sequences are dropped. A malformed or over-long
    // one is shown as received, so the lookahead stays bounded.
    constexpr qsizetype maxCsiLength = 128;
    constexpr qsizetype maxOscLength = 256;
    QString visible;
    visible.reserve(decoded.size());
    const auto abandon = [&] {
        visible += pendingSequence_;
        pendingSequence_.clear();
        escape_ = Escape::None;
    };
    const auto discard = [&] {
        pendingSequence_.clear();
        escape_ = Escape::None;
    };
    for (const QChar ch : decoded) {
        const char16_t code = ch.unicode();
        if (escape_ == Escape::Introducer) {
            if (ch == QLatin1Char('[') || ch == QLatin1Char(']')) {
                pendingSequence_ += ch;
                escape_ = ch == QLatin1Char('[') ? Escape::Csi : Escape::Osc;
                csiIntermediate_ = false;
                continue;
            }
            abandon();
        } else if (escape_ == Escape::Csi) {
            // Parameter bytes, then intermediate bytes, then one final byte.
            if (code >= 0x40 && code <= 0x7e) {
                discard();
                continue;
            }
            const bool parameter = code >= 0x30 && code <= 0x3f && !csiIntermediate_;
            const bool intermediate = code >= 0x20 && code <= 0x2f;
            if ((parameter || intermediate) && pendingSequence_.size() < maxCsiLength) {
                csiIntermediate_ = csiIntermediate_ || intermediate;
                pendingSequence_ += ch;
                continue;
            }
            abandon();
        } else if (escape_ == Escape::Osc) {
            if (ch == bell || ch == c1Terminator) {
                discard();
                continue;
            }
            if (ch == escape) {
                pendingSequence_ += ch;
                escape_ = Escape::OscEscape;
                continue;
            }
            // The string part of an OSC holds printable characters only.
            if (code >= 0x20 && ch != c1Csi && ch != c1Osc && pendingSequence_.size() < maxOscLength) {
                pendingSequence_ += ch;
                continue;
            }
            abandon();
        } else if (escape_ == Escape::OscEscape) {
            if (ch == QLatin1Char('\\')) {
                discard();
                continue;
            }
            // Not a string terminator: the ESC starts something else.
            pendingSequence_.chop(1);
            abandon();
            pendingSequence_ = escape;
            escape_ = Escape::Introducer;
            if (ch == QLatin1Char('[') || ch == QLatin1Char(']')) {
                pendingSequence_ += ch;
                escape_ = ch == QLatin1Char('[') ? Escape::Csi : Escape::Osc;
                csiIntermediate_ = false;
                continue;
            }
            abandon();
        }
        if (ch == escape) {
            pendingSequence_ = ch;
            escape_ = Escape::Introducer;
        } else if (ch == c1Csi || ch == c1Osc) {
            pendingSequence_ = ch;
            escape_ = ch == c1Csi ? Escape::Csi : Escape::Osc;
            csiIntermediate_ = false;
        } else {
            visible += ch;
        }
    }
    return visible;
}

QString TextLogStream::append(const QString &decoded, const QString &timestamp) {
    const QString visible = stripControlSequences(decoded);
    QString output;
    output.reserve(visible.size());
    const QString prefix = QStringLiteral("[%1] RX  ").arg(timestamp);
    for (const QChar ch : visible) {
        if (afterCarriageReturn_) {
            afterCarriageReturn_ = false;
            if (ch == QLatin1Char('\n')) continue;
        }
        if (ch == QLatin1Char('\r') || ch == QLatin1Char('\n')) {
            output += QLatin1Char('\n');
            atLineStart_ = true;
            charactersOnLine_ = 0;
            lastWasHighSurrogate_ = false;
            afterCarriageReturn_ = ch == QLatin1Char('\r');
            continue;
        }
        // Keep a UTF-16 surrogate pair together even when it crosses the
        // artificial segment limit or a caller's input chunk boundary.
        if (charactersOnLine_ >= MaxLineCharacters && !(lastWasHighSurrogate_ && ch.isLowSurrogate())) {
            output += ms::localized(" [长行分段]\n", " [long line continued]\n");
            atLineStart_ = true;
            charactersOnLine_ = 0;
        }
        if (atLineStart_) {
            output += prefix;
            atLineStart_ = false;
        }
        output += ch;
        ++charactersOnLine_;
        lastWasHighSurrogate_ = ch.isHighSurrogate();
    }
    return output;
}
void TextLogStream::reset() {
    pendingSequence_.clear();
    escape_ = Escape::None;
    csiIntermediate_ = false;
    charactersOnLine_ = 0;
    atLineStart_ = true;
    afterCarriageReturn_ = false;
    lastWasHighSurrogate_ = false;
}
void TextLogStream::interrupt() {
    charactersOnLine_ = 0;
    atLineStart_ = true;
    lastWasHighSurrogate_ = false;
}
}
