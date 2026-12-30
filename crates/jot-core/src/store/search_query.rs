//! Joplin-compatible advanced search query parser and SQLite evaluator.
//!
//! Supported operators (case-insensitive keys, `-` prefix negates, `"..."` quotes phrases):
//! - `notebook:<name>` / `-notebook:<name>` (includes nested sub-notebooks)
//! - `tag:<name>` / `-tag:<name>` (`tag:*` = has any tag, `-tag:*` = untagged)
//! - `title:<term>` / `-title:<term>`
//! - `body:<term>` / `-body:<term>`
//! - `type:todo` / `type:note`
//! - `iscompleted:1` / `iscompleted:0`
//! - `has:file` / `has:attachment` / `has:image` / `has:pdf` / `has:audio` / `has:video`
//! - `resource:<mime>` (e.g. `resource:image/*`, `resource:application/pdf`)
//! - `sourceurl:<term>` / `id:<prefix>`
//! - `created:<spec>` / `updated:<spec>` / `due:<spec>` (`YYYYMMDD`, `YYYY-MM-DD`, `day-N`, `week-N`, `month-N`, `year-N`)
//! - `any:1` (switches positive clauses from AND to OR)

use std::collections::{HashMap, HashSet};

use chrono::{Datelike, Duration, NaiveDate, TimeZone, Utc};
use jot_model::{extract_joplin_link_ids, JotId, SearchHit};
use rusqlite::Connection;

use super::{build_fallback_snippet, make_excerpt, parse_id, parse_opt_id, strip_inline_markdown};
use crate::CoreResult;

#[derive(Debug, Clone)]
pub(super) enum SearchClause {
    Free(String),
    Title(String),
    Body(String),
    Notebook(String),
    Tag(String),
    TypeTodo(bool),
    IsCompleted(bool),
    HasResource(String),
    SourceUrl(String),
    IdPrefix(String),
    CreatedSince(i64),
    UpdatedSince(i64),
    DueSince(i64),
}

#[derive(Debug, Clone, Default)]
pub(super) struct ParsedSearchQuery {
    pub any_mode: bool,
    pub positive: Vec<SearchClause>,
    pub negative: Vec<SearchClause>,
    pub highlight_terms: Vec<String>,
    pub is_simple_plain: bool,
}

pub(super) fn parse_search_query(raw: &str) -> ParsedSearchQuery {
    let mut parsed = ParsedSearchQuery::default();
    let tokens = tokenize_query(raw);
    if tokens.is_empty() {
        return parsed;
    }

    let mut has_advanced = false;
    for tok in tokens {
        let mut s = tok.text.as_str();
        let mut negated = tok.negated;
        if !tok.quoted && !negated && s.starts_with('-') && s.len() > 1 {
            negated = true;
            s = &s[1..];
        }
        if negated || tok.quoted {
            has_advanced = true;
        }

        // Check for `key:value` operator (outside quotes)
        if !tok.quoted {
            if let Some(colon_idx) = s.find(':') {
                let key = s[..colon_idx].to_ascii_lowercase();
                let val_raw = s[colon_idx + 1..].trim();
                let val = val_raw.trim_matches('"').to_string();
                if !val.is_empty() {
                    if let Some(clause) = build_operator_clause(&key, &val, &mut parsed.any_mode) {
                        has_advanced = true;
                        if !negated {
                            match &clause {
                                SearchClause::Title(t) | SearchClause::Body(t) => {
                                    push_highlight(&mut parsed.highlight_terms, t);
                                }
                                _ => {}
                            }
                            parsed.positive.push(clause);
                        } else {
                            parsed.negative.push(clause);
                        }
                        continue;
                    } else if key == "any" {
                        has_advanced = true;
                        continue;
                    }
                }
            }
        }

        let term = s.trim();
        if term.is_empty() {
            continue;
        }
        if negated {
            parsed.negative.push(SearchClause::Free(term.to_string()));
        } else {
            push_highlight(&mut parsed.highlight_terms, term);
            parsed.positive.push(SearchClause::Free(term.to_string()));
        }
    }

    parsed.is_simple_plain = !has_advanced && !parsed.any_mode && parsed.negative.is_empty();
    parsed
}

fn push_highlight(list: &mut Vec<String>, raw: &str) {
    let clean = raw.trim_matches('*').trim();
    if clean.is_empty() {
        return;
    }
    let lower = clean.to_lowercase();
    if !list.iter().any(|x| x.to_lowercase() == lower) {
        list.push(clean.to_string());
    }
}

struct RawToken {
    text: String,
    negated: bool,
    quoted: bool,
}

