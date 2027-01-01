//! P3 Store extensions: Note Revision History and End-to-End Encryption (E2EE) key management.

use std::str::FromStr;

use jot_model::{
    now_ms, E2eeStatus, ItemEnvelope, ItemType, JotId, MasterKey, Note, Revision, RevisionSummary,
    SyncInfo, SYNC_PROTOCOL_VERSION,
};
use rusqlite::{params, Connection, OptionalExtension, Transaction};

use super::{
    get_kv_tx, get_note_tx, mark_deleted_tx, mark_dirty_tx, parse_id, upsert_note_tx, Store,
};
use crate::crypto::{
    create_master_key, decode_recovery_key, decrypt_blob, decrypt_envelope, encode_recovery_key,
    encrypt_blob, encrypt_envelope, is_encrypted_blob, rewrap_master_key,
    rewrap_master_key_with_raw, unwrap_master_key, KeyRing,
};
use crate::{CoreError, CoreResult};

const KV_E2EE_ENABLED: &str = "e2ee_enabled";
const KV_ACTIVE_MASTER_KEY_ID: &str = "e2ee_active_master_key_id";
const KV_SYNC_INFO_DIRTY: &str = "e2ee_sync_info_dirty";
const KV_REVISION_INTERVAL_MS: &str = "revision_interval_ms";

/// Default minimum interval between automatic note snapshots (10 minutes).
pub const DEFAULT_REVISION_INTERVAL_MS: i64 = 10 * 60 * 1000;

impl Store {
    // ========================================================================
    // Note Revision History
    // ========================================================================

    /// Configures the minimum interval (in milliseconds) between automatic note revisions.
    pub fn set_revision_interval_ms(&self, interval_ms: i64) -> CoreResult<()> {
        self.set_kv(KV_REVISION_INTERVAL_MS, &interval_ms.max(0).to_string())
    }

