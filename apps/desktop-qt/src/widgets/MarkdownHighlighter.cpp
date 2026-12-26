#include "MarkdownHighlighter.h"

MarkdownHighlighter::MarkdownHighlighter(QTextDocument *parent) : QSyntaxHighlighter(parent) {
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));
    rebuildRules();
}

void MarkdownHighlighter::setTheme(const ThemePalette &palette) {
    m_palette = palette;
    rebuildRules();
    rehighlight();
}

void MarkdownHighlighter::rebuildRules() {
    m_rules.clear();

    const QColor fg(m_palette.fg);
    const QColor accent(m_palette.accent);
    const QColor muted(m_palette.fgMuted);
    const QColor codeBg(m_palette.bgCode);
    const QColor markBg(m_palette.markBg);
    const QColor markFg(m_palette.markFg);
    const QColor htmlGreen(m_palette.isDark ? QStringLiteral("#7ec699") : QStringLiteral("#116644"));

    // Code block format (multi-line state == 1)
    m_codeBlockFormat = QTextCharFormat();
    m_codeBlockFormat.setFontFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"), QStringLiteral("monospace")});
    m_codeBlockFormat.setBackground(codeBg);

    m_fenceFormat = m_codeBlockFormat;
    m_fenceFormat.setForeground(muted);

    // Headings # .. ###### — Joplin CodeMirror charcoal bold (not blue)
    for (int level = 1; level <= 6; ++level) {
        QTextCharFormat fmt;
        fmt.setFontWeight(QFont::Bold);
        fmt.setForeground(fg);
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
        fmt.setForeground(muted);
        m_rules.append({QRegularExpression(QStringLiteral("^\\s*([-*_]\\s*){3,}$")), fmt});
    }

    // GFM table pipe separators & header divider row — ultra-light gray matching Joplin CodeMirror
    {
        QTextCharFormat fmt;
        fmt.setForeground(QColor(m_palette.isDark ? QStringLiteral("#4e545e") : QStringLiteral("#c6cbd2")));
        m_rules.append({QRegularExpression(QStringLiteral("\\|")), fmt});
        m_rules.append({QRegularExpression(QStringLiteral("^\\s*\\|?\\s*:?-{3,}:?\\s*(\\|\\s*:?-{3,}:?\\s*)+\\|?\\s*$")), fmt});
    }

    // List markers & task checkboxes
    {
        QTextCharFormat fmt;
        fmt.setForeground(muted);
        fmt.setFontWeight(QFont::DemiBold);
        m_rules.append({QRegularExpression(QStringLiteral("^\\s*([-*+]|\\d+\\.)\\s+(\\[[ xX]\\]\\s+)?")), fmt});
    }

    // Bold **...** / __...__
    {
        QTextCharFormat fmt;
        fmt.setFontWeight(QFont::Bold);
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

    // HTML entities (&nbsp;, &lt;, ...) & inline HTML tags (<br>, <br/>, ...) — Joplin CodeMirror green!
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
        fmt.setFontFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"), QStringLiteral("monospace")});
        fmt.setBackground(codeBg);
        m_rules.append({QRegularExpression(QStringLiteral("`[^`\\n]+`")), fmt});
    }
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

    setCurrentBlockState(0);
    for (const auto &rule : m_rules) {
        auto it = rule.pattern.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), rule.format);
        }
    }
}
