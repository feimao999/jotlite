//! Direct read-only migration from Joplin Desktop's `database.sqlite` + sibling `resources/`.

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::str::FromStr;

use jot_model::{
    now_ms, Folder, ImportReport, JotId, Note, NoteTag, Resource, Tag, MARKUP_MARKDOWN,
};
use rusqlite::{Connection, OpenFlags};
use sha2::{Digest, Sha256};

use crate::store::Store;
use crate::{CoreError, CoreResult};

/// Directly migrates folders, notes, tags, note_tags, and resources from a Joplin SQLite database.
/// Opens the source database strictly read-only so the user's Joplin profile is never modified.
pub fn import_joplin_database(
    store: &Store,
    joplin_db_path: impl AsRef<Path>,
) -> CoreResult<ImportReport> {
    let db_path = joplin_db_path.as_ref();
    if !db_path.exists() {
        return Err(CoreError::NotFound(format!(
            "Joplin database not found: {}",
            db_path.display()
        )));
    }

    let conn = Connection::open_with_flags(
        db_path,
        OpenFlags::SQLITE_OPEN_READ_ONLY | OpenFlags::SQLITE_OPEN_NO_MUTEX,
    )?;

    let resources_dir = db_path
        .parent()
        .unwrap_or_else(|| Path::new("."))
        .join("resources");
    let resource_files = index_resource_files(&resources_dir);

    let mut report = ImportReport::default();

    // 1. Folders
    if table_exists(&conn, "folders")? {
        let cols = table_columns(&conn, "folders")?;
        let has_icon = cols.contains("icon");
        let has_deleted = cols.contains("deleted_time");
        let has_enc = cols.contains("encryption_applied");

        let sql = format!(
            "SELECT id, parent_id, title, created_time, updated_time,
                    user_created_time, user_updated_time,
                    {}, {}, {}
             FROM folders",
            if has_icon { "icon" } else { "NULL" },
            if has_deleted { "deleted_time" } else { "0" },
            if has_enc { "encryption_applied" } else { "0" },
        );
        let mut stmt = conn.prepare(&sql)?;
        let rows = stmt.query_map([], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, Option<String>>(1)?,
                r.get::<_, String>(2)?,
                r.get::<_, i64>(3)?,
                r.get::<_, i64>(4)?,
                r.get::<_, i64>(5)?,
                r.get::<_, i64>(6)?,
                r.get::<_, Option<String>>(7)?,
                r.get::<_, Option<i64>>(8)?,
                r.get::<_, i64>(9)?,
            ))
        })?;

        for row in rows {
            let (id_s, pid_s, title, ct, ut, uct, uut, icon, del, enc) = row?;
            if enc != 0 {
                report.skipped_encrypted += 1;
                continue;
            }
            let Ok(id) = JotId::from_str(&id_s) else {
                continue;
            };
            let folder = Folder {
                id,
                parent_id: parse_opt_id(pid_s),
                title,
                created_time: ct,
                updated_time: ut,
                user_created_time: if uct > 0 { uct } else { ct },
                user_updated_time: if uut > 0 { uut } else { ut },
                icon: icon.filter(|s| !s.is_empty()),
                order: 0.0,
                encryption_applied: false,
                deleted_time: del.filter(|&v| v > 0),
            };
            store.import_folder(&folder)?;
            report.folders += 1;
        }
    }

    // 2. Tags
    if table_exists(&conn, "tags")? {
        let cols = table_columns(&conn, "tags")?;
        let has_enc = cols.contains("encryption_applied");
        let sql = format!(
            "SELECT id, title, created_time, updated_time, user_created_time, user_updated_time, {}
             FROM tags",
            if has_enc { "encryption_applied" } else { "0" },
        );
        let mut stmt = conn.prepare(&sql)?;
        let rows = stmt.query_map([], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, String>(1)?,
                r.get::<_, i64>(2)?,
                r.get::<_, i64>(3)?,
                r.get::<_, i64>(4)?,
                r.get::<_, i64>(5)?,
                r.get::<_, i64>(6)?,
            ))
        })?;
        for row in rows {
            let (id_s, title, ct, ut, uct, uut, enc) = row?;
            if enc != 0 {
                report.skipped_encrypted += 1;
                continue;
            }
            let Ok(id) = JotId::from_str(&id_s) else {
                continue;
            };
            let tag = Tag {
                id,
                title,
                created_time: ct,
                updated_time: ut,
                user_created_time: if uct > 0 { uct } else { ct },
                user_updated_time: if uut > 0 { uut } else { ut },
                encryption_applied: false,
            };
            store.import_tag(&tag)?;
            report.tags += 1;
        }
    }

    // 3. Resources
    if table_exists(&conn, "resources")? {
        let cols = table_columns(&conn, "resources")?;
        let has_size = cols.contains("size");
        let has_enc = cols.contains("encryption_applied");
        let has_blob_ut = cols.contains("blob_updated_time");
        let sql = format!(
            "SELECT id, title, mime, filename, file_extension, created_time, updated_time,
                    user_created_time, user_updated_time, {}, {}, {}
             FROM resources",
            if has_size { "size" } else { "0" },
            if has_enc { "encryption_applied" } else { "0" },
            if has_blob_ut {
                "blob_updated_time"
            } else {
                "0"
            },
        );
        let mut stmt = conn.prepare(&sql)?;
        let rows = stmt.query_map([], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, String>(1)?,
                r.get::<_, String>(2)?,
                r.get::<_, String>(3)?,
                r.get::<_, String>(4)?,
                r.get::<_, i64>(5)?,
                r.get::<_, i64>(6)?,
                r.get::<_, i64>(7)?,
                r.get::<_, i64>(8)?,
                r.get::<_, i64>(9)?,
                r.get::<_, i64>(10)?,
                r.get::<_, i64>(11)?,
            ))
        })?;

        for row in rows {
            let (id_s, title, mime, filename, ext, ct, ut, uct, uut, size, enc, blob_ut) = row?;
            if enc != 0 {
                report.skipped_encrypted += 1;
                continue;
            }
            let Ok(id) = JotId::from_str(&id_s) else {
                continue;
            };
            let blob_bytes = resource_files.get(&id).and_then(|p| std::fs::read(p).ok());
            let (actual_size, sha256) = match &blob_bytes {
                Some(b) => (b.len() as i64, Some(hex::encode(Sha256::digest(b)))),
                None => (size.max(0), None),
            };
            let res = Resource {
                id,
                title: title.clone(),
                mime: if mime.is_empty() {
                    crate::store::guess_mime_from_ext(&ext).to_string()
                } else {
                    mime
                },
                filename: if filename.is_empty() { title } else { filename },
                file_extension: ext,
                size: actual_size,
                sha256,
                created_time: ct,
                updated_time: ut,
                user_created_time: if uct > 0 { uct } else { ct },
                user_updated_time: if uut > 0 { uut } else { ut },
                encryption_applied: false,
                blob_updated_time: if blob_ut > 0 { Some(blob_ut) } else { Some(ut) },
            };
            store.import_resource(&res, blob_bytes.as_deref())?;
            report.resources += 1;
        }
    }

    // 4. Notes
    if table_exists(&conn, "notes")? {
        let cols = table_columns(&conn, "notes")?;
        let has_deleted = cols.contains("deleted_time");
        let has_enc = cols.contains("encryption_applied");
        let has_markup = cols.contains("markup_language");
        let has_order = cols.contains("order");
        let has_conflict_orig = cols.contains("conflict_original_id");

        let sql = format!(
            "SELECT id, parent_id, title, body, created_time, updated_time,
                    user_created_time, user_updated_time, is_todo, todo_due, todo_completed,
                    is_conflict, {}, source_url, author, latitude, longitude, altitude,
                    {}, {}, {}, {}
             FROM notes",
            if has_conflict_orig {
                "conflict_original_id"
            } else {
                "NULL"
            },
            if has_markup { "markup_language" } else { "1" },
            if has_order { "\"order\"" } else { "0.0" },
            if has_enc { "encryption_applied" } else { "0" },
            if has_deleted { "deleted_time" } else { "0" },
        );
        let mut stmt = conn.prepare(&sql)?;
        let rows = stmt.query_map([], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, Option<String>>(1)?,
                r.get::<_, String>(2)?,
                r.get::<_, String>(3)?,
                r.get::<_, i64>(4)?,
                r.get::<_, i64>(5)?,
                r.get::<_, i64>(6)?,
                r.get::<_, i64>(7)?,
                r.get::<_, i64>(8)? != 0,
                r.get::<_, i64>(9)?,
                r.get::<_, i64>(10)?,
                r.get::<_, i64>(11)? != 0,
                r.get::<_, Option<String>>(12)?,
                r.get::<_, Option<String>>(13)?,
                r.get::<_, Option<String>>(14)?,
                r.get::<_, f64>(15).unwrap_or(0.0),
                r.get::<_, f64>(16).unwrap_or(0.0),
                r.get::<_, f64>(17).unwrap_or(0.0),
                r.get::<_, i64>(18).unwrap_or(MARKUP_MARKDOWN as i64) as u8,
                r.get::<_, f64>(19).unwrap_or(0.0),
                r.get::<_, i64>(20)?,
                r.get::<_, Option<i64>>(21)?,
            ))
        })?;

        for row in rows {
            let (
                id_s,
                pid_s,
                title,
                body,
                ct,
                ut,
                uct,
                uut,
                is_todo,
                todo_due,
                todo_completed,
                is_conflict,
                conflict_orig,
                source_url,
                author,
                lat,
                lon,
                alt,
                markup,
                order,
                enc,
                del,
            ) = row?;
            if enc != 0 {
                report.skipped_encrypted += 1;
                continue;
            }
            let Ok(id) = JotId::from_str(&id_s) else {
                continue;
            };
            let note = Note {
                id,
                parent_id: parse_opt_id(pid_s),
                title,
                body,
                created_time: ct,
                updated_time: ut,
                user_created_time: if uct > 0 { uct } else { ct },
                user_updated_time: if uut > 0 { uut } else { ut },
                is_todo,
                todo_due: if todo_due > 0 { Some(todo_due) } else { None },
                todo_completed: if todo_completed > 0 {
                    Some(todo_completed)
                } else {
                    None
                },
                is_conflict,
                conflict_original_id: parse_opt_id(conflict_orig),
                source_url: source_url.filter(|s| !s.is_empty()),
                author: author.filter(|s| !s.is_empty()),
                latitude: if lat != 0.0 { Some(lat) } else { None },
                longitude: if lon != 0.0 { Some(lon) } else { None },
                altitude: if alt != 0.0 { Some(alt) } else { None },
                markup_language: markup,
                order,
                is_pinned: false,
                encryption_applied: false,
                deleted_time: del.filter(|&v| v > 0),
            };
            store.import_note(&note)?;
            report.notes += 1;
        }
    }

    // 5. NoteTags
    if table_exists(&conn, "note_tags")? {
        let cols = table_columns(&conn, "note_tags")?;
        let has_enc = cols.contains("encryption_applied");
        let sql = format!(
            "SELECT id, note_id, tag_id, created_time, updated_time, {} FROM note_tags",
            if has_enc { "encryption_applied" } else { "0" },
        );
        let mut stmt = conn.prepare(&sql)?;
        let rows = stmt.query_map([], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, String>(1)?,
                r.get::<_, String>(2)?,
                r.get::<_, i64>(3)?,
                r.get::<_, i64>(4)?,
                r.get::<_, i64>(5)?,
            ))
        })?;
        for row in rows {
            let (id_s, nid_s, tid_s, ct, ut, enc) = row?;
            if enc != 0 {
                report.skipped_encrypted += 1;
                continue;
            }
            let (Ok(id), Ok(note_id), Ok(tag_id)) = (
                JotId::from_str(&id_s),
                JotId::from_str(&nid_s),
                JotId::from_str(&tid_s),
            ) else {
                continue;
            };
            let nt = NoteTag {
                id,
                note_id,
                tag_id,
                created_time: if ct > 0 { ct } else { now_ms() },
                updated_time: if ut > 0 { ut } else { now_ms() },
                encryption_applied: false,
            };
            store.import_note_tag(&nt)?;
            report.note_tags += 1;
        }
    }

    Ok(report)
}

