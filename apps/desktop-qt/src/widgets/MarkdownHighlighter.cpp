#include "MarkdownHighlighter.h"

#include <QTextBlock>

namespace {
bool isTableDelimiterLine(const QString &line) {
    static const QRegularExpression delimRe(
        QStringLiteral("^\\s*\\|?\\s*:?-{3,}:?\\s*(\\|\\s*:?-{3,}:?\\s*)+\\|?\\s*$")
    );
    return delimRe.match(line).hasMatch();
}
} // namespace

MarkdownHighlighter::MarkdownHighlighter(QTextDocument *parent) : QSyntaxHighlighter(parent) {
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));
    rebuildRules();
}

void MarkdownHighlighter::setTheme(const ThemePalette &palette) {
    m_palette = palette;
    rebuildRules();
    rehighlight();
}

void MarkdownHighlighter::setMonospaceFont(const QString &customFamily) {
    const QString trimmed = customFamily.trimmed();
    if (trimmed == m_customMonoFamily) return;
    m_customMonoFamily = trimmed;
    rebuildRules();
    rehighlight();
}

void MarkdownHighlighter::rebuildRules() {
    m_rules.clear();

    m_monoFamilies.clear();
    if (!m_customMonoFamily.isEmpty()) {
        m_monoFamilies << m_customMonoFamily;
    }
    // Exact Joplin Windows `.cm-jn-monospace`: Consolas for Latin + NSimSun/SimSun for crisp thin CJK
    m_monoFamilies << QStringLiteral("Consolas")
                   << QStringLiteral("NSimSun")
                   << QStringLiteral("SimSun")
                   << QStringLiteral("Noto Sans Mono CJK SC")
                   << QStringLiteral("Courier New")
                   << QStringLiteral("monospace");

    const QColor fg(m_palette.fg);
    const QColor boldFg(m_palette.isDark ? QStringLiteral("#ffffff") : QStringLiteral("#22262c"));
    const QColor accent(m_palette.accent);
    const QColor muted(m_palette.fgMuted);
    const QColor codeBg(m_palette.bgCode);
    const QColor markBg(m_palette.markBg);
    const QColor markFg(m_palette.markFg);
    // Exact Joplin CodeMirror leaf-green for `&nbsp;` & inline HTML tags
    const QColor htmlGreen(m_palette.isDark ? QStringLiteral("#7ec699") : QStringLiteral("#3a9158"));

    // Table row base format (exact Joplin `.cm-tableHeader, .cm-tableRow, .cm-tableDelimiter`)
    m_tableRowFormat = QTextCharFormat();
    m_tableRowFormat.setFontFamilies(m_monoFamilies);

    // Code block format (multi-line state == 1)
    m_codeBlockFormat = QTextCharFormat();
    m_codeBlockFormat.setFontFamilies(m_monoFamilies);
    m_codeBlockFormat.setBackground(codeBg);

    m_fenceFormat = m_codeBlockFormat;
    m_fenceFormat.setForeground(muted);

    // Headings # .. ###### — Joplin CodeMirror charcoal bold
    for (int level = 1; level <= 6; ++level) {
        QTextCharFormat fmt;
        fmt.setFontWeight(QFont::Bold);
        fmt.setForeground(boldFg);
        const QString pat = QStringLiteral("^#{") + QString::number(level) + QStringLiteral("}\\s+.*$");
        m_rules.append({QRegularExpression(pat), fmt});
    }
    {
        QTextCharFormat fmt;
        fmt.setForeground(muted);
        fmt.setFontWeight(QFont::Normal);
        m_rules.append({QRegularExpression(QStringLiteral("^#{1,6}\\s+")), fmt});
    }

    // Blockquote
    {
        QTextCharFormat fmt;
        fmt.setForeground(muted);
        fmt.setFontItalic(true);
        m_rules.append({QRegularExpression(QStringLiteral("^>.*$")), fmt});
    }

    // Horizontal rule (* * * / --- / ___)
    {
        QTextCharFormat fmt;
        fmt.setForeground(QColor(m_palette.isDark ? QStringLiteral("#6a717c") : QStringLiteral("#9aa2ad")));
        m_rules.append({QRegularExpression(QStringLiteral("^\\s*([-*_]\\s*){3,}$")), fmt});
    }

    // GFM table pipe separators & header divider row — ultra-light gray matching Joplin CodeMirror
    {
        QTextCharFormat fmt;
        fmt.setForeground(QColor(m_palette.isDark ? QStringLiteral("#4e545e") : QStringLiteral("#c6cbd2")));
        m_rules.append({QRegularExpression(QStringLiteral("\\|")), fmt});
        m_rules.append({QRegularExpression(QStringLiteral("^\\s*\\|?\\s*:?-{3,}:?\\s*(\\|\\s*:?-{3,}:?\\s*)+\\|?\\s*$")), fmt});
    }

    // List markers & task checkboxes (task checkboxes get monospace like Joplin `.cm-taskMarker`)
    {
        QTextCharFormat fmt;
        fmt.setForeground(muted);
        fmt.setFontWeight(QFont::DemiBold);
        m_rules.append({QRegularExpression(QStringLiteral("^\\s*([-*+]|\\d+\\.)\\s+")), fmt});
    }
    {
        QTextCharFormat fmt;
        fmt.setForeground(muted);
        fmt.setFontFamilies(m_monoFamilies);
        m_rules.append({QRegularExpression(QStringLiteral("^\\s*[-*+]\\s+\\[[ xX]\\]\\s+")), fmt});
    }

    // Bold **...** / __...__
    {
        QTextCharFormat fmt;
        fmt.setFontWeight(QFont::Bold);
        fmt.setForeground(boldFg);
        m_rules.append({QRegularExpression(QStringLiteral("\\*\\*[^*\\n]+\\*\\*|__[^_\\n]+__")), fmt});
    }

    // Italic *...*
    {
        QTextCharFormat fmt;
        fmt.setFontItalic(true);
        m_rules.append({QRegularExpression(QStringLiteral("(?<!\\*)\\*[^*\\n]+\\*(?!\\*)")), fmt});
    }

    // Strikethrough ~~...~~
    {
        QTextCharFormat fmt;
        fmt.setFontStrikeOut(true);
        fmt.setForeground(muted);
        m_rules.append({QRegularExpression(QStringLiteral("~~[^~\\n]+~~")), fmt});
    }

    // Underline ++...++
    {
        QTextCharFormat fmt;
        fmt.setFontUnderline(true);
        m_rules.append({QRegularExpression(QStringLiteral("\\+\\+[^+\\n]+\\+\\+")), fmt});
    }

    // Highlight ==...==
    {
        QTextCharFormat fmt;
        fmt.setBackground(markBg);
        fmt.setForeground(markFg);
        m_rules.append({QRegularExpression(QStringLiteral("==[^=\\n]+==")), fmt});
    }

    // HTML entities (&nbsp;, &lt;, ...) & inline HTML tags (<br>, <br/>, ...) — Joplin CodeMirror green
    {
        QTextCharFormat fmt;
        fmt.setForeground(htmlGreen);
        m_rules.append({QRegularExpression(QStringLiteral("&[a-zA-Z0-9#]{2,12};")), fmt});
        m_rules.append({QRegularExpression(QStringLiteral("</?[a-zA-Z][a-zA-Z0-9]*(\\s+[^>]*)?/?>")), fmt});
    }

    // Links & images [text](url) / ![alt](url)
    {
        QTextCharFormat fmt;
        fmt.setForeground(accent);
        m_rules.append({QRegularExpression(QStringLiteral("!?\\[[^\\]\\n]*\\]\\([^)\\n]*\\)")), fmt});
    }

    // Inline code `...`
    {
        QTextCharFormat fmt;
        fmt.setFontFamilies(m_monoFamilies);
        fmt.setBackground(codeBg);
        m_rules.append({QRegularExpression(QStringLiteral("`[^`\\n]+`")), fmt});
    }
}

