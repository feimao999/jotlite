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

int classifyFenceLang(const QString &fenceLine) {
    const QString trimmed = fenceLine.trimmed();
    QString lang = trimmed.mid(3).trimmed().section(QLatin1Char(' '), 0, 0).toLower();
    if (lang.isEmpty()) return MarkdownHighlighter::LangNone;
    static const QSet<QString> cLike = {
        QStringLiteral("rust"), QStringLiteral("rs"), QStringLiteral("js"), QStringLiteral("javascript"),
        QStringLiteral("jsx"), QStringLiteral("ts"), QStringLiteral("typescript"), QStringLiteral("tsx"),
        QStringLiteral("c"), QStringLiteral("h"), QStringLiteral("cpp"), QStringLiteral("c++"),
        QStringLiteral("cxx"), QStringLiteral("hpp"), QStringLiteral("cs"), QStringLiteral("csharp"),
        QStringLiteral("java"), QStringLiteral("go"), QStringLiteral("golang"), QStringLiteral("kotlin"),
        QStringLiteral("kt"), QStringLiteral("swift"), QStringLiteral("dart"), QStringLiteral("php"),
    };
    static const QSet<QString> py = {QStringLiteral("py"), QStringLiteral("python"), QStringLiteral("python3")};
    static const QSet<QString> sh = {
        QStringLiteral("sh"), QStringLiteral("bash"), QStringLiteral("zsh"), QStringLiteral("shell"),
        QStringLiteral("ps1"), QStringLiteral("powershell"), QStringLiteral("pwsh"), QStringLiteral("bat"), QStringLiteral("cmd"),
    };
    static const QSet<QString> sql = {
        QStringLiteral("sql"), QStringLiteral("sqlite"), QStringLiteral("postgres"), QStringLiteral("postgresql"), QStringLiteral("mysql"),
    };
    static const QSet<QString> cfg = {
        QStringLiteral("json"), QStringLiteral("jsonc"), QStringLiteral("yaml"), QStringLiteral("yml"),
        QStringLiteral("toml"), QStringLiteral("ini"), QStringLiteral("conf"), QStringLiteral("env"),
    };
    static const QSet<QString> markup = {QStringLiteral("html"), QStringLiteral("htm"), QStringLiteral("xml"), QStringLiteral("svg")};
    static const QSet<QString> css = {QStringLiteral("css"), QStringLiteral("scss"), QStringLiteral("less"), QStringLiteral("qss")};

    if (cLike.contains(lang)) return MarkdownHighlighter::LangCLike;
    if (py.contains(lang)) return MarkdownHighlighter::LangPython;
    if (sh.contains(lang)) return MarkdownHighlighter::LangShell;
    if (sql.contains(lang)) return MarkdownHighlighter::LangSql;
    if (cfg.contains(lang)) return MarkdownHighlighter::LangConfig;
    if (markup.contains(lang)) return MarkdownHighlighter::LangMarkup;
    if (css.contains(lang)) return MarkdownHighlighter::LangCss;
    return MarkdownHighlighter::LangNone;
}

