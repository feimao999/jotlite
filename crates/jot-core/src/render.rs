//! Rust-side Markdown rendering via `comrak` (GFM) + `ammonia` HTML sanitization.
//!
//! Supports Joplin-compatible extensions:
//! - `==highlight==` -> `<mark>`
//! - `++underline++` -> `<ins>`
//! - `~subscript~` -> `<sub>` (alongside `~~strikethrough~~` and `^superscript^`)
//! - `[toc]` / `[[toc]]` -> automatic heading Table of Contents with anchor links
//! - KaTeX math (`$` / `$$`) and Mermaid diagrams detection for lazy loading

use std::collections::{HashMap, HashSet};

use comrak::{markdown_to_html, Options};
use serde::{Deserialize, Serialize};

/// Result of rendering a Markdown note into sanitized HTML.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct RenderedMarkdown {
    pub html: String,
    pub has_math: bool,
    pub has_mermaid: bool,
}

/// Configurable Joplin-compatible Markdown rendering switches.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct MarkdownRenderOptions {
    #[serde(default)]
    pub softbreaks: bool,
    #[serde(default)]
    pub typographer: bool,
    #[serde(default = "default_true")]
    pub linkify: bool,
    #[serde(default = "default_true")]
    pub katex: bool,
    #[serde(default = "default_true")]
    pub mermaid: bool,
    #[serde(default = "default_true")]
    pub mark: bool,
    #[serde(default = "default_true")]
    pub insert: bool,
    #[serde(default = "default_true")]
    pub sub: bool,
    #[serde(default = "default_true")]
    pub sup: bool,
    #[serde(default = "default_true")]
    pub footnote: bool,
    #[serde(default = "default_true")]
    pub toc: bool,
    #[serde(default = "default_true")]
    pub deflist: bool,
    #[serde(default)]
    pub emoji: bool,
    #[serde(default = "default_true")]
    pub media_player: bool,
}

fn default_true() -> bool {
    true
}

impl Default for MarkdownRenderOptions {
    fn default() -> Self {
        Self {
            softbreaks: false,
            typographer: false,
            linkify: true,
            katex: true,
            mermaid: true,
            mark: true,
            insert: true,
            sub: true,
            sup: true,
            footnote: true,
            toc: true,
            deflist: true,
            emoji: false,
            media_player: true,
        }
    }
}

/// Renders Markdown to sanitized HTML using default options.
pub fn render_markdown(markdown: &str) -> RenderedMarkdown {
    render_markdown_with_options(markdown, &MarkdownRenderOptions::default())
}

/// Renders Markdown to sanitized HTML honoring user Markdown plugin switches.
pub fn render_markdown_with_options(
    markdown: &str,
    opts: &MarkdownRenderOptions,
) -> RenderedMarkdown {
    let mut options = Options::default();
    options.extension.strikethrough = true;
    options.extension.tagfilter = true;
    options.extension.table = true;
    options.extension.autolink = opts.linkify;
    options.extension.tasklist = true;
    options.extension.superscript = opts.sup;
    options.extension.footnotes = opts.footnote;
    options.extension.description_lists = opts.deflist;
    options.extension.math_dollars = opts.katex;
    options.extension.math_code = opts.katex;
    options.parse.smart = opts.typographer;
    options.render.hardbreaks = opts.softbreaks;
    // Allow safe inline HTML tags (`<br>`, `<u>`, `<sub>`, `<sup>`, `<mark>`, etc.) inside
    // Markdown and GFM tables (matching Joplin), then sanitize strictly with `ammonia` below.
    options.render.unsafe_ = true;

    // Rewrite Joplin-style internal links `:/<32-hex>` to `jot://<32-hex>` prior to HTML parsing
    // and optionally protect single-tilde subscripts `~sub~` from GFM's 1-tilde strikethrough rule.
    let rewritten = rewrite_joplin_links(markdown);
    let prepared = if opts.sub {
        protect_single_tilde_subscripts(&rewritten)
    } else {
        rewritten
    };
    let raw_html = markdown_to_html(&prepared, &options);

    let has_math = opts.katex && raw_html.contains("data-math-style=");
    let has_mermaid = opts.mermaid && raw_html.contains("language-mermaid");

    let enhanced = apply_joplin_html_extensions(&raw_html, opts);
    let highlighted = crate::syntax::highlight_code_blocks(&enhanced);
    let sanitized = sanitize_html(&highlighted);
    RenderedMarkdown {
        html: sanitized,
        has_math,
        has_mermaid,
    }
}

