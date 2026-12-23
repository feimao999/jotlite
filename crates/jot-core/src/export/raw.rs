//! Joplin RAW export directory writer (`<id>.md` serialized items + `resources/<id>.<ext>` blobs).

use std::path::Path;

use jot_model::{ExportReport, Folder, Note, NoteTag, Resource, Tag};

use super::{collect_scoped_data, format_rfc3339_ms, sanitize_filename, ExportScope};
use crate::store::Store;
use crate::CoreResult;

/// Exports notes, notebooks, tags, note-tags, and binary attachments to a Joplin RAW directory.
pub fn export_raw_dir(
    store: &Store,
    output_dir: impl AsRef<Path>,
    scope: ExportScope,
) -> CoreResult<ExportReport> {
    let out_root = output_dir.as_ref();
    let res_dir = out_root.join("resources");
    std::fs::create_dir_all(&res_dir)?;

    let data = collect_scoped_data(store, scope)?;

    for folder in &data.folders {
        std::fs::write(
            out_root.join(format!("{}.md", folder.id.to_hex())),
            serialize_joplin_folder(folder),
        )?;
    }

    for tag in &data.tags {
        std::fs::write(
            out_root.join(format!("{}.md", tag.id.to_hex())),
            serialize_joplin_tag(tag),
        )?;
    }

    let mut exported_resources = 0usize;
    for res in &data.resources {
        std::fs::write(
            out_root.join(format!("{}.md", res.id.to_hex())),
            serialize_joplin_resource(res),
        )?;
        if let Some((_, blob)) = store.read_resource_blob(res.id)? {
            let blob_name = joplin_resource_blob_name(res);
            std::fs::write(res_dir.join(blob_name), blob)?;
            exported_resources += 1;
        }
    }

    for note in &data.notes {
        std::fs::write(
            out_root.join(format!("{}.md", note.id.to_hex())),
            serialize_joplin_note(note),
        )?;
    }

    for nt in &data.note_tags {
        std::fs::write(
            out_root.join(format!("{}.md", nt.id.to_hex())),
            serialize_joplin_note_tag(nt),
        )?;
    }

    Ok(ExportReport {
        notes: data.notes.len(),
        resources: exported_resources,
        output_dir: out_root.to_string_lossy().to_string(),
    })
}

pub(crate) fn joplin_resource_blob_name(res: &Resource) -> String {
    if res.file_extension.trim().is_empty() {
        res.id.to_hex()
    } else {
        format!(
            "{}.{}",
            res.id.to_hex(),
            sanitize_filename(&res.file_extension, "bin")
        )
    }
}

pub(crate) fn serialize_joplin_folder(f: &Folder) -> String {
    let parent = f.parent_id.map(|id| id.to_hex()).unwrap_or_default();
    let icon = f.icon.as_deref().unwrap_or("");
    format!(
        "{}\n\nid: {}\ncreated_time: {}\nupdated_time: {}\nuser_created_time: {}\nuser_updated_time: {}\nencryption_cipher_text: \nencryption_applied: 0\nparent_id: {}\nis_shared: 0\nshare_id: \nmaster_key_id: \nicon: {}\ntype_: 2\n",
        f.title,
        f.id.to_hex(),
        format_rfc3339_ms(f.created_time),
        format_rfc3339_ms(f.updated_time),
        format_rfc3339_ms(f.user_created_time),
        format_rfc3339_ms(f.user_updated_time),
        parent,
        icon,
    )
}

pub(crate) fn serialize_joplin_note(n: &Note) -> String {
    let parent = n.parent_id.map(|id| id.to_hex()).unwrap_or_default();
    let source_url = n.source_url.as_deref().unwrap_or("");
    let author = n.author.as_deref().unwrap_or("");
    let body_section = if n.body.is_empty() {
        String::new()
    } else {
        format!("\n\n{}", n.body)
    };
    format!(
        "{}{}\n\nid: {}\nparent_id: {}\ncreated_time: {}\nupdated_time: {}\nis_conflict: {}\nlatitude: {}\nlongitude: {}\naltitude: {}\nauthor: {}\nsource_url: {}\nis_todo: {}\ntodo_due: {}\ntodo_completed: {}\nsource: jotlite\nsource_application: net.jotlite.desktop\napplication_data: \norder: {}\nuser_created_time: {}\nuser_updated_time: {}\nencryption_cipher_text: \nencryption_applied: 0\nmarkup_language: {}\nis_shared: 0\nshare_id: \nconflict_original_id: {}\nmaster_key_id: \ntype_: 1\n",
        n.title,
        body_section,
        n.id.to_hex(),
        parent,
        format_rfc3339_ms(n.created_time),
        format_rfc3339_ms(n.updated_time),
        if n.is_conflict { 1 } else { 0 },
        n.latitude.unwrap_or(0.0),
        n.longitude.unwrap_or(0.0),
        n.altitude.unwrap_or(0.0),
        author,
        source_url,
        if n.is_todo { 1 } else { 0 },
        n.todo_due.unwrap_or(0),
        n.todo_completed.unwrap_or(0),
        n.order,
        format_rfc3339_ms(n.user_created_time),
        format_rfc3339_ms(n.user_updated_time),
        n.markup_language,
        n.conflict_original_id.map(|id| id.to_hex()).unwrap_or_default(),
    )
}

pub(crate) fn serialize_joplin_tag(t: &Tag) -> String {
    format!(
        "{}\n\nid: {}\ncreated_time: {}\nupdated_time: {}\nuser_created_time: {}\nuser_updated_time: {}\nencryption_cipher_text: \nencryption_applied: 0\nis_shared: 0\nparent_id: \ntype_: 5\n",
        t.title,
        t.id.to_hex(),
        format_rfc3339_ms(t.created_time),
        format_rfc3339_ms(t.updated_time),
        format_rfc3339_ms(t.user_created_time),
        format_rfc3339_ms(t.user_updated_time),
    )
}

pub(crate) fn serialize_joplin_note_tag(nt: &NoteTag) -> String {
    format!(
        "\nid: {}\nnote_id: {}\ntag_id: {}\ncreated_time: {}\nupdated_time: {}\nuser_created_time: {}\nuser_updated_time: {}\nencryption_cipher_text: \nencryption_applied: 0\nis_shared: 0\ntype_: 6\n",
        nt.id.to_hex(),
        nt.note_id.to_hex(),
        nt.tag_id.to_hex(),
        format_rfc3339_ms(nt.created_time),
        format_rfc3339_ms(nt.updated_time),
        format_rfc3339_ms(nt.created_time),
        format_rfc3339_ms(nt.updated_time),
    )
}

pub(crate) fn serialize_joplin_resource(r: &Resource) -> String {
    format!(
        "{}\n\nid: {}\nmime: {}\nfilename: {}\ncreated_time: {}\nupdated_time: {}\nuser_created_time: {}\nuser_updated_time: {}\nfile_extension: {}\nencryption_cipher_text: \nencryption_applied: 0\nencryption_blob_encrypted: 0\nsize: {}\nis_shared: 0\nshare_id: \nmaster_key_id: \nblob_updated_time: {}\ntype_: 4\n",
        r.title,
        r.id.to_hex(),
        r.mime,
        r.filename,
        format_rfc3339_ms(r.created_time),
        format_rfc3339_ms(r.updated_time),
        format_rfc3339_ms(r.user_created_time),
        format_rfc3339_ms(r.user_updated_time),
        r.file_extension,
        r.size,
        r.blob_updated_time.unwrap_or(r.updated_time),
    )
}
