//! JotLite client core: local SQLite+FTS5 storage, Markdown rendering,
//! Argon2id+AES-256-GCM E2EE, note revision history, incremental sync (JotLite Server & WebDAV),
//! and full Joplin-compatible importers & exporters.

pub mod crypto;
pub mod export;
pub mod import;
pub mod render;
pub mod store;
pub mod svg_render;
pub mod sync;
pub mod syntax;
pub mod vault_lock;

use thiserror::Error;

pub use export::{
    export_all_markdown, export_all_markdown_frontmatter, export_html_dir, export_html_file,
    export_jex, export_note_markdown, export_note_markdown_frontmatter, export_raw_dir,
    ExportScope,
};
pub use import::{
    html_to_markdown, import_enex, import_html, import_jex, import_joplin_database,
    import_markdown, import_markdown_frontmatter, import_obsidian_vault, import_raw_dir,
    import_txt,
};
pub use render::{
    render_markdown, render_markdown_with_options, MarkdownRenderOptions, RenderedMarkdown,
};
pub use store::{
    AppSettings, BacklinkRef, BrokenLinkRef, IntegrityReport, NoteUpdate, OutgoingLinkRef,
    ResourceNoteRef, ResourceUsage, SavedSearch, Store, SyncDiagnostics, CONFLICTS_FOLDER_TITLE,
};
pub use svg_render::{render_latex_to_svg, render_mermaid_to_svg};
pub use sync::{
    check_github_latest_release, NetOptions, SyncClient, SyncProgress, SyncReport,
    UpdateCheckResult, WebDavSyncClient,
};
pub use vault_lock::{
    disable_vault_lock, enable_vault_lock, seal_vault_db, unlock_vault, vault_lock_status,
    VaultLockStatus,
};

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
    #[error("同步已取消")]
    SyncCancelled,
    #[error("internal error: {0}")]
    Internal(String),
}
