//! Zero-dependency lightweight syntax highlighter for fenced HTML `<pre><code class="language-...">` blocks.
//!
//! Produces `<span class="hl-...">` tokens directly inside the rendered HTML so native Qt `QTextDocument`
//! can render colorful code blocks with zero WebView overhead and negligible memory footprint.

#[derive(Clone, Copy, PartialEq, Eq)]
enum LangFamily {
    CLike,
    Python,
    Shell,
    Sql,
    Config,
    Markup,
    Css,
}

/// Applies lightweight syntax highlighting to `<pre><code class="language-...">` blocks in HTML.
pub fn highlight_code_blocks(html: &str) -> String {
    if !html.contains("<pre><code class=\"language-") {
        return html.to_string();
    }

    let mut out = String::with_capacity(html.len() + 256);
    let mut cursor = 0usize;
    const PREFIX: &str = "<pre><code class=\"language-";

    while cursor < html.len() {
        let rest = &html[cursor..];
        let Some(rel_start) = rest.find(PREFIX) else {
            out.push_str(rest);
            break;
        };
        out.push_str(&rest[..rel_start]);
        let tag_start = cursor + rel_start;
        let lang_start = tag_start + PREFIX.len();

        let Some(quote_rel) = html[lang_start..].find('"') else {
            out.push_str(&html[tag_start..]);
            break;
        };
        let lang_raw = &html[lang_start..lang_start + quote_rel];
        let Some(open_end_rel) = html[lang_start + quote_rel..].find('>') else {
            out.push_str(&html[tag_start..]);
            break;
        };
        let body_start = lang_start + quote_rel + open_end_rel + 1;
        let Some(close_rel) = html[body_start..].find("</code></pre>") else {
            out.push_str(&html[tag_start..]);
            break;
        };
        let body_end = body_start + close_rel;

        out.push_str(&html[tag_start..tag_start + 4]);
        let safe_lang: String = lang_raw
            .trim()
            .chars()
            .filter(|c| c.is_ascii_alphanumeric() || matches!(c, '_' | '-' | '+' | '#'))
            .collect();
        if !safe_lang.is_empty() {
            out.push_str(" data-lang=\"");
            out.push_str(&safe_lang);
            out.push('"');
        }
        out.push_str(&html[tag_start + 4..body_start]);
        let lang_lower = lang_raw.trim().to_ascii_lowercase();
        let code_html = &html[body_start..body_end];

        if let Some(family) = classify_language(&lang_lower) {
            let decoded = decode_basic_entities(code_html);
            out.push_str(&highlight_source(&decoded, &lang_lower, family));
        } else {
            out.push_str(code_html);
        }
        out.push_str("</code></pre>");
        cursor = body_end + "</code></pre>".len();
    }

    out
}

fn classify_language(lang: &str) -> Option<LangFamily> {
    match lang {
        "rust" | "rs" | "js" | "javascript" | "jsx" | "ts" | "typescript" | "tsx" | "c" | "h"
        | "cpp" | "c++" | "cxx" | "hpp" | "cs" | "csharp" | "java" | "go" | "golang" | "kotlin"
        | "kt" | "swift" | "dart" | "php" => Some(LangFamily::CLike),
        "py" | "python" | "python3" => Some(LangFamily::Python),
        "sh" | "bash" | "zsh" | "shell" | "ps1" | "powershell" | "pwsh" | "bat" | "cmd" => {
            Some(LangFamily::Shell)
        }
        "sql" | "sqlite" | "postgres" | "postgresql" | "mysql" => Some(LangFamily::Sql),
        "json" | "jsonc" | "yaml" | "yml" | "toml" | "ini" | "conf" | "env" => {
            Some(LangFamily::Config)
        }
        "html" | "htm" | "xml" | "svg" => Some(LangFamily::Markup),
        "css" | "scss" | "less" | "qss" => Some(LangFamily::Css),
        _ => None,
    }
}

fn decode_basic_entities(s: &str) -> String {
    s.replace("&lt;", "<")
        .replace("&gt;", ">")
        .replace("&quot;", "\"")
        .replace("&#39;", "'")
        .replace("&#x27;", "'")
        .replace("&amp;", "&")
}

fn push_escaped(out: &mut String, s: &str) {
    for ch in s.chars() {
        match ch {
            '&' => out.push_str("&amp;"),
            '<' => out.push_str("&lt;"),
            '>' => out.push_str("&gt;"),
            '"' => out.push_str("&quot;"),
            _ => out.push(ch),
        }
    }
}