void MarkdownHighlighter::mergeFormatRange(int start, int count, const QTextCharFormat &extra) {
    if (count <= 0) return;
    int i = start;
    const int end = start + count;
    while (i < end) {
        const QTextCharFormat base = format(i);
        int runEnd = i + 1;
        while (runEnd < end && format(runEnd) == base) {
            ++runEnd;
        }
        QTextCharFormat merged = base;
        merged.merge(extra);
        setFormat(i, runEnd - i, merged);
        i = runEnd;
    }
}

bool MarkdownHighlighter::isTableLine(const QString &text) const {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) return false;
    if (trimmed.startsWith(QLatin1Char('|'))) return true;
    if (isTableDelimiterLine(trimmed)) return true;
    if (trimmed.contains(QLatin1Char('|'))) {
        const QTextBlock next = currentBlock().next();
        if (next.isValid() && isTableDelimiterLine(next.text())) {
            return true;
        }
        if (previousBlockState() == 2) {
            return true;
        }
    }
    return false;
}

void MarkdownHighlighter::highlightBlock(const QString &text) {
    const bool inCodeBlock = (previousBlockState() == 1);
    const bool isFence = text.trimmed().startsWith(QStringLiteral("```"));

    if (isFence) {
        setFormat(0, static_cast<int>(text.length()), m_fenceFormat);
        setCurrentBlockState(inCodeBlock ? 0 : 1);
        return;
    }

    if (inCodeBlock) {
        setFormat(0, static_cast<int>(text.length()), m_codeBlockFormat);
        setCurrentBlockState(1);
        return;
    }

    const bool tableRow = isTableLine(text);
    setCurrentBlockState(tableRow ? 2 : 0);

    // Apply `.cm-jn-monospace` ONLY to GFM table rows (prose stays clean Roboto + Microsoft YaHei!)
    if (tableRow) {
        setFormat(0, static_cast<int>(text.length()), m_tableRowFormat);
    }

    for (const auto &rule : m_rules) {
        auto it = rule.pattern.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            mergeFormatRange(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), rule.format);
        }
    }
}
