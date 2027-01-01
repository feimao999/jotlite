//! Local SQLite + FTS5 storage layer for JotLite.

mod p2;
mod p3;
mod search_query;
pub(crate) use p2::guess_mime_from_ext;

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::str::FromStr;
use std::sync::Mutex;

use jot_model::{
    now_ms, Folder, FolderSummary, ItemEnvelope, ItemType, JotId, Note, NoteSort, NoteSummary,
    NoteTag, Resource, Revision, SearchHit, Tag,
};
use rusqlite::{params, Connection, OptionalExtension, Row, Transaction};
use serde::{Deserialize, Serialize};

use crate::crypto::KeyRing;
use crate::render::MarkdownRenderOptions;
use crate::{CoreError, CoreResult};

const SCHEMA_SQL: &str = include_str!("schema.sql");
pub const CONFLICTS_FOLDER_TITLE: &str = "冲突";
const KV_SYNC_CURSOR: &str = "sync_cursor";
const KV_CONFLICTS_FOLDER_ID: &str = "conflicts_folder_id";
pub(super) const KV_SETTINGS: &str = "app_settings";

/// User-facing application settings stored in the local `kv` table.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AppSettings {
    // --- Sync Target & Credentials ---
    /// `"none"` | `"jot_server"` | `"webdav"`
    #[serde(default)]
    pub sync_target: String,
    /// `"password"` | `"oidc"` (applies when `sync_target == "jot_server"`)
    #[serde(default = "default_server_auth_mode")]
    pub server_auth_mode: String,
    #[serde(default)]
    pub server_url: String,
    #[serde(default)]
    pub email: String,
    #[serde(default)]
    pub server_password: String,
    #[serde(default)]
    pub auth_token: String,
    #[serde(default)]
    pub webdav_url: String,
    #[serde(default)]
    pub webdav_username: String,
    #[serde(default)]
    pub webdav_password: String,
    #[serde(default = "default_sync_interval")]
    pub sync_interval_secs: u64,
    /// `"always"` | `"auto"` | `"manual"`
    #[serde(default = "default_resource_download_mode")]
    pub sync_resource_download_mode: String,
    #[serde(default = "default_max_concurrent_connections")]
    pub sync_max_concurrent_connections: u8,
    #[serde(default = "default_true")]
    pub sync_wipe_out_fail_safe: bool,
    #[serde(default)]
    pub net_ignore_tls_errors: bool,
    #[serde(default)]
    pub net_proxy_enabled: bool,
    #[serde(default)]
    pub net_proxy_url: String,
    #[serde(default = "default_proxy_timeout")]
    pub net_proxy_timeout_secs: u64,
    #[serde(default)]
    pub encryption_allow_unencrypted_uploads: bool,

    // --- General ---
    #[serde(default = "default_locale")]
    pub locale: String,
    #[serde(default = "default_date_format")]
    pub date_format: String,
    #[serde(default = "default_time_format")]
    pub time_format: String,
    #[serde(default)]
    pub external_editor_path: String,
    #[serde(default)]
    pub external_editor_args: String,
    #[serde(default = "default_true")]
    pub trash_auto_delete: bool,
    #[serde(default = "default_ttl_days")]
    pub trash_ttl_days: u32,
    #[serde(default = "default_pdf_page_size")]
    pub export_pdf_page_size: String,
    #[serde(default = "default_pdf_orientation")]
    pub export_pdf_page_orientation: String,

    // --- Application (Desktop) ---
    #[serde(default = "default_true")]
    pub show_tray_icon: bool,
    #[serde(default)]
    pub start_minimized: bool,
    #[serde(default)]
    pub global_hotkey: String,

    // --- Appearance ---
    /// `"light"` | `"dark"` | `"dracula"` | `"solarized-light"` | `"solarized-dark"` | `"nord"` | `"aritim-dark"` | `"oled-dark"` (also accepts legacy `"system"`)
    #[serde(default = "default_theme")]
    pub theme: String,
    #[serde(default)]
    pub theme_auto_detect: bool,
    #[serde(default = "default_light_theme")]
    pub preferred_light_theme: String,
    #[serde(default = "default_dark_theme")]
    pub preferred_dark_theme: String,
    #[serde(default = "default_true")]
    pub show_sort_order_buttons: bool,
    #[serde(default = "default_true")]
    pub show_note_counts: bool,
    #[serde(default = "default_true")]
    pub show_completed_todos: bool,
    #[serde(default = "default_true")]
    pub show_checkbox_completion_chart: bool,
    #[serde(default)]
    pub viewer_font_family: String,
    /// `"default"` | `"compact"` | `"wide"`
    #[serde(default = "default_scrollbar_size")]
    pub scrollbar_size: String,

    // --- Editor ---
    #[serde(default = "default_editor_font_size")]
    pub editor_font_size: u16,
    #[serde(default)]
    pub editor_monospace_font: String,
    /// `0` = full width, otherwise px (e.g. 600, 800, 960)
    #[serde(default)]
    pub editor_max_width: u16,
    #[serde(default = "default_true")]
    pub editor_auto_matching_braces: bool,
    #[serde(default = "default_true")]
    pub editor_highlight_active_line: bool,
    #[serde(default = "default_true")]
    pub editor_inline_rendering: bool,
    #[serde(default)]
    pub editor_spellcheck: bool,
    #[serde(default = "default_true")]
    pub editor_word_wrap: bool,
    #[serde(default)]
    pub editor_line_numbers: bool,
    #[serde(default = "default_true")]
    pub editor_enable_text_patterns: bool,
    #[serde(default)]
    pub editor_paste_preserve_colors: bool,

    // --- Markdown Plugins ---
    #[serde(default)]
    pub markdown: MarkdownRenderOptions,

    // --- Note & History ---
    /// `"title"` | `"body"`
    #[serde(default = "default_focus_title")]
    pub new_note_focus: String,
    /// `"title"` | `"body"`
    #[serde(default = "default_focus_title")]
    pub new_todo_focus: String,
    /// `"never"` | `"always"` | `"ask"`
    #[serde(default = "default_image_resizing")]
    pub image_resizing: String,
    #[serde(default = "default_image_max_dimension")]
    pub image_max_dimension: u16,
    #[serde(default = "default_true")]
    pub notes_show_note_link_icon: bool,
    #[serde(default = "default_true")]
    pub revision_enabled: bool,
    #[serde(default = "default_ttl_days")]
    pub revision_ttl_days: u32,

    // --- Web Clipper ---
    #[serde(default = "default_clipper_enabled")]
    pub clipper_enabled: bool,
    #[serde(default = "default_clipper_port")]
    pub clipper_port: u16,
    #[serde(default)]
    pub clipper_token: String,

    // --- Keyboard Shortcuts & Saved Searches ---
    #[serde(default)]
    pub custom_keymaps: HashMap<String, String>,
    #[serde(default)]
    pub saved_searches: Vec<SavedSearch>,

    // --- Pinned Notes & Auto-Backup ---
    #[serde(default)]
    pub pinned_note_ids: Vec<String>,
    #[serde(default)]
    pub backup_enabled: bool,
    #[serde(default)]
    pub backup_dir: String,
    #[serde(default = "default_backup_interval_hours")]
    pub backup_interval_hours: u32,
    #[serde(default = "default_backup_keep_count")]
    pub backup_keep_count: u16,
    #[serde(default)]
    pub backup_last_run_ms: i64,
}

fn default_backup_interval_hours() -> u32 {
    24
}

fn default_backup_keep_count() -> u16 {
    7
}

fn default_true() -> bool {
    true
}

fn default_sync_interval() -> u64 {
    300
}

fn default_resource_download_mode() -> String {
    "always".to_string()
}

fn default_max_concurrent_connections() -> u8 {
    5
}

fn default_proxy_timeout() -> u64 {
    60
}

fn default_server_auth_mode() -> String {
    "password".to_string()
}

fn default_theme() -> String {
    "light".to_string()
}

fn default_light_theme() -> String {
    "light".to_string()
}

fn default_dark_theme() -> String {
    "dark".to_string()
}

fn default_locale() -> String {
    "zh-CN".to_string()
}

fn default_date_format() -> String {
    "YYYY-MM-DD".to_string()
}

fn default_time_format() -> String {
    "HH:mm".to_string()
}

fn default_ttl_days() -> u32 {
    90
}

fn default_pdf_page_size() -> String {
    "A4".to_string()
}

fn default_pdf_orientation() -> String {
    "portrait".to_string()
}

fn default_scrollbar_size() -> String {
    "default".to_string()
}

fn default_editor_font_size() -> u16 {
    15
}

fn default_focus_title() -> String {
    "title".to_string()
}

fn default_image_resizing() -> String {
    "ask".to_string()
}

fn default_image_max_dimension() -> u16 {
    1920
}

fn default_clipper_enabled() -> bool {
    true
}

fn default_clipper_port() -> u16 {
    41184
}

impl Default for AppSettings {
    fn default() -> Self {
        Self {
            sync_target: String::new(),
            server_auth_mode: default_server_auth_mode(),
            server_url: String::new(),
            email: String::new(),
            server_password: String::new(),
            auth_token: String::new(),
            webdav_url: String::new(),
            webdav_username: String::new(),
            webdav_password: String::new(),
            sync_interval_secs: default_sync_interval(),
            sync_resource_download_mode: default_resource_download_mode(),
            sync_max_concurrent_connections: default_max_concurrent_connections(),
            sync_wipe_out_fail_safe: true,
            net_ignore_tls_errors: false,
            net_proxy_enabled: false,
            net_proxy_url: String::new(),
            net_proxy_timeout_secs: default_proxy_timeout(),
            encryption_allow_unencrypted_uploads: false,
            locale: default_locale(),
            date_format: default_date_format(),
            time_format: default_time_format(),
            external_editor_path: String::new(),
            external_editor_args: String::new(),
            trash_auto_delete: true,
            trash_ttl_days: default_ttl_days(),
            export_pdf_page_size: default_pdf_page_size(),
            export_pdf_page_orientation: default_pdf_orientation(),
            show_tray_icon: true,
            start_minimized: false,
            global_hotkey: String::new(),
            theme: default_theme(),
            theme_auto_detect: false,
            preferred_light_theme: default_light_theme(),
            preferred_dark_theme: default_dark_theme(),
            show_sort_order_buttons: true,
            show_note_counts: true,
            show_completed_todos: true,
            show_checkbox_completion_chart: true,
            viewer_font_family: String::new(),
            scrollbar_size: default_scrollbar_size(),
            editor_font_size: default_editor_font_size(),
            editor_monospace_font: String::new(),
            editor_max_width: 0,
            editor_auto_matching_braces: true,
            editor_highlight_active_line: true,
            editor_inline_rendering: true,
            editor_spellcheck: false,
            editor_word_wrap: true,
            editor_line_numbers: false,
            editor_enable_text_patterns: true,
            editor_paste_preserve_colors: false,
            markdown: MarkdownRenderOptions::default(),
            new_note_focus: default_focus_title(),
            new_todo_focus: default_focus_title(),
            image_resizing: default_image_resizing(),
            image_max_dimension: default_image_max_dimension(),
            notes_show_note_link_icon: true,
            revision_enabled: true,
            revision_ttl_days: default_ttl_days(),
            clipper_enabled: default_clipper_enabled(),
            clipper_port: default_clipper_port(),
            clipper_token: String::new(),
            custom_keymaps: HashMap::new(),
            saved_searches: Vec::new(),
            pinned_note_ids: Vec::new(),
            backup_enabled: false,
            backup_dir: String::new(),
            backup_interval_hours: default_backup_interval_hours(),
            backup_keep_count: default_backup_keep_count(),
            backup_last_run_ms: 0,
        }
    }
}

impl AppSettings {
    /// Resolves effective sync target, migrating legacy settings that had `server_url` set.
    pub fn effective_sync_target(&self) -> &str {
        match self.sync_target.as_str() {
            "none" => "none",
            "webdav" => "webdav",
            "jot_server" => "jot_server",
            _ => {
                if !self.webdav_url.trim().is_empty() && self.server_url.trim().is_empty() {
                    "webdav"
                } else if !self.server_url.trim().is_empty() {
                    "jot_server"
                } else {
                    "none"
                }
            }
        }
    }
    pub fn effective_server_auth_mode(&self) -> &str {
        match self.server_auth_mode.as_str() {
            "oidc" => "oidc",
            _ => "password",
        }
    }
}