/// Converts Joplin `:/<id>` internal links in Markdown destinations to `jot://<id>`.
fn rewrite_joplin_links(input: &str) -> String {
    let mut out = String::with_capacity(input.len());
    let bytes = input.as_bytes();
    let mut i = 0;

    while i < bytes.len() {
        if bytes[i] == b'(' && i + 3 < bytes.len() && bytes[i + 1] == b':' && bytes[i + 2] == b'/' {
            // Check if followed by hex characters (Joplin 32-hex or UUID)
            let start = i + 3;
            let mut end = start;
            while end < bytes.len() && (bytes[end].is_ascii_hexdigit() || bytes[end] == b'-') {
                end += 1;
            }
            if end - start >= 16 {
                out.push_str("(jot://");
                out.push_str(&input[start..end]);
                i = end;
                continue;
            }
        }
        let ch = input[i..].chars().next().unwrap();
        out.push(ch);
        i += ch.len_utf8();
    }
    out
}

#[derive(Debug, Clone)]
struct HeadingEntry {
    level: u8,
    id: String,
    text: String,
}

fn strip_html_tags(input: &str) -> String {
    let mut out = String::with_capacity(input.len());
    let mut in_tag = false;
    for ch in input.chars() {
        match ch {
            '<' => in_tag = true,
            '>' => in_tag = false,
            _ if !in_tag => out.push(ch),
            _ => {}
        }
    }
    out
}

fn escape_html_text(input: &str) -> String {
    input
        .replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
        .replace('"', "&quot;")
}

fn slugify_heading(text: &str, seen: &mut HashMap<String, usize>) -> String {
    let mut base = String::new();
    let mut prev_dash = false;
    for ch in text.trim().chars() {
        if ch.is_alphanumeric() {
            for lower in ch.to_lowercase() {
                base.push(lower);
            }
            prev_dash = false;
        } else if (ch.is_whitespace() || ch == '-' || ch == '_') && !base.is_empty() && !prev_dash {
            base.push('-');
            prev_dash = true;
        }
    }
    let base = base.trim_matches('-').to_string();
    let base = if base.is_empty() {
        "section".to_string()
    } else {
        base
    };
    let count = seen.entry(base.clone()).or_insert(0);
    *count += 1;
    if *count == 1 {
        format!("heading-{base}")
    } else {
        format!("heading-{base}-{}", *count)
    }
}

const SUB_OPEN_SENTINEL: &str = "\u{27EA}JOTSUB\u{27EB}";
const SUB_CLOSE_SENTINEL: &str = "\u{27EA}/JOTSUB\u{27EB}";