fn push_span(out: &mut String, cls: &str, text: &str) {
    out.push_str("<span class=\"");
    out.push_str(cls);
    out.push_str("\">");
    push_escaped(out, text);
    out.push_str("</span>");
}

fn highlight_source(src: &str, lang: &str, family: LangFamily) -> String {
    if family == LangFamily::Markup {
        return highlight_markup(src);
    }

    let bytes = src.as_bytes();
    let len = bytes.len();
    let mut out = String::with_capacity(len + len / 3);
    let mut i = 0usize;

    while i < len {
        let b = bytes[i];

        // 1. Line comments
        if (family == LangFamily::CLike || family == LangFamily::Css || lang == "jsonc")
            && b == b'/'
            && i + 1 < len
            && bytes[i + 1] == b'/'
        {
            let end = src[i..].find('\n').map(|o| i + o).unwrap_or(len);
            push_span(&mut out, "hl-com", &src[i..end]);
            i = end;
            continue;
        }
        if (family == LangFamily::Python
            || family == LangFamily::Shell
            || family == LangFamily::Config)
            && b == b'#'
            && lang != "json"
        {
            let end = src[i..].find('\n').map(|o| i + o).unwrap_or(len);
            push_span(&mut out, "hl-com", &src[i..end]);
            i = end;
            continue;
        }
        if family == LangFamily::Sql && b == b'-' && i + 1 < len && bytes[i + 1] == b'-' {
            let end = src[i..].find('\n').map(|o| i + o).unwrap_or(len);
            push_span(&mut out, "hl-com", &src[i..end]);
            i = end;
            continue;
        }

        // 2. Block comments /* ... */
        if matches!(
            family,
            LangFamily::CLike | LangFamily::Css | LangFamily::Sql
        ) && b == b'/'
            && i + 1 < len
            && bytes[i + 1] == b'*'
        {
            let end = src[i + 2..]
                .find("*/")
                .map(|o| i + 2 + o + 2)
                .unwrap_or(len);
            push_span(&mut out, "hl-com", &src[i..end]);
            i = end;
            continue;
        }

        // 3. Strings ("...", '...', `...`)
        if b == b'"'
            || b == b'\''
            || (b == b'`' && matches!(family, LangFamily::CLike | LangFamily::Shell))
        {
            // Avoid treating Rust lifetime `'a` as a string literal
            if b == b'\'' && matches!(lang, "rust" | "rs") {
                let is_char_lit = (i + 2 < len && bytes[i + 2] == b'\'')
                    || (i + 3 < len && bytes[i + 1] == b'\\' && bytes[i + 3] == b'\'');
                if !is_char_lit {
                    out.push('\'');
                    i += 1;
                    continue;
                }
            }
            let quote = b;
            let start = i;
            i += 1;
            while i < len {
                if bytes[i] == b'\\' && i + 1 < len && family != LangFamily::Sql {
                    i += 2;
                    continue;
                }
                if bytes[i] == quote {
                    i += 1;
                    break;
                }
                if bytes[i] == b'\n' && quote != b'`' {
                    break;
                }
                i += 1;
            }
            // In JSON/YAML/TOML, object keys followed by `:` get type color
            if family == LangFamily::Config && quote == b'"' {
                let rest_trim = src[i..].trim_start_matches([' ', '\t']);
                if rest_trim.starts_with(':') {
                    push_span(&mut out, "hl-typ", &src[start..i]);
                    continue;
                }
            }
            push_span(&mut out, "hl-str", &src[start..i]);
            continue;
        }

        // 4. Numbers
        if b.is_ascii_digit()
            && (i == 0 || !(bytes[i - 1].is_ascii_alphanumeric() || bytes[i - 1] == b'_'))
        {
            let start = i;
            i += 1;
            while i < len
                && (bytes[i].is_ascii_alphanumeric() || bytes[i] == b'.' || bytes[i] == b'_')
            {
                i += 1;
            }
            push_span(&mut out, "hl-num", &src[start..i]);
            continue;
        }

        // 5. Identifiers / Keywords / Types / Function calls
        if b.is_ascii_alphabetic() || b == b'_' || (family == LangFamily::Shell && b == b'$') {
            let start = i;
            i += 1;
            while i < len
                && (bytes[i].is_ascii_alphanumeric()
                    || bytes[i] == b'_'
                    || (family == LangFamily::Css && bytes[i] == b'-'))
            {
                i += 1;
            }
            let word = &src[start..i];
            if family == LangFamily::Shell && word.starts_with('$') {
                push_span(&mut out, "hl-typ", word);
                continue;
            }
            if is_keyword(word, family) {
                push_span(&mut out, "hl-kw", word);
            } else if is_builtin_type(word, family) {
                push_span(&mut out, "hl-typ", word);
            } else if src[i..].starts_with('(') {
                push_span(&mut out, "hl-fn", word);
            } else if family == LangFamily::Config
                && src[i..]
                    .trim_start_matches([' ', '\t'])
                    .starts_with([':', '='])
            {
                push_span(&mut out, "hl-typ", word);
            } else {
                push_escaped(&mut out, word);
            }
            continue;
        }

        // Single character fallback (UTF-8 safe)
        let ch = src[i..].chars().next().unwrap();
        match ch {
            '&' => out.push_str("&amp;"),
            '<' => out.push_str("&lt;"),
            '>' => out.push_str("&gt;"),
            '"' => out.push_str("&quot;"),
            _ => out.push(ch),
        }
        i += ch.len_utf8();
    }

    out
}