/// User-saved search / smart view pinned in the sidebar.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct SavedSearch {
    pub name: String,
    pub query: String,
}

/// Lightweight note reference attached to a resource usage entry.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct ResourceNoteRef {
    pub id: JotId,
    pub title: String,
}

/// Incoming backlink reference with surrounding context snippet.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct BacklinkRef {
    pub id: JotId,
    pub title: String,
    #[serde(default)]
    pub excerpt: String,
}

/// Outgoing `:/<id>` link target discovered inside a note.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct OutgoingLinkRef {
    pub id: JotId,
    /// `"note"` | `"resource"` | `"broken"`
    pub kind: String,
    pub title: String,
    pub broken: bool,
}

/// Broken internal link reported by data integrity check.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct BrokenLinkRef {
    pub note_id: JotId,
    pub note_title: String,
    pub target_id: JotId,
}

/// Structured report from SQLite + resource SHA-256 + link integrity inspection.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct IntegrityReport {
    pub sqlite_ok: bool,
    pub sqlite_messages: Vec<String>,
    pub total_notes: usize,
    pub total_folders: usize,
    pub total_resources: usize,
    pub missing_blobs: Vec<ResourceNoteRef>,
    pub corrupt_blobs: Vec<ResourceNoteRef>,
    pub broken_links: Vec<BrokenLinkRef>,
}

/// Attachment entry with referencing notes, for the "Note attachments..." manager.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct ResourceUsage {
    pub resource: Resource,
    pub has_blob: bool,
    pub referenced_by: Vec<ResourceNoteRef>,
}

/// Local database & sync diagnostics for Tools -> Synchronisation status.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct SyncDiagnostics {
    pub sync_target: String,
    pub folders: usize,
    pub notes: usize,
    pub todos: usize,
    pub tags: usize,
    pub resources: usize,
    pub revisions: usize,
    pub trashed_notes: usize,
    pub conflicts: usize,
    pub dirty_items: usize,
    pub sync_cursor: i64,
    pub e2ee_enabled: bool,
    pub e2ee_unlocked: bool,
    pub total_resource_bytes: u64,
}

/// Partial update payload for editing an existing note.
#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct NoteUpdate {
    pub parent_id: Option<Option<JotId>>,
    pub title: Option<String>,
    pub body: Option<String>,
    pub is_todo: Option<bool>,
    pub todo_due: Option<Option<i64>>,
    pub todo_completed: Option<Option<i64>>,
    #[serde(default)]
    pub order: Option<f64>,
    #[serde(default)]
    pub source_url: Option<Option<String>>,
    #[serde(default)]
    pub user_created_time: Option<i64>,
    #[serde(default)]
    pub user_updated_time: Option<i64>,
}

/// A locally modified or deleted item waiting to be pushed to the server.
#[derive(Debug, Clone)]
pub struct DirtyItem {
    pub item_id: JotId,
    pub item_type: ItemType,
    pub rev: i64,
    pub deleted_locally: bool,
    pub envelope: Option<ItemEnvelope>,
}

/// An incoming remote item update or deletion to apply inside a transaction.
#[derive(Debug, Clone)]
pub enum RemoteChange {
    Upsert {
        id: JotId,
        item_type: ItemType,
        rev: i64,
        envelope: ItemEnvelope,
    },
    Delete {
        id: JotId,
        item_type: ItemType,
        rev: i64,
    },
}

/// Thread-safe local SQLite store with disk-backed (or in-memory) attachment blob storage
/// and an in-memory E2EE keyring.
pub struct Store {
    conn: Mutex<Connection>,
    resources_dir: Option<PathBuf>,
    mem_blobs: Mutex<HashMap<JotId, Vec<u8>>>,
    pub(super) keyring: Mutex<KeyRing>,
}

impl Store {
    /// Opens or creates a persistent SQLite database at `path`, storing resource blobs
    /// in a sibling `resources/` directory.
    pub fn open(path: impl AsRef<Path>) -> CoreResult<Self> {
        let p = path.as_ref();
        let res_dir = p
            .parent()
            .filter(|d| !d.as_os_str().is_empty())
            .unwrap_or_else(|| Path::new("."))
            .join("resources");
        Self::open_with_resources_dir(p, res_dir)
    }

    /// Opens or creates a persistent SQLite database with an explicit resource blob directory.
    pub fn open_with_resources_dir(
        db_path: impl AsRef<Path>,
        resources_dir: impl AsRef<Path>,
    ) -> CoreResult<Self> {
        if let Some(parent) = db_path.as_ref().parent() {
            if !parent.as_os_str().is_empty() {
                std::fs::create_dir_all(parent)?;
            }
        }
        std::fs::create_dir_all(resources_dir.as_ref())?;
        let conn = Connection::open(db_path)?;
        Self::init(conn, Some(resources_dir.as_ref().to_path_buf()))
    }

    /// Flushes SQLite WAL frames into the main database file (safe prior to vault sealing/backup).
    pub fn checkpoint_wal(&self) -> CoreResult<()> {
        let conn = self.lock()?;
        conn.execute_batch("PRAGMA wal_checkpoint(TRUNCATE);")?;
        Ok(())
    }

    /// Opens an ephemeral in-memory SQLite database (with in-memory blob storage for tests).
    pub fn open_in_memory() -> CoreResult<Self> {
        let conn = Connection::open_in_memory()?;
        Self::init(conn, None)
    }

    fn init(mut conn: Connection, resources_dir: Option<PathBuf>) -> CoreResult<Self> {
        conn.pragma_update(None, "journal_mode", "WAL")?;
        conn.pragma_update(None, "synchronous", "NORMAL")?;
        conn.pragma_update(None, "busy_timeout", 5000)?;
        // Register deterministic inline-Markdown stripper for zero-copy FTS5 & LIKE search
        conn.create_scalar_function(
            "jot_plain",
            1,
            rusqlite::functions::FunctionFlags::SQLITE_UTF8
                | rusqlite::functions::FunctionFlags::SQLITE_DETERMINISTIC,
            |ctx| {
                let raw: Option<String> = ctx.get(0)?;
                Ok(raw.map(|s| strip_inline_markdown(&s)))
            },
        )?;
        conn.execute_batch(SCHEMA_SQL)?;
        // Idempotent migration for existing databases created before `folders.sort_order`
        let _ = conn.execute(
            "ALTER TABLE folders ADD COLUMN sort_order REAL NOT NULL DEFAULT 0.0",
            [],
        );
        // Idempotent migration for synced pinned state (`notes.is_pinned`)
        let _ = conn.execute(
            "ALTER TABLE notes ADD COLUMN is_pinned INTEGER NOT NULL DEFAULT 0",
            [],
        );
        // One-time migration of legacy local `settings.pinned_note_ids` into `notes.is_pinned`
        let pin_migrated: Option<String> = conn
            .query_row(
                "SELECT value FROM kv WHERE key = 'migrated_pinned_to_notes'",
                [],
                |r| r.get(0),
            )
            .optional()?;
        if pin_migrated.is_none() {
            let legacy_settings: Option<String> = conn
                .query_row("SELECT value FROM kv WHERE key = 'app_settings'", [], |r| {
                    r.get(0)
                })
                .optional()?;
            if let Some(raw) = legacy_settings {
                if let Ok(s) = serde_json::from_str::<AppSettings>(&raw) {
                    if !s.pinned_note_ids.is_empty() {
                        let tx = conn.transaction()?;
                        for raw_id in &s.pinned_note_ids {
                            if let Ok(nid) = JotId::from_str(raw_id) {
                                let changed = tx.execute(
                                    "UPDATE notes SET is_pinned = 1 WHERE id = ?1 AND is_pinned = 0",
                                    [nid.to_hex()],
                                )?;
                                if changed > 0 {
                                    mark_dirty_tx(&tx, nid, ItemType::Note, false)?;
                                }
                            }
                        }
                        tx.execute(
                            "INSERT OR REPLACE INTO kv(key, value) VALUES ('migrated_pinned_to_notes', '1')",
                            [],
                        )?;
                        tx.commit()?;
                    } else {
                        let _ = conn.execute(
                            "INSERT OR REPLACE INTO kv(key, value) VALUES ('migrated_pinned_to_notes', '1')",
                            [],
                        );
                    }
                }
            } else {
                let _ = conn.execute(
                    "INSERT OR REPLACE INTO kv(key, value) VALUES ('migrated_pinned_to_notes', '1')",
                    [],
                );
            }
        }
        // Idempotent one-time migration from legacy raw-body FTS5 (`content='notes'`)
        // to zero-duplicate contentless FTS5 indexing `jot_plain()` stripped text.
        let fts_sql: Option<String> = conn
            .query_row(
                "SELECT sql FROM sqlite_master WHERE type = 'table' AND name = 'notes_fts'",
                [],
                |r| r.get(0),
            )
            .optional()?;
        if !fts_sql
            .as_deref()
            .is_some_and(|s| s.contains("contentless_delete=1"))
        {
            conn.execute_batch(
                "BEGIN IMMEDIATE;
                 DROP TRIGGER IF EXISTS notes_ai;
                 DROP TRIGGER IF EXISTS notes_ad;
                 DROP TRIGGER IF EXISTS notes_au;
                 DROP TABLE IF EXISTS notes_fts;
                 CREATE VIRTUAL TABLE notes_fts USING fts5(
                     title,
                     body,
                     content='',
                     contentless_delete=1,
                     tokenize='trigram'
                 );
                 CREATE TRIGGER notes_ai AFTER INSERT ON notes BEGIN
                     INSERT INTO notes_fts(rowid, title, body) VALUES (new.rowid, jot_plain(new.title), jot_plain(new.body));
                 END;
                 CREATE TRIGGER notes_ad AFTER DELETE ON notes BEGIN
                     DELETE FROM notes_fts WHERE rowid = old.rowid;
                 END;
                 CREATE TRIGGER notes_au AFTER UPDATE OF title, body ON notes BEGIN
                     DELETE FROM notes_fts WHERE rowid = old.rowid;
                     INSERT INTO notes_fts(rowid, title, body) VALUES (new.rowid, jot_plain(new.title), jot_plain(new.body));
                 END;
                 INSERT INTO notes_fts(rowid, title, body)
                     SELECT rowid, jot_plain(title), jot_plain(body) FROM notes;
                 COMMIT;",
            )?;
        }
        Ok(Self {
            conn: Mutex::new(conn),
            resources_dir,
            mem_blobs: Mutex::new(HashMap::new()),
            keyring: Mutex::new(KeyRing::new()),
        })
    }

