//! Markdown and Markdown + YAML Front Matter exporters (single note, notebook, or full vault).

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::str::FromStr;

use jot_model::{ExportReport, Folder, JotId, Note};

use super::{build_folder_rel_path, format_rfc3339_secs, sanitize_filename, unique_path_with_ext};
use crate::store::Store;
use crate::{CoreError, CoreResult};

/// Exports a single note to `<output_dir>/<title>.md`, copying referenced `:/<id>`
/// resources into `<output_dir>/_resources/`.
pub fn export_note_markdown(
    store: &Store,
    note_id: JotId,
    output_dir: impl AsRef<Path>,
) -> CoreResult<ExportReport> {
    export_note_md_impl(store, note_id, output_dir.as_ref(), false)
}

/// Exports a single note as Markdown + Joplin YAML Front Matter.
pub fn export_note_markdown_frontmatter(
    store: &Store,
    note_id: JotId,
    output_dir: impl AsRef<Path>,
) -> CoreResult<ExportReport> {
    export_note_md_impl(store, note_id, output_dir.as_ref(), true)
}

fn export_note_md_impl(
    store: &Store,
    note_id: JotId,
    out_root: &Path,
    with_frontmatter: bool,
) -> CoreResult<ExportReport> {
    let note = store
        .get_note(note_id)?
        .ok_or_else(|| CoreError::NotFound(format!("note {note_id}")))?;
    std::fs::create_dir_all(out_root)?;

    let mut exported_resources = HashMap::new();
    let rewritten_body =
        rewrite_and_copy_resources(store, &note.body, out_root, 0, &mut exported_resources)?;

    let stem = sanitize_filename(&note.title, "untitled");
    let mut target = out_root.join(format!("{stem}.md"));
    if target.exists() {
        target = out_root.join(format!("{stem}-{}.md", &note.id.to_hex()[..6]));
    }
    let content = if with_frontmatter {
        let mut tags: Vec<String> = store
            .get_note_tags(note.id)?
            .into_iter()
            .map(|t| t.title)
            .collect();
        tags.sort();
        format_frontmatter_markdown(&note, &rewritten_body, &tags)
    } else {
        format_exported_markdown(&note, &rewritten_body)
    };
    std::fs::write(&target, content)?;

    Ok(ExportReport {
        notes: 1,
        resources: exported_resources.len(),
        output_dir: out_root.to_string_lossy().to_string(),
    })
}

/// Exports all non-trashed notes (optionally filtered to a single folder subtree) into `output_dir`.
pub fn export_all_markdown(
    store: &Store,
    output_dir: impl AsRef<Path>,
    only_folder_id: Option<JotId>,
) -> CoreResult<ExportReport> {
    export_all_md_impl(store, output_dir.as_ref(), only_folder_id, false)
}

/// Exports all non-trashed notes (or a single notebook subtree) as Markdown + Joplin YAML Front Matter.
pub fn export_all_markdown_frontmatter(
    store: &Store,
    output_dir: impl AsRef<Path>,
    only_folder_id: Option<JotId>,
) -> CoreResult<ExportReport> {
    export_all_md_impl(store, output_dir.as_ref(), only_folder_id, true)
}

