//! Joplin / Obsidian / Pandoc YAML Front Matter parser and `_folder.yml` icon parser.

use chrono::{DateTime, NaiveDate, NaiveDateTime};

#[derive(Debug, Default, Clone)]
pub struct FrontMatterMeta {
    pub title: Option<String>,
    pub created_time: Option<i64>,
    pub updated_time: Option<i64>,
    pub source_url: Option<String>,
    pub author: Option<String>,
    pub latitude: Option<f64>,
    pub longitude: Option<f64>,
    pub altitude: Option<f64>,
    pub is_todo: bool,
    pub todo_completed: Option<i64>,
    pub todo_due: Option<i64>,
    pub tags: Vec<String>,
}

/// Splits leading YAML front matter (`--- ... ---`) from Markdown body and parses metadata.
pub fn parse_frontmatter(raw: &str) -> (FrontMatterMeta, String) {
    let text = raw.strip_prefix('\u{feff}').unwrap_or(raw);
    let normalized = text.replace("\r\n", "\n");
    let lines: Vec<&str> = normalized.lines().collect();
    if lines.first().map(|l| l.trim()) != Some("---") {
        return (FrontMatterMeta::default(), normalized);
    }

    let mut end_idx = None;
    for (idx, line) in lines.iter().enumerate().skip(1) {
        let t = line.trim();
        if t == "---" || t == "..." {
            end_idx = Some(idx);
            break;
        }
    }

    let Some(end) = end_idx else {
        return (FrontMatterMeta::default(), normalized);
    };

    let mut meta = FrontMatterMeta::default();
    let header = &lines[1..end];
    let mut i = 0;

    while i < header.len() {
        let line = header[i];
        let trimmed = line.trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            i += 1;
            continue;
        }
        let Some(colon) = trimmed.find(':') else {
            i += 1;
            continue;
        };
        let key = trimmed[..colon].trim().to_ascii_lowercase();
        let val = trimmed[colon + 1..].trim();

        // Collect YAML sequence items (`- item`) if value is empty.
        if val.is_empty() && matches!(key.as_str(), "tags" | "tag" | "author") {
            let mut items = Vec::new();
            let mut j = i + 1;
            while j < header.len() {
                let sub = header[j].trim();
                if let Some(rest) = sub.strip_prefix('-') {
                    let item = unquote_yaml(rest.trim());
                    if !item.is_empty() {
                        items.push(item);
                    }
                    j += 1;
                } else if sub.is_empty() {
                    j += 1;
                } else {
                    break;
                }
            }
            if key == "tags" || key == "tag" {
                for item in items {
                    push_unique_tag(&mut meta.tags, item);
                }
            } else if key == "author" && !items.is_empty() {
                meta.author = Some(items[0].clone());
            }
            i = j;
            continue;
        }

        let cleaned = unquote_yaml(val);
        match key.as_str() {
            "title" => {
                if !cleaned.is_empty() {
                    meta.title = Some(cleaned);
                }
            }
            "created" | "created_time" | "date" => {
                meta.created_time = parse_flexible_timestamp(&cleaned);
            }
            "updated" | "updated_time" | "lastmod" | "modified" => {
                meta.updated_time = parse_flexible_timestamp(&cleaned);
            }
            "source" | "source_url" | "url" => {
                if !cleaned.is_empty() {
                    meta.source_url = Some(cleaned);
                }
            }
            "author" => {
                if !cleaned.is_empty() {
                    meta.author = Some(cleaned);
                }
            }
            "latitude" => meta.latitude = cleaned.parse::<f64>().ok(),
            "longitude" => meta.longitude = cleaned.parse::<f64>().ok(),
            "altitude" => meta.altitude = cleaned.parse::<f64>().ok(),
            "completed?" | "completed" => {
                meta.is_todo = true;
                if matches!(cleaned.to_ascii_lowercase().as_str(), "yes" | "true" | "1") {
                    meta.todo_completed = Some(meta.updated_time.unwrap_or_else(jot_model::now_ms));
                }
            }
            "due" | "todo_due" => {
                meta.is_todo = true;
                meta.todo_due = parse_flexible_timestamp(&cleaned);
            }
            "tags" | "tag" => {
                let inner = val.trim().trim_start_matches('[').trim_end_matches(']');
                for part in inner.split(',') {
                    let t = unquote_yaml(part.trim());
                    if !t.is_empty() {
                        push_unique_tag(&mut meta.tags, t);
                    }
                }
            }
            _ => {}
        }
        i += 1;
    }

    let mut body_start = end + 1;
    if body_start < lines.len() && lines[body_start].trim().is_empty() {
        body_start += 1;
    }
    let body = lines[body_start..].join("\n");
    (meta, body)
}

