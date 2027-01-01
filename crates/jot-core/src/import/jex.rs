//! Joplin `.jex` archive importer (POSIX tar containing `<id>.md` items and `resources/` blobs).

use std::collections::HashMap;
use std::fs::File;
use std::io::Read;
use std::path::Path;
use std::str::FromStr;

use chrono::DateTime;
use jot_model::{
    now_ms, Folder, ImportReport, JotId, Note, NoteTag, Resource, Tag, MARKUP_MARKDOWN,
};
use sha2::{Digest, Sha256};

use crate::store::Store;
use crate::{CoreError, CoreResult};

/// Imports folders, notes, tags, note-tags, and binary resources from a Joplin `.jex` tar file.
pub fn import_jex(store: &Store, jex_path: impl AsRef<Path>) -> CoreResult<ImportReport> {
    let file = File::open(jex_path.as_ref())?;
    let mut archive = tar::Archive::new(file);

    let mut raw_items: Vec<ParsedJoplinItem> = Vec::new();
    let mut blobs: HashMap<JotId, Vec<u8>> = HashMap::new();

    for entry_res in archive.entries()? {
        let mut entry = entry_res?;
        if !entry.header().entry_type().is_file() {
            continue;
        }
        let path = entry.path()?.into_owned();
        let path_str = path.to_string_lossy().replace('\\', "/");

        if let Some(rest) = path_str.strip_prefix("resources/") {
            let file_name = Path::new(rest)
                .file_name()
                .and_then(|s| s.to_str())
                .unwrap_or("");
            let stem = file_name.split('.').next().unwrap_or("");
            if let Ok(id) = JotId::from_str(stem) {
                let mut data = Vec::new();
                entry.read_to_end(&mut data)?;
                blobs.insert(id, data);
            }
        } else if path_str.ends_with(".md") {
            let mut content = String::new();
            entry.read_to_string(&mut content)?;
            if let Some(parsed) = parse_joplin_raw_item(&content) {
                raw_items.push(parsed);
            }
        }
    }

    import_parsed_joplin_items(store, &raw_items, &blobs, "JEX archive")
}

pub(crate) fn import_parsed_joplin_items(
    store: &Store,
    raw_items: &[ParsedJoplinItem],
    blobs: &HashMap<JotId, Vec<u8>>,
    source_label: &str,
) -> CoreResult<ImportReport> {
    let mut report = ImportReport::default();

    // Pass 1: Folders first so parent hierarchy exists cleanly.
    for item in raw_items {
        if item.type_code != 2 {
            continue;
        }
        if item.is_encrypted() {
            report.skipped_encrypted += 1;
            continue;
        }
        if let Some(folder) = build_folder(item) {
            store.import_folder(&folder)?;
            report.folders += 1;
        }
    }

    // Pass 2: Tags.
    for item in raw_items {
        if item.type_code != 5 {
            continue;
        }
        if item.is_encrypted() {
            report.skipped_encrypted += 1;
            continue;
        }
        if let Some(tag) = build_tag(item) {
            store.import_tag(&tag)?;
            report.tags += 1;
        }
    }

    // Pass 3: Resources + binary blobs.
    for item in raw_items {
        if item.type_code != 4 {
            continue;
        }
        if item.is_encrypted() {
            report.skipped_encrypted += 1;
            continue;
        }
        if let Some(mut res) = build_resource(item) {
            let blob = blobs.get(&res.id).map(Vec::as_slice);
            if let Some(b) = blob {
                res.size = b.len() as i64;
                res.sha256 = Some(hex::encode(Sha256::digest(b)));
            }
            store.import_resource(&res, blob)?;
            report.resources += 1;
        }
    }

    // Pass 4: Notes.
    for item in raw_items {
        if item.type_code != 1 {
            continue;
        }
        if item.is_encrypted() {
            report.skipped_encrypted += 1;
            continue;
        }
        if let Some(note) = build_note(item) {
            store.import_note(&note)?;
            report.notes += 1;
        }
    }

    // Pass 5: NoteTags.
    for item in raw_items {
        if item.type_code != 6 {
            continue;
        }
        if item.is_encrypted() {
            report.skipped_encrypted += 1;
            continue;
        }
        if let Some(nt) = build_note_tag(item) {
            store.import_note_tag(&nt)?;
            report.note_tags += 1;
        }
    }

    if report.folders == 0
        && report.notes == 0
        && report.tags == 0
        && report.resources == 0
        && report.skipped_encrypted == 0
    {
        return Err(CoreError::InvalidInput(format!(
            "{source_label} did not contain any recognizable Joplin items"
        )));
    }

    Ok(report)
}