fn table_exists(conn: &Connection, table: &str) -> CoreResult<bool> {
    let exists: bool = conn.query_row(
        "SELECT EXISTS(SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = ?1)",
        [table],
        |r| r.get(0),
    )?;
    Ok(exists)
}

fn table_columns(conn: &Connection, table: &str) -> CoreResult<HashSet<String>> {
    let mut stmt = conn.prepare(&format!("PRAGMA table_info(\"{table}\")"))?;
    let cols = stmt
        .query_map([], |r| r.get::<_, String>(1))?
        .collect::<Result<HashSet<_>, _>>()?;
    Ok(cols)
}

fn parse_opt_id(opt: Option<String>) -> Option<JotId> {
    opt.as_deref()
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .and_then(|s| JotId::from_str(s).ok())
}

fn index_resource_files(resources_dir: &Path) -> HashMap<JotId, PathBuf> {
    let mut map = HashMap::new();
    let Ok(entries) = std::fs::read_dir(resources_dir) else {
        return map;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        if !path.is_file() {
            continue;
        }
        if let Some(name) = path.file_name().and_then(|s| s.to_str()) {
            let stem = name.split('.').next().unwrap_or("");
            if let Ok(id) = JotId::from_str(stem) {
                map.insert(id, path);
            }
        }
    }
    map
}

