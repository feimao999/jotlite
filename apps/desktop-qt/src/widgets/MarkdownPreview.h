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
    void clearCache();

signals:
    void internalLinkClicked(const QString &targetId);
    void taskCheckboxToggled(int checkboxIndex);
    void externalUrlClicked(const QString &url);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    QString adaptHtmlForQtDocument(const QString &html) const;

    JotClient *m_client = nullptr;
    JotTextDocument *m_doc = nullptr;
    ThemePalette m_palette;
    QString m_documentCss;
    QString m_lastRawHtml;
};