    /// Manually creates a revision snapshot of the note's current title and body.
    pub fn create_revision_snapshot(&self, note_id: JotId) -> CoreResult<Revision> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let note = get_note_tx(&tx, note_id)?
            .ok_or_else(|| CoreError::NotFound(format!("note {note_id}")))?;
        let ts = next_revision_time_tx(&tx, note.id, now_ms())?;
        let rev = Revision {
            id: JotId::new(),
            item_type: ItemType::Note,
            item_id: note.id,
            title: note.title,
            body: note.body,
            created_time: ts,
            updated_time: ts,
            encryption_applied: false,
        };
        upsert_revision_tx(&tx, &rev)?;
        mark_dirty_tx(&tx, rev.id, ItemType::Revision, false)?;
        tx.commit()?;
        Ok(rev)
    }

    /// Lists lightweight revision summaries for a note (newest first).
    pub fn list_revisions(&self, note_id: JotId) -> CoreResult<Vec<RevisionSummary>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id, item_id, title, length(body), created_time
             FROM revisions
             WHERE item_id = ?1
             ORDER BY created_time DESC, rowid DESC",
        )?;
        let rows = stmt.query_map([note_id.to_hex()], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, String>(1)?,
                r.get::<_, String>(2)?,
                r.get::<_, i64>(3)?,
                r.get::<_, i64>(4)?,
            ))
        })?;

        let mut out = Vec::new();
        for r in rows {
            let (id_s, item_s, title, len, created_time) = r?;
            out.push(RevisionSummary {
                id: parse_id(&id_s)?,
                item_id: parse_id(&item_s)?,
                title,
                body_len: len.max(0) as usize,
                created_time,
            });
        }
        Ok(out)
    }

    /// Fetches a full revision snapshot by ID.
    pub fn get_revision(&self, revision_id: JotId) -> CoreResult<Option<Revision>> {
        let conn = self.lock()?;
        get_revision_tx(&conn, revision_id)
    }

    /// Restores a note's title and body from a historical revision, automatically saving
    /// a safety snapshot of the note's pre-restore state if it differs.
    pub fn restore_revision(&self, revision_id: JotId) -> CoreResult<Note> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        let rev = get_revision_tx(&tx, revision_id)?
            .ok_or_else(|| CoreError::NotFound(format!("revision {revision_id}")))?;
        let mut note = get_note_tx(&tx, rev.item_id)?
            .ok_or_else(|| CoreError::NotFound(format!("note {}", rev.item_id)))?;

        let now = now_ms();
        // Preserve current state before overwriting if different.
        if note.title != rev.title || note.body != rev.body {
            let ts = next_revision_time_tx(&tx, note.id, now)?;
            let safety = Revision {
                id: JotId::new(),
                item_type: ItemType::Note,
                item_id: note.id,
                title: note.title.clone(),
                body: note.body.clone(),
                created_time: ts,
                updated_time: ts,
                encryption_applied: false,
            };
            upsert_revision_tx(&tx, &safety)?;
            mark_dirty_tx(&tx, safety.id, ItemType::Revision, false)?;
        }

        note.title = rev.title;
        note.body = rev.body;
        note.updated_time = now.saturating_add(1);
        note.user_updated_time = note.updated_time;
        upsert_note_tx(&tx, &note)?;
        mark_dirty_tx(&tx, note.id, ItemType::Note, false)?;

        tx.commit()?;
        Ok(note)
    }

    /// Prunes revisions older than `max_age_days` or exceeding `max_per_note`.
    pub fn prune_revisions(&self, max_age_days: u64, max_per_note: usize) -> CoreResult<usize> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let cutoff = now_ms().saturating_sub((max_age_days as i64).saturating_mul(86_400_000));

        let mut to_delete: Vec<String> = Vec::new();
        {
            let mut stmt = tx.prepare("SELECT id FROM revisions WHERE created_time < ?1")?;
            for r in stmt.query_map([cutoff], |row| row.get::<_, String>(0))? {
                to_delete.push(r?);
            }
        }

        if max_per_note > 0 {
            let mut item_stmt = tx.prepare("SELECT DISTINCT item_id FROM revisions")?;
            let item_ids: Vec<String> = item_stmt
                .query_map([], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            drop(item_stmt);

            for item_id in item_ids {
                let mut stmt = tx.prepare(
                    "SELECT id FROM revisions WHERE item_id = ?1
                     ORDER BY created_time DESC, rowid DESC
                     LIMIT -1 OFFSET ?2",
                )?;
                for r in stmt.query_map(params![item_id, max_per_note as i64], |row| {
                    row.get::<_, String>(0)
                })? {
                    let id = r?;
                    if !to_delete.contains(&id) {
                        to_delete.push(id);
                    }
                }
            }
        }

        let deleted_count = to_delete.len();
        for id_str in to_delete {
            let rid = parse_id(&id_str)?;
            tx.execute("DELETE FROM revisions WHERE id = ?1", [&id_str])?;
            mark_deleted_tx(&tx, rid, ItemType::Revision)?;
        }

        tx.commit()?;
        Ok(deleted_count)
    }

    // ========================================================================
    // End-to-End Encryption (E2EE) Management
    // ========================================================================

    pub(super) fn keyring_lock(&self) -> CoreResult<std::sync::MutexGuard<'_, KeyRing>> {
        self.keyring
            .lock()
            .map_err(|_| CoreError::Internal("keyring mutex poisoned".to_string()))
    }

    pub fn is_e2ee_enabled(&self) -> CoreResult<bool> {
        Ok(self.get_kv(KV_E2EE_ENABLED)?.as_deref() == Some("1"))
    }

    pub fn active_master_key_id(&self) -> CoreResult<Option<JotId>> {
        match self.get_kv(KV_ACTIVE_MASTER_KEY_ID)? {
            Some(s) if !s.trim().is_empty() => Ok(Some(parse_id(&s)?)),
            _ => Ok(None),
        }
    }

    pub fn list_master_keys(&self) -> CoreResult<Vec<MasterKey>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id, created_time, updated_time, source_application,
                    encryption_method, checksum, content
             FROM master_keys
             ORDER BY created_time ASC",
        )?;
        let rows = stmt.query_map([], |r| {
            Ok((
                r.get::<_, String>(0)?,
                r.get::<_, i64>(1)?,
                r.get::<_, i64>(2)?,
                r.get::<_, String>(3)?,
                r.get::<_, i64>(4)? as u8,
                r.get::<_, String>(5)?,
                r.get::<_, String>(6)?,
            ))
        })?;
        let mut out = Vec::new();
        for r in rows {
            let (id_s, ct, ut, src, method, checksum, content) = r?;
            out.push(MasterKey {
                id: parse_id(&id_s)?,
                created_time: ct,
                updated_time: ut,
                source_application: src,
                encryption_method: method,
                checksum,
                content,
            });
        }
        Ok(out)
    }

    /// Returns the current E2EE status (enabled, unlocked, active key fingerprint, total keys).
    pub fn e2ee_status(&self) -> CoreResult<E2eeStatus> {
        let enabled = self.is_e2ee_enabled()?;
        let active_id = self.active_master_key_id()?;
        let keys = self.list_master_keys()?;
        let active_key_checksum = active_id.and_then(|aid| {
            keys.iter()
                .find(|k| k.id == aid)
                .map(|k| k.checksum.clone())
        });
        let unlocked = {
            let ring = self.keyring_lock()?;
            match active_id {
                Some(aid) => ring.contains(aid),
                None => !ring.is_empty(),
            }
        };

        Ok(E2eeStatus {
            enabled,
            unlocked: enabled && unlocked,
            active_master_key_id: active_id,
            active_key_checksum,
            master_key_count: keys.len(),
        })
    }

    /// Enables E2EE with `passphrase` (creating a new 256-bit MasterKey wrapped with Argon2id
    /// if none exists yet, or unlocking the existing active key), unlocks the in-memory keyring,
    /// and marks all existing items dirty so the next sync re-uploads them encrypted.
    pub fn enable_e2ee(&self, passphrase: &str) -> CoreResult<E2eeStatus> {
        let existing_keys = self.list_master_keys()?;
        let active_id = if let Some(mk) = existing_keys.last() {
            let raw = unwrap_master_key(mk, passphrase)?;
            let mut ring = self.keyring_lock()?;
            ring.insert(mk.id, raw);
            ring.set_active(Some(mk.id));
            mk.id
        } else {
            let (mk, raw) = create_master_key(passphrase)?;
            {
                let conn = self.lock()?;
                upsert_master_key_conn(&conn, &mk)?;
            }
            let mut ring = self.keyring_lock()?;
            ring.insert(mk.id, raw);
            ring.set_active(Some(mk.id));
            mk.id
        };

        self.set_kv(KV_E2EE_ENABLED, "1")?;
        self.set_kv(KV_ACTIVE_MASTER_KEY_ID, &active_id.to_hex())?;
        self.set_kv(KV_SYNC_INFO_DIRTY, "1")?;
        self.mark_all_items_dirty()?;
        self.e2ee_status()
    }

    /// Unlocks all stored master keys that match `passphrase` into the in-memory keyring.
    pub fn unlock_e2ee(&self, passphrase: &str) -> CoreResult<E2eeStatus> {
        let keys = self.list_master_keys()?;
        if keys.is_empty() {
            return Err(CoreError::InvalidInput(
                "尚未发现主密钥，请先同步或启用端到端加密".to_string(),
            ));
        }

        let mut unlocked_any = false;
        {
            let mut ring = self.keyring_lock()?;
            for mk in &keys {
                if let Ok(raw) = unwrap_master_key(mk, passphrase) {
                    ring.insert(mk.id, raw);
                    unlocked_any = true;
                }
            }
            if let Some(aid) = self.active_master_key_id()? {
                if ring.contains(aid) {
                    ring.set_active(Some(aid));
                }
            } else if let Some(last) = keys.last() {
                if ring.contains(last.id) {
                    ring.set_active(Some(last.id));
                }
            }
        }

        if !unlocked_any {
            return Err(CoreError::Crypto(
                "主口令错误，无法解锁端到端加密".to_string(),
            ));
        }

        self.e2ee_status()
    }

    /// Locks E2EE by clearing and zeroizing all unlocked master keys in memory.
    pub fn lock_e2ee(&self) -> CoreResult<E2eeStatus> {
        {
            let mut ring = self.keyring_lock()?;
            ring.clear();
        }
        self.e2ee_status()
    }

    /// Rotates the master passphrase by re-wrapping the active master key without re-encrypting items.
    pub fn change_e2ee_passphrase(
        &self,
        old_passphrase: &str,
        new_passphrase: &str,
    ) -> CoreResult<E2eeStatus> {
        let active_id = self
            .active_master_key_id()?
            .ok_or_else(|| CoreError::InvalidInput("端到端加密尚未启用".to_string()))?;
        let keys = self.list_master_keys()?;
        let mk = keys
            .into_iter()
            .find(|k| k.id == active_id)
            .ok_or_else(|| CoreError::NotFound(format!("master key {active_id}")))?;

        let (rewrapped, raw) = rewrap_master_key(&mk, old_passphrase, new_passphrase)?;
        {
            let conn = self.lock()?;
            upsert_master_key_conn(&conn, &rewrapped)?;
        }
        {
            let mut ring = self.keyring_lock()?;
            ring.insert(rewrapped.id, raw);
            ring.set_active(Some(rewrapped.id));
        }
        self.set_kv(KV_SYNC_INFO_DIRTY, "1")?;
        self.e2ee_status()
    }

    /// Exports the formatted recovery key for the currently unlocked active E2EE master key.
    pub fn export_e2ee_recovery_key(&self) -> CoreResult<String> {
        let ring = self.keyring_lock()?;
        let (_, raw) = ring.active_key().ok_or_else(|| {
            CoreError::InvalidInput("请先启用并解锁端到端加密，再导出恢复密钥".into())
        })?;
        Ok(encode_recovery_key(raw))
    }

    /// Recovers E2EE access using a saved recovery key and re-wraps the active master key
    /// under `new_passphrase` without losing any encrypted notes or attachments.
    pub fn recover_e2ee_with_key(
        &self,
        recovery_key: &str,
        new_passphrase: &str,
    ) -> CoreResult<E2eeStatus> {
        let active_id = self
            .active_master_key_id()?
            .ok_or_else(|| CoreError::InvalidInput("端到端加密尚未启用".into()))?;
        let keys = self.list_master_keys()?;
        let mk = keys
            .into_iter()
            .find(|k| k.id == active_id)
            .ok_or_else(|| CoreError::NotFound(format!("master key {active_id}")))?;

        let raw = decode_recovery_key(recovery_key)?;
        let rewrapped = rewrap_master_key_with_raw(&mk, &raw, new_passphrase)?;
        {
            let conn = self.lock()?;
            upsert_master_key_conn(&conn, &rewrapped)?;
        }
        {
            let mut ring = self.keyring_lock()?;
            ring.insert(rewrapped.id, raw);
            ring.set_active(Some(rewrapped.id));
        }
        self.set_kv(KV_SYNC_INFO_DIRTY, "1")?;
        self.e2ee_status()
    }

    /// Disables E2EE and marks all local items dirty so the next sync re-uploads them in plaintext.
    pub fn disable_e2ee(&self) -> CoreResult<E2eeStatus> {
        self.set_kv(KV_E2EE_ENABLED, "0")?;
        self.set_kv(KV_ACTIVE_MASTER_KEY_ID, "")?;
        self.set_kv(KV_SYNC_INFO_DIRTY, "1")?;
        {
            let mut ring = self.keyring_lock()?;
            ring.clear();
        }
        self.mark_all_items_dirty()?;
        self.e2ee_status()
    }

    /// Marks all active local items dirty in `sync_state` (preserving their synced `rev`)
    /// so enabling/disabling E2EE smoothly re-uploads them without false 412 conflicts.
    pub fn mark_all_items_dirty(&self) -> CoreResult<usize> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let mut count = 0usize;

        let tables: [(&str, ItemType); 6] = [
            ("folders", ItemType::Folder),
            ("notes", ItemType::Note),
            ("tags", ItemType::Tag),
            ("note_tags", ItemType::NoteTag),
            ("resources", ItemType::Resource),
            ("revisions", ItemType::Revision),
        ];

        for (table, ty) in tables {
            let mut stmt = tx.prepare(&format!("SELECT id FROM {table}"))?;
            let ids: Vec<String> = stmt
                .query_map([], |r| r.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            drop(stmt);

            for id_str in ids {
                let id = parse_id(&id_str)?;
                mark_dirty_tx(&tx, id, ty, false)?;
                count += 1;
            }
        }

        tx.commit()?;
        Ok(count)
    }

    /// Builds local `SyncInfo` to push to `PUT /api/info`.
    pub fn build_local_sync_info(&self) -> CoreResult<SyncInfo> {
        Ok(SyncInfo {
            version: SYNC_PROTOCOL_VERSION,
            e2ee_enabled: self.is_e2ee_enabled()?,
            active_master_key_id: self.active_master_key_id()?,
            master_keys: self.list_master_keys()?,
        })
    }

    pub fn is_sync_info_dirty(&self) -> CoreResult<bool> {
        Ok(self.get_kv(KV_SYNC_INFO_DIRTY)?.as_deref() == Some("1"))
    }

    pub fn clear_sync_info_dirty(&self) -> CoreResult<()> {
        self.set_kv(KV_SYNC_INFO_DIRTY, "0")
    }

    /// Merges remote `/api/info` into local `master_keys` and E2EE settings.
    /// Returns `true` if local has newer/dirty E2EE metadata that should be uploaded to `/api/info`.
    pub fn merge_remote_sync_info(&self, remote: &SyncInfo) -> CoreResult<bool> {
        let local_dirty = self.is_sync_info_dirty()?;

        {
            let conn = self.lock()?;
            for rmk in &remote.master_keys {
                let existing_updated: Option<i64> = conn
                    .query_row(
                        "SELECT updated_time FROM master_keys WHERE id = ?1",
                        [rmk.id.to_hex()],
                        |r| r.get(0),
                    )
                    .optional()?;
                if existing_updated
                    .map(|u| rmk.updated_time > u)
                    .unwrap_or(true)
                {
                    upsert_master_key_conn(&conn, rmk)?;
                }
            }
        }

        if local_dirty {
            return Ok(true);
        }

        // Adopt remote E2EE state on fresh or syncing secondary devices.
        if remote.e2ee_enabled {
            self.set_kv(KV_E2EE_ENABLED, "1")?;
            if let Some(aid) = remote.active_master_key_id {
                self.set_kv(KV_ACTIVE_MASTER_KEY_ID, &aid.to_hex())?;
                let mut ring = self.keyring_lock()?;
                if ring.contains(aid) {
                    ring.set_active(Some(aid));
                }
            }
        } else if !self.is_e2ee_enabled()? {
            self.set_kv(KV_E2EE_ENABLED, "0")?;
        }

        Ok(false)
    }

    /// Encrypts an outgoing item envelope if E2EE is enabled (or returns `E2eeLocked` if locked).
    pub fn prepare_outgoing_envelope(
        &self,
        item_id: JotId,
        envelope: ItemEnvelope,
    ) -> CoreResult<ItemEnvelope> {
        if !self.is_e2ee_enabled()? {
            return Ok(envelope);
        }
        let ring = self.keyring_lock()?;
        let (mk_id, key) = ring.active_key().ok_or_else(|| {
            CoreError::E2eeLocked(
                self.active_master_key_id()
                    .ok()
                    .flatten()
                    .map(|id| id.to_hex())
                    .unwrap_or_default(),
            )
        })?;
        encrypt_envelope(item_id, &envelope, mk_id, key)
    }

    /// Decrypts an incoming item envelope if encrypted (or returns `E2eeLocked` if key is not unlocked).
    pub fn decode_incoming_envelope(
        &self,
        item_id: JotId,
        envelope: ItemEnvelope,
    ) -> CoreResult<ItemEnvelope> {
        match envelope {
            ItemEnvelope::Plain { .. } => Ok(envelope),
            ItemEnvelope::Encrypted { .. } => {
                let ring = self.keyring_lock()?;
                decrypt_envelope(item_id, &envelope, &ring)
            }
        }
    }

    /// Encrypts outgoing binary attachment bytes if E2EE is enabled.
    pub fn prepare_outgoing_blob(
        &self,
        resource_id: JotId,
        plaintext: Vec<u8>,
    ) -> CoreResult<Vec<u8>> {
        if !self.is_e2ee_enabled()? {
            return Ok(plaintext);
        }
        let ring = self.keyring_lock()?;
        let (mk_id, key) = ring.active_key().ok_or_else(|| {
            CoreError::E2eeLocked(
                self.active_master_key_id()
                    .ok()
                    .flatten()
                    .map(|id| id.to_hex())
                    .unwrap_or_default(),
            )
        })?;
        encrypt_blob(resource_id, &plaintext, mk_id, key)
    }

    /// Decrypts incoming binary attachment bytes if framed with `JOTE` E2EE header.
    pub fn decode_incoming_blob(
        &self,
        resource_id: JotId,
        data: Vec<u8>,
        expect_encrypted: bool,
    ) -> CoreResult<Vec<u8>> {
        if is_encrypted_blob(&data) {
            let ring = self.keyring_lock()?;
            return decrypt_blob(resource_id, &data, &ring);
        }
        let _ = expect_encrypted;
        Ok(data)
    }
}

