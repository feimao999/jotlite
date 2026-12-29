#pragma once

#include <QImage>
#include <QTextEdit>

#include "core/ThemeManager.h"

class JotClient;
class MarkdownHighlighter;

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
    void setContentMaxWidth(int maxWidthPx);
    void setMarkdownQuietly(const QString &markdown);
    void setSearchHighlightTerms(const QStringList &terms, bool scrollToFirst = false);
    void pasteAsText();
    void pasteAsMarkdown();

    // Formatting actions matching Joplin toolbar
    void applyAction(const QString &action, const QString &dateTimeText = QString());
    void insertAttachmentMarkdown(const QString &filename, const QString &resourceId, bool isImage);

    // Find & replace
    bool findText(const QString &query, bool backward = false, bool caseSensitive = false);
    int replaceCurrent(const QString &query, const QString &replacement, bool caseSensitive = false);
    int replaceAll(const QString &query, const QString &replacement, bool caseSensitive = false);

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
    void applyLineSpacingForRange(int pos, int added);
    void updateActiveCursorBlocks();
    void updateActiveLineHighlight();
    void updateContentWidthMargins();
    bool detectLinkAtPos(const QPoint &pos, QString *internalId, QString *externalUrl) const;
    void wrapSelection(const QString &prefix, const QString &suffix, const QString &placeholder = QString());
    void prefixSelectedLines(const QString &prefix, bool toggle = true);
    void setHeadingLevel(int level);
    void deleteCurrentLine();
    void duplicateCurrentLine();
    void swapCurrentLine(int delta);
    void indentSelectedLines(bool unindent);
    void sortSelectedLines();

    JotClient *m_client = nullptr;
    ThemePalette m_palette;
    int m_fontSizePx = 15;
    int m_contentMaxWidth = 0;
    bool m_autoMatchingBraces = true;
    bool m_highlightActiveLine = true;
    bool m_applyingFormat = false;
    QStringList m_searchTerms;
    MarkdownHighlighter *m_highlighter = nullptr;
};
