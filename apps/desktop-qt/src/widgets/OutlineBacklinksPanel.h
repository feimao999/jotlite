#pragma once

#include <QJsonArray>
#include <QLabel>
#include <QList>
#include <QListWidget>
#include <QToolButton>
#include <QWidget>

#include "core/ThemeManager.h"
#include "widgets/MarkdownCodeEditor.h"

class OutlineBacklinksPanel : public QWidget {
    Q_OBJECT
public:
    explicit OutlineBacklinksPanel(QWidget *parent = nullptr);

    void setTheme(const ThemePalette &palette);
    void setHeadings(const QList<MarkdownHeadingAnchor> &headings);
    void setBacklinks(const QJsonArray &backlinks);
    void clearContent();

signals:
    void headingClicked(int headingIndex, int blockNumber);
    void backlinkClicked(const QString &noteId);
    void closeRequested();

private:
    ThemePalette m_palette;
    QLabel *m_outlineTitle = nullptr;
    QToolButton *m_closeBtn = nullptr;
    QListWidget *m_outlineList = nullptr;
    QLabel *m_backlinksTitle = nullptr;
    QListWidget *m_backlinksList = nullptr;
};
