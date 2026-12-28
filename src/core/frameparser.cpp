#include "frameparser.h"
#include "core/language.h"
#include <algorithm>

namespace ms {
QString FrameParser::configure(const ProtocolConfig &config) {
    switch (config.framing) {
    case FramingMode::Raw: case FramingMode::Delimiter: case FramingMode::FixedLength: break;
    default: return ms::localized("拆包方式无效。", "Invalid framing mode.");
    }
    switch (config.checksum) {
    case ChecksumMode::None: case ChecksumMode::ModbusCrc16: case ChecksumMode::Sum8: case ChecksumMode::Xor8: break;
    default: return ms::localized("校验方式无效。", "Invalid checksum method.");
    }
    if (config.maxFrameBytes <= 0)
        return ms::localized("单帧上限须大于 0。", "The maximum frame size must be greater than zero.");
    if (config.framing == FramingMode::Raw && config.checksum != ChecksumMode::None)
        return ms::localized("原始数据块不支持帧尾校验，请改用分隔符或定长拆包。", "Raw chunks do not support trailing checksums. Use delimiter or fixed-length framing.");
    const int checksumBytes = config.checksum == ChecksumMode::None ? 0 :
                              config.checksum == ChecksumMode::ModbusCrc16 ? 2 : 1;
    if (config.framing == FramingMode::Delimiter) {
        if (config.delimiter.isEmpty())
            return ms::localized("分隔符不能为空。", "Enter a delimiter.");
        const int minimumBodyBytes = checksumBytes > 0 ? checksumBytes + 1 : 0;
        if (config.delimiter.size() > config.maxFrameBytes - minimumBodyBytes)
            return ms::localized("单帧上限 %1 字节无法容纳分隔符及当前校验所需的数据。", "The %1-byte frame limit is too small for the delimiter and the selected checksum.").arg(config.maxFrameBytes);
    }
    if (config.framing == FramingMode::FixedLength) {
        if (config.frameLength <= 0 || config.frameLength > config.maxFrameBytes)
            return ms::localized("帧长度须在 1 到 %1 字节之间。", "The frame length must be between 1 and %1 bytes.").arg(config.maxFrameBytes);
        // A frame that holds only the checksum has no payload to protect.
        if (checksumBytes > 0 && config.frameLength <= checksumBytes)
            return ms::localized("帧长度须大于校验尾长度（%1 字节），否则帧里没有载荷。", "The frame length must exceed the checksum size (%1 bytes) to leave room for a payload.").arg(checksumBytes);
    }
    config_ = config;
    reset();
    return {};
}
void FrameParser::reset() { buffer_.clear(); searchOffset_ = 0; cutCount_ = 0; }

bool FrameParser::checksumValid(QByteArrayView data, qsizetype delimiterSize) const {
    if (config_.checksum == ChecksumMode::None) return true;
    const qsizetype end = data.size() - delimiterSize;
    const qsizetype bytes = config_.checksum == ChecksumMode::ModbusCrc16 ? 2 : 1;
    // A frame needs at least one payload byte in front of the checksum.
    if (end <= bytes) return false;
    const qsizetype payload = end - bytes;
    quint16 crc = 0xffff;
    quint8 sum = 0, x = 0;
    for (qsizetype i = 0; i < payload; ++i) {
        const quint8 b = static_cast<quint8>(data.at(i));
        sum = static_cast<quint8>(sum + b);
        x ^= b;
        if (config_.checksum == ChecksumMode::ModbusCrc16) {
            crc ^= b;
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc & 1) ? static_cast<quint16>((crc >> 1) ^ 0xa001) : static_cast<quint16>(crc >> 1);
        }
    }
    const quint8 first = static_cast<quint8>(data.at(payload));
    if (config_.checksum == ChecksumMode::ModbusCrc16)
        return first == (crc & 0xff) && static_cast<quint8>(data.at(payload + 1)) == (crc >> 8);
    return first == (config_.checksum == ChecksumMode::Sum8 ? sum : x);
}