/// Protects single-tilde `~sub~` outside code blocks, inline code, math, and URLs
/// so `comrak`'s GFM strikethrough (`~` or `~~`) only consumes `~~strike~~`.
fn protect_single_tilde_subscripts(input: &str) -> String {
    if !input.contains('~') {
        return input.to_string();
    }
    let mut out = String::with_capacity(input.len() + 32);
    let mut in_fence = false;
    let mut fence_char = b'`';
    let mut fence_len = 0usize;

    for (line_idx, line) in input.split('\n').enumerate() {
        if line_idx > 0 {
            out.push('\n');
        }
        let trimmed = line.trim_start();
        if !in_fence {
            if trimmed.starts_with("```") || trimmed.starts_with("~~~") {
                let b = trimmed.as_bytes()[0];
                let count = trimmed.bytes().take_while(|&c| c == b).count();
                in_fence = true;
                fence_char = b;
                fence_len = count;
                out.push_str(line);
                continue;
            }
        } else {
            let count = trimmed.bytes().take_while(|&c| c == fence_char).count();
            if count >= fence_len && trimmed[count..].trim().is_empty() {
                in_fence = false;
            }
            out.push_str(line);
            continue;
        }

        // Scan inline text on this line, skipping inline code, math, and link destinations.
        let bytes = line.as_bytes();
        let mut i = 0;
        while i < bytes.len() {
            if bytes[i] == b'`' {
                let tick_len = bytes[i..].iter().take_while(|&&b| b == b'`').count();
                let mut j = i + tick_len;
                let mut closed = None;
                while j < bytes.len() {
                    if bytes[j] == b'`' {
                        let run = bytes[j..].iter().take_while(|&&b| b == b'`').count();
                        if run == tick_len {
                            closed = Some(j + run);
                            break;
                        }
                        j += run;
                        continue;
                    }
                    j += 1;
                }
                let end = closed.unwrap_or(bytes.len());
                out.push_str(&line[i..end]);
                i = end;
                continue;
            }
            if bytes[i] == b'$' {
                let dlen = if i + 1 < bytes.len() && bytes[i + 1] == b'$' {
                    2
                } else {
                    1
                };
                if let Some(rel) = line[i + dlen..].find(&line[i..i + dlen]) {
                    let end = i + dlen + rel + dlen;
                    out.push_str(&line[i..end]);
                    i = end;
                    continue;
                }
            }
            if bytes[i] == b']' && i + 1 < bytes.len() && bytes[i + 1] == b'(' {
                if let Some(rel) = line[i + 2..].find(')') {
                    let end = i + 2 + rel + 1;
                    out.push_str(&line[i..end]);
                    i = end;
                    continue;
                }
            }
            if bytes[i] == b'~' {
                let prev_tilde = i > 0 && bytes[i - 1] == b'~';
                let next_tilde = i + 1 < bytes.len() && bytes[i + 1] == b'~';
                if !prev_tilde && !next_tilde && i + 1 < bytes.len() {
                    // Find matching single closing `~` with no spaces inside.
                    let start = i + 1;
                    let mut j = start;
                    let mut found_end = None;
                    while j < bytes.len() {
                        let ch = line[j..].chars().next().unwrap();
                        if ch.is_whitespace() {
                            break;
                        }
                        if ch == '~' {
                            let after_tilde = j + 1 < bytes.len() && bytes[j + 1] == b'~';
                            if !after_tilde && j > start {
                                found_end = Some(j);
                            }
                            break;
                        }
                        j += ch.len_utf8();
                    }
                    if let Some(end_idx) = found_end {
                        out.push_str(SUB_OPEN_SENTINEL);
                        out.push_str(&line[start..end_idx]);
                        out.push_str(SUB_CLOSE_SENTINEL);
                        i = end_idx + 1;
                        continue;
                    }
                }
            }
            let ch = line[i..].chars().next().unwrap();
            out.push(ch);
            i += ch.len_utf8();
        }
    }

    out
}

/// Applies `==highlight==`, `++underline++`, protected `~subscript~`, and `:emoji:` to plain HTML text segments.
fn transform_inline_markers(text: &str, opts: &MarkdownRenderOptions) -> String {
    let mut current = text.to_string();
    if opts.mark {
        current = replace_delimited(&current, "==", "<mark>", "</mark>", false);
    }
    if opts.insert {
        current = replace_delimited(&current, "++", "<ins>", "</ins>", false);
    }
    if opts.sub && current.contains(SUB_OPEN_SENTINEL) {
        current = current
            .replace(SUB_OPEN_SENTINEL, "<sub>")
            .replace(SUB_CLOSE_SENTINEL, "</sub>");
    }
    if opts.emoji && current.contains(':') {
        current = replace_emoji_shortcodes(&current);
    }
    current
}

fn replace_emoji_shortcodes(input: &str) -> String {
    let bytes = input.as_bytes();
    let mut out = String::with_capacity(input.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b':' {
            let start = i + 1;
            let mut end = start;
            while end < bytes.len()
                && (bytes[end].is_ascii_alphanumeric()
                    || bytes[end] == b'_'
                    || bytes[end] == b'+'
                    || bytes[end] == b'-')
            {
                end += 1;
            }
            if end > start && end < bytes.len() && bytes[end] == b':' {
                if let Some(emoji) = lookup_emoji(&input[start..end]) {
                    out.push_str(emoji);
                    i = end + 1;
                    continue;
                }
            }
        }
        let ch = input[i..].chars().next().unwrap();
        out.push(ch);
        i += ch.len_utf8();
    }
    out
}