// ============================================================================
// Internal SQL helpers shared with store/mod.rs
// ============================================================================

fn next_revision_time_tx(tx: &Transaction<'_>, item_id: JotId, now: i64) -> CoreResult<i64> {
    let latest: Option<i64> = tx
        .query_row(
            "SELECT MAX(created_time) FROM revisions WHERE item_id = ?1",
            [item_id.to_hex()],
            |r| r.get(0),
        )
        .optional()?
        .flatten();
    Ok(match latest {
        Some(ts) if ts >= now => ts.saturating_add(1),
        _ => now,
    })
}

pub(super) fn maybe_record_note_revision_tx(
    tx: &Transaction<'_>,
    old_note: &Note,
    new_title: &str,
    new_body: &str,
    now: i64,
) -> CoreResult<()> {
    if old_note.title == new_title && old_note.body == new_body {
        return Ok(());
    }
    if old_note.title.is_empty() && old_note.body.is_empty() {
        return Ok(());
    }
    if let Some(raw_settings) = get_kv_tx(tx, super::KV_SETTINGS)? {
        if let Ok(settings) = serde_json::from_str::<super::AppSettings>(&raw_settings) {
            if !settings.revision_enabled {
                return Ok(());
            }
        }
    }

    let interval_ms = get_kv_tx(tx, KV_REVISION_INTERVAL_MS)?
        .and_then(|s| s.parse::<i64>().ok())
        .unwrap_or(DEFAULT_REVISION_INTERVAL_MS);

    let latest_created: Option<i64> = tx
        .query_row(
            "SELECT created_time FROM revisions WHERE item_id = ?1 ORDER BY created_time DESC, rowid DESC LIMIT 1",
            [old_note.id.to_hex()],
            |r| r.get(0),
        )
        .optional()?;

    let should_snapshot = match latest_created {
        None => true,
        Some(ts) => interval_ms == 0 || now.saturating_sub(ts) >= interval_ms,
    };

    if should_snapshot {
        let rev_ts = match latest_created {
            Some(ts) if ts >= now => ts.saturating_add(1),
            _ => now,
        };
        let rev = Revision {
            id: JotId::new(),
            item_type: ItemType::Note,
            item_id: old_note.id,
            title: old_note.title.clone(),
            body: old_note.body.clone(),
            created_time: rev_ts,
            updated_time: rev_ts,
            encryption_applied: false,
        };
        upsert_revision_tx(tx, &rev)?;
        mark_dirty_tx(tx, rev.id, ItemType::Revision, false)?;
    }

    Ok(())
}

