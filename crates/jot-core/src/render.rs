//! Rust-side Markdown rendering via `comrak` (GFM) + `ammonia` HTML sanitization.
//!
//! Also detects whether math (`$`/`$$`) or Mermaid diagrams appear in the note
//! so the frontend only lazy-loads KaTeX / Mermaid when actually needed.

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

/// Renders Markdown to sanitized HTML and reports whether KaTeX or Mermaid is needed.
pub fn render_markdown(markdown: &str) -> RenderedMarkdown {
    let mut options = Options::default();
    options.extension.strikethrough = true;
    options.extension.tagfilter = true;
    options.extension.table = true;
    options.extension.autolink = true;
    options.extension.tasklist = true;
    options.extension.superscript = true;
    options.extension.footnotes = true;
    options.extension.math_dollars = true;
    options.extension.math_code = true;
    options.render.unsafe_ = false;

    // Rewrite Joplin-style internal links `:/<32-hex>` to `jot://<32-hex>` prior to HTML parsing
    // so both `comrak` and `ammonia` handle them safely as valid URLs.
    let rewritten = rewrite_joplin_links(markdown);
    let raw_html = markdown_to_html(&rewritten, &options);

    let has_math = raw_html.contains("data-math-style=");
    let has_mermaid = raw_html.contains("language-mermaid");

    let sanitized = sanitize_html(&raw_html);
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

fn sanitize_html(html: &str) -> String {
    let mut builder = ammonia::Builder::default();

    // Allow GFM tasklist checkboxes and footnote/math spans.
    let extra_tags: HashSet<&str> = ["input", "section", "span", "div"].into_iter().collect();
    builder.add_tags(extra_tags);

    // Allow safe URL schemes including `jot` for internal note/resource links.
    let schemes: HashSet<&str> = ["http", "https", "mailto", "jot"].into_iter().collect();
    builder.url_schemes(schemes);

    // Allow classes on code/pre/span/section/a for syntax highlighting, mermaid, and KaTeX.
    let mut tag_attrs: HashMap<&str, HashSet<&str>> = HashMap::new();
    tag_attrs.insert(
        "input",
        ["type", "checked", "disabled"].into_iter().collect(),
    );
    tag_attrs.insert("code", ["class", "data-math-style"].into_iter().collect());
    tag_attrs.insert("pre", ["class", "lang"].into_iter().collect());
    tag_attrs.insert("span", ["class", "data-math-style"].into_iter().collect());
    tag_attrs.insert("div", ["class"].into_iter().collect());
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
    tag_attrs.insert("li", ["id"].into_iter().collect());
    tag_attrs.insert("sup", ["class"].into_iter().collect());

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
        assert!(rendered.html.contains("<h1>标题</h1>"));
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
}
