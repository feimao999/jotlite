//! P2 Store extensions: Resources (attachments), Tags, Todos, Trash, Conflicts, and Import/Export helpers.

use std::path::Path;
use std::str::FromStr;

use jot_model::{
    now_ms, Folder, ItemType, JotId, Note, NoteSort, NoteSummary, NoteTag, Resource, Revision, Tag,
    TagSummary, TrashedFolderSummary, TrashedNoteSummary,
};
use rusqlite::{params, OptionalExtension};
use sha2::{Digest, Sha256};

use super::{
    get_folder_tx, get_note_tx, make_excerpt, map_summary, mark_deleted_tx, mark_dirty_tx,
    note_sort_clause, parse_id, parse_opt_id, upsert_folder_tx, upsert_note_tx, BacklinkRef,
    BrokenLinkRef, IntegrityReport, OutgoingLinkRef, ResourceNoteRef, ResourceUsage, Store,
    SyncDiagnostics,
};
use crate::{CoreError, CoreResult};

impl Store {
    // ========================================================================
    // Resources (Attachments / Images)
    // ========================================================================

    /// Creates a new attachment resource, writes its binary payload atomically,
    /// and marks the metadata dirty for sync.
    pub fn create_resource(&self, filename: &str, mime: &str, data: &[u8]) -> CoreResult<Resource> {
        let id = JotId::new();
        let now = now_ms();
        let clean_name = Path::new(filename)
            .file_name()
            .and_then(|s| s.to_str())
            .unwrap_or("attachment")
            .to_string();
        let ext = Path::new(&clean_name)
            .extension()
            .and_then(|s| s.to_str())
            .unwrap_or("")
            .to_lowercase();
        let sha256 = hex::encode(Sha256::digest(data));

        let resource = Resource {
            id,
            title: clean_name.clone(),
            mime: if mime.trim().is_empty() {
                guess_mime_from_ext(&ext).to_string()
            } else {
                mime.to_string()
            },
            filename: clean_name,
            file_extension: ext,
            size: data.len() as i64,
            sha256: Some(sha256),
            created_time: now,
            updated_time: now,
            user_created_time: now,
            user_updated_time: now,
            encryption_applied: false,
            blob_updated_time: Some(now),
        };

        self.write_resource_blob(id, data)?;

        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        upsert_resource_tx(&tx, &resource)?;
        mark_dirty_tx(&tx, id, ItemType::Resource, false)?;
        tx.commit()?;
        Ok(resource)
    }

    pub fn get_resource(&self, id: JotId) -> CoreResult<Option<Resource>> {
        let conn = self.lock()?;
        get_resource_tx(&conn, id)
    }