    pub(super) fn lock(&self) -> CoreResult<std::sync::MutexGuard<'_, Connection>> {
        self.conn
            .lock()
            .map_err(|_| CoreError::Internal("database mutex poisoned".to_string()))
    }

    // ------------------------------------------------------------------------
    // Folders
    // ------------------------------------------------------------------------

    pub fn create_folder(
        &self,
        title: impl Into<String>,
        parent_id: Option<JotId>,
    ) -> CoreResult<Folder> {
        let folder = Folder::new(title, parent_id);
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        upsert_folder_tx(&tx, &folder)?;
        mark_dirty_tx(&tx, folder.id, ItemType::Folder, false)?;
        tx.commit()?;
        Ok(folder)
    }

    pub fn update_folder(
        &self,
        id: JotId,
        title: Option<String>,
        parent_id: Option<Option<JotId>>,
    ) -> CoreResult<Folder> {
        self.update_folder_ex(id, title, parent_id, None, None)
    }

    pub fn update_folder_ex(
        &self,
        id: JotId,
        title: Option<String>,
        parent_id: Option<Option<JotId>>,
        icon: Option<Option<String>>,
        order: Option<f64>,
    ) -> CoreResult<Folder> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let mut folder =
            get_folder_tx(&tx, id)?.ok_or_else(|| CoreError::NotFound(format!("folder {id}")))?;
        let mut content_changed = false;
        if let Some(new_title) = title {
            folder.title = new_title;
            content_changed = true;
        }
        if let Some(new_parent) = parent_id {
            if let Some(pid) = new_parent {
                if pid == id {
                    return Err(CoreError::InvalidInput(
                        "不能将笔记本移动到其自身下".to_string(),
                    ));
                }
                // Guard against cycles: walk ancestor chain of `pid`.
                let mut cur = Some(pid);
                let mut depth = 0usize;
                while let Some(ancestor_id) = cur {
                    if ancestor_id == id {
                        return Err(CoreError::InvalidInput(
                            "不能将笔记本移动到其子笔记本下".to_string(),
                        ));
                    }
                    depth += 1;
                    if depth > 128 {
                        break;
                    }
                    cur = get_folder_tx(&tx, ancestor_id)?.and_then(|f| f.parent_id);
                }
            }
            folder.parent_id = new_parent;
            content_changed = true;
        }
        if let Some(new_icon) = icon {
            folder.icon = new_icon.filter(|s| !s.trim().is_empty());
            content_changed = true;
        }
        if let Some(new_order) = order {
            folder.order = new_order;
        }
        let now = now_ms();
        folder.updated_time = now;
        if content_changed {
            folder.user_updated_time = now;
        }
        upsert_folder_tx(&tx, &folder)?;
        mark_dirty_tx(&tx, folder.id, ItemType::Folder, false)?;
        tx.commit()?;
        Ok(folder)
    }

    /// Persists a custom display order for a list of folders in a single transaction.
    pub fn reorder_folders(&self, ordered_ids: &[JotId]) -> CoreResult<()> {
        if ordered_ids.is_empty() {
            return Ok(());
        }
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let now = now_ms();
        for (idx, &fid) in ordered_ids.iter().enumerate() {
            let new_order = ((idx + 1) * 1000) as f64;
            let changed = tx.execute(
                "UPDATE folders SET sort_order = ?1, updated_time = ?2
                 WHERE id = ?3 AND (sort_order IS NULL OR ABS(sort_order - ?1) > 0.0001)",
                params![new_order, now, fid.to_hex()],
            )?;
            if changed > 0 {
                mark_dirty_tx(&tx, fid, ItemType::Folder, false)?;
            }
        }
        tx.commit()?;
        Ok(())
    }

    /// Persists a custom display order for a list of notes in a single transaction
    /// without mutating `user_updated_time`.
    pub fn reorder_notes(&self, ordered_ids: &[JotId]) -> CoreResult<()> {
        if ordered_ids.is_empty() {
            return Ok(());
        }
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let now = now_ms();
        for (idx, &nid) in ordered_ids.iter().enumerate() {
            let new_order = ((idx + 1) * 1000) as f64;
            let changed = tx.execute(
                "UPDATE notes SET sort_order = ?1, updated_time = ?2
                 WHERE id = ?3 AND (sort_order IS NULL OR ABS(sort_order - ?1) > 0.0001)",
                params![new_order, now, nid.to_hex()],
            )?;
            if changed > 0 {
                mark_dirty_tx(&tx, nid, ItemType::Note, false)?;
            }
        }
        tx.commit()?;
        Ok(())
    }

    pub fn get_folder(&self, id: JotId) -> CoreResult<Option<Folder>> {
        let conn = self.lock()?;
        get_folder_tx(&conn, id)
    }

    pub fn list_folders(&self) -> CoreResult<Vec<FolderSummary>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT f.id, f.parent_id, f.title, f.updated_time, COUNT(n.id) AS note_count,
                    COALESCE(MAX(n.user_updated_time), f.updated_time) AS last_note_updated_time,
                    f.icon, COALESCE(f.sort_order, 0.0) AS sort_order
             FROM folders f
             LEFT JOIN notes n ON n.parent_id = f.id AND n.deleted_time IS NULL
             WHERE f.deleted_time IS NULL
             GROUP BY f.id
             ORDER BY f.title COLLATE NOCASE ASC",
        )?;
        let rows = stmt.query_map([], |row| {
            let id_str: String = row.get(0)?;
            let parent_str: Option<String> = row.get(1)?;
            let title: String = row.get(2)?;
            let updated_time: i64 = row.get(3)?;
            let note_count: i64 = row.get(4)?;
            let last_note_updated_time: i64 = row.get(5)?;
            let icon: Option<String> = row.get(6)?;
            let order: f64 = row.get(7)?;
            Ok((
                id_str,
                parent_str,
                title,
                updated_time,
                note_count,
                last_note_updated_time,
                icon,
                order,
            ))
        })?;

        let mut out = Vec::new();
        for r in rows {
            let (
                id_str,
                parent_str,
                title,
                updated_time,
                note_count,
                last_note_updated_time,
                icon,
                order,
            ) = r?;
            out.push(FolderSummary {
                id: parse_id(&id_str)?,
                parent_id: parse_opt_id(parent_str)?,
                title,
                note_count: note_count.max(0) as usize,
                updated_time,
                last_note_updated_time,
                icon,
                order,
            });
        }
        Ok(out)
    }

    /// Deletes a folder along with any nested sub-folders and notes inside them,
    /// recording local deletions in `sync_state` for previously synced items.
    pub fn delete_folder(&self, id: JotId) -> CoreResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        // Gather the folder and all descendant folders via BFS.
        let mut folder_ids = vec![id];
        let mut idx = 0;
        while idx < folder_ids.len() {
            let cur = folder_ids[idx].to_hex();
            idx += 1;
            let mut stmt = tx.prepare("SELECT id FROM folders WHERE parent_id = ?1")?;
            let child_ids: Vec<String> = stmt
                .query_map([cur], |row| row.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            for cid in child_ids {
                folder_ids.push(parse_id(&cid)?);
            }
        }

        // Delete notes inside all collected folders.
        for fid in &folder_ids {
            let mut stmt = tx.prepare("SELECT id FROM notes WHERE parent_id = ?1")?;
            let note_ids: Vec<String> = stmt
                .query_map([fid.to_hex()], |row| row.get(0))?
                .collect::<Result<Vec<_>, _>>()?;
            for nid_str in note_ids {
                let nid = parse_id(&nid_str)?;
                tx.execute("DELETE FROM notes WHERE id = ?1", [nid_str])?;
                mark_deleted_tx(&tx, nid, ItemType::Note)?;
            }
        }

        // Delete the folders themselves.
        for fid in folder_ids {
            tx.execute("DELETE FROM folders WHERE id = ?1", [fid.to_hex()])?;
            mark_deleted_tx(&tx, fid, ItemType::Folder)?;
        }

        tx.commit()?;
        Ok(())
    }

    /// Ensures the dedicated "冲突" (Conflicts) folder exists and returns it.
    pub fn ensure_conflicts_folder(&self) -> CoreResult<Folder> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        if let Some(saved_id_str) = get_kv_tx(&tx, KV_CONFLICTS_FOLDER_ID)? {
            if let Ok(saved_id) = JotId::from_str(&saved_id_str) {
                if let Some(folder) = get_folder_tx(&tx, saved_id)? {
                    tx.commit()?;
                    return Ok(folder);
                }
            }
        }

        // Reuse an existing top-level folder named "冲突" if one was synced from another device.
        let existing_id: Option<String> = tx
            .query_row(
                "SELECT id FROM folders WHERE parent_id IS NULL AND title = ?1 AND deleted_time IS NULL LIMIT 1",
                [CONFLICTS_FOLDER_TITLE],
                |row| row.get(0),
            )
            .optional()?;
        if let Some(id_str) = existing_id {
            let id = parse_id(&id_str)?;
            set_kv_tx(&tx, KV_CONFLICTS_FOLDER_ID, &id.to_hex())?;
            let folder = get_folder_tx(&tx, id)?
                .ok_or_else(|| CoreError::NotFound(format!("folder {id}")))?;
            tx.commit()?;
            return Ok(folder);
        }

        let folder = Folder::new(CONFLICTS_FOLDER_TITLE, None);
        upsert_folder_tx(&tx, &folder)?;
        mark_dirty_tx(&tx, folder.id, ItemType::Folder, false)?;
        set_kv_tx(&tx, KV_CONFLICTS_FOLDER_ID, &folder.id.to_hex())?;
        tx.commit()?;
        Ok(folder)
    }

    // ------------------------------------------------------------------------
    // Notes
    // ------------------------------------------------------------------------

    pub fn create_note(
        &self,
        parent_id: Option<JotId>,
        title: impl Into<String>,
        body: impl Into<String>,
    ) -> CoreResult<Note> {
        let note = Note::new(parent_id, title, body);
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        upsert_note_tx(&tx, &note)?;
        mark_dirty_tx(&tx, note.id, ItemType::Note, false)?;
        tx.commit()?;
        Ok(note)
    }

    /// Creates a note imported from Web Clipper with optional `source_url`, todo flag, and tags.
    pub fn create_clipped_note(
        &self,
        parent_id: Option<JotId>,
        title: impl Into<String>,
        body: impl Into<String>,
        source_url: Option<String>,
        is_todo: bool,
        tags: &[String],
    ) -> CoreResult<Note> {
        let mut note = Note::new(parent_id, title, body);
        note.source_url = source_url.filter(|s| !s.trim().is_empty());
        note.is_todo = is_todo;

        {
            let mut conn = self.lock()?;
            let tx = conn.transaction()?;
            upsert_note_tx(&tx, &note)?;
            mark_dirty_tx(&tx, note.id, ItemType::Note, false)?;
            tx.commit()?;
        }

        for raw_tag in tags {
            let trimmed = raw_tag.trim();
            if !trimmed.is_empty() {
                let _ = self.add_tag_to_note(note.id, trimmed)?;
            }
        }

        Ok(note)
    }

    pub fn get_note(&self, id: JotId) -> CoreResult<Option<Note>> {
        let conn = self.lock()?;
        get_note_tx(&conn, id)
    }

    pub fn update_note(&self, id: JotId, patch: NoteUpdate) -> CoreResult<Note> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let old_note =
            get_note_tx(&tx, id)?.ok_or_else(|| CoreError::NotFound(format!("note {id}")))?;
        let mut note = old_note.clone();

        let content_edited = patch.title.is_some()
            || patch.body.is_some()
            || patch.is_todo.is_some()
            || patch.todo_due.is_some()
            || patch.todo_completed.is_some()
            || patch.source_url.is_some();

        if let Some(parent_id) = patch.parent_id {
            note.parent_id = parent_id;
        }
        if let Some(title) = patch.title {
            note.title = title;
        }
        if let Some(body) = patch.body {
            note.body = body;
        }
        if let Some(is_todo) = patch.is_todo {
            note.is_todo = is_todo;
        }
        if let Some(todo_due) = patch.todo_due {
            note.todo_due = todo_due;
        }
        if let Some(todo_completed) = patch.todo_completed {
            note.todo_completed = todo_completed;
        }
        if let Some(order) = patch.order {
            note.order = order;
        }
        if let Some(src) = patch.source_url {
            note.source_url = src.map(|s| s.trim().to_string()).filter(|s| !s.is_empty());
        }
        if let Some(uct) = patch.user_created_time {
            note.user_created_time = uct;
            note.created_time = uct;
        }

        let now = now_ms();
        p3::maybe_record_note_revision_tx(&tx, &old_note, &note.title, &note.body, now)?;

        note.updated_time = now;
        if let Some(uut) = patch.user_updated_time {
            note.user_updated_time = uut;
        } else if content_edited {
            note.user_updated_time = now;
        }

        upsert_note_tx(&tx, &note)?;
        mark_dirty_tx(&tx, note.id, ItemType::Note, false)?;
        tx.commit()?;
        Ok(note)
    }

    pub fn delete_note(&self, id: JotId) -> CoreResult<()> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        tx.execute("DELETE FROM notes WHERE id = ?1", [id.to_hex()])?;
        mark_deleted_tx(&tx, id, ItemType::Note)?;
        tx.commit()?;
        Ok(())
    }

    /// Lists lightweight note summaries without loading full bodies into memory.
    pub fn list_notes(
        &self,
        folder_id: Option<JotId>,
        sort: NoteSort,
        offset: usize,
        limit: usize,
    ) -> CoreResult<Vec<NoteSummary>> {
        let conn = self.lock()?;
        let order_clause = note_sort_clause(sort);

        let limit_i64 = limit.min(50_000) as i64;
        let offset_i64 = offset as i64;

        let mut out = Vec::new();
        if let Some(fid) = folder_id {
            let sql = format!(
                "SELECT id, parent_id, title, substr(body, 1, 300), updated_time, user_updated_time,
                        is_todo, todo_due, todo_completed, is_conflict, sort_order, is_pinned
                 FROM notes
                 WHERE parent_id = ?1 AND deleted_time IS NULL
                 ORDER BY {order_clause}
                 LIMIT ?2 OFFSET ?3"
            );
            let mut stmt = conn.prepare(&sql)?;
            let rows = stmt.query_map(params![fid.to_hex(), limit_i64, offset_i64], map_summary)?;
            for row in rows {
                out.push(row??);
            }
        } else {
            let sql = format!(
                "SELECT id, parent_id, title, substr(body, 1, 300), updated_time, user_updated_time,
                        is_todo, todo_due, todo_completed, is_conflict, sort_order, is_pinned
                 FROM notes
                 WHERE deleted_time IS NULL
                 ORDER BY {order_clause}
                 LIMIT ?1 OFFSET ?2"
            );
            let mut stmt = conn.prepare(&sql)?;
            let rows = stmt.query_map(params![limit_i64, offset_i64], map_summary)?;
            for row in rows {
                out.push(row??);
            }
        }

        Ok(out)
    }

    /// Toggles `notes.is_pinned` and marks the note dirty so pinned state syncs across devices.
    pub fn toggle_pin_note(&self, note_id: JotId) -> CoreResult<bool> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let mut note = get_note_tx(&tx, note_id)?
            .ok_or_else(|| CoreError::NotFound(format!("note {note_id}")))?;
        note.is_pinned = !note.is_pinned;
        note.updated_time = now_ms();
        upsert_note_tx(&tx, &note)?;
        mark_dirty_tx(&tx, note.id, ItemType::Note, false)?;
        tx.commit()?;
        Ok(note.is_pinned)
    }

    /// Returns all non-deleted pinned note IDs (hex strings) synced via `notes.is_pinned`.
    pub fn list_pinned_note_ids(&self) -> CoreResult<Vec<String>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT id FROM notes WHERE is_pinned = 1 AND deleted_time IS NULL ORDER BY updated_time DESC",
        )?;
        let rows = stmt.query_map([], |r| r.get::<_, String>(0))?;
        let mut out = Vec::new();
        for r in rows {
            out.push(r?);
        }
        Ok(out)
    }

    /// Full-text search supporting Joplin filter operators (`notebook:`, `tag:`, `title:`, `body:`,
    /// `type:todo`, `iscompleted:`, `has:file/image/pdf`, `-exclude`, `"phrases"`, `any:1`,
    /// `created:`, `updated:`) plus fast FTS5 trigram / CJK fallback for plain queries.
    pub fn search(&self, query: &str, limit: usize) -> CoreResult<Vec<SearchHit>> {
        let trimmed = query.trim();
        if trimmed.is_empty() {
            return Ok(Vec::new());
        }

        let parsed = search_query::parse_search_query(trimmed);
        let conn = self.lock()?;
        if !parsed.is_simple_plain {
            return search_query::run_advanced_search(&conn, &parsed, limit);
        }

        let tokens: Vec<&str> = trimmed.split_whitespace().collect();
        let plain_tokens: Vec<String> = tokens.iter().map(|t| strip_inline_markdown(t)).collect();
        let can_use_fts =
            !plain_tokens.is_empty() && plain_tokens.iter().all(|t| t.chars().count() >= 3);
        let limit_i64 = limit.clamp(1, 200) as i64;
        let highlight_terms = parsed.highlight_terms;

        if can_use_fts {
            let fts_expr = plain_tokens
                .iter()
                .map(|t| format!("\"{}\"", t.replace('"', "\"\"")))
                .collect::<Vec<_>>()
                .join(" AND ");

            let mut stmt = conn.prepare(
                "SELECT n.id, n.parent_id, n.title, n.body,
                        n.user_updated_time,
                        bm25(notes_fts, 5.0, 1.0) AS rank,
                        n.is_todo, n.todo_due, n.todo_completed, n.is_conflict
                 FROM notes_fts
                 JOIN notes n ON n.rowid = notes_fts.rowid
                 WHERE notes_fts MATCH ?1 AND n.deleted_time IS NULL
                 ORDER BY rank ASC, n.user_updated_time DESC
                 LIMIT ?2",
            )?;

            let rows = stmt.query_map(params![fts_expr, limit_i64], |row| {
                Ok((
                    row.get::<_, String>(0)?,
                    row.get::<_, Option<String>>(1)?,
                    row.get::<_, String>(2)?,
                    row.get::<_, String>(3)?,
                    row.get::<_, i64>(4)?,
                    row.get::<_, f64>(5)?,
                    row.get::<_, i64>(6)? != 0,
                    row.get::<_, Option<i64>>(7)?,
                    row.get::<_, Option<i64>>(8)?,
                    row.get::<_, i64>(9)? != 0,
                ))
            })?;

            let primary_token = tokens[0];
            let mut hits = Vec::new();
            for r in rows {
                let (
                    id_str,
                    parent_str,
                    title,
                    body,
                    updated_time,
                    rank,
                    is_todo,
                    todo_due,
                    todo_completed,
                    is_conflict,
                ) = r?;
                let snippet = build_fallback_snippet(&body, primary_token);
                hits.push(SearchHit {
                    note_id: parse_id(&id_str)?,
                    parent_id: parse_opt_id(parent_str)?,
                    title,
                    snippet,
                    updated_time,
                    rank,
                    highlight_terms: highlight_terms.clone(),
                    is_todo,
                    todo_due,
                    todo_completed,
                    is_conflict,
                });
            }
            Ok(hits)
        } else {
            // Short query fallback (handles 1–2 CJK chars & raw/inline-formatted matches).
            let mut conditions = Vec::new();
            let mut sql_params: Vec<rusqlite::types::Value> = Vec::new();
            for (token, plain_tok) in tokens.iter().zip(plain_tokens.iter()) {
                let raw_pat = format!("%{}%", escape_like(token));
                let raw_idx = sql_params.len() + 1;
                sql_params.push(rusqlite::types::Value::Text(raw_pat));
                if !plain_tok.is_empty() {
                    let plain_pat = format!("%{}%", escape_like(plain_tok));
                    let plain_idx = sql_params.len() + 1;
                    sql_params.push(rusqlite::types::Value::Text(plain_pat));
                    conditions.push(format!(
                        "(lower(title) LIKE lower(?{raw_idx}) ESCAPE '\\' OR lower(body) LIKE lower(?{raw_idx}) ESCAPE '\\' \
                         OR lower(jot_plain(title)) LIKE lower(?{plain_idx}) ESCAPE '\\' OR lower(jot_plain(body)) LIKE lower(?{plain_idx}) ESCAPE '\\')"
                    ));
                } else {
                    conditions.push(format!(
                        "(lower(title) LIKE lower(?{raw_idx}) ESCAPE '\\' OR lower(body) LIKE lower(?{raw_idx}) ESCAPE '\\')"
                    ));
                }
            }
            let limit_idx = sql_params.len() + 1;
            sql_params.push(rusqlite::types::Value::Integer(limit_i64));

            let sql = format!(
                "SELECT id, parent_id, title, body, user_updated_time,
                        is_todo, todo_due, todo_completed, is_conflict
                 FROM notes
                 WHERE deleted_time IS NULL AND {}
                 ORDER BY user_updated_time DESC
                 LIMIT ?{limit_idx}",
                conditions.join(" AND ")
            );

            let mut stmt = conn.prepare(&sql)?;
            let rows = stmt.query_map(rusqlite::params_from_iter(sql_params.iter()), |row| {
                Ok((
                    row.get::<_, String>(0)?,
                    row.get::<_, Option<String>>(1)?,
                    row.get::<_, String>(2)?,
                    row.get::<_, String>(3)?,
                    row.get::<_, i64>(4)?,
                    row.get::<_, i64>(5)? != 0,
                    row.get::<_, Option<i64>>(6)?,
                    row.get::<_, Option<i64>>(7)?,
                    row.get::<_, i64>(8)? != 0,
                ))
            })?;

            let primary_token = tokens[0];
            let mut hits = Vec::new();
            for r in rows {
                let (
                    id_str,
                    parent_str,
                    title,
                    body,
                    updated_time,
                    is_todo,
                    todo_due,
                    todo_completed,
                    is_conflict,
                ) = r?;
                let snippet = build_fallback_snippet(&body, primary_token);
                let title_match = title.to_lowercase().contains(&primary_token.to_lowercase());
                hits.push(SearchHit {
                    note_id: parse_id(&id_str)?,
                    parent_id: parse_opt_id(parent_str)?,
                    title,
                    snippet,
                    updated_time,
                    rank: if title_match { -10.0 } else { -1.0 },
                    highlight_terms: highlight_terms.clone(),
                    is_todo,
                    todo_due,
                    todo_completed,
                    is_conflict,
                });
            }
            hits.sort_by(|a, b| {
                a.rank
                    .partial_cmp(&b.rank)
                    .unwrap_or(std::cmp::Ordering::Equal)
                    .then_with(|| b.updated_time.cmp(&a.updated_time))
            });
            Ok(hits)
        }
    }

    // ------------------------------------------------------------------------
    // Sync State & Transactions
    // ------------------------------------------------------------------------

    pub fn get_sync_cursor(&self) -> CoreResult<i64> {
        let conn = self.lock()?;
        let val = get_kv_tx(&conn, KV_SYNC_CURSOR)?;
        Ok(val.and_then(|s| s.parse::<i64>().ok()).unwrap_or(0))
    }

    pub fn set_sync_cursor(&self, cursor: i64) -> CoreResult<()> {
        let conn = self.lock()?;
        set_kv_tx(&conn, KV_SYNC_CURSOR, &cursor.to_string())
    }

    /// Returns all dirty items ordered so folders are pushed before notes.
    pub fn list_dirty_items(&self) -> CoreResult<Vec<DirtyItem>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare(
            "SELECT item_id, item_type, rev, deleted_locally
             FROM sync_state
             WHERE dirty = 1
             ORDER BY CASE item_type WHEN 2 THEN 0 WHEN 5 THEN 1 WHEN 4 THEN 2 WHEN 1 THEN 3 ELSE 4 END ASC",
        )?;

        let rows: Vec<(String, u8, i64, bool)> = stmt
            .query_map([], |row| {
                Ok((
                    row.get::<_, String>(0)?,
                    row.get::<_, u8>(1)?,
                    row.get::<_, i64>(2)?,
                    row.get::<_, i64>(3)? != 0,
                ))
            })?
            .collect::<Result<Vec<_>, _>>()?;

        let mut out = Vec::with_capacity(rows.len());
        for (id_str, raw_type, rev, deleted_locally) in rows {
            let item_id = parse_id(&id_str)?;
            let item_type = ItemType::try_from(raw_type)?;
            let envelope = if deleted_locally {
                None
            } else {
                load_envelope_tx(&conn, item_id, item_type)?
            };
            // If item disappeared locally without deletion flag, skip or treat as deleted.
            if !deleted_locally && envelope.is_none() {
                continue;
            }
            out.push(DirtyItem {
                item_id,
                item_type,
                rev,
                deleted_locally,
                envelope,
            });
        }
        Ok(out)
    }

    /// Updates `sync_state` after a successful push or delete on the server.
    pub fn mark_synced(
        &self,
        item_id: JotId,
        item_type: ItemType,
        new_rev: i64,
        was_delete: bool,
    ) -> CoreResult<()> {
        let conn = self.lock()?;
        if was_delete {
            conn.execute(
                "INSERT INTO sync_state(item_id, item_type, rev, dirty, deleted_locally)
                 VALUES (?1, ?2, ?3, 0, 1)
                 ON CONFLICT(item_id) DO UPDATE SET rev = excluded.rev, dirty = 0, deleted_locally = 1",
                params![item_id.to_hex(), item_type.as_u8(), new_rev],
            )?;
        } else {
            conn.execute(
                "INSERT INTO sync_state(item_id, item_type, rev, dirty, deleted_locally)
                 VALUES (?1, ?2, ?3, 0, 0)
                 ON CONFLICT(item_id) DO UPDATE SET rev = excluded.rev, dirty = 0, deleted_locally = 0",
                params![item_id.to_hex(), item_type.as_u8(), new_rev],
            )?;
        }
        Ok(())
    }

    /// Returns a map of `item_id -> (rev, dirty)` for quick skip checks during delta pull.
    pub fn get_clean_revs(&self, ids: &[JotId]) -> CoreResult<HashMap<JotId, i64>> {
        if ids.is_empty() {
            return Ok(HashMap::new());
        }
        let conn = self.lock()?;
        let mut map = HashMap::new();
        let mut stmt = conn.prepare("SELECT rev, dirty FROM sync_state WHERE item_id = ?1")?;
        for &id in ids {
            if let Some((rev, dirty)) = stmt
                .query_row([id.to_hex()], |row| {
                    Ok((row.get::<_, i64>(0)?, row.get::<_, i64>(1)?))
                })
                .optional()?
            {
                if dirty == 0 {
                    map.insert(id, rev);
                }
            }
        }
        Ok(map)
    }

    /// Copies the current local version of a conflicted note into the "冲突" folder,
    /// then marks the original item clean so the server's authoritative version replaces it.
    pub fn handle_note_conflict(&self, original_id: JotId) -> CoreResult<Option<Note>> {
        let conflicts_folder = self.ensure_conflicts_folder()?;
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;

        let created_copy = if let Some(local_note) = get_note_tx(&tx, original_id)? {
            let now = now_ms();
            let mut copy = local_note;
            copy.id = JotId::new();
            copy.parent_id = Some(conflicts_folder.id);
            copy.title = if copy.title.is_empty() {
                "无标题笔记 (冲突副本)".to_string()
            } else {
                format!("{} (冲突副本)", copy.title)
            };
            copy.is_conflict = true;
            copy.conflict_original_id = Some(original_id);
            copy.created_time = now;
            copy.updated_time = now;
            copy.user_updated_time = now;

            upsert_note_tx(&tx, &copy)?;
            mark_dirty_tx(&tx, copy.id, ItemType::Note, false)?;
            Some(copy)
        } else {
            None
        };

        // Mark original clean so incoming remote version overwrites it cleanly.
        tx.execute(
            "UPDATE sync_state SET dirty = 0, deleted_locally = 0 WHERE item_id = ?1",
            [original_id.to_hex()],
        )?;

        tx.commit()?;
        Ok(created_copy)
    }

    /// Clears the dirty flag on a conflicted non-note item (e.g., folder) so the remote wins.
    pub fn clear_dirty(&self, item_id: JotId) -> CoreResult<()> {
        let conn = self.lock()?;
        conn.execute(
            "UPDATE sync_state SET dirty = 0, deleted_locally = 0 WHERE item_id = ?1",
            [item_id.to_hex()],
        )?;
        Ok(())
    }

    /// Applies a batch of remote changes and updates the sync cursor inside one transaction.
    pub fn apply_remote_changes(
        &self,
        changes: &[RemoteChange],
        new_cursor: Option<i64>,
    ) -> CoreResult<(usize, usize)> {
        let mut conn = self.lock()?;
        let tx = conn.transaction()?;
        let mut applied = 0usize;
        let mut deleted = 0usize;

        let mut deleted_resources = Vec::new();
        for change in changes {
            match change {
                RemoteChange::Upsert {
                    id,
                    item_type,
                    rev,
                    envelope,
                } => {
                    apply_envelope_tx(&tx, envelope)?;
                    tx.execute(
                        "INSERT INTO sync_state(item_id, item_type, rev, dirty, deleted_locally)
                         VALUES (?1, ?2, ?3, 0, 0)
                         ON CONFLICT(item_id) DO UPDATE SET item_type = excluded.item_type, rev = excluded.rev, dirty = 0, deleted_locally = 0",
                        params![id.to_hex(), item_type.as_u8(), rev],
                    )?;
                    applied += 1;
                }
                RemoteChange::Delete { id, item_type, rev } => {
                    delete_entity_tx(&tx, *id, *item_type)?;
                    tx.execute(
                        "INSERT INTO sync_state(item_id, item_type, rev, dirty, deleted_locally)
                         VALUES (?1, ?2, ?3, 0, 1)
                         ON CONFLICT(item_id) DO UPDATE SET rev = excluded.rev, dirty = 0, deleted_locally = 1",
                        params![id.to_hex(), item_type.as_u8(), rev],
                    )?;
                    if *item_type == ItemType::Resource {
                        deleted_resources.push(*id);
                    }
                    deleted += 1;
                }
            }
        }

        if let Some(cursor) = new_cursor {
            set_kv_tx(&tx, KV_SYNC_CURSOR, &cursor.to_string())?;
        }

        tx.commit()?;
        drop(conn);
        for rid in deleted_resources {
            self.remove_local_blob(rid);
        }
        Ok((applied, deleted))
    }

    // ------------------------------------------------------------------------
    // Settings & KV
    // ------------------------------------------------------------------------

    pub fn get_kv(&self, key: &str) -> CoreResult<Option<String>> {
        let conn = self.lock()?;
        get_kv_tx(&conn, key)
    }

    pub fn set_kv(&self, key: &str, value: &str) -> CoreResult<()> {
        let conn = self.lock()?;
        set_kv_tx(&conn, key, value)
    }

    pub fn get_settings(&self) -> CoreResult<AppSettings> {
        let conn = self.lock()?;
        match get_kv_tx(&conn, KV_SETTINGS)? {
            Some(raw) => {
                let mut s: AppSettings = serde_json::from_str(&raw)?;
                // Normalize legacy `"system"` theme to `theme_auto_detect = true`.
                if s.theme == "system" {
                    s.theme_auto_detect = true;
                    s.theme = s.preferred_light_theme.clone();
                }
                if s.sync_target.is_empty() {
                    s.sync_target = s.effective_sync_target().to_string();
                }
                Ok(s)
            }
            None => Ok(AppSettings::default()),
        }
    }

    pub fn set_settings(&self, settings: &AppSettings) -> CoreResult<()> {
        let raw = serde_json::to_string(settings)?;
        let conn = self.lock()?;
        set_kv_tx(&conn, KV_SETTINGS, &raw)
    }

    /// Ensures at least one welcome notebook exists on first launch.
    pub fn ensure_default_folder(&self) -> CoreResult<Folder> {
        let existing = self.list_folders()?;
        if let Some(first) = existing.first() {
            if let Some(folder) = self.get_folder(first.id)? {
                return Ok(folder);
            }
        }
        self.create_folder("默认笔记本", None)
    }

    /// Returns IDs of all existing local notes (useful for diagnostics and tests).
    pub fn all_note_ids(&self) -> CoreResult<HashSet<JotId>> {
        let conn = self.lock()?;
        let mut stmt = conn.prepare("SELECT id FROM notes WHERE deleted_time IS NULL")?;
        let rows = stmt.query_map([], |r| r.get::<_, String>(0))?;
        let mut set = HashSet::new();
        for r in rows {
            set.insert(parse_id(&r?)?);
        }
        Ok(set)
    }
}