#[derive(Debug)]
pub(crate) struct ParsedJoplinItem {
    title: String,
    body: String,
    props: HashMap<String, String>,
    type_code: u8,
}

impl ParsedJoplinItem {
    fn is_encrypted(&self) -> bool {
        self.props
            .get("encryption_applied")
            .map(|v| v == "1" || v.eq_ignore_ascii_case("true"))
            .unwrap_or(false)
    }

    fn prop_id(&self, key: &str) -> Option<JotId> {
        self.props
            .get(key)
            .map(|s| s.trim())
            .filter(|s| !s.is_empty())
            .and_then(|s| JotId::from_str(s).ok())
    }

    fn prop_time(&self, key: &str) -> Option<i64> {
        let raw = self.props.get(key)?.trim();
        if raw.is_empty() || raw == "0" {
            return None;
        }
        if let Ok(ms) = raw.parse::<i64>() {
            return if ms == 0 { None } else { Some(ms) };
        }
        DateTime::parse_from_rfc3339(raw)
            .ok()
            .map(|dt| dt.timestamp_millis())
    }

    fn prop_str(&self, key: &str) -> Option<String> {
        self.props
            .get(key)
            .map(|s| s.trim().to_string())
            .filter(|s| !s.is_empty())
    }

    fn prop_f64(&self, key: &str) -> Option<f64> {
        self.props
            .get(key)
            .and_then(|s| s.trim().parse::<f64>().ok())
            .filter(|v| *v != 0.0)
    }

    fn prop_bool(&self, key: &str) -> bool {
        self.props
            .get(key)
            .map(|v| v.trim() == "1" || v.trim().eq_ignore_ascii_case("true"))
            .unwrap_or(false)
    }
}

/// Parses Joplin's raw text serialization format (title/body + trailing `key: value` metadata block).
pub(crate) fn parse_joplin_raw_item(raw: &str) -> Option<ParsedJoplinItem> {
    let normalized = raw.replace("\r\n", "\n");
    let lines: Vec<&str> = normalized.lines().collect();
    if lines.is_empty() {
        return None;
    }

    // Walk up from the bottom to collect trailing `key: value` lines.
    let mut props = HashMap::new();
    let mut meta_start = lines.len();
    for i in (0..lines.len()).rev() {
        let line = lines[i];
        if line.trim().is_empty() {
            if !props.is_empty() {
                meta_start = i;
                break;
            }
            continue;
        }
        if let Some((k, v)) = parse_meta_line(line) {
            props.insert(k.to_string(), v.to_string());
            meta_start = i;
        } else {
            break;
        }
    }

    let type_code = props.get("type_")?.trim().parse::<u8>().ok()?;
    let content_lines = &lines[..meta_start];

    // Trim trailing blank lines separating body from metadata.
    let mut end = content_lines.len();
    while end > 0 && content_lines[end - 1].is_empty() {
        end -= 1;
    }
    let trimmed = &content_lines[..end];

    let (title, body) = if trimmed.is_empty() {
        (String::new(), String::new())
    } else if trimmed.len() == 1 {
        (trimmed[0].to_string(), String::new())
    } else {
        let title = trimmed[0].to_string();
        let body_start = if trimmed.len() > 1 && trimmed[1].is_empty() {
            2
        } else {
            1
        };
        let body = trimmed[body_start..].join("\n");
        (title, body)
    };

    Some(ParsedJoplinItem {
        title,
        body,
        props,
        type_code,
    })
}

fn parse_meta_line(line: &str) -> Option<(&str, &str)> {
    let idx = line.find(':')?;
    let key = &line[..idx];
    if key.is_empty() || !key.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_') {
        return None;
    }
    let val = line[idx + 1..].trim_start();
    Some((key, val))
}

