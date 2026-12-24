#pragma once

#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>

#include "core/ThemeManager.h"

class MarkdownHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    explicit MarkdownHighlighter(QTextDocument *parent = nullptr);
    void setTheme(const ThemePalette &palette);

protected:
    void highlightBlock(const QString &text) override;

private:
    struct Rule {
        QRegularExpression pattern;
        QTextCharFormat format;
    };

    void rebuildRules();

    ThemePalette m_palette;
    QList<Rule> m_rules;
    QTextCharFormat m_codeBlockFormat;
    QTextCharFormat m_fenceFormat;
};
