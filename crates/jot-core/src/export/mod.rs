//! Full Joplin-compatible exporters: Markdown, Markdown + YAML Front Matter,
//! Joplin RAW Directory, Joplin `.jex` archive, and HTML (single self-contained file & directory).

pub mod html;
pub mod jex;
pub mod md;
pub mod raw;

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};

use chrono::{DateTime, SecondsFormat, Utc};
use jot_model::{Folder, JotId, Note, NoteTag, Resource, Tag};
use serde::{Deserialize, Serialize};

use crate::store::Store;
use crate::{CoreError, CoreResult};

pub use html::{export_html_dir, export_html_file};
pub use jex::export_jex;
pub use md::{
    export_all_markdown, export_all_markdown_frontmatter, export_note_markdown,
    export_note_markdown_frontmatter,
};
pub use raw::export_raw_dir;

/// Scope for exporting data: whole vault, a notebook subtree, or a single note.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub enum ExportScope {
    All,
    Folder(JotId),
    Note(JotId),
}

pub(crate) struct ScopedExportData {
    pub folders: Vec<Folder>,
    pub notes: Vec<Note>,
    pub tags: Vec<Tag>,
    pub note_tags: Vec<NoteTag>,
    pub resources: Vec<Resource>,
}

/// Collects all entities matching `scope` (only referenced tags & resources when scoped).
pub(crate) fn collect_scoped_data(
    store: &Store,
    scope: ExportScope,
) -> CoreResult<ScopedExportData> {
    let all_folders = store.list_all_folders_full()?;
    let all_notes = store.list_all_notes_full()?;
    let all_tags = store.list_all_tags_full()?;
    let all_note_tags = store.list_all_note_tags_full()?;
    let all_resources = store.list_resources()?;

    match scope {
        ExportScope::All => Ok(ScopedExportData {
            folders: all_folders,
            notes: all_notes,
            tags: all_tags,
            note_tags: all_note_tags,
            resources: all_resources,
        }),
        ExportScope::Folder(root_id) => {
            let mut allowed_folders = HashSet::new();
            allowed_folders.insert(root_id);
            let mut changed = true;
            while changed {
                changed = false;
                for f in &all_folders {
                    if let Some(pid) = f.parent_id {
                        if allowed_folders.contains(&pid) && allowed_folders.insert(f.id) {
                            changed = true;
                        }
                    }
                }
            }

            let folders: Vec<Folder> = all_folders
                .into_iter()
                .filter(|f| allowed_folders.contains(&f.id))
                .collect();
            let notes: Vec<Note> = all_notes
                .into_iter()
                .filter(|n| {
                    n.parent_id
                        .is_some_and(|pid| allowed_folders.contains(&pid))
                })
                .collect();
            filter_related(folders, notes, all_tags, all_note_tags, all_resources)
        }
        ExportScope::Note(note_id) => {
            let note = store
                .get_note(note_id)?
                .ok_or_else(|| CoreError::NotFound(format!("note {note_id}")))?;
            let folder_map: HashMap<JotId, Folder> =
                all_folders.into_iter().map(|f| (f.id, f)).collect();
            let mut folders = Vec::new();
            let mut cur = note.parent_id;
            let mut seen = HashSet::new();
            while let Some(fid) = cur {
                if !seen.insert(fid) {
                    break;
                }
                if let Some(f) = folder_map.get(&fid) {
                    folders.push(f.clone());
                    cur = f.parent_id;
                } else {
                    break;
                }
            }
            folders.reverse();
            filter_related(folders, vec![note], all_tags, all_note_tags, all_resources)
        }
    }
}

fn filter_related(
    folders: Vec<Folder>,
    notes: Vec<Note>,
    all_tags: Vec<Tag>,
    all_note_tags: Vec<NoteTag>,
    all_resources: Vec<Resource>,
) -> CoreResult<ScopedExportData> {
    let note_ids: HashSet<JotId> = notes.iter().map(|n| n.id).collect();
    let note_tags: Vec<NoteTag> = all_note_tags
        .into_iter()
        .filter(|nt| note_ids.contains(&nt.note_id))
        .collect();
    let used_tag_ids: HashSet<JotId> = note_tags.iter().map(|nt| nt.tag_id).collect();
    let tags: Vec<Tag> = all_tags
        .into_iter()
        .filter(|t| used_tag_ids.contains(&t.id))
        .collect();

    let mut used_res_ids: HashSet<JotId> = HashSet::new();
    for note in &notes {
        for rid in jot_model::extract_joplin_link_ids(&note.body) {
            used_res_ids.insert(rid);
        }
    }
    let resources: Vec<Resource> = all_resources
        .into_iter()
        .filter(|r| used_res_ids.contains(&r.id))
        .collect();

    Ok(ScopedExportData {
        folders,
        notes,
        tags,
        note_tags,
        resources,
    })
}

pub(crate) fn format_rfc3339_ms(ms: i64) -> String {
    DateTime::<Utc>::from_timestamp_millis(ms)
        .unwrap_or_else(Utc::now)
        .to_rfc3339_opts(SecondsFormat::Millis, true)
}

pub(crate) fn format_rfc3339_secs(ms: i64) -> String {
    DateTime::<Utc>::from_timestamp_millis(ms)
        .unwrap_or_else(Utc::now)
        .to_rfc3339_opts(SecondsFormat::Secs, true)
}

pub(crate) fn build_folder_rel_path(
    folder_id: Option<JotId>,
    folder_map: &HashMap<JotId, &Folder>,
) -> PathBuf {
    let mut parts = Vec::new();
    let mut cur = folder_id;
    let mut seen = HashSet::new();
    while let Some(id) = cur {
        if !seen.insert(id) {
            break;
        }
        if let Some(folder) = folder_map.get(&id) {
            parts.push(sanitize_filename(&folder.title, "notebook"));
            cur = folder.parent_id;
        } else {
            break;
        }
    }
    parts.reverse();
    let mut path = PathBuf::new();
    for p in parts {
        path.push(p);
    }
    path
}

pub(crate) fn unique_path_with_ext(
    dir: &Path,
    base: &str,
    ext: &str,
    used: &mut HashSet<PathBuf>,
) -> PathBuf {
    let first = dir.join(format!("{base}.{ext}"));
    if used.insert(first.clone()) {
        return first;
    }
    for n in 2..10_000 {
        let cand = dir.join(format!("{base}-{n}.{ext}"));
        if used.insert(cand.clone()) {
            return cand;
        }
    }
    dir.join(format!("{base}-{}.{ext}", JotId::new().to_hex()))
}

pub(crate) fn sanitize_filename(raw: &str, fallback: &str) -> String {
    let cleaned: String = raw
        .trim()
        .chars()
        .map(|c| match c {
            '/' | '\\' | ':' | '*' | '?' | '"' | '<' | '>' | '|' | '\n' | '\r' => '_',
            other => other,
        })
        .collect();
    let trimmed = cleaned.trim_matches(['.', ' ']);
    if trimmed.is_empty() {
        fallback.to_string()
    } else {
        trimmed.chars().take(80).collect()
    }
}
