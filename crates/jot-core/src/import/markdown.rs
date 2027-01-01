//! Importers for Markdown (`.md`/`.markdown`), Markdown + YAML Front Matter, HTML, and TXT files/directories.

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};

use base64::engine::general_purpose::STANDARD;
use base64::Engine;
use jot_model::{now_ms, ImportReport, JotId, Note, MARKUP_MARKDOWN};

use super::frontmatter::{parse_folder_yml_icon, parse_frontmatter};
use super::html_to_md::{extract_html_title, html_to_markdown};
use crate::store::Store;
use crate::{CoreError, CoreResult};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TextImportKind {
    Markdown,
    MarkdownFrontMatter,
    Html,
    Txt,
}

/// Imports a single Markdown file or recursive directory of Markdown files into JotLite.
pub fn import_markdown(
    store: &Store,
    path: impl AsRef<Path>,
    target_folder_id: Option<JotId>,
) -> CoreResult<ImportReport> {
    import_text_path(
        store,
        path.as_ref(),
        target_folder_id,
        TextImportKind::Markdown,
        &[],
    )
    .map(|(rep, _)| rep)
}

/// Imports Markdown + YAML Front Matter file(s) or recursive directory tree.
pub fn import_markdown_frontmatter(
    store: &Store,
    path: impl AsRef<Path>,
    target_folder_id: Option<JotId>,
) -> CoreResult<ImportReport> {
    import_text_path(
        store,
        path.as_ref(),
        target_folder_id,
        TextImportKind::MarkdownFrontMatter,
        &[],
    )
    .map(|(rep, _)| rep)
}

/// Imports HTML document(s) (`.html` / `.htm`) as Markdown notes with local & data-URI images imported.
pub fn import_html(
    store: &Store,
    path: impl AsRef<Path>,
    target_folder_id: Option<JotId>,
) -> CoreResult<ImportReport> {
    import_text_path(
        store,
        path.as_ref(),
        target_folder_id,
        TextImportKind::Html,
        &[],
    )
    .map(|(rep, _)| rep)
}

/// Imports plain text `.txt` file(s) or directory tree.
pub fn import_txt(
    store: &Store,
    path: impl AsRef<Path>,
    target_folder_id: Option<JotId>,
) -> CoreResult<ImportReport> {
    import_text_path(
        store,
        path.as_ref(),
        target_folder_id,
        TextImportKind::Txt,
        &[],
    )
    .map(|(rep, _)| rep)
}

pub(crate) fn import_text_path(
    store: &Store,
    path: &Path,
    target_folder_id: Option<JotId>,
    kind: TextImportKind,
    ignored_dirs: &[&str],
) -> CoreResult<(ImportReport, HashMap<PathBuf, Note>)> {
    if !path.exists() {
        return Err(CoreError::NotFound(format!(
            "import path does not exist: {}",
            path.display()
        )));
    }

    let mut report = ImportReport::default();
    let mut imported_notes: HashMap<PathBuf, Note> = HashMap::new();
    let mut resource_cache: HashMap<PathBuf, JotId> = HashMap::new();

    if path.is_file() {
        let folder_id = match target_folder_id {
            Some(id) => id,
            None => store.ensure_default_folder()?.id,
        };
        import_single_file(
            store,
            path,
            folder_id,
            kind,
            &mut report,
            &mut imported_notes,
            &mut resource_cache,
        )?;
    } else if path.is_dir() {
        let root_name = path
            .file_name()
            .and_then(|s| s.to_str())
            .filter(|s| !s.is_empty())
            .unwrap_or("Imported");
        let root_folder = store.create_folder(root_name, target_folder_id)?;
        report.folders += 1;

        import_directory_recursive(
            store,
            path,
            root_folder.id,
            kind,
            ignored_dirs,
            &mut report,
            &mut imported_notes,
            &mut resource_cache,
        )?;
    }

    Ok((report, imported_notes))
}