fn export_all_md_impl(
    store: &Store,
    out_root: &Path,
    only_folder_id: Option<JotId>,
    with_frontmatter: bool,
) -> CoreResult<ExportReport> {
    std::fs::create_dir_all(out_root)?;

    let folders = store.list_all_folders_full()?;
    let notes = store.list_all_notes_full()?;
    let folder_map: HashMap<JotId, &Folder> = folders.iter().map(|f| (f.id, f)).collect();

    // Build note -> sorted tag titles map if front matter is enabled.
    let note_tag_titles: HashMap<JotId, Vec<String>> = if with_frontmatter {
        let tag_map: HashMap<JotId, String> = store
            .list_all_tags_full()?
            .into_iter()
            .map(|t| (t.id, t.title))
            .collect();
        let mut by_note: HashMap<JotId, Vec<String>> = HashMap::new();
        for nt in store.list_all_note_tags_full()? {
            if let Some(title) = tag_map.get(&nt.tag_id) {
                by_note.entry(nt.note_id).or_default().push(title.clone());
            }
        }
        for v in by_note.values_mut() {
            v.sort();
            v.dedup();
        }
        by_note
    } else {
        HashMap::new()
    };

    let allowed_folders: Option<HashSet<JotId>> = only_folder_id.map(|root| {
        let mut set = HashSet::new();
        set.insert(root);
        let mut changed = true;
        while changed {
            changed = false;
            for f in &folders {
                if let Some(pid) = f.parent_id {
                    if set.contains(&pid) && set.insert(f.id) {
                        changed = true;
                    }
                }
            }
        }
        set
    });

    // Write `_folder.yml` for folders with icons when exporting Front Matter.
    if with_frontmatter {
        for f in &folders {
            if let Some(ref allowed) = allowed_folders {
                if !allowed.contains(&f.id) {
                    continue;
                }
            }
            if let Some(ref icon_json) = f.icon {
                if let Some(yml) = serialize_folder_icon_yml(icon_json) {
                    let dir = out_root.join(build_folder_rel_path(Some(f.id), &folder_map));
                    std::fs::create_dir_all(&dir)?;
                    std::fs::write(dir.join("_folder.yml"), yml)?;
                }
            }
        }
    }

    let mut exported_resources: HashMap<JotId, String> = HashMap::new();
    let mut used_paths: HashSet<PathBuf> = HashSet::new();
    let mut note_count = 0usize;

    for note in &notes {
        if let Some(ref allowed) = allowed_folders {
            match note.parent_id {
                Some(pid) if allowed.contains(&pid) => {}
                _ => continue,
            }
        }

        let rel_dir = build_folder_rel_path(note.parent_id, &folder_map);
        let depth = rel_dir.components().count();
        let target_dir = out_root.join(&rel_dir);
        std::fs::create_dir_all(&target_dir)?;

        let rewritten_body = rewrite_and_copy_resources(
            store,
            &note.body,
            out_root,
            depth,
            &mut exported_resources,
        )?;

        let base = sanitize_filename(&note.title, "untitled");
        let target_file = unique_path_with_ext(&target_dir, &base, "md", &mut used_paths);
        let content = if with_frontmatter {
            let tags = note_tag_titles
                .get(&note.id)
                .map(Vec::as_slice)
                .unwrap_or(&[]);
            format_frontmatter_markdown(note, &rewritten_body, tags)
        } else {
            format_exported_markdown(note, &rewritten_body)
        };
        std::fs::write(&target_file, content)?;
        note_count += 1;
    }

    Ok(ExportReport {
        notes: note_count,
        resources: exported_resources.len(),
        output_dir: out_root.to_string_lossy().to_string(),
    })
}

fn format_exported_markdown(note: &Note, body: &str) -> String {
    let trimmed_title = note.title.trim();
    if trimmed_title.is_empty() || body.trim_start().starts_with("# ") {
        body.to_string()
    } else if body.is_empty() {
        format!("# {trimmed_title}\n")
    } else {
        format!("# {trimmed_title}\n\n{body}\n")
    }
}

/// Formats YAML Front Matter following official Joplin `frontMatter.ts` field order:
/// `title`, `updated`, `created`, `source`, `author`, `latitude`, `longitude`, `altitude`,
/// `completed?`, `due`, `tags`.
fn format_frontmatter_markdown(note: &Note, body: &str, tags: &[String]) -> String {
    let mut fm = String::from("---\n");
    if !note.title.is_empty() {
        fm.push_str(&format!("title: {}\n", yaml_scalar(&note.title)));
    }
    if note.user_updated_time > 0 {
        fm.push_str(&format!(
            "updated: {}\n",
            format_rfc3339_secs(note.user_updated_time)
        ));
    }
    if note.user_created_time > 0 {
        fm.push_str(&format!(
            "created: {}\n",
            format_rfc3339_secs(note.user_created_time)
        ));
    }
    if let Some(ref src) = note.source_url {
        if !src.is_empty() {
            fm.push_str(&format!("source: {}\n", yaml_scalar(src)));
        }
    }
    if let Some(ref author) = note.author {
        if !author.is_empty() {
            fm.push_str(&format!("author: {}\n", yaml_scalar(author)));
        }
    }
    if note.latitude.unwrap_or(0.0) != 0.0
        || note.longitude.unwrap_or(0.0) != 0.0
        || note.altitude.unwrap_or(0.0) != 0.0
    {
        fm.push_str(&format!("latitude: {}\n", note.latitude.unwrap_or(0.0)));
        fm.push_str(&format!("longitude: {}\n", note.longitude.unwrap_or(0.0)));
        fm.push_str(&format!("altitude: {}\n", note.altitude.unwrap_or(0.0)));
    }
    if note.is_todo {
        fm.push_str(&format!(
            "completed?: {}\n",
            if note.todo_completed.is_some() {
                "yes"
            } else {
                "no"
            }
        ));
    }
    if let Some(due) = note.todo_due {
        if due > 0 {
            fm.push_str(&format!("due: {}\n", format_rfc3339_secs(due)));
        }
    }
    if !tags.is_empty() {
        fm.push_str("tags:\n");
        for tag in tags {
            fm.push_str(&format!("  - {}\n", yaml_scalar(tag)));
        }
    }
    fm.push_str("---\n\n");
    fm.push_str(body);
    if !fm.ends_with('\n') {
        fm.push('\n');
    }
    fm
}

