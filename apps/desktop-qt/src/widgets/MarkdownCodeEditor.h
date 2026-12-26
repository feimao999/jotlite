#pragma once

#include <QImage>
#include <QPlainTextEdit>

#include "core/ThemeManager.h"

class MarkdownHighlighter;

class MarkdownCodeEditor : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit MarkdownCodeEditor(QWidget *parent = nullptr);

    void setTheme(const ThemePalette &palette);
    void setEditorFont(const QString &fontFamily, int fontSizePx);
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
    void keyPressEvent(QKeyEvent *event) override;
    void insertFromMimeData(const QMimeData *source) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void applyLineSpacing();
    void wrapSelection(const QString &prefix, const QString &suffix, const QString &placeholder = QString());
    void prefixSelectedLines(const QString &prefix, bool toggle = true);
    void setHeadingLevel(int level);

    MarkdownHighlighter *m_highlighter = nullptr;
};