bool isCodeKeyword(const QString &word, int fam) {
    if (fam == MarkdownHighlighter::LangCLike) {
        static const QSet<QString> kw = {
            QStringLiteral("fn"), QStringLiteral("let"), QStringLiteral("mut"), QStringLiteral("const"), QStringLiteral("static"),
            QStringLiteral("pub"), QStringLiteral("struct"), QStringLiteral("enum"), QStringLiteral("impl"), QStringLiteral("trait"),
            QStringLiteral("type"), QStringLiteral("use"), QStringLiteral("mod"), QStringLiteral("match"), QStringLiteral("if"),
            QStringLiteral("else"), QStringLiteral("for"), QStringLiteral("while"), QStringLiteral("loop"), QStringLiteral("break"),
            QStringLiteral("continue"), QStringLiteral("return"), QStringLiteral("async"), QStringLiteral("await"), QStringLiteral("move"),
            QStringLiteral("function"), QStringLiteral("var"), QStringLiteral("class"), QStringLiteral("import"), QStringLiteral("export"),
            QStringLiteral("from"), QStringLiteral("default"), QStringLiteral("new"), QStringLiteral("try"), QStringLiteral("catch"),
            QStringLiteral("finally"), QStringLiteral("throw"), QStringLiteral("switch"), QStringLiteral("case"), QStringLiteral("public"),
            QStringLiteral("private"), QStringLiteral("protected"), QStringLiteral("virtual"), QStringLiteral("override"), QStringLiteral("namespace"),
            QStringLiteral("using"), QStringLiteral("template"), QStringLiteral("auto"), QStringLiteral("package"), QStringLiteral("func"),
            QStringLiteral("defer"), QStringLiteral("go"), QStringLiteral("true"), QStringLiteral("false"), QStringLiteral("null"),
            QStringLiteral("nullptr"), QStringLiteral("nil"), QStringLiteral("undefined"), QStringLiteral("this"), QStringLiteral("self"),
        };
        return kw.contains(word);
    }
    if (fam == MarkdownHighlighter::LangPython) {
        static const QSet<QString> kw = {
            QStringLiteral("def"), QStringLiteral("class"), QStringLiteral("if"), QStringLiteral("elif"), QStringLiteral("else"),
            QStringLiteral("for"), QStringLiteral("while"), QStringLiteral("break"), QStringLiteral("continue"), QStringLiteral("return"),
            QStringLiteral("yield"), QStringLiteral("import"), QStringLiteral("from"), QStringLiteral("as"), QStringLiteral("with"),
            QStringLiteral("try"), QStringLiteral("except"), QStringLiteral("finally"), QStringLiteral("raise"), QStringLiteral("pass"),
            QStringLiteral("lambda"), QStringLiteral("async"), QStringLiteral("await"), QStringLiteral("and"), QStringLiteral("or"),
            QStringLiteral("not"), QStringLiteral("in"), QStringLiteral("is"), QStringLiteral("None"), QStringLiteral("True"),
            QStringLiteral("False"), QStringLiteral("self"), QStringLiteral("assert"),
        };
        return kw.contains(word);
    }
    if (fam == MarkdownHighlighter::LangShell) {
        static const QSet<QString> kw = {
            QStringLiteral("if"), QStringLiteral("then"), QStringLiteral("else"), QStringLiteral("elif"), QStringLiteral("fi"),
            QStringLiteral("for"), QStringLiteral("in"), QStringLiteral("do"), QStringLiteral("done"), QStringLiteral("while"),
            QStringLiteral("case"), QStringLiteral("esac"), QStringLiteral("function"), QStringLiteral("return"), QStringLiteral("export"),
            QStringLiteral("local"), QStringLiteral("echo"), QStringLiteral("cd"), QStringLiteral("sudo"), QStringLiteral("set"),
            QStringLiteral("exit"), QStringLiteral("true"), QStringLiteral("false"),
        };
        return kw.contains(word);
    }
    if (fam == MarkdownHighlighter::LangSql) {
        static const QSet<QString> kw = {
            QStringLiteral("SELECT"), QStringLiteral("FROM"), QStringLiteral("WHERE"), QStringLiteral("JOIN"), QStringLiteral("LEFT"),
            QStringLiteral("RIGHT"), QStringLiteral("INNER"), QStringLiteral("ON"), QStringLiteral("AS"), QStringLiteral("AND"),
            QStringLiteral("OR"), QStringLiteral("NOT"), QStringLiteral("IN"), QStringLiteral("IS"), QStringLiteral("NULL"),
            QStringLiteral("ORDER"), QStringLiteral("BY"), QStringLiteral("GROUP"), QStringLiteral("HAVING"), QStringLiteral("LIMIT"),
            QStringLiteral("INSERT"), QStringLiteral("INTO"), QStringLiteral("VALUES"), QStringLiteral("UPDATE"), QStringLiteral("SET"),
            QStringLiteral("DELETE"), QStringLiteral("CREATE"), QStringLiteral("TABLE"), QStringLiteral("INDEX"), QStringLiteral("DROP"),
            QStringLiteral("PRIMARY"), QStringLiteral("KEY"), QStringLiteral("DISTINCT"), QStringLiteral("UNION"), QStringLiteral("CASE"),
            QStringLiteral("WHEN"), QStringLiteral("THEN"), QStringLiteral("ELSE"), QStringLiteral("END"), QStringLiteral("ASC"), QStringLiteral("DESC"),
        };
        return kw.contains(word.toUpper());
    }
    if (fam == MarkdownHighlighter::LangConfig) {
        return word == QStringLiteral("true") || word == QStringLiteral("false") || word == QStringLiteral("null");
    }
    return false;
}

