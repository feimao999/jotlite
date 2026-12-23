//! HTML exporters:
//! - Single self-contained HTML file (with images/attachments embedded as `data:<mime>;base64,...`)
//! - HTML directory (preserving notebook folder tree + `_resources/` + `index.html`)

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::str::FromStr;

use base64::engine::general_purpose::STANDARD;
use base64::Engine;
use jot_model::{ExportReport, Folder, JotId};

use super::md::ensure_exported_resource;
use super::{
    build_folder_rel_path, collect_scoped_data, sanitize_filename, unique_path_with_ext,
    ExportScope,
};
use crate::render::{render_markdown_with_options, MarkdownRenderOptions};
use crate::store::Store;
use crate::{CoreError, CoreResult};

const EXPORT_HTML_CSS: &str = r#"
:root { color-scheme: light; }
body {
  font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", "Microsoft YaHei", Roboto, sans-serif;
  line-height: 1.7;
  color: #24292f;
  background: #ffffff;
  max-width: 860px;
  margin: 0 auto;
  padding: 32px 24px 64px;
}
.exported-note-title {
  font-size: 1.9rem;
  font-weight: 700;
  margin: 0 0 20px;
  padding-bottom: 10px;
  border-bottom: 1px solid #d8dee4;
}
h1, h2, h3, h4, h5, h6 { margin-top: 1.4em; margin-bottom: 0.6em; line-height: 1.3; }
pre { background: #f6f8fa; padding: 14px 16px; border-radius: 6px; overflow-x: auto; }
code { font-family: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace; font-size: 0.9em; }
:not(pre) > code { background: #f3f4f6; padding: 2px 5px; border-radius: 4px; }
blockquote { border-left: 4px solid #d0d7de; margin: 1em 0; padding: 0.2em 1em; color: #57606a; }
table { border-collapse: collapse; width: 100%; margin: 1em 0; }
th, td { border: 1px solid #d0d7de; padding: 6px 10px; text-align: left; }
th { background: #f6f8fa; }
img { max-width: 100%; height: auto; border-radius: 4px; }
mark { background: #fff3a3; padding: 0 2px; border-radius: 2px; }
ins { text-decoration: underline; }
.table-of-contents { background: #f6f8fa; border: 1px solid #d8dee4; border-radius: 6px; padding: 12px 16px; margin-bottom: 16px; }
.table-of-contents ul { list-style: none; padding-left: 0; margin: 0; }
.table-of-contents li { margin: 4px 0; }
.table-of-contents .toc-level-1 { padding-left: 16px; }
.table-of-contents .toc-level-2 { padding-left: 32px; }
.table-of-contents .toc-level-3 { padding-left: 48px; }
@media print { body { max-width: none; padding: 0; } }
"#;

/// Exports a single note to a portable self-contained `.html` file with inline Base64 data URIs.
pub fn export_html_file(
    store: &Store,
    note_id: JotId,
    dest_file: impl AsRef<Path>,
    md_opts: &MarkdownRenderOptions,
    custom_css: &str,
) -> CoreResult<ExportReport> {
    let note = store
        .get_note(note_id)?
        .ok_or_else(|| CoreError::NotFound(format!("note {note_id}")))?;
    let dest = dest_file.as_ref();
    if let Some(parent) = dest.parent() {
        if !parent.as_os_str().is_empty() {
            std::fs::create_dir_all(parent)?;
        }
    }

    let rendered = render_markdown_with_options(&note.body, md_opts);
    let mut embedded_count = 0usize;
    let html_body = rewrite_jot_urls_inline_data_uri(store, &rendered.html, &mut embedded_count)?;

    let full_doc = wrap_html_document(&note.title, &html_body, custom_css);
    std::fs::write(dest, full_doc)?;

    Ok(ExportReport {
        notes: 1,
        resources: embedded_count,
        output_dir: dest.to_string_lossy().to_string(),
    })
}

/// Exports notes (all / notebook / note) as an HTML directory preserving notebook subfolders,
/// `_resources/` blobs, and a root `index.html`.
pub fn export_html_dir(
    store: &Store,
    output_dir: impl AsRef<Path>,
    scope: ExportScope,
    md_opts: &MarkdownRenderOptions,
    custom_css: &str,
) -> CoreResult<ExportReport> {
    let out_root = output_dir.as_ref();
    std::fs::create_dir_all(out_root)?;

    let data = collect_scoped_data(store, scope)?;
    let folder_map: HashMap<JotId, &Folder> = data.folders.iter().map(|f| (f.id, f)).collect();

    let mut exported_resources: HashMap<JotId, String> = HashMap::new();
    let mut used_paths: HashSet<PathBuf> = HashSet::new();
    let mut index_entries: Vec<(String, String)> = Vec::new();

    for note in &data.notes {
        let rel_dir = build_folder_rel_path(note.parent_id, &folder_map);
        let depth = rel_dir.components().count();
        let target_dir = out_root.join(&rel_dir);
        std::fs::create_dir_all(&target_dir)?;

        let rendered = render_markdown_with_options(&note.body, md_opts);
        let html_body = rewrite_jot_urls_to_relative_files(
            store,
            &rendered.html,
            out_root,
            depth,
            &mut exported_resources,
        )?;

        let base = sanitize_filename(&note.title, "untitled");
        let target_file = unique_path_with_ext(&target_dir, &base, "html", &mut used_paths);
        let doc = wrap_html_document(&note.title, &html_body, custom_css);
        std::fs::write(&target_file, doc)?;

        if let Ok(rel_file) = target_file.strip_prefix(out_root) {
            let rel_href = rel_file.to_string_lossy().replace('\\', "/");
            index_entries.push((note.title.clone(), rel_href));
        }
    }

    // Generate root `index.html` navigation page.
    let mut list_html = String::from("<ul>\n");
    for (title, href) in &index_entries {
        list_html.push_str(&format!(
            "  <li><a href=\"{}\">{}</a></li>\n",
            escape_html(href),
            escape_html(if title.is_empty() { "Untitled" } else { title })
        ));
    }
    list_html.push_str("</ul>");
    let index_doc = wrap_html_document("JotLite Export Index", &list_html, custom_css);
    std::fs::write(out_root.join("index.html"), index_doc)?;

    Ok(ExportReport {
        notes: data.notes.len(),
        resources: exported_resources.len(),
        output_dir: out_root.to_string_lossy().to_string(),
    })
}

fn wrap_html_document(title: &str, body_html: &str, custom_css: &str) -> String {
    let escaped_title = escape_html(title);
    format!(
        "<!DOCTYPE html>\n<html lang=\"zh-CN\">\n<head>\n<meta charset=\"UTF-8\" />\n<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\" />\n<title>{escaped_title}</title>\n<style>{EXPORT_HTML_CSS}\n{custom_css}</style>\n</head>\n<body>\n<article class=\"exported-note\">\n<h1 class=\"exported-note-title\">{escaped_title}</h1>\n{body_html}\n</article>\n</body>\n</html>\n"
    )
}

fn rewrite_jot_urls_inline_data_uri(
    store: &Store,
    html: &str,
    embedded_count: &mut usize,
) -> CoreResult<String> {
    let mut out = String::with_capacity(html.len());
    let mut seen: HashSet<JotId> = HashSet::new();
    let mut pos = 0;

    while pos < html.len() {
        let Some(rel) = html[pos..].find("jot://") else {
            out.push_str(&html[pos..]);
            break;
        };
        let start = pos + rel;
        out.push_str(&html[pos..start]);

        let id_start = start + 6;
        let bytes = html.as_bytes();
        let mut id_end = id_start;
        while id_end < bytes.len() && (bytes[id_end].is_ascii_hexdigit() || bytes[id_end] == b'-') {
            id_end += 1;
        }
        let candidate = &html[id_start..id_end];
        if let Ok(res_id) = JotId::from_str(candidate) {
            if let Some((res, data)) = store.read_resource_blob(res_id)? {
                let mime = if res.mime.is_empty() {
                    "application/octet-stream"
                } else {
                    res.mime.as_str()
                };
                let b64 = STANDARD.encode(&data);
                out.push_str(&format!("data:{mime};base64,{b64}"));
                if seen.insert(res_id) {
                    *embedded_count += 1;
                }
                pos = id_end;
                continue;
            }
        }

        out.push_str("jot://");
        pos = id_start;
    }

    Ok(out)
}

fn rewrite_jot_urls_to_relative_files(
    store: &Store,
    html: &str,
    out_root: &Path,
    depth: usize,
    exported: &mut HashMap<JotId, String>,
) -> CoreResult<String> {
    let mut out = String::with_capacity(html.len());
    let mut pos = 0;

    while pos < html.len() {
        let Some(rel) = html[pos..].find("jot://") else {
            out.push_str(&html[pos..]);
            break;
        };
        let start = pos + rel;
        out.push_str(&html[pos..start]);

        let id_start = start + 6;
        let bytes = html.as_bytes();
        let mut id_end = id_start;
        while id_end < bytes.len() && (bytes[id_end].is_ascii_hexdigit() || bytes[id_end] == b'-') {
            id_end += 1;
        }
        let candidate = &html[id_start..id_end];
        if let Ok(res_id) = JotId::from_str(candidate) {
            if let Some(rel_name) = ensure_exported_resource(store, res_id, out_root, exported)? {
                let prefix = if depth == 0 {
                    "./_resources/".to_string()
                } else {
                    format!("{}_resources/", "../".repeat(depth))
                };
                out.push_str(&prefix);
                out.push_str(&rel_name);
                pos = id_end;
                continue;
            }
        }

        out.push_str("jot://");
        pos = id_start;
    }

    Ok(out)
}

fn escape_html(input: &str) -> String {
    input
        .replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
        .replace('"', "&quot;")
}