fn lookup_emoji(code: &str) -> Option<&'static str> {
    match code {
        "smile" | "grinning" => Some("😄"),
        "grin" => Some("😁"),
        "joy" => Some("😂"),
        "wink" => Some("😉"),
        "blush" => Some("😊"),
        "heart_eyes" => Some("😍"),
        "thinking" => Some("🤔"),
        "sunglasses" => Some("😎"),
        "cry" => Some("😢"),
        "sob" => Some("😭"),
        "angry" => Some("😠"),
        "thumbsup" | "+1" => Some("👍"),
        "thumbsdown" | "-1" => Some("👎"),
        "clap" => Some("👏"),
        "pray" => Some("🙏"),
        "ok_hand" => Some("👌"),
        "muscle" => Some("💪"),
        "fire" => Some("🔥"),
        "star" => Some("⭐"),
        "sparkles" => Some("✨"),
        "rocket" => Some("🚀"),
        "tada" => Some("🎉"),
        "heart" => Some("❤️"),
        "broken_heart" => Some("💔"),
        "warning" => Some("⚠️"),
        "bulb" => Some("💡"),
        "memo" | "note" => Some("📝"),
        "book" => Some("📖"),
        "bookmark" => Some("🔖"),
        "pushpin" => Some("📌"),
        "link" => Some("🔗"),
        "lock" => Some("🔒"),
        "key" => Some("🔑"),
        "white_check_mark" | "check" => Some("✅"),
        "x" | "cross_mark" => Some("❌"),
        "question" => Some("❓"),
        "exclamation" => Some("❗"),
        "bug" => Some("🐛"),
        "wrench" => Some("🔧"),
        "hammer" => Some("🔨"),
        "gear" => Some("⚙️"),
        "calendar" => Some("📅"),
        "clock" | "alarm_clock" => Some("⏰"),
        "hourglass" => Some("⏳"),
        "coffee" => Some("☕"),
        "sunny" => Some("☀️"),
        "cloud" => Some("☁️"),
        "zap" => Some("⚡"),
        "eyes" => Some("👀"),
        "100" => Some("💯"),
        _ => None,
    }
}

fn replace_delimited(
    input: &str,
    delim: &str,
    open_tag: &str,
    close_tag: &str,
    single_char_no_double: bool,
) -> String {
    let dlen = delim.len();
    if !input.contains(delim) {
        return input.to_string();
    }
    let bytes = input.as_bytes();
    let dbytes = delim.as_bytes();
    let mut out = String::with_capacity(input.len() + 16);
    let mut i = 0;

    while i < bytes.len() {
        if i + dlen <= bytes.len() && &bytes[i..i + dlen] == dbytes {
            // Skip repeated delimiter runs (e.g., `~~` or `===`).
            let prev_same = i > 0 && bytes[i - 1] == dbytes[0];
            let next_same = i + dlen < bytes.len() && bytes[i + dlen] == dbytes[0];
            if prev_same
                || (single_char_no_double && next_same)
                || (!single_char_no_double && next_same)
            {
                let ch = input[i..].chars().next().unwrap();
                out.push(ch);
                i += ch.len_utf8();
                continue;
            }

            let content_start = i + dlen;
            if content_start < bytes.len() {
                let first_ch = input[content_start..].chars().next().unwrap();
                if !first_ch.is_whitespace() && first_ch != '\n' {
                    // Search for closing delimiter on the same line.
                    let mut j = content_start;
                    let mut found_end = None;
                    while j + dlen <= bytes.len() {
                        if bytes[j] == b'\n' {
                            break;
                        }
                        if &bytes[j..j + dlen] == dbytes {
                            let after_same = j + dlen < bytes.len() && bytes[j + dlen] == dbytes[0];
                            let before_ch = input[content_start..j].chars().next_back();
                            if !after_same && before_ch.is_some_and(|c| !c.is_whitespace()) {
                                found_end = Some(j);
                                break;
                            }
                        }
                        let ch = input[j..].chars().next().unwrap();
                        j += ch.len_utf8();
                    }

                    if let Some(end_idx) = found_end {
                        let inner = &input[content_start..end_idx];
                        if !inner.is_empty() && (!single_char_no_double || !inner.contains(' ')) {
                            out.push_str(open_tag);
                            out.push_str(inner);
                            out.push_str(close_tag);
                            i = end_idx + dlen;
                            continue;
                        }
                    }
                }
            }
        }
        let ch = input[i..].chars().next().unwrap();
        out.push(ch);
        i += ch.len_utf8();
    }

    out
}