pub(super) fn upsert_revision_tx(tx: &Transaction<'_>, rev: &Revision) -> CoreResult<()> {
    tx.execute(
        "INSERT INTO revisions(id, item_type, item_id, title, body, created_time, updated_time, encryption_applied)
         VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8)
         ON CONFLICT(id) DO UPDATE SET
            title = excluded.title,
            body = excluded.body,
            updated_time = excluded.updated_time,
            encryption_applied = excluded.encryption_applied",
        params![
            rev.id.to_hex(),
            rev.item_type.as_u8(),
            rev.item_id.to_hex(),
            rev.title,
            rev.body,
            rev.created_time,
            rev.updated_time,
            i64::from(rev.encryption_applied),
        ],
    )?;
    Ok(())
}

pub(super) fn get_revision_tx(conn: &Connection, id: JotId) -> CoreResult<Option<Revision>> {
    let row = conn
        .query_row(
            "SELECT id, item_type, item_id, title, body, created_time, updated_time, encryption_applied
             FROM revisions WHERE id = ?1",
            [id.to_hex()],
            |r| {
                Ok((
                    r.get::<_, String>(0)?,
                    r.get::<_, u8>(1)?,
                    r.get::<_, String>(2)?,
                    r.get::<_, String>(3)?,
                    r.get::<_, String>(4)?,
                    r.get::<_, i64>(5)?,
                    r.get::<_, i64>(6)?,
                    r.get::<_, i64>(7)? != 0,
                ))
            },
        )
        .optional()?;

    match row {
        Some((id_s, ty, item_s, title, body, ct, ut, enc)) => Ok(Some(Revision {
            id: JotId::from_str(&id_s)?,
            item_type: ItemType::try_from(ty)?,
            item_id: JotId::from_str(&item_s)?,
            title,
            body,
            created_time: ct,
            updated_time: ut,
            encryption_applied: enc,
        })),
        None => Ok(None),
    }
}

