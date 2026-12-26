#pragma once

#include <QRegularExpression>
#include <QStringList>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>

#include "core/ThemeManager.h"

class MarkdownHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    enum BlockFlags {
        StateCodeBlock = 1,
        StateTableRow  = 2,
        StateHiddenHr  = 4,
    };

    explicit MarkdownHighlighter(QTextDocument *parent = nullptr);
    void setTheme(const ThemePalette &palette);
    void setMonospaceFont(const QString &customFamily);
    void setInlineRendering(bool enabled);
    bool inlineRendering() const { return m_inlineRendering; }
    void setActiveBlockRange(int startBlock, int endBlock);

protected:
    void highlightBlock(const QString &text) override;

private:
    struct Rule {
        QRegularExpression pattern;
        QTextCharFormat format;
    };

    void rebuildRules();
    void mergeFormatRange(int start, int count, const QTextCharFormat &extra);
    void hideRange(int start, int count);
    bool isTableLine(const QString &text) const;

    ThemePalette m_palette;
    QString m_customMonoFamily;
    QStringList m_monoFamilies;
    bool m_inlineRendering = true;
    int m_activeStartBlock = 0;
    int m_activeEndBlock = 0;

    QList<Rule> m_rules;
    QTextCharFormat m_tableRowFormat;
    QTextCharFormat m_codeBlockFormat;
    QTextCharFormat m_fenceFormat;
    QTextCharFormat m_hiddenMarkerFormat;
    QTextCharFormat m_hiddenHrFormat;
};