fn yaml_scalar(s: &str) -> String {
    let needs_quote = s.is_empty()
        || s.starts_with([
            ' ', '-', '?', ':', '[', ']', '{', '}', '#', '&', '*', '!', '|', '>', '\'', '"', '%',
            '@', '`',
        ])
        || s.ends_with(' ')
        || s.contains(": ")
        || s.contains(" #")
        || s.contains('\n')
        || s.contains('\r');
    if needs_quote {
        let escaped = s
            .replace('\\', "\\\\")
            .replace('"', "\\\"")
            .replace('\n', "\\n");
        format!("\"{escaped}\"")
    } else {
        s.to_string()
    }
}

fn serialize_folder_icon_yml(icon_json: &str) -> Option<String> {
    let v: serde_json::Value = serde_json::from_str(icon_json).ok()?;
    let ty = v.get("type")?.as_i64()?;
    match ty {
        1 => {
            let emoji = v.get("emoji")?.as_str()?;
            if emoji.is_empty() {
                return None;
            }
            Some(format!(
                "icon:\n  type: emoji\n  emoji: {}\n",
                yaml_scalar(emoji)
            ))
        }
        3 => {
            let name = v.get("name")?.as_str()?;
            if name.is_empty() {
                return None;
            }
            Some(format!(
                "icon:\n  type: fontawesome\n  name: {}\n",
                yaml_scalar(name)
            ))
        }
        2 => {
            let dataurl = v.get("dataUrl")?.as_str()?;
            if dataurl.is_empty() {
                return None;
            }
            Some(format!(
                "icon:\n  type: dataurl\n  dataurl: {}\n",
                yaml_scalar(dataurl)
            ))
        }
        _ => None,
    }
}

pub(crate) fn rewrite_and_copy_resources(
    store: &Store,
    body: &str,
    out_root: &Path,
    depth: usize,
    exported: &mut HashMap<JotId, String>,
) -> CoreResult<String> {
    let mut out = String::with_capacity(body.len());
    let bytes = body.as_bytes();
    let mut i = 0;

    while i < bytes.len() {
        if bytes[i] == b'(' && i + 3 < bytes.len() && bytes[i + 1] == b':' && bytes[i + 2] == b'/' {
            let start = i + 3;
            let mut end = start;
            while end < bytes.len() && (bytes[end].is_ascii_hexdigit() || bytes[end] == b'-') {
                end += 1;
            }
            let candidate = &body[start..end];
            if let Ok(res_id) = JotId::from_str(candidate) {
                if let Some(rel_name) = ensure_exported_resource(store, res_id, out_root, exported)?
                {
                    let prefix = if depth == 0 {
                        "./_resources/".to_string()
                    } else {
                        format!("{}_resources/", "../".repeat(depth))
                    };
                    out.push('(');
                    out.push_str(&prefix);
                    out.push_str(&rel_name);
                    i = end;
                    continue;
                }
            }
        }
        let ch = body[i..].chars().next().unwrap();
        out.push(ch);
        i += ch.len_utf8();
    }

    Ok(out)
}

pub(crate) fn ensure_exported_resource(
    store: &Store,
    res_id: JotId,
    out_root: &Path,
    exported: &mut HashMap<JotId, String>,
) -> CoreResult<Option<String>> {
    if let Some(existing) = exported.get(&res_id) {
        return Ok(Some(existing.clone()));
    }
    let Some((res, data)) = store.read_resource_blob(res_id)? else {
        return Ok(None);
    };

    let res_dir = out_root.join("_resources");
    std::fs::create_dir_all(&res_dir)?;

    let ext = if res.file_extension.is_empty() {
        String::new()
    } else {
        format!(".{}", sanitize_filename(&res.file_extension, "bin"))
    };
    let stem = sanitize_filename(
        Path::new(&res.filename)
            .file_stem()
            .and_then(|s| s.to_str())
            .unwrap_or(&res.title),
        &res_id.to_hex()[..8],
    );
    let out_name = format!("{stem}-{}{ext}", &res_id.to_hex()[..8]);
    std::fs::write(res_dir.join(&out_name), data)?;
    exported.insert(res_id, out_name.clone());
    Ok(Some(out_name))
}