// Length of the delimiter frame at frameStart, or -1 when more data is needed.
qsizetype FrameParser::delimiterFrame(qsizetype frameStart, qsizetype searchFrom, bool failPending, bool *valid) {
    const qsizetype delimiterSize = config_.delimiter.size();
    // The payload or the checksum itself may contain the delimiter bytes.
    // When the cut at the first delimiter fails its checksum, the next
    // delimiters are tried as well (at most one per checksum byte) and the
    // first cut whose checksum passes is taken.
    const int maxCuts = config_.checksum == ChecksumMode::None ? 1 :
                        config_.checksum == ChecksumMode::ModbusCrc16 ? 3 : 2;
    const auto piece = [this, delimiterSize](qsizetype from, qsizetype cut) {
        return QByteArrayView(buffer_.constData() + from, cut + delimiterSize - from);
    };
    const auto finish = [this, delimiterSize, frameStart, valid](qsizetype cut, bool ok) {
        cutCount_ = 0;
        *valid = ok;
        return cut + delimiterSize - frameStart;
    };
    while (cutCount_ < maxCuts) {
        const qsizetype from = cutCount_ ? std::max(cuts_[cutCount_ - 1] + 1, searchFrom) : searchFrom;
        const qsizetype at = buffer_.indexOf(config_.delimiter, from);
        if (at < 0) {
            // A failed cut waits for the delimiters that have not arrived yet,
            // so the result does not depend on where the reads were split.
            if (cutCount_ == 0 || !failPending) return -1;
            break;
        }
        // What follows an earlier cut is a good frame on its own: the short
        // frame is damaged. Joining the two would hide the error.
        for (int i = 0; i < cutCount_; ++i)
            if (checksumValid(piece(cuts_[i] + delimiterSize, at), delimiterSize)) return finish(cuts_[0], false);
        if (checksumValid(piece(frameStart, at), delimiterSize)) return finish(at, true);
        cuts_[cutCount_++] = at;
    }
    return finish(cuts_[0], false);
}

void FrameParser::extract(ParseResult &out, qsizetype maxStoredFrames, Pending pending) {
    const bool checked = config_.checksum != ChecksumMode::None;
    qsizetype frameStart = 0;
    qsizetype searchFrom = searchOffset_;
    while (frameStart < buffer_.size()) {
        qsizetype length = -1;
        bool valid = true;
        if (config_.framing == FramingMode::FixedLength) {
            if (buffer_.size() - frameStart >= config_.frameLength) {
                length = config_.frameLength;
                valid = checksumValid(QByteArrayView(buffer_.constData() + frameStart, length), 0);
            }
        } else {
            const bool failPending = pending == Pending::FailAll || (pending == Pending::FailFirst && frameStart == 0);
            length = delimiterFrame(frameStart, searchFrom, failPending, &valid);
        }
        if (length < 0) break;
        ++out.frameCount;
        if (checked && !valid) ++out.invalidFrames;
        if (out.frames.size() < maxStoredFrames)
            out.frames.append(ParsedFrame{buffer_.mid(frameStart, length), valid, checked});
        else out.droppedFrameBytes += static_cast<quint64>(length);
        frameStart += length;
        searchFrom = frameStart;
    }
    if (frameStart) {
        buffer_.remove(0, frameStart);
        for (int i = 0; i < cutCount_; ++i) cuts_[i] -= frameStart;
    }
    if (config_.framing == FramingMode::Delimiter)
        searchOffset_ = std::max<qsizetype>(0, buffer_.size() - config_.delimiter.size() + 1);
    else searchOffset_ = 0;
}

ParseResult FrameParser::feed(const QByteArray &data, qsizetype maxStoredFrames) {
    ParseResult out;
    if (data.isEmpty()) return out;
    maxStoredFrames = std::max<qsizetype>(0, maxStoredFrames);
    if (config_.framing == FramingMode::Raw) {
        out.frameCount = 1;
        if (maxStoredFrames) out.frames.append(ParsedFrame{data, true, false});
        else out.droppedFrameBytes = static_cast<quint64>(data.size());
        return out;
    }
    qsizetype inputOffset = 0;
    while (inputOffset < data.size()) {
        const qsizetype space = config_.maxFrameBytes - buffer_.size();
        const qsizetype amount = std::min(space, data.size() - inputOffset);
        if (amount > 0) {
            buffer_.append(data.constData() + inputOffset, amount);
            inputOffset += amount;
        }
        // A full buffer cannot take the delimiter a waiting frame needs.
        extract(out, maxStoredFrames, buffer_.size() >= config_.maxFrameBytes ? Pending::FailFirst : Pending::Wait);
        if (buffer_.size() >= config_.maxFrameBytes) {
            // Only delimiter framing gets here: no delimiter within the limit.
            out.discardedBytes = static_cast<quint64>(buffer_.size() + (data.size() - inputOffset));
            const QString limit = config_.maxFrameBytes % 1024 == 0
                ? QStringLiteral("%1 KiB").arg(config_.maxFrameBytes / 1024)
                : ms::localized("%1 字节", "%1 bytes").arg(config_.maxFrameBytes);
            out.error = ms::localized("连续 %1 未找到分隔符，已丢弃 %2 字节，请检查拆包设置。", "No delimiter found in %1. Discarded %2 bytes. Check the framing settings.").arg(limit).arg(out.discardedBytes);
            reset();
            return out;
        }
    }
    return out;
}

ParseResult FrameParser::flushPending(qsizetype maxStoredFrames) {
    ParseResult out;
    if (cutCount_ > 0) extract(out, std::max<qsizetype>(0, maxStoredFrames), Pending::FailAll);
    return out;
}
}