fn upsert_master_key_conn(conn: &Connection, mk: &MasterKey) -> CoreResult<()> {
    conn.execute(
        "INSERT INTO master_keys(id, created_time, updated_time, source_application, encryption_method, checksum, content)
         VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7)
         ON CONFLICT(id) DO UPDATE SET
            updated_time = excluded.updated_time,
            source_application = excluded.source_application,
            encryption_method = excluded.encryption_method,
            checksum = excluded.checksum,
            content = excluded.content",
        params![
            mk.id.to_hex(),
            mk.created_time,
            mk.updated_time,
            mk.source_application,
            i64::from(mk.encryption_method),
            mk.checksum,
            mk.content,
        ],
    )?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::store::NoteUpdate;

    #[test]
    fn note_revision_auto_snapshot_restore_and_prune() {
        let store = Store::open_in_memory().unwrap();
        store.set_revision_interval_ms(0).unwrap();

        let folder = store.create_folder("日记", None).unwrap();
        let note = store
            .create_note(Some(folder.id), "v1 标题", "版本 1 正文")
            .unwrap();

        // First edit captures v1 snapshot
        store
            .update_note(
                note.id,
                NoteUpdate {
                    title: Some("v2 标题".into()),
                    body: Some("版本 2 正文".into()),
                    ..Default::default()
                },
            )
            .unwrap();

        // Second edit captures v2 snapshot
        store
            .update_note(
                note.id,
                NoteUpdate {
                    title: Some("v3 标题".into()),
                    body: Some("版本 3 正文".into()),
                    ..Default::default()
                },
            )
            .unwrap();

        let revs = store.list_revisions(note.id).unwrap();
        assert_eq!(revs.len(), 2);
        let oldest = revs.last().unwrap();
        assert_eq!(oldest.title, "v1 标题");

        // Restore v1 -> automatically creates safety snapshot of v3!
        let restored = store.restore_revision(oldest.id).unwrap();
        assert_eq!(restored.title, "v1 标题");
        assert_eq!(restored.body, "版本 1 正文");
        assert_eq!(store.list_revisions(note.id).unwrap().len(), 3);

        // Prune keeping at most 2 revisions
        let pruned = store.prune_revisions(365, 2).unwrap();
        assert_eq!(pruned, 1);
        assert_eq!(store.list_revisions(note.id).unwrap().len(), 2);
    }

    #[test]
    fn e2ee_enable_lock_unlock_rotate_and_disable() {
        let store = Store::open_in_memory().unwrap();
        assert!(!store.e2ee_status().unwrap().enabled);

        let st = store.enable_e2ee("my-master-pass").unwrap();
        assert!(st.enabled);
        assert!(st.unlocked);
        assert!(st.active_master_key_id.is_some());

        let locked = store.lock_e2ee().unwrap();
        assert!(locked.enabled);
        assert!(!locked.unlocked);

        assert!(store.unlock_e2ee("bad-pass").is_err());
        let unlocked = store.unlock_e2ee("my-master-pass").unwrap();
        assert!(unlocked.unlocked);

        store
            .change_e2ee_passphrase("my-master-pass", "new-master-pass")
            .unwrap();
        store.lock_e2ee().unwrap();
        assert!(store.unlock_e2ee("my-master-pass").is_err());
        assert!(store.unlock_e2ee("new-master-pass").unwrap().unlocked);

        let disabled = store.disable_e2ee().unwrap();
        assert!(!disabled.enabled);
        assert!(!disabled.unlocked);
    }
}
