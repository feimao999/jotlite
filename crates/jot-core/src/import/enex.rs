//! Evernote `.enex` importer (single file or directory) supporting both Markdown and HTML output modes.
//!
//! Uses `quick-xml` streaming parsing and an inline RFC 1321 MD5 helper to resolve `<en-media hash="..."/>`
//! attachments to JotLite `Resource` blobs.

use std::collections::HashMap;
use std::path::Path;

use base64::engine::general_purpose::STANDARD;
use base64::Engine;
use chrono::NaiveDateTime;
use jot_model::{now_ms, ImportReport, JotId, Note, MARKUP_HTML, MARKUP_MARKDOWN};
use quick_xml::events::Event;
use quick_xml::Reader;

use super::html_to_md::{html_to_markdown, parse_attr};
use super::markdown::ext_from_mime;
use crate::store::Store;
use crate::{CoreError, CoreResult};

#[derive(Debug, Default)]
struct EnexResource {
    data_b64: String,
    mime: String,
    file_name: String,
}

#[derive(Debug, Default)]
struct EnexNote {
    title: String,
    content: String,
    created: String,
    updated: String,
    tags: Vec<String>,
    author: Option<String>,
    source_url: Option<String>,
    latitude: Option<f64>,
    longitude: Option<f64>,
    altitude: Option<f64>,
    resources: Vec<EnexResource>,
}

/// Imports an Evernote `.enex` file or a directory of `.enex` files.
/// When `as_html` is `false`, converts ENML to Markdown; when `true`, preserves sanitized HTML.
pub fn import_enex(
    store: &Store,
    path: impl AsRef<Path>,
    target_folder_id: Option<JotId>,
    as_html: bool,
) -> CoreResult<ImportReport> {
    let p = path.as_ref();
    if !p.exists() {
        return Err(CoreError::NotFound(format!(
            "ENEX path does not exist: {}",
            p.display()
        )));
    }

    let mut report = ImportReport::default();

    if p.is_dir() {
        let mut files: Vec<_> = std::fs::read_dir(p)?
            .filter_map(|e| e.ok().map(|d| d.path()))
            .filter(|f| {
                f.is_file()
                    && f.extension()
                        .and_then(|s| s.to_str())
                        .is_some_and(|e| e.eq_ignore_ascii_case("enex"))
            })
            .collect();
        files.sort();

        for file in files {
            let folder_title = file
                .file_stem()
                .and_then(|s| s.to_str())
                .unwrap_or("Evernote")
                .to_string();
            let folder = store.create_folder(folder_title, target_folder_id)?;
            report.folders += 1;
            import_single_enex_file(store, &file, folder.id, as_html, &mut report)?;
        }
    } else {
        let folder_id = match target_folder_id {
            Some(id) => id,
            None => {
                let title = p
                    .file_stem()
                    .and_then(|s| s.to_str())
                    .unwrap_or("Evernote")
                    .to_string();
                let folder = store.create_folder(title, None)?;
                report.folders += 1;
                folder.id
            }
        };
        import_single_enex_file(store, p, folder_id, as_html, &mut report)?;
    }

    if report.notes == 0 {
        return Err(CoreError::InvalidInput(
            "ENEX file did not contain any notes".to_string(),
        ));
    }
    Ok(report)
}

fn import_single_enex_file(
    store: &Store,
    file_path: &Path,
    folder_id: JotId,
    as_html: bool,
    report: &mut ImportReport,
) -> CoreResult<()> {
    let xml = std::fs::read_to_string(file_path)?;
    let notes = parse_enex_xml(&xml)?;

    for en in notes {
        // 1. Import resources and index by lowercase MD5 hex hash.
        let mut md5_to_res: HashMap<String, (JotId, String, String)> = HashMap::new();
        for res in en.resources {
            let clean_b64: String = res
                .data_b64
                .chars()
                .filter(|c| !c.is_whitespace())
                .collect();
            let Ok(bytes) = STANDARD.decode(&clean_b64) else {
                continue;
            };
            let hash_hex = md5_hex(&bytes);
            let mime = if res.mime.trim().is_empty() {
                "application/octet-stream".to_string()
            } else {
                res.mime.trim().to_string()
            };
            let fname = if !res.file_name.trim().is_empty() {
                res.file_name.trim().to_string()
            } else {
                format!("{}.{}", &hash_hex[..12], ext_from_mime(&mime))
            };
            let created = store.create_resource(&fname, &mime, &bytes)?;
            report.resources += 1;
            md5_to_res.insert(hash_hex, (created.id, fname, mime));
        }

        // 2. Rewrite `<en-media hash="..." .../>` tags to `<img>` or `<a>` with `:/<id>` links.
        let rewritten_enml = rewrite_en_media(&en.content, &md5_to_res);

        // 3. Convert to Markdown or keep HTML body.
        let body = if as_html {
            strip_en_note_wrapper(&rewritten_enml)
        } else {
            html_to_markdown(&rewritten_enml)
        };

        let now = now_ms();
        let created_time = parse_enex_time(&en.created).unwrap_or(now);
        let updated_time = parse_enex_time(&en.updated).unwrap_or(created_time);
        let title = if en.title.trim().is_empty() {
            "Untitled".to_string()
        } else {
            en.title.trim().to_string()
        };

        let note = Note {
            id: JotId::new(),
            parent_id: Some(folder_id),
            title,
            body,
            created_time,
            updated_time,
            user_created_time: created_time,
            user_updated_time: updated_time,
            is_todo: false,
            todo_due: None,
            todo_completed: None,
            is_conflict: false,
            conflict_original_id: None,
            source_url: en.source_url,
            author: en.author,
            latitude: en.latitude,
            longitude: en.longitude,
            altitude: en.altitude,
            markup_language: if as_html {
                MARKUP_HTML
            } else {
                MARKUP_MARKDOWN
            },
            order: 0.0,
            is_pinned: false,
            encryption_applied: false,
            deleted_time: None,
        };

        store.import_note(&note)?;
        report.notes += 1;

        for tag in en.tags {
            let trimmed = tag.trim();
            if !trimmed.is_empty() {
                let _ = store.add_tag_to_note(note.id, trimmed)?;
                report.note_tags += 1;
            }
        }
    }

    Ok(())
}

