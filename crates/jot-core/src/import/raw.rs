//! Joplin RAW export directory importer (`<dir>/<id>.md` + `<dir>/resources/<id>.<ext>`).

use std::collections::HashMap;
use std::path::Path;
use std::str::FromStr;

use jot_model::{ImportReport, JotId};

use super::jex::{import_parsed_joplin_items, parse_joplin_raw_item, ParsedJoplinItem};
use crate::store::Store;
use crate::{CoreError, CoreResult};

/// Imports a Joplin RAW export directory containing `<id>.md` item files and a `resources/` subdirectory.
pub fn import_raw_dir(store: &Store, dir_path: impl AsRef<Path>) -> CoreResult<ImportReport> {
    let root = dir_path.as_ref();
    if !root.is_dir() {
        return Err(CoreError::InvalidInput(format!(
            "RAW import path is not a directory: {}",
            root.display()
        )));
    }

    let mut raw_items: Vec<ParsedJoplinItem> = Vec::new();
    let mut blobs: HashMap<JotId, Vec<u8>> = HashMap::new();

    for entry_res in std::fs::read_dir(root)? {
        let entry = entry_res?;
        let path = entry.path();
        if path.is_file() {
            let ext = path
                .extension()
                .and_then(|s| s.to_str())
                .unwrap_or("")
                .to_ascii_lowercase();
            if ext == "md" {
                let content = std::fs::read_to_string(&path)?;
                if let Some(parsed) = parse_joplin_raw_item(&content) {
                    raw_items.push(parsed);
                }
            }
        }
    }

    let res_dir = root.join("resources");
    if res_dir.is_dir() {
        for entry_res in std::fs::read_dir(&res_dir)? {
            let entry = entry_res?;
            let path = entry.path();
            if !path.is_file() {
                continue;
            }
            let file_name = path.file_name().and_then(|s| s.to_str()).unwrap_or("");
            let stem = file_name.split('.').next().unwrap_or("");
            if let Ok(id) = JotId::from_str(stem) {
                let data = std::fs::read(&path)?;
                blobs.insert(id, data);
            }
        }
    }

    import_parsed_joplin_items(store, &raw_items, &blobs, "Joplin RAW directory")
}