    pub fn list_resources(&self) -> CoreResult<Vec<Resource>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id, title, mime, filename, file_extension, size, sha256,
                    created_time, updated_time, user_created_time, user_updated_time,
                    encryption_applied, blob_updated_time
             FROM resources
             ORDER BY updated_time DESC",
        )?;
        let rows = stmt.query_map([], map_resource_row)?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r??);
        }
        Ok(out)
    }

    pub fn read_resource_blob(&self, id: JotId) -> CoreResult<Option<(Resource, Vec<u8>)>> {
        let Some(res) = self.get_resource(id)? else {
            return Ok(None);
        };
        let bytes = self.read_raw_blob(id)?;
        match bytes {
            Some(b) => Ok(Some((res, b))),
            None => Ok(None),
        }
    }

    pub fn read_raw_blob(&self, id: JotId) -> CoreResult<Option<Vec<u8>>> {
        if let Some(dir) = &self.resources_dir {
            let path = dir.join(id.to_hex());
            if path.exists() {
                return Ok(Some(std::fs::read(path)?));
            }
            return Ok(None);
        }
        let guard = self
            .mem_blobs
            .lock()
            .map_err(|_| CoreError::Internal("blob mutex poisoned".to_string()))?;
        Ok(guard.get(&id).cloned())
    }

    pub fn write_resource_blob(&self, id: JotId, data: &[u8]) -> CoreResult<()> {
        if let Some(dir) = &self.resources_dir {
            std::fs::create_dir_all(dir)?;
            let target = dir.join(id.to_hex());
            let tmp = dir.join(format!("{}.tmp.{}", id.to_hex(), JotId::new().to_hex()));
            std::fs::write(&tmp, data)?;
            std::fs::rename(&tmp, &target)?;
            return Ok(());
        }
        let mut guard = self
            .mem_blobs
            .lock()
            .map_err(|_| CoreError::Internal("blob mutex poisoned".to_string()))?;
        guard.insert(id, data.to_vec());
        Ok(())
    }

    pub fn has_resource_blob(&self, id: JotId) -> bool {
        if let Some(dir) = &self.resources_dir {
            return dir.join(id.to_hex()).exists();
        }
        self.mem_blobs
            .lock()
            .map(|g| g.contains_key(&id))
            .unwrap_or(false)
    }

    pub fn remove_local_blob(&self, id: JotId) {
        if let Some(dir) = &self.resources_dir {
            let _ = std::fs::remove_file(dir.join(id.to_hex()));
        } else if let Ok(mut g) = self.mem_blobs.lock() {
            g.remove(&id);
        }
    }

    pub fn delete_resource(&self, id: JotId) -> CoreResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        tx.execute("DELETE FROM resources WHERE id = ?1", [id.to_hex()])?;
        mark_deleted_tx(&tx, id, ItemType::Resource)?;
        tx.commit()?;
        self.remove_local_blob(id);
        Ok(())
    }

    // ========================================================================
    // Tags & NoteTags
    // ========================================================================

    pub fn list_tags(&self) -> CoreResult<Vec<TagSummary>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT t.id, t.title, t.updated_time, COUNT(n.id) AS note_count
             FROM tags t
             LEFT JOIN note_tags nt ON nt.tag_id = t.id
             LEFT JOIN notes n ON n.id = nt.note_id AND n.deleted_time IS NULL
             GROUP BY t.id
             ORDER BY t.title COLLATE NOCASE ASC",
        )?;
        let rows = stmt.query_map([], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, String>(1)?,
                r.get::<_, i64>(2)?,
                r.get::<_, i64>(3)?,
            ))
        })?;

        let mut out = Vec::new();
        for r in rows {
            let (id_str, title, updated_time, note_count) = r?;
            out.push(TagSummary {
                id: parse_id(&id_str)?,
                title,
                note_count: note_count.max(0) as usize,
                updated_time,
            });
        }
        Ok(out)
    }

    pub fn create_tag(&self, title: impl Into<String>) -> CoreResult<Tag> {
        let trimmed = title.into().trim().to_string();
        if trimmed.is_empty() {
            return Err(CoreError::InvalidInput("tag title cannot be empty".into()));
        }

        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        // Joplin deduplicates tags case-insensitively.
        let existing = tx
            .query_row(
                "SELECT id, title, created_time, updated_time, user_created_time, user_updated_time, encryption_applied
                 FROM tags WHERE lower(title) = lower(?1) LIMIT 1",
                [&trimmed],
                |r| {
                    Ok((
                        r.get::<_, String>(0)?,
                        r.get::<_, String>(1)?,
                        r.get::<_, i64>(2)?,
                        r.get::<_, i64>(3)?,
                        r.get::<_, i64>(4)?,
                        r.get::<_, i64>(5)?,
                        r.get::<_, i64>(6)? != 0,
                    ))
                },
            )
            .optional()?;

        if let Some((id_s, t, ct, ut, uct, uut, enc)) = existing {
            tx.commit()?;
            return Ok(Tag {
                id: parse_id(&id_s)?,
                title: t,
                created_time: ct,
                updated_time: ut,
                user_created_time: uct,
                user_updated_time: uut,
                encryption_applied: enc,
            });
        }

        let tag = Tag::new(trimmed);
        upsert_tag_tx(&tx, &tag)?;
        mark_dirty_tx(&tx, tag.id, ItemType::Tag, false)?;
        tx.commit()?;
        Ok(tag)
    }

    pub fn rename_tag(&self, id: JotId, new_title: impl Into<String>) -> CoreResult<Tag> {
        let trimmed = new_title.into().trim().to_string();
        if trimmed.is_empty() {
            return Err(CoreError::InvalidInput("tag title cannot be empty".into()));
        }
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let row = tx
            .query_row(
                "SELECT created_time, user_created_time, encryption_applied FROM tags WHERE id = ?1",
                [id.to_hex()],
                |r| Ok((r.get::<_, i64>(0)?, r.get::<_, i64>(1)?, r.get::<_, i64>(2)? != 0)),
            )
            .optional()?
            .ok_or_else(|| CoreError::NotFound(format!("tag {id}")))?;
        let now = now_ms();
        let tag = Tag {
            id,
            title: trimmed,
            created_time: row.0,
            updated_time: now,
            user_created_time: row.1,
            user_updated_time: now,
            encryption_applied: row.2,
        };
        upsert_tag_tx(&tx, &tag)?;
        mark_dirty_tx(&tx, tag.id, ItemType::Tag, false)?;
        tx.commit()?;
        Ok(tag)
    }

    pub fn delete_tag(&self, id: JotId) -> CoreResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        let mut stmt = tx.prepare("SELECT id FROM note_tags WHERE tag_id = ?1")?;
        let nt_ids: Vec<String> = stmt
            .query_map([id.to_hex()], |r| r.get(0))?
            .collect::<Result<Vec<_>, _>>()?;
        drop(stmt);

        for nt_id_str in nt_ids {
            let nt_id = parse_id(&nt_id_str)?;
            tx.execute("DELETE FROM note_tags WHERE id = ?1", [&nt_id_str])?;
            mark_deleted_tx(&tx, nt_id, ItemType::NoteTag)?;
        }

        tx.execute("DELETE FROM tags WHERE id = ?1", [id.to_hex()])?;
        mark_deleted_tx(&tx, id, ItemType::Tag)?;
        tx.commit()?;
        Ok(())
    }

    pub fn get_note_tags(&self, note_id: JotId) -> CoreResult<Vec<Tag>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT t.id, t.title, t.created_time, t.updated_time,
                    t.user_created_time, t.user_updated_time, t.encryption_applied
             FROM tags t
             JOIN note_tags nt ON nt.tag_id = t.id
             WHERE nt.note_id = ?1
             ORDER BY t.title COLLATE NOCASE ASC",
        )?;
        let rows = stmt.query_map([note_id.to_hex()], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, String>(1)?,
                r.get::<_, i64>(2)?,
                r.get::<_, i64>(3)?,
                r.get::<_, i64>(4)?,
                r.get::<_, i64>(5)?,
                r.get::<_, i64>(6)? != 0,
            ))
        })?;
        let mut out = Vec::new();
        for r in rows {
            let (id_s, title, ct, ut, uct, uut, enc) = r?;
            out.push(Tag {
                id: parse_id(&id_s)?,
                title,
                created_time: ct,
                updated_time: ut,
                user_created_time: uct,
                user_updated_time: uut,
                encryption_applied: enc,
            });
        }
        Ok(out)
    }

    /// Attaches a tag by title (creating the tag if it doesn't yet exist) to a note.
    pub fn add_tag_to_note(&self, note_id: JotId, tag_title: &str) -> CoreResult<Tag> {
        let tag = self.create_tag(tag_title)?;
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        let exists: bool = tx.query_row(
            "SELECT EXISTS(SELECT 1 FROM note_tags WHERE note_id = ?1 AND tag_id = ?2)",
            params![note_id.to_hex(), tag.id.to_hex()],
            |r| r.get(0),
        )?;

        if !exists {
            let now = now_ms();
            let nt = NoteTag {
                id: JotId::new(),
                note_id,
                tag_id: tag.id,
                created_time: now,
                updated_time: now,
                encryption_applied: false,
            };
            upsert_note_tag_tx(&tx, &nt)?;
            mark_dirty_tx(&tx, nt.id, ItemType::NoteTag, false)?;
        }

        tx.commit()?;
        Ok(tag)
    }

    pub fn remove_tag_from_note(&self, note_id: JotId, tag_id: JotId) -> CoreResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let mut stmt = tx.prepare("SELECT id FROM note_tags WHERE note_id = ?1 AND tag_id = ?2")?;
        let ids: Vec<String> = stmt
            .query_map(params![note_id.to_hex(), tag_id.to_hex()], |r| r.get(0))?
            .collect::<Result<Vec<_>, _>>()?;
        drop(stmt);

        for id_str in ids {
            let nt_id = parse_id(&id_str)?;
            tx.execute("DELETE FROM note_tags WHERE id = ?1", [&id_str])?;
            mark_deleted_tx(&tx, nt_id, ItemType::NoteTag)?;
        }
        tx.commit()?;
        Ok(())
    }

    pub fn list_notes_by_tag(
        &self,
        tag_id: JotId,
        sort: NoteSort,
        offset: usize,
        limit: usize,
    ) -> CoreResult<Vec<NoteSummary>> {
        let conn = self.lock()?;
        let order_clause = match sort {
            NoteSort::UpdatedDesc => "n.user_updated_time DESC, n.updated_time DESC",
            NoteSort::UpdatedAsc => "n.user_updated_time ASC, n.updated_time ASC",
            NoteSort::CreatedDesc => "n.user_created_time DESC, n.created_time DESC",
            NoteSort::CreatedAsc => "n.user_created_time ASC, n.created_time ASC",
            NoteSort::TitleAsc => "n.title COLLATE NOCASE ASC",
            NoteSort::TitleDesc => "n.title COLLATE NOCASE DESC",
            NoteSort::OrderAsc => {
                "CASE WHEN n.sort_order = 0 THEN 1 ELSE 0 END ASC, n.sort_order ASC, n.user_updated_time DESC"
            }
            NoteSort::OrderDesc => {
                "CASE WHEN n.sort_order = 0 THEN 1 ELSE 0 END ASC, n.sort_order DESC, n.user_updated_time DESC"
            }
        };
        let sql = format!(
            "SELECT n.id, n.parent_id, n.title, substr(n.body, 1, 300),
                    n.updated_time, n.user_updated_time, n.is_todo, n.todo_due,
                    n.todo_completed, n.is_conflict, n.sort_order, n.is_pinned
             FROM notes n
             JOIN note_tags nt ON nt.note_id = n.id
             WHERE nt.tag_id = ?1 AND n.deleted_time IS NULL
             ORDER BY {order_clause}
             LIMIT ?2 OFFSET ?3"
        );
        let mut stmt = conn.prepare(&sql)?;
        let rows = stmt.query_map(
            params![tag_id.to_hex(), limit.min(50_000) as i64, offset as i64],
            map_summary,
        )?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r??);
        }
        Ok(out)
    }

    // ========================================================================
    // Todos
    // ========================================================================

    pub fn create_todo(
        &self,
        parent_id: Option<JotId>,
        title: impl Into<String>,
        body: impl Into<String>,
        todo_due: Option<i64>,
    ) -> CoreResult<Note> {
        let mut note = Note::new(parent_id, title, body);
        note.is_todo = true;
        note.todo_due = todo_due;
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        upsert_note_tx(&tx, &note)?;
        mark_dirty_tx(&tx, note.id, ItemType::Note, false)?;
        tx.commit()?;
        Ok(note)
    }

    pub fn toggle_todo_completed(&self, note_id: JotId) -> CoreResult<Note> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let mut note = get_note_tx(&tx, note_id)?
            .ok_or_else(|| CoreError::NotFound(format!("note {note_id}")))?;
        let now = now_ms();
        note.is_todo = true;
        note.todo_completed = if note.todo_completed.is_some() {
            None
        } else {
            Some(now)
        };
        note.updated_time = now;
        note.user_updated_time = now;
        upsert_note_tx(&tx, &note)?;
        mark_dirty_tx(&tx, note.id, ItemType::Note, false)?;
        tx.commit()?;
        Ok(note)
    }

    pub fn list_todos(
        &self,
        include_completed: bool,
        sort: NoteSort,
        offset: usize,
        limit: usize,
    ) -> CoreResult<Vec<NoteSummary>> {
        let conn = self.lock()?;
        let order_clause = note_sort_clause(sort);
        let filter = if include_completed {
            "is_todo = 1 AND deleted_time IS NULL"
        } else {
            "is_todo = 1 AND todo_completed IS NULL AND deleted_time IS NULL"
        };
        let sql = format!(
            "SELECT id, parent_id, title, substr(body, 1, 300),
                    updated_time, user_updated_time, is_todo, todo_due,
                    todo_completed, is_conflict, sort_order, is_pinned
             FROM notes
             WHERE {filter}
             ORDER BY CASE WHEN todo_completed IS NULL THEN 0 ELSE 1 END ASC, {order_clause}
             LIMIT ?1 OFFSET ?2"
        );
        let mut stmt = conn.prepare(&sql)?;
        let rows = stmt.query_map(
            params![limit.min(50_000) as i64, offset as i64],
            map_summary,
        )?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r??);
        }
        Ok(out)
    }

    pub fn open_todo_count(&self) -> CoreResult<usize> {
        let conn = self.lock()?;
        let count: i64 = conn.query_row(
            "SELECT COUNT(*) FROM notes WHERE is_todo = 1 AND todo_completed IS NULL AND deleted_time IS NULL",
            [],
            |r| r.get(0),
        )?;
        Ok(count.max(0) as usize)
    }

    // ========================================================================
    // Trash (Soft Delete, Restore, Purge, Empty Trash)
    // ========================================================================

    pub fn trash_note(&self, id: JotId) -> CoreResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let mut note =
            get_note_tx(&tx, id)?.ok_or_else(|| CoreError::NotFound(format!("note {id}")))?;
        let now = now_ms();
        note.deleted_time = Some(now);
        note.updated_time = now;
        upsert_note_tx(&tx, &note)?;
        mark_dirty_tx(&tx, note.id, ItemType::Note, false)?;
        tx.commit()?;
        Ok(())
    }

    pub fn trash_folder(&self, id: JotId) -> CoreResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let now = now_ms();

        // Collect folder + descendant folders via BFS.
        let mut folder_ids = vec![id];
        let mut idx = 0;
        while idx < folder_ids.len() {
            let cur = folder_ids[idx].to_hex();
            idx += 1;
            let mut stmt =
                tx.prepare("SELECT id FROM folders WHERE parent_id = ?1 AND deleted_time IS NULL")?;
            let children: Vec<String> = stmt
                .query_map([cur], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            for cid in children {
                folder_ids.push(parse_id(&cid)?);
            }
        }

        for fid in &folder_ids {
            let mut stmt =
                tx.prepare("SELECT id FROM notes WHERE parent_id = ?1 AND deleted_time IS NULL")?;
            let nids: Vec<String> = stmt
                .query_map([fid.to_hex()], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            drop(stmt);
            for nid_str in nids {
                let nid = parse_id(&nid_str)?;
                tx.execute(
                    "UPDATE notes SET deleted_time = ?1, updated_time = ?1 WHERE id = ?2",
                    params![now, nid_str],
                )?;
                mark_dirty_tx(&tx, nid, ItemType::Note, false)?;
            }
        }

        for fid in folder_ids {
            tx.execute(
                "UPDATE folders SET deleted_time = ?1, updated_time = ?1 WHERE id = ?2",
                params![now, fid.to_hex()],
            )?;
            mark_dirty_tx(&tx, fid, ItemType::Folder, false)?;
        }

        tx.commit()?;
        Ok(())
    }

    pub fn restore_note(&self, id: JotId) -> CoreResult<Note> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let mut note =
            get_note_tx(&tx, id)?.ok_or_else(|| CoreError::NotFound(format!("note {id}")))?;
        let now = now_ms();

        // If the note's parent folder chain is also in trash, restore it so the note isn't orphaned.
        let mut cur_parent = note.parent_id;
        while let Some(pid) = cur_parent {
            if let Some(mut folder) = get_folder_tx(&tx, pid)? {
                cur_parent = folder.parent_id;
                if folder.deleted_time.is_some() {
                    folder.deleted_time = None;
                    folder.updated_time = now;
                    upsert_folder_tx(&tx, &folder)?;
                    mark_dirty_tx(&tx, folder.id, ItemType::Folder, false)?;
                }
            } else {
                break;
            }
        }

        note.deleted_time = None;
        note.updated_time = now;
        upsert_note_tx(&tx, &note)?;
        mark_dirty_tx(&tx, note.id, ItemType::Note, false)?;
        tx.commit()?;
        Ok(note)
    }

    pub fn purge_note(&self, id: JotId) -> CoreResult<()> {
        self.delete_note(id)
    }

    pub fn empty_trash(&self) -> CoreResult<usize> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        let mut stmt = tx.prepare("SELECT id FROM notes WHERE deleted_time IS NOT NULL")?;
        let note_ids: Vec<String> = stmt
            .query_map([], |r| r.get(0))?
            .collect::<Result<Vec<_>, _>>()?;
        drop(stmt);

        let purged = note_ids.len();
        for nid_str in note_ids {
            let nid = parse_id(&nid_str)?;
            tx.execute("DELETE FROM notes WHERE id = ?1", [&nid_str])?;
            mark_deleted_tx(&tx, nid, ItemType::Note)?;
        }

        let mut fstmt = tx.prepare("SELECT id FROM folders WHERE deleted_time IS NOT NULL")?;
        let folder_ids: Vec<String> = fstmt
            .query_map([], |r| r.get(0))?
            .collect::<Result<Vec<_>, _>>()?;
        drop(fstmt);

        for fid_str in folder_ids {
            let fid = parse_id(&fid_str)?;
            tx.execute("DELETE FROM folders WHERE id = ?1", [&fid_str])?;
            mark_deleted_tx(&tx, fid, ItemType::Folder)?;
        }

        tx.commit()?;
        Ok(purged)
    }

    /// Permanently deletes trashed notes and folders whose `deleted_time` is older than `max_age_days`.
    pub fn prune_trash(&self, max_age_days: u64) -> CoreResult<usize> {
        let cutoff = now_ms().saturating_sub((max_age_days as i64).saturating_mul(86_400_000));
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        let mut stmt = tx
            .prepare("SELECT id FROM notes WHERE deleted_time IS NOT NULL AND deleted_time < ?1")?;
        let note_ids: Vec<String> = stmt
            .query_map([cutoff], |r| r.get(0))?
            .collect::<Result<Vec<_>, _>>()?;
        drop(stmt);

        let purged = note_ids.len();
        for nid_str in note_ids {
            let nid = parse_id(&nid_str)?;
            tx.execute("DELETE FROM notes WHERE id = ?1", [&nid_str])?;
            mark_deleted_tx(&tx, nid, ItemType::Note)?;
        }

        let mut fstmt = tx.prepare(
            "SELECT id FROM folders WHERE deleted_time IS NOT NULL AND deleted_time < ?1",
        )?;
        let folder_ids: Vec<String> = fstmt
            .query_map([cutoff], |r| r.get(0))?
            .collect::<Result<Vec<_>, _>>()?;
        drop(fstmt);

        for fid_str in folder_ids {
            let fid = parse_id(&fid_str)?;
            tx.execute("DELETE FROM folders WHERE id = ?1", [&fid_str])?;
            mark_deleted_tx(&tx, fid, ItemType::Folder)?;
        }

        tx.commit()?;
        Ok(purged)
    }

    pub fn list_trashed_notes(
        &self,
        offset: usize,
        limit: usize,
    ) -> CoreResult<Vec<TrashedNoteSummary>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id, parent_id, title, substr(body, 1, 300), deleted_time, updated_time
             FROM notes
             WHERE deleted_time IS NOT NULL
             ORDER BY deleted_time DESC
             LIMIT ?1 OFFSET ?2",
        )?;
        let rows = stmt.query_map(params![limit.min(1000) as i64, offset as i64], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, Option<String>>(1)?,
                r.get::<_, String>(2)?,
                r.get::<_, String>(3)?,
                r.get::<_, i64>(4)?,
                r.get::<_, i64>(5)?,
            ))
        })?;
        let mut out = Vec::new();
        for r in rows {
            let (id_s, pid_s, title, raw, deleted_time, updated_time) = r?;
            out.push(TrashedNoteSummary {
                id: parse_id(&id_s)?,
                parent_id: parse_opt_id(pid_s)?,
                title,
                excerpt: make_excerpt(&raw, 120),
                deleted_time,
                updated_time,
            });
        }
        Ok(out)
    }

    pub fn list_trashed_folders(&self) -> CoreResult<Vec<TrashedFolderSummary>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT f.id, f.parent_id, f.title, f.deleted_time, f.updated_time,
                    (SELECT COUNT(*) FROM notes n WHERE n.parent_id = f.id AND n.deleted_time IS NOT NULL) AS note_count
             FROM folders f
             WHERE f.deleted_time IS NOT NULL
             ORDER BY f.deleted_time DESC, f.title COLLATE NOCASE ASC",
        )?;
        let rows = stmt.query_map([], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, Option<String>>(1)?,
                r.get::<_, String>(2)?,
                r.get::<_, i64>(3)?,
                r.get::<_, i64>(4)?,
                r.get::<_, i64>(5)?,
            ))
        })?;
        let mut out = Vec::new();
        for r in rows {
            let (id_s, pid_s, title, deleted_time, updated_time, note_count) = r?;
            out.push(TrashedFolderSummary {
                id: parse_id(&id_s)?,
                parent_id: parse_opt_id(pid_s)?,
                title,
                note_count: note_count.max(0) as usize,
                deleted_time,
                updated_time,
            });
        }
        Ok(out)
    }

    /// Restores a trashed folder, its ancestor chain (if also trashed), all descendant trashed
    /// subfolders, and all trashed notes inside them. Returns total restored notes count.
    pub fn restore_folder(&self, id: JotId) -> CoreResult<usize> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let now = now_ms();

        let target =
            get_folder_tx(&tx, id)?.ok_or_else(|| CoreError::NotFound(format!("folder {id}")))?;

        // 1. Restore trashed ancestor chain so restored folder is visible in the notebook tree.
        let mut cur_parent = target.parent_id;
        while let Some(pid) = cur_parent {
            if let Some(mut parent_f) = get_folder_tx(&tx, pid)? {
                cur_parent = parent_f.parent_id;
                if parent_f.deleted_time.is_some() {
                    parent_f.deleted_time = None;
                    parent_f.updated_time = now;
                    upsert_folder_tx(&tx, &parent_f)?;
                    mark_dirty_tx(&tx, parent_f.id, ItemType::Folder, false)?;
                }
            } else {
                break;
            }
        }

        // 2. Collect folder + all trashed descendant folders via BFS.
        let mut folder_ids = vec![id];
        let mut idx = 0;
        while idx < folder_ids.len() {
            let cur = folder_ids[idx].to_hex();
            idx += 1;
            let mut stmt = tx.prepare(
                "SELECT id FROM folders WHERE parent_id = ?1 AND deleted_time IS NOT NULL",
            )?;
            let kids: Vec<String> = stmt
                .query_map([cur], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            for cid in kids {
                folder_ids.push(parse_id(&cid)?);
            }
        }

        // 3. Restore folders and their trashed notes.
        let mut restored_notes = 0usize;
        for fid in &folder_ids {
            tx.execute(
                "UPDATE folders SET deleted_time = NULL, updated_time = ?1 WHERE id = ?2",
                params![now, fid.to_hex()],
            )?;
            mark_dirty_tx(&tx, *fid, ItemType::Folder, false)?;

            let mut nstmt = tx.prepare(
                "SELECT id FROM notes WHERE parent_id = ?1 AND deleted_time IS NOT NULL",
            )?;
            let nids: Vec<String> = nstmt
                .query_map([fid.to_hex()], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            drop(nstmt);
            for nid_str in nids {
                let nid = parse_id(&nid_str)?;
                tx.execute(
                    "UPDATE notes SET deleted_time = NULL, updated_time = ?1 WHERE id = ?2",
                    params![now, nid_str],
                )?;
                mark_dirty_tx(&tx, nid, ItemType::Note, false)?;
                restored_notes += 1;
            }
        }

        tx.commit()?;
        Ok(restored_notes)
    }

    /// Permanently purges a trashed folder, its descendant trashed folders, and their trashed notes.
    pub fn purge_folder(&self, id: JotId) -> CoreResult<usize> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        let mut folder_ids = vec![id];
        let mut idx = 0;
        while idx < folder_ids.len() {
            let cur = folder_ids[idx].to_hex();
            idx += 1;
            let mut stmt = tx.prepare(
                "SELECT id FROM folders WHERE parent_id = ?1 AND deleted_time IS NOT NULL",
            )?;
            let kids: Vec<String> = stmt
                .query_map([cur], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            for cid in kids {
                folder_ids.push(parse_id(&cid)?);
            }
        }

        let mut purged_notes = 0usize;
        for fid in &folder_ids {
            let mut nstmt = tx.prepare(
                "SELECT id FROM notes WHERE parent_id = ?1 AND deleted_time IS NOT NULL",
            )?;
            let nids: Vec<String> = nstmt
                .query_map([fid.to_hex()], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            drop(nstmt);
            for nid_str in nids {
                let nid = parse_id(&nid_str)?;
                tx.execute("DELETE FROM notes WHERE id = ?1", [&nid_str])?;
                mark_deleted_tx(&tx, nid, ItemType::Note)?;
                purged_notes += 1;
            }
        }

        for fid in folder_ids {
            tx.execute("DELETE FROM folders WHERE id = ?1", [fid.to_hex()])?;
            mark_deleted_tx(&tx, fid, ItemType::Folder)?;
        }

        tx.commit()?;
        Ok(purged_notes)
    }

    pub fn trash_count(&self) -> CoreResult<usize> {
        let conn = self.lock()?;
        let note_cnt: i64 = conn.query_row(
            "SELECT COUNT(*) FROM notes WHERE deleted_time IS NOT NULL",
            [],
            |r| r.get(0),
        )?;
        let folder_cnt: i64 = conn.query_row(
            "SELECT COUNT(*) FROM folders WHERE deleted_time IS NOT NULL",
            [],
            |r| r.get(0),
        )?;
        Ok((note_cnt.max(0) + folder_cnt.max(0)) as usize)
    }

    // ========================================================================
    // Conflicts Smart View & Resolution
    // ========================================================================

    pub fn list_conflict_notes(&self, offset: usize, limit: usize) -> CoreResult<Vec<NoteSummary>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id, parent_id, title, substr(body, 1, 300),
                    updated_time, user_updated_time, is_todo, todo_due,
                    todo_completed, is_conflict, sort_order, is_pinned
             FROM notes
             WHERE is_conflict = 1 AND deleted_time IS NULL
             ORDER BY updated_time DESC
             LIMIT ?1 OFFSET ?2",
        )?;
        let rows = stmt.query_map(
            params![limit.min(50_000) as i64, offset as i64],
            map_summary,
        )?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r??);
        }
        Ok(out)
    }

    pub fn conflict_count(&self) -> CoreResult<usize> {
        let conn = self.lock()?;
        let count: i64 = conn.query_row(
            "SELECT COUNT(*) FROM notes WHERE is_conflict = 1 AND deleted_time IS NULL",
            [],
            |r| r.get(0),
        )?;
        Ok(count.max(0) as usize)
    }

    /// Resolves a conflict copy into a normal note, optionally moving it to `target_folder_id`.
    pub fn resolve_conflict(
        &self,
        note_id: JotId,
        target_folder_id: Option<JotId>,
    ) -> CoreResult<Note> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let mut note = get_note_tx(&tx, note_id)?
            .ok_or_else(|| CoreError::NotFound(format!("note {note_id}")))?;
        let now = now_ms();
        note.is_conflict = false;
        note.conflict_original_id = None;
        if let Some(stripped) = note.title.strip_suffix(" (冲突副本)") {
            note.title = stripped.to_string();
        }
        if let Some(fid) = target_folder_id {
            note.parent_id = Some(fid);
        }
        note.updated_time = now;
        note.user_updated_time = now;
        upsert_note_tx(&tx, &note)?;
        mark_dirty_tx(&tx, note.id, ItemType::Note, false)?;
        tx.commit()?;
        Ok(note)
    }

    /// Overwrites the original note (`conflict_original_id`) using this conflict copy's title & body,
    /// saving a safety revision snapshot of the original note first, then deleting the conflict copy.
    pub fn overwrite_note_from_conflict(&self, conflict_note_id: JotId) -> CoreResult<Note> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let conflict = get_note_tx(&tx, conflict_note_id)?
            .ok_or_else(|| CoreError::NotFound(format!("conflict note {conflict_note_id}")))?;
        let orig_id = conflict
            .conflict_original_id
            .ok_or_else(|| CoreError::InvalidInput("此冲突副本没有关联的原笔记 ID".to_string()))?;
        let mut orig = get_note_tx(&tx, orig_id)?
            .ok_or_else(|| CoreError::NotFound(format!("original note {orig_id}")))?;
        let now = now_ms();

        // Save safety revision of the original note before overwriting.
        let safety_rev = Revision {
            id: JotId::new(),
            item_type: ItemType::Note,
            item_id: orig.id,
            title: orig.title.clone(),
            body: orig.body.clone(),
            created_time: now,
            updated_time: now,
            encryption_applied: false,
        };
        tx.execute(
            "INSERT INTO revisions(id, item_type, item_id, title, body, created_time, updated_time, encryption_applied)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, 0)",
            params![
                safety_rev.id.to_hex(),
                i64::from(ItemType::Note.as_u8()),
                safety_rev.item_id.to_hex(),
                safety_rev.title,
                safety_rev.body,
                safety_rev.created_time,
                safety_rev.updated_time,
            ],
        )?;
        mark_dirty_tx(&tx, safety_rev.id, ItemType::Revision, false)?;

        let clean_title = conflict
            .title
            .strip_suffix(" (冲突副本)")
            .unwrap_or(&conflict.title)
            .to_string();
        orig.title = clean_title;
        orig.body = conflict.body;
        orig.deleted_time = None;
        orig.updated_time = now.saturating_add(1);
        orig.user_updated_time = orig.updated_time;
        upsert_note_tx(&tx, &orig)?;
        mark_dirty_tx(&tx, orig.id, ItemType::Note, false)?;

        // Remove the conflict copy cleanly.
        tx.execute("DELETE FROM notes WHERE id = ?1", [conflict.id.to_hex()])?;
        tx.execute(
            "DELETE FROM note_tags WHERE note_id = ?1",
            [conflict.id.to_hex()],
        )?;
        mark_deleted_tx(&tx, conflict.id, ItemType::Note)?;

        tx.commit()?;
        Ok(orig)
    }

    // ========================================================================
    // Import / Export Helpers (preserve original IDs and timestamps)
    // ========================================================================

    pub fn import_folder(&self, folder: &Folder) -> CoreResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        upsert_folder_tx(&tx, folder)?;
        mark_dirty_tx(&tx, folder.id, ItemType::Folder, false)?;
        tx.commit()?;
        Ok(())
    }

    pub fn import_note(&self, note: &Note) -> CoreResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        upsert_note_tx(&tx, note)?;
        mark_dirty_tx(&tx, note.id, ItemType::Note, false)?;
        tx.commit()?;
        Ok(())
    }

    pub fn import_tag(&self, tag: &Tag) -> CoreResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        upsert_tag_tx(&tx, tag)?;
        mark_dirty_tx(&tx, tag.id, ItemType::Tag, false)?;
        tx.commit()?;
        Ok(())
    }

    pub fn import_note_tag(&self, nt: &NoteTag) -> CoreResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        upsert_note_tag_tx(&tx, nt)?;
        mark_dirty_tx(&tx, nt.id, ItemType::NoteTag, false)?;
        tx.commit()?;
        Ok(())
    }

    pub fn import_resource(&self, resource: &Resource, blob: Option<&[u8]>) -> CoreResult<()> {
        if let Some(bytes) = blob {
            self.write_resource_blob(resource.id, bytes)?;
        }
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        upsert_resource_tx(&tx, resource)?;
        mark_dirty_tx(&tx, resource.id, ItemType::Resource, false)?;
        tx.commit()?;
        Ok(())
    }

    pub fn list_all_folders_full(&self) -> CoreResult<Vec<Folder>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id FROM folders WHERE deleted_time IS NULL ORDER BY title COLLATE NOCASE ASC",
        )?;
        let ids: Vec<String> = stmt
            .query_map([], |r| r.get(0))?
            .collect::<Result<Vec<_>, _>>()?;
        drop(stmt);

        let mut out = Vec::with_capacity(ids.len());
        for id_str in ids {
            if let Some(folder) = get_folder_tx(&conn, parse_id(&id_str)?)? {
                out.push(folder);
            }
        }
        Ok(out)
    }

    pub fn list_all_notes_full(&self) -> CoreResult<Vec<Note>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id FROM notes WHERE deleted_time IS NULL ORDER BY updated_time DESC",
        )?;
        let ids: Vec<String> = stmt
            .query_map([], |r| r.get(0))?
            .collect::<Result<Vec<_>, _>>()?;
        drop(stmt);

        let mut out = Vec::with_capacity(ids.len());
        for id_str in ids {
            if let Some(note) = get_note_tx(&conn, parse_id(&id_str)?)? {
                out.push(note);
            }
        }
        Ok(out)
    }

    pub fn list_all_tags_full(&self) -> CoreResult<Vec<Tag>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id, title, created_time, updated_time, user_created_time, user_updated_time, encryption_applied
             FROM tags ORDER BY title COLLATE NOCASE ASC",
        )?;
        let rows = stmt.query_map([], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, String>(1)?,
                r.get::<_, i64>(2)?,
                r.get::<_, i64>(3)?,
                r.get::<_, i64>(4)?,
                r.get::<_, i64>(5)?,
                r.get::<_, i64>(6)? != 0,
            ))
        })?;
        let mut out = Vec::new();
        for r in rows {
            let (id_s, title, ct, ut, uct, uut, enc) = r?;
            out.push(Tag {
                id: parse_id(&id_s)?,
                title,
                created_time: ct,
                updated_time: ut,
                user_created_time: uct,
                user_updated_time: uut,
                encryption_applied: enc,
            });
        }
        Ok(out)
    }

    pub fn list_all_note_tags_full(&self) -> CoreResult<Vec<NoteTag>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id, note_id, tag_id, created_time, updated_time, encryption_applied
             FROM note_tags",
        )?;
        let rows = stmt.query_map([], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, String>(1)?,
                r.get::<_, String>(2)?,
                r.get::<_, i64>(3)?,
                r.get::<_, i64>(4)?,
                r.get::<_, i64>(5)? != 0,
            ))
        })?;
        let mut out = Vec::new();
        for r in rows {
            let (id_s, nid_s, tid_s, ct, ut, enc) = r?;
            out.push(NoteTag {
                id: parse_id(&id_s)?,
                note_id: parse_id(&nid_s)?,
                tag_id: parse_id(&tid_s)?,
                created_time: ct,
                updated_time: ut,
                encryption_applied: enc,
            });
        }
        Ok(out)
    }

    /// Lists all attachments along with which non-trashed notes reference each attachment.
    pub fn list_resources_with_usage(&self) -> CoreResult<Vec<ResourceUsage>> {
        let resources = self.list_resources()?;
        let notes = self.list_all_notes_full()?;
        let mut ref_map: std::collections::HashMap<JotId, Vec<ResourceNoteRef>> =
            std::collections::HashMap::new();
        for note in &notes {
            for linked in jot_model::extract_joplin_link_ids(&note.body) {
                ref_map.entry(linked).or_default().push(ResourceNoteRef {
                    id: note.id,
                    title: note.title.clone(),
                });
            }
        }
        let mut out = Vec::with_capacity(resources.len());
        for res in resources {
            let has_blob = self.has_resource_blob(res.id);
            let referenced_by = ref_map.remove(&res.id).unwrap_or_default();
            out.push(ResourceUsage {
                resource: res,
                has_blob,
                referenced_by,
            });
        }
        Ok(out)
    }

    /// Lists all active (non-trashed) notes that contain a `:/<target_id>` link pointing to `target_id`,
    /// along with a short contextual line excerpt around the link.
    pub fn list_backlinks(&self, target_id: JotId) -> CoreResult<Vec<BacklinkRef>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id, title, body FROM notes
             WHERE deleted_time IS NULL AND id != ?1 AND body LIKE '%:/%'
             ORDER BY user_updated_time DESC, updated_time DESC",
        )?;
        let rows = stmt
            .query_map(params![target_id.to_hex()], |r| {
                Ok((
                    r.get::<_, String>(0)?,
                    r.get::<_, String>(1)?,
                    r.get::<_, String>(2)?,
                ))
            })?
            .collect::<Result<Vec<_>, _>>()?;

        let target_hex = target_id.to_hex();
        let mut out = Vec::new();
        for (id_str, title, body) in rows {
            if jot_model::extract_joplin_link_ids(&body).contains(&target_id) {
                if let Ok(nid) = id_str.parse::<JotId>() {
                    let context_line = body
                        .lines()
                        .find(|l| l.to_ascii_lowercase().contains(&target_hex))
                        .map(|l| make_excerpt(l, 96))
                        .unwrap_or_default();
                    out.push(BacklinkRef {
                        id: nid,
                        title,
                        excerpt: context_line,
                    });
                }
            }
        }
        Ok(out)
    }

    /// Lists all outgoing `:/<id>` links referenced inside `note_id`, classifying them as
    /// `"note"`, `"resource"`, or `"broken"`.
    pub fn list_outgoing_links(&self, note_id: JotId) -> CoreResult<Vec<OutgoingLinkRef>> {
        let Some(note) = self.get_note(note_id)? else {
            return Ok(Vec::new());
        };
        let ids = jot_model::extract_joplin_link_ids(&note.body);
        if ids.is_empty() {
            return Ok(Vec::new());
        }
        let conn = self.lock()?;
        let mut seen = std::collections::HashSet::new();
        let mut out = Vec::new();
        for tid in ids {
            if !seen.insert(tid) {
                continue;
            }
            let hex = tid.to_hex();
            let note_title: Option<String> = conn
                .query_row(
                    "SELECT title FROM notes WHERE id = ?1 AND deleted_time IS NULL",
                    [&hex],
                    |r| r.get(0),
                )
                .optional()?;
            if let Some(title) = note_title {
                out.push(OutgoingLinkRef {
                    id: tid,
                    kind: "note".to_string(),
                    title,
                    broken: false,
                });
                continue;
            }
            let res_name: Option<String> = conn
                .query_row(
                    "SELECT CASE WHEN filename != '' THEN filename ELSE title END FROM resources WHERE id = ?1",
                    [&hex],
                    |r| r.get(0),
                )
                .optional()?;
            if let Some(name) = res_name {
                out.push(OutgoingLinkRef {
                    id: tid,
                    kind: "resource".to_string(),
                    title: name,
                    broken: false,
                });
            } else {
                out.push(OutgoingLinkRef {
                    id: tid,
                    kind: "broken".to_string(),
                    title: format!("断链 :/{}", &hex[..hex.len().min(8)]),
                    broken: true,
                });
            }
        }
        Ok(out)
    }

    /// Merges multiple notes into a single new note (joining sections with `---` and unioning tags),
    /// then safely moves the source notes into Trash so they can be recovered if needed.
    pub fn merge_notes(&self, note_ids: &[JotId], new_title: &str) -> CoreResult<Note> {
        if note_ids.len() < 2 {
            return Err(CoreError::InvalidInput(
                "至少需要选择 2 篇笔记进行合并".into(),
            ));
        }
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let mut source_notes = Vec::new();
        for &nid in note_ids {
            if let Some(n) = get_note_tx(&tx, nid)? {
                if n.deleted_time.is_none() {
                    source_notes.push(n);
                }
            }
        }
        if source_notes.len() < 2 {
            return Err(CoreError::InvalidInput("有效待合并笔记不足 2 篇".into()));
        }

        let parent_id = source_notes[0].parent_id;
        let title = if new_title.trim().is_empty() {
            source_notes[0].title.clone()
        } else {
            new_title.trim().to_string()
        };

        let mut sections = Vec::with_capacity(source_notes.len());
        for n in &source_notes {
            let mut sec = String::new();
            if !n.title.trim().is_empty() {
                sec.push_str("## ");
                sec.push_str(n.title.trim());
                sec.push_str("\n\n");
            }
            sec.push_str(n.body.trim());
            sections.push(sec);
        }
        let merged_body = sections.join("\n\n---\n\n");
        let merged = Note::new(parent_id, title, merged_body);
        upsert_note_tx(&tx, &merged)?;
        mark_dirty_tx(&tx, merged.id, ItemType::Note, false)?;

        // Union all tags from source notes onto the merged note
        let mut tag_ids = std::collections::HashSet::new();
        for n in &source_notes {
            let mut stmt = tx.prepare("SELECT tag_id FROM note_tags WHERE note_id = ?1")?;
            let tids: Vec<String> = stmt
                .query_map([n.id.to_hex()], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            for tid in tids {
                tag_ids.insert(tid);
            }
        }
        let now = now_ms();
        for tid_s in tag_ids {
            let tid = parse_id(&tid_s)?;
            let nt = NoteTag {
                id: JotId::new(),
                note_id: merged.id,
                tag_id: tid,
                created_time: now,
                updated_time: now,
                encryption_applied: false,
            };
            tx.execute(
                "INSERT INTO note_tags(id, note_id, tag_id, created_time, updated_time, encryption_applied)
                 VALUES (?1, ?2, ?3, ?4, ?5, 0)",
                params![nt.id.to_hex(), nt.note_id.to_hex(), nt.tag_id.to_hex(), nt.created_time, nt.updated_time],
            )?;
            mark_dirty_tx(&tx, nt.id, ItemType::NoteTag, false)?;
        }

        // Safely move original notes to Trash
        for n in &source_notes {
            tx.execute(
                "UPDATE notes SET deleted_time = ?1, updated_time = ?1 WHERE id = ?2",
                params![now, n.id.to_hex()],
            )?;
            mark_dirty_tx(&tx, n.id, ItemType::Note, false)?;
        }

        tx.commit()?;
        Ok(merged)
    }

    /// Removes a tag (by title, case-insensitive) from all specified notes.
    pub fn remove_tag_from_notes(&self, note_ids: &[JotId], tag_title: &str) -> CoreResult<usize> {
        let trimmed = tag_title.trim();
        if trimmed.is_empty() || note_ids.is_empty() {
            return Ok(0);
        }
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let tag_id_opt: Option<String> = tx
            .query_row(
                "SELECT id FROM tags WHERE lower(title) = lower(?1) LIMIT 1",
                [trimmed],
                |r| r.get(0),
            )
            .optional()?;
        let Some(tag_id_hex) = tag_id_opt else {
            return Ok(0);
        };
        let mut removed = 0usize;
        for &nid in note_ids {
            let mut stmt =
                tx.prepare("SELECT id FROM note_tags WHERE note_id = ?1 AND tag_id = ?2")?;
            let nt_ids: Vec<String> = stmt
                .query_map(params![nid.to_hex(), &tag_id_hex], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            drop(stmt);
            for ntid_s in nt_ids {
                let ntid = parse_id(&ntid_s)?;
                tx.execute("DELETE FROM note_tags WHERE id = ?1", [&ntid_s])?;
                mark_deleted_tx(&tx, ntid, ItemType::NoteTag)?;
                removed += 1;
            }
        }
        tx.commit()?;
        Ok(removed)
    }

    /// Lists all active uncompleted todos that have an alarm (`todo_due IS NOT NULL`), without small caps.
    pub fn list_due_todos(&self) -> CoreResult<Vec<NoteSummary>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id, parent_id, title, substr(body, 1, 300),
                    updated_time, user_updated_time, is_todo, todo_due,
                    todo_completed, is_conflict, sort_order, is_pinned
             FROM notes
             WHERE is_todo = 1 AND todo_due IS NOT NULL AND todo_completed IS NULL AND deleted_time IS NULL
             ORDER BY todo_due ASC",
        )?;
        let rows = stmt.query_map([], map_summary)?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r??);
        }
        Ok(out)
    }

    /// Runs a comprehensive database & attachment health check:
    /// 1. SQLite `PRAGMA integrity_check`
    /// 2. Verifies every resource blob exists on disk and matches its stored SHA-256 hash
    /// 3. Detects broken internal `:/<id>` links across all active notes
    pub fn run_integrity_check(&self) -> CoreResult<IntegrityReport> {
        let (sqlite_messages, total_notes, total_folders, active_notes, known_note_ids, resources) = {
            let conn = self.lock()?;
            let mut pr = conn.prepare("PRAGMA integrity_check")?;
            let msgs: Vec<String> = pr
                .query_map([], |r| r.get::<_, String>(0))?
                .collect::<Result<Vec<_>, _>>()?;
            drop(pr);

            let total_notes: i64 = conn.query_row(
                "SELECT COUNT(*) FROM notes WHERE deleted_time IS NULL",
                [],
                |r| r.get(0),
            )?;
            let total_folders: i64 = conn.query_row(
                "SELECT COUNT(*) FROM folders WHERE deleted_time IS NULL",
                [],
                |r| r.get(0),
            )?;

            let mut nstmt =
                conn.prepare("SELECT id, title, body FROM notes WHERE deleted_time IS NULL")?;
            let active_notes: Vec<(String, String, String)> = nstmt
                .query_map([], |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?)))?
                .collect::<Result<Vec<_>, _>>()?;
            drop(nstmt);

            let known_note_ids: std::collections::HashSet<JotId> = active_notes
                .iter()
                .filter_map(|(id_s, _, _)| JotId::from_str(id_s).ok())
                .collect();

            let mut rstmt = conn.prepare(
                "SELECT id, title, mime, filename, file_extension, size, sha256,
                        created_time, updated_time, user_created_time, user_updated_time,
                        encryption_applied, blob_updated_time
                 FROM resources",
            )?;
            let mut resources = Vec::new();
            for row in rstmt.query_map([], map_resource_row)? {
                resources.push(row??);
            }
            (
                msgs,
                total_notes.max(0) as usize,
                total_folders.max(0) as usize,
                active_notes,
                known_note_ids,
                resources,
            )
        };

        let sqlite_ok = sqlite_messages.len() == 1 && sqlite_messages[0].eq_ignore_ascii_case("ok");

        let mut known_res_ids = std::collections::HashSet::with_capacity(resources.len());
        let mut missing_blobs = Vec::new();
        let mut corrupt_blobs = Vec::new();
        for res in &resources {
            known_res_ids.insert(res.id);
            let label = if res.filename.is_empty() {
                res.title.clone()
            } else {
                res.filename.clone()
            };
            match self.read_raw_blob(res.id)? {
                None => missing_blobs.push(ResourceNoteRef {
                    id: res.id,
                    title: label,
                }),
                Some(bytes) => {
                    if let Some(expected_sha) = res.sha256.as_deref().filter(|s| !s.is_empty()) {
                        let actual = hex::encode(Sha256::digest(&bytes));
                        if !actual.eq_ignore_ascii_case(expected_sha) {
                            corrupt_blobs.push(ResourceNoteRef {
                                id: res.id,
                                title: label,
                            });
                        }
                    }
                }
            }
        }

        let mut broken_links = Vec::new();
        for (id_s, title, body) in active_notes {
            if !body.contains(":/") {
                continue;
            }
            let Ok(nid) = JotId::from_str(&id_s) else {
                continue;
            };
            for tid in jot_model::extract_joplin_link_ids(&body) {
                if !known_note_ids.contains(&tid) && !known_res_ids.contains(&tid) {
                    broken_links.push(BrokenLinkRef {
                        note_id: nid,
                        note_title: title.clone(),
                        target_id: tid,
                    });
                }
            }
        }

        Ok(IntegrityReport {
            sqlite_ok,
            sqlite_messages,
            total_notes,
            total_folders,
            total_resources: resources.len(),
            missing_blobs,
            corrupt_blobs,
            broken_links,
        })
    }

    /// Deletes all attachment resources not referenced by any active OR trashed note.
    /// Returns `(deleted_count, freed_bytes)`.
    pub fn delete_unused_resources(&self) -> CoreResult<(usize, u64)> {
        let resources = self.list_resources()?;
        let referenced: std::collections::HashSet<JotId> = {
            let conn = self.lock()?;
            let mut stmt = conn.prepare("SELECT body FROM notes")?;
            let bodies: Vec<String> = stmt
                .query_map([], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            let mut set = std::collections::HashSet::new();
            for body in bodies {
                for id in jot_model::extract_joplin_link_ids(&body) {
                    set.insert(id);
                }
            }
            set
        };

        let mut deleted = 0usize;
        let mut freed_bytes = 0u64;
        for res in resources {
            if !referenced.contains(&res.id) {
                let sz = res.size.max(0) as u64;
                self.delete_resource(res.id)?;
                deleted += 1;
                freed_bytes = freed_bytes.saturating_add(sz);
            }
        }
        Ok((deleted, freed_bytes))
    }

    /// Returns diagnostic counters for Tools -> Synchronisation status.
    pub fn sync_diagnostics(&self) -> CoreResult<SyncDiagnostics> {
        let settings = self.get_settings()?;
        let e2ee = self.e2ee_status()?;
        let cursor = self.get_sync_cursor()?;
        let conn = self.lock()?;
        let count = |sql: &str| -> CoreResult<usize> {
            let c: i64 = conn.query_row(sql, [], |r| r.get(0))?;
            Ok(c.max(0) as usize)
        };
        let total_resource_bytes: i64 =
            conn.query_row("SELECT COALESCE(SUM(size), 0) FROM resources", [], |r| {
                r.get(0)
            })?;
        Ok(SyncDiagnostics {
            sync_target: settings.effective_sync_target().to_string(),
            folders: count("SELECT COUNT(*) FROM folders WHERE deleted_time IS NULL")?,
            notes: count("SELECT COUNT(*) FROM notes WHERE deleted_time IS NULL")?,
            todos: count("SELECT COUNT(*) FROM notes WHERE is_todo = 1 AND deleted_time IS NULL")?,
            tags: count("SELECT COUNT(*) FROM tags")?,
            resources: count("SELECT COUNT(*) FROM resources")?,
            revisions: count("SELECT COUNT(*) FROM revisions")?,
            trashed_notes: count("SELECT COUNT(*) FROM notes WHERE deleted_time IS NOT NULL")?,
            conflicts: count(
                "SELECT COUNT(*) FROM notes WHERE is_conflict = 1 AND deleted_time IS NULL",
            )?,
            dirty_items: count("SELECT COUNT(*) FROM sync_state WHERE dirty = 1")?,
            sync_cursor: cursor,
            e2ee_enabled: e2ee.enabled,
            e2ee_unlocked: e2ee.unlocked,
            total_resource_bytes: total_resource_bytes.max(0) as u64,
        })
    }

    /// Marks every local item dirty and clears remote sync cursor/WebDAV cache so next sync re-uploads all local data.
    pub fn requeue_all_for_upload(&self) -> CoreResult<usize> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        tx.execute("DELETE FROM sync_state", [])?;
        tx.execute(
            "DELETE FROM kv WHERE key IN ('sync_cursor', 'webdav_remote_state')",
            [],
        )?;

        let mut total = 0usize;
        let tables = [
            ("folders", ItemType::Folder),
            ("tags", ItemType::Tag),
            ("resources", ItemType::Resource),
            ("notes", ItemType::Note),
            ("note_tags", ItemType::NoteTag),
            ("revisions", ItemType::Revision),
        ];
        for (table, ty) in tables {
            let mut stmt = tx.prepare(&format!("SELECT id FROM {table}"))?;
            let ids: Vec<String> = stmt
                .query_map([], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            drop(stmt);
            for id_s in ids {
                let id = parse_id(&id_s)?;
                mark_dirty_tx(&tx, id, ty, false)?;
                total += 1;
            }
        }
        tx.commit()?;
        Ok(total)
    }

    /// Clears all local notes/folders/tags/resources/revisions and sync state (preserving settings & E2EE keys)
    /// so the next sync re-downloads everything cleanly from the sync target.
    pub fn clear_local_data_for_resync(&self) -> CoreResult<()> {
        let resource_ids: Vec<JotId> = self.list_resources()?.into_iter().map(|r| r.id).collect();
        {
            let mut conn = self.lock()?;
            let tx = conn.transaction()?;
            tx.execute_batch(
                "DELETE FROM note_tags;
                 DELETE FROM revisions;
                 DELETE FROM notes;
                 DELETE FROM folders;
                 DELETE FROM tags;
                 DELETE FROM resources;
                 DELETE FROM sync_state;
                 DELETE FROM kv WHERE key IN ('sync_cursor', 'webdav_remote_state', 'conflicts_folder_id');",
            )?;
            tx.commit()?;
        }
        for rid in resource_ids {
            self.remove_local_blob(rid);
        }
        Ok(())
    }
}

