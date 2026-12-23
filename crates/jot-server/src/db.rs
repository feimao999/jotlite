//! Server-side SQLite (WAL) metadata + change log and filesystem blob storage.

use std::path::{Path, PathBuf};
use std::str::FromStr;
use std::sync::Mutex;

use argon2::password_hash::rand_core::OsRng;
use argon2::password_hash::{PasswordHash, PasswordHasher, PasswordVerifier, SaltString};
use argon2::Argon2;
use jot_model::{
    now_ms, ChangeKind, DeltaChange, DeltaResponse, ItemEnvelope, ItemType, JotId, SyncInfo,
};
use rand::RngCore;
use rusqlite::{params, Connection, OptionalExtension};
use sha2::{Digest, Sha256};
use thiserror::Error;
use uuid::Uuid;

const SERVER_SCHEMA_SQL: &str = r#"
CREATE TABLE IF NOT EXISTS users (
    id      TEXT PRIMARY KEY,
    email   TEXT UNIQUE NOT NULL,
    pw_hash TEXT NOT NULL,
    created INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS sessions (
    token   TEXT PRIMARY KEY,
    user_id TEXT NOT NULL,
    expires INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_sessions_user ON sessions(user_id);

CREATE TABLE IF NOT EXISTS items (
    user_id   TEXT NOT NULL,
    id        TEXT NOT NULL,
    type      INTEGER NOT NULL,
    rev       INTEGER NOT NULL,
    size      INTEGER NOT NULL,
    blob_path TEXT NOT NULL,
    updated   INTEGER NOT NULL,
    deleted   INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY(user_id, id)
);

CREATE TABLE IF NOT EXISTS changes (
    seq     INTEGER PRIMARY KEY AUTOINCREMENT,
    user_id TEXT NOT NULL,
    item_id TEXT NOT NULL,
    type    INTEGER NOT NULL,
    change  INTEGER NOT NULL,
    rev     INTEGER NOT NULL,
    updated INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS changes_user_seq ON changes(user_id, seq);

CREATE TABLE IF NOT EXISTS user_info (
    user_id   TEXT PRIMARY KEY,
    info_json TEXT NOT NULL,
    updated   INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS blobs (
    user_id   TEXT NOT NULL,
    id        TEXT NOT NULL,
    size      INTEGER NOT NULL,
    sha256    TEXT NOT NULL,
    blob_path TEXT NOT NULL,
    updated   INTEGER NOT NULL,
    PRIMARY KEY(user_id, id)
);
"#;

#[derive(Debug, Error)]
pub enum ServerDbError {
    #[error("database error: {0}")]
    Db(#[from] rusqlite::Error),
    #[error("io error: {0}")]
    Io(#[from] std::io::Error),
    #[error("json error: {0}")]
    Json(#[from] serde_json::Error),
    #[error("model error: {0}")]
    Model(#[from] jot_model::ModelError),
    #[error("user already exists: {0}")]
    UserExists(String),
    #[error("not found: {0}")]
    NotFound(String),
    #[error("unauthorized")]
    Unauthorized,
    #[error("conflict: current_rev={current_rev}, deleted={deleted}")]
    Conflict { current_rev: i64, deleted: bool },
    #[error("internal error: {0}")]
    Internal(String),
}

pub type DbResult<T> = Result<T, ServerDbError>;

#[derive(Debug, Clone)]
pub struct UserRecord {
    pub id: String,
    pub email: String,
    pub created: i64,
}

#[derive(Debug, Clone)]
pub struct StoredItem {
    pub id: JotId,
    pub item_type: ItemType,
    pub rev: i64,
    pub updated: i64,
    pub envelope: ItemEnvelope,
}

#[derive(Debug, Clone)]
pub struct PutOutcome {
    pub id: JotId,
    pub rev: i64,
    pub updated: i64,
}

#[derive(Debug, Clone)]
pub struct DeleteOutcome {
    pub id: JotId,
    pub rev: i64,
}

pub struct ServerStore {
    conn: Mutex<Connection>,
    blobs_dir: PathBuf,
    session_ttl_ms: i64,
}

impl ServerStore {
    pub fn open(db_path: &Path, blobs_dir: &Path, session_ttl_days: u64) -> DbResult<Self> {
        if let Some(parent) = db_path.parent() {
            if !parent.as_os_str().is_empty() {
                std::fs::create_dir_all(parent)?;
            }
        }
        std::fs::create_dir_all(blobs_dir)?;

        let conn = Connection::open(db_path)?;
        conn.pragma_update(None, "journal_mode", "WAL")?;
        conn.pragma_update(None, "synchronous", "NORMAL")?;
        conn.pragma_update(None, "busy_timeout", 5000)?;
        conn.execute_batch(SERVER_SCHEMA_SQL)?;

        let ttl_ms = (session_ttl_days.max(1) as i64).saturating_mul(86_400_000);
        Ok(Self {
            conn: Mutex::new(conn),
            blobs_dir: blobs_dir.to_path_buf(),
            session_ttl_ms: ttl_ms,
        })
    }

    fn lock(&self) -> DbResult<std::sync::MutexGuard<'_, Connection>> {
        self.conn
            .lock()
            .map_err(|_| ServerDbError::Internal("server db mutex poisoned".to_string()))
    }

    // ------------------------------------------------------------------------
    // Users & Sessions
    // ------------------------------------------------------------------------

    pub fn create_user(&self, email: &str, password: &str) -> DbResult<UserRecord> {
        let email_norm = email.trim().to_lowercase();
        let salt = SaltString::generate(&mut OsRng);
        let pw_hash = Argon2::default()
            .hash_password(password.as_bytes(), &salt)
            .map_err(|e| ServerDbError::Internal(format!("password hashing failed: {e}")))?
            .to_string();

        let id = Uuid::new_v4().simple().to_string();
        let now = now_ms();
        let conn = self.lock()?;

        let exists: bool = conn.query_row(
            "SELECT EXISTS(SELECT 1 FROM users WHERE email = ?1)",
            [&email_norm],
            |r| r.get(0),
        )?;
        if exists {
            return Err(ServerDbError::UserExists(email_norm));
        }

        conn.execute(
            "INSERT INTO users(id, email, pw_hash, created) VALUES (?1, ?2, ?3, ?4)",
            params![id, email_norm, pw_hash, now],
        )?;

        Ok(UserRecord {
            id,
            email: email_norm,
            created: now,
        })
    }

    pub fn update_user_password(&self, email: &str, new_password: &str) -> DbResult<()> {
        let email_norm = email.trim().to_lowercase();
        let salt = SaltString::generate(&mut OsRng);
        let pw_hash = Argon2::default()
            .hash_password(new_password.as_bytes(), &salt)
            .map_err(|e| ServerDbError::Internal(format!("password hashing failed: {e}")))?
            .to_string();

        let conn = self.lock()?;
        let affected = conn.execute(
            "UPDATE users SET pw_hash = ?1 WHERE email = ?2",
            params![pw_hash, email_norm],
        )?;
        if affected == 0 {
            return Err(ServerDbError::NotFound(format!("user {email_norm}")));
        }
        Ok(())
    }

    pub fn list_users(&self) -> DbResult<Vec<UserRecord>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare("SELECT id, email, created FROM users ORDER BY created ASC")?;
        let rows = stmt
            .query_map([], |r| {
                Ok(UserRecord {
                    id: r.get(0)?,
                    email: r.get(1)?,
                    created: r.get(2)?,
                })
            })?
            .collect::<Result<Vec<_>, _>>()?;
        Ok(rows)
    }

    pub fn delete_user(&self, email: &str) -> DbResult<()> {
        let email_norm = email.trim().to_lowercase();
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let user_id: Option<String> = tx
            .query_row(
                "SELECT id FROM users WHERE email = ?1",
                [&email_norm],
                |r| r.get(0),
            )
            .optional()?;
        let Some(uid) = user_id else {
            return Err(ServerDbError::NotFound(format!("user {email_norm}")));
        };
        tx.execute("DELETE FROM sessions WHERE user_id = ?1", [&uid])?;
        tx.execute("DELETE FROM items WHERE user_id = ?1", [&uid])?;
        tx.execute("DELETE FROM changes WHERE user_id = ?1", [&uid])?;
        tx.execute("DELETE FROM user_info WHERE user_id = ?1", [&uid])?;
        tx.execute("DELETE FROM blobs WHERE user_id = ?1", [&uid])?;
        tx.execute("DELETE FROM users WHERE id = ?1", [&uid])?;
        tx.commit()?;

        let user_blob_dir = self.blobs_dir.join(&uid);
        if user_blob_dir.exists() {
            let _ = std::fs::remove_dir_all(user_blob_dir);
        }
        Ok(())
    }

    pub fn authenticate(&self, email: &str, password: &str) -> DbResult<(UserRecord, String, i64)> {
        let email_norm = email.trim().to_lowercase();
        let conn = self.lock()?;
        let row: Option<(String, String, String, i64)> = conn
            .query_row(
                "SELECT id, email, pw_hash, created FROM users WHERE email = ?1",
                [&email_norm],
                |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?, r.get(3)?)),
            )
            .optional()?;

        let Some((id, stored_email, pw_hash, created)) = row else {
            return Err(ServerDbError::Unauthorized);
        };

        let parsed_hash = PasswordHash::new(&pw_hash).map_err(|_| ServerDbError::Unauthorized)?;
        Argon2::default()
            .verify_password(password.as_bytes(), &parsed_hash)
            .map_err(|_| ServerDbError::Unauthorized)?;

        let mut token_bytes = [0u8; 32];
        OsRng.fill_bytes(&mut token_bytes);
        let token = hex::encode(token_bytes);
        let expires = now_ms().saturating_add(self.session_ttl_ms);

        conn.execute(
            "INSERT INTO sessions(token, user_id, expires) VALUES (?1, ?2, ?3)",
            params![token, id, expires],
        )?;

        Ok((
            UserRecord {
                id,
                email: stored_email,
                created,
            },
            token,
            expires,
        ))
    }

    pub fn verify_session(&self, token: &str) -> DbResult<UserRecord> {
        let conn = self.lock()?;
        let now = now_ms();
        let row: Option<(String, String, i64, i64)> = conn
            .query_row(
                "SELECT u.id, u.email, u.created, s.expires
                 FROM sessions s
                 JOIN users u ON u.id = s.user_id
                 WHERE s.token = ?1",
                [token],
                |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?, r.get(3)?)),
            )
            .optional()?;

        let Some((id, email, created, expires)) = row else {
            return Err(ServerDbError::Unauthorized);
        };

        if expires <= now {
            let _ = conn.execute("DELETE FROM sessions WHERE token = ?1", [token]);
            return Err(ServerDbError::Unauthorized);
        }

        // Slide expiration forward when past halfway point so active devices stay logged in.
        let half_ttl = self.session_ttl_ms / 2;
        if expires - now < half_ttl {
            let new_exp = now.saturating_add(self.session_ttl_ms);
            let _ = conn.execute(
                "UPDATE sessions SET expires = ?1 WHERE token = ?2",
                params![new_exp, token],
            );
        }

        Ok(UserRecord { id, email, created })
    }

    pub fn revoke_session(&self, token: &str) -> DbResult<()> {
        let conn = self.lock()?;
        conn.execute("DELETE FROM sessions WHERE token = ?1", [token])?;
        Ok(())
    }

    // ------------------------------------------------------------------------
    // Sync Info (/api/info)
    // ------------------------------------------------------------------------

    pub fn get_sync_info(&self, user_id: &str) -> DbResult<SyncInfo> {
        let conn = self.lock()?;
        let raw: Option<String> = conn
            .query_row(
                "SELECT info_json FROM user_info WHERE user_id = ?1",
                [user_id],
                |r| r.get(0),
            )
            .optional()?;
        match raw {
            Some(s) => Ok(serde_json::from_str(&s)?),
            None => Ok(SyncInfo::default()),
        }
    }

    pub fn put_sync_info(&self, user_id: &str, info: &SyncInfo) -> DbResult<SyncInfo> {
        let raw = serde_json::to_string(info)?;
        let now = now_ms();
        let conn = self.lock()?;
        conn.execute(
            "INSERT INTO user_info(user_id, info_json, updated) VALUES (?1, ?2, ?3)
             ON CONFLICT(user_id) DO UPDATE SET info_json = excluded.info_json, updated = excluded.updated",
            params![user_id, raw, now],
        )?;
        Ok(info.clone())
    }

    // ------------------------------------------------------------------------
    // Items & Delta
    // ------------------------------------------------------------------------

    pub fn get_delta(&self, user_id: &str, cursor: i64, limit: usize) -> DbResult<DeltaResponse> {
        let clamped_limit = limit.clamp(1, 500) as i64;
        let fetch_limit = clamped_limit + 1;
        let conn = self.lock()?;

        let mut stmt = conn.prepare(
            "SELECT seq, item_id, type, change, rev, updated
             FROM changes
             WHERE user_id = ?1 AND seq > ?2
             ORDER BY seq ASC
             LIMIT ?3",
        )?;

        let rows: Vec<(i64, String, u8, u8, i64, i64)> = stmt
            .query_map(params![user_id, cursor, fetch_limit], |r| {
                Ok((
                    r.get(0)?,
                    r.get(1)?,
                    r.get(2)?,
                    r.get(3)?,
                    r.get(4)?,
                    r.get(5)?,
                ))
            })?
            .collect::<Result<Vec<_>, _>>()?;

        let has_more = rows.len() > clamped_limit as usize;
        let take_count = rows.len().min(clamped_limit as usize);

        let mut items = Vec::with_capacity(take_count);
        let mut next_cursor = cursor;
        for (seq, item_id_str, raw_type, raw_change, rev, updated) in
            rows.into_iter().take(take_count)
        {
            next_cursor = seq;
            items.push(DeltaChange {
                seq,
                id: JotId::from_str(&item_id_str)?,
                item_type: ItemType::try_from(raw_type)?,
                rev,
                change: ChangeKind::try_from(raw_change)?,
                updated,
            });
        }

        Ok(DeltaResponse {
            items,
            cursor: next_cursor,
            has_more,
        })
    }

    pub fn get_item(&self, user_id: &str, id: JotId) -> DbResult<StoredItem> {
        let (raw_type, rev, blob_path, updated, deleted) = {
            let conn = self.lock()?;
            let row: Option<(u8, i64, String, i64, i64)> = conn
                .query_row(
                    "SELECT type, rev, blob_path, updated, deleted
                     FROM items WHERE user_id = ?1 AND id = ?2",
                    params![user_id, id.to_hex()],
                    |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?, r.get(3)?, r.get(4)?)),
                )
                .optional()?;
            match row {
                Some(r) => r,
                None => return Err(ServerDbError::NotFound(format!("item {id}"))),
            }
        };

        if deleted != 0 {
            return Err(ServerDbError::NotFound(format!("item {id} deleted")));
        }

        let full_path = self.blobs_dir.join(blob_path);
        let bytes = std::fs::read(&full_path)?;
        let envelope: ItemEnvelope = serde_json::from_slice(&bytes)?;

        Ok(StoredItem {
            id,
            item_type: ItemType::try_from(raw_type)?,
            rev,
            updated,
            envelope,
        })
    }

    pub fn put_item(
        &self,
        user_id: &str,
        id: JotId,
        expected_rev: Option<i64>,
        envelope: &ItemEnvelope,
    ) -> DbResult<PutOutcome> {
        let payload = serde_json::to_vec(envelope)?;
        let item_type = envelope.item_type();
        let hex_id = id.to_hex();
        let rel_path = PathBuf::from(user_id)
            .join(&hex_id[..2])
            .join(format!("{hex_id}.json"));
        let full_path = self.blobs_dir.join(&rel_path);

        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        let existing: Option<(i64, i64)> = tx
            .query_row(
                "SELECT rev, deleted FROM items WHERE user_id = ?1 AND id = ?2",
                params![user_id, hex_id],
                |r| Ok((r.get(0)?, r.get(1)?)),
            )
            .optional()?;

        let (current_rev, was_deleted, is_create) = match existing {
            Some((rev, del)) => (rev, del != 0, false),
            None => (0, false, true),
        };

        if let Some(exp) = expected_rev {
            if exp != current_rev {
                return Err(ServerDbError::Conflict {
                    current_rev,
                    deleted: was_deleted,
                });
            }
        }

        // Write blob atomically on disk before committing SQLite transaction.
        write_atomic(&full_path, &payload)?;

        let new_rev = current_rev + 1;
        let now = now_ms();
        let rel_str = rel_path.to_string_lossy().to_string();

        tx.execute(
            "INSERT INTO items(user_id, id, type, rev, size, blob_path, updated, deleted)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, 0)
             ON CONFLICT(user_id, id) DO UPDATE SET
                type = excluded.type,
                rev = excluded.rev,
                size = excluded.size,
                blob_path = excluded.blob_path,
                updated = excluded.updated,
                deleted = 0",
            params![
                user_id,
                hex_id,
                item_type.as_u8(),
                new_rev,
                payload.len() as i64,
                rel_str,
                now,
            ],
        )?;

        let change_kind = if is_create || was_deleted {
            ChangeKind::Create
        } else {
            ChangeKind::Update
        };
        tx.execute(
            "INSERT INTO changes(user_id, item_id, type, change, rev, updated)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6)",
            params![
                user_id,
                hex_id,
                item_type.as_u8(),
                change_kind.as_u8(),
                new_rev,
                now,
            ],
        )?;

        tx.commit()?;
        Ok(PutOutcome {
            id,
            rev: new_rev,
            updated: now,
        })
    }

    pub fn delete_item(
        &self,
        user_id: &str,
        id: JotId,
        expected_rev: Option<i64>,
    ) -> DbResult<DeleteOutcome> {
        let hex_id = id.to_hex();
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        let existing: Option<(u8, i64, String, i64)> = tx
            .query_row(
                "SELECT type, rev, blob_path, deleted FROM items WHERE user_id = ?1 AND id = ?2",
                params![user_id, hex_id],
                |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?, r.get(3)?)),
            )
            .optional()?;

        let Some((raw_type, current_rev, blob_path, deleted)) = existing else {
            return Err(ServerDbError::NotFound(format!("item {id}")));
        };

        if let Some(exp) = expected_rev {
            if exp != current_rev {
                return Err(ServerDbError::Conflict {
                    current_rev,
                    deleted: deleted != 0,
                });
            }
        }

        if deleted != 0 {
            return Ok(DeleteOutcome {
                id,
                rev: current_rev,
            });
        }

        let new_rev = current_rev + 1;
        let now = now_ms();

        tx.execute(
            "UPDATE items SET rev = ?1, size = 0, updated = ?2, deleted = 1
             WHERE user_id = ?3 AND id = ?4",
            params![new_rev, now, user_id, hex_id],
        )?;

        tx.execute(
            "INSERT INTO changes(user_id, item_id, type, change, rev, updated)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6)",
            params![
                user_id,
                hex_id,
                raw_type,
                ChangeKind::Delete.as_u8(),
                new_rev,
                now,
            ],
        )?;

        tx.commit()?;

        let full_path = self.blobs_dir.join(blob_path);
        let _ = std::fs::remove_file(full_path);

        Ok(DeleteOutcome { id, rev: new_rev })
    }

    // ------------------------------------------------------------------------
    // Binary Blobs (/api/blobs/{id}) for Resource attachments (P2 ready)
    // ------------------------------------------------------------------------

    pub fn put_blob(&self, user_id: &str, id: JotId, data: &[u8]) -> DbResult<(i64, String)> {
        let hex_id = id.to_hex();
        let sha256 = hex::encode(Sha256::digest(data));
        let rel_path = PathBuf::from(user_id)
            .join("bin")
            .join(&hex_id[..2])
            .join(&hex_id);
        let full_path = self.blobs_dir.join(&rel_path);
        write_atomic(&full_path, data)?;

        let now = now_ms();
        let size = data.len() as i64;
        let conn = self.lock()?;
        conn.execute(
            "INSERT INTO blobs(user_id, id, size, sha256, blob_path, updated)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6)
             ON CONFLICT(user_id, id) DO UPDATE SET
                size = excluded.size,
                sha256 = excluded.sha256,
                blob_path = excluded.blob_path,
                updated = excluded.updated",
            params![
                user_id,
                hex_id,
                size,
                sha256,
                rel_path.to_string_lossy().to_string(),
                now,
            ],
        )?;
        Ok((size, sha256))
    }

    pub fn get_blob(&self, user_id: &str, id: JotId) -> DbResult<Vec<u8>> {
        let blob_path: Option<String> = {
            let conn = self.lock()?;
            conn.query_row(
                "SELECT blob_path FROM blobs WHERE user_id = ?1 AND id = ?2",
                params![user_id, id.to_hex()],
                |r| r.get(0),
            )
            .optional()?
        };
        let Some(rel) = blob_path else {
            return Err(ServerDbError::NotFound(format!("blob {id}")));
        };
        Ok(std::fs::read(self.blobs_dir.join(rel))?)
    }

    pub fn delete_blob(&self, user_id: &str, id: JotId) -> DbResult<()> {
        let blob_path: Option<String> = {
            let conn = self.lock()?;
            let p = conn
                .query_row(
                    "SELECT blob_path FROM blobs WHERE user_id = ?1 AND id = ?2",
                    params![user_id, id.to_hex()],
                    |r| r.get(0),
                )
                .optional()?;
            conn.execute(
                "DELETE FROM blobs WHERE user_id = ?1 AND id = ?2",
                params![user_id, id.to_hex()],
            )?;
            p
        };
        if let Some(rel) = blob_path {
            let _ = std::fs::remove_file(self.blobs_dir.join(rel));
        }
        Ok(())
    }
}

fn write_atomic(path: &Path, data: &[u8]) -> std::io::Result<()> {
    if let Some(parent) = path.parent() {
        std::fs::create_dir_all(parent)?;
    }
    let tmp = path.with_extension(format!("tmp.{}", Uuid::new_v4().simple()));
    std::fs::write(&tmp, data)?;
    std::fs::rename(&tmp, path)?;
    Ok(())
}
