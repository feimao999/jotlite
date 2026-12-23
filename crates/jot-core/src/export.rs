//! Markdown export for single notes or full nested notebook hierarchies + attachments.

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::str::FromStr;

use jot_model::{ExportReport, Folder, JotId, Note};

use crate::store::Store;
use crate::{CoreError, CoreResult};

/// Exports a single note to `<output_dir>/<title>.md`, copying any referenced `:/<id>`
/// resources into `<output_dir>/_resources/` and rewriting links to relative paths.
pub fn export_note_markdown(
    store: &Store,
    note_id: JotId,
    output_dir: impl AsRef<Path>,
) -> CoreResult<ExportReport> {
    let note = store
        .get_note(note_id)?
        .ok_or_else(|| CoreError::NotFound(format!("note {note_id}")))?;
    let out_root = output_dir.as_ref();
    std::fs::create_dir_all(out_root)?;

    let mut exported_resources = HashMap::new();
    let rewritten_body =
        rewrite_and_copy_resources(store, &note.body, out_root, 0, &mut exported_resources)?;

    let filename = format!("{}.md", sanitize_filename(&note.title, "untitled"));
    let target = out_root.join(filename);
    let content = format_exported_markdown(&note, &rewritten_body);
    std::fs::write(&target, content)?;

    Ok(ExportReport {
        notes: 1,
        resources: exported_resources.len(),
        output_dir: out_root.to_string_lossy().to_string(),
    })
}

/// Exports all non-trashed notes (optionally filtered to a single folder subtree) into `output_dir`,
/// recreating the notebook directory hierarchy and copying attachments into `_resources/`.
pub fn export_all_markdown(
    store: &Store,
    output_dir: impl AsRef<Path>,
    only_folder_id: Option<JotId>,
) -> CoreResult<ExportReport> {
    let out_root = output_dir.as_ref();
    std::fs::create_dir_all(out_root)?;

    let folders = store.list_all_folders_full()?;
    let notes = store.list_all_notes_full()?;

    let folder_map: HashMap<JotId, &Folder> = folders.iter().map(|f| (f.id, f)).collect();

    // If filtering by a specific folder, compute all descendant folder IDs.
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
        let target_file = unique_md_path(&target_dir, &base, &mut used_paths);
        let content = format_exported_markdown(note, &rewritten_body);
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

fn build_folder_rel_path(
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

fn unique_md_path(dir: &Path, base: &str, used: &mut HashSet<PathBuf>) -> PathBuf {
    let first = dir.join(format!("{base}.md"));
    if used.insert(first.clone()) {
        return first;
    }
    for n in 2..10_000 {
        let cand = dir.join(format!("{base}-{n}.md"));
        if used.insert(cand.clone()) {
            return cand;
        }
    }
    dir.join(format!("{base}-{}.md", JotId::new().to_hex()))
}

fn rewrite_and_copy_resources(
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

fn ensure_exported_resource(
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

fn sanitize_filename(raw: &str, fallback: &str) -> String {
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

#[cfg(test)]
mod tests {
    use super::*;
    use tempfile::TempDir;

    #[test]
    fn exports_nested_notebooks_and_rewrites_resource_links() {
        let store = Store::open_in_memory().unwrap();
        let root = store.create_folder("技术", None).unwrap();
        let sub = store.create_folder("Rust", Some(root.id)).unwrap();
        let res = store
            .create_resource("diagram.png", "image/png", b"PNGDATA")
            .unwrap();
        store
            .create_note(
                Some(sub.id),
                "内存优化",
                format!("架构图：\n\n![图](:/{})", res.id),
            )
            .unwrap();

        let out_dir = TempDir::new().unwrap();
        let report = export_all_markdown(&store, out_dir.path(), None).unwrap();
        assert_eq!(report.notes, 1);
        assert_eq!(report.resources, 1);

        let md_path = out_dir.path().join("技术").join("Rust").join("内存优化.md");
        let md_text = std::fs::read_to_string(md_path).unwrap();
        assert!(md_text.contains("# 内存优化"));
        assert!(md_text.contains("../../_resources/diagram-"));
    }
}
