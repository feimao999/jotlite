//! Lightweight pure-Rust HTML / Evernote ENML -> Markdown converter.

/// Extracts the text inside `<title>...</title>` if present.
pub fn extract_html_title(html: &str) -> Option<String> {
    let lower = html.to_ascii_lowercase();
    let start = lower.find("<title")?;
    let after_open = html[start..].find('>')? + start + 1;
    let end = lower[after_open..].find("</title>")? + after_open;
    let title = decode_html_entities(&strip_tags(&html[after_open..end]))
        .trim()
        .to_string();
    if title.is_empty() {
        None
    } else {
        Some(title)
    }
}

/// Converts HTML or Evernote ENML markup into clean Joplin-compatible Markdown.
pub fn html_to_markdown(html: &str) -> String {
    // Prefer <body>...</body> if full HTML document is supplied.
    let slice = extract_body_slice(html).unwrap_or(html);

    let mut out = String::with_capacity(slice.len());
    let mut skip_tag: Option<String> = None;
    let mut in_pre = false;
    let mut in_code = false;
    let mut list_stack: Vec<ListKind> = Vec::new();
    let mut link_href_stack: Vec<String> = Vec::new();
    let mut in_table_row = false;
    let mut table_row_cells: Vec<String> = Vec::new();
    let mut table_header_emitted = false;
    let mut in_table_cell = false;
    let mut current_cell = String::new();
    let mut blockquote_depth: usize = 0;

    let bytes = slice.as_bytes();
    let mut i = 0;

    while i < bytes.len() {
        if bytes[i] == b'<' {
            // HTML comments <!-- ... -->
            if slice[i..].starts_with("<!--") {
                if let Some(end) = slice[i + 4..].find("-->") {
                    i = i + 4 + end + 3;
                    continue;
                }
            }
            if let Some(rel_end) = slice[i..].find('>') {
                let raw_tag = &slice[i + 1..i + rel_end];
                i += rel_end + 1;

                let trimmed = raw_tag.trim();
                if trimmed.starts_with('!') || trimmed.starts_with('?') {
                    continue;
                }
                let is_closing = trimmed.starts_with('/');
                let is_self_closing = trimmed.ends_with('/');
                let body_tag = trimmed.trim_start_matches('/').trim_end_matches('/').trim();
                let tag_name = body_tag
                    .split(|c: char| c.is_whitespace() || c == '/')
                    .next()
                    .unwrap_or("")
                    .to_ascii_lowercase();

                if let Some(ref skipping) = skip_tag {
                    if is_closing && &tag_name == skipping {
                        skip_tag = None;
                    }
                    continue;
                }

                if !is_closing
                    && !is_self_closing
                    && matches!(tag_name.as_str(), "script" | "style" | "head" | "noscript")
                {
                    skip_tag = Some(tag_name);
                    continue;
                }

                let dst = if in_table_cell {
                    &mut current_cell
                } else {
                    &mut out
                };

                match tag_name.as_str() {
                    "h1" | "h2" | "h3" | "h4" | "h5" | "h6" => {
                        let level = (tag_name.as_bytes()[1] - b'0') as usize;
                        if !is_closing {
                            ensure_blank_line(dst);
                            for _ in 0..level {
                                dst.push('#');
                            }
                            dst.push(' ');
                        } else {
                            ensure_newline(dst);
                            dst.push('\n');
                        }
                    }
                    "p" | "div" => {
                        if !is_closing {
                            if !dst.is_empty() && !dst.ends_with('\n') {
                                dst.push('\n');
                            }
                            if tag_name == "p" && !dst.is_empty() && !dst.ends_with("\n\n") {
                                dst.push('\n');
                            }
                            if blockquote_depth > 0 && dst.ends_with('\n') {
                                push_blockquote_prefix(dst, blockquote_depth);
                            }
                        } else if !dst.ends_with('\n') {
                            dst.push('\n');
                        }
                    }
                    "br" => {
                        if in_table_cell {
                            dst.push(' ');
                        } else {
                            dst.push_str("  \n");
                            if blockquote_depth > 0 {
                                push_blockquote_prefix(dst, blockquote_depth);
                            }
                        }
                    }
                    "hr" => {
                        ensure_blank_line(dst);
                        dst.push_str("---\n\n");
                    }
                    "strong" | "b" => dst.push_str("**"),
                    "em" | "i" => dst.push('*'),
                    "del" | "s" | "strike" => dst.push_str("~~"),
                    "u" | "ins" => dst.push_str("++"),
                    "mark" => dst.push_str("=="),
                    "sub" => dst.push('~'),
                    "sup" => dst.push('^'),
                    "pre" => {
                        if !is_closing {
                            in_pre = true;
                            ensure_blank_line(dst);
                            dst.push_str("```\n");
                        } else {
                            if !dst.ends_with('\n') {
                                dst.push('\n');
                            }
                            dst.push_str("```\n\n");
                            in_pre = false;
                        }
                    }
                    "code" => {
                        if !in_pre {
                            in_code = !is_closing;
                            dst.push('`');
                        }
                    }
                    "blockquote" => {
                        if !is_closing {
                            blockquote_depth += 1;
                            ensure_blank_line(dst);
                            push_blockquote_prefix(dst, blockquote_depth);
                        } else {
                            blockquote_depth = blockquote_depth.saturating_sub(1);
                            ensure_newline(dst);
                            dst.push('\n');
                        }
                    }
                    "ul" => {
                        if !is_closing {
                            if list_stack.is_empty() {
                                ensure_blank_line(dst);
                            } else {
                                ensure_newline(dst);
                            }
                            list_stack.push(ListKind::Unordered);
                        } else {
                            list_stack.pop();
                            if list_stack.is_empty() {
                                ensure_newline(dst);
                                dst.push('\n');
                            }
                        }
                    }
                    "ol" => {
                        if !is_closing {
                            if list_stack.is_empty() {
                                ensure_blank_line(dst);
                            } else {
                                ensure_newline(dst);
                            }
                            list_stack.push(ListKind::Ordered(1));
                        } else {
                            list_stack.pop();
                            if list_stack.is_empty() {
                                ensure_newline(dst);
                                dst.push('\n');
                            }
                        }
                    }
                    "li" => {
                        if !is_closing {
                            ensure_newline(dst);
                            let indent = list_stack.len().saturating_sub(1);
                            for _ in 0..indent {
                                dst.push_str("  ");
                            }
                            match list_stack.last_mut() {
                                Some(ListKind::Ordered(n)) => {
                                    dst.push_str(&format!("{n}. "));
                                    *n += 1;
                                }
                                _ => dst.push_str("- "),
                            }
                        } else {
                            ensure_newline(dst);
                        }
                    }
                    "en-todo" => {
                        let checked = parse_attr(body_tag, "checked")
                            .map(|v| v.eq_ignore_ascii_case("true"))
                            .unwrap_or(false);
                        if !dst.ends_with("- ") {
                            ensure_newline(dst);
                            dst.push_str("- ");
                        }
                        dst.push_str(if checked { "[x] " } else { "[ ] " });
                    }
                    "input" => {
                        let input_type = parse_attr(body_tag, "type").unwrap_or_default();
                        if input_type.eq_ignore_ascii_case("checkbox") {
                            let checked = body_tag.to_ascii_lowercase().contains("checked");
                            dst.push_str(if checked { "[x] " } else { "[ ] " });
                        }
                    }
                    "a" => {
                        if !is_closing {
                            let href = parse_attr(body_tag, "href").unwrap_or_default();
                            link_href_stack.push(href);
                            dst.push('[');
                        } else {
                            let href = link_href_stack.pop().unwrap_or_default();
                            dst.push_str("](");
                            dst.push_str(&href);
                            dst.push(')');
                        }
                    }
                    "img" => {
                        let src = parse_attr(body_tag, "src").unwrap_or_default();
                        let alt = parse_attr(body_tag, "alt").unwrap_or_default();
                        if !src.is_empty() {
                            dst.push_str(&format!("![{alt}]({src})"));
                        }
                    }
                    "table" => {
                        if !is_closing {
                            ensure_blank_line(dst);
                            table_header_emitted = false;
                        } else {
                            ensure_newline(dst);
                            dst.push('\n');
                            table_header_emitted = false;
                        }
                    }
                    "tr" => {
                        if !is_closing {
                            in_table_row = true;
                            table_row_cells.clear();
                        } else if in_table_row {
                            in_table_row = false;
                            if !table_row_cells.is_empty() {
                                out.push('|');
                                for cell in &table_row_cells {
                                    out.push(' ');
                                    out.push_str(cell.trim());
                                    out.push_str(" |");
                                }
                                out.push('\n');
                                if !table_header_emitted {
                                    out.push('|');
                                    for _ in &table_row_cells {
                                        out.push_str(" --- |");
                                    }
                                    out.push('\n');
                                    table_header_emitted = true;
                                }
                            }
                            table_row_cells.clear();
                        }
                    }
                    "th" | "td" => {
                        if !is_closing {
                            in_table_cell = true;
                            current_cell.clear();
                        } else if in_table_cell {
                            in_table_cell = false;
                            let cleaned = current_cell
                                .replace('\n', " ")
                                .replace('|', "\\|")
                                .trim()
                                .to_string();
                            table_row_cells.push(cleaned);
                            current_cell.clear();
                        }
                    }
                    _ => {}
                }
                continue;
            }
        }

        if skip_tag.is_some() {
            let next = slice[i..].find('<').map(|o| i + o).unwrap_or(bytes.len());
            i = next;
            continue;
        }

        let next_lt = slice[i..].find('<').map(|o| i + o).unwrap_or(bytes.len());
        let text = decode_html_entities(&slice[i..next_lt]);
        i = next_lt;

        let dst = if in_table_cell {
            &mut current_cell
        } else {
            &mut out
        };

        if in_pre || in_code {
            dst.push_str(&text);
        } else {
            let collapsed = collapse_html_whitespace(&text);
            if !collapsed.is_empty() {
                if collapsed == " " && (dst.is_empty() || dst.ends_with(['\n', ' '])) {
                    continue;
                }
                dst.push_str(&collapsed);
            }
        }
    }

    collapse_excess_blank_lines(out.trim())
}

