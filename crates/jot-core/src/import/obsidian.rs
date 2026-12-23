//! Obsidian Vault importer: skips `.obsidian`/`.trash`, parses Front Matter + inline `#tags`,
//! imports vault attachments (`![[file]]` and `![](path)`), and converts `[[WikiLinks]]` into
//! Joplin internal note links `[Label](:/<note_id>#slug)`.

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};

use jot_model::{ImportReport, JotId};

use super::markdown::{import_text_path, TextImportKind};
use crate::store::{NoteUpdate, Store};
use crate::{CoreError, CoreResult};

const OBSIDIAN_IGNORED_DIRS: &[&str] = &[".obsidian", ".trash", ".git"];

/// Imports an Obsidian Vault directory into JotLite.
pub fn import_obsidian_vault(
    store: &Store,
    vault_dir: impl AsRef<Path>,
    target_folder_id: Option<JotId>,
) -> CoreResult<ImportReport> {
    let root = vault_dir.as_ref();
    if !root.is_dir() {
        return Err(CoreError::InvalidInput(format!(
            "Obsidian vault path is not a directory: {}",
            root.display()
        )));
    }
    let canonical_root = std::fs::canonicalize(root).unwrap_or_else(|_| root.to_path_buf());

    // Pass 1: Import all folders and Markdown notes with YAML Front Matter.
    let (mut report, imported_notes) = import_text_path(
        store,
        root,
        target_folder_id,
        TextImportKind::MarkdownFrontMatter,
        OBSIDIAN_IGNORED_DIRS,
    )?;

    // Build lookup index for notes by relative path suffixes (without `.md`, lowercased).
    let mut note_index: HashMap<String, Vec<JotId>> = HashMap::new();
    for (src_path, note) in &imported_notes {
        if let Ok(rel) = src_path.strip_prefix(&canonical_root) {
            let rel_slash = rel.to_string_lossy().replace('\\', "/");
            let without_ext = rel_slash
                .strip_suffix(".md")
                .or_else(|| rel_slash.strip_suffix(".MD"))
                .unwrap_or(&rel_slash);
            let parts: Vec<&str> = without_ext.split('/').collect();
            for start in 0..parts.len() {
                let key = parts[start..].join("/").to_lowercase();
                note_index.entry(key).or_default().push(note.id);
            }
        }
    }

    // Index all non-markdown attachment files in the vault for `![[file.png]]` resolution.
    let mut vault_attachments: HashMap<String, Vec<PathBuf>> = HashMap::new();
    collect_vault_attachments(&canonical_root, &canonical_root, &mut vault_attachments);
    let mut imported_attachment_ids: HashMap<PathBuf, JotId> = HashMap::new();

    // Pass 2: Convert `![[attachment]]`, `[[WikiLinks]]`, relative `.md` links, and extract inline `#tags`.
    for (src_path, note) in &imported_notes {
        let mut new_body = note.body.clone();
        let mut inline_tags: Vec<String> = Vec::new();

        new_body = transform_outside_code(&new_body, |segment| {
            let step1 = convert_wikilinks(
                segment,
                note.id,
                &note_index,
                &vault_attachments,
                store,
                &mut imported_attachment_ids,
                &mut report,
            );
            let step2 = convert_relative_md_links(&step1, src_path, &canonical_root, &note_index);
            extract_inline_tags(&step2, &mut inline_tags);
            step2
        });

        if new_body != note.body {
            let _ = store.update_note(
                note.id,
                NoteUpdate {
                    body: Some(new_body),
                    ..Default::default()
                },
            )?;
        }

        let mut seen = HashSet::new();
        for tag in inline_tags {
            if seen.insert(tag.to_lowercase()) {
                let _ = store.add_tag_to_note(note.id, &tag)?;
                report.note_tags += 1;
            }
        }
    }

    Ok(report)
}

fn collect_vault_attachments(root: &Path, dir: &Path, index: &mut HashMap<String, Vec<PathBuf>>) {
    let Ok(rd) = std::fs::read_dir(dir) else {
        return;
    };
    for entry in rd.flatten() {
        let path = entry.path();
        let name = path.file_name().and_then(|s| s.to_str()).unwrap_or("");
        if path.is_dir() {
            if name.starts_with('.')
                || OBSIDIAN_IGNORED_DIRS
                    .iter()
                    .any(|&ig| ig.eq_ignore_ascii_case(name))
            {
                continue;
            }
            collect_vault_attachments(root, &path, index);
        } else if path.is_file() {
            let ext = path
                .extension()
                .and_then(|s| s.to_str())
                .unwrap_or("")
                .to_ascii_lowercase();
            if matches!(ext.as_str(), "md" | "markdown" | "yml" | "yaml") {
                continue;
            }
            if let Ok(rel) = path.strip_prefix(root) {
                let rel_slash = rel.to_string_lossy().replace('\\', "/");
                let parts: Vec<&str> = rel_slash.split('/').collect();
                for start in 0..parts.len() {
                    let key = parts[start..].join("/").to_lowercase();
                    index.entry(key).or_default().push(path.clone());
                }
            }
        }
    }
}

