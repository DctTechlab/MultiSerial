#include "logfilter.h"
#include "theme.h"

#include <QAbstractTextDocumentLayout>
#include <QEvent>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSet>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextLayout>
#include <QTimer>
#include <algorithm>

namespace ui {

LogFilter::LogFilter(QPlainTextEdit *view)
    : QObject(view), m_view(view), m_refreshTimer(new QTimer(this)), m_debounceTimer(new QTimer(this)) {
    m_refreshTimer->setSingleShot(true);
    m_refreshTimer->setInterval(80);
    connect(m_refreshTimer, &QTimer::timeout, this, &LogFilter::refresh);
    m_debounceTimer->setObjectName(QStringLiteral("logFilterDebounce"));
    m_debounceTimer->setSingleShot(true);
    m_debounceTimer->setInterval(120);
    connect(m_debounceTimer, &QTimer::timeout, this, &LogFilter::flushPendingText);
    connect(view->document(), &QTextDocument::contentsChange, this,
            [this](int position, int removed, int added) { documentChanged(position, removed, added); });
    connect(view->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { scheduleRefresh(); });
    connect(view->horizontalScrollBar(), &QScrollBar::valueChanged, this, [this] { scheduleRefresh(); });
    connect(&themeNotifier(), &ThemeNotifier::themeChanged, this, [this] { scheduleRefresh(); });
    view->viewport()->installEventFilter(this);
}

bool LogFilter::eventFilter(QObject *object, QEvent *event) {
    if (object == m_view->viewport() && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        scheduleRefresh();
    return QObject::eventFilter(object, event);
}

void LogFilter::setText(const QString &text) {
    m_debounceTimer->stop();
    m_textPending = false;
    if (m_text == text) return;
    m_text = text;
    applyQuery();
}

void LogFilter::setTextDebounced(const QString &text) {
    if (text.isEmpty()) {
        setText(text);
        return;
    }
    m_pendingText = text;
    m_textPending = true;
    m_debounceTimer->start();
}

void LogFilter::flushPendingText() {
    if (m_textPending) setText(m_pendingText);
}

void LogFilter::setOnlyMatches(bool enabled) {
    flushPendingText();
    if (m_onlyMatches == enabled) return;
    m_onlyMatches = enabled;
    applyQuery();
}

void LogFilter::applyQuery() {
    // A new query starts without a visited match. The view is left where
    // it is, so a log that follows its end keeps following it.
    m_navigated = false;
    // The text selected for the previous query is not a match of the new one.
    clearOwnedSelection();
    rebuild();
    emit queryChanged();
}

void LogFilter::rebuild() {
    QStringList terms;
    if (m_onlyMatches) {
        const auto pieces = m_text.split(QRegularExpression(QStringLiteral("[,，|｜]")), Qt::SkipEmptyParts);
        QSet<QString> seen;
        for (const QString &piece : pieces) {
            const QString term = piece.trimmed();
            const QString key = term.toCaseFolded();
            if (!term.isEmpty() && !seen.contains(key)) {
                terms.append(term);
                seen.insert(key);
            }
        }
    } else if (!m_text.isEmpty()) {
        terms.append(m_text);
    }
    // Prefer a longer term when two alternatives begin at the same offset.
    std::stable_sort(terms.begin(), terms.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    QStringList escaped;
    for (const QString &term : terms) escaped.append(QRegularExpression::escape(term));
    m_hasPattern = !escaped.isEmpty();
    m_pattern = QRegularExpression(escaped.join(QLatin1Char('|')), QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    m_blocks.clear();
    m_blocks.resize(m_view->document()->blockCount());
    m_total = 0;
    m_matchingLines = 0;
    m_current = 0;
    m_activeCursor = QTextCursor();
    updateRange(0, m_blocks.size() - 1);
    if (m_total) showMatch(1, false);
    else clearOwnedSelection();
    refresh();
}

void LogFilter::documentChanged(int position, int removed, int added) {
    if (m_updating || !m_hasPattern) return;
    auto *document = m_view->document();
    const int newCount = document->blockCount();
    const int endPosition = qMax(0, document->characterCount() - 1);
    const int startPosition = qBound(0, position, endPosition);
    const QTextBlock startBlock = document->findBlock(startPosition);
    const QTextBlock endBlock = document->findBlock(qBound(startPosition, position + added, endPosition));
    if (!startBlock.isValid() || !endBlock.isValid() || m_blocks.isEmpty()) {
        rebuild();
        return;
    }
    const int start = startBlock.blockNumber();
    const int delta = newCount - m_blocks.size();
    if (delta > 0) {
        const int insertAt = qMin(start + 1, int(m_blocks.size()));
        for (int i = 0; i < delta; ++i) m_blocks.insert(insertAt, BlockMatches{});
    } else if (delta < 0) {
        const int removeAt = qMin(start + 1, newCount);
        const int count = -delta;
        if (removeAt < 0 || removeAt + count > m_blocks.size()) {
            rebuild();
            return;
        }
        for (int i = 0; i < count; ++i) {
            const auto &entry = m_blocks.at(removeAt + i);
            m_total -= entry.spans.size();
            if (!entry.spans.isEmpty()) --m_matchingLines;
        }
        m_blocks.remove(removeAt, count);
    }
    if (m_blocks.size() != newCount) {
        rebuild();
        return;
    }
    Q_UNUSED(removed);
    updateRange(qMax(0, start - 1), qMin(newCount - 1, endBlock.blockNumber()));
    scheduleRefresh();
}

void LogFilter::updateRange(int first, int last) {
    if (first > last || first < 0 || last >= m_blocks.size()) return;
    auto *document = m_view->document();
    auto *scrollbar = m_view->verticalScrollBar();
    const int previousScroll = scrollbar->value();
    const bool following = previousScroll >= scrollbar->maximum() - 4;
    int dirtyStart = -1, dirtyEnd = -1;
    m_updating = true;
    QTextBlock block = document->findBlockByNumber(first);
    for (int i = first; i <= last && block.isValid(); ++i, block = block.next()) {
        auto &entry = m_blocks[i];
        m_total -= entry.spans.size();
        if (!entry.spans.isEmpty()) --m_matchingLines;
        entry.spans.clear();
        if (m_hasPattern) {
            auto matches = m_pattern.globalMatch(block.text());
            while (matches.hasNext()) {
                const auto match = matches.next();
                if (match.capturedLength() > 0)
                    entry.spans.append({int(match.capturedStart()), int(match.capturedLength())});
            }
        }
        m_total += entry.spans.size();
        if (!entry.spans.isEmpty()) ++m_matchingLines;
        const bool visible = !m_onlyMatches || !m_hasPattern || !entry.spans.isEmpty();
        if (block.isVisible() != visible) {
            block.setVisible(visible);
            block.setLineCount(visible ? qMax(1, block.layout() ? block.layout()->lineCount() : 1) : 0);
            if (dirtyStart < 0) dirtyStart = block.position();
            dirtyEnd = block.position() + block.length();
        }
    }
    if (dirtyStart >= 0) {
        document->markContentsDirty(dirtyStart, dirtyEnd - dirtyStart);
        // Showing or hiding lines changes the height without a text change;
        // the view recomputes its scroll range only on this signal.
        if (auto *layout = document->documentLayout()) emit layout->documentSizeChanged(layout->documentSize());
    }
    m_updating = false;
    if (dirtyStart >= 0) {
        scrollbar->setValue(following ? scrollbar->maximum() : qMin(previousScroll, scrollbar->maximum()));
        if (following) {
            const int anchor = scrollbar->value();
            QTimer::singleShot(0, m_view, [scrollbar, anchor] {
                if (scrollbar->value() == anchor) scrollbar->setValue(scrollbar->maximum());
            });
        }
    }
}

void LogFilter::scheduleRefresh() {
    if (!m_refreshTimer->isActive()) m_refreshTimer->start();
}

void LogFilter::showMatch(int index, bool navigate) {
    if (index < 1 || index > m_total) return;
    int ordinal = 0;
    QTextBlock block = m_view->document()->begin();
    for (const auto &entry : m_blocks) {
        const int count = int(entry.spans.size());
        if (index > ordinal + count) {
            ordinal += count;
            block = block.next();
            continue;
        }
        const auto &span = entry.spans.at(index - ordinal - 1);
        QTextCursor cursor(m_view->document());
        cursor.setPosition(block.position() + span.start);
        cursor.setPosition(block.position() + span.start + span.length, QTextCursor::KeepAnchor);
        m_activeCursor = cursor;
        m_current = index;
        if (navigate) {
            m_ownedSelection = cursor;
            m_view->setTextCursor(cursor);
            m_view->centerCursor();
        }
        return;
    }
}

void LogFilter::clearOwnedSelection() {
    if (!m_ownedSelection.isNull()) {
        QTextCursor current = m_view->textCursor();
        if (current.hasSelection() && m_ownedSelection.hasSelection()
            && current.selectionStart() == m_ownedSelection.selectionStart()
            && current.selectionEnd() == m_ownedSelection.selectionEnd()) {
            current.clearSelection();
            // Dropping the highlight must not scroll back to where it was.
            auto *vertical = m_view->verticalScrollBar();
            auto *horizontal = m_view->horizontalScrollBar();
            const int verticalValue = vertical->value();
            const int horizontalValue = horizontal->value();
            const bool following = verticalValue >= vertical->maximum() - 4;
            m_view->setTextCursor(current);
            vertical->setValue(following ? vertical->maximum() : verticalValue);
            horizontal->setValue(horizontalValue);
        }
    }
    m_ownedSelection = QTextCursor();
}

void LogFilter::synchronizeCurrent() {
    if (!m_total) {
        m_current = 0;
        m_activeCursor = QTextCursor();
        clearOwnedSelection();
        return;
    }
    if (m_activeCursor.isNull()) {
        showMatch(1, false);
        return;
    }
    const int position = m_activeCursor.selectionStart();
    const QTextBlock selected = m_view->document()->findBlock(position);
    const int blockIndex = selected.isValid() ? selected.blockNumber() : 0;
    int ordinal = 0;
    for (int i = 0; i < m_blocks.size(); ++i) {
        const auto &entry = m_blocks.at(i);
        if (i < blockIndex) { ordinal += entry.spans.size(); continue; }
        const QTextBlock block = m_view->document()->findBlockByNumber(i);
        const int offset = i == blockIndex ? position - block.position() : 0;
        const auto it = std::lower_bound(entry.spans.cbegin(), entry.spans.cend(), offset,
            [](const Span &span, int p) { return span.start < p; });
        if (it != entry.spans.cend()) {
            showMatch(ordinal + int(it - entry.spans.cbegin()) + 1, false);
            return;
        }
        ordinal += entry.spans.size();
    }
    showMatch(1, false);
}

void LogFilter::refresh() {
    m_refreshTimer->stop();
    synchronizeCurrent();
    QList<QTextEdit::ExtraSelection> selections;
    if (m_hasPattern && m_total && m_view->viewport()->height() > 0 && m_view->viewport()->width() > 0) {
        const int width = m_view->viewport()->width();
        const int height = m_view->viewport()->height();
        const QTextCursor topCursor = m_view->cursorForPosition(QPoint(0, 0));
        const QTextCursor bottomCursor = m_view->cursorForPosition(QPoint(width - 1, height - 1));
        const QTextBlock top = topCursor.block();
        const QTextBlock bottom = bottomCursor.block();
        constexpr int maxViewportSelections = 8192;
        if (top.isValid() && bottom.isValid()) {
            for (QTextBlock block = top; block.isValid(); block = block.next()) {
                const int i = block.blockNumber();
                if (block.isVisible() && i >= 0 && i < m_blocks.size()) {
                    int first = block == top ? qMax(0, topCursor.position() - block.position() - 1) : 0;
                    int last = block == bottom ? qMin(block.length() - 1, bottomCursor.position() - block.position() + 1)
                                               : block.length() - 1;
                    if (m_view->lineWrapMode() == QPlainTextEdit::NoWrap) {
                        // In unwrapped mode every visible block can extend far
                        // beyond the horizontal viewport, not only the first
                        // or last block in the viewport.
                        const QRect row = m_view->cursorRect(QTextCursor(block));
                        if (row.bottom() < 0 || row.top() >= height) {
                            if (block == bottom) break;
                            continue;
                        }
                        const int y = qBound(0, row.center().y(), height - 1);
                        const QTextCursor left = m_view->cursorForPosition(QPoint(0, y));
                        const QTextCursor right = m_view->cursorForPosition(QPoint(width - 1, y));
                        if (left.block() != block || right.block() != block) {
                            if (block == bottom) break;
                            continue;
                        }
                        first = qMax(first, qMin(left.position(), right.position()) - block.position() - 1);
                        last = qMin(last, qMax(left.position(), right.position()) - block.position() + 1);
                    }
                    const auto &spans = m_blocks.at(i).spans;
                    auto it = std::lower_bound(spans.cbegin(), spans.cend(), first,
                        [](const Span &span, int p) { return span.start + span.length <= p; });
                    for (; it != spans.cend() && it->start <= last && selections.size() < maxViewportSelections; ++it) {
                        const auto &span = *it;
                        QTextEdit::ExtraSelection selection;
                        selection.cursor = QTextCursor(m_view->document());
                        selection.cursor.setPosition(block.position() + span.start);
                        selection.cursor.setPosition(block.position() + span.start + span.length, QTextCursor::KeepAnchor);
                        const bool current = !m_activeCursor.isNull() && selection.cursor.selectionStart() == m_activeCursor.selectionStart();
                        selection.format.setBackground(QColor(current ? colors().accent : colors().searchMatch));
                        selection.format.setForeground(QColor(current ? colors().onAccent : colors().searchMatchText));
                        selections.append(selection);
                    }
                }
                if (block == bottom || selections.size() >= maxViewportSelections) break;
            }
        }
    }
    m_view->setExtraSelections(selections);
    emit matchesChanged(m_current, m_total);
    emit matchingLineCountChanged(m_matchingLines);
}

void LogFilter::nextMatch() {
    flushPendingText();
    if (!m_total) return;
    showMatch(!m_navigated ? 1 : m_current >= m_total ? 1 : m_current + 1, true);
    m_navigated = true;
    refresh();
}

void LogFilter::previousMatch() {
    flushPendingText();
    if (!m_total) return;
    showMatch(!m_navigated ? m_total : m_current <= 1 ? m_total : m_current - 1, true);
    m_navigated = true;
    refresh();
}

}