enum ListKind {
    Unordered,
    Ordered(usize),
}

fn extract_body_slice(html: &str) -> Option<&str> {
    let lower = html.to_ascii_lowercase();
    for tag in ["<en-note", "<body"] {
        if let Some(pos) = lower.find(tag) {
            if let Some(gt) = html[pos..].find('>') {
                let start = pos + gt + 1;
                let close = if tag == "<en-note" {
                    "</en-note>"
                } else {
                    "</body>"
                };
                if let Some(end_rel) = lower[start..].rfind(close) {
                    return Some(&html[start..start + end_rel]);
                }
                return Some(&html[start..]);
            }
        }
    }
    None
}

fn ensure_newline(s: &mut String) {
    if !s.is_empty() && !s.ends_with('\n') {
        s.push('\n');
    }
}

fn ensure_blank_line(s: &mut String) {
    if s.is_empty() {
        return;
    }
    if !s.ends_with('\n') {
        s.push_str("\n\n");
    } else if !s.ends_with("\n\n") {
        s.push('\n');
    }
}

fn push_blockquote_prefix(s: &mut String, depth: usize) {
    for _ in 0..depth {
        s.push_str("> ");
    }
}

pub(crate) fn parse_attr(tag_body: &str, name: &str) -> Option<String> {
    let lower = tag_body.to_ascii_lowercase();
    let pat = format!("{name}=");
    let mut search_from = 0;
    while let Some(rel) = lower[search_from..].find(&pat) {
        let idx = search_from + rel;
        let boundary_ok = idx == 0
            || tag_body.as_bytes()[idx - 1].is_ascii_whitespace()
            || tag_body.as_bytes()[idx - 1] == b'/';
        if !boundary_ok {
            search_from = idx + pat.len();
            continue;
        }
        let val_start = idx + pat.len();
        let rest = tag_body[val_start..].trim_start();
        if let Some(first) = rest.chars().next() {
            if first == '"' || first == '\'' {
                let inner = &rest[1..];
                if let Some(end) = inner.find(first) {
                    return Some(decode_html_entities(&inner[..end]));
                }
            } else {
                let end = rest
                    .find(|c: char| c.is_whitespace() || c == '>' || c == '/')
                    .unwrap_or(rest.len());
                return Some(decode_html_entities(&rest[..end]));
            }
        }
        return None;
    }
    None
}