fn tokenize_query(raw: &str) -> Vec<RawToken> {
    let mut out = Vec::new();
    let chars: Vec<char> = raw.chars().collect();
    let mut i = 0;
    while i < chars.len() {
        while i < chars.len() && chars[i].is_whitespace() {
            i += 1;
        }
        if i >= chars.len() {
            break;
        }

        // Quoted phrase or negated quoted phrase `-"foo bar"`
        if chars[i] == '-' && i + 1 < chars.len() && chars[i + 1] == '"' {
            i += 2;
            let start = i;
            while i < chars.len() && chars[i] != '"' {
                i += 1;
            }
            let text: String = chars[start..i].iter().collect();
            if i < chars.len() && chars[i] == '"' {
                i += 1;
            }
            if !text.is_empty() {
                out.push(RawToken {
                    text,
                    negated: true,
                    quoted: true,
                });
            }
            continue;
        }

        if chars[i] == '"' {
            i += 1;
            let start = i;
            while i < chars.len() && chars[i] != '"' {
                i += 1;
            }
            let text: String = chars[start..i].iter().collect();
            if i < chars.len() && chars[i] == '"' {
                i += 1;
            }
            if !text.is_empty() {
                out.push(RawToken {
                    text,
                    negated: false,
                    quoted: true,
                });
            }
            continue;
        }

        // Operator with quoted value like `notebook:"项目 A"` or `-tag:"my tag"`
        let mut buf = String::new();
        let mut in_quote = false;
        while i < chars.len() {
            let c = chars[i];
            if c == '"' {
                in_quote = !in_quote;
                buf.push(c);
                i += 1;
            } else if c.is_whitespace() && !in_quote {
                break;
            } else {
                buf.push(c);
                i += 1;
            }
        }
        if !buf.is_empty() {
            out.push(RawToken {
                text: buf,
                negated: false,
                quoted: false,
            });
        }
    }
    out
}

fn build_operator_clause(key: &str, val: &str, any_mode: &mut bool) -> Option<SearchClause> {
    match key {
        "any" => {
            *any_mode = matches!(val.to_ascii_lowercase().as_str(), "1" | "true" | "yes");
            None
        }
        "notebook" | "folder" => Some(SearchClause::Notebook(val.to_string())),
        "tag" => Some(SearchClause::Tag(val.to_string())),
        "title" => Some(SearchClause::Title(val.to_string())),
        "body" => Some(SearchClause::Body(val.to_string())),
        "type" => match val.to_ascii_lowercase().as_str() {
            "todo" | "todos" => Some(SearchClause::TypeTodo(true)),
            "note" | "notes" => Some(SearchClause::TypeTodo(false)),
            _ => None,
        },
        "iscompleted" => match val.to_ascii_lowercase().as_str() {
            "1" | "true" | "yes" => Some(SearchClause::IsCompleted(true)),
            "0" | "false" | "no" => Some(SearchClause::IsCompleted(false)),
            _ => None,
        },
        "has" => Some(SearchClause::HasResource(val.to_ascii_lowercase())),
        "resource" => Some(SearchClause::HasResource(val.to_ascii_lowercase())),
        "sourceurl" => Some(SearchClause::SourceUrl(val.to_string())),
        "id" => Some(SearchClause::IdPrefix(val.to_ascii_lowercase())),
        "created" => parse_date_cutoff_ms(val).map(SearchClause::CreatedSince),
        "updated" => parse_date_cutoff_ms(val).map(SearchClause::UpdatedSince),
        "due" => parse_date_cutoff_ms(val).map(SearchClause::DueSince),
        _ => None,
    }
}

