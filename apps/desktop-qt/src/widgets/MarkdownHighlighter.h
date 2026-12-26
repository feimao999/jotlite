#pragma once

#include <QRegularExpression>
#include <QStringList>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>

#include "core/ThemeManager.h"

class MarkdownHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    explicit MarkdownHighlighter(QTextDocument *parent = nullptr);
    void setTheme(const ThemePalette &palette);
    void setMonospaceFont(const QString &customFamily);

protected:
    void highlightBlock(const QString &text) override;

private:
    struct Rule {
        QRegularExpression pattern;
        QTextCharFormat format;
    };

    void rebuildRules();
    void mergeFormatRange(int start, int count, const QTextCharFormat &extra);
    bool isTableLine(const QString &text) const;

    ThemePalette m_palette;
    QString m_customMonoFamily;
    QStringList m_monoFamilies;
    QList<Rule> m_rules;
    QTextCharFormat m_tableRowFormat;
    QTextCharFormat m_codeBlockFormat;
    QTextCharFormat m_fenceFormat;
};