fn collapse_html_whitespace(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    let mut prev_ws = false;
    for ch in text.chars() {
        if ch.is_whitespace() {
            if !prev_ws {
                out.push(' ');
                prev_ws = true;
            }
        } else {
            out.push(ch);
            prev_ws = false;
        }
    }
    out
}

fn collapse_excess_blank_lines(input: &str) -> String {
    let mut out = String::with_capacity(input.len());
    let mut blank_run = 0usize;
    for (idx, line) in input.lines().enumerate() {
        let trimmed_end = line.trim_end();
        if trimmed_end.is_empty() {
            blank_run += 1;
            if blank_run <= 1 && idx > 0 {
                out.push('\n');
            }
        } else {
            if idx > 0 {
                out.push('\n');
            }
            blank_run = 0;
            out.push_str(trimmed_end);
        }
    }
    out
}

fn strip_tags(input: &str) -> String {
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

pub(crate) fn decode_html_entities(input: &str) -> String {
    if !input.contains('&') {
        return input.to_string();
    }
    let mut out = String::with_capacity(input.len());
    let bytes = input.as_bytes();
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'&' {
            if let Some(rel_semi) = input[i..].find(';') {
                if rel_semi > 1 && rel_semi <= 12 {
                    let entity = &input[i + 1..i + rel_semi];
                    if let Some(decoded) = decode_entity(entity) {
                        out.push_str(&decoded);
                        i += rel_semi + 1;
                        continue;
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

fn decode_entity(entity: &str) -> Option<String> {
    match entity {
        "amp" => Some("&".to_string()),
        "lt" => Some("<".to_string()),
        "gt" => Some(">".to_string()),
        "quot" => Some("\"".to_string()),
        "apos" | "#39" => Some("'".to_string()),
        "nbsp" => Some(" ".to_string()),
        "mdash" => Some("—".to_string()),
        "ndash" => Some("–".to_string()),
        "hellip" => Some("…".to_string()),
        "copy" => Some("©".to_string()),
        _ if entity.starts_with("#x") || entity.starts_with("#X") => {
            u32::from_str_radix(&entity[2..], 16)
                .ok()
                .and_then(char::from_u32)
                .map(|c| c.to_string())
        }
        _ if entity.starts_with('#') => entity[1..]
            .parse::<u32>()
            .ok()
            .and_then(char::from_u32)
            .map(|c| c.to_string()),
        _ => None,
    }
}