fn parse_date_cutoff_ms(spec: &str) -> Option<i64> {
    let lower = spec.trim().to_ascii_lowercase();
    let now = Utc::now();

    if let Some(rest) = lower.strip_prefix("day-") {
        let n: i64 = rest.parse().ok()?;
        let dt = now - Duration::days(n.max(0));
        return Some(dt.timestamp_millis());
    }
    if let Some(rest) = lower.strip_prefix("week-") {
        let n: i64 = rest.parse().ok()?;
        let dt = now - Duration::weeks(n.max(0));
        return Some(dt.timestamp_millis());
    }
    if let Some(rest) = lower.strip_prefix("month-") {
        let n: i64 = rest.parse().ok()?;
        let dt = now - Duration::days(n.max(0).saturating_mul(30));
        return Some(dt.timestamp_millis());
    }
    if let Some(rest) = lower.strip_prefix("year-") {
        let n: i64 = rest.parse().ok()?;
        let dt = now - Duration::days(n.max(0).saturating_mul(365));
        return Some(dt.timestamp_millis());
    }
    if lower == "day" || lower == "today" {
        let d = NaiveDate::from_ymd_opt(now.year(), now.month(), now.day())?;
        return Some(
            Utc.from_utc_datetime(&d.and_hms_opt(0, 0, 0)?)
                .timestamp_millis(),
        );
    }

    let digits: String = lower.chars().filter(|c| c.is_ascii_digit()).collect();
    let (y, m, d) = match digits.len() {
        4 => (digits.parse::<i32>().ok()?, 1u32, 1u32),
        6 => (
            digits[0..4].parse::<i32>().ok()?,
            digits[4..6].parse::<u32>().ok()?,
            1u32,
        ),
        8 => (
            digits[0..4].parse::<i32>().ok()?,
            digits[4..6].parse::<u32>().ok()?,
            digits[6..8].parse::<u32>().ok()?,
        ),
        _ => return None,
    };
    let date = NaiveDate::from_ymd_opt(y, m, d)?;
    Some(
        Utc.from_utc_datetime(&date.and_hms_opt(0, 0, 0)?)
            .timestamp_millis(),
    )
}

fn match_pattern(haystack_lower: &str, pattern_raw: &str) -> bool {
    let pat = pattern_raw.to_lowercase();
    if pat == "*" {
        return !haystack_lower.is_empty();
    }
    let clean = pat.trim_matches('*');
    if clean.is_empty() {
        return true;
    }
    haystack_lower.contains(clean)
}

struct EvalContext {
    folder_titles: HashMap<JotId, String>,
    folder_paths: HashMap<JotId, String>,
    folder_children: HashMap<JotId, Vec<JotId>>,
    note_tags: HashMap<JotId, Vec<String>>,
    resource_mimes: HashMap<JotId, String>,
}

fn normalize_folder_path_pattern(raw: &str) -> String {
    raw.split('/')
        .map(|seg| seg.trim().to_lowercase())
        .filter(|seg| !seg.is_empty())
        .collect::<Vec<_>>()
        .join("/")
}

impl EvalContext {
    fn folder_matches_name(&self, folder_id: Option<JotId>, pattern: &str) -> bool {
        let Some(fid) = folder_id else {
            return false;
        };
        let mut matched_roots = Vec::new();
        if pattern.contains('/') {
            let norm_pat = normalize_folder_path_pattern(pattern);
            for (&id, path_lower) in &self.folder_paths {
                if match_pattern(path_lower, &norm_pat) {
                    matched_roots.push(id);
                }
            }
        } else {
            for (&id, title_lower) in &self.folder_titles {
                if match_pattern(title_lower, pattern) {
                    matched_roots.push(id);
                }
            }
        }
        if matched_roots.is_empty() {
            return false;
        }
        let mut allowed = HashSet::new();
        let mut stack = matched_roots;
        while let Some(cur) = stack.pop() {
            if allowed.insert(cur) {
                if let Some(kids) = self.folder_children.get(&cur) {
                    stack.extend(kids.iter().copied());
                }
            }
        }
        allowed.contains(&fid)
    }

    fn note_has_resource_kind(&self, body: &str, kind: &str) -> bool {
        let linked = extract_joplin_link_ids(body);
        if linked.is_empty() {
            return false;
        }
        for rid in linked {
            let Some(mime) = self.resource_mimes.get(&rid) else {
                continue;
            };
            match kind {
                "file" | "attachment" | "*" => return true,
                "image" => {
                    if mime.starts_with("image/") {
                        return true;
                    }
                }
                "audio" => {
                    if mime.starts_with("audio/") {
                        return true;
                    }
                }
                "video" => {
                    if mime.starts_with("video/") {
                        return true;
                    }
                }
                "pdf" => {
                    if mime == "application/pdf" || mime.contains("pdf") {
                        return true;
                    }
                }
                other => {
                    if let Some(prefix) = other.strip_suffix('*') {
                        if mime.starts_with(prefix) {
                            return true;
                        }
                    } else if mime == other || mime.contains(other) {
                        return true;
                    }
                }
            }
        }
        false
    }
}

struct CandidateNote {
    id: JotId,
    id_hex: String,
    parent_id: Option<JotId>,
    title: String,
    title_lower: String,
    title_plain_lower: String,
    body: String,
    body_lower: String,
    body_plain_lower: String,
    created_time: i64,
    updated_time: i64,
    is_todo: bool,
    todo_due: Option<i64>,
    todo_completed: Option<i64>,
    is_conflict: bool,
    source_url_lower: String,
}