fn parse_enex_xml(xml: &str) -> CoreResult<Vec<EnexNote>> {
    let mut reader = Reader::from_str(xml);
    reader.config_mut().trim_text(false);

    let mut notes = Vec::new();
    let mut current_note: Option<EnexNote> = None;
    let mut current_res: Option<EnexResource> = None;
    let mut path_stack: Vec<String> = Vec::new();
    let mut text_buf = String::new();

    loop {
        match reader.read_event() {
            Ok(Event::Start(e)) => {
                let name = e.name().as_ref().to_ascii_lowercase();
                path_stack.push(name.clone());
                text_buf.clear();
                if name == "note" {
                    current_note = Some(EnexNote::default());
                } else if name == "resource" && current_note.is_some() {
                    current_res = Some(EnexResource::default());
                }
            }
            Ok(Event::Text(e)) => {
                text_buf.push_str(&super::html_to_md::decode_html_entities(e.as_ref()));
            }
            Ok(Event::CData(e)) => {
                text_buf.push_str(e.as_ref());
            }
            Ok(Event::End(e)) => {
                let name = e.name().as_ref().to_ascii_lowercase();
                let parent = if path_stack.len() >= 2 {
                    path_stack[path_stack.len() - 2].as_str()
                } else {
                    ""
                };

                if let Some(ref mut res) = current_res {
                    match name.as_str() {
                        "data" => res.data_b64.push_str(&text_buf),
                        "mime" => res.mime = text_buf.trim().to_string(),
                        "file-name" => res.file_name = text_buf.trim().to_string(),
                        "resource" => {
                            if let (Some(note), Some(done_res)) =
                                (current_note.as_mut(), current_res.take())
                            {
                                note.resources.push(done_res);
                            }
                        }
                        _ => {}
                    }
                } else if let Some(ref mut note) = current_note {
                    match (parent, name.as_str()) {
                        ("note", "title") => note.title = text_buf.trim().to_string(),
                        ("note", "content") => note.content = text_buf.clone(),
                        ("note", "created") => note.created = text_buf.trim().to_string(),
                        ("note", "updated") => note.updated = text_buf.trim().to_string(),
                        ("note", "tag") => {
                            let t = text_buf.trim();
                            if !t.is_empty() {
                                note.tags.push(t.to_string());
                            }
                        }
                        ("note-attributes", "author") => {
                            let v = text_buf.trim();
                            if !v.is_empty() {
                                note.author = Some(v.to_string());
                            }
                        }
                        ("note-attributes", "source-url") => {
                            let v = text_buf.trim();
                            if !v.is_empty() {
                                note.source_url = Some(v.to_string());
                            }
                        }
                        ("note-attributes", "latitude") => {
                            note.latitude = text_buf.trim().parse().ok();
                        }
                        ("note-attributes", "longitude") => {
                            note.longitude = text_buf.trim().parse().ok();
                        }
                        ("note-attributes", "altitude") => {
                            note.altitude = text_buf.trim().parse().ok();
                        }
                        (_, "note") => {
                            if let Some(done) = current_note.take() {
                                notes.push(done);
                            }
                        }
                        _ => {}
                    }
                }

                text_buf.clear();
                path_stack.pop();
            }
            Ok(Event::Eof) => break,
            Err(e) => {
                return Err(CoreError::InvalidInput(format!("invalid ENEX XML: {e}")));
            }
            _ => {}
        }
    }

    Ok(notes)
}