#[allow(clippy::too_many_arguments)]
fn import_directory_recursive(
    store: &Store,
    dir: &Path,
    folder_id: JotId,
    kind: TextImportKind,
    ignored_dirs: &[&str],
    report: &mut ImportReport,
    imported_notes: &mut HashMap<PathBuf, Note>,
    resource_cache: &mut HashMap<PathBuf, JotId>,
) -> CoreResult<()> {
    let mut entries: Vec<PathBuf> = std::fs::read_dir(dir)?
        .filter_map(|e| e.ok().map(|de| de.path()))
        .collect();
    entries.sort();

    // Apply `_folder.yml` icon if present in Front Matter / Obsidian mode.
    if kind == TextImportKind::MarkdownFrontMatter {
        let folder_yml = dir.join("_folder.yml");
        if folder_yml.is_file() {
            if let Ok(raw) = std::fs::read_to_string(&folder_yml) {
                if let Some(icon_json) = parse_folder_yml_icon(&raw) {
                    if let Some(mut folder) = store.get_folder(folder_id)? {
                        folder.icon = Some(icon_json);
                        store.import_folder(&folder)?;
                    }
                }
            }
        }
    }

    for entry in entries {
        let name = entry.file_name().and_then(|s| s.to_str()).unwrap_or("");
        if name.is_empty() {
            continue;
        }
        if entry.is_dir() {
            if name == "_resources"
                || name == "resources"
                || name.starts_with('.')
                || ignored_dirs.iter().any(|&ig| ig.eq_ignore_ascii_case(name))
            {
                continue;
            }
            if !dir_contains_importable_files(&entry, kind, ignored_dirs) {
                continue;
            }
            let sub_folder = store.create_folder(name, Some(folder_id))?;
            report.folders += 1;
            import_directory_recursive(
                store,
                &entry,
                sub_folder.id,
                kind,
                ignored_dirs,
                report,
                imported_notes,
                resource_cache,
            )?;
        } else if entry.is_file() && matches_kind_extension(&entry, kind) {
            import_single_file(
                store,
                &entry,
                folder_id,
                kind,
                report,
                imported_notes,
                resource_cache,
            )?;
        }
    }

    Ok(())
}

fn matches_kind_extension(path: &Path, kind: TextImportKind) -> bool {
    let ext = path
        .extension()
        .and_then(|s| s.to_str())
        .unwrap_or("")
        .to_ascii_lowercase();
    match kind {
        TextImportKind::Markdown | TextImportKind::MarkdownFrontMatter => {
            matches!(ext.as_str(), "md" | "markdown" | "txt" | "html" | "htm")
        }
        TextImportKind::Html => matches!(ext.as_str(), "html" | "htm"),
        TextImportKind::Txt => ext == "txt",
    }
}

fn dir_contains_importable_files(dir: &Path, kind: TextImportKind, ignored_dirs: &[&str]) -> bool {
    let Ok(rd) = std::fs::read_dir(dir) else {
        return false;
    };
    for entry in rd.flatten() {
        let p = entry.path();
        let name = p.file_name().and_then(|s| s.to_str()).unwrap_or("");
        if p.is_file() && matches_kind_extension(&p, kind) {
            return true;
        }
        if p.is_dir()
            && name != "_resources"
            && name != "resources"
            && !name.starts_with('.')
            && !ignored_dirs.iter().any(|&ig| ig.eq_ignore_ascii_case(name))
            && dir_contains_importable_files(&p, kind, ignored_dirs)
        {
            return true;
        }
    }
    false
}