fn eval_clause(clause: &SearchClause, note: &CandidateNote, ctx: &EvalContext) -> bool {
    match clause {
        SearchClause::Free(term) => {
            let plain_term = strip_inline_markdown(term);
            match_pattern(&note.title_lower, term)
                || match_pattern(&note.body_lower, term)
                || (!plain_term.is_empty()
                    && (match_pattern(&note.title_plain_lower, &plain_term)
                        || match_pattern(&note.body_plain_lower, &plain_term)))
        }
        SearchClause::Title(term) => {
            let plain_term = strip_inline_markdown(term);
            match_pattern(&note.title_lower, term)
                || (!plain_term.is_empty() && match_pattern(&note.title_plain_lower, &plain_term))
        }
        SearchClause::Body(term) => {
            let plain_term = strip_inline_markdown(term);
            match_pattern(&note.body_lower, term)
                || (!plain_term.is_empty() && match_pattern(&note.body_plain_lower, &plain_term))
        }
        SearchClause::Notebook(pat) => ctx.folder_matches_name(note.parent_id, pat),
        SearchClause::Tag(pat) => {
            let tags = ctx.note_tags.get(&note.id);
            if pat == "*" {
                return tags.is_some_and(|v| !v.is_empty());
            }
            tags.is_some_and(|v| v.iter().any(|t| match_pattern(t, pat)))
        }
        SearchClause::TypeTodo(expect_todo) => note.is_todo == *expect_todo,
        SearchClause::IsCompleted(expect_done) => {
            note.is_todo && (note.todo_completed.is_some() == *expect_done)
        }
        SearchClause::HasResource(kind) => ctx.note_has_resource_kind(&note.body, kind),
        SearchClause::SourceUrl(pat) => match_pattern(&note.source_url_lower, pat),
        SearchClause::IdPrefix(prefix) => note.id_hex.starts_with(prefix),
        SearchClause::CreatedSince(ts) => note.created_time >= *ts,
        SearchClause::UpdatedSince(ts) => note.updated_time >= *ts,
        SearchClause::DueSince(ts) => note.todo_due.is_some_and(|d| d >= *ts),
    }
}