bool isCodeType(const QString &word, int fam) {
    if (fam == MarkdownHighlighter::LangCLike) {
        static const QSet<QString> typ = {
            QStringLiteral("bool"), QStringLiteral("char"), QStringLiteral("str"), QStringLiteral("String"), QStringLiteral("Vec"),
            QStringLiteral("Option"), QStringLiteral("Result"), QStringLiteral("Box"), QStringLiteral("Arc"), QStringLiteral("HashMap"),
            QStringLiteral("i8"), QStringLiteral("i16"), QStringLiteral("i32"), QStringLiteral("i64"), QStringLiteral("isize"),
            QStringLiteral("u8"), QStringLiteral("u16"), QStringLiteral("u32"), QStringLiteral("u64"), QStringLiteral("usize"),
            QStringLiteral("f32"), QStringLiteral("f64"), QStringLiteral("int"), QStringLiteral("long"), QStringLiteral("float"),
            QStringLiteral("double"), QStringLiteral("void"), QStringLiteral("size_t"), QStringLiteral("QString"), QStringLiteral("QWidget"),
            QStringLiteral("number"), QStringLiteral("string"), QStringLiteral("boolean"), QStringLiteral("Promise"), QStringLiteral("Self"),
        };
        return typ.contains(word);
    }
    if (fam == MarkdownHighlighter::LangPython) {
        static const QSet<QString> typ = {
            QStringLiteral("int"), QStringLiteral("float"), QStringLiteral("str"), QStringLiteral("bool"),
            QStringLiteral("list"), QStringLiteral("dict"), QStringLiteral("set"), QStringLiteral("tuple"),
        };
        return typ.contains(word);
    }
    return false;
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

    // Syntax highlighting formats inside fenced code blocks (matches right-side Rust preview palette)
    auto makeCodeFmt = [this](const QColor &fg, bool bold = false, bool italic = false) {
        QTextCharFormat f = m_codeBlockFormat;
        f.setForeground(fg);
        if (bold) f.setFontWeight(QFont::DemiBold);
        if (italic) f.setFontItalic(true);
        return f;
    };
    const bool dk = m_palette.isDark;
    m_codeKwFormat  = makeCodeFmt(QColor(dk ? QStringLiteral("#c678dd") : QStringLiteral("#8959a8")), true);
    m_codeStrFormat = makeCodeFmt(QColor(dk ? QStringLiteral("#98c379") : QStringLiteral("#22863a")));
    m_codeComFormat = makeCodeFmt(QColor(dk ? QStringLiteral("#7f848e") : QStringLiteral("#6a737d")), false, true);
    m_codeNumFormat = makeCodeFmt(QColor(dk ? QStringLiteral("#d19a66") : QStringLiteral("#005cc5")));
    m_codeTypFormat = makeCodeFmt(QColor(dk ? QStringLiteral("#e5c07b") : QStringLiteral("#b05a00")));
    m_codeFnFormat  = makeCodeFmt(QColor(dk ? QStringLiteral("#61afef") : QStringLiteral("#0550ae")));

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

    // Blockquote & GitHub/Obsidian Callout marker (`> [!NOTE]`, `> [!WARNING]`, etc.)
    {
        QTextCharFormat fmt;
        fmt.setForeground(muted);
        fmt.setFontItalic(true);
        m_rules.append({QRegularExpression(QStringLiteral("^>.*$")), fmt});

        QTextCharFormat calloutFmt;
        calloutFmt.setForeground(accent);
        calloutFmt.setFontWeight(QFont::Bold);
        calloutFmt.setFontItalic(false);
        m_rules.append({QRegularExpression(QStringLiteral("^>\\s*\\[!(?:NOTE|TIP|IMPORTANT|WARNING|CAUTION|INFO|HINT|WARN|DANGER)\\]"),
                                           QRegularExpression::CaseInsensitiveOption), calloutFmt});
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

    // Footnotes [^id] & [^id]: ...
    {
        QTextCharFormat fmt;
        fmt.setForeground(accent);
        fmt.setFontWeight(QFont::DemiBold);
        m_rules.append({QRegularExpression(QStringLiteral("\\[\\^[^\\]\\s]+\\]:?")), fmt});
    }

    // [toc] / [[toc]] marker & definition list prefix `: `
    {
        QTextCharFormat fmt;
        fmt.setForeground(accent);
        fmt.setFontWeight(QFont::DemiBold);
        m_rules.append({QRegularExpression(QStringLiteral("^\\s*\\[\\[?toc\\]?\\]\\s*$"), QRegularExpression::CaseInsensitiveOption), fmt});
        m_rules.append({QRegularExpression(QStringLiteral("^:\\s+")), fmt});
    }

    // Subscript ~sub~ & Superscript ^sup^
    {
        QTextCharFormat fmt;
        fmt.setForeground(QColor(m_palette.isDark ? QStringLiteral("#a78bfa") : QStringLiteral("#6d28d9")));
        m_rules.append({QRegularExpression(QStringLiteral("(?<!~)~[^~\\s\\n][^~\\n]*~(?!~)")), fmt});
        m_rules.append({QRegularExpression(QStringLiteral("\\^[^^\\s\\n][^^\\n]*\\^")), fmt});
    }

    // Math inline $...$ and display $$...$$
    {
        QTextCharFormat fmt;
        fmt.setFontFamilies(m_monoFamilies);
        fmt.setForeground(QColor(m_palette.isDark ? QStringLiteral("#38bdf8") : QStringLiteral("#0369a1")));
        fmt.setBackground(codeBg);
        m_rules.append({QRegularExpression(QStringLiteral("\\$\\$[^\\n]+\\$\\$")), fmt});
        m_rules.append({QRegularExpression(QStringLiteral("(?<!\\$)\\$[^$\\n]+\\$(?!\\$)")), fmt});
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

void MarkdownHighlighter::highlightCodeLine(const QString &text, int langFamily) {
    if (langFamily == LangNone || text.length() > 2048) return;
    const int n = static_cast<int>(text.length());
    int i = 0;

    if (langFamily == LangMarkup) {
        while (i < n) {
            if (text.mid(i, 4) == QStringLiteral("<!--")) {
                const int end = text.indexOf(QStringLiteral("-->"), i + 4);
                const int len = (end >= 0 ? (end + 3 - i) : (n - i));
                setFormat(i, len, m_codeComFormat);
                i += len;
                continue;
            }
            if (text.at(i) == QLatin1Char('<')) {
                const int end = text.indexOf(QLatin1Char('>'), i + 1);
                if (end > i) {
                    setFormat(i, end - i + 1, m_codeKwFormat);
                    i = end + 1;
                    continue;
                }
            }
            ++i;
        }
        return;
    }

    while (i < n) {
        const QChar ch = text.at(i);
        // Line comments
        if ((langFamily == LangCLike || langFamily == LangCss) && ch == QLatin1Char('/') && i + 1 < n && text.at(i + 1) == QLatin1Char('/')) {
            setFormat(i, n - i, m_codeComFormat);
            return;
        }
        if ((langFamily == LangPython || langFamily == LangShell || langFamily == LangConfig) && ch == QLatin1Char('#')) {
            setFormat(i, n - i, m_codeComFormat);
            return;
        }
        if (langFamily == LangSql && ch == QLatin1Char('-') && i + 1 < n && text.at(i + 1) == QLatin1Char('-')) {
            setFormat(i, n - i, m_codeComFormat);
            return;
        }
        // Inline block comment /* ... */
        if ((langFamily == LangCLike || langFamily == LangCss || langFamily == LangSql) && ch == QLatin1Char('/') && i + 1 < n && text.at(i + 1) == QLatin1Char('*')) {
            const int end = text.indexOf(QStringLiteral("*/"), i + 2);
            const int len = (end >= 0 ? (end + 2 - i) : (n - i));
            setFormat(i, len, m_codeComFormat);
            i += len;
            continue;
        }
        // Strings
        if (ch == QLatin1Char('"') || ch == QLatin1Char('\'') ||
            (ch == QLatin1Char('`') && (langFamily == LangCLike || langFamily == LangShell))) {
            const QChar q = ch;
            const int start = i++;
            while (i < n) {
                if (text.at(i) == QLatin1Char('\\') && i + 1 < n && langFamily != LangSql) {
                    i += 2;
                    continue;
                }
                if (text.at(i) == q) {
                    ++i;
                    break;
                }
                ++i;
            }
            bool isCfgKey = false;
            if (langFamily == LangConfig && q == QLatin1Char('"')) {
                int j = i;
                while (j < n && (text.at(j) == QLatin1Char(' ') || text.at(j) == QLatin1Char('\t'))) ++j;
                isCfgKey = (j < n && text.at(j) == QLatin1Char(':'));
            }
            setFormat(start, i - start, isCfgKey ? m_codeTypFormat : m_codeStrFormat);
            continue;
        }
        // Numbers
        if (ch.isDigit() && (i == 0 || (!text.at(i - 1).isLetterOrNumber() && text.at(i - 1) != QLatin1Char('_')))) {
            const int start = i++;
            while (i < n && (text.at(i).isLetterOrNumber() || text.at(i) == QLatin1Char('.') || text.at(i) == QLatin1Char('_'))) {
                ++i;
            }
            setFormat(start, i - start, m_codeNumFormat);
            continue;
        }
        // Identifiers / Keywords / Types / Functions
        if (ch.isLetter() || ch == QLatin1Char('_') || (langFamily == LangShell && ch == QLatin1Char('$'))) {
            const int start = i++;
            while (i < n && (text.at(i).isLetterOrNumber() || text.at(i) == QLatin1Char('_') ||
                             (langFamily == LangCss && text.at(i) == QLatin1Char('-')))) {
                ++i;
            }
            const QString word = text.mid(start, i - start);
            if (langFamily == LangShell && word.startsWith(QLatin1Char('$'))) {
                setFormat(start, i - start, m_codeTypFormat);
            } else if (isCodeKeyword(word, langFamily)) {
                setFormat(start, i - start, m_codeKwFormat);
            } else if (isCodeType(word, langFamily)) {
                setFormat(start, i - start, m_codeTypFormat);
            } else if (i < n && text.at(i) == QLatin1Char('(')) {
                setFormat(start, i - start, m_codeFnFormat);
            } else if (langFamily == LangConfig) {
                int j = i;
                while (j < n && (text.at(j) == QLatin1Char(' ') || text.at(j) == QLatin1Char('\t'))) ++j;
                if (j < n && (text.at(j) == QLatin1Char(':') || text.at(j) == QLatin1Char('='))) {
                    setFormat(start, i - start, m_codeTypFormat);
                }
            }
            continue;
        }
        ++i;
    }
}

void MarkdownHighlighter::highlightBlock(const QString &text) {
    const int prevState = previousBlockState();
    const bool inCodeBlock = (prevState > 0) && (prevState & StateCodeBlock);
    const int prevLang = inCodeBlock ? ((prevState >> CodeLangShift) & 0x0F) : LangNone;
    const bool isFence = text.trimmed().startsWith(QStringLiteral("```"));

    if (isFence) {
        setFormat(0, static_cast<int>(text.length()), m_fenceFormat);
        if (inCodeBlock) {
            setCurrentBlockState(0);
        } else {
            const int lang = classifyFenceLang(text);
            setCurrentBlockState(StateCodeBlock | (lang << CodeLangShift));
        }
        return;
    }

    if (inCodeBlock) {
        setFormat(0, static_cast<int>(text.length()), m_codeBlockFormat);
        highlightCodeLine(text, prevLang);
        setCurrentBlockState(StateCodeBlock | (prevLang << CodeLangShift));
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