fn convert_wikilinks(
    text: &str,
    current_note_id: JotId,
    note_index: &HashMap<String, Vec<JotId>>,
    attachments: &HashMap<String, Vec<PathBuf>>,
    store: &Store,
    imported_att: &mut HashMap<PathBuf, JotId>,
    report: &mut ImportReport,
) -> String {
    let bytes = text.as_bytes();
    let mut out = String::with_capacity(text.len());
    let mut i = 0;

    while i < bytes.len() {
        let is_embed =
            bytes[i] == b'!' && i + 2 < bytes.len() && bytes[i + 1] == b'[' && bytes[i + 2] == b'[';
        let is_link = !is_embed && bytes[i] == b'[' && i + 1 < bytes.len() && bytes[i + 1] == b'[';

        if is_embed || is_link {
            let inner_start = if is_embed { i + 3 } else { i + 2 };
            if let Some(close_rel) = text[inner_start..].find("]]") {
                let raw_inner = &text[inner_start..inner_start + close_rel];
                if !raw_inner.contains('\n') && !raw_inner.is_empty() {
                    let (target_raw, alias_opt) = match raw_inner.split_once('|') {
                        Some((t, a)) => (t.trim(), Some(a.trim())),
                        None => (raw_inner.trim(), None),
                    };

                    // First check attachment embed `![[image.png]]` or `![[doc.pdf|desc]]`
                    if is_embed {
                        let att_key = target_raw.to_lowercase();
                        if let Some(paths) = attachments.get(&att_key) {
                            if paths.len() == 1 {
                                let att_path = &paths[0];
                                let res_id = if let Some(&id) = imported_att.get(att_path) {
                                    Some(id)
                                } else if let Ok(data) = std::fs::read(att_path) {
                                    let fname = att_path
                                        .file_name()
                                        .and_then(|s| s.to_str())
                                        .unwrap_or("attachment");
                                    match store.create_resource(fname, "", &data) {
                                        Ok(res) => {
                                            report.resources += 1;
                                            imported_att.insert(att_path.clone(), res.id);
                                            Some(res.id)
                                        }
                                        Err(_) => None,
                                    }
                                } else {
                                    None
                                };
                                if let Some(rid) = res_id {
                                    let alt = alias_opt
                                        .filter(|a| {
                                            !a.chars().all(|c| c.is_ascii_digit() || c == 'x')
                                        })
                                        .unwrap_or(target_raw);
                                    out.push_str(&format!("![{alt}](:/{})", rid.to_hex()));
                                    i = inner_start + close_rel + 2;
                                    continue;
                                }
                            }
                        }
                    }

                    // Otherwise try note wikilink `[[Target#Heading|Alias]]`
                    let (note_part, heading_opt) = match target_raw.split_once('#') {
                        Some((n, h)) => (n.trim(), Some(h.trim())),
                        None => (target_raw, None),
                    };
                    if heading_opt.is_some_and(|h| h.starts_with('^')) {
                        // Block reference; keep as-is
                    } else {
                        let norm = note_part
                            .strip_suffix(".md")
                            .or_else(|| note_part.strip_suffix(".MD"))
                            .unwrap_or(note_part)
                            .to_lowercase();
                        let matched = if norm.is_empty() {
                            Some(current_note_id)
                        } else {
                            note_index.get(&norm).filter(|v| v.len() == 1).map(|v| v[0])
                        };
                        if let Some(target_id) = matched {
                            let label = alias_opt.filter(|a| !a.is_empty()).unwrap_or(target_raw);
                            let anchor = heading_opt
                                .filter(|h| !h.is_empty())
                                .map(|h| format!("#heading-{}", slugify_simple(h)))
                                .unwrap_or_default();
                            out.push_str(&format!("[{label}](:/{}{anchor})", target_id.to_hex()));
                            i = inner_start + close_rel + 2;
                            continue;
                        }
                    }
                }
            }
        }

        let ch = text[i..].chars().next().unwrap();
        out.push(ch);
        i += ch.len_utf8();
    }

    out
}

