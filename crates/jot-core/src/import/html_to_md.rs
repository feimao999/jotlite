//! Lightweight pure-Rust HTML / Qt RichText / Evernote ENML -> Markdown converter.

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

/// Converts HTML, Qt `QTextDocument::toHtml()`, or Evernote ENML markup into clean
/// Joplin-compatible Markdown (normalizing `jot://` URIs back to canonical `:/<id>`).
pub fn html_to_markdown(html: &str) -> String {
    // Prefer <body>...</body> or <en-note>...</en-note> if full HTML document is supplied.
    let slice = extract_body_slice(html).unwrap_or(html);

    let mut out = String::with_capacity(slice.len());
    let mut skip_tag: Option<(String, usize)> = None;
    let mut in_pre = false;
    let mut pre_fence_header_pending = false;
    let mut in_code = false;
    let mut in_heading = false;
    let mut in_qt_empty_p = false;
    let mut list_stack: Vec<ListKind> = Vec::new();
    let mut link_href_stack: Vec<Option<String>> = Vec::new();
    let mut span_stack: Vec<SpanFrame> = Vec::new();
    let mut in_table_row = false;
    let mut table_row_cells: Vec<String> = Vec::new();
    let mut table_header_emitted = false;
    let mut in_table_cell = false;
    let mut in_table_header = false;
    let mut cell_p_count: usize = 0;
    let mut current_cell = String::new();
    let mut blockquote_depth: usize = 0;
    let mut active_callout_kind: Option<String> = None;
    let mut in_callout_title = false;
    let mut just_closed_callout_title = false;
    let mut callout_title_buf = String::new();
    let mut in_footnotes_section = false;
    let mut in_footnote_ref = false;
    let mut in_footnote_backref = false;
    let mut footnote_id_active: Option<String> = None;
    let mut p_content_start: Option<usize> = None;

    // Track active inline formatting depths across both semantic tags (`strong`, `mark`, ...)
    // and Qt `<span style="...">` wrappers so markers NEVER double-emit (`****`, `====`).
    let mut fmt_state = ActiveInlineFormats::default();
    let mut tag_emitted_bold: Vec<bool> = Vec::new();
    let mut tag_emitted_italic: Vec<bool> = Vec::new();
    let mut tag_emitted_strike: Vec<bool> = Vec::new();
    let mut tag_emitted_underline: Vec<bool> = Vec::new();
    let mut tag_emitted_highlight: Vec<bool> = Vec::new();
    let mut tag_emitted_sub: Vec<bool> = Vec::new();
    let mut tag_emitted_sup: Vec<bool> = Vec::new();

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

                if let Some((ref skipping, ref mut depth)) = skip_tag {
                    if &tag_name == skipping {
                        if is_closing {
                            *depth = depth.saturating_sub(1);
                            if *depth == 0 {
                                skip_tag = None;
                            }
                        } else if !is_self_closing {
                            *depth += 1;
                        }
                    }
                    continue;
                }

                if !is_closing
                    && !is_self_closing
                    && matches!(
                        tag_name.as_str(),
                        "script"
                            | "style"
                            | "head"
                            | "noscript"
                            | "nav"
                            | "footer"
                            | "aside"
                            | "svg"
                            | "button"
                            | "form"
                    )
                {
                    skip_tag = Some((tag_name, 1));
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
                            in_heading = true;
                            ensure_blank_line(dst);
                            for _ in 0..level {
                                dst.push('#');
                            }
                            dst.push(' ');
                        } else {
                            in_heading = false;
                            ensure_newline(dst);
                            dst.push('\n');
                        }
                    }
                    "section" => {
                        if !is_closing {
                            let is_fn = body_tag.to_ascii_lowercase().contains("data-footnotes")
                                || parse_attr(body_tag, "class").is_some_and(|c| {
                                    c.split_whitespace().any(|t| t == "footnotes")
                                });
                            if is_fn {
                                in_footnotes_section = true;
                                ensure_blank_line(dst);
                            }
                        } else if in_footnotes_section {
                            in_footnotes_section = false;
                            ensure_newline(dst);
                            dst.push('\n');
                        }
                    }
                    "p" | "div" => {
                        if !is_closing {
                            if tag_name == "p"
                                && active_callout_kind.is_some()
                                && parse_attr(body_tag, "class").is_some_and(|c| {
                                    c.split_whitespace().any(|t| t == "callout-title")
                                })
                            {
                                in_callout_title = true;
                                callout_title_buf.clear();
                                continue;
                            }
                            let is_qt_empty = parse_attr(body_tag, "style")
                                .map(|s| {
                                    s.to_ascii_lowercase().contains("-qt-paragraph-type:empty")
                                })
                                .unwrap_or(false);
                            if in_table_cell {
                                if is_qt_empty {
                                    in_qt_empty_p = true;
                                    if cell_p_count > 0 {
                                        dst.push_str("<br>");
                                    }
                                    cell_p_count += 1;
                                    continue;
                                }
                                if cell_p_count > 0 && !dst.ends_with("<br>") {
                                    dst.push_str("<br>");
                                }
                                cell_p_count += 1;
                                continue;
                            }
                            if is_qt_empty {
                                in_qt_empty_p = true;
                                if !dst.is_empty() && !dst.ends_with("\n\n") {
                                    ensure_newline(dst);
                                }
                                continue;
                            }
                            if in_footnotes_section && footnote_id_active.is_some() {
                                continue;
                            }
                            if !list_stack.is_empty() {
                                // Inside a list item: avoid splitting nested lists with blank lines.
                                if !dst.ends_with("- ")
                                    && !dst.ends_with(". ")
                                    && !dst.ends_with("[ ] ")
                                    && !dst.ends_with("[x] ")
                                    && !dst.ends_with('\n')
                                {
                                    dst.push('\n');
                                }
                                continue;
                            }
                            // Detect Qt blockquote simulated via paragraph margin-left when not inside <blockquote>
                            if !dst.is_empty() && !dst.ends_with('\n') {
                                dst.push('\n');
                            }
                            if just_closed_callout_title {
                                just_closed_callout_title = false;
                            } else if tag_name == "p"
                                && list_stack.is_empty()
                                && !dst.is_empty()
                                && !dst.ends_with("\n\n")
                            {
                                dst.push('\n');
                            }
                            if blockquote_depth > 0 && dst.ends_with('\n') {
                                push_blockquote_prefix(dst, blockquote_depth);
                            }
                            if tag_name == "p" && list_stack.is_empty() && blockquote_depth == 0 {
                                p_content_start = Some(dst.len());
                            }
                        } else {
                            if in_callout_title {
                                in_callout_title = false;
                                if let Some(kind) = active_callout_kind.take() {
                                    let marker = kind.to_ascii_uppercase();
                                    let raw_title = callout_title_buf.trim();
                                    let stripped = strip_callout_icon_prefix(raw_title);
                                    let is_default = stripped.eq_ignore_ascii_case(&kind);
                                    if is_default || stripped.is_empty() {
                                        dst.push_str(&format!("[!{marker}]\n"));
                                    } else {
                                        dst.push_str(&format!("[!{marker}] {stripped}\n"));
                                    }
                                    just_closed_callout_title = true;
                                }
                                callout_title_buf.clear();
                                continue;
                            }
                            if in_qt_empty_p {
                                in_qt_empty_p = false;
                                continue;
                            }
                            if in_table_cell {
                                continue;
                            }
                            if tag_name == "p" {
                                if let Some(start) = p_content_start.take() {
                                    if start <= dst.len() {
                                        let para = &dst[start..];
                                        if !para.is_empty()
                                            && para.chars().any(|c| c == '\u{00a0}')
                                            && para.chars().all(|c| c == '\u{00a0}' || c == ' ')
                                        {
                                            dst.truncate(start);
                                            dst.push_str("&nbsp;");
                                        }
                                    }
                                }
                            }
                            if !dst.ends_with('\n') {
                                dst.push('\n');
                            }
                        }
                    }
                    "br" => {
                        if in_qt_empty_p {
                            continue;
                        }
                        if in_table_cell {
                            dst.push_str("<br>");
                        } else if in_pre {
                            dst.push('\n');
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
                    "strong" | "b" => {
                        if !is_closing {
                            let emit = fmt_state.bold == 0 && !in_heading && !in_table_header;
                            if emit {
                                dst.push_str("**");
                            }
                            fmt_state.bold += 1;
                            tag_emitted_bold.push(emit);
                        } else {
                            fmt_state.bold = fmt_state.bold.saturating_sub(1);
                            if tag_emitted_bold.pop().unwrap_or(false) {
                                dst.push_str("**");
                            }
                        }
                    }
                    "em" | "i" => {
                        if !is_closing {
                            let emit = fmt_state.italic == 0;
                            if emit {
                                dst.push('*');
                            }
                            fmt_state.italic += 1;
                            tag_emitted_italic.push(emit);
                        } else {
                            fmt_state.italic = fmt_state.italic.saturating_sub(1);
                            if tag_emitted_italic.pop().unwrap_or(false) {
                                dst.push('*');
                            }
                        }
                    }
                    "del" | "s" | "strike" => {
                        if !is_closing {
                            let emit = fmt_state.strike == 0;
                            if emit {
                                dst.push_str("~~");
                            }
                            fmt_state.strike += 1;
                            tag_emitted_strike.push(emit);
                        } else {
                            fmt_state.strike = fmt_state.strike.saturating_sub(1);
                            if tag_emitted_strike.pop().unwrap_or(false) {
                                dst.push_str("~~");
                            }
                        }
                    }
                    "u" | "ins" => {
                        if !is_closing {
                            let emit = fmt_state.underline == 0;
                            if emit {
                                dst.push_str("++");
                            }
                            fmt_state.underline += 1;
                            tag_emitted_underline.push(emit);
                        } else {
                            fmt_state.underline = fmt_state.underline.saturating_sub(1);
                            if tag_emitted_underline.pop().unwrap_or(false) {
                                dst.push_str("++");
                            }
                        }
                    }
                    "mark" => {
                        if !is_closing {
                            let emit = fmt_state.highlight == 0;
                            if emit {
                                dst.push_str("==");
                            }
                            fmt_state.highlight += 1;
                            tag_emitted_highlight.push(emit);
                        } else {
                            fmt_state.highlight = fmt_state.highlight.saturating_sub(1);
                            if tag_emitted_highlight.pop().unwrap_or(false) {
                                dst.push_str("==");
                            }
                        }
                    }
                    "sub" => {
                        if !is_closing {
                            let emit = fmt_state.sub == 0;
                            if emit {
                                dst.push('~');
                            }
                            fmt_state.sub += 1;
                            tag_emitted_sub.push(emit);
                        } else {
                            fmt_state.sub = fmt_state.sub.saturating_sub(1);
                            if tag_emitted_sub.pop().unwrap_or(false) {
                                dst.push('~');
                            }
                        }
                    }
                    "sup" => {
                        if !is_closing {
                            let is_fn_ref = parse_attr(body_tag, "class")
                                .is_some_and(|c| c.split_whitespace().any(|t| t == "footnote-ref"));
                            if is_fn_ref {
                                in_footnote_ref = true;
                                tag_emitted_sup.push(false);
                                continue;
                            }
                            let emit = fmt_state.sup == 0;
                            if emit {
                                dst.push('^');
                            }
                            fmt_state.sup += 1;
                            tag_emitted_sup.push(emit);
                        } else {
                            if in_footnote_ref {
                                in_footnote_ref = false;
                                tag_emitted_sup.pop();
                                continue;
                            }
                            fmt_state.sup = fmt_state.sup.saturating_sub(1);
                            if tag_emitted_sup.pop().unwrap_or(false) {
                                dst.push('^');
                            }
                        }
                    }
                    "span" => {
                        if !is_closing && !is_self_closing {
                            let in_link = link_href_stack.iter().any(Option::is_some);
                            let markers = if in_pre {
                                Vec::new()
                            } else {
                                parse_span_style_markers(
                                    body_tag,
                                    in_code,
                                    in_heading || in_table_header,
                                    in_link,
                                    &fmt_state,
                                )
                            };
                            let entered_code = markers.contains(&"`");
                            let prefix_len = dst.len();
                            for m in &markers {
                                dst.push_str(m);
                                fmt_state.bump(m, 1);
                            }
                            let content_start = dst.len();
                            if entered_code {
                                in_code = true;
                            }
                            span_stack.push(SpanFrame {
                                markers,
                                prefix_len,
                                content_start,
                                entered_code,
                            });
                        } else if is_closing {
                            if let Some(frame) = span_stack.pop() {
                                if frame.entered_code {
                                    in_code = false;
                                }
                                for m in &frame.markers {
                                    fmt_state.bump(m, -1);
                                }
                                if !frame.markers.is_empty() {
                                    if dst.len() == frame.content_start
                                        || dst[frame.content_start..].trim().is_empty()
                                    {
                                        // Avoid emitting dangling empty formatting markers like `****`.
                                        let kept = dst[frame.content_start..].to_string();
                                        dst.truncate(frame.prefix_len);
                                        dst.push_str(&kept);
                                    } else {
                                        for m in frame.markers.iter().rev() {
                                            dst.push_str(m);
                                        }
                                    }
                                }
                            }
                        }
                    }
                    "pre" => {
                        if !is_closing {
                            in_pre = true;
                            pre_fence_header_pending = true;
                            ensure_blank_line(dst);
                            let lang = parse_code_lang(body_tag);
                            dst.push_str("```");
                            if let Some(lang) = lang {
                                dst.push_str(&lang);
                                pre_fence_header_pending = false;
                            }
                            dst.push('\n');
                        } else {
                            if !dst.ends_with('\n') {
                                dst.push('\n');
                            }
                            dst.push_str("```\n\n");
                            in_pre = false;
                            pre_fence_header_pending = false;
                        }
                    }
                    "code" => {
                        if in_pre {
                            if !is_closing && pre_fence_header_pending {
                                if let Some(lang) = parse_code_lang(body_tag) {
                                    if dst.ends_with("```\n") {
                                        dst.pop();
                                        dst.push_str(&lang);
                                        dst.push('\n');
                                    }
                                }
                                pre_fence_header_pending = false;
                            }
                        } else {
                            in_code = !is_closing;
                            dst.push('`');
                        }
                    }
                    "blockquote" => {
                        if !is_closing {
                            blockquote_depth += 1;
                            active_callout_kind = parse_attr(body_tag, "data-callout");
                            ensure_blank_line(dst);
                            push_blockquote_prefix(dst, blockquote_depth);
                        } else {
                            blockquote_depth = blockquote_depth.saturating_sub(1);
                            active_callout_kind = None;
                            in_callout_title = false;
                            // Trim trailing bare `> ` left after callout title when body was empty
                            while dst.ends_with("> ") {
                                let new_len = dst.len() - 2;
                                dst.truncate(new_len);
                            }
                            ensure_newline(dst);
                            dst.push('\n');
                        }
                    }
                    "ul" => {
                        if !is_closing {
                            if in_footnotes_section {
                                continue;
                            }
                            if list_stack.is_empty() {
                                ensure_blank_line(dst);
                            } else {
                                ensure_newline(dst);
                            }
                            list_stack.push(ListKind::Unordered);
                        } else {
                            if in_footnotes_section {
                                continue;
                            }
                            list_stack.pop();
                            if list_stack.is_empty() {
                                ensure_newline(dst);
                                dst.push('\n');
                            }
                        }
                    }
                    "ol" => {
                        if !is_closing {
                            if in_footnotes_section {
                                continue;
                            }
                            if list_stack.is_empty() {
                                ensure_blank_line(dst);
                            } else {
                                ensure_newline(dst);
                            }
                            list_stack.push(ListKind::Ordered(1));
                        } else {
                            if in_footnotes_section {
                                continue;
                            }
                            list_stack.pop();
                            if list_stack.is_empty() {
                                ensure_newline(dst);
                                dst.push('\n');
                            }
                        }
                    }
                    "li" => {
                        if !is_closing {
                            if in_footnotes_section {
                                let id = parse_attr(body_tag, "id").unwrap_or_default();
                                let label = id.strip_prefix("fn-").unwrap_or(&id).to_string();
                                ensure_newline(dst);
                                if !label.is_empty() {
                                    dst.push_str(&format!("[^{label}]: "));
                                    footnote_id_active = Some(label);
                                }
                                continue;
                            }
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
                            if let Some(checked) = parse_li_checked(body_tag) {
                                dst.push_str(if checked { "[x] " } else { "[ ] " });
                            }
                        } else {
                            if in_footnotes_section {
                                footnote_id_active = None;
                                while dst.ends_with(' ') {
                                    dst.pop();
                                }
                                ensure_newline(dst);
                                continue;
                            }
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
                            if !dst.ends_with("[x] ") && !dst.ends_with("[ ] ") {
                                dst.push_str(if checked { "[x] " } else { "[ ] " });
                            }
                        }
                    }
                    "a" => {
                        if !is_closing {
                            let lower_body = body_tag.to_ascii_lowercase();
                            if lower_body.contains("data-footnote-backref") {
                                in_footnote_backref = true;
                                link_href_stack.push(None);
                                continue;
                            }
                            if in_footnote_ref || lower_body.contains("data-footnote-ref") {
                                let href = parse_attr(body_tag, "href").unwrap_or_default();
                                let label =
                                    href.strip_prefix("#fn-").unwrap_or_default().to_string();
                                if !label.is_empty() {
                                    dst.push_str(&format!("[^{label}]"));
                                    in_footnote_backref = true; // skip inner anchor text (`1`)
                                    link_href_stack.push(None);
                                    continue;
                                }
                            }
                            let href = parse_attr(body_tag, "href")
                                .map(|h| normalize_jot_uri(&h))
                                .filter(|h| !h.is_empty());
                            if href.is_some() {
                                dst.push('[');
                            }
                            link_href_stack.push(href);
                        } else {
                            if in_footnote_backref {
                                in_footnote_backref = false;
                                link_href_stack.pop();
                                continue;
                            }
                            if let Some(Some(href)) = link_href_stack.pop() {
                                dst.push_str("](");
                                dst.push_str(&href);
                                dst.push(')');
                            }
                        }
                    }
                    "img" => {
                        let src =
                            normalize_jot_uri(&parse_attr(body_tag, "src").unwrap_or_default());
                        let alt = parse_attr(body_tag, "alt").unwrap_or_default();
                        let explicit_w = parse_attr(body_tag, "width")
                            .and_then(|w| w.trim_end_matches("px").trim().parse::<u32>().ok())
                            .filter(|&w| w > 0);
                        if !src.is_empty() {
                            if let Some(w) = explicit_w {
                                let safe_alt = alt.replace('"', "&quot;");
                                dst.push_str(&format!(
                                    "<img src=\"{src}\" alt=\"{safe_alt}\" width=\"{w}\" />"
                                ));
                            } else {
                                dst.push_str(&format!("![{alt}]({src})"));
                            }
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
                            // Qt QTextDocument::toHtml() serializes header row 0 as `<td>` with
                            // `font-weight:600/700`, so treat both `<th>` and row 0 (`!table_header_emitted`)
                            // as table header cells where default header bold is suppressed.
                            in_table_header = tag_name == "th" || !table_header_emitted;
                            cell_p_count = 0;
                            current_cell.clear();
                        } else if in_table_cell {
                            in_table_cell = false;
                            in_table_header = false;
                            cell_p_count = 0;
                            let cleaned = current_cell
                                .replace('\n', "<br>")
                                .replace('|', "\\|")
                                .trim_matches(|c| matches!(c, ' ' | '\t' | '\r' | '\n'))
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

        if in_qt_empty_p || in_footnote_backref {
            continue;
        }
        if in_callout_title {
            callout_title_buf.push_str(&text);
            continue;
        }

        let dst = if in_table_cell {
            &mut current_cell
        } else {
            &mut out
        };

        if in_pre || in_code {
            pre_fence_header_pending = false;
            dst.push_str(&text);
        } else {
            let mut collapsed = collapse_html_whitespace(&text);
            if !collapsed.is_empty() {
                if !list_stack.is_empty() && dst.ends_with("- ") {
                    let trimmed_start = collapsed.trim_start();
                    if let Some(rest) = trimmed_start.strip_prefix('☑') {
                        collapsed = format!("[x]{rest}");
                    } else if let Some(rest) = trimmed_start.strip_prefix('☐') {
                        collapsed = format!("[ ]{rest}");
                    }
                }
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

#[derive(Default)]
struct ActiveInlineFormats {
    bold: usize,
    italic: usize,
    strike: usize,
    underline: usize,
    highlight: usize,
    sub: usize,
    sup: usize,
}

impl ActiveInlineFormats {
    fn bump(&mut self, marker: &str, delta: isize) {
        let slot = match marker {
            "**" => &mut self.bold,
            "*" => &mut self.italic,
            "~~" => &mut self.strike,
            "++" => &mut self.underline,
            "==" => &mut self.highlight,
            "~" => &mut self.sub,
            "^" => &mut self.sup,
            _ => return,
        };
        if delta > 0 {
            *slot += delta as usize;
        } else {
            *slot = slot.saturating_sub((-delta) as usize);
        }
    }
}

struct SpanFrame {
    markers: Vec<&'static str>,
    prefix_len: usize,
    content_start: usize,
    entered_code: bool,
}

fn normalize_jot_uri(raw: &str) -> String {
    let trimmed = raw.trim();
    if let Some(rest) = trimmed.strip_prefix("jot://") {
        format!(":/{rest}")
    } else {
        trimmed.to_string()
    }
}

fn strip_callout_icon_prefix(s: &str) -> &str {
    for prefix in ["ℹ️", "💡", "📌", "⚠️", "🔥"] {
        if let Some(rest) = s.strip_prefix(prefix) {
            return rest.trim();
        }
    }
    s.trim()
}

fn parse_code_lang(tag_body: &str) -> Option<String> {
    for attr in ["data-lang", "lang"] {
        if let Some(raw) = parse_attr(tag_body, attr) {
            let clean: String = raw
                .trim()
                .chars()
                .filter(|c| c.is_ascii_alphanumeric() || matches!(c, '_' | '-' | '+' | '#'))
                .collect();
            if !clean.is_empty() {
                return Some(clean);
            }
        }
    }
    let class = parse_attr(tag_body, "class")?;
    for token in class.split_whitespace() {
        if let Some(lang) = token
            .strip_prefix("language-")
            .or_else(|| token.strip_prefix("lang-"))
        {
            let clean: String = lang
                .chars()
                .filter(|c| c.is_ascii_alphanumeric() || matches!(c, '_' | '-' | '+' | '#'))
                .collect();
            if !clean.is_empty() {
                return Some(clean);
            }
        }
    }
    None
}

fn parse_li_checked(tag_body: &str) -> Option<bool> {
    if let Some(dc) = parse_attr(tag_body, "data-checked") {
        if dc.eq_ignore_ascii_case("true") {
            return Some(true);
        }
        if dc.eq_ignore_ascii_case("false") {
            return Some(false);
        }
    }
    if let Some(class) = parse_attr(tag_body, "class") {
        for tok in class.split_whitespace() {
            if tok.eq_ignore_ascii_case("unchecked") || tok.eq_ignore_ascii_case("todo-unchecked") {
                return Some(false);
            }
            if tok.eq_ignore_ascii_case("checked") || tok.eq_ignore_ascii_case("todo-checked") {
                return Some(true);
            }
        }
    }
    if let Some(style) = parse_attr(tag_body, "style") {
        let lower = style.to_ascii_lowercase();
        if lower.contains("-qt-block-indent") && lower.contains("checked") {
            if lower.contains("unchecked") {
                return Some(false);
            }
            return Some(true);
        }
    }
    None
}

fn parse_span_style_markers(
    tag_body: &str,
    already_in_code: bool,
    suppress_bold: bool,
    suppress_underline: bool,
    active: &ActiveInlineFormats,
) -> Vec<&'static str> {
    let Some(style) = parse_attr(tag_body, "style") else {
        return Vec::new();
    };
    let mut markers: Vec<&'static str> = Vec::new();
    let mut is_bold = false;
    let mut is_italic = false;
    let mut is_underline = false;
    let mut is_strike = false;
    let mut is_highlight = false;
    let mut is_sup = false;
    let mut is_sub = false;
    let mut is_mono = false;

    for decl in style.split(';') {
        let Some((k, v)) = decl.split_once(':') else {
            continue;
        };
        let prop = k.trim().to_ascii_lowercase();
        let val = v.trim().to_ascii_lowercase();
        match prop.as_str() {
            "font-weight" => {
                if val == "bold" || val == "bolder" {
                    is_bold = true;
                } else if let Ok(num) = val.parse::<u32>() {
                    if num >= 600 {
                        is_bold = true;
                    }
                }
            }
            "font-style" => {
                if val == "italic" || val == "oblique" {
                    is_italic = true;
                }
            }
            "text-decoration" | "text-decoration-line" => {
                if val.contains("underline") {
                    is_underline = true;
                }
                if val.contains("line-through") {
                    is_strike = true;
                }
            }
            "background-color" => {
                if is_highlight_background_color(&val) {
                    is_highlight = true;
                }
            }
            "vertical-align" => {
                if val == "super" {
                    is_sup = true;
                } else if val == "sub" {
                    is_sub = true;
                }
            }
            "font-family"
                if !already_in_code
                    && (val.contains("monospace")
                        || val.contains("consolas")
                        || val.contains("courier")
                        || val.contains("cascadia")
                        || val.contains("jetbrains")
                        || val.contains("fira code")
                        || val.contains("menlo")
                        || val.contains("monaco")) =>
            {
                is_mono = true;
            }
            _ => {}
        }
    }

    if is_mono {
        markers.push("`");
        return markers;
    }
    if is_highlight && active.highlight == 0 {
        markers.push("==");
    }
    if is_bold && !suppress_bold && active.bold == 0 {
        markers.push("**");
    }
    if is_italic && active.italic == 0 {
        markers.push("*");
    }
    if is_underline && !suppress_underline && active.underline == 0 {
        markers.push("++");
    }
    if is_strike && active.strike == 0 {
        markers.push("~~");
    }
    if is_sup && active.sup == 0 {
        markers.push("^");
    }
    if is_sub && active.sub == 0 {
        markers.push("~");
    }
    markers
}

/// Returns `true` ONLY for saturated highlight colors (e.g. `#f7d26e`, `#fff3a3`, `#5c4d1a`, `yellow`).
/// Neutral gray / white / dark-slate shading from table headers (`<th>`), zebra rows, or code blocks
/// has low chroma (`max - min < 24`) and must NEVER be converted into `==highlight==`.
fn is_highlight_background_color(val: &str) -> bool {
    let v = val.trim();
    if matches!(
        v,
        "" | "transparent" | "none" | "inherit" | "initial" | "white" | "black" | "gray" | "grey"
    ) {
        return false;
    }
    if matches!(
        v,
        "yellow"
            | "gold"
            | "khaki"
            | "lightyellow"
            | "lemonchiffon"
            | "orange"
            | "pink"
            | "lime"
            | "aqua"
            | "cyan"
    ) {
        return true;
    }
    let rgb: Option<(u8, u8, u8)> = if let Some(hex) = v.strip_prefix('#') {
        if hex.len() == 6 {
            let r = u8::from_str_radix(&hex[0..2], 16).ok();
            let g = u8::from_str_radix(&hex[2..4], 16).ok();
            let b = u8::from_str_radix(&hex[4..6], 16).ok();
            r.zip(g).zip(b).map(|((r, g), b)| (r, g, b))
        } else if hex.len() == 3 {
            let r = u8::from_str_radix(&hex[0..1], 16).ok().map(|n| n * 17);
            let g = u8::from_str_radix(&hex[1..2], 16).ok().map(|n| n * 17);
            let b = u8::from_str_radix(&hex[2..3], 16).ok().map(|n| n * 17);
            r.zip(g).zip(b).map(|((r, g), b)| (r, g, b))
        } else {
            None
        }
    } else if let Some(inner) = v
        .strip_prefix("rgb(")
        .or_else(|| v.strip_prefix("rgba("))
        .and_then(|s| s.strip_suffix(')'))
    {
        let parts: Vec<&str> = inner.split(',').map(str::trim).collect();
        if parts.len() == 4 {
            if let Ok(a) = parts[3].parse::<f32>() {
                if a <= 0.05 {
                    return false;
                }
            }
        }
        if parts.len() >= 3 {
            let r = parts[0].parse::<u8>().ok();
            let g = parts[1].parse::<u8>().ok();
            let b = parts[2].parse::<u8>().ok();
            r.zip(g).zip(b).map(|((r, g), b)| (r, g, b))
        } else {
            None
        }
    } else {
        None
    };

    match rgb {
        Some((r, g, b)) => {
            let max_c = r.max(g).max(b);
            let min_c = r.min(g).min(b);
            max_c.saturating_sub(min_c) >= 24
        }
        None => false,
    }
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
        // Collapse ONLY ASCII whitespace so intentional CJK full-width spaces (`\u{3000}`)
        // and non-breaking spaces (`\u{00A0}`) are preserved verbatim like Joplin.
        if matches!(ch, ' ' | '\t' | '\r' | '\n') {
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
        "nbsp" => Some("\u{00a0}".to_string()),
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

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn converts_qt_richtext_spans_and_jot_uris() {
        let qt_html = r#"<!DOCTYPE HTML PUBLIC "-//W3C//DTD HTML 4.0//EN">
<html><head><style type="text/css">p { white-space: pre-wrap; }</style></head>
<body>
<h1>标题</h1>
<p>普通 <span style=" font-weight:700;">粗体</span> 与 <span style=" font-style:italic;">斜体</span> 与 <span style=" text-decoration: underline;">下划线</span> 与 <span style=" text-decoration: line-through;">删除</span> 与 <span style=" background-color:#fff3a3;">高亮</span> 与 <span style=" font-family:'Consolas';">code()</span></p>
<p style="-qt-paragraph-type:empty;"><br /></p>
<p><img src="jot://0123456789abcdef0123456789abcdef" alt="shot.png" /> 和 <a href="jot://fedcba9876543210fedcba9876543210">相关笔记</a></p>
<ul><li class="checked">已完成</li><li class="unchecked">待办</li></ul>
</body></html>"#;

        let md = html_to_markdown(qt_html);
        assert!(md.contains("# 标题"), "got: {md}");
        assert!(md.contains("**粗体**"), "got: {md}");
        assert!(md.contains("*斜体*"), "got: {md}");
        assert!(md.contains("++下划线++"), "got: {md}");
        assert!(md.contains("~~删除~~"), "got: {md}");
        assert!(md.contains("==高亮=="), "got: {md}");
        assert!(md.contains("`code()`"), "got: {md}");
        assert!(
            md.contains("![shot.png](:/0123456789abcdef0123456789abcdef)"),
            "got: {md}"
        );
        assert!(
            md.contains("[相关笔记](:/fedcba9876543210fedcba9876543210)"),
            "got: {md}"
        );
        assert!(md.contains("- [x] 已完成"), "got: {md}");
        assert!(md.contains("- [ ] 待办"), "got: {md}");
    }

    #[test]
    fn strips_web_clipper_chrome_noise() {
        let noisy_html = r#"<html><body>
<nav><a href="/">首页</a><a href="/login">登录</a></nav>
<article>
  <h2>正文标题</h2>
  <p>核心内容段落。</p>
  <svg><path d="M0 0"/></svg>
  <button>分享</button>
</article>
<aside>侧边广告</aside>
<footer>Copyright 2026</footer>
</body></html>"#;

        let md = html_to_markdown(noisy_html);
        assert!(md.contains("## 正文标题"), "got: {md}");
        assert!(md.contains("核心内容段落。"), "got: {md}");
        assert!(!md.contains("首页"), "nav should be stripped: {md}");
        assert!(!md.contains("侧边广告"), "aside should be stripped: {md}");
        assert!(!md.contains("Copyright"), "footer should be stripped: {md}");
        assert!(!md.contains("分享"), "button should be stripped: {md}");
    }

    #[test]
    fn table_header_and_zebra_shading_never_corrupt_into_highlight_or_bold_on_repeated_roundtrips()
    {
        // Simulate Qt QTextDocument::toHtml() exporting a GFM table with shaded <th>,
        // zebra-striped <tr>, inline bold inside <td>, <br><br> line breaks, &nbsp;, and full-width spaces.
        let qt_table_html = r#"<!DOCTYPE HTML><html><body>
<p>第一章</p>
<table>
  <tr>
    <th style="background-color:#f7f7f7;"><p><span style=" font-weight:600; background-color:#f7f7f7;">名称</span></p></th>
    <th style="background-color:#f7f7f7;"><p><span style=" font-weight:700; background-color:#f4f5f6;">编码</span></p></th>
    <th style="background-color:#f7f7f7;"><p><span style=" font-weight:600; background-color:rgb(247, 247, 247);">类型</span></p></th>
    <th style="background-color:#f7f7f7;"><p><span style=" font-weight:600; background-color:#f7f7f7;">说明</span></p></th>
    <th style="background-color:#f7f7f7;"><p></p></th>
  </tr>
  <tr>
    <td><p>模块A</p></td>
    <td><p>も<span style=" font-weight:700;">じゅ</span></p></td>
    <td><p>核心</p></td>
    <td><p>连接层</p></td>
    <td><p>示例<span style=" font-weight:700;">一</span>&nbsp; 第一段<br /><br />示例<span style=" font-weight:700;">二</span>　全角空格段</p></td>
  </tr>
  <tr style="background-color:#f7f7f7;">
    <td style="background-color:#f7f7f7;"><p><span style="background-color:#f7f7f7;">模块B</span></p></td>
    <td style="background-color:#f7f7f7;"><p>せ<span style=" font-weight:700;">って</span></p></td>
    <td style="background-color:#f7f7f7;"><p>配置</p></td>
    <td style="background-color:#f7f7f7;"><p>存储层</p></td>
    <td style="background-color:#f7f7f7;"><p>自动项　<span style=" font-weight:700;">主</span>节点</p><p style="-qt-paragraph-type:empty;"><br /></p><p>手动项　<span style=" font-weight:700;">副</span>节点</p></td>
  </tr>
</table>
<p>&nbsp;</p>
<hr />
<p><span style=" font-weight:700;">summary</span></p>
</body></html>"#;

        let md1 = html_to_markdown(qt_table_html);
        assert!(
            md1.contains("| 名称 | 编码 | 类型 | 说明 |  |"),
            "header corrupted: {md1}"
        );
        assert!(
            !md1.contains("=="),
            "neutral table shading must NOT become ==highlight==: {md1}"
        );
        assert!(
            !md1.contains("****"),
            "bold markers must NOT multiply: {md1}"
        );
        assert!(md1.contains("も**じゅ**"), "inline bold in td lost: {md1}");
        assert!(md1.contains("<br><br>"), "<br><br> in td lost: {md1}");
        assert!(md1.contains('\u{3000}'), "full-width space lost: {md1}");
        assert!(
            md1.contains("&nbsp;"),
            "standalone &nbsp; paragraph lost: {md1}"
        );
        assert!(md1.contains("---"), "hr lost: {md1}");

        // Repeat render -> html_to_markdown 5 times to guarantee fixed-point idempotency
        let mut cur = md1;
        for step in 0..5 {
            let rendered = crate::render::render_markdown(&cur);
            let next = html_to_markdown(&rendered.html);
            assert!(
                !next.contains("=="),
                "round-trip {step} introduced highlight corruption: {next}"
            );
            assert!(
                !next.contains("****"),
                "round-trip {step} multiplied bold markers: {next}"
            );
            if step >= 1 {
                assert_eq!(cur, next, "round-trip {step} drifted!");
            }
            cur = next;
        }
    }

    #[test]
    fn roundtrips_callouts_nested_lists_code_lang_and_footnotes() {
        let md = concat!(
            "> [!NOTE]\n> Important detail here.\n\n",
            "> [!WARNING] Custom Title\n> Watch out for edge cases.\n\n",
            "- Parent A\n  - Child A1\n  - Child A2\n- Parent B\n\n",
            "```python\ndef greet(name):\n    return name\n```\n\n",
            "Text with footnote[^1].\n\n",
            "[^1]: Footnote explanation.\n"
        );
        let rendered = crate::render::render_markdown(md);
        assert!(rendered.html.contains("data-callout=\"note\""));
        assert!(rendered.html.contains("data-callout=\"warning\""));
        assert!(rendered.html.contains("data-lang=\"python\""));

        let back = html_to_markdown(&rendered.html);
        assert!(back.contains("> [!NOTE]"), "callout note lost: {back}");
        assert!(
            back.contains("> [!WARNING] Custom Title"),
            "callout custom title lost: {back}"
        );
        assert!(back.contains("  - Child A1"), "nested list lost: {back}");
        assert!(
            back.contains("```python\ndef greet(name):"),
            "code lang lost: {back}"
        );
        assert!(back.contains("[^1]"), "footnote ref lost: {back}");
        assert!(
            back.contains("[^1]: Footnote explanation."),
            "footnote def lost: {back}"
        );

        // Second round-trip remains stable
        let rendered2 = crate::render::render_markdown(&back);
        let back2 = html_to_markdown(&rendered2.html);
        assert_eq!(back, back2, "round-trip drifted on second pass!");
    }
}
