#pragma once

#include <QTextBrowser>

#include "core/ThemeManager.h"

class JotClient;
class JotTextDocument;

class MarkdownPreview : public QTextBrowser {
    Q_OBJECT
public:
    explicit MarkdownPreview(JotClient *client, QWidget *parent = nullptr);

    void setThemeAndStyle(
        const ThemePalette &palette,
        int fontSizePx,
        const QString &customStyleCss = QString(),
        const QString &customFamily = QString()
    );
    void setRenderedHtml(const QString &sanitizedHtml, bool resetScroll = false);
    void setRenderedHtmlForPrint(const QString &sanitizedHtml);
    void setSearchHighlightTerms(const QStringList &terms, bool scrollToFirst = false);
    bool findText(const QString &query, bool backward = false, bool caseSensitive = false,
                  bool wholeWord = false, bool useRegex = false);
    QPair<int, int> matchCountInfo(const QString &query, bool caseSensitive = false,
                                   bool wholeWord = false, bool useRegex = false) const;
    void setContentMaxWidth(int maxWidthPx);
    void releaseDocument();
    void clearCache();

    // Outline jump & heading-anchored synced scrolling
    void jumpToHeadingIndex(int headingIndex);
    void currentAnchorPosition(int *headingIndex, double *fraction) const;
    void scrollToAnchorPosition(int headingIndex, double fraction);

signals:
    void internalLinkClicked(const QString &targetId);
    void taskCheckboxToggled(int checkboxIndex);
    void externalUrlClicked(const QString &url);
    void imageClicked(const QString &resourceId);
    void codeBlockCopied();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    QString adaptHtmlForQtDocument(const QString &html, bool forPrint = false);
    QString imageResourceIdAt(const QPoint &pos) const;
    QVector<double> headingBlockYPositions() const;
    void applyJoplinTableFormatting();
    void applySearchHighlights(bool scrollToFirst);

    JotClient *m_client = nullptr;
    JotTextDocument *m_doc = nullptr;
    ThemePalette m_palette;
    int m_fontSizePx = 15;
    int m_contentMaxWidth = 0;
    int m_lastTableViewportWidth = -1;
    bool m_formattingTables = false;
    QString m_documentCss;
    QString m_lastRawHtml;
    QString m_appliedRawHtml;
    int m_appliedMaxImgWidth = -1;
    QStringList m_searchTerms;
    QStringList m_codeBlocks;
};