fn rewrite_en_media(enml: &str, md5_map: &HashMap<String, (JotId, String, String)>) -> String {
    let lower = enml.to_ascii_lowercase();
    let mut out = String::with_capacity(enml.len());
    let mut pos = 0;

    while pos < enml.len() {
        let Some(rel) = lower[pos..].find("<en-media") else {
            out.push_str(&enml[pos..]);
            break;
        };
        let start = pos + rel;
        out.push_str(&enml[pos..start]);

        let Some(gt_rel) = enml[start..].find('>') else {
            out.push_str(&enml[start..]);
            break;
        };
        let tag_end = start + gt_rel + 1;
        let tag_body = &enml[start + 1..start + gt_rel];
        let is_self_closing = tag_body.trim_end().ends_with('/');

        let hash = parse_attr(tag_body, "hash")
            .unwrap_or_default()
            .to_ascii_lowercase();
        let alt = parse_attr(tag_body, "alt").unwrap_or_default();

        if let Some((res_id, fname, mime)) = md5_map.get(&hash) {
            let label = if alt.is_empty() { fname } else { &alt };
            if mime.starts_with("image/") {
                out.push_str(&format!(
                    "<img src=\":/{}\" alt=\"{}\" />",
                    res_id.to_hex(),
                    label.replace('"', "&quot;")
                ));
            } else {
                out.push_str(&format!("<a href=\":/{}\">{}</a>", res_id.to_hex(), label));
            }
        }

        pos = tag_end;
        if !is_self_closing {
            if let Some(close_rel) = lower[pos..].find("</en-media>") {
                pos += close_rel + "</en-media>".len();
            }
        }
    }

    out
}

fn strip_en_note_wrapper(enml: &str) -> String {
    let lower = enml.to_ascii_lowercase();
    if let Some(start) = lower.find("<en-note") {
        if let Some(gt) = enml[start..].find('>') {
            let inner_start = start + gt + 1;
            let inner_end = lower[inner_start..]
                .rfind("</en-note>")
                .map(|o| inner_start + o)
                .unwrap_or(enml.len());
            return enml[inner_start..inner_end].trim().to_string();
        }
    }
    enml.trim().to_string()
}

fn parse_enex_time(raw: &str) -> Option<i64> {
    let s = raw.trim();
    if s.is_empty() {
        return None;
    }
    // Evernote standard timestamp: `20230501T123045Z`
    if let Ok(ndt) = NaiveDateTime::parse_from_str(s, "%Y%m%dT%H%M%SZ") {
        return Some(ndt.and_utc().timestamp_millis());
    }
    super::frontmatter::parse_flexible_timestamp(s)
}

/// Pure-Rust RFC 1321 MD5 hex digest (used exclusively to match Evernote `<en-media hash="..."/>`).
pub(crate) fn md5_hex(data: &[u8]) -> String {
    const S: [u32; 64] = [
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5,
        9, 14, 20, 5, 9, 14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10,
        15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
    ];
    const K: [u32; 64] = [
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613,
        0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193,
        0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d,
        0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed,
        0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122,
        0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
        0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665, 0xf4292244,
        0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb,
        0xeb86d391,
    ];

    let mut msg = data.to_vec();
    let bit_len = (data.len() as u64).wrapping_mul(8);
    msg.push(0x80);
    while (msg.len() % 64) != 56 {
        msg.push(0);
    }
    msg.extend_from_slice(&bit_len.to_le_bytes());

    let (mut a0, mut b0, mut c0, mut d0): (u32, u32, u32, u32) =
        (0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476);

    for chunk in msg.as_chunks::<64>().0 {
        let mut m = [0u32; 16];
        for i in 0..16 {
            m[i] = u32::from_le_bytes([
                chunk[i * 4],
                chunk[i * 4 + 1],
                chunk[i * 4 + 2],
                chunk[i * 4 + 3],
            ]);
        }
        let (mut a, mut b, mut c, mut d) = (a0, b0, c0, d0);
        for i in 0..64 {
            let (f, g) = match i {
                0..=15 => ((b & c) | ((!b) & d), i),
                16..=31 => ((d & b) | ((!d) & c), (5 * i + 1) % 16),
                32..=47 => (b ^ c ^ d, (3 * i + 5) % 16),
                _ => (c ^ (b | (!d)), (7 * i) % 16),
            };
            let tmp = d;
            d = c;
            c = b;
            b = b.wrapping_add(
                a.wrapping_add(f)
                    .wrapping_add(K[i])
                    .wrapping_add(m[g])
                    .rotate_left(S[i]),
            );
            a = tmp;
        }
        a0 = a0.wrapping_add(a);
        b0 = b0.wrapping_add(b);
        c0 = c0.wrapping_add(c);
        d0 = d0.wrapping_add(d);
    }

    let mut digest = [0u8; 16];
    digest[0..4].copy_from_slice(&a0.to_le_bytes());
    digest[4..8].copy_from_slice(&b0.to_le_bytes());
    digest[8..12].copy_from_slice(&c0.to_le_bytes());
    digest[12..16].copy_from_slice(&d0.to_le_bytes());
    hex::encode(digest)
}