pub(super) fn run_advanced_search(
    conn: &Connection,
    parsed: &ParsedSearchQuery,
    limit: usize,
) -> CoreResult<Vec<SearchHit>> {
    let mut ctx = EvalContext {
        folder_titles: HashMap::new(),
        folder_paths: HashMap::new(),
        folder_children: HashMap::new(),
        note_tags: HashMap::new(),
        resource_mimes: HashMap::new(),
    };

    let needs_folders = parsed
        .positive
        .iter()
        .chain(parsed.negative.iter())
        .any(|c| matches!(c, SearchClause::Notebook(_)));
    if needs_folders {
        let mut parent_map: HashMap<JotId, JotId> = HashMap::new();
        let mut stmt =
            conn.prepare("SELECT id, parent_id, title FROM folders WHERE deleted_time IS NULL")?;
        let rows = stmt.query_map([], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, Option<String>>(1)?,
                r.get::<_, String>(2)?,
            ))
        })?;
        for r in rows {
            let (id_s, pid_s, title) = r?;
            if let Ok(id) = parse_id(&id_s) {
                ctx.folder_titles.insert(id, title.trim().to_lowercase());
                if let Ok(Some(pid)) = parse_opt_id(pid_s) {
                    parent_map.insert(id, pid);
                    ctx.folder_children.entry(pid).or_default().push(id);
                }
            }
        }
        for &id in ctx.folder_titles.keys() {
            let mut parts = Vec::new();
            let mut cur = Some(id);
            let mut guard = 0;
            while let Some(cid) = cur {
                if guard >= 16 {
                    break;
                }
                guard += 1;
                if let Some(t) = ctx.folder_titles.get(&cid) {
                    parts.push(t.as_str());
                    cur = parent_map.get(&cid).copied();
                } else {
                    break;
                }
            }
            parts.reverse();
            ctx.folder_paths.insert(id, parts.join("/"));
        }
    }

    let needs_tags = parsed
        .positive
        .iter()
        .chain(parsed.negative.iter())
        .any(|c| matches!(c, SearchClause::Tag(_)));
    if needs_tags {
        let mut stmt = conn.prepare(
            "SELECT nt.note_id, t.title
             FROM note_tags nt
             JOIN tags t ON t.id = nt.tag_id",
        )?;
        let rows = stmt.query_map([], |r| Ok((r.get::<_, String>(0)?, r.get::<_, String>(1)?)))?;
        for r in rows {
            let (nid_s, tag_title) = r?;
            if let Ok(nid) = parse_id(&nid_s) {
                ctx.note_tags
                    .entry(nid)
                    .or_default()
                    .push(tag_title.to_lowercase());
            }
        }
    }

    let needs_resources = parsed
        .positive
        .iter()
        .chain(parsed.negative.iter())
        .any(|c| matches!(c, SearchClause::HasResource(_)));
    if needs_resources {
        let mut stmt = conn.prepare("SELECT id, mime FROM resources")?;
        let rows = stmt.query_map([], |r| Ok((r.get::<_, String>(0)?, r.get::<_, String>(1)?)))?;
        for r in rows {
            let (rid_s, mime) = r?;
            if let Ok(rid) = parse_id(&rid_s) {
                ctx.resource_mimes.insert(rid, mime.to_ascii_lowercase());
            }
        }
    }

    let mut stmt = conn.prepare(
        "SELECT id, parent_id, title, body, user_created_time, user_updated_time,
                is_todo, todo_due, todo_completed, is_conflict, source_url
         FROM notes
         WHERE deleted_time IS NULL
         ORDER BY user_updated_time DESC",
    )?;
    let rows = stmt.query_map([], |r| {
        Ok((
            r.get::<_, String>(0)?,
            r.get::<_, Option<String>>(1)?,
            r.get::<_, String>(2)?,
            r.get::<_, String>(3)?,
            r.get::<_, i64>(4)?,
            r.get::<_, i64>(5)?,
            r.get::<_, i64>(6)? != 0,
            r.get::<_, Option<i64>>(7)?,
            r.get::<_, Option<i64>>(8)?,
            r.get::<_, i64>(9)? != 0,
            r.get::<_, Option<String>>(10)?,
        ))
    })?;

    let needs_plain_text = parsed
        .positive
        .iter()
        .chain(parsed.negative.iter())
        .any(|c| {
            matches!(
                c,
                SearchClause::Free(_) | SearchClause::Title(_) | SearchClause::Body(_)
            )
        });

    let mut hits = Vec::new();
    let max_hits = limit.clamp(1, 500);
    let primary_term = parsed.highlight_terms.first().map(String::as_str);

    for r in rows {
        let (
            id_s,
            pid_s,
            title,
            body,
            created_time,
            updated_time,
            is_todo,
            todo_due,
            todo_completed,
            is_conflict,
            source_url,
        ) = r?;
        let Ok(id) = parse_id(&id_s) else {
            continue;
        };
        let title_plain_lower = if needs_plain_text {
            strip_inline_markdown(&title).to_lowercase()
        } else {
            String::new()
        };
        let body_plain_lower = if needs_plain_text {
            strip_inline_markdown(&body).to_lowercase()
        } else {
            String::new()
        };
        let note = CandidateNote {
            id,
            id_hex: id_s.to_ascii_lowercase(),
            parent_id: parse_opt_id(pid_s)?,
            title_lower: title.to_lowercase(),
            title_plain_lower,
            body_lower: body.to_lowercase(),
            body_plain_lower,
            title,
            body,
            created_time,
            updated_time,
            is_todo,
            todo_due,
            todo_completed,
            is_conflict,
            source_url_lower: source_url.unwrap_or_default().to_lowercase(),
        };

        let pos_ok = if parsed.positive.is_empty() {
            true
        } else if parsed.any_mode {
            parsed.positive.iter().any(|c| eval_clause(c, &note, &ctx))
        } else {
            parsed.positive.iter().all(|c| eval_clause(c, &note, &ctx))
        };
        if !pos_ok {
            continue;
        }
        if parsed.negative.iter().any(|c| eval_clause(c, &note, &ctx)) {
            continue;
        }

        let snippet = if let Some(tok) = primary_term {
            build_fallback_snippet(&note.body, tok)
        } else {
            make_excerpt(&note.body, 96)
        };
        let title_hit = parsed
            .highlight_terms
            .iter()
            .any(|t| note.title_lower.contains(&t.to_lowercase()));
        hits.push(SearchHit {
            note_id: note.id,
            parent_id: note.parent_id,
            title: note.title,
            snippet,
            updated_time: note.updated_time,
            rank: if title_hit { -10.0 } else { -1.0 },
            highlight_terms: parsed.highlight_terms.clone(),
            is_todo: note.is_todo,
            todo_due: note.todo_due,
            todo_completed: note.todo_completed,
            is_conflict: note.is_conflict,
        });
    }

    hits.sort_by(|a, b| {
        a.rank
            .partial_cmp(&b.rank)
            .unwrap_or(std::cmp::Ordering::Equal)
            .then_with(|| b.updated_time.cmp(&a.updated_time))
    });
    hits.truncate(max_hits);
    Ok(hits)
}