// ============================================================================
// Private SQL helpers for P2 entities
// ============================================================================

fn upsert_tag_tx(tx: &rusqlite::Transaction<'_>, tag: &Tag) -> CoreResult<()> {
    tx.execute(
        "INSERT INTO tags(id, title, created_time, updated_time, user_created_time, user_updated_time, encryption_applied)
         VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7)
         ON CONFLICT(id) DO UPDATE SET
            title = excluded.title,
            updated_time = excluded.updated_time,
            user_updated_time = excluded.user_updated_time,
            encryption_applied = excluded.encryption_applied",
        params![
            tag.id.to_hex(),
            tag.title,
            tag.created_time,
            tag.updated_time,
            tag.user_created_time,
            tag.user_updated_time,
            i64::from(tag.encryption_applied),
        ],
    )?;
    Ok(())
}

fn upsert_note_tag_tx(tx: &rusqlite::Transaction<'_>, nt: &NoteTag) -> CoreResult<()> {
    tx.execute(
        "INSERT INTO note_tags(id, note_id, tag_id, created_time, updated_time, encryption_applied)
         VALUES (?1, ?2, ?3, ?4, ?5, ?6)
         ON CONFLICT(id) DO UPDATE SET
            note_id = excluded.note_id,
            tag_id = excluded.tag_id,
            updated_time = excluded.updated_time,
            encryption_applied = excluded.encryption_applied",
        params![
            nt.id.to_hex(),
            nt.note_id.to_hex(),
            nt.tag_id.to_hex(),
            nt.created_time,
            nt.updated_time,
            i64::from(nt.encryption_applied),
        ],
    )?;
    Ok(())
}

