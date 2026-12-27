#include "MarkdownHighlighter.h"

#include <QTextBlock>

namespace {
bool isTableDelimiterLine(const QString &line) {
    static const QRegularExpression delimRe(
        QStringLiteral("^\\s*\\|?\\s*:?-{3,}:?\\s*(\\|\\s*:?-{3,}:?\\s*)+\\|?\\s*$")
    );
    return delimRe.match(line).hasMatch();
}

bool isHrLine(const QString &line) {
    static const QRegularExpression hrRe(QStringLiteral("^\\s*([-*_]\\s*){3,}$"));
    return hrRe.match(line).hasMatch();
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

void MarkdownHighlighter::setInlineRendering(bool enabled) {
    if (m_inlineRendering == enabled) return;
    m_inlineRendering = enabled;
    rehighlight();
}

void MarkdownHighlighter::setActiveBlockRange(int startBlock, int endBlock) {
    const int oldStart = m_activeStartBlock;
    const int oldEnd = m_activeEndBlock;
    if (oldStart == startBlock && oldEnd == endBlock) return;
    m_activeStartBlock = startBlock;
    m_activeEndBlock = endBlock;

    QTextDocument *doc = document();
    if (!doc) return;

    auto rehighlightRange = [this, doc](int from, int to) {
        if (from < 0 || to < from) return;
        const int maxB = doc->blockCount() - 1;
        const int a = qBound(0, from, maxB);
        const int b = qBound(0, to, maxB);
        for (int n = a; n <= b; ++n) {
            const QTextBlock blk = doc->findBlockByNumber(n);
            if (blk.isValid()) rehighlightBlock(blk);
        }
    };
    rehighlightRange(oldStart, oldEnd);
    rehighlightRange(startBlock, endBlock);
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

    const QColor boldFg(m_palette.isDark ? QStringLiteral("#ffffff") : QStringLiteral("#22262c"));
    const QColor accent(m_palette.accent);
    const QColor muted(m_palette.fgMuted);
    const QColor codeBg(m_palette.bgCode);
    const QColor markBg(m_palette.markBg);
    const QColor markFg(m_palette.markFg);
    // Exact Joplin CodeMirror: leaf-green for `&nbsp;` entities, neutral bracket gray + `#986801` olive-gold for HTML tag names (`<br/>`)
    const QColor htmlGreen(m_palette.isDark ? QStringLiteral("#7ec699") : QStringLiteral("#3a9158"));
    const QColor htmlBracketFg(m_palette.isDark ? QStringLiteral("#abb2bf") : QStringLiteral("#5f6368"));
    const QColor htmlTagNameFg(m_palette.isDark ? QStringLiteral("#d19a66") : QStringLiteral("#986801"));

    // Collapsed near-zero-width hidden marker format (keeps QTextDocument plain text 100% lossless
    // and uses 1pt + 1% horizontal stretch so Windows DirectWrite never triggers `GetGlyphRunOutline failed`).
    m_hiddenMarkerFormat = QTextCharFormat();
    m_hiddenMarkerFormat.setFontPointSize(1.0);
    m_hiddenMarkerFormat.setFontStretch(1);
    m_hiddenMarkerFormat.setForeground(Qt::transparent);
    m_hiddenMarkerFormat.setBackground(Qt::transparent);
    m_hiddenMarkerFormat.setFontStrikeOut(false);
    m_hiddenMarkerFormat.setFontUnderline(false);

    // Hidden HR text format (painted as 2px horizontal line in MarkdownCodeEditor::paintEvent)
    m_hiddenHrFormat = QTextCharFormat();
    m_hiddenHrFormat.setForeground(Qt::transparent);

    // Table row base format (exact Joplin `.cm-tableHeader, .cm-tableRow, .cm-tableDelimiter`)
    m_tableRowFormat = QTextCharFormat();
    m_tableRowFormat.setFontFamilies(m_monoFamilies);

    // Code block format (multi-line state bit 1)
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

    // GFM table pipe separators & header divider row — visible medium gray matching Joplin CodeMirror (~#989898)
    {
        QTextCharFormat fmt;
        fmt.setForeground(QColor(m_palette.isDark ? QStringLiteral("#656c78") : QStringLiteral("#949aa2")));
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

    // HTML entities (&nbsp;, &lt;, ...) -> green; inline HTML tags (<br>, <br/>) -> dark brackets + `#986801` tag name
    {
        QTextCharFormat entityFmt;
        entityFmt.setForeground(htmlGreen);
        m_rules.append({QRegularExpression(QStringLiteral("&[a-zA-Z0-9#]{2,12};")), entityFmt});

        QTextCharFormat bracketFmt;
        bracketFmt.setForeground(htmlBracketFg);
        m_rules.append({QRegularExpression(QStringLiteral("</?[a-zA-Z][a-zA-Z0-9]*(\\s+[^>]*)?/?>")), bracketFmt});

        QTextCharFormat tagNameFmt;
        tagNameFmt.setForeground(htmlTagNameFg);
        m_rules.append({QRegularExpression(QStringLiteral("(?<=<)[a-zA-Z][a-zA-Z0-9]*(?=(\\s+[^>]*)?/?>)")), tagNameFmt});
        m_rules.append({QRegularExpression(QStringLiteral("(?<=</)[a-zA-Z][a-zA-Z0-9]*(?=\\s*>)")), tagNameFmt});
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

void MarkdownHighlighter::hideRange(int start, int count) {
    if (count <= 0) return;
    setFormat(start, count, m_hiddenMarkerFormat);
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
        const int prev = previousBlockState();
        if (prev > 0 && (prev & StateTableRow)) {
            return true;
        }
    }
    return false;
}

void MarkdownHighlighter::highlightBlock(const QString &text) {
    const int prevState = previousBlockState();
    const bool inCodeBlock = (prevState > 0) && (prevState & StateCodeBlock);
    const bool isFence = text.trimmed().startsWith(QStringLiteral("```"));

    if (isFence) {
        setFormat(0, static_cast<int>(text.length()), m_fenceFormat);
        setCurrentBlockState(inCodeBlock ? 0 : StateCodeBlock);
        return;
    }

    if (inCodeBlock) {
        setFormat(0, static_cast<int>(text.length()), m_codeBlockFormat);
        setCurrentBlockState(StateCodeBlock);
        return;
    }

    const int blockNum = currentBlock().blockNumber();
    const bool isActiveLine = (blockNum >= m_activeStartBlock && blockNum <= m_activeEndBlock);
    const bool hideMarkup = m_inlineRendering && !isActiveLine;

    const bool tableRow = isTableLine(text);

    // Exact Joplin `replaceDividers.ts`: non-cursor HR lines (`---`, `* * *`, `___`)
    // render as a crisp 2px divider painted in MarkdownCodeEditor::paintEvent.
    if (!tableRow && isHrLine(text)) {
        if (hideMarkup) {
            setFormat(0, static_cast<int>(text.length()), m_hiddenHrFormat);
            setCurrentBlockState(StateHiddenHr);
            return;
        }
        setCurrentBlockState(0);
    } else {
        setCurrentBlockState(tableRow ? StateTableRow : 0);
    }

    // Apply `.cm-jn-monospace` ONLY to GFM table rows (prose stays clean Roboto + Microsoft YaHei!)
    if (tableRow) {
        setFormat(0, static_cast<int>(text.length()), m_tableRowFormat);
    }

    // Guard ultra-long lines (> 4096 chars, e.g. 220 KB inline `data:image/png;base64,...` strings)
    // from expensive O(N^2) inline regex & format-run scanning.
    if (text.length() > 4096) {
        QTextCharFormat longLineFmt;
        longLineFmt.setForeground(QColor(m_palette.fgMuted));
        setFormat(0, static_cast<int>(text.length()), longLineFmt);
        return;
    }

    for (const auto &rule : m_rules) {
        auto it = rule.pattern.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            mergeFormatRange(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), rule.format);
        }
    }

    // Exact Joplin `editor.inlineRendering` (`replaceFormatCharacters.ts`):
    // Visually hide formatting markers on all lines that don't include the cursor!
    if (hideMarkup) {
        // Heading markers `^#{1,6}\s+` (when followed by heading text)
        static const QRegularExpression headMarkRe(QStringLiteral("^(#{1,6}\\s+)\\S"));
        if (auto hm = headMarkRe.match(text); hm.hasMatch()) {
            hideRange(static_cast<int>(hm.capturedStart(1)), static_cast<int>(hm.capturedLength(1)));
        }

        // Blockquote marker `^>\s`
        static const QRegularExpression quoteMarkRe(QStringLiteral("^(>\\s?)\\S"));
        if (auto qm = quoteMarkRe.match(text); qm.hasMatch()) {
            hideRange(static_cast<int>(qm.capturedStart(1)), static_cast<int>(qm.capturedLength(1)));
        }

        // Paired 2-char markers: **bold**, __bold__, ==highlight==, ~~strike~~, ++underline++
        static const QRegularExpression pair2Re(
            QStringLiteral("(\\*\\*|__|==|~~|\\+\\+)([^\\n]+?)\\1")
        );
        auto p2 = pair2Re.globalMatch(text);
        while (p2.hasNext()) {
            const auto m = p2.next();
            const int s = static_cast<int>(m.capturedStart());
            const int e = static_cast<int>(m.capturedEnd());
            if (e - s > 4) {
                hideRange(s, 2);
                hideRange(e - 2, 2);
            }
        }

        // Paired 1-char markers: *italic* and `inline code`
        static const QRegularExpression italicRe(QStringLiteral("(?<!\\*)\\*([^*\\n]+)\\*(?!\\*)"));
        auto itM = italicRe.globalMatch(text);
        while (itM.hasNext()) {
            const auto m = itM.next();
            const int s = static_cast<int>(m.capturedStart());
            const int e = static_cast<int>(m.capturedEnd());
            if (e - s > 2) {
                hideRange(s, 1);
                hideRange(e - 1, 1);
            }
        }

        static const QRegularExpression codeRe(QStringLiteral("`([^`\\n]+)`"));
        auto cM = codeRe.globalMatch(text);
        while (cM.hasNext()) {
            const auto m = cM.next();
            const int s = static_cast<int>(m.capturedStart());
            const int e = static_cast<int>(m.capturedEnd());
            if (e - s > 2) {
                hideRange(s, 1);
                hideRange(e - 1, 1);
            }
        }
    }
}
