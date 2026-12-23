//! Server-side SQLite (WAL) metadata + change log and filesystem blob storage.

use std::path::{Path, PathBuf};
use std::str::FromStr;
use std::sync::Mutex;

use argon2::password_hash::rand_core::OsRng;
use argon2::password_hash::{PasswordHash, PasswordHasher, PasswordVerifier, SaltString};
use argon2::Argon2;
use jot_model::{
    now_ms, ChangeKind, DeltaChange, DeltaResponse, ItemEnvelope, ItemType, JotId, ShareInfo,
    SyncInfo,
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

CREATE TABLE IF NOT EXISTS oidc_identities (
    issuer  TEXT NOT NULL,
    sub     TEXT NOT NULL,
    user_id TEXT NOT NULL,
    created INTEGER NOT NULL,
    PRIMARY KEY(issuer, sub)
);

CREATE INDEX IF NOT EXISTS idx_oidc_user ON oidc_identities(user_id);

CREATE TABLE IF NOT EXISTS shares (
    share_id      TEXT PRIMARY KEY,
    user_id       TEXT NOT NULL,
    note_id       TEXT NOT NULL,
    title         TEXT NOT NULL,
    body_md       TEXT NOT NULL,
    rendered_html TEXT NOT NULL,
    has_math      INTEGER NOT NULL DEFAULT 0,
    has_mermaid   INTEGER NOT NULL DEFAULT 0,
    created       INTEGER NOT NULL,
    updated       INTEGER NOT NULL,
    expires_at    INTEGER
);

CREATE UNIQUE INDEX IF NOT EXISTS idx_shares_user_note ON shares(user_id, note_id);

CREATE TABLE IF NOT EXISTS share_resources (
    share_id    TEXT NOT NULL,
    resource_id TEXT NOT NULL,
    filename    TEXT NOT NULL,
    mime        TEXT NOT NULL,
    blob_path   TEXT NOT NULL,
    PRIMARY KEY(share_id, resource_id)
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

#[derive(Debug, Clone)]
pub struct PublicShareRecord {
    pub share_id: String,
    pub note_id: JotId,
    pub title: String,
    pub rendered_html: String,
    pub has_math: bool,
    pub has_mermaid: bool,
    pub created: i64,
    pub updated: i64,
    pub expires_at: Option<i64>,
}

#[derive(Debug, Clone)]
pub struct ShareResourceData {
    pub id: JotId,
    pub filename: String,
    pub mime: String,
    pub bytes: Vec<u8>,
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
        tx.execute("DELETE FROM oidc_identities WHERE user_id = ?1", [&uid])?;
        tx.execute(
            "DELETE FROM share_resources WHERE share_id IN (SELECT share_id FROM shares WHERE user_id = ?1)",
            [&uid],
        )?;
        tx.execute("DELETE FROM shares WHERE user_id = ?1", [&uid])?;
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

    /// Authenticates or auto-provisions a user coming from an OIDC provider (e.g. Authentik),
    /// binding `(issuer, sub)` to the local user account and issuing a regular session token.
    pub fn authenticate_oidc(
        &self,
        issuer: &str,
        sub: &str,
        email: &str,
        auto_provision: bool,
    ) -> DbResult<(UserRecord, String, i64)> {
        let email_norm = email.trim().to_lowercase();
        let now = now_ms();
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        // 1. Existing OIDC identity mapping
        let mapped_user: Option<(String, String, i64)> = tx
            .query_row(
                "SELECT u.id, u.email, u.created
                 FROM oidc_identities oi
                 JOIN users u ON u.id = oi.user_id
                 WHERE oi.issuer = ?1 AND oi.sub = ?2",
                params![issuer, sub],
                |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?)),
            )
            .optional()?;

        let user = if let Some((id, stored_email, created)) = mapped_user {
            UserRecord {
                id,
                email: stored_email,
                created,
            }
        } else {
            // 2. Match existing user by email, or auto-provision if enabled.
            let by_email: Option<(String, String, i64)> = tx
                .query_row(
                    "SELECT id, email, created FROM users WHERE email = ?1",
                    [&email_norm],
                    |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?)),
                )
                .optional()?;

            let user = if let Some((id, stored_email, created)) = by_email {
                UserRecord {
                    id,
                    email: stored_email,
                    created,
                }
            } else if auto_provision {
                let id = Uuid::new_v4().simple().to_string();
                // Non-PHC placeholder ensures password login fails until explicitly set via CLI.
                tx.execute(
                    "INSERT INTO users(id, email, pw_hash, created) VALUES (?1, ?2, '!oidc-only', ?3)",
                    params![id, email_norm, now],
                )?;
                UserRecord {
                    id,
                    email: email_norm,
                    created: now,
                }
            } else {
                return Err(ServerDbError::Unauthorized);
            };

            tx.execute(
                "INSERT OR REPLACE INTO oidc_identities(issuer, sub, user_id, created)
                 VALUES (?1, ?2, ?3, ?4)",
                params![issuer, sub, user.id, now],
            )?;
            user
        };

        let mut token_bytes = [0u8; 32];
        OsRng.fill_bytes(&mut token_bytes);
        let token = hex::encode(token_bytes);
        let expires = now.saturating_add(self.session_ttl_ms);

        tx.execute(
            "INSERT INTO sessions(token, user_id, expires) VALUES (?1, ?2, ?3)",
            params![token, user.id, expires],
        )?;
        tx.commit()?;

        Ok((user, token, expires))
    }

    // ------------------------------------------------------------------------
    // Public Note Shares (P5)
    // ------------------------------------------------------------------------

    /// Looks up the existing `share_id` for `(user_id, note_id)` if the note is already shared.
    pub fn find_share_id_for_note(
        &self,
        user_id: &str,
        note_id: JotId,
    ) -> DbResult<Option<String>> {
        let conn = self.lock()?;
        let found: Option<String> = conn
            .query_row(
                "SELECT share_id FROM shares WHERE user_id = ?1 AND note_id = ?2",
                params![user_id, note_id.to_hex()],
                |r| r.get(0),
            )
            .optional()?;
        Ok(found)
    }

    #[allow(clippy::too_many_arguments)]
    pub fn upsert_share(
        &self,
        user_id: &str,
        share_id: &str,
        note_id: JotId,
        title: &str,
        body_md: &str,
        rendered_html: &str,
        has_math: bool,
        has_mermaid: bool,
        expires_at: Option<i64>,
        resources: &[ShareResourceData],
    ) -> DbResult<ShareInfo> {
        let now = now_ms();
        let note_hex = note_id.to_hex();

        // Persist embedded resource snapshots on disk under `blobs_dir/shares/{share_id}/{res_id}`.
        let mut written_resources = Vec::with_capacity(resources.len());
        for res in resources {
            let res_hex = res.id.to_hex();
            let rel_path = PathBuf::from("shares").join(share_id).join(&res_hex);
            let full_path = self.blobs_dir.join(&rel_path);
            write_atomic(&full_path, &res.bytes)?;
            written_resources.push((
                res_hex,
                res.filename.clone(),
                res.mime.clone(),
                rel_path.to_string_lossy().to_string(),
            ));
        }

        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        let existing_created: Option<i64> = tx
            .query_row(
                "SELECT created FROM shares WHERE share_id = ?1 AND user_id = ?2",
                params![share_id, user_id],
                |r| r.get(0),
            )
            .optional()?;
        let created = existing_created.unwrap_or(now);

        tx.execute(
            "INSERT INTO shares(share_id, user_id, note_id, title, body_md, rendered_html, has_math, has_mermaid, created, updated, expires_at)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11)
             ON CONFLICT(share_id) DO UPDATE SET
                title = excluded.title,
                body_md = excluded.body_md,
                rendered_html = excluded.rendered_html,
                has_math = excluded.has_math,
                has_mermaid = excluded.has_mermaid,
                updated = excluded.updated,
                expires_at = excluded.expires_at",
            params![
                share_id,
                user_id,
                note_hex,
                title,
                body_md,
                rendered_html,
                if has_math { 1i64 } else { 0i64 },
                if has_mermaid { 1i64 } else { 0i64 },
                created,
                now,
                expires_at,
            ],
        )?;

        tx.execute(
            "DELETE FROM share_resources WHERE share_id = ?1",
            [share_id],
        )?;
        for (res_hex, filename, mime, rel_str) in written_resources {
            tx.execute(
                "INSERT INTO share_resources(share_id, resource_id, filename, mime, blob_path)
                 VALUES (?1, ?2, ?3, ?4, ?5)",
                params![share_id, res_hex, filename, mime, rel_str],
            )?;
        }

        tx.commit()?;

        Ok(ShareInfo {
            share_id: share_id.to_string(),
            note_id,
            title: title.to_string(),
            url_path: format!("/s/{share_id}"),
            created,
            updated: now,
            expires_at,
        })
    }

    pub fn list_shares(&self, user_id: &str, note_id: Option<JotId>) -> DbResult<Vec<ShareInfo>> {
        let conn = self.lock()?;
        let mut out = Vec::new();
        if let Some(nid) = note_id {
            let mut stmt = conn.prepare(
                "SELECT share_id, note_id, title, created, updated, expires_at
                 FROM shares WHERE user_id = ?1 AND note_id = ?2 ORDER BY updated DESC",
            )?;
            let rows = stmt.query_map(params![user_id, nid.to_hex()], |r| {
                Ok((
                    r.get::<_, String>(0)?,
                    r.get::<_, String>(1)?,
                    r.get::<_, String>(2)?,
                    r.get::<_, i64>(3)?,
                    r.get::<_, i64>(4)?,
                    r.get::<_, Option<i64>>(5)?,
                ))
            })?;
            for row in rows {
                let (share_id, note_hex, title, created, updated, expires_at) = row?;
                out.push(ShareInfo {
                    url_path: format!("/s/{share_id}"),
                    share_id,
                    note_id: JotId::from_str(&note_hex)?,
                    title,
                    created,
                    updated,
                    expires_at,
                });
            }
        } else {
            let mut stmt = conn.prepare(
                "SELECT share_id, note_id, title, created, updated, expires_at
                 FROM shares WHERE user_id = ?1 ORDER BY updated DESC",
            )?;
            let rows = stmt.query_map([user_id], |r| {
                Ok((
                    r.get::<_, String>(0)?,
                    r.get::<_, String>(1)?,
                    r.get::<_, String>(2)?,
                    r.get::<_, i64>(3)?,
                    r.get::<_, i64>(4)?,
                    r.get::<_, Option<i64>>(5)?,
                ))
            })?;
            for row in rows {
                let (share_id, note_hex, title, created, updated, expires_at) = row?;
                out.push(ShareInfo {
                    url_path: format!("/s/{share_id}"),
                    share_id,
                    note_id: JotId::from_str(&note_hex)?,
                    title,
                    created,
                    updated,
                    expires_at,
                });
            }
        }
        Ok(out)
    }

    pub fn delete_share(&self, user_id: &str, share_id: &str) -> DbResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let affected = tx.execute(
            "DELETE FROM shares WHERE share_id = ?1 AND user_id = ?2",
            params![share_id, user_id],
        )?;
        if affected == 0 {
            return Err(ServerDbError::NotFound(format!("share {share_id}")));
        }
        tx.execute(
            "DELETE FROM share_resources WHERE share_id = ?1",
            [share_id],
        )?;
        tx.commit()?;

        let dir = self.blobs_dir.join("shares").join(share_id);
        if dir.exists() {
            let _ = std::fs::remove_dir_all(dir);
        }
        Ok(())
    }

    pub fn get_public_share(&self, share_id: &str) -> DbResult<PublicShareRecord> {
        struct ShareRow {
            note_hex: String,
            title: String,
            rendered_html: String,
            has_math: i64,
            has_mermaid: i64,
            created: i64,
            updated: i64,
            expires_at: Option<i64>,
        }

        let conn = self.lock()?;
        let row: Option<ShareRow> = conn
            .query_row(
                "SELECT note_id, title, rendered_html, has_math, has_mermaid, created, updated, expires_at
                 FROM shares WHERE share_id = ?1",
                [share_id],
                |r| {
                    Ok(ShareRow {
                        note_hex: r.get(0)?,
                        title: r.get(1)?,
                        rendered_html: r.get(2)?,
                        has_math: r.get(3)?,
                        has_mermaid: r.get(4)?,
                        created: r.get(5)?,
                        updated: r.get(6)?,
                        expires_at: r.get(7)?,
                    })
                },
            )
            .optional()?;

        let Some(r) = row else {
            return Err(ServerDbError::NotFound(format!("share {share_id}")));
        };

        if let Some(exp) = r.expires_at {
            if exp <= now_ms() {
                return Err(ServerDbError::NotFound(format!("share {share_id} expired")));
            }
        }

        Ok(PublicShareRecord {
            share_id: share_id.to_string(),
            note_id: JotId::from_str(&r.note_hex)?,
            title: r.title,
            rendered_html: r.rendered_html,
            has_math: r.has_math != 0,
            has_mermaid: r.has_mermaid != 0,
            created: r.created,
            updated: r.updated,
            expires_at: r.expires_at,
        })
    }

    pub fn get_public_share_resource(
        &self,
        share_id: &str,
        resource_id: JotId,
    ) -> DbResult<(String, String, Vec<u8>)> {
        // Ensure share still exists and is not expired.
        let _ = self.get_public_share(share_id)?;

        let row: Option<(String, String, String)> = {
            let conn = self.lock()?;
            conn.query_row(
                "SELECT filename, mime, blob_path
                 FROM share_resources WHERE share_id = ?1 AND resource_id = ?2",
                params![share_id, resource_id.to_hex()],
                |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?)),
            )
            .optional()?
        };

        let Some((filename, mime, rel_path)) = row else {
            return Err(ServerDbError::NotFound(format!(
                "share resource {share_id}/{resource_id}"
            )));
        };
        let bytes = std::fs::read(self.blobs_dir.join(rel_path))?;
        Ok((filename, mime, bytes))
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