/// Injects heading IDs, transforms inline markers outside code/math, and expands `[toc]`.
fn apply_joplin_html_extensions(html: &str, opts: &MarkdownRenderOptions) -> String {
    // Pass 1: Walk tags and text nodes, transforming inline markers outside code/pre/math.
    let mut transformed = String::with_capacity(html.len() + 64);
    let mut skip_depth: usize = 0;
    let mut i = 0;
    let bytes = html.as_bytes();

    while i < bytes.len() {
        if bytes[i] == b'<' {
            if let Some(rel_end) = html[i..].find('>') {
                let tag_slice = &html[i..=i + rel_end];
                let inner = tag_slice[1..tag_slice.len() - 1].trim();
                let is_closing = inner.starts_with('/');
                let is_self_closing = inner.ends_with('/');
                let name = inner
                    .trim_start_matches('/')
                    .split(|c: char| c.is_whitespace() || c == '/')
                    .next()
                    .unwrap_or("")
                    .to_ascii_lowercase();

                let is_skipped_tag = name == "code"
                    || name == "pre"
                    || name == "script"
                    || name == "style"
                    || tag_slice.contains("data-math-style=");

                if is_skipped_tag && !is_self_closing {
                    if is_closing {
                        skip_depth = skip_depth.saturating_sub(1);
                    } else {
                        skip_depth += 1;
                    }
                } else if is_closing && (name == "span" || name == "div") && skip_depth > 0 {
                    // Closing a math span/div decrements skip_depth if we entered via data-math-style.
                    skip_depth = skip_depth.saturating_sub(1);
                }

                transformed.push_str(tag_slice);
                i += rel_end + 1;
                continue;
            }
        }

        let next_tag = html[i..]
            .find('<')
            .map(|off| i + off)
            .unwrap_or(bytes.len());
        let text = &html[i..next_tag];
        if skip_depth == 0 {
            transformed.push_str(&transform_inline_markers(text, opts));
        } else {
            transformed.push_str(text);
        }
        i = next_tag;
    }

    // Pass 1.5: Transform GitHub / Obsidian Callout blockquotes (`> [!NOTE]`, `> [!TIP]`,
    // `> [!IMPORTANT]`, `> [!WARNING]`, `> [!CAUTION]`) into styled callout containers.
    let transformed = transform_callout_blockquotes(&transformed);

    // Pass 2: Assign stable slug IDs to <h1>..<h6> headings and collect TOC entries.
    let mut with_ids = String::with_capacity(transformed.len() + 128);
    let mut headings: Vec<HeadingEntry> = Vec::new();
    let mut seen_slugs: HashMap<String, usize> = HashMap::new();
    let mut pos = 0;

    while pos < transformed.len() {
        let rest = &transformed[pos..];
        let Some(lt_off) = rest.find('<') else {
            with_ids.push_str(rest);
            break;
        };
        with_ids.push_str(&rest[..lt_off]);
        pos += lt_off;

        let tag_rest = &transformed[pos..];
        let bytes_r = tag_rest.as_bytes();
        if bytes_r.len() >= 4
            && bytes_r[0] == b'<'
            && (bytes_r[1] == b'h' || bytes_r[1] == b'H')
            && (b'1'..=b'6').contains(&bytes_r[2])
            && (bytes_r[3] == b'>' || bytes_r[3].is_ascii_whitespace())
        {
            let level = bytes_r[2] - b'0';
            if let Some(open_end) = tag_rest.find('>') {
                let open_tag = &tag_rest[..=open_end];
                let close_pat = format!("</h{level}>");
                if let Some(close_rel) = tag_rest[open_end + 1..].find(&close_pat) {
                    let inner_html = &tag_rest[open_end + 1..open_end + 1 + close_rel];
                    let plain = strip_html_tags(inner_html).trim().to_string();
                    let id = slugify_heading(&plain, &mut seen_slugs);
                    headings.push(HeadingEntry {
                        level,
                        id: id.clone(),
                        text: plain,
                    });
                    if open_tag.contains("id=") {
                        with_ids.push_str(open_tag);
                    } else {
                        with_ids.push_str(&open_tag[..open_tag.len() - 1]);
                        with_ids.push_str(" id=\"");
                        with_ids.push_str(&id);
                        with_ids.push_str("\">");
                    }
                    with_ids.push_str(inner_html);
                    with_ids.push_str(&close_pat);
                    pos += open_end + 1 + close_rel + close_pat.len();
                    continue;
                }
            }
        }

        // Not a heading tag; copy `<` and continue.
        with_ids.push('<');
        pos += 1;
    }

    // Pass 3: Replace `<p>[toc]</p>` / `<p>[[toc]]</p>` (case-insensitive) with generated TOC.
    if !opts.toc || !with_ids.to_ascii_lowercase().contains("toc]") {
        return with_ids;
    }

    let toc_html = build_toc_html(&headings);
    let mut final_out = String::with_capacity(with_ids.len() + toc_html.len());
    let mut cursor = 0;

    while cursor < with_ids.len() {
        let rest = &with_ids[cursor..];
        let Some(p_off) = rest.find("<p>") else {
            final_out.push_str(rest);
            break;
        };
        final_out.push_str(&rest[..p_off]);
        cursor += p_off;

        let p_rest = &with_ids[cursor..];
        if let Some(end_p) = p_rest.find("</p>") {
            let inner = p_rest[3..end_p].trim();
            if inner.eq_ignore_ascii_case("[toc]") || inner.eq_ignore_ascii_case("[[toc]]") {
                final_out.push_str(&toc_html);
                cursor += end_p + 4;
                continue;
            }
        }

        final_out.push_str("<p>");
        cursor += 3;
    }

    final_out
}