// ============================================================================
// Internal SQL helpers
// ============================================================================

pub(super) fn note_sort_clause(sort: NoteSort) -> &'static str {
    match sort {
        NoteSort::UpdatedDesc => "user_updated_time DESC, updated_time DESC",
        NoteSort::UpdatedAsc => "user_updated_time ASC, updated_time ASC",
        NoteSort::CreatedDesc => "user_created_time DESC, created_time DESC",
        NoteSort::CreatedAsc => "user_created_time ASC, created_time ASC",
        NoteSort::TitleAsc => "title COLLATE NOCASE ASC",
        NoteSort::TitleDesc => "title COLLATE NOCASE DESC",
        NoteSort::OrderAsc => {
            "CASE WHEN sort_order = 0 THEN 1 ELSE 0 END ASC, sort_order ASC, user_updated_time DESC"
        }
        NoteSort::OrderDesc => {
            "CASE WHEN sort_order = 0 THEN 1 ELSE 0 END ASC, sort_order DESC, user_updated_time DESC"
        }
    }
}

pub(super) fn parse_id(s: &str) -> CoreResult<JotId> {
    JotId::from_str(s).map_err(CoreError::Model)
}

pub(super) fn parse_opt_id(opt: Option<String>) -> CoreResult<Option<JotId>> {
    match opt {
        Some(s) if !s.is_empty() => Ok(Some(parse_id(&s)?)),
        _ => Ok(None),
    }
}