#[cfg(test)]
mod tests {
    use super::*;
    use tempfile::TempDir;

    #[test]
    fn migrates_directly_from_joplin_sqlite_database_and_resources_dir() {
        let dir = TempDir::new().unwrap();
        let db_path = dir.path().join("database.sqlite");
        let res_dir = dir.path().join("resources");
        std::fs::create_dir_all(&res_dir).unwrap();

        let folder_id = JotId::new();
        let note_id = JotId::new();
        let tag_id = JotId::new();
        let nt_id = JotId::new();
        let res_id = JotId::new();

        std::fs::write(res_dir.join(format!("{res_id}.jpg")), b"FAKEJPEGDATA").unwrap();

        {
            let jconn = Connection::open(&db_path).unwrap();
            jconn
                .execute_batch(
                    "CREATE TABLE folders (
                        id TEXT PRIMARY KEY, title TEXT, created_time INT, updated_time INT,
                        user_created_time INT, user_updated_time INT, parent_id TEXT,
                        encryption_applied INT DEFAULT 0, deleted_time INT DEFAULT 0
                    );
                    CREATE TABLE notes (
                        id TEXT PRIMARY KEY, parent_id TEXT, title TEXT, body TEXT,
                        created_time INT, updated_time INT, user_created_time INT, user_updated_time INT,
                        is_todo INT DEFAULT 0, todo_due INT DEFAULT 0, todo_completed INT DEFAULT 0,
                        is_conflict INT DEFAULT 0, conflict_original_id TEXT DEFAULT '',
                        source_url TEXT DEFAULT '', author TEXT DEFAULT '',
                        latitude REAL DEFAULT 0, longitude REAL DEFAULT 0, altitude REAL DEFAULT 0,
                        markup_language INT DEFAULT 1, \"order\" REAL DEFAULT 0,
                        encryption_applied INT DEFAULT 0, deleted_time INT DEFAULT 0
                    );
                    CREATE TABLE tags (
                        id TEXT PRIMARY KEY, title TEXT, created_time INT, updated_time INT,
                        user_created_time INT, user_updated_time INT, encryption_applied INT DEFAULT 0
                    );
                    CREATE TABLE note_tags (
                        id TEXT PRIMARY KEY, note_id TEXT, tag_id TEXT,
                        created_time INT, updated_time INT, encryption_applied INT DEFAULT 0
                    );
                    CREATE TABLE resources (
                        id TEXT PRIMARY KEY, title TEXT, mime TEXT, filename TEXT, file_extension TEXT,
                        created_time INT, updated_time INT, user_created_time INT, user_updated_time INT,
                        size INT DEFAULT 0, encryption_applied INT DEFAULT 0, blob_updated_time INT DEFAULT 0
                    );",
                )
                .unwrap();

            jconn
                .execute(
                    "INSERT INTO folders VALUES (?1, '生活', 1000, 1000, 1000, 1000, '', 0, 0)",
                    [folder_id.to_hex()],
                )
                .unwrap();
            jconn
                .execute(
                    "INSERT INTO notes(id, parent_id, title, body, created_time, updated_time, user_created_time, user_updated_time, is_todo)
                     VALUES (?1, ?2, '直接迁移测试', '正文内容 ![photo](:/'||?3||')', 2000, 3000, 2000, 3000, 0)",
                    [note_id.to_hex(), folder_id.to_hex(), res_id.to_hex()],
                )
                .unwrap();
            jconn
                .execute(
                    "INSERT INTO tags VALUES (?1, '迁移', 2000, 2000, 2000, 2000, 0)",
                    [tag_id.to_hex()],
                )
                .unwrap();
            jconn
                .execute(
                    "INSERT INTO note_tags VALUES (?1, ?2, ?3, 2000, 2000, 0)",
                    [nt_id.to_hex(), note_id.to_hex(), tag_id.to_hex()],
                )
                .unwrap();
            jconn
                .execute(
                    "INSERT INTO resources VALUES (?1, 'photo.jpg', 'image/jpeg', 'photo.jpg', 'jpg', 2000, 2000, 2000, 2000, 12, 0, 2000)",
                    [res_id.to_hex()],
                )
                .unwrap();
        }

        let store = Store::open_in_memory().unwrap();
        let report = import_joplin_database(&store, &db_path).unwrap();
        assert_eq!(report.folders, 1);
        assert_eq!(report.notes, 1);
        assert_eq!(report.tags, 1);
        assert_eq!(report.note_tags, 1);
        assert_eq!(report.resources, 1);

        let migrated_note = store.get_note(note_id).unwrap().unwrap();
        assert_eq!(migrated_note.title, "直接迁移测试");
        assert_eq!(migrated_note.parent_id, Some(folder_id));

        let (_, blob) = store.read_resource_blob(res_id).unwrap().unwrap();
        assert_eq!(blob, b"FAKEJPEGDATA");
    }
}