fn build_folder(item: &ParsedJoplinItem) -> Option<Folder> {
    let id = item.prop_id("id")?;
    let now = now_ms();
    let created = item.prop_time("created_time").unwrap_or(now);
    let updated = item.prop_time("updated_time").unwrap_or(created);
    Some(Folder {
        id,
        parent_id: item.prop_id("parent_id"),
        title: item.title.clone(),
        created_time: created,
        updated_time: updated,
        user_created_time: item.prop_time("user_created_time").unwrap_or(created),
        user_updated_time: item.prop_time("user_updated_time").unwrap_or(updated),
        icon: item.prop_str("icon"),
        order: 0.0,
        encryption_applied: false,
        deleted_time: item.prop_time("deleted_time"),
    })
}

fn build_note(item: &ParsedJoplinItem) -> Option<Note> {
    let id = item.prop_id("id")?;
    let now = now_ms();
    let created = item.prop_time("created_time").unwrap_or(now);
    let updated = item.prop_time("updated_time").unwrap_or(created);
    let markup_language = item
        .props
        .get("markup_language")
        .and_then(|s| s.trim().parse::<u8>().ok())
        .unwrap_or(MARKUP_MARKDOWN);
    let order = item
        .props
        .get("order")
        .and_then(|s| s.trim().parse::<f64>().ok())
        .unwrap_or(0.0);

    Some(Note {
        id,
        parent_id: item.prop_id("parent_id"),
        title: item.title.clone(),
        body: item.body.clone(),
        created_time: created,
        updated_time: updated,
        user_created_time: item.prop_time("user_created_time").unwrap_or(created),
        user_updated_time: item.prop_time("user_updated_time").unwrap_or(updated),
        is_todo: item.prop_bool("is_todo"),
        todo_due: item.prop_time("todo_due"),
        todo_completed: item.prop_time("todo_completed"),
        is_conflict: item.prop_bool("is_conflict"),
        conflict_original_id: item.prop_id("conflict_original_id"),
        source_url: item.prop_str("source_url"),
        author: item.prop_str("author"),
        latitude: item.prop_f64("latitude"),
        longitude: item.prop_f64("longitude"),
        altitude: item.prop_f64("altitude"),
        markup_language,
        order,
        is_pinned: item.prop_bool("is_pinned"),
        encryption_applied: false,
        deleted_time: item.prop_time("deleted_time"),
    })
}

fn build_tag(item: &ParsedJoplinItem) -> Option<Tag> {
    let id = item.prop_id("id")?;
    let now = now_ms();
    let created = item.prop_time("created_time").unwrap_or(now);
    let updated = item.prop_time("updated_time").unwrap_or(created);
    Some(Tag {
        id,
        title: item.title.clone(),
        created_time: created,
        updated_time: updated,
        user_created_time: item.prop_time("user_created_time").unwrap_or(created),
        user_updated_time: item.prop_time("user_updated_time").unwrap_or(updated),
        encryption_applied: false,
    })
}

fn build_note_tag(item: &ParsedJoplinItem) -> Option<NoteTag> {
    let id = item.prop_id("id")?;
    let note_id = item.prop_id("note_id")?;
    let tag_id = item.prop_id("tag_id")?;
    let now = now_ms();
    let created = item.prop_time("created_time").unwrap_or(now);
    let updated = item.prop_time("updated_time").unwrap_or(created);
    Some(NoteTag {
        id,
        note_id,
        tag_id,
        created_time: created,
        updated_time: updated,
        encryption_applied: false,
    })
}

