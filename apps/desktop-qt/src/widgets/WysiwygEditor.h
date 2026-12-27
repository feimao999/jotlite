#pragma once

#include <QImage>
#include <QTextEdit>
#include <QTimer>

#include "core/ThemeManager.h"

class JotClient;
class JotTextDocument;

class WysiwygEditor : public QTextEdit {
    Q_OBJECT
public:
    explicit WysiwygEditor(JotClient *client, QWidget *parent = nullptr);

    void setThemeAndStyle(
        const ThemePalette &palette,
        int fontSizePx,
        const QString &customStyleCss = QString(),
        const QString &customFamily = QString()
    );
    void loadFromMarkdown(const QString &markdown);
    QString exportMarkdown() const;
    bool hasUnsavedEdits() const { return m_dirtySinceLoad; }
    void setContentMaxWidth(int maxWidthPx);
    void pasteAsText();

    void applyAction(const QString &action, const QString &dateTimeText = QString());
    void insertAttachment(const QString &filename, const QString &resourceId, bool isImage);

    // Find & replace
    bool findText(const QString &query, bool backward = false, bool caseSensitive = false);
    int replaceCurrent(const QString &query, const QString &replacement, bool caseSensitive = false);
    int replaceAll(const QString &query, const QString &replacement, bool caseSensitive = false);

signals:
    void markdownEdited(const QString &markdown);
    void imagePasted(const QImage &image);
    void filesDropped(const QStringList &paths);

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void insertFromMimeData(const QMimeData *source) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void setHeadingLevel(int level);
    void toggleList(QTextListFormat::Style style, bool taskList = false);
    QString prepareHtmlForWysiwyg(const QString &renderedHtml) const;

    JotClient *m_client = nullptr;
    JotTextDocument *m_doc = nullptr;
    ThemePalette m_palette;
    QString m_documentCss;
    QTimer *m_syncTimer = nullptr;
    int m_contentMaxWidth = 0;
    bool m_loading = false;
    bool m_dirtySinceLoad = false;
};
