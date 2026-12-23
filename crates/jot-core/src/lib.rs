//! JotLite client core: local SQLite+FTS5 storage, Markdown rendering,
//! Argon2id+AES-256-GCM E2EE, note revision history, incremental sync,
//! Joplin importers (JEX & SQLite), and Markdown export.

pub mod crypto;
pub mod export;
pub mod import;
pub mod render;
pub mod store;
pub mod sync;

use thiserror::Error;

pub use export::{export_all_markdown, export_note_markdown};
pub use import::{import_jex, import_joplin_database};
pub use render::{render_markdown, RenderedMarkdown};
pub use store::{AppSettings, NoteUpdate, Store, CONFLICTS_FOLDER_TITLE};
pub use sync::{SyncClient, SyncProgress, SyncReport};

pub type CoreResult<T> = Result<T, CoreError>;

#[derive(Debug, Error)]
pub enum CoreError {
    #[error("database error: {0}")]
    Db(#[from] rusqlite::Error),
    #[error("serialization error: {0}")]
    Json(#[from] serde_json::Error),
    #[error("model error: {0}")]
    Model(#[from] jot_model::ModelError),
    #[error("io error: {0}")]
    Io(#[from] std::io::Error),
    #[error("not found: {0}")]
    NotFound(String),
    #[error("invalid input: {0}")]
    InvalidInput(String),
    #[error("unauthorized: invalid or expired session token")]
    Unauthorized,
    #[error("E2EE_LOCKED: master key {0} is locked; enter passphrase to unlock")]
    E2eeLocked(String),
    #[error("crypto error: {0}")]
    Crypto(String),
    #[error("sync error: {0}")]
    Sync(String),
    #[error("internal error: {0}")]
    Internal(String),
}