fn convert_relative_md_links(
    text: &str,
    src_path: &Path,
    vault_root: &Path,
    note_index: &HashMap<String, Vec<JotId>>,
) -> String {
    let base = src_path.parent().unwrap_or(vault_root);
    let bytes = text.as_bytes();
    let mut out = String::with_capacity(text.len());
    let mut i = 0;

    while i < bytes.len() {
        if bytes[i] == b']' && i + 1 < bytes.len() && bytes[i + 1] == b'(' {
            if let Some(close_rel) = text[i + 2..].find(')') {
                let dest = &text[i + 2..i + 2 + close_rel];
                if !dest.contains('\n')
                    && !dest.starts_with("http://")
                    && !dest.starts_with("https://")
                    && !dest.starts_with(":/")
                {
                    let (file_part, frag_part) = match dest.split_once('#') {
                        Some((f, h)) => (f, Some(h)),
                        None => (dest, None),
                    };
                    if file_part.to_ascii_lowercase().ends_with(".md") {
                        let decoded = super::markdown::percent_decode(file_part);
                        let joined = base.join(&decoded);
                        let key = joined
                            .canonicalize()
                            .ok()
                            .and_then(|p| p.strip_prefix(vault_root).ok().map(Path::to_path_buf))
                            .map(|r| {
                                let s = r.to_string_lossy().replace('\\', "/");
                                s.strip_suffix(".md").unwrap_or(&s).to_lowercase()
                            })
                            .unwrap_or_else(|| {
                                decoded
                                    .strip_suffix(".md")
                                    .unwrap_or(&decoded)
                                    .trim_start_matches("./")
                                    .to_lowercase()
                            });
                        if let Some(ids) = note_index.get(&key) {
                            if ids.len() == 1 {
                                let anchor = frag_part
                                    .filter(|h| !h.is_empty())
                                    .map(|h| format!("#heading-{}", slugify_simple(h)))
                                    .unwrap_or_default();
                                out.push_str(&format!("](:/{}{anchor})", ids[0].to_hex()));
                                i = i + 2 + close_rel + 1;
                                continue;
                            }
                        }
                    }
                }
            }
        }
        let ch = text[i..].chars().next().unwrap();
        out.push(ch);
        i += ch.len_utf8();
    }

    out
}

fn extract_inline_tags(text: &str, out: &mut Vec<String>) {
    let chars: Vec<char> = text.chars().collect();
    let mut i = 0;
    while i < chars.len() {
        if chars[i] == '#' {
            let prev_ok = i == 0 || chars[i - 1].is_whitespace();
            if prev_ok && i + 1 < chars.len() {
                let mut j = i + 1;
                while j < chars.len()
                    && (chars[j].is_alphanumeric() || matches!(chars[j], '_' | '-' | '/'))
                {
                    j += 1;
                }
                if j > i + 1 {
                    let tag: String = chars[i + 1..j].iter().collect();
                    // Ignore pure numbers (e.g. `#123`) and Markdown headings (`# Title` has space after `#`)
                    if !tag.chars().all(|c| c.is_ascii_digit()) {
                        out.push(tag);
                    }
                    i = j;
                    continue;
                }
            }
        }
        i += 1;
    }
}

fn transform_outside_code(body: &str, mut f: impl FnMut(&str) -> String) -> String {
    let mut out = String::with_capacity(body.len());
    let mut in_fence = false;
    let mut fence_char = b'`';
    let mut fence_len = 0usize;

    for (idx, line) in body.split('\n').enumerate() {
        if idx > 0 {
            out.push('\n');
        }
        let trimmed = line.trim_start();
        if !in_fence {
            if trimmed.starts_with("```") || trimmed.starts_with("~~~") {
                let b = trimmed.as_bytes()[0];
                fence_char = b;
                fence_len = trimmed.bytes().take_while(|&c| c == b).count();
                in_fence = true;
                out.push_str(line);
                continue;
            }
        } else {
            let count = trimmed.bytes().take_while(|&c| c == fence_char).count();
            if count >= fence_len && trimmed[count..].trim().is_empty() {
                in_fence = false;
            }
            out.push_str(line);
            continue;
        }

        // Skip inline code spans on this line.
        let bytes = line.as_bytes();
        let mut cursor = 0;
        let mut seg_start = 0;
        while cursor < bytes.len() {
            if bytes[cursor] == b'`' {
                let ticks = bytes[cursor..].iter().take_while(|&&b| b == b'`').count();
                let mut j = cursor + ticks;
                let mut closed = None;
                while j < bytes.len() {
                    if bytes[j] == b'`' {
                        let run = bytes[j..].iter().take_while(|&&b| b == b'`').count();
                        if run == ticks {
                            closed = Some(j + run);
                            break;
                        }
                        j += run;
                        continue;
                    }
                    j += 1;
                }
                if let Some(end) = closed {
                    if cursor > seg_start {
                        out.push_str(&f(&line[seg_start..cursor]));
                    }
                    out.push_str(&line[cursor..end]);
                    cursor = end;
                    seg_start = end;
                    continue;
                }
            }
            cursor += 1;
        }
        if seg_start < line.len() {
            out.push_str(&f(&line[seg_start..]));
        }
    }
    out
}

fn slugify_simple(text: &str) -> String {
    let mut base = String::new();
    let mut prev_dash = false;
    for ch in text.trim().chars() {
        if ch.is_alphanumeric() {
            for lower in ch.to_lowercase() {
                base.push(lower);
            }
            prev_dash = false;
        } else if (ch.is_whitespace() || ch == '-' || ch == '_') && !base.is_empty() && !prev_dash {
            base.push('-');
            prev_dash = true;
        }
    }
    base.trim_matches('-').to_string()
}