fn upsert_resource_tx(tx: &rusqlite::Transaction<'_>, r: &Resource) -> CoreResult<()> {
    tx.execute(
        "INSERT INTO resources(id, title, mime, filename, file_extension, size, sha256,
            created_time, updated_time, user_created_time, user_updated_time,
            encryption_applied, blob_updated_time)
         VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13)
         ON CONFLICT(id) DO UPDATE SET
            title = excluded.title,
            mime = excluded.mime,
            filename = excluded.filename,
            file_extension = excluded.file_extension,
            size = excluded.size,
            sha256 = excluded.sha256,
            updated_time = excluded.updated_time,
            user_updated_time = excluded.user_updated_time,
            encryption_applied = excluded.encryption_applied,
            blob_updated_time = excluded.blob_updated_time",
        params![
            r.id.to_hex(),
            r.title,
            r.mime,
            r.filename,
            r.file_extension,
            r.size,
            r.sha256,
            r.created_time,
            r.updated_time,
            r.user_created_time,
            r.user_updated_time,
            i64::from(r.encryption_applied),
            r.blob_updated_time,
        ],
    )?;
    Ok(())
}

fn get_resource_tx(conn: &rusqlite::Connection, id: JotId) -> CoreResult<Option<Resource>> {
    let row = conn
        .query_row(
            "SELECT id, title, mime, filename, file_extension, size, sha256,
                    created_time, updated_time, user_created_time, user_updated_time,
                    encryption_applied, blob_updated_time
             FROM resources WHERE id = ?1",
            [id.to_hex()],
            map_resource_row,
        )
        .optional()?;
    match row {
        Some(res) => Ok(Some(res?)),
        None => Ok(None),
    }
}