pub(super) fn get_kv_tx(conn: &Connection, key: &str) -> CoreResult<Option<String>> {
    let val = conn
        .query_row("SELECT value FROM kv WHERE key = ?1", [key], |row| {
            row.get::<_, String>(0)
        })
        .optional()?;
    Ok(val)
}

pub(super) fn set_kv_tx(conn: &Connection, key: &str, value: &str) -> CoreResult<()> {
    conn.execute(
        "INSERT INTO kv(key, value) VALUES (?1, ?2)
         ON CONFLICT(key) DO UPDATE SET value = excluded.value",
        params![key, value],
    )?;
    Ok(())
}

pub(super) fn mark_dirty_tx(
    tx: &Transaction<'_>,
    id: JotId,
    item_type: ItemType,
    deleted: bool,
) -> CoreResult<()> {
    tx.execute(
        "INSERT INTO sync_state(item_id, item_type, rev, dirty, deleted_locally)
         VALUES (?1, ?2, 0, 1, ?3)
         ON CONFLICT(item_id) DO UPDATE SET dirty = 1, deleted_locally = excluded.deleted_locally",
        params![id.to_hex(), item_type.as_u8(), i64::from(deleted)],
    )?;
    Ok(())
}

pub(super) fn mark_deleted_tx(
    tx: &Transaction<'_>,
    id: JotId,
    item_type: ItemType,
) -> CoreResult<()> {
    let existing_rev: Option<i64> = tx
        .query_row(
            "SELECT rev FROM sync_state WHERE item_id = ?1",
            [id.to_hex()],
            |row| row.get(0),
        )
        .optional()?;

    match existing_rev {
        Some(rev) if rev > 0 => {
            tx.execute(
                "UPDATE sync_state SET dirty = 1, deleted_locally = 1 WHERE item_id = ?1",
                [id.to_hex()],
            )?;
        }
        _ => {
            // Never pushed to server; just remove local sync tracking.
            tx.execute("DELETE FROM sync_state WHERE item_id = ?1", [id.to_hex()])?;
        }
    }
    let _ = item_type;
    Ok(())
}

pub(super) fn upsert_folder_tx(tx: &Transaction<'_>, f: &Folder) -> CoreResult<()> {
    tx.execute(
        "INSERT INTO folders(
            id, parent_id, title, created_time, updated_time,
            user_created_time, user_updated_time, icon, sort_order, encryption_applied, deleted_time
         ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11)
         ON CONFLICT(id) DO UPDATE SET
            parent_id = excluded.parent_id,
            title = excluded.title,
            created_time = excluded.created_time,
            updated_time = excluded.updated_time,
            user_created_time = excluded.user_created_time,
            user_updated_time = excluded.user_updated_time,
            icon = excluded.icon,
            sort_order = excluded.sort_order,
            encryption_applied = excluded.encryption_applied,
            deleted_time = excluded.deleted_time",
        params![
            f.id.to_hex(),
            f.parent_id.map(|id| id.to_hex()),
            f.title,
            f.created_time,
            f.updated_time,
            f.user_created_time,
            f.user_updated_time,
            f.icon,
            f.order,
            i64::from(f.encryption_applied),
            f.deleted_time,
        ],
    )?;
    Ok(())
}