fn highlight_markup(src: &str) -> String {
    let bytes = src.as_bytes();
    let len = bytes.len();
    let mut out = String::with_capacity(len + len / 3);
    let mut i = 0usize;

    while i < len {
        if src[i..].starts_with("<!--") {
            let end = src[i + 4..]
                .find("-->")
                .map(|o| i + 4 + o + 3)
                .unwrap_or(len);
            push_span(&mut out, "hl-com", &src[i..end]);
            i = end;
            continue;
        }
        if bytes[i] == b'<' {
            let Some(rel_end) = src[i..].find('>') else {
                push_escaped(&mut out, &src[i..]);
                break;
            };
            let tag = &src[i..=i + rel_end];
            push_span(&mut out, "hl-kw", tag);
            i += rel_end + 1;
            continue;
        }
        let next = src[i..].find('<').map(|o| i + o).unwrap_or(len);
        push_escaped(&mut out, &src[i..next]);
        i = next;
    }
    out
}

fn is_keyword(word: &str, family: LangFamily) -> bool {
    match family {
        LangFamily::CLike => matches!(
            word,
            "fn" | "let"
                | "mut"
                | "const"
                | "static"
                | "pub"
                | "struct"
                | "enum"
                | "impl"
                | "trait"
                | "type"
                | "use"
                | "mod"
                | "match"
                | "if"
                | "else"
                | "for"
                | "while"
                | "loop"
                | "break"
                | "continue"
                | "return"
                | "async"
                | "await"
                | "move"
                | "ref"
                | "where"
                | "unsafe"
                | "extern"
                | "crate"
                | "self"
                | "super"
                | "function"
                | "var"
                | "class"
                | "extends"
                | "implements"
                | "interface"
                | "import"
                | "export"
                | "from"
                | "default"
                | "new"
                | "try"
                | "catch"
                | "finally"
                | "throw"
                | "switch"
                | "case"
                | "public"
                | "private"
                | "protected"
                | "virtual"
                | "override"
                | "namespace"
                | "using"
                | "template"
                | "typename"
                | "auto"
                | "package"
                | "func"
                | "defer"
                | "go"
                | "chan"
                | "select"
                | "true"
                | "false"
                | "null"
                | "nullptr"
                | "nil"
                | "undefined"
                | "this"
                | "in"
                | "of"
                | "as"
        ),
        LangFamily::Python => matches!(
            word,
            "def"
                | "class"
                | "if"
                | "elif"
                | "else"
                | "for"
                | "while"
                | "break"
                | "continue"
                | "return"
                | "yield"
                | "import"
                | "from"
                | "as"
                | "with"
                | "try"
                | "except"
                | "finally"
                | "raise"
                | "pass"
                | "lambda"
                | "async"
                | "await"
                | "and"
                | "or"
                | "not"
                | "in"
                | "is"
                | "None"
                | "True"
                | "False"
                | "self"
                | "global"
                | "nonlocal"
                | "assert"
        ),
        LangFamily::Shell => matches!(
            word,
            "if" | "then"
                | "else"
                | "elif"
                | "fi"
                | "for"
                | "in"
                | "do"
                | "done"
                | "while"
                | "case"
                | "esac"
                | "function"
                | "return"
                | "export"
                | "local"
                | "readonly"
                | "echo"
                | "cd"
                | "sudo"
                | "set"
                | "exit"
                | "true"
                | "false"
        ),
        LangFamily::Sql => {
            let up = word.to_ascii_uppercase();
            matches!(
                up.as_str(),
                "SELECT"
                    | "FROM"
                    | "WHERE"
                    | "JOIN"
                    | "LEFT"
                    | "RIGHT"
                    | "INNER"
                    | "OUTER"
                    | "ON"
                    | "AS"
                    | "AND"
                    | "OR"
                    | "NOT"
                    | "IN"
                    | "IS"
                    | "NULL"
                    | "ORDER"
                    | "BY"
                    | "GROUP"
                    | "HAVING"
                    | "LIMIT"
                    | "OFFSET"
                    | "INSERT"
                    | "INTO"
                    | "VALUES"
                    | "UPDATE"
                    | "SET"
                    | "DELETE"
                    | "CREATE"
                    | "TABLE"
                    | "INDEX"
                    | "DROP"
                    | "ALTER"
                    | "ADD"
                    | "PRIMARY"
                    | "KEY"
                    | "UNIQUE"
                    | "DEFAULT"
                    | "DISTINCT"
                    | "UNION"
                    | "CASE"
                    | "WHEN"
                    | "THEN"
                    | "ELSE"
                    | "END"
                    | "ASC"
                    | "DESC"
            )
        }
        LangFamily::Config => matches!(word, "true" | "false" | "null" | "yes" | "no"),
        LangFamily::Css => matches!(word, "important" | "none" | "auto" | "inherit" | "solid"),
        LangFamily::Markup => false,
    }
}