fn build_resource(item: &ParsedJoplinItem) -> Option<Resource> {
    let id = item.prop_id("id")?;
    let now = now_ms();
    let created = item.prop_time("created_time").unwrap_or(now);
    let updated = item.prop_time("updated_time").unwrap_or(created);
    let file_extension = item.prop_str("file_extension").unwrap_or_default();
    let filename = item
        .prop_str("filename")
        .unwrap_or_else(|| item.title.clone());
    let mime = item
        .prop_str("mime")
        .unwrap_or_else(|| crate::store::guess_mime_from_ext(&file_extension).to_string());
    let size = item
        .props
        .get("size")
        .and_then(|s| s.trim().parse::<i64>().ok())
        .unwrap_or(0);

    Some(Resource {
        id,
        title: item.title.clone(),
        mime,
        filename,
        file_extension,
        size,
        sha256: None,
        created_time: created,
        updated_time: updated,
        user_created_time: item.prop_time("user_created_time").unwrap_or(created),
        user_updated_time: item.prop_time("user_updated_time").unwrap_or(updated),
        encryption_applied: false,
        blob_updated_time: item.prop_time("blob_updated_time").or(Some(updated)),
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use tempfile::TempDir;

    #[test]
    fn imports_synthetic_joplin_jex_archive_with_resources_and_tags() {
        let dir = TempDir::new().unwrap();
        let jex_path = dir.path().join("backup.jex");

        let folder_id = JotId::new();
        let note_id = JotId::new();
        let tag_id = JotId::new();
        let note_tag_id = JotId::new();
        let res_id = JotId::new();

        {
            let file = File::create(&jex_path).unwrap();
            let mut builder = tar::Builder::new(file);

            let append_bytes = |b: &mut tar::Builder<File>, name: &str, data: &[u8]| {
                let mut hdr = tar::Header::new_gnu();
                hdr.set_size(data.len() as u64);
                hdr.set_mode(0o644);
                hdr.set_cksum();
                b.append_data(&mut hdr, name, data).unwrap();
            };

            let folder_md = format!(
                "工作笔记\n\nid: {folder_id}\ncreated_time: 2025-01-01T00:00:00.000Z\nupdated_time: 2025-01-01T00:00:00.000Z\nparent_id: \ntype_: 2\n"
            );
            append_bytes(
                &mut builder,
                &format!("{folder_id}.md"),
                folder_md.as_bytes(),
            );

            let note_md = format!(
                "Joplin 迁移测试\n\n这里引用图片：![demo](:/{res_id})\n\nid: {note_id}\nparent_id: {folder_id}\ncreated_time: 2025-01-02T10:00:00.000Z\nupdated_time: 2025-01-03T10:00:00.000Z\nis_todo: 1\ntodo_due: 0\ntodo_completed: 0\ntype_: 1\n"
            );
            append_bytes(&mut builder, &format!("{note_id}.md"), note_md.as_bytes());

            let tag_md = format!(
                "Rust\n\nid: {tag_id}\ncreated_time: 2025-01-02T10:00:00.000Z\nupdated_time: 2025-01-02T10:00:00.000Z\ntype_: 5\n"
            );
            append_bytes(&mut builder, &format!("{tag_id}.md"), tag_md.as_bytes());

            let nt_md = format!(
                "\nid: {note_tag_id}\nnote_id: {note_id}\ntag_id: {tag_id}\ncreated_time: 2025-01-02T10:00:00.000Z\nupdated_time: 2025-01-02T10:00:00.000Z\ntype_: 6\n"
            );
            append_bytes(&mut builder, &format!("{note_tag_id}.md"), nt_md.as_bytes());

            let res_md = format!(
                "demo.png\n\nid: {res_id}\nmime: image/png\nfilename: demo.png\nfile_extension: png\ncreated_time: 2025-01-02T10:00:00.000Z\nupdated_time: 2025-01-02T10:00:00.000Z\ntype_: 4\n"
            );
            append_bytes(&mut builder, &format!("{res_id}.md"), res_md.as_bytes());
            append_bytes(
                &mut builder,
                &format!("resources/{res_id}.png"),
                b"\x89PNG\r\n\x1a\nFAKEPNG",
            );

            builder.finish().unwrap();
        }

        let store = Store::open_in_memory().unwrap();
        let report = import_jex(&store, &jex_path).unwrap();
        assert_eq!(report.folders, 1);
        assert_eq!(report.notes, 1);
        assert_eq!(report.tags, 1);
        assert_eq!(report.note_tags, 1);
        assert_eq!(report.resources, 1);

        let note = store.get_note(note_id).unwrap().unwrap();
        assert_eq!(note.title, "Joplin 迁移测试");
        assert!(note.is_todo);
        assert!(note.body.contains(&format!(":/{res_id}")));

        let tags = store.get_note_tags(note_id).unwrap();
        assert_eq!(tags.len(), 1);
        assert_eq!(tags[0].title, "Rust");

        let (res, blob) = store.read_resource_blob(res_id).unwrap().unwrap();
        assert_eq!(res.mime, "image/png");
        assert_eq!(blob, b"\x89PNG\r\n\x1a\nFAKEPNG");
    }
}