pub(super) fn get_folder_tx(conn: &Connection, id: JotId) -> CoreResult<Option<Folder>> {
    let row = conn
        .query_row(
            "SELECT id, parent_id, title, created_time, updated_time,
                    user_created_time, user_updated_time, icon, COALESCE(sort_order, 0.0),
                    encryption_applied, deleted_time
             FROM folders WHERE id = ?1",
            [id.to_hex()],
            |r| {
                Ok((
                    r.get::<_, String>(0)?,
                    r.get::<_, Option<String>>(1)?,
                    r.get::<_, String>(2)?,
                    r.get::<_, i64>(3)?,
                    r.get::<_, i64>(4)?,
                    r.get::<_, i64>(5)?,
                    r.get::<_, i64>(6)?,
                    r.get::<_, Option<String>>(7)?,
                    r.get::<_, f64>(8)?,
                    r.get::<_, i64>(9)? != 0,
                    r.get::<_, Option<i64>>(10)?,
                ))
            },
        )
        .optional()?;

    match row {
        Some((
            id_str,
            parent_str,
            title,
            created_time,
            updated_time,
            user_created_time,
            user_updated_time,
            icon,
            order,
            encryption_applied,
            deleted_time,
        )) => Ok(Some(Folder {
            id: parse_id(&id_str)?,
            parent_id: parse_opt_id(parent_str)?,
            title,
            created_time,
            updated_time,
            user_created_time,
            user_updated_time,
            icon,
            order,
            encryption_applied,
            deleted_time,
        })),
        None => Ok(None),
    }
}

pub(super) fn upsert_note_tx(tx: &Transaction<'_>, n: &Note) -> CoreResult<()> {
    tx.execute(
        "INSERT INTO notes(
            id, parent_id, title, body, created_time, updated_time,
            user_created_time, user_updated_time, is_todo, todo_due, todo_completed,
            is_conflict, conflict_original_id, source_url, author,
            latitude, longitude, altitude, markup_language, sort_order,
            is_pinned, encryption_applied, deleted_time
         ) VALUES (
            ?1, ?2, ?3, ?4, ?5, ?6,
            ?7, ?8, ?9, ?10, ?11,
            ?12, ?13, ?14, ?15,
            ?16, ?17, ?18, ?19, ?20,
            ?21, ?22, ?23
         )
         ON CONFLICT(id) DO UPDATE SET
            parent_id = excluded.parent_id,
            title = excluded.title,
            body = excluded.body,
            created_time = excluded.created_time,
            updated_time = excluded.updated_time,
            user_created_time = excluded.user_created_time,
            user_updated_time = excluded.user_updated_time,
            is_todo = excluded.is_todo,
            todo_due = excluded.todo_due,
            todo_completed = excluded.todo_completed,
            is_conflict = excluded.is_conflict,
            conflict_original_id = excluded.conflict_original_id,
            source_url = excluded.source_url,
            author = excluded.author,
            latitude = excluded.latitude,
            longitude = excluded.longitude,
            altitude = excluded.altitude,
            markup_language = excluded.markup_language,
            sort_order = excluded.sort_order,
            is_pinned = excluded.is_pinned,
            encryption_applied = excluded.encryption_applied,
            deleted_time = excluded.deleted_time",
        params![
            n.id.to_hex(),
            n.parent_id.map(|id| id.to_hex()),
            n.title,
            n.body,
            n.created_time,
            n.updated_time,
            n.user_created_time,
            n.user_updated_time,
            i64::from(n.is_todo),
            n.todo_due,
            n.todo_completed,
            i64::from(n.is_conflict),
            n.conflict_original_id.map(|id| id.to_hex()),
            n.source_url,
            n.author,
            n.latitude,
            n.longitude,
            n.altitude,
            i64::from(n.markup_language),
            n.order,
            i64::from(n.is_pinned),
            i64::from(n.encryption_applied),
            n.deleted_time,
        ],
    )?;
    Ok(())
}

pub(super) fn get_note_tx(conn: &Connection, id: JotId) -> CoreResult<Option<Note>> {
    let row = conn
        .query_row(
            "SELECT id, parent_id, title, body, created_time, updated_time,
                    user_created_time, user_updated_time, is_todo, todo_due, todo_completed,
                    is_conflict, conflict_original_id, source_url, author,
                    latitude, longitude, altitude, markup_language, sort_order,
                    is_pinned, encryption_applied, deleted_time
             FROM notes WHERE id = ?1",
            [id.to_hex()],
            |r| {
                Ok(RawNoteRow {
                    id: r.get(0)?,
                    parent_id: r.get(1)?,
                    title: r.get(2)?,
                    body: r.get(3)?,
                    created_time: r.get(4)?,
                    updated_time: r.get(5)?,
                    user_created_time: r.get(6)?,
                    user_updated_time: r.get(7)?,
                    is_todo: r.get::<_, i64>(8)? != 0,
                    todo_due: r.get(9)?,
                    todo_completed: r.get(10)?,
                    is_conflict: r.get::<_, i64>(11)? != 0,
                    conflict_original_id: r.get(12)?,
                    source_url: r.get(13)?,
                    author: r.get(14)?,
                    latitude: r.get(15)?,
                    longitude: r.get(16)?,
                    altitude: r.get(17)?,
                    markup_language: r.get::<_, i64>(18)? as u8,
                    order: r.get(19)?,
                    is_pinned: r.get::<_, i64>(20).unwrap_or(0) != 0,
                    encryption_applied: r.get::<_, i64>(21)? != 0,
                    deleted_time: r.get(22)?,
                })
            },
        )
        .optional()?;

    match row {
        Some(r) => Ok(Some(Note {
            id: parse_id(&r.id)?,
            parent_id: parse_opt_id(r.parent_id)?,
            title: r.title,
            body: r.body,
            created_time: r.created_time,
            updated_time: r.updated_time,
            user_created_time: r.user_created_time,
            user_updated_time: r.user_updated_time,
            is_todo: r.is_todo,
            todo_due: r.todo_due,
            todo_completed: r.todo_completed,
            is_conflict: r.is_conflict,
            conflict_original_id: parse_opt_id(r.conflict_original_id)?,
            source_url: r.source_url,
            author: r.author,
            latitude: r.latitude,
            longitude: r.longitude,
            altitude: r.altitude,
            markup_language: r.markup_language,
            order: r.order,
            is_pinned: r.is_pinned,
            encryption_applied: r.encryption_applied,
            deleted_time: r.deleted_time,
        })),
        None => Ok(None),
    }
}

struct RawNoteRow {
    id: String,
    parent_id: Option<String>,
    title: String,
    body: String,
    created_time: i64,
    updated_time: i64,
    user_created_time: i64,
    user_updated_time: i64,
    is_todo: bool,
    todo_due: Option<i64>,
    todo_completed: Option<i64>,
    is_conflict: bool,
    conflict_original_id: Option<String>,
    source_url: Option<String>,
    author: Option<String>,
    latitude: Option<f64>,
    longitude: Option<f64>,
    altitude: Option<f64>,
    markup_language: u8,
    order: f64,
    is_pinned: bool,
    encryption_applied: bool,
    deleted_time: Option<i64>,
}