fn import_single_file(
    store: &Store,
    file_path: &Path,
    folder_id: JotId,
    kind: TextImportKind,
    report: &mut ImportReport,
    imported_notes: &mut HashMap<PathBuf, Note>,
    resource_cache: &mut HashMap<PathBuf, JotId>,
) -> CoreResult<()> {
    let raw_bytes = std::fs::read(file_path)?;
    let raw_text = String::from_utf8_lossy(&raw_bytes)
        .trim_start_matches('\u{feff}')
        .to_string();

    let ext = file_path
        .extension()
        .and_then(|s| s.to_str())
        .unwrap_or("")
        .to_ascii_lowercase();
    let default_title = file_path
        .file_stem()
        .and_then(|s| s.to_str())
        .unwrap_or("Untitled")
        .to_string();
    let base_dir = file_path.parent().unwrap_or_else(|| Path::new("."));

    let now = now_ms();
    let mut note = Note {
        id: JotId::new(),
        parent_id: Some(folder_id),
        title: default_title.clone(),
        body: String::new(),
        created_time: now,
        updated_time: now,
        user_created_time: now,
        user_updated_time: now,
        is_todo: false,
        todo_due: None,
        todo_completed: None,
        is_conflict: false,
        conflict_original_id: None,
        source_url: None,
        author: None,
        latitude: None,
        longitude: None,
        altitude: None,
        markup_language: MARKUP_MARKDOWN,
        order: 0.0,
        is_pinned: false,
        encryption_applied: false,
        deleted_time: None,
    };

    let mut tags_to_add: Vec<String> = Vec::new();

    if kind == TextImportKind::Html || matches!(ext.as_str(), "html" | "htm") {
        if let Some(html_title) = extract_html_title(&raw_text) {
            note.title = html_title;
        }
        let md = html_to_markdown(&raw_text);
        note.body = import_local_and_data_links(store, &md, base_dir, report, resource_cache)?;
    } else if kind == TextImportKind::Txt {
        note.body = raw_text.replace("\r\n", "\n");
    } else if kind == TextImportKind::MarkdownFrontMatter {
        let (meta, body_after_fm) = parse_frontmatter(&raw_text);
        if let Some(t) = meta.title {
            note.title = t;
        }
        if let Some(ct) = meta.created_time {
            note.created_time = ct;
            note.user_created_time = ct;
        }
        if let Some(ut) = meta.updated_time {
            note.updated_time = ut;
            note.user_updated_time = ut;
        }
        note.source_url = meta.source_url;
        note.author = meta.author;
        note.latitude = meta.latitude;
        note.longitude = meta.longitude;
        note.altitude = meta.altitude;
        note.is_todo = meta.is_todo;
        note.todo_completed = meta.todo_completed;
        note.todo_due = meta.todo_due;
        tags_to_add = meta.tags;
        note.body =
            import_local_and_data_links(store, &body_after_fm, base_dir, report, resource_cache)?;
    } else {
        let normalized = raw_text.replace("\r\n", "\n");
        let (derived_title, cleaned_body) = split_leading_h1(&normalized, &default_title);
        note.title = derived_title;
        note.body =
            import_local_and_data_links(store, &cleaned_body, base_dir, report, resource_cache)?;
    }

    store.import_note(&note)?;
    report.notes += 1;

    let mut seen_tags = HashSet::new();
    for tag in tags_to_add {
        let key = tag.to_lowercase();
        if seen_tags.insert(key) {
            let _ = store.add_tag_to_note(note.id, &tag)?;
            report.note_tags += 1;
        }
    }

    let canonical = std::fs::canonicalize(file_path).unwrap_or_else(|_| file_path.to_path_buf());
    imported_notes.insert(canonical, note);
    Ok(())
}

fn split_leading_h1(body: &str, fallback_title: &str) -> (String, String) {
    let mut lines = body.lines();
    if let Some(first) = lines.next() {
        if let Some(rest) = first.strip_prefix("# ") {
            let title = rest.trim();
            if !title.is_empty() {
                let remaining = body[first.len()..].trim_start_matches('\n').to_string();
                return (title.to_string(), remaining);
            }
        }
    }
    (fallback_title.to_string(), body.to_string())
}

/// Scans Markdown link/image destinations `](...)` and imports referenced local files or `data:` URIs as Resources.
pub(crate) fn import_local_and_data_links(
    store: &Store,
    body: &str,
    base_dir: &Path,
    report: &mut ImportReport,
    cache: &mut HashMap<PathBuf, JotId>,
) -> CoreResult<String> {
    let mut out = String::with_capacity(body.len());
    let bytes = body.as_bytes();
    let mut i = 0;

    while i < bytes.len() {
        if bytes[i] == b']' && i + 1 < bytes.len() && bytes[i + 1] == b'(' {
            if let Some(close_rel) = body[i + 2..].find(')') {
                let dest_raw = &body[i + 2..i + 2 + close_rel];
                if !dest_raw.contains('\n') {
                    // Separate optional title: `(path "title")`
                    let (url_part, suffix_part) = split_md_dest_and_title(dest_raw);
                    let trimmed_url = url_part.trim().trim_matches(['<', '>']);
                    if let Some(res_id) =
                        try_import_link_resource(store, trimmed_url, base_dir, report, cache)?
                    {
                        out.push_str("](:/");
                        out.push_str(&res_id.to_hex());
                        out.push_str(suffix_part);
                        out.push(')');
                        i = i + 2 + close_rel + 1;
                        continue;
                    }
                }
            }
        }
        let ch = body[i..].chars().next().unwrap();
        out.push(ch);
        i += ch.len_utf8();
    }

    Ok(out)
}