fn map_resource_row(r: &rusqlite::Row<'_>) -> rusqlite::Result<CoreResult<Resource>> {
    let id_s: String = r.get(0)?;
    let title: String = r.get(1)?;
    let mime: String = r.get(2)?;
    let filename: String = r.get(3)?;
    let ext: String = r.get(4)?;
    let size: i64 = r.get(5)?;
    let sha: Option<String> = r.get(6)?;
    let ct: i64 = r.get(7)?;
    let ut: i64 = r.get(8)?;
    let uct: i64 = r.get(9)?;
    let uut: i64 = r.get(10)?;
    let enc: bool = r.get::<_, i64>(11)? != 0;
    let but: Option<i64> = r.get(12)?;

    Ok((|| {
        Ok(Resource {
            id: parse_id(&id_s)?,
            title,
            mime,
            filename,
            file_extension: ext,
            size,
            sha256: sha,
            created_time: ct,
            updated_time: ut,
            user_created_time: uct,
            user_updated_time: uut,
            encryption_applied: enc,
            blob_updated_time: but,
        })
    })())
}

pub(crate) fn guess_mime_from_ext(ext: &str) -> &'static str {
    match ext.to_lowercase().as_str() {
        "png" => "image/png",
        "jpg" | "jpeg" => "image/jpeg",
        "gif" => "image/gif",
        "webp" => "image/webp",
        "svg" => "image/svg+xml",
        "bmp" => "image/bmp",
        "pdf" => "application/pdf",
        "txt" => "text/plain",
        "md" => "text/markdown",
        "json" => "application/json",
        "zip" => "application/zip",
        "mp3" => "audio/mpeg",
        "mp4" => "video/mp4",
        _ => "application/octet-stream",
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn tags_todos_trash_and_conflict_resolution_lifecycle() {
        let store = Store::open_in_memory().unwrap();
        let folder = store.create_folder("工作", None).unwrap();

        // Todos
        let todo = store
            .create_todo(
                Some(folder.id),
                "完成 P2",
                "验收全部 P2 功能",
                Some(1_800_000_000_000),
            )
            .unwrap();
        assert!(todo.is_todo);
        assert_eq!(store.open_todo_count().unwrap(), 1);
        assert_eq!(
            store
                .list_todos(false, NoteSort::UpdatedDesc, 0, 20)
                .unwrap()
                .len(),
            1
        );

        let completed = store.toggle_todo_completed(todo.id).unwrap();
        assert!(completed.todo_completed.is_some());
        assert_eq!(store.open_todo_count().unwrap(), 0);
        assert_eq!(
            store
                .list_todos(true, NoteSort::UpdatedDesc, 0, 20)
                .unwrap()
                .len(),
            1
        );

        // Tags (case-insensitive dedup + attach/filter/remove)
        let t1 = store.add_tag_to_note(todo.id, "Rust").unwrap();
        let t2 = store.add_tag_to_note(todo.id, "rust").unwrap();
        assert_eq!(t1.id, t2.id);
        assert_eq!(store.get_note_tags(todo.id).unwrap().len(), 1);
        assert_eq!(
            store
                .list_notes_by_tag(t1.id, NoteSort::UpdatedDesc, 0, 20)
                .unwrap()
                .len(),
            1
        );
        store.remove_tag_from_note(todo.id, t1.id).unwrap();
        assert!(store.get_note_tags(todo.id).unwrap().is_empty());

        // Trash & Restore & Empty Trash
        store.trash_note(todo.id).unwrap();
        assert_eq!(store.trash_count().unwrap(), 1);
        assert!(store
            .list_notes(Some(folder.id), NoteSort::UpdatedDesc, 0, 20)
            .unwrap()
            .is_empty());

        store.restore_note(todo.id).unwrap();
        assert_eq!(store.trash_count().unwrap(), 0);
        assert_eq!(
            store
                .list_notes(Some(folder.id), NoteSort::UpdatedDesc, 0, 20)
                .unwrap()
                .len(),
            1
        );

        store.trash_note(todo.id).unwrap();
        let purged = store.empty_trash().unwrap();
        assert_eq!(purged, 1);
        assert!(store.get_note(todo.id).unwrap().is_none());

        // Conflict resolution
        let note = store.create_note(Some(folder.id), "周报", "内容").unwrap();
        let copy = store.handle_note_conflict(note.id).unwrap().unwrap();
        assert_eq!(store.conflict_count().unwrap(), 1);
        let resolved = store.resolve_conflict(copy.id, Some(folder.id)).unwrap();
        assert!(!resolved.is_conflict);
        assert_eq!(resolved.title, "周报");
        assert_eq!(resolved.parent_id, Some(folder.id));
        assert_eq!(store.conflict_count().unwrap(), 0);
    }
}