fn transform_callout_blockquotes(html: &str) -> String {
    if !html.contains("<blockquote>") || !html.contains("[!") {
        return html.to_string();
    }
    let mut out = String::with_capacity(html.len() + 128);
    let mut cursor = 0usize;

    while cursor < html.len() {
        let rest = &html[cursor..];
        let Some(bq_off) = rest.find("<blockquote>") else {
            out.push_str(rest);
            break;
        };
        out.push_str(&rest[..bq_off]);
        let bq_start = cursor + bq_off;
        let after_bq = bq_start + "<blockquote>".len();

        let trimmed = html[after_bq..].trim_start();
        let ws_len = html[after_bq..].len() - trimmed.len();
        if let Some(after_p) = trimmed.strip_prefix("<p>[!") {
            if let Some(close_br) = after_p.find(']') {
                let kind_raw = after_p[..close_br].trim();
                let kind_lower = kind_raw.to_ascii_lowercase();
                let meta: Option<(&str, &str)> = match kind_lower.as_str() {
                    "note" | "info" => Some(("note", "ℹ️ Note")),
                    "tip" | "hint" => Some(("tip", "💡 Tip")),
                    "important" => Some(("important", "📌 Important")),
                    "warning" | "warn" => Some(("warning", "⚠️ Warning")),
                    "caution" | "danger" => Some(("caution", "🔥 Caution")),
                    _ => None,
                };
                if let Some((canonical, default_label)) = meta {
                    let after_marker = &after_p[close_br + 1..];
                    // Determine end of the callout title line (`\n`, `<br>`, `<br />`, or `</p>`)
                    let line_end = after_marker.find("</p>").unwrap_or(after_marker.len());
                    let first_para = &after_marker[..line_end];

                    let (title_extra, remainder_html) = if let Some(br_pos) = first_para.find("<br")
                    {
                        let gt_off = first_para[br_pos..]
                            .find('>')
                            .map(|g| br_pos + g + 1)
                            .unwrap_or(first_para.len());
                        (&first_para[..br_pos], &first_para[gt_off..])
                    } else if let Some(nl_pos) = first_para.find('\n') {
                        (&first_para[..nl_pos], &first_para[nl_pos + 1..])
                    } else {
                        (first_para, "")
                    };

                    let custom_title = title_extra.trim();
                    let display_title = if custom_title.is_empty() {
                        default_label.to_string()
                    } else {
                        let icon = default_label.split_whitespace().next().unwrap_or("ℹ️");
                        format!("{icon} {custom_title}")
                    };

                    out.push_str(&format!(
                        "<blockquote class=\"callout callout-{canonical}\" data-callout=\"{canonical}\">"
                    ));
                    out.push_str("<p class=\"callout-title\">");
                    out.push_str(&display_title);
                    out.push_str("</p>");
                    if !remainder_html.trim().is_empty() {
                        out.push_str("<p>");
                        out.push_str(remainder_html.trim_start());
                        out.push_str("</p>");
                    }
                    // Advance past `<p>[!TYPE]...` + `</p>`
                    let advance_from_after_bq = ws_len
                        + "<p>[!".len()
                        + close_br
                        + 1
                        + line_end
                        + if after_marker[line_end..].starts_with("</p>") {
                            4
                        } else {
                            0
                        };
                    cursor = after_bq + advance_from_after_bq;
                    continue;
                }
            }
        }

        out.push_str("<blockquote>");
        cursor = after_bq;
    }

    out
}

