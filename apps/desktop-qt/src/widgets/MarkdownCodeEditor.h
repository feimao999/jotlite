#pragma once

#include <QImage>
#include <QTextEdit>

#include "core/ThemeManager.h"

class MarkdownHighlighter;

class MarkdownCodeEditor : public QTextEdit {
    Q_OBJECT
public:
    explicit MarkdownCodeEditor(QWidget *parent = nullptr);

    void setTheme(const ThemePalette &palette);
    void setEditorFont(const QString &fontFamily, int fontSizePx);
    void setInlineRenderingEnabled(bool enabled);
    bool isInlineRenderingEnabled() const;
    void setMarkdownQuietly(const QString &markdown);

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

protected:
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void insertFromMimeData(const QMimeData *source) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void applyLineSpacing();
    void updateActiveCursorBlocks();
    void wrapSelection(const QString &prefix, const QString &suffix, const QString &placeholder = QString());
    void prefixSelectedLines(const QString &prefix, bool toggle = true);
    void setHeadingLevel(int level);

    ThemePalette m_palette;
    int m_fontSizePx = 15;
    bool m_applyingFormat = false;
    MarkdownHighlighter *m_highlighter = nullptr;
};