fn load_envelope_tx(
    conn: &Connection,
    id: JotId,
    item_type: ItemType,
) -> CoreResult<Option<ItemEnvelope>> {
    match item_type {
        ItemType::Note => Ok(get_note_tx(conn, id)?
            .map(|n| ItemEnvelope::from_note(&n))
            .transpose()?),
        ItemType::Folder => Ok(get_folder_tx(conn, id)?
            .map(|f| ItemEnvelope::from_folder(&f))
            .transpose()?),
        ItemType::Tag => {
            let row = conn
                .query_row(
                    "SELECT id, title, created_time, updated_time, user_created_time, user_updated_time, encryption_applied
                     FROM tags WHERE id = ?1",
                    [id.to_hex()],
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
            match row {
                Some((id_s, title, ct, ut, uct, uut, enc)) => {
                    let tag = Tag {
                        id: parse_id(&id_s)?,
                        title,
                        created_time: ct,
                        updated_time: ut,
                        user_created_time: uct,
                        user_updated_time: uut,
                        encryption_applied: enc,
                    };
                    Ok(Some(ItemEnvelope::from_tag(&tag)?))
                }
                None => Ok(None),
            }
        }
        ItemType::NoteTag => {
            let row = conn
                .query_row(
                    "SELECT id, note_id, tag_id, created_time, updated_time, encryption_applied
                     FROM note_tags WHERE id = ?1",
                    [id.to_hex()],
                    |r| {
                        Ok((
                            r.get::<_, String>(0)?,
                            r.get::<_, String>(1)?,
                            r.get::<_, String>(2)?,
                            r.get::<_, i64>(3)?,
                            r.get::<_, i64>(4)?,
                            r.get::<_, i64>(5)? != 0,
                        ))
                    },
                )
                .optional()?;
            match row {
                Some((id_s, nid, tid, ct, ut, enc)) => {
                    let nt = NoteTag {
                        id: parse_id(&id_s)?,
                        note_id: parse_id(&nid)?,
                        tag_id: parse_id(&tid)?,
                        created_time: ct,
                        updated_time: ut,
                        encryption_applied: enc,
                    };
                    Ok(Some(ItemEnvelope::from_note_tag(&nt)?))
                }
                None => Ok(None),
            }
        }
        ItemType::Resource => {
            let row = conn
                .query_row(
                    "SELECT id, title, mime, filename, file_extension, size, sha256,
                            created_time, updated_time, user_created_time, user_updated_time,
                            encryption_applied, blob_updated_time
                     FROM resources WHERE id = ?1",
                    [id.to_hex()],
                    |r| {
                        Ok((
                            r.get::<_, String>(0)?,
                            r.get::<_, String>(1)?,
                            r.get::<_, String>(2)?,
                            r.get::<_, String>(3)?,
                            r.get::<_, String>(4)?,
                            r.get::<_, i64>(5)?,
                            r.get::<_, Option<String>>(6)?,
                            r.get::<_, i64>(7)?,
                            r.get::<_, i64>(8)?,
                            r.get::<_, i64>(9)?,
                            r.get::<_, i64>(10)?,
                            r.get::<_, i64>(11)? != 0,
                            r.get::<_, Option<i64>>(12)?,
                        ))
                    },
                )
                .optional()?;
            match row {
                Some((id_s, title, mime, filename, ext, size, sha, ct, ut, uct, uut, enc, but)) => {
                    let res = Resource {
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
                    };
                    Ok(Some(ItemEnvelope::from_resource(&res)?))
                }
                None => Ok(None),
            }
        }
        ItemType::MasterKey => Ok(None),
        ItemType::Revision => Ok(p3::get_revision_tx(conn, id)?
            .map(|r| ItemEnvelope::from_revision(&r))
            .transpose()?),
    }
}

fn apply_envelope_tx(tx: &Transaction<'_>, envelope: &ItemEnvelope) -> CoreResult<()> {
    match envelope {
        ItemEnvelope::Plain { item_type, data } => match item_type {
            ItemType::Note => {
                let note: Note = serde_json::from_value(data.clone())?;
                upsert_note_tx(tx, &note)
            }
            ItemType::Folder => {
                let folder: Folder = serde_json::from_value(data.clone())?;
                upsert_folder_tx(tx, &folder)
            }
            ItemType::Tag => {
                let tag: Tag = serde_json::from_value(data.clone())?;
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
            ItemType::NoteTag => {
                let nt: NoteTag = serde_json::from_value(data.clone())?;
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
            ItemType::Resource => {
                let r: Resource = serde_json::from_value(data.clone())?;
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
            ItemType::MasterKey => Ok(()),
            ItemType::Revision => {
                let rev: Revision = serde_json::from_value(data.clone())?;
                p3::upsert_revision_tx(tx, &rev)
            }
        },
        ItemEnvelope::Encrypted { master_key_id, .. } => {
            Err(CoreError::E2eeLocked(master_key_id.to_hex()))
        }
    }
}

fn delete_entity_tx(tx: &Transaction<'_>, id: JotId, item_type: ItemType) -> CoreResult<()> {
    let hex = id.to_hex();
    match item_type {
        ItemType::Note => {
            tx.execute("DELETE FROM notes WHERE id = ?1", [hex])?;
        }
        ItemType::Folder => {
            tx.execute("DELETE FROM folders WHERE id = ?1", [hex])?;
        }
        ItemType::Tag => {
            tx.execute("DELETE FROM tags WHERE id = ?1", [hex])?;
        }
        ItemType::NoteTag => {
            tx.execute("DELETE FROM note_tags WHERE id = ?1", [hex])?;
        }
        ItemType::Resource => {
            tx.execute("DELETE FROM resources WHERE id = ?1", [hex])?;
        }
        ItemType::MasterKey => {}
        ItemType::Revision => {
            tx.execute("DELETE FROM revisions WHERE id = ?1", [hex])?;
        }
    }
    Ok(())
}

pub(super) fn map_summary(row: &Row<'_>) -> rusqlite::Result<CoreResult<NoteSummary>> {
    let id_str: String = row.get(0)?;
    let parent_str: Option<String> = row.get(1)?;
    let title: String = row.get(2)?;
    let raw_excerpt: String = row.get(3)?;
    let updated_time: i64 = row.get(4)?;
    let user_updated_time: i64 = row.get(5)?;
    let is_todo: bool = row.get::<_, i64>(6)? != 0;
    let todo_due: Option<i64> = row.get(7)?;
    let todo_completed: Option<i64> = row.get(8)?;
    let is_conflict: bool = row.get::<_, i64>(9)? != 0;
    let order: f64 = row.get(10).unwrap_or(0.0);
    let is_pinned: bool = row.get::<_, i64>(11).unwrap_or(0) != 0;

    Ok((|| {
        Ok(NoteSummary {
            id: parse_id(&id_str)?,
            parent_id: parse_opt_id(parent_str)?,
            title,
            excerpt: make_excerpt(&raw_excerpt, 120),
            updated_time,
            user_updated_time,
            is_todo,
            todo_due,
            todo_completed,
            is_conflict,
            order,
            is_pinned,
        })
    })())
}

pub(super) fn make_excerpt(raw: &str, max_chars: usize) -> String {
    let cleaned = raw
        .lines()
        .map(|l| {
            l.trim()
                .trim_start_matches(['#', '>', '-', '*', '`'])
                .trim()
        })
        .filter(|l| !l.is_empty())
        .collect::<Vec<_>>()
        .join(" ");

    let mut out = String::new();
    for (idx, ch) in cleaned.chars().enumerate() {
        if idx >= max_chars {
            out.push('…');
            break;
        }
        out.push(ch);
    }
    out
}

fn escape_like(input: &str) -> String {
    input
        .replace('\\', "\\\\")
        .replace('%', "\\%")
        .replace('_', "\\_")
}

/// Strips inline Markdown formatting delimiters (`**`, `__`, `==`, `~~`, `++`, `*`, `` ` ``,
/// emphasis `_`) and inline HTML tags (`<b>`, `<strong>`, `<em>`, `<mark>`, `<u>`, `<span>`,
/// `<a>`, `<br>`, etc.) so queries like `あいうえ` match `**あ**いうえ` without duplicating
/// note text on disk. Preserves ASCII `snake_case` underscores and spaced `*` operators.
pub(super) fn strip_inline_markdown(input: &str) -> String {
    let chars: Vec<char> = input.chars().collect();
    let len = chars.len();
    let mut out = String::with_capacity(input.len());
    let mut i = 0;

    while i < len {
        let ch = chars[i];

        // Inline HTML tags
        if ch == '<' {
            if let Some((end_idx, is_br)) = match_inline_html_tag(&chars, i) {
                if is_br && !out.ends_with(|c: char| c.is_whitespace()) {
                    out.push(' ');
                }
                i = end_idx;
                continue;
            }
        }

        // `&nbsp;` entity -> single space
        if ch == '&' && i + 6 <= len {
            let matches_nbsp = chars[i + 1].eq_ignore_ascii_case(&'n')
                && chars[i + 2].eq_ignore_ascii_case(&'b')
                && chars[i + 3].eq_ignore_ascii_case(&'s')
                && chars[i + 4].eq_ignore_ascii_case(&'p')
                && chars[i + 5] == ';';
            if matches_nbsp {
                out.push(' ');
                i += 6;
                continue;
            }
        }

        // Double/triple inline delimiters: **, __, ==, ~~, ++
        if matches!(ch, '*' | '_' | '=' | '~' | '+') && i + 1 < len && chars[i + 1] == ch {
            while i < len && chars[i] == ch {
                i += 1;
            }
            continue;
        }

        // Single `*`: keep if surrounded by whitespace (e.g. `2 * 3`), strip otherwise
        if ch == '*' {
            let prev_ws = i > 0 && chars[i - 1].is_whitespace();
            let next_ws = i + 1 < len && chars[i + 1].is_whitespace();
            if prev_ws && next_ws {
                out.push('*');
            }
            i += 1;
            continue;
        }

        // Single `_`: preserve ASCII `snake_case`, strip emphasis underscores
        if ch == '_' {
            let prev_alnum = i > 0 && chars[i - 1].is_ascii_alphanumeric();
            let next_alnum = i + 1 < len && chars[i + 1].is_ascii_alphanumeric();
            if prev_alnum && next_alnum {
                out.push('_');
            }
            i += 1;
            continue;
        }

        // Inline code backticks
        if ch == '`' {
            i += 1;
            continue;
        }

        out.push(ch);
        i += 1;
    }

    out
}

fn match_inline_html_tag(chars: &[char], start: usize) -> Option<(usize, bool)> {
    let len = chars.len();
    let max_end = (start + 200).min(len);
    let mut j = start + 1;
    if j >= max_end {
        return None;
    }
    if chars[j] == '/' {
        j += 1;
    }
    let name_start = j;
    while j < max_end && chars[j].is_ascii_alphabetic() {
        j += 1;
    }
    if j == name_start {
        return None;
    }
    // Must be followed by `>`, `/`, or whitespace
    if j >= max_end || !(chars[j] == '>' || chars[j] == '/' || chars[j].is_whitespace()) {
        return None;
    }
    let tag_name: String = chars[name_start..j]
        .iter()
        .map(|c| c.to_ascii_lowercase())
        .collect();
    let is_br = tag_name == "br";
    let is_inline = is_br
        || matches!(
            tag_name.as_str(),
            "b" | "strong"
                | "i"
                | "em"
                | "u"
                | "s"
                | "del"
                | "ins"
                | "mark"
                | "sub"
                | "sup"
                | "code"
                | "span"
                | "font"
                | "a"
                | "small"
                | "big"
                | "kbd"
                | "ruby"
                | "rp"
                | "rt"
        );
    if !is_inline {
        return None;
    }
    while j < max_end {
        if chars[j] == '>' {
            return Some((j + 1, is_br));
        }
        if chars[j] == '<' {
            return None;
        }
        j += 1;
    }
    None
}

fn build_fallback_snippet(body: &str, token: &str) -> String {
    let excerpt_from = |src: &str, tok: &str| -> Option<String> {
        let lower_src = src.to_lowercase();
        let lower_tok = tok.to_lowercase();
        if lower_tok.is_empty() {
            return None;
        }
        let byte_idx = lower_src.find(&lower_tok)?;
        let char_pos = lower_src[..byte_idx].chars().count();
        let chars: Vec<char> = src.chars().collect();
        let start = char_pos.saturating_sub(24).min(chars.len());
        let end = (char_pos + tok.chars().count() + 48).min(chars.len());
        let mut snippet = String::new();
        if start > 0 {
            snippet.push('…');
        }
        for &c in &chars[start..end] {
            snippet.push(if c == '\n' || c == '\r' { ' ' } else { c });
        }
        if end < chars.len() {
            snippet.push('…');
        }
        Some(snippet)
    };

    if let Some(s) = excerpt_from(body, token) {
        return s;
    }
    let plain_body = strip_inline_markdown(body);
    let plain_tok = strip_inline_markdown(token);
    if let Some(s) = excerpt_from(&plain_body, &plain_tok) {
        return s;
    }
    make_excerpt(body, 96)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn crud_folders_and_notes() {
        let store = Store::open_in_memory().unwrap();
        let work = store.create_folder("工作", None).unwrap();
        let sub = store.create_folder("项目", Some(work.id)).unwrap();
        assert_eq!(sub.parent_id, Some(work.id));

        let note = store
            .create_note(Some(work.id), "第一篇笔记", "# 标题\n\n这是正文内容")
            .unwrap();
        let fetched = store.get_note(note.id).unwrap().unwrap();
        assert_eq!(fetched.title, "第一篇笔记");
        assert_eq!(fetched.body, "# 标题\n\n这是正文内容");

        let updated = store
            .update_note(
                note.id,
                NoteUpdate {
                    title: Some("更新后的标题".into()),
                    body: Some("更新后的正文".into()),
                    ..Default::default()
                },
            )
            .unwrap();
        assert_eq!(updated.title, "更新后的标题");

        let summaries = store
            .list_notes(Some(work.id), NoteSort::UpdatedDesc, 0, 50)
            .unwrap();
        assert_eq!(summaries.len(), 1);
        assert_eq!(summaries[0].title, "更新后的标题");
        assert!(summaries[0].excerpt.contains("更新后的正文"));

        let folders = store.list_folders().unwrap();
        let work_summary = folders.iter().find(|f| f.id == work.id).unwrap();
        assert_eq!(work_summary.note_count, 1);

        store.delete_note(note.id).unwrap();
        assert!(store.get_note(note.id).unwrap().is_none());
    }

    #[test]
    fn search_supports_chinese_long_and_short_queries() {
        let store = Store::open_in_memory().unwrap();
        let folder = store.create_folder("默认", None).unwrap();
        store
            .create_note(
                Some(folder.id),
                "Rust 架构设计",
                "使用 SQLite FTS5 实现高效的中文全文搜索与离线同步。",
            )
            .unwrap();
        store
            .create_note(
                Some(folder.id),
                "部署指南",
                "在 Docker 与 Traefik 环境下运行 jot-server。",
            )
            .unwrap();

        // >= 3 chars -> FTS5 trigram
        let hits = store.search("全文搜索", 20).unwrap();
        assert_eq!(hits.len(), 1);
        assert_eq!(hits[0].title, "Rust 架构设计");

        // 2 chars -> short Chinese fallback
        let short_hits = store.search("部署", 20).unwrap();
        assert_eq!(short_hits.len(), 1);
        assert_eq!(short_hits[0].title, "部署指南");

        // 1 char -> short Chinese fallback
        let one_char = store.search("步", 20).unwrap();
        assert_eq!(one_char.len(), 1);
        assert_eq!(one_char[0].title, "Rust 架构设计");

        // English >= 3 chars -> FTS5 trigram
        let eng = store.search("Traefik", 20).unwrap();
        assert_eq!(eng.len(), 1);
        assert_eq!(eng[0].title, "部署指南");
    }

    #[test]
    fn conflict_copy_creates_conflicts_folder_and_preserves_local_body() {
        let store = Store::open_in_memory().unwrap();
        let folder = store.create_folder("日常", None).unwrap();
        let note = store
            .create_note(Some(folder.id), "周报", "本地版本内容")
            .unwrap();

        let copy = store.handle_note_conflict(note.id).unwrap().unwrap();
        assert!(copy.is_conflict);
        assert_eq!(copy.conflict_original_id, Some(note.id));
        assert_eq!(copy.body, "本地版本内容");
        assert!(copy.title.contains("冲突副本"));

        let conflicts_folder = store.get_folder(copy.parent_id.unwrap()).unwrap().unwrap();
        assert_eq!(conflicts_folder.title, CONFLICTS_FOLDER_TITLE);
    }

    #[test]
    fn advanced_search_filters_and_highlight_terms() {
        let store = Store::open_in_memory().unwrap();
        let proj_a = store.create_folder("工作研发", None).unwrap();
        let weekly_a = store.create_folder("周报", Some(proj_a.id)).unwrap();
        let proj_b = store.create_folder("个人生活", None).unwrap();
        let weekly_b = store.create_folder("周报", Some(proj_b.id)).unwrap();
        let ops = store.create_folder("项目 A", None).unwrap();

        let img = store
            .create_resource("pic.png", "image/png", &[137, 80, 78, 71])
            .unwrap();
        let n1 = store
            .create_note(
                Some(weekly_a.id),
                "架构评审纪要",
                format!("里程碑 交付清单 ![](:/{})", img.id.to_hex()),
            )
            .unwrap();
        store.add_tag_to_note(n1.id, "重点").unwrap();

        let n_other = store
            .create_note(Some(weekly_b.id), "读书计划", "周末阅读清单")
            .unwrap();

        let t1 = store
            .create_todo(Some(ops.id), "备份检查任务", "验证每周自动归档流程", None)
            .unwrap();
        let t2 = store
            .create_todo(Some(ops.id), "已归档任务", "已完成事项", None)
            .unwrap();
        store.toggle_todo_completed(t2.id).unwrap();

        // notebook: matches parent AND nested sub-notebook
        let r1 = store.search("notebook:工作研发 里程碑", 50).unwrap();
        assert_eq!(r1.len(), 1);
        assert_eq!(r1[0].note_id, n1.id);
        assert_eq!(r1[0].highlight_terms, vec!["里程碑"]);

        // Hierarchical notebook:父级/子级 disambiguates identically named sub-notebooks!
        let r_path = store.search("notebook:个人生活/周报", 50).unwrap();
        assert_eq!(r_path.len(), 1);
        assert_eq!(r_path[0].note_id, n_other.id);

        // tag: + has:image
        let r2 = store.search("tag:重点 has:image", 50).unwrap();
        assert_eq!(r2.len(), 1);
        assert_eq!(r2[0].note_id, n1.id);

        // type:todo iscompleted:0 carries todo metadata on SearchHit
        let r3 = store.search("type:todo iscompleted:0", 50).unwrap();
        assert_eq!(r3.len(), 1);
        assert_eq!(r3[0].note_id, t1.id);
        assert!(r3[0].is_todo);
        assert!(r3[0].todo_completed.is_none());

        // -exclude
        let r4 = store.search("notebook:\"项目 A\" -已归档", 50).unwrap();
        assert_eq!(r4.len(), 1);
        assert_eq!(r4[0].note_id, t1.id);

        // any:1 OR query
        let r5 = store.search("any:1 里程碑 归档流程", 50).unwrap();
        assert_eq!(r5.len(), 2);

        // updated:day-7 matches fresh notes
        let r6 = store.search("updated:day-7 title:架构评审", 50).unwrap();
        assert_eq!(r6.len(), 1);
        assert_eq!(r6[0].note_id, n1.id);
    }

    #[test]
    fn custom_order_folder_cycle_guard_and_orphan_cleanup() {
        let store = Store::open_in_memory().unwrap();
        let f1 = store.create_folder("A", None).unwrap();
        let f2 = store.create_folder("B", Some(f1.id)).unwrap();

        // Moving parent into its own child must fail
        assert!(store
            .update_folder_ex(f1.id, None, Some(Some(f2.id)), None, None)
            .is_err());

        // Custom icon + custom folder order
        let f1_upd = store
            .update_folder_ex(
                f1.id,
                None,
                None,
                Some(Some(r#"{"type":1,"emoji":"📘"}"#.to_string())),
                None,
            )
            .unwrap();
        assert_eq!(f1_upd.icon.as_deref(), Some(r#"{"type":1,"emoji":"📘"}"#));
        store.reorder_folders(&[f2.id, f1.id]).unwrap();
        let folders = store.list_folders().unwrap();
        let s1 = folders.iter().find(|f| f.id == f1.id).unwrap();
        let s2 = folders.iter().find(|f| f.id == f2.id).unwrap();
        assert!(s2.order < s1.order);
        assert_eq!(s1.icon.as_deref(), Some(r#"{"type":1,"emoji":"📘"}"#));

        // Custom note order
        let n1 = store.create_note(Some(f1.id), "N1", "body1").unwrap();
        let n2 = store.create_note(Some(f1.id), "N2", "body2").unwrap();
        store.reorder_notes(&[n2.id, n1.id]).unwrap();
        let ordered = store
            .list_notes(Some(f1.id), NoteSort::OrderAsc, 0, 10)
            .unwrap();
        assert_eq!(ordered[0].id, n2.id);
        assert_eq!(ordered[1].id, n1.id);

        // Orphan resource cleanup preserves referenced & trashed note resources
        let used = store
            .create_resource("used.png", "image/png", &[1, 2, 3])
            .unwrap();
        let orphan = store
            .create_resource("orphan.png", "image/png", &[4, 5, 6, 7])
            .unwrap();
        store
            .create_note(
                Some(f1.id),
                "WithImg",
                format!("![](:/{})", used.id.to_hex()),
            )
            .unwrap();
        let (deleted, freed) = store.delete_unused_resources().unwrap();
        assert_eq!(deleted, 1);
        assert_eq!(freed, 4);
        assert!(store.get_resource(used.id).unwrap().is_some());
        assert!(store.get_resource(orphan.id).unwrap().is_none());
    }

    #[test]
    fn search_ignores_inline_markdown_without_duplicating_body() {
        assert_eq!(strip_inline_markdown("**あ**いうえ"), "あいうえ");
        assert_eq!(strip_inline_markdown("か**きく**けこ"), "かきくけこ");
        assert_eq!(strip_inline_markdown("==**重要**=="), "重要");
        assert_eq!(strip_inline_markdown("<b>あ</b>いうえ"), "あいうえ");
        assert_eq!(strip_inline_markdown("snake_case_id"), "snake_case_id");
        assert_eq!(strip_inline_markdown("2 * 3 = 6"), "2 * 3 = 6");
        assert_eq!(strip_inline_markdown("hello&nbsp;world"), "hello world");

        let store = Store::open_in_memory().unwrap();
        let lang = store.create_folder("语言学习", None).unwrap();
        let n1 = store
            .create_note(
                Some(lang.id),
                "发音表",
                "| 词 | 读音 |\n| --- | --- |\n| 样本 | **あ**いうえ / <u>かき</u>くけこ |",
            )
            .unwrap();

        // FTS5 trigram query (>= 3 chars) matches formatted text
        let r_fts = store.search("あいうえ", 20).unwrap();
        assert_eq!(r_fts.len(), 1);
        assert_eq!(r_fts[0].note_id, n1.id);

        // HTML inline tag formatted match
        let r_html = store.search("かきくけこ", 20).unwrap();
        assert_eq!(r_html.len(), 1);
        assert_eq!(r_html[0].note_id, n1.id);

        // Short 2-char fallback query matches across bold boundary
        let r_short = store.search("あい", 20).unwrap();
        assert_eq!(r_short.len(), 1);
        assert_eq!(r_short[0].note_id, n1.id);

        // Advanced filter query matches formatted text
        let r_adv = store.search("notebook:语言学习 あいうえ", 20).unwrap();
        assert_eq!(r_adv.len(), 1);
        assert_eq!(r_adv[0].note_id, n1.id);

        // Update + delete work cleanly with contentless_delete=1 FTS5 triggers
        store
            .update_note(
                n1.id,
                NoteUpdate {
                    body: Some("更新后 ==**さしす**せそ==".into()),
                    ..Default::default()
                },
            )
            .unwrap();
        assert!(store.search("あいうえ", 20).unwrap().is_empty());
        assert_eq!(store.search("さしすせそ", 20).unwrap().len(), 1);

        store.delete_note(n1.id).unwrap();
        assert!(store.search("さしすせそ", 20).unwrap().is_empty());
    }

    #[test]
    fn p0_synced_pin_trashed_folder_restore_and_conflict_overwrite() {
        let store = Store::open_in_memory().unwrap();
        let parent = store.create_folder("工作区", None).unwrap();
        let child = store.create_folder("子项目", Some(parent.id)).unwrap();
        let note = store
            .create_note(Some(child.id), "原笔记", "第一版内容")
            .unwrap();

        // 1. Pinned state lives on Note and marks dirty for multi-device sync
        assert!(store.toggle_pin_note(note.id).unwrap());
        assert_eq!(
            store.list_pinned_note_ids().unwrap(),
            vec![note.id.to_hex()]
        );
        assert!(store.get_note(note.id).unwrap().unwrap().is_pinned);
        assert!(!store.toggle_pin_note(note.id).unwrap());
        assert!(store.list_pinned_note_ids().unwrap().is_empty());

        // 2. Trash folder -> visible in list_trashed_folders -> restore_folder restores hierarchy & notes
        store.trash_folder(parent.id).unwrap();
        let trashed_folders = store.list_trashed_folders().unwrap();
        assert_eq!(trashed_folders.len(), 2);
        assert!(store.trash_count().unwrap() >= 3);
        let restored_notes = store.restore_folder(parent.id).unwrap();
        assert_eq!(restored_notes, 1);
        assert!(store.list_trashed_folders().unwrap().is_empty());
        assert!(store
            .get_note(note.id)
            .unwrap()
            .unwrap()
            .deleted_time
            .is_none());

        // 3. Conflict overwrite saves safety revision of original & removes conflict copy
        let copy = store.handle_note_conflict(note.id).unwrap().unwrap();
        store
            .update_note(
                copy.id,
                NoteUpdate {
                    body: Some("冲突副本合并内容".into()),
                    ..Default::default()
                },
            )
            .unwrap();
        let merged = store.overwrite_note_from_conflict(copy.id).unwrap();
        assert_eq!(merged.id, note.id);
        assert_eq!(merged.body, "冲突副本合并内容");
        assert!(store.get_note(copy.id).unwrap().is_none());
        let revs = store.list_revisions(note.id).unwrap();
        assert!(!revs.is_empty());
    }

    #[test]
    fn p1_p2_backlinks_outgoing_merge_integrity_and_e2ee_recovery() {
        let store = Store::open_in_memory().unwrap();
        let f = store.create_folder("知识库", None).unwrap();
        let n1 = store
            .create_note(Some(f.id), "笔记A", "第一段内容")
            .unwrap();
        let missing_id = JotId::new();
        let n2 = store
            .create_note(
                Some(f.id),
                "笔记B",
                format!(
                    "引用了 [笔记A](:/{}) 和断链 [无](:/{})",
                    n1.id.to_hex(),
                    missing_id.to_hex()
                ),
            )
            .unwrap();
        store.add_tag_to_note(n1.id, "重要").unwrap();
        store.add_tag_to_note(n2.id, "复习").unwrap();

        // Backlinks include context excerpt
        let bl = store.list_backlinks(n1.id).unwrap();
        assert_eq!(bl.len(), 1);
        assert_eq!(bl[0].id, n2.id);
        assert!(bl[0].excerpt.contains("引用了"));

        // Outgoing links classify note vs broken
        let ol = store.list_outgoing_links(n2.id).unwrap();
        assert_eq!(ol.len(), 2);
        assert!(ol
            .iter()
            .any(|x| x.id == n1.id && x.kind == "note" && !x.broken));
        assert!(ol.iter().any(|x| x.id == missing_id && x.broken));

        // Integrity check reports SQLite OK + detects the broken link
        let rep = store.run_integrity_check().unwrap();
        assert!(rep.sqlite_ok);
        assert_eq!(rep.broken_links.len(), 1);

        // Merge notes unions tags & trashes originals safely
        let merged = store.merge_notes(&[n1.id, n2.id], "合并合集").unwrap();
        assert!(merged.body.contains("第一段内容"));
        assert!(merged.body.contains("---"));
        let mtags = store.get_note_tags(merged.id).unwrap();
        assert_eq!(mtags.len(), 2);
        assert_eq!(
            store.remove_tag_from_notes(&[merged.id], "复习").unwrap(),
            1
        );
        assert_eq!(store.get_note_tags(merged.id).unwrap().len(), 1);

        // E2EE recovery key export + passphrase recovery without knowing old passphrase
        store.enable_e2ee("old-pass-123").unwrap();
        let rkey = store.export_e2ee_recovery_key().unwrap();
        assert!(rkey.contains('-'));
        store.lock_e2ee().unwrap();
        let st = store
            .recover_e2ee_with_key(&rkey, "brand-new-pass")
            .unwrap();
        assert!(st.unlocked);
        store.lock_e2ee().unwrap();
        assert!(store.unlock_e2ee("brand-new-pass").unwrap().unlocked);
    }
}