fn build_toc_html(headings: &[HeadingEntry]) -> String {
    if headings.is_empty() {
        return "<nav class=\"table-of-contents\" aria-label=\"Table of Contents\"><p class=\"toc-empty\">[TOC]</p></nav>".to_string();
    }
    let min_level = headings.iter().map(|h| h.level).min().unwrap_or(1);
    let mut out =
        String::from("<nav class=\"table-of-contents\" aria-label=\"Table of Contents\"><ul>");
    for h in headings {
        let indent = h.level.saturating_sub(min_level);
        out.push_str("<li class=\"toc-item toc-level-");
        out.push_str(&indent.to_string());
        out.push_str("\"><a href=\"#");
        out.push_str(&h.id);
        out.push_str("\">");
        out.push_str(&escape_html_text(&h.text));
        out.push_str("</a></li>");
    }
    out.push_str("</ul></nav>");
    out
}

fn sanitize_html(html: &str) -> String {
    let mut builder = ammonia::Builder::default();

    // Allow GFM tasklist checkboxes, footnote/math spans, Joplin extensions, and TOC nav.
    let extra_tags: HashSet<&str> = [
        "input", "section", "span", "div", "mark", "ins", "u", "sub", "sup", "nav", "dl", "dt",
        "dd",
    ]
    .into_iter()
    .collect();
    builder.add_tags(extra_tags);

    // Allow safe URL schemes including `jot` for internal note/resource links.
    let schemes: HashSet<&str> = ["http", "https", "mailto", "jot"].into_iter().collect();
    builder.url_schemes(schemes);

    // Allow classes/IDs on code/pre/span/section/a/headings/nav for syntax highlighting, mermaid, KaTeX, and TOC.
    let mut tag_attrs: HashMap<&str, HashSet<&str>> = HashMap::new();
    tag_attrs.insert(
        "input",
        ["type", "checked", "disabled"].into_iter().collect(),
    );
    tag_attrs.insert("code", ["class", "data-math-style"].into_iter().collect());
    tag_attrs.insert("pre", ["class", "lang", "data-lang"].into_iter().collect());
    tag_attrs.insert(
        "blockquote",
        ["class", "data-callout"].into_iter().collect(),
    );
    tag_attrs.insert("span", ["class", "data-math-style"].into_iter().collect());
    tag_attrs.insert("div", ["class"].into_iter().collect());
    tag_attrs.insert("p", ["class"].into_iter().collect());
    tag_attrs.insert("nav", ["class", "aria-label"].into_iter().collect());
    tag_attrs.insert("section", ["class", "data-footnotes"].into_iter().collect());
    tag_attrs.insert(
        "a",
        [
            "href",
            "title",
            "id",
            "data-footnote-ref",
            "data-footnote-backref",
        ]
        .into_iter()
        .collect(),
    );
    tag_attrs.insert("li", ["id", "class"].into_iter().collect());
    tag_attrs.insert("sup", ["class"].into_iter().collect());
    tag_attrs.insert("img", ["width", "height"].into_iter().collect());
    for h in ["h1", "h2", "h3", "h4", "h5", "h6"] {
        tag_attrs.insert(h, ["id"].into_iter().collect());
    }

    for (tag, attrs) in tag_attrs {
        builder.add_tag_attributes(tag, attrs);
    }

    builder.clean(html).to_string()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn renders_gfm_table_and_tasklist() {
        let md = "# 标题\n\n- [x] 已完成\n- [ ] 待办\n\n| 列1 | 列2 |\n|---|---|\n| A | B |\n";
        let rendered = render_markdown(md);
        assert!(rendered.html.contains("<h1 id=\"heading-标题\">标题</h1>"));
        assert!(rendered.html.contains("<table>"));
        assert!(rendered.html.contains("type=\"checkbox\""));
        assert!(!rendered.has_math);
        assert!(!rendered.has_mermaid);
    }

    #[test]
    fn detects_math_and_mermaid_for_lazy_loading() {
        let md = "公式：$E = mc^2$\n\n```mermaid\ngraph TD\n  A-->B\n```\n";
        let rendered = render_markdown(md);
        assert!(rendered.has_math);
        assert!(rendered.has_mermaid);
        assert!(rendered.html.contains("language-mermaid"));
    }

    #[test]
    fn rewrites_joplin_resource_links_and_blocks_xss() {
        let md = "![图](:/0123456789abcdef0123456789abcdef)\n\n<script>alert(1)</script>";
        let rendered = render_markdown(md);
        assert!(rendered
            .html
            .contains("src=\"jot://0123456789abcdef0123456789abcdef\""));
        assert!(!rendered.html.contains("<script>"));
    }

    #[test]
    fn renders_highlight_underline_sub_sup_and_toc() {
        let md = "[toc]\n\n# 概览\n\n这是 ==重点高亮==、++下划线++、~~删除线~~、H~2~O 和 x^2^，代码 `==原样==` 不变。\n\n## 子章节\n";
        let rendered = render_markdown(md);
        assert!(rendered.html.contains("<mark>重点高亮</mark>"));
        assert!(rendered.html.contains("<ins>下划线</ins>"));
        assert!(rendered.html.contains("<del>删除线</del>"));
        assert!(rendered.html.contains("H<sub>2</sub>O"));
        assert!(rendered.html.contains("x<sup>2</sup>"));
        assert!(rendered.html.contains("<code>==原样==</code>"));
        assert!(rendered.html.contains("class=\"table-of-contents\""));
        assert!(rendered.html.contains("href=\"#heading-概览\""));
        assert!(rendered.html.contains("href=\"#heading-子章节\""));
    }

    #[test]
    fn preserves_br_nbsp_and_hr_in_markdown_and_tables() {
        let md = "**summary**\n\n&nbsp;\n\n* * *\n\n| 名称 | 说明 |\n| --- | --- |\n| 模块A | 示例**一**<br><br>示例**二**　全角备注 |\n";
        let rendered = render_markdown(md);
        assert!(
            rendered.html.contains("<hr>"),
            "hr missing: {}",
            rendered.html
        );
        assert!(
            rendered.html.contains("<br><br>") || rendered.html.contains("<br /><br />"),
            "<br><br> inside table should be preserved: {}",
            rendered.html
        );
        assert!(
            rendered.html.contains('\u{00a0}') || rendered.html.contains("&nbsp;"),
            "nbsp should be preserved: {}",
            rendered.html
        );
        assert!(
            rendered.html.contains('\u{3000}'),
            "full-width space should be preserved: {}",
            rendered.html
        );
    }

    #[test]
    fn honors_markdown_render_option_toggles() {
        let opts = MarkdownRenderOptions {
            softbreaks: true,
            typographer: true,
            emoji: true,
            mark: false,
            toc: false,
            katex: false,
            ..Default::default()
        };

        let md = "[toc]\n\n第一行\n第二行 -- :rocket: ==不渲染== $x^2$\n";
        let rendered = render_markdown_with_options(md, &opts);
        assert!(rendered.html.contains("<br"));
        assert!(rendered.html.contains("🚀"));
        assert!(!rendered.html.contains("<mark>"));
        assert!(!rendered.html.contains("table-of-contents"));
        assert!(!rendered.has_math);
    }
}