/// Parses Joplin `_folder.yml` icon file into the serialized JSON string stored on `Folder.icon`.
pub fn parse_folder_yml_icon(raw: &str) -> Option<String> {
    let mut icon_type = None;
    let mut emoji = None;
    let mut name = None;
    let mut dataurl = None;

    for line in raw.lines() {
        let t = line.trim();
        if let Some((k, v)) = t.split_once(':') {
            let val = unquote_yaml(v.trim());
            match k.trim().to_ascii_lowercase().as_str() {
                "type" => icon_type = Some(val.to_ascii_lowercase()),
                "emoji" => emoji = Some(val),
                "name" => name = Some(val),
                "dataurl" => dataurl = Some(val),
                _ => {}
            }
        }
    }

    match icon_type.as_deref() {
        Some("emoji") => {
            let e = emoji?;
            Some(
                serde_json::json!({ "type": 1, "emoji": e, "name": "", "dataUrl": "" }).to_string(),
            )
        }
        Some("fontawesome") => {
            let n = name?;
            Some(
                serde_json::json!({ "type": 3, "emoji": "", "name": n, "dataUrl": "" }).to_string(),
            )
        }
        Some("dataurl") => {
            let d = dataurl?;
            Some(
                serde_json::json!({ "type": 2, "emoji": "", "name": "", "dataUrl": d }).to_string(),
            )
        }
        _ => None,
    }
}

fn push_unique_tag(tags: &mut Vec<String>, raw: String) {
    let cleaned = raw.trim().trim_start_matches('#').to_string();
    if cleaned.is_empty() {
        return;
    }
    if !tags.iter().any(|t| t.eq_ignore_ascii_case(&cleaned)) {
        tags.push(cleaned);
    }
}

fn unquote_yaml(raw: &str) -> String {
    let s = raw.trim();
    if s.len() >= 2
        && ((s.starts_with('"') && s.ends_with('"')) || (s.starts_with('\'') && s.ends_with('\'')))
    {
        let inner = &s[1..s.len() - 1];
        if s.starts_with('"') {
            inner
                .replace("\\\"", "\"")
                .replace("\\\\", "\\")
                .replace("\\n", "\n")
        } else {
            inner.replace("''", "'")
        }
    } else {
        s.to_string()
    }
}

pub(crate) fn parse_flexible_timestamp(raw: &str) -> Option<i64> {
    let s = raw.trim();
    if s.is_empty() {
        return None;
    }
    if let Ok(ms) = s.parse::<i64>() {
        return if ms > 0 { Some(ms) } else { None };
    }
    if let Ok(dt) = DateTime::parse_from_rfc3339(s) {
        return Some(dt.timestamp_millis());
    }
    for fmt in [
        "%Y-%m-%d %H:%M:%S",
        "%Y-%m-%d %H:%M",
        "%Y-%m-%dT%H:%M:%S",
        "%Y/%m/%d %H:%M:%S",
        "%Y/%m/%d %H:%M",
    ] {
        if let Ok(ndt) = NaiveDateTime::parse_from_str(s, fmt) {
            return Some(ndt.and_utc().timestamp_millis());
        }
    }
    for fmt in ["%Y-%m-%d", "%Y/%m/%d"] {
        if let Ok(nd) = NaiveDate::parse_from_str(s, fmt) {
            return nd
                .and_hms_opt(0, 0, 0)
                .map(|ndt| ndt.and_utc().timestamp_millis());
        }
    }
    None
}
