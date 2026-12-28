#pragma once
#include "serialtypes.h"
#include <QByteArrayView>
#include <limits>

namespace ms {
struct ParseResult {
    QList<ParsedFrame> frames;
    QString error;
    quint64 frameCount = 0;
    quint64 invalidFrames = 0;
    quint64 droppedFrameBytes = 0;
    // Bytes thrown away without becoming a frame: the unfinished frame plus
    // the unread rest of the input when a frame exceeds the size limit.
    quint64 discardedBytes = 0;
};

class FrameParser {
public:
    // Returns an error without changing the active configuration if invalid.
    QString configure(const ProtocolConfig &config);
    void reset();
    ParseResult feed(const QByteArray &data, qsizetype maxStoredFrames = std::numeric_limits<qsizetype>::max());
    // Delimiter framing with a checksum: a frame whose checksum failed at the
    // first delimiter is kept until the delimiters of a longer cut arrive.
    bool hasPendingFrame() const { return cutCount_ > 0; }
    // No more data is coming for now: outputs the kept frame as a failed one.
    ParseResult flushPending(qsizetype maxStoredFrames = std::numeric_limits<qsizetype>::max());
private:
    enum class Pending { Wait, FailFirst, FailAll };
    void extract(ParseResult &out, qsizetype maxStoredFrames, Pending pending);
    qsizetype delimiterFrame(qsizetype frameStart, qsizetype searchFrom, bool failPending, bool *valid);
    bool checksumValid(QByteArrayView data, qsizetype delimiterSize) const;
    ProtocolConfig config_;
    QByteArray buffer_;
    qsizetype searchOffset_ = 0;
    // Delimiter positions already tried for the frame at the buffer start.
    qsizetype cuts_[3] = {0, 0, 0};
    int cutCount_ = 0;
};
}