fn is_builtin_type(word: &str, family: LangFamily) -> bool {
    match family {
        LangFamily::CLike => matches!(
            word,
            "bool"
                | "char"
                | "str"
                | "String"
                | "Vec"
                | "Option"
                | "Result"
                | "Box"
                | "Arc"
                | "Rc"
                | "HashMap"
                | "HashSet"
                | "i8"
                | "i16"
                | "i32"
                | "i64"
                | "isize"
                | "u8"
                | "u16"
                | "u32"
                | "u64"
                | "usize"
                | "f32"
                | "f64"
                | "int"
                | "long"
                | "short"
                | "float"
                | "double"
                | "void"
                | "size_t"
                | "QString"
                | "QWidget"
                | "QObject"
                | "QJsonObject"
                | "QJsonArray"
                | "number"
                | "string"
                | "boolean"
                | "any"
                | "unknown"
                | "Promise"
                | "Array"
                | "Map"
                | "Set"
                | "Self"
        ),
        LangFamily::Python => matches!(
            word,
            "int"
                | "float"
                | "str"
                | "bool"
                | "list"
                | "dict"
                | "set"
                | "tuple"
                | "bytes"
                | "object"
        ),
        LangFamily::Sql => {
            let up = word.to_ascii_uppercase();
            matches!(
                up.as_str(),
                "INTEGER"
                    | "INT"
                    | "BIGINT"
                    | "TEXT"
                    | "VARCHAR"
                    | "REAL"
                    | "FLOAT"
                    | "BLOB"
                    | "BOOLEAN"
            )
        }
        _ => false,
    }
}

#[cfg(test)]
mod tests {
    use crate::import::html_to_markdown;
    use crate::render::render_markdown;

    #[test]
    fn highlights_rust_and_sql_and_roundtrips_cleanly() {
        let md = "```rust\n// hello\nfn main() {\n    let x: i32 = 42;\n    println!(\"ok\");\n}\n```\n\n```sql\nSELECT id FROM notes WHERE deleted_time IS NULL;\n```";
        let rendered = render_markdown(md);
        assert!(rendered.html.contains("hl-kw"));
        assert!(rendered.html.contains("hl-com"));
        assert!(rendered.html.contains("hl-str"));
        assert!(rendered.html.contains("hl-num"));
        assert!(rendered.html.contains("hl-typ"));

        // WYSIWYG round-trip strips spans inside <pre> cleanly
        let back = html_to_markdown(&rendered.html);
        assert!(back.contains("```rust\n// hello\nfn main()"));
        assert!(back.contains("SELECT id FROM notes"));
        assert!(!back.contains("hl-kw"));
    }
}
