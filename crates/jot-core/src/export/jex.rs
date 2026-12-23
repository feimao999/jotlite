//! Joplin `.jex` POSIX tar archive exporter (lossless round-trip compatible with official Joplin).

use std::fs::File;
use std::path::Path;

use jot_model::ExportReport;

use super::raw::{
    joplin_resource_blob_name, serialize_joplin_folder, serialize_joplin_note,
    serialize_joplin_note_tag, serialize_joplin_resource, serialize_joplin_tag,
};
use super::{collect_scoped_data, ExportScope};
use crate::store::Store;
use crate::{CoreError, CoreResult};

/// Exports notes, notebooks, tags, note-tags, and binary resources into a standard Joplin `.jex` tar file.
pub fn export_jex(
    store: &Store,
    dest_file: impl AsRef<Path>,
    scope: ExportScope,
) -> CoreResult<ExportReport> {
    let dest = dest_file.as_ref();
    if let Some(parent) = dest.parent() {
        if !parent.as_os_str().is_empty() {
            std::fs::create_dir_all(parent)?;
        }
    }

    let data = collect_scoped_data(store, scope)?;
    if data.folders.is_empty() && data.notes.is_empty() {
        return Err(CoreError::InvalidInput(
            "there is no data to export".to_string(),
        ));
    }

    let file = File::create(dest)?;
    let mut builder = tar::Builder::new(file);

    for folder in &data.folders {
        let raw = serialize_joplin_folder(folder);
        append_tar_bytes(
            &mut builder,
            &format!("{}.md", folder.id.to_hex()),
            raw.as_bytes(),
        )?;
    }

    for tag in &data.tags {
        let raw = serialize_joplin_tag(tag);
        append_tar_bytes(
            &mut builder,
            &format!("{}.md", tag.id.to_hex()),
            raw.as_bytes(),
        )?;
    }

    let mut exported_resources = 0usize;
    for res in &data.resources {
        let raw = serialize_joplin_resource(res);
        append_tar_bytes(
            &mut builder,
            &format!("{}.md", res.id.to_hex()),
            raw.as_bytes(),
        )?;
        if let Some((_, blob)) = store.read_resource_blob(res.id)? {
            let blob_path = format!("resources/{}", joplin_resource_blob_name(res));
            append_tar_bytes(&mut builder, &blob_path, &blob)?;
            exported_resources += 1;
        }
    }

    for note in &data.notes {
        let raw = serialize_joplin_note(note);
        append_tar_bytes(
            &mut builder,
            &format!("{}.md", note.id.to_hex()),
            raw.as_bytes(),
        )?;
    }

    for nt in &data.note_tags {
        let raw = serialize_joplin_note_tag(nt);
        append_tar_bytes(
            &mut builder,
            &format!("{}.md", nt.id.to_hex()),
            raw.as_bytes(),
        )?;
    }

    builder.finish()?;

    Ok(ExportReport {
        notes: data.notes.len(),
        resources: exported_resources,
        output_dir: dest.to_string_lossy().to_string(),
    })
}

fn append_tar_bytes(builder: &mut tar::Builder<File>, path: &str, data: &[u8]) -> CoreResult<()> {
    let mut header = tar::Header::new_gnu();
    header.set_size(data.len() as u64);
    header.set_mode(0o644);
    header.set_cksum();
    builder.append_data(&mut header, path, data)?;
    Ok(())
}
