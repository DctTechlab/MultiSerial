#pragma once

#include <QObject>
#include <QRegularExpression>
#include <QString>
#include <QTextCursor>
#include <QVector>

class QPlainTextEdit;
class QTimer;
class QTextBlock;

namespace ui {

// Incremental, per-view literal search. It never modifies document text.
class LogFilter final : public QObject {
    Q_OBJECT
public:
    explicit LogFilter(QPlainTextEdit *view);
    // Applies the query at once. Neither this nor setOnlyMatches moves the
    // view; only nextMatch/previousMatch navigate.
    void setText(const QString &text);
    // For typing: applies the query after a short pause in the input, so
    // the retained log is not searched again on every key press. An empty
    // text is applied at once.
    void setTextDebounced(const QString &text);
    // Applies a query that is still waiting for the pause to elapse.
    void flushPendingText();
    void setOnlyMatches(bool enabled);
    // The first step after a query change goes to the first match (next)
    // or the last match (previous).
    void nextMatch();
    void previousMatch();
    bool hasQuery() const { return m_hasPattern; }
    int currentMatch() const { return m_current; } // 1-based; 0 if no match
    int matchCount() const { return m_total; }
    int matchingLineCount() const { return m_matchingLines; }

signals:
    void matchesChanged(int current, int total);
    void matchingLineCountChanged(int count);
    // The applied query text or mode changed.
    void queryChanged();

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    struct Span { int start; int length; };
    struct BlockMatches { QVector<Span> spans; };
    void rebuild();
    void applyQuery();
    void updateRange(int first, int last);
    void documentChanged(int position, int removed, int added);
    void refresh();
    void scheduleRefresh();
    void showMatch(int index, bool navigate);
    void synchronizeCurrent();
    void clearOwnedSelection();

    QPlainTextEdit *m_view;
    QTimer *m_refreshTimer;
    QTimer *m_debounceTimer;
    QString m_text;
    QString m_pendingText;
    bool m_textPending = false;
    QRegularExpression m_pattern;
    QVector<BlockMatches> m_blocks;
    QTextCursor m_activeCursor;
    QTextCursor m_ownedSelection;
    int m_total = 0;
    int m_matchingLines = 0;
    int m_current = 0;
    bool m_hasPattern = false;
    bool m_onlyMatches = false;
    bool m_updating = false;
    // False until the user steps to a match of the current query.
    bool m_navigated = false;
};

}