fn split_md_dest_and_title(dest: &str) -> (&str, &str) {
    let trimmed = dest.trim();
    if let Some(q) = trimmed.find(" \"") {
        (&trimmed[..q], &trimmed[q..])
    } else if let Some(q) = trimmed.find(" '") {
        (&trimmed[..q], &trimmed[q..])
    } else {
        (trimmed, "")
    }
}

fn try_import_link_resource(
    store: &Store,
    url: &str,
    base_dir: &Path,
    report: &mut ImportReport,
    cache: &mut HashMap<PathBuf, JotId>,
) -> CoreResult<Option<JotId>> {
    if url.is_empty()
        || url.starts_with("http://")
        || url.starts_with("https://")
        || url.starts_with("mailto:")
        || url.starts_with(":/")
        || url.starts_with("jot://")
        || url.starts_with('#')
    {
        return Ok(None);
    }

    // Handle inline data URI: `data:<mime>;base64,<payload>`
    if let Some(rest) = url.strip_prefix("data:") {
        if let Some((header, b64)) = rest.split_once(',') {
            if header.to_ascii_lowercase().ends_with(";base64") {
                let mime = header
                    .split(';')
                    .next()
                    .unwrap_or("application/octet-stream")
                    .trim();
                let clean_b64: String = b64.chars().filter(|c| !c.is_whitespace()).collect();
                if let Ok(bytes) = STANDARD.decode(&clean_b64) {
                    let ext = ext_from_mime(mime);
                    let fname = format!("embedded.{ext}");
                    let res = store.create_resource(&fname, mime, &bytes)?;
                    report.resources += 1;
                    return Ok(Some(res.id));
                }
            }
        }
        return Ok(None);
    }

    // Skip relative `.md` links (those are note links, not binary attachments).
    let path_no_frag = url.split('#').next().unwrap_or(url);
    let path_no_query = path_no_frag.split('?').next().unwrap_or(path_no_frag);
    if path_no_query.to_ascii_lowercase().ends_with(".md")
        || path_no_query.to_ascii_lowercase().ends_with(".markdown")
    {
        return Ok(None);
    }

    let decoded = percent_decode(path_no_query);
    let candidate = base_dir.join(&decoded);
    if !candidate.is_file() {
        return Ok(None);
    }
    let canonical = std::fs::canonicalize(&candidate).unwrap_or(candidate);
    if let Some(&existing_id) = cache.get(&canonical) {
        return Ok(Some(existing_id));
    }

    let data = std::fs::read(&canonical)?;
    let filename = canonical
        .file_name()
        .and_then(|s| s.to_str())
        .unwrap_or("attachment");
    let res = store.create_resource(filename, "", &data)?;
    report.resources += 1;
    cache.insert(canonical, res.id);
    Ok(Some(res.id))
}

pub(crate) fn percent_decode(input: &str) -> String {
    let bytes = input.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'%' && i + 2 < bytes.len() {
            if let Ok(hex_str) = std::str::from_utf8(&bytes[i + 1..i + 3]) {
                if let Ok(val) = u8::from_str_radix(hex_str, 16) {
                    out.push(val);
                    i += 3;
                    continue;
                }
            }
        }
        out.push(bytes[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).to_string()
}

pub(crate) fn ext_from_mime(mime: &str) -> &'static str {
    match mime.to_ascii_lowercase().as_str() {
        "image/png" => "png",
        "image/jpeg" | "image/jpg" => "jpg",
        "image/gif" => "gif",
        "image/webp" => "webp",
        "image/svg+xml" => "svg",
        "application/pdf" => "pdf",
        "audio/mpeg" => "mp3",
        "audio/wav" => "wav",
        "video/mp4" => "mp4",
        "text/plain" => "txt",
        _ => "bin",
    }
}
