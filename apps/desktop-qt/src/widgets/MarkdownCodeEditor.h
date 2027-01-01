#pragma once

#include <QFrame>
#include <QHash>
#include <QImage>
#include <QList>
#include <QListWidget>
#include <QTextEdit>

#include "core/ThemeManager.h"

class JotClient;
class MarkdownHighlighter;

struct MarkdownHeadingAnchor {
    int blockNumber = 0;
    int level = 1;
    QString title;
};

class MarkdownCodeEditor : public QTextEdit {
    Q_OBJECT
public:
    explicit MarkdownCodeEditor(QWidget *parent = nullptr);

    void setClient(JotClient *client) { m_client = client; }
    void setTheme(const ThemePalette &palette);
    void setEditorFont(const QString &fontFamily, int fontSizePx);
    void setInlineRenderingEnabled(bool enabled);
    bool isInlineRenderingEnabled() const;
    void setAutoMatchingBraces(bool enabled);
    void setHighlightActiveLine(bool enabled);
    void setLineNumbersVisible(bool visible);
    bool lineNumbersVisible() const { return m_showLineNumbers; }
    void setContentMaxWidth(int maxWidthPx);
    void setMarkdownQuietly(const QString &markdown);
    void setSearchHighlightTerms(const QStringList &terms, bool scrollToFirst = false);
    void pasteAsText();
    void pasteAsMarkdown();

    // Outline extraction & anchor-based scroll sync
    QList<MarkdownHeadingAnchor> extractHeadings() const;
    void jumpToBlock(int blockNumber);
    void currentAnchorPosition(int *headingIndex, double *fraction) const;
    void scrollToAnchorPosition(int headingIndex, double fraction);

    // Section folding & Markdown source table helpers
    void toggleFoldAtCurrentBlock();
    void unfoldAll();
    bool formatTableAtCursor();
    bool insertTableRowBelow();
    bool insertTableColumnRight();
    bool deleteTableRow();
    bool deleteTableColumn();
    bool isWikilinkPopupVisible() const;

    // Formatting actions matching Joplin toolbar
    void applyAction(const QString &action, const QString &dateTimeText = QString());
    void insertAttachmentMarkdown(const QString &filename, const QString &resourceId, bool isImage);

    // Find & replace
    bool findText(const QString &query, bool backward = false, bool caseSensitive = false,
                  bool wholeWord = false, bool useRegex = false);
    QPair<int, int> matchCountInfo(const QString &query, bool caseSensitive = false,
                                   bool wholeWord = false, bool useRegex = false) const;
    int replaceCurrent(const QString &query, const QString &replacement, bool caseSensitive = false,
                       bool wholeWord = false, bool useRegex = false);
    int replaceAll(const QString &query, const QString &replacement, bool caseSensitive = false,
                   bool wholeWord = false, bool useRegex = false);

signals:
    void imagePasted(const QImage &image);
    void filesDropped(const QStringList &paths);
    void internalLinkClicked(const QString &targetId);
    void externalUrlClicked(const QString &url);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void insertFromMimeData(const QMimeData *source) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void applyLineSpacing();
    void scheduleLineSpacingForRange(int pos, int added);
    void flushPendingLineSpacing();
    void applyLineSpacingForRange(int pos, int added);
    void updateActiveCursorBlocks();
    void updateActiveLineHighlight();
    void updateContentWidthMargins();
    int lineNumberGutterWidth() const;
    void updateLineNumberGutterGeometry();
    void paintLineNumberGutter(QPaintEvent *event);
    bool detectLinkAtPos(const QPoint &pos, QString *internalId, QString *externalUrl) const;
    void wrapSelection(const QString &prefix, const QString &suffix, const QString &placeholder = QString());
    void prefixSelectedLines(const QString &prefix, bool toggle = true);
    void setHeadingLevel(int level);
    void deleteCurrentLine();
    void duplicateCurrentLine();
    void swapCurrentLine(int delta);
    void indentSelectedLines(bool unindent);
    void sortSelectedLines();

    // [[ Wikilink autocomplete helpers
    void buildWikilinkPopup();
    void updateWikilinkPopup();
    void hideWikilinkPopup();
    void applyWikilinkSelection();

    // Table cell navigation
    bool navigateTableCell(bool backward);
    bool findTableBounds(int *startBlock, int *endBlock) const;

    JotClient *m_client = nullptr;
    ThemePalette m_palette;
    int m_fontSizePx = 15;
    int m_contentMaxWidth = 0;
    bool m_autoMatchingBraces = true;
    bool m_highlightActiveLine = true;
    bool m_showLineNumbers = false;
    bool m_applyingFormat = false;
    bool m_spacingScheduled = false;
    int m_pendingSpacingStart = -1;
    int m_pendingSpacingEnd = -1;
    QWidget *m_lineGutter = nullptr;
    QFrame *m_wikilinkPopup = nullptr;
    QListWidget *m_wikilinkList = nullptr;
    int m_wikilinkStartPos = -1;
    QHash<int, int> m_foldedSections; // header blockNumber -> count of hidden following blocks
    QStringList m_searchTerms;
    MarkdownHighlighter *m_highlighter = nullptr;
    friend class LineNumberGutterWidget;
};
