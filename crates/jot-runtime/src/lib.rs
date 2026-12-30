//! UI-agnostic JotLite application runtime shared by native desktop (Qt 6) and mobile (Android).

#[cfg(feature = "clipper")]
pub mod clipper;
pub mod events;
pub mod external_editor;
pub mod sync_service;

use std::path::{Path, PathBuf};
use std::str::FromStr;
use std::sync::Arc;

use base64::engine::general_purpose::STANDARD;
use base64::Engine;
use jot_core::{
    check_github_latest_release, export_all_markdown, export_all_markdown_frontmatter,
    export_html_dir, export_html_file, export_jex, export_note_markdown,
    export_note_markdown_frontmatter, export_raw_dir, html_to_markdown, import_enex, import_html,
    import_jex, import_joplin_database, import_markdown, import_markdown_frontmatter,
    import_obsidian_vault, import_raw_dir, import_txt, render_markdown_with_options, AppSettings,
    ExportScope, MarkdownRenderOptions, NetOptions, NoteUpdate, Store, SyncClient, SyncDiagnostics,
};
use jot_model::{
    extract_joplin_link_ids, CreateShareRequest, JotId, NoteSort, OidcPollResponse,
    SharedResourceUpload,
};
use rand::RngCore;
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use tokio::sync::{Mutex as AsyncMutex, Notify};
use tokio::task::JoinHandle;
use tracing::info;

#[cfg(feature = "clipper")]
pub use clipper::{ClipperController, ClipperStatus};
pub use events::{EventSink, ExternalEditorUpdateEvent, NoopEventSink, RuntimeEvent};
pub use external_editor::ExternalEditorManager;

#[cfg(not(feature = "clipper"))]
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ClipperStatus {
    pub enabled: bool,
    pub running: bool,
    pub port: u16,
    pub error: Option<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct ResourceBlobDto {
    pub id: String,
    pub filename: String,
    pub mime: String,
    pub data: Vec<u8>,
}

#[derive(Debug, Clone, Serialize)]
pub struct ResourceMetaDto {
    pub id: String,
    pub filename: String,
    pub mime: String,
    pub size_bytes: u64,
}

#[derive(Debug, Clone, Serialize)]
pub struct SyncDiagnosticsDto {
    #[serde(flatten)]
    pub inner: SyncDiagnostics,
    pub data_dir: String,
    pub db_size_bytes: u64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct CustomCssBundle {
    pub userchrome: String,
    pub userstyle: String,
}

#[derive(Debug, Clone, Serialize)]
pub struct LoginOutcome {
    pub email: String,
    pub expires_at: i64,
}

pub struct JotRuntime {
    pub store: Arc<Store>,
    pub data_dir: PathBuf,
    pub sync_lock: Arc<AsyncMutex<()>>,
    pub edit_notify: Arc<Notify>,
    pub events: Arc<dyn EventSink>,
    #[cfg(feature = "clipper")]
    pub clipper: Arc<ClipperController>,
    pub external_editors: ExternalEditorManager,
    bg_sync_handle: std::sync::Mutex<Option<JoinHandle<()>>>,
    bg_backup_handle: std::sync::Mutex<Option<JoinHandle<()>>>,
}

impl JotRuntime {
    /// Opens the SQLite database inside `data_dir`, seeds welcome note if empty,
    /// and prepares runtime state. Call `start_background_services()` inside a Tokio context.
    pub fn open(data_dir: impl AsRef<Path>, events: Arc<dyn EventSink>) -> Result<Self, String> {
        let data_dir = data_dir.as_ref().to_path_buf();
        std::fs::create_dir_all(&data_dir).map_err(|e| format!("无法创建数据目录: {e}"))?;
        let db_path = data_dir.join("jotlite.db");
        let store = Arc::new(Store::open(&db_path).map_err(|e| e.to_string())?);
        seed_welcome_if_empty(&store);
        let _ = ensure_clipper_token(&store);

        Ok(Self {
            store,
            data_dir,
            sync_lock: Arc::new(AsyncMutex::new(())),
            edit_notify: Arc::new(Notify::new()),
            events,
            #[cfg(feature = "clipper")]
            clipper: Arc::new(ClipperController::new()),
            external_editors: ExternalEditorManager::new(),
            bg_sync_handle: std::sync::Mutex::new(None),
            bg_backup_handle: std::sync::Mutex::new(None),
        })
    }

    /// Starts startup maintenance pruning, background auto-sync loop, and Web Clipper server.
    /// Must be called from within a Tokio runtime context.
    pub fn start_background_services(&self) {
        let initial = ensure_clipper_token(&self.store);

        // Startup pruning
        {
            let store_m = self.store.clone();
            let trash_auto = initial.trash_auto_delete;
            let trash_ttl = initial.trash_ttl_days.max(1) as u64;
            let rev_enabled = initial.revision_enabled;
            let rev_ttl = initial.revision_ttl_days.max(1) as u64;
            tokio::task::spawn_blocking(move || {
                if trash_auto {
                    if let Ok(n) = store_m.prune_trash(trash_ttl) {
                        if n > 0 {
                            info!(purged = n, "pruned expired trashed notes");
                        }
                    }
                }
                if rev_enabled {
                    if let Ok(n) = store_m.prune_revisions(rev_ttl, 200) {
                        if n > 0 {
                            info!(pruned = n, "pruned expired note revisions");
                        }
                    }
                }
            });
        }

        // Background auto-sync scheduler
        let handle = sync_service::spawn_background_sync(
            self.events.clone(),
            self.store.clone(),
            self.sync_lock.clone(),
            self.edit_notify.clone(),
        );
        if let Ok(mut guard) = self.bg_sync_handle.lock() {
            if let Some(old) = guard.replace(handle) {
                old.abort();
            }
        }

        // Background scheduled local .jex auto-backup loop (checks every 10 min)
        {
            let store_b = self.store.clone();
            let data_dir_b = self.data_dir.clone();
            let backup_handle = tokio::spawn(async move {
                let mut ticker = tokio::time::interval(std::time::Duration::from_secs(600));
                ticker.set_missed_tick_behavior(tokio::time::MissedTickBehavior::Skip);
                // Short startup grace period so UI opens instantly before any backup check
                tokio::time::sleep(std::time::Duration::from_secs(20)).await;
                loop {
                    let store_run = store_b.clone();
                    let dir_run = data_dir_b.clone();
                    let _ = tokio::task::spawn_blocking(move || {
                        let settings = store_run.get_settings().unwrap_or_default();
                        if !settings.backup_enabled {
                            return;
                        }
                        let interval_ms = (settings.backup_interval_hours.max(1) as i64) * 3_600_000;
                        let now_ms = current_unix_ms();
                        if settings.backup_last_run_ms > 0
                            && now_ms.saturating_sub(settings.backup_last_run_ms) < interval_ms
                        {
                            return;
                        }
                        if let Ok((path, _sz, pruned)) =
                            run_local_jex_backup(&store_run, &dir_run, None)
                        {
                            info!(path = %path.display(), pruned, "scheduled local JEX backup completed");
                        }
                    })
                    .await;
                    ticker.tick().await;
                }
            });
            if let Ok(mut guard) = self.bg_backup_handle.lock() {
                if let Some(old) = guard.replace(backup_handle) {
                    old.abort();
                }
            }
        }

        // Web Clipper local server
        #[cfg(feature = "clipper")]
        {
            let ctrl = self.clipper.clone();
            let events = self.events.clone();
            let store = self.store.clone();
            let notify = self.edit_notify.clone();
            let enabled = initial.clipper_enabled;
            let port = initial.clipper_port;
            tokio::spawn(async move {
                let _ = ctrl.reconfigure(events, store, notify, enabled, port).await;
            });
        }
    }

    /// Stops background tasks cleanly before shutdown.
    pub async fn shutdown(&self) {
        if let Ok(mut guard) = self.bg_sync_handle.lock() {
            if let Some(h) = guard.take() {
                h.abort();
            }
        }
        if let Ok(mut guard) = self.bg_backup_handle.lock() {
            if let Some(h) = guard.take() {
                h.abort();
            }
        }
        #[cfg(feature = "clipper")]
        self.clipper.stop();
        self.external_editors.stop_all().await;
    }

    /// Direct binary resource fetch (used by native Qt `QTextDocument::loadResource` without JSON overhead).
    pub fn read_resource_bytes(
        &self,
        resource_id: &str,
    ) -> Result<Option<(String, String, Vec<u8>)>, String> {
        let rid = parse_id(resource_id)?;
        let Some((res, bytes)) = self
            .store
            .read_resource_blob(rid)
            .map_err(|e| e.to_string())?
        else {
            return Ok(None);
        };
        Ok(Some((res.mime, res.filename, bytes)))
    }

    /// Unified JSON-RPC style dispatcher covering every JotLite client command.
    pub async fn dispatch_json(&self, method: &str, params: Value) -> Result<Value, String> {
        match method {
            // ======================== Folders ========================
            "list_folders" => to_val(self.store.list_folders()),
            "create_folder" => {
                #[derive(Deserialize)]
                struct Args {
                    title: String,
                    #[serde(default)]
                    parent_id: Option<String>,
                }
                let a: Args = from_val(params)?;
                let pid = parse_opt_id(a.parent_id)?;
                let folder = self
                    .store
                    .create_folder(a.title, pid)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(folder)
            }
            "update_folder" => {
                #[derive(Deserialize)]
                struct Args {
                    id: String,
                    #[serde(default)]
                    title: Option<String>,
                    #[serde(default, deserialize_with = "deserialize_double_opt")]
                    parent_id: Option<Option<String>>,
                    #[serde(default, deserialize_with = "deserialize_double_opt")]
                    icon: Option<Option<String>>,
                    #[serde(default)]
                    order: Option<f64>,
                }
                let a: Args = from_val(params)?;
                let fid = parse_id(&a.id)?;
                let parsed_parent = match a.parent_id {
                    Some(opt) => Some(parse_opt_id(opt)?),
                    None => None,
                };
                let folder = self
                    .store
                    .update_folder_ex(fid, a.title, parsed_parent, a.icon, a.order)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(folder)
            }
            "reorder_folders" => {
                #[derive(Deserialize)]
                struct Args {
                    ids: Vec<String>,
                }
                let a: Args = from_val(params)?;
                let mut parsed = Vec::with_capacity(a.ids.len());
                for s in a.ids {
                    parsed.push(parse_id(&s)?);
                }
                self.store
                    .reorder_folders(&parsed)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                Ok(Value::Null)
            }
            "reorder_notes" => {
                #[derive(Deserialize)]
                struct Args {
                    ids: Vec<String>,
                }
                let a: Args = from_val(params)?;
                let mut parsed = Vec::with_capacity(a.ids.len());
                for s in a.ids {
                    parsed.push(parse_id(&s)?);
                }
                self.store
                    .reorder_notes(&parsed)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                Ok(Value::Null)
            }
            "delete_folder" => {
                let id = req_str(&params, "id")?;
                let fid = parse_id(&id)?;
                self.store.delete_folder(fid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                Ok(Value::Null)
            }
            "trash_folder" => {
                let id = req_str(&params, "id")?;
                let fid = parse_id(&id)?;
                self.store.trash_folder(fid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                Ok(Value::Null)
            }

            // ======================== Notes & Todos ========================
            "list_notes" => {
                #[derive(Deserialize, Default)]
                struct Args {
                    #[serde(default)]
                    folder_id: Option<String>,
                    #[serde(default)]
                    sort: Option<NoteSort>,
                    #[serde(default)]
                    offset: Option<usize>,
                    #[serde(default)]
                    limit: Option<usize>,
                }
                let a: Args = from_val_or_default(params)?;
                let fid = parse_opt_id(a.folder_id)?;
                to_val(self.store.list_notes(
                    fid,
                    a.sort.unwrap_or_default(),
                    a.offset.unwrap_or(0),
                    a.limit.unwrap_or(50_000),
                ))
            }
            "get_note" => {
                let id = req_str(&params, "id")?;
                let nid = parse_id(&id)?;
                to_val(self.store.get_note(nid))
            }
            "create_note" => {
                #[derive(Deserialize)]
                struct Args {
                    #[serde(default)]
                    parent_id: Option<String>,
                    #[serde(default)]
                    title: String,
                    #[serde(default)]
                    body: String,
                }
                let a: Args = from_val(params)?;
                let pid = parse_opt_id(a.parent_id)?;
                let note = self
                    .store
                    .create_note(pid, a.title, a.body)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(note)
            }
            "create_todo" => {
                #[derive(Deserialize)]
                struct Args {
                    #[serde(default)]
                    parent_id: Option<String>,
                    #[serde(default)]
                    title: String,
                    #[serde(default)]
                    body: String,
                    #[serde(default)]
                    todo_due: Option<i64>,
                }
                let a: Args = from_val(params)?;
                let pid = parse_opt_id(a.parent_id)?;
                let note = self
                    .store
                    .create_todo(pid, a.title, a.body, a.todo_due)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(note)
            }
            "toggle_todo_completed" => {
                let id = req_str(&params, "id")?;
                let nid = parse_id(&id)?;
                let note = self
                    .store
                    .toggle_todo_completed(nid)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(note)
            }
            "list_todos" => {
                #[derive(Deserialize, Default)]
                struct Args {
                    #[serde(default)]
                    include_completed: Option<bool>,
                    #[serde(default)]
                    sort: Option<NoteSort>,
                    #[serde(default)]
                    offset: Option<usize>,
                    #[serde(default)]
                    limit: Option<usize>,
                }
                let a: Args = from_val_or_default(params)?;
                to_val(self.store.list_todos(
                    a.include_completed.unwrap_or(true),
                    a.sort.unwrap_or_default(),
                    a.offset.unwrap_or(0),
                    a.limit.unwrap_or(50_000),
                ))
            }
            "open_todo_count" => to_val(self.store.open_todo_count()),
            "save_note" => {
                #[derive(Deserialize)]
                struct Payload {
                    id: String,
                    #[serde(default, deserialize_with = "deserialize_double_opt")]
                    parent_id: Option<Option<String>>,
                    #[serde(default)]
                    title: Option<String>,
                    #[serde(default)]
                    body: Option<String>,
                    #[serde(default)]
                    is_todo: Option<bool>,
                    #[serde(default, deserialize_with = "deserialize_double_opt")]
                    todo_due: Option<Option<i64>>,
                    #[serde(default, deserialize_with = "deserialize_double_opt")]
                    todo_completed: Option<Option<i64>>,
                    #[serde(default)]
                    order: Option<f64>,
                    #[serde(default, deserialize_with = "deserialize_double_opt")]
                    source_url: Option<Option<String>>,
                    #[serde(default)]
                    user_created_time: Option<i64>,
                    #[serde(default)]
                    user_updated_time: Option<i64>,
                }
                let p: Payload = if params.get("payload").is_some() {
                    from_val(params["payload"].clone())?
                } else {
                    from_val(params)?
                };
                let nid = parse_id(&p.id)?;
                let parsed_parent = match p.parent_id {
                    Some(opt) => Some(parse_opt_id(opt)?),
                    None => None,
                };
                let note = self
                    .store
                    .update_note(
                        nid,
                        NoteUpdate {
                            parent_id: parsed_parent,
                            title: p.title,
                            body: p.body,
                            is_todo: p.is_todo,
                            todo_due: p.todo_due,
                            todo_completed: p.todo_completed,
                            order: p.order,
                            source_url: p.source_url,
                            user_created_time: p.user_created_time,
                            user_updated_time: p.user_updated_time,
                        },
                    )
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(note)
            }
            "duplicate_note" => {
                let nid = parse_id(&req_str(&params, "id")?)?;
                let orig = self
                    .store
                    .get_note(nid)
                    .map_err(|e| e.to_string())?
                    .ok_or_else(|| "笔记不存在".to_string())?;
                let dup = if orig.is_todo {
                    self.store
                        .create_todo(orig.parent_id, orig.title, orig.body, orig.todo_due)
                        .map_err(|e| e.to_string())?
                } else {
                    self.store
                        .create_note(orig.parent_id, orig.title, orig.body)
                        .map_err(|e| e.to_string())?
                };
                if let Ok(tags) = self.store.get_note_tags(nid) {
                    for t in tags {
                        let _ = self.store.add_tag_to_note(dup.id, &t.title);
                    }
                }
                self.edit_notify.notify_one();
                to_ok(dup)
            }
            "delete_note" => {
                let id = req_str(&params, "id")?;
                let nid = parse_id(&id)?;
                self.store.delete_note(nid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                Ok(Value::Null)
            }

            // ======================== Trash & Conflicts ========================
            "trash_note" => {
                let nid = parse_id(&req_str(&params, "id")?)?;
                self.store.trash_note(nid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                Ok(Value::Null)
            }
            "restore_note" => {
                let nid = parse_id(&req_str(&params, "id")?)?;
                let note = self.store.restore_note(nid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(note)
            }
            "purge_note" => {
                let nid = parse_id(&req_str(&params, "id")?)?;
                self.store.purge_note(nid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                Ok(Value::Null)
            }
            "empty_trash" => {
                let n = self.store.empty_trash().map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(n)
            }
            "list_trashed_notes" => {
                let offset = params.get("offset").and_then(Value::as_u64).unwrap_or(0) as usize;
                let limit = params.get("limit").and_then(Value::as_u64).unwrap_or(2000) as usize;
                to_val(self.store.list_trashed_notes(offset, limit))
            }
            "trash_count" => to_val(self.store.trash_count()),
            "list_conflict_notes" => {
                let offset = params.get("offset").and_then(Value::as_u64).unwrap_or(0) as usize;
                let limit = params.get("limit").and_then(Value::as_u64).unwrap_or(2000) as usize;
                to_val(self.store.list_conflict_notes(offset, limit))
            }
            "conflict_count" => to_val(self.store.conflict_count()),
            "resolve_conflict" => {
                let nid = parse_id(&req_str(&params, "id")?)?;
                let target = parse_opt_id(opt_str(&params, "target_folder_id"))?;
                let note = self
                    .store
                    .resolve_conflict(nid, target)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(note)
            }

            // ======================== Tags ========================
            "list_tags" => to_val(self.store.list_tags()),
            "rename_tag" => {
                let tid = parse_id(&req_str(&params, "id")?)?;
                let title = req_str(&params, "title")?;
                let tag = self
                    .store
                    .rename_tag(tid, title)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(tag)
            }
            "delete_tag" => {
                let tid = parse_id(&req_str(&params, "id")?)?;
                self.store.delete_tag(tid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                Ok(Value::Null)
            }
            "get_note_tags" => {
                let nid = parse_id(&req_str(&params, "note_id")?)?;
                to_val(self.store.get_note_tags(nid))
            }
            "add_tag_to_note" => {
                let nid = parse_id(&req_str(&params, "note_id")?)?;
                let title = req_str(&params, "title")?;
                let tag = self
                    .store
                    .add_tag_to_note(nid, &title)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(tag)
            }
            "remove_tag_from_note" => {
                let nid = parse_id(&req_str(&params, "note_id")?)?;
                let tid = parse_id(&req_str(&params, "tag_id")?)?;
                self.store
                    .remove_tag_from_note(nid, tid)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                Ok(Value::Null)
            }
            "list_notes_by_tag" => {
                #[derive(Deserialize)]
                struct Args {
                    tag_id: String,
                    #[serde(default)]
                    sort: Option<NoteSort>,
                    #[serde(default)]
                    offset: Option<usize>,
                    #[serde(default)]
                    limit: Option<usize>,
                }
                let a: Args = from_val(params)?;
                let tid = parse_id(&a.tag_id)?;
                to_val(self.store.list_notes_by_tag(
                    tid,
                    a.sort.unwrap_or_default(),
                    a.offset.unwrap_or(0),
                    a.limit.unwrap_or(50_000),
                ))
            }

            // ======================== Resources ========================
            "attach_bytes" => {
                #[derive(Deserialize)]
                struct Args {
                    filename: String,
                    #[serde(default)]
                    mime: String,
                    #[serde(default)]
                    bytes: Option<Vec<u8>>,
                    #[serde(default)]
                    data_base64: Option<String>,
                }
                let a: Args = from_val(params)?;
                let raw = match (a.bytes, a.data_base64) {
                    (Some(b), _) => b,
                    (None, Some(b64)) => STANDARD
                        .decode(b64.trim())
                        .map_err(|e| format!("invalid base64: {e}"))?,
                    (None, None) => return Err("missing bytes or data_base64".to_string()),
                };
                let res = self
                    .store
                    .create_resource(&a.filename, &a.mime, &raw)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(res)
            }
            "attach_file_path" => {
                let path = req_str(&params, "path")?;
                let mime = opt_str(&params, "mime").unwrap_or_default();
                let bytes = std::fs::read(&path).map_err(|e| format!("读取文件失败: {e}"))?;
                let filename = Path::new(&path)
                    .file_name()
                    .and_then(|n| n.to_str())
                    .unwrap_or("attachment")
                    .to_string();
                let res = self
                    .store
                    .create_resource(&filename, &mime, &bytes)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(res)
            }
            "read_resource_blob" => {
                let rid = parse_id(&req_str(&params, "id")?)?;
                let opt = self
                    .store
                    .read_resource_blob(rid)
                    .map_err(|e| e.to_string())?;
                let dto = opt.map(|(res, data)| ResourceBlobDto {
                    id: res.id.to_hex(),
                    filename: res.filename,
                    mime: res.mime,
                    data,
                });
                to_ok(dto)
            }
            "get_resource_meta" => {
                let rid = parse_id(&req_str(&params, "id")?)?;
                let opt = self
                    .store
                    .read_resource_blob(rid)
                    .map_err(|e| e.to_string())?;
                let dto = opt.map(|(res, data)| ResourceMetaDto {
                    id: res.id.to_hex(),
                    filename: res.filename,
                    mime: res.mime,
                    size_bytes: data.len() as u64,
                });
                to_ok(dto)
            }
            "save_resource_as" => {
                let rid = parse_id(&req_str(&params, "id")?)?;
                let dest = opt_str(&params, "dest_path")
                    .or_else(|| opt_str(&params, "output_path"))
                    .ok_or_else(|| "缺少字符串参数: dest_path".to_string())?;
                let Some((_, data)) = self
                    .store
                    .read_resource_blob(rid)
                    .map_err(|e| e.to_string())?
                else {
                    return Err("附件不存在".to_string());
                };
                std::fs::write(&dest, &data).map_err(|e| format!("写入文件失败: {e}"))?;
                Ok(Value::Null)
            }
            "open_resource_external" => {
                let id_str = req_str(&params, "id")?;
                let rid = parse_id(&id_str)?;
                let Some((res, data)) = self
                    .store
                    .read_resource_blob(rid)
                    .map_err(|e| e.to_string())?
                else {
                    return Err("附件不存在".to_string());
                };
                let dir = std::env::temp_dir().join("jotlite-attachments");
                std::fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
                let mut safe_name: String = res
                    .filename
                    .chars()
                    .map(|c| match c {
                        '/' | '\\' | ':' | '*' | '?' | '"' | '<' | '>' | '|' => '_',
                        _ => c,
                    })
                    .collect();
                let ext_from_mime = match res.mime.trim().to_ascii_lowercase().as_str() {
                    "image/png" => Some("png"),
                    "image/jpeg" | "image/jpg" => Some("jpg"),
                    "image/webp" => Some("webp"),
                    "image/gif" => Some("gif"),
                    "image/bmp" => Some("bmp"),
                    "image/svg+xml" => Some("svg"),
                    "image/avif" => Some("avif"),
                    "application/pdf" => Some("pdf"),
                    _ => None,
                };
                if safe_name.trim().is_empty() {
                    safe_name = format!("{id_str}.{}", ext_from_mime.unwrap_or("bin"));
                } else {
                    if !safe_name.contains('.') {
                        if let Some(ext) = ext_from_mime {
                            safe_name.push('.');
                            safe_name.push_str(ext);
                        }
                    }
                    safe_name = format!("{}_{}", &id_str[..id_str.len().min(8)], safe_name);
                }
                let target = dir.join(safe_name);
                std::fs::write(&target, &data).map_err(|e| e.to_string())?;
                open_path_in_os(&target)?;
                to_ok(target.to_string_lossy().to_string())
            }
            "list_resources_with_usage" => to_val(self.store.list_resources_with_usage()),
            "delete_resource_cmd" => {
                let rid = parse_id(&req_str(&params, "id")?)?;
                self.store.delete_resource(rid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                Ok(Value::Null)
            }
            "delete_unused_resources" => {
                let (deleted, freed_bytes) = self
                    .store
                    .delete_unused_resources()
                    .map_err(|e| e.to_string())?;
                if deleted > 0 {
                    self.edit_notify.notify_one();
                }
                Ok(json!({ "deleted": deleted, "freed_bytes": freed_bytes }))
            }

            // ======================== Templates & Update Check ========================
            "list_templates" => {
                let dir = self.data_dir.join("templates");
                let mut items = Vec::new();
                if dir.is_dir() {
                    if let Ok(entries) = std::fs::read_dir(&dir) {
                        for entry in entries.flatten() {
                            let path = entry.path();
                            if !path.is_file() {
                                continue;
                            }
                            let is_md = path
                                .extension()
                                .and_then(|e| e.to_str())
                                .is_some_and(|e| e.eq_ignore_ascii_case("md"));
                            if !is_md {
                                continue;
                            }
                            let stem = path
                                .file_stem()
                                .and_then(|s| s.to_str())
                                .unwrap_or("template")
                                .to_string();
                            let filename = path
                                .file_name()
                                .and_then(|s| s.to_str())
                                .unwrap_or("template.md")
                                .to_string();
                            let body = std::fs::read_to_string(&path).unwrap_or_default();
                            items.push(json!({
                                "name": stem,
                                "filename": filename,
                                "path": path.to_string_lossy(),
                                "body": body,
                            }));
                        }
                    }
                }
                items.sort_by(|a, b| {
                    let na = a["name"].as_str().unwrap_or("").to_lowercase();
                    let nb = b["name"].as_str().unwrap_or("").to_lowercase();
                    na.cmp(&nb)
                });
                Ok(Value::Array(items))
            }
            "save_template" => {
                let raw_name = req_str(&params, "name")?;
                let body = opt_str(&params, "body").unwrap_or_default();
                let safe_name = sanitize_template_name(&raw_name);
                if safe_name.is_empty() {
                    return Err("模板名称不能为空".to_string());
                }
                let dir = self.data_dir.join("templates");
                std::fs::create_dir_all(&dir).map_err(|e| format!("无法创建模板目录: {e}"))?;
                let target = dir.join(format!("{safe_name}.md"));
                std::fs::write(&target, body.as_bytes())
                    .map_err(|e| format!("保存模板失败: {e}"))?;
                Ok(json!({
                    "name": safe_name,
                    "path": target.to_string_lossy(),
                }))
            }
            "delete_template" => {
                let raw_name = req_str(&params, "name")?;
                let safe_name = sanitize_template_name(&raw_name);
                let target = self
                    .data_dir
                    .join("templates")
                    .join(format!("{safe_name}.md"));
                if target.exists() {
                    std::fs::remove_file(&target).map_err(|e| format!("删除模板失败: {e}"))?;
                }
                Ok(Value::Null)
            }
            "open_templates_dir" => {
                let dir = self.data_dir.join("templates");
                std::fs::create_dir_all(&dir).map_err(|e| format!("无法创建模板目录: {e}"))?;
                open_path_in_os(&dir)?;
                to_ok(dir.to_string_lossy().to_string())
            }
            "check_for_updates" => {
                let settings = self.store.get_settings().unwrap_or_default();
                let net = NetOptions::from_settings(&settings);
                let current_ver = opt_str(&params, "current_version")
                    .filter(|s| !s.trim().is_empty())
                    .unwrap_or_else(|| env!("CARGO_PKG_VERSION").to_string());
                let res = check_github_latest_release("feimao999/jotlite", &current_ver, &net)
                    .await
                    .map_err(|e| e.to_string())?;
                to_ok(res)
            }

            // ======================== Import / Export ========================
            "import_jex_cmd" => {
                let path = req_str(&params, "path")?;
                let r = import_jex(&self.store, &path).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(r)
            }
            "import_joplin_db_cmd" => {
                let path = req_str(&params, "path")?;
                let r = import_joplin_database(&self.store, &path).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(r)
            }
            "import_raw_dir_cmd" => {
                let path = req_str(&params, "path")?;
                let r = import_raw_dir(&self.store, &path).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(r)
            }
            "import_markdown_cmd" => {
                let path = req_str(&params, "path")?;
                let fid = parse_opt_id(opt_str(&params, "folder_id"))?;
                let r = import_markdown(&self.store, &path, fid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(r)
            }
            "import_markdown_frontmatter_cmd" => {
                let path = req_str(&params, "path")?;
                let fid = parse_opt_id(opt_str(&params, "folder_id"))?;
                let r = import_markdown_frontmatter(&self.store, &path, fid)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(r)
            }
            "import_obsidian_vault_cmd" => {
                let path = req_str(&params, "path")?;
                let fid = parse_opt_id(opt_str(&params, "folder_id"))?;
                let r =
                    import_obsidian_vault(&self.store, &path, fid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(r)
            }
            "import_enex_cmd" => {
                let path = req_str(&params, "path")?;
                let fid = parse_opt_id(opt_str(&params, "folder_id"))?;
                let as_html = params
                    .get("as_html")
                    .and_then(Value::as_bool)
                    .unwrap_or(false);
                let r = import_enex(&self.store, &path, fid, as_html).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(r)
            }
            "import_html_cmd" => {
                let path = req_str(&params, "path")?;
                let fid = parse_opt_id(opt_str(&params, "folder_id"))?;
                let r = import_html(&self.store, &path, fid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(r)
            }
            "import_txt_cmd" => {
                let path = req_str(&params, "path")?;
                let fid = parse_opt_id(opt_str(&params, "folder_id"))?;
                let r = import_txt(&self.store, &path, fid).map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(r)
            }
            "export_note_md_cmd" => {
                let nid = parse_id(&req_str(&params, "note_id")?)?;
                let out = req_str(&params, "output_dir")?;
                to_val(export_note_markdown(&self.store, nid, &out))
            }
            "export_all_md_cmd" => {
                let out = req_str(&params, "output_dir")?;
                let fid = parse_opt_id(opt_str(&params, "folder_id"))?;
                to_val(export_all_markdown(&self.store, &out, fid))
            }
            "export_note_md_frontmatter_cmd" => {
                let nid = parse_id(&req_str(&params, "note_id")?)?;
                let out = req_str(&params, "output_dir")?;
                to_val(export_note_markdown_frontmatter(&self.store, nid, &out))
            }
            "export_all_md_frontmatter_cmd" => {
                let out = req_str(&params, "output_dir")?;
                let fid = parse_opt_id(opt_str(&params, "folder_id"))?;
                to_val(export_all_markdown_frontmatter(&self.store, &out, fid))
            }
            "export_jex_cmd" => {
                let dest = req_str(&params, "dest_file")?;
                let scope =
                    parse_export_scope(opt_str(&params, "folder_id"), opt_str(&params, "note_id"))?;
                to_val(export_jex(&self.store, &dest, scope))
            }
            "export_raw_dir_cmd" => {
                let out = req_str(&params, "output_dir")?;
                let scope =
                    parse_export_scope(opt_str(&params, "folder_id"), opt_str(&params, "note_id"))?;
                to_val(export_raw_dir(&self.store, &out, scope))
            }
            "export_html_file_cmd" => {
                let nid = parse_id(&req_str(&params, "note_id")?)?;
                let dest = req_str(&params, "dest_file")?;
                let settings = self.store.get_settings().unwrap_or_default();
                let custom_css = read_userstyle_css(&self.data_dir);
                to_val(export_html_file(
                    &self.store,
                    nid,
                    &dest,
                    &settings.markdown,
                    &custom_css,
                ))
            }
            "export_html_dir_cmd" => {
                let out = req_str(&params, "output_dir")?;
                let scope =
                    parse_export_scope(opt_str(&params, "folder_id"), opt_str(&params, "note_id"))?;
                let settings = self.store.get_settings().unwrap_or_default();
                let custom_css = read_userstyle_css(&self.data_dir);
                to_val(export_html_dir(
                    &self.store,
                    &out,
                    scope,
                    &settings.markdown,
                    &custom_css,
                ))
            }
            "open_note_browser_preview" => {
                let id_str = req_str(&params, "note_id")?;
                let nid = parse_id(&id_str)?;
                let settings = self.store.get_settings().unwrap_or_default();
                let custom_css = read_userstyle_css(&self.data_dir);
                let dir = std::env::temp_dir().join("jotlite-preview");
                std::fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
                let target = dir.join(format!("{id_str}.html"));
                export_html_file(&self.store, nid, &target, &settings.markdown, &custom_css)
                    .map_err(|e| e.to_string())?;
                open_path_in_os(&target)?;
                to_ok(target.to_string_lossy().to_string())
            }

            // ======================== Diagnostics / Maintenance / CSS ========================
            "get_sync_diagnostics" => {
                let inner = self.store.sync_diagnostics().map_err(|e| e.to_string())?;
                let db_size_bytes = std::fs::metadata(self.data_dir.join("jotlite.db"))
                    .map(|m| m.len())
                    .unwrap_or(0);
                to_ok(SyncDiagnosticsDto {
                    inner,
                    data_dir: self.data_dir.to_string_lossy().to_string(),
                    db_size_bytes,
                })
            }
            "get_app_data_dir" => to_ok(self.data_dir.to_string_lossy().to_string()),
            "open_app_data_dir" => {
                open_path_in_os(&self.data_dir)?;
                Ok(Value::Null)
            }
            "get_custom_css" => {
                let userchrome = std::fs::read_to_string(self.data_dir.join("userchrome.css"))
                    .unwrap_or_default();
                let userstyle = std::fs::read_to_string(self.data_dir.join("userstyle.css"))
                    .unwrap_or_default();
                to_ok(CustomCssBundle {
                    userchrome,
                    userstyle,
                })
            }
            "save_custom_css" => {
                let kind = req_str(&params, "kind")?;
                let content = req_str(&params, "content")?;
                let filename = match kind.as_str() {
                    "userchrome" => "userchrome.css",
                    "userstyle" => "userstyle.css",
                    _ => return Err("未知的自定义样式类型".to_string()),
                };
                std::fs::create_dir_all(&self.data_dir).map_err(|e| e.to_string())?;
                std::fs::write(self.data_dir.join(filename), content.as_bytes())
                    .map_err(|e| e.to_string())?;
                Ok(Value::Null)
            }
            "open_custom_css_external" => {
                let kind = req_str(&params, "kind")?;
                let filename = match kind.as_str() {
                    "userchrome" => "userchrome.css",
                    "userstyle" => "userstyle.css",
                    _ => return Err("未知的自定义样式类型".to_string()),
                };
                std::fs::create_dir_all(&self.data_dir).map_err(|e| e.to_string())?;
                let target = self.data_dir.join(filename);
                if !target.exists() {
                    let header = if kind == "userchrome" {
                        "/* JotLite custom UI styles (userchrome.css / QSS) */\n"
                    } else {
                        "/* JotLite custom rendered Markdown styles (userstyle.css) */\n"
                    };
                    std::fs::write(&target, header).map_err(|e| e.to_string())?;
                }
                open_path_in_os(&target)?;
                to_ok(target.to_string_lossy().to_string())
            }
            "prune_revisions_now" => {
                let ttl = params
                    .get("ttl_days")
                    .and_then(Value::as_u64)
                    .unwrap_or(90)
                    .max(1);
                let max_per = params
                    .get("max_per_note")
                    .and_then(Value::as_u64)
                    .unwrap_or(200) as usize;
                to_val(self.store.prune_revisions(ttl, max_per))
            }
            "prune_trash_now" => {
                let ttl = params
                    .get("ttl_days")
                    .and_then(Value::as_u64)
                    .unwrap_or(90)
                    .max(1);
                to_val(self.store.prune_trash(ttl))
            }

            // ======================== Revisions ========================
            "list_revisions" => {
                let nid = parse_id(&req_str(&params, "note_id")?)?;
                to_val(self.store.list_revisions(nid))
            }
            "get_revision" => {
                let rid = parse_id(&req_str(&params, "revision_id")?)?;
                to_val(self.store.get_revision(rid))
            }
            "create_revision_snapshot" => {
                let nid = parse_id(&req_str(&params, "note_id")?)?;
                let rev = self
                    .store
                    .create_revision_snapshot(nid)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(rev)
            }
            "restore_revision" => {
                let rid = parse_id(&req_str(&params, "revision_id")?)?;
                let note = self
                    .store
                    .restore_revision(rid)
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(note)
            }

            // ======================== E2EE ========================
            "e2ee_status" => to_val(self.store.e2ee_status()),
            "enable_e2ee" => {
                let pass = req_str(&params, "passphrase")?;
                let store = self.store.clone();
                let status = tokio::task::spawn_blocking(move || store.enable_e2ee(&pass))
                    .await
                    .map_err(|e| e.to_string())?
                    .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(status)
            }
            "unlock_e2ee" => {
                let pass = req_str(&params, "passphrase")?;
                let store = self.store.clone();
                let status = tokio::task::spawn_blocking(move || store.unlock_e2ee(&pass))
                    .await
                    .map_err(|e| e.to_string())?
                    .map_err(|e| e.to_string())?;
                to_ok(status)
            }
            "lock_e2ee" => to_val(self.store.lock_e2ee()),
            "change_e2ee_passphrase" => {
                let old_p = req_str(&params, "old_passphrase")?;
                let new_p = req_str(&params, "new_passphrase")?;
                let store = self.store.clone();
                let status = tokio::task::spawn_blocking(move || {
                    store.change_e2ee_passphrase(&old_p, &new_p)
                })
                .await
                .map_err(|e| e.to_string())?
                .map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(status)
            }
            "disable_e2ee" => {
                let status = self.store.disable_e2ee().map_err(|e| e.to_string())?;
                self.edit_notify.notify_one();
                to_ok(status)
            }

            // ======================== Search / Render / HTML->MD ========================
            "search" => {
                let query = req_str(&params, "query")?;
                let limit = params.get("limit").and_then(Value::as_u64).unwrap_or(200) as usize;
                to_val(self.store.search(&query, limit))
            }
            "render_markdown_cmd" => {
                let markdown = req_str(&params, "markdown")?;
                let opts = if let Some(o) = params.get("options") {
                    serde_json::from_value::<MarkdownRenderOptions>(o.clone()).unwrap_or_else(
                        |_| {
                            self.store
                                .get_settings()
                                .map(|s| s.markdown)
                                .unwrap_or_default()
                        },
                    )
                } else {
                    self.store
                        .get_settings()
                        .map(|s| s.markdown)
                        .unwrap_or_default()
                };
                to_ok(render_markdown_with_options(&markdown, &opts))
            }
            "html_to_markdown" => {
                let html = req_str(&params, "html")?;
                to_ok(html_to_markdown(&html))
            }
            "list_backlinks" => {
                let note_id = req_str(&params, "note_id")?;
                let nid = parse_id(&note_id)?;
                to_val(self.store.list_backlinks(nid))
            }
            "toggle_pin_note" => {
                let note_id = req_str(&params, "note_id")?;
                let mut settings = self.store.get_settings().unwrap_or_default();
                let pinned = if let Some(pos) = settings
                    .pinned_note_ids
                    .iter()
                    .position(|id| id == &note_id)
                {
                    settings.pinned_note_ids.remove(pos);
                    false
                } else {
                    settings.pinned_note_ids.push(note_id);
                    true
                };
                self.store
                    .set_settings(&settings)
                    .map_err(|e| e.to_string())?;
                Ok(json!({
                    "pinned": pinned,
                    "pinned_note_ids": settings.pinned_note_ids,
                }))
            }
            "run_backup_now" => {
                let custom_dir = opt_str(&params, "dir");
                let (path, size_bytes, pruned) =
                    run_local_jex_backup(&self.store, &self.data_dir, custom_dir.as_deref())?;
                Ok(json!({
                    "path": path.to_string_lossy().to_string(),
                    "size_bytes": size_bytes,
                    "pruned": pruned,
                }))
            }
            "get_data_dir" => Ok(json!(self.data_dir.to_string_lossy().to_string())),

            // ======================== Settings & Clipper ========================
            "get_settings" => to_ok(ensure_clipper_token(&self.store)),
            "set_settings" => {
                let mut settings: AppSettings = if let Some(s) = params.get("settings") {
                    from_val(s.clone())?
                } else {
                    from_val(params)?
                };
                if settings.clipper_token.trim().is_empty() {
                    settings.clipper_token = generate_clipper_token();
                }
                if settings.clipper_port == 0 {
                    settings.clipper_port = 41184;
                }
                if let Ok(prev) = self.store.get_settings() {
                    let creds_changed = prev.server_url.trim() != settings.server_url.trim()
                        || prev.email.trim() != settings.email.trim()
                        || prev.server_password != settings.server_password
                        || prev.effective_server_auth_mode()
                            != settings.effective_server_auth_mode();
                    if creds_changed && settings.effective_server_auth_mode() == "password" {
                        settings.auth_token.clear();
                    }
                }
                self.store
                    .set_settings(&settings)
                    .map_err(|e| e.to_string())?;
                #[cfg(feature = "clipper")]
                {
                    let _ = self
                        .clipper
                        .reconfigure(
                            self.events.clone(),
                            self.store.clone(),
                            self.edit_notify.clone(),
                            settings.clipper_enabled,
                            settings.clipper_port,
                        )
                        .await;
                }
                to_ok(settings)
            }
            "clipper_status" => {
                let s = ensure_clipper_token(&self.store);
                #[cfg(feature = "clipper")]
                let status = self.clipper.status(s.clipper_enabled, s.clipper_port);
                #[cfg(not(feature = "clipper"))]
                let status = ClipperStatus {
                    enabled: false,
                    running: false,
                    port: s.clipper_port,
                    error: None,
                };
                to_ok(status)
            }
            "regenerate_clipper_token" => {
                let mut settings = ensure_clipper_token(&self.store);
                settings.clipper_token = generate_clipper_token();
                self.store
                    .set_settings(&settings)
                    .map_err(|e| e.to_string())?;
                to_ok(settings.clipper_token)
            }

            // ======================== Sync ========================
            "check_sync_config" => {
                let settings: AppSettings = if let Some(s) = params.get("settings") {
                    from_val(s.clone())?
                } else {
                    from_val(params)?
                };
                let msg = sync_service::check_sync_config(settings).await?;
                to_ok(msg)
            }
            "sync_now" => {
                let report =
                    sync_service::run_sync_once(&self.events, &self.store, &self.sync_lock).await?;
                to_ok(report)
            }
            "requeue_all_for_upload" => {
                self.store
                    .requeue_all_for_upload()
                    .map_err(|e| e.to_string())?;
                let report =
                    sync_service::run_sync_once(&self.events, &self.store, &self.sync_lock).await?;
                to_ok(report)
            }
            "clear_local_data_for_resync" => {
                self.store
                    .clear_local_data_for_resync()
                    .map_err(|e| e.to_string())?;
                let report =
                    sync_service::run_sync_once(&self.events, &self.store, &self.sync_lock).await?;
                to_ok(report)
            }

            // ======================== Auth & OIDC ========================
            "get_auth_providers" => {
                let server_url = req_str(&params, "server_url")?;
                let resp = SyncClient::get_auth_providers(&server_url)
                    .await
                    .map_err(|e| e.to_string())?;
                to_ok(resp)
            }
            "oidc_start_login" => {
                let server_url = req_str(&params, "server_url")?;
                let resp = SyncClient::oidc_start(&server_url)
                    .await
                    .map_err(|e| e.to_string())?;
                to_ok(resp)
            }
            "oidc_poll_login" => {
                let server_url = req_str(&params, "server_url")?;
                let flow_id = opt_str(&params, "flow_id")
                    .or_else(|| opt_str(&params, "state_token"))
                    .ok_or_else(|| "缺少字符串参数: flow_id".to_string())?;
                let resp = SyncClient::oidc_poll(&server_url, &flow_id)
                    .await
                    .map_err(|e| e.to_string())?;
                if let OidcPollResponse::Completed { ref session } = resp {
                    let mut settings = ensure_clipper_token(&self.store);
                    settings.sync_target = "jot_server".to_string();
                    settings.server_auth_mode = "oidc".to_string();
                    settings.server_url = server_url.trim_end_matches('/').to_string();
                    settings.email = session.email.clone();
                    settings.auth_token = session.token.clone();
                    self.store
                        .set_settings(&settings)
                        .map_err(|e| e.to_string())?;
                }
                to_ok(resp)
            }
            "login" => {
                let server_url = req_str(&params, "server_url")?;
                let email = req_str(&params, "email")?;
                let password = req_str(&params, "password")?;
                let net = NetOptions::from_settings(&self.store.get_settings().unwrap_or_default());
                let sess = SyncClient::login_with_net_options(&server_url, &email, &password, &net)
                    .await
                    .map_err(|e| e.to_string())?;
                let mut settings = self.store.get_settings().map_err(|e| e.to_string())?;
                settings.sync_target = "jot_server".to_string();
                settings.server_auth_mode = "password".to_string();
                settings.server_url = server_url.trim_end_matches('/').to_string();
                settings.email = sess.email.clone();
                settings.server_password = password;
                settings.auth_token = sess.token;
                self.store
                    .set_settings(&settings)
                    .map_err(|e| e.to_string())?;
                to_ok(LoginOutcome {
                    email: sess.email,
                    expires_at: sess.expires_at,
                })
            }
            "logout" => {
                let mut settings = self.store.get_settings().map_err(|e| e.to_string())?;
                if !settings.server_url.is_empty() && !settings.auth_token.is_empty() {
                    if let Ok(client) = SyncClient::new(&settings.server_url, &settings.auth_token)
                    {
                        let _ = client.logout().await;
                    }
                }
                settings.auth_token.clear();
                self.store
                    .set_settings(&settings)
                    .map_err(|e| e.to_string())?;
                Ok(Value::Null)
            }
            "open_external_url" => {
                let url = req_str(&params, "url")?;
                open_url_in_os(&url)?;
                Ok(Value::Null)
            }

            // ======================== External Editor ========================
            "open_in_external_editor" => {
                let note_id = req_str(&params, "note_id")?;
                let path = self
                    .external_editors
                    .open(
                        self.store.clone(),
                        self.edit_notify.clone(),
                        self.events.clone(),
                        note_id,
                    )
                    .await?;
                to_ok(path)
            }
            "stop_external_editor" => {
                let note_id = req_str(&params, "note_id")?;
                self.external_editors.stop(&note_id).await?;
                Ok(Value::Null)
            }
            "list_external_editing" => to_ok(self.external_editors.list().await),

            // ======================== Public Sharing ========================
            "share_note" => {
                let note_id = req_str(&params, "note_id")?;
                let expires_in_secs = params.get("expires_in_secs").and_then(Value::as_i64);
                let nid = parse_id(&note_id)?;
                let settings = self.store.get_settings().map_err(|e| e.to_string())?;
                if settings.server_url.trim().is_empty() || settings.auth_token.trim().is_empty() {
                    return Err("尚未登录同步服务器，无法发布公开分享".to_string());
                }
                let note = self
                    .store
                    .get_note(nid)
                    .map_err(|e| e.to_string())?
                    .ok_or_else(|| "笔记不存在".to_string())?;
                let mut resources = Vec::new();
                for res_id in extract_joplin_link_ids(&note.body) {
                    if let Ok(Some((res, bytes))) = self.store.read_resource_blob(res_id) {
                        resources.push(SharedResourceUpload {
                            id: res.id,
                            filename: res.filename,
                            mime: res.mime,
                            data_base64: STANDARD.encode(bytes),
                        });
                    }
                }
                let client = SyncClient::new(&settings.server_url, &settings.auth_token)
                    .map_err(|e| e.to_string())?;
                let share = client
                    .create_share(&CreateShareRequest {
                        note_id: note.id,
                        title: note.title,
                        body_md: note.body,
                        expires_in_secs,
                        resources,
                    })
                    .await
                    .map_err(|e| e.to_string())?;
                to_ok(share)
            }
            "list_note_shares" => {
                let settings = self.store.get_settings().map_err(|e| e.to_string())?;
                if settings.server_url.trim().is_empty() || settings.auth_token.trim().is_empty() {
                    return Ok(json!([]));
                }
                let nid = parse_opt_id(opt_str(&params, "note_id"))?;
                let client = SyncClient::new(&settings.server_url, &settings.auth_token)
                    .map_err(|e| e.to_string())?;
                let shares = client.list_shares(nid).await.map_err(|e| e.to_string())?;
                to_ok(shares)
            }
            "unshare_note" => {
                let share_id = req_str(&params, "share_id")?;
                let settings = self.store.get_settings().map_err(|e| e.to_string())?;
                if settings.server_url.trim().is_empty() || settings.auth_token.trim().is_empty() {
                    return Err("尚未登录同步服务器".to_string());
                }
                let client = SyncClient::new(&settings.server_url, &settings.auth_token)
                    .map_err(|e| e.to_string())?;
                client
                    .delete_share(&share_id)
                    .await
                    .map_err(|e| e.to_string())?;
                Ok(Value::Null)
            }

            other => Err(format!("未知命令: {other}")),
        }
    }
}

fn generate_clipper_token() -> String {
    let mut bytes = [0u8; 24];
    rand::rngs::OsRng.fill_bytes(&mut bytes);
    hex::encode(bytes)
}

fn ensure_clipper_token(store: &Store) -> AppSettings {
    let mut settings = store.get_settings().unwrap_or_default();
    if settings.clipper_token.trim().is_empty() {
        settings.clipper_token = generate_clipper_token();
        let _ = store.set_settings(&settings);
    }
    if settings.clipper_port == 0 {
        settings.clipper_port = 41184;
        let _ = store.set_settings(&settings);
    }
    settings
}

fn read_userstyle_css(data_dir: &Path) -> String {
    std::fs::read_to_string(data_dir.join("userstyle.css")).unwrap_or_default()
}

fn run_local_jex_backup(
    store: &Store,
    data_dir: &Path,
    override_dir: Option<&str>,
) -> Result<(PathBuf, u64, usize), String> {
    let mut settings = store.get_settings().unwrap_or_default();
    let target_dir = override_dir
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .map(PathBuf::from)
        .or_else(|| {
            let configured = settings.backup_dir.trim();
            if configured.is_empty() {
                None
            } else {
                Some(PathBuf::from(configured))
            }
        })
        .unwrap_or_else(|| data_dir.join("backups"));

    std::fs::create_dir_all(&target_dir).map_err(|e| format!("无法创建备份目录: {e}"))?;
    let stamp = format_utc_stamp();
    let filename = format!("jotlite-backup-{stamp}.jex");
    let out_path = target_dir.join(filename);
    export_jex(store, &out_path, ExportScope::All).map_err(|e| e.to_string())?;
    let size_bytes = std::fs::metadata(&out_path).map(|m| m.len()).unwrap_or(0);

    // Prune oldest `jotlite-backup-*.jex` files exceeding `backup_keep_count`
    let keep = (settings.backup_keep_count.max(1)) as usize;
    let mut backups: Vec<(std::time::SystemTime, PathBuf)> = Vec::new();
    if let Ok(entries) = std::fs::read_dir(&target_dir) {
        for entry in entries.flatten() {
            let p = entry.path();
            let name = p.file_name().and_then(|s| s.to_str()).unwrap_or_default();
            if name.starts_with("jotlite-backup-") && name.ends_with(".jex") {
                let mtime = entry
                    .metadata()
                    .and_then(|m| m.modified())
                    .unwrap_or(std::time::UNIX_EPOCH);
                backups.push((mtime, p));
            }
        }
    }
    backups.sort_by_key(|a| std::cmp::Reverse(a.0)); // newest first
    let mut pruned = 0usize;
    for (_, old_path) in backups.into_iter().skip(keep) {
        if std::fs::remove_file(old_path).is_ok() {
            pruned += 1;
        }
    }

    settings.backup_last_run_ms = current_unix_ms();
    let _ = store.set_settings(&settings);
    Ok((out_path, size_bytes, pruned))
}

fn current_unix_ms() -> i64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_millis() as i64)
        .unwrap_or(0)
}

fn format_utc_stamp() -> String {
    let secs = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs() as i64)
        .unwrap_or(0);
    let days = secs.div_euclid(86_400);
    let rem = secs.rem_euclid(86_400);
    let hh = rem / 3600;
    let mm = (rem % 3600) / 60;
    let ss = rem % 60;
    // Howard Hinnant civil-from-days algorithm
    let z = days + 719_468;
    let era = if z >= 0 { z } else { z - 146_096 } / 146_097;
    let doe = (z - era * 146_097) as u64;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let y = (yoe as i64) + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let year = if m <= 2 { y + 1 } else { y };
    format!("{year:04}{m:02}{d:02}-{hh:02}{mm:02}{ss:02}")
}

fn sanitize_template_name(raw: &str) -> String {
    let trimmed = raw
        .trim()
        .strip_suffix(".md")
        .or_else(|| raw.trim().strip_suffix(".MD"))
        .unwrap_or(raw.trim());
    let cleaned: String = trimmed
        .chars()
        .map(|c| match c {
            '/' | '\\' | ':' | '*' | '?' | '"' | '<' | '>' | '|' => '_',
            _ => c,
        })
        .collect();
    cleaned.trim().trim_matches('.').to_string()
}

fn parse_id(raw: &str) -> Result<JotId, String> {
    JotId::from_str(raw.trim()).map_err(|e| e.to_string())
}

fn parse_opt_id(raw: Option<String>) -> Result<Option<JotId>, String> {
    match raw {
        Some(s) if !s.trim().is_empty() => Ok(Some(parse_id(&s)?)),
        _ => Ok(None),
    }
}

fn parse_export_scope(
    folder_id: Option<String>,
    note_id: Option<String>,
) -> Result<ExportScope, String> {
    if let Some(nid) = parse_opt_id(note_id)? {
        return Ok(ExportScope::Note(nid));
    }
    if let Some(fid) = parse_opt_id(folder_id)? {
        return Ok(ExportScope::Folder(fid));
    }
    Ok(ExportScope::All)
}

fn req_str(params: &Value, key: &str) -> Result<String, String> {
    params
        .get(key)
        .and_then(Value::as_str)
        .map(ToString::to_string)
        .ok_or_else(|| format!("缺少字符串参数: {key}"))
}

fn opt_str(params: &Value, key: &str) -> Option<String> {
    params
        .get(key)
        .and_then(Value::as_str)
        .map(ToString::to_string)
}

fn from_val<T: for<'de> Deserialize<'de>>(val: Value) -> Result<T, String> {
    serde_json::from_value(val).map_err(|e| format!("参数解析失败: {e}"))
}

fn from_val_or_default<T: for<'de> Deserialize<'de> + Default>(val: Value) -> Result<T, String> {
    if val.is_null() {
        Ok(T::default())
    } else {
        from_val(val)
    }
}

fn to_ok<T: Serialize>(v: T) -> Result<Value, String> {
    serde_json::to_value(v).map_err(|e| e.to_string())
}

fn to_val<T: Serialize, E: std::fmt::Display>(res: Result<T, E>) -> Result<Value, String> {
    match res {
        Ok(v) => to_ok(v),
        Err(e) => Err(e.to_string()),
    }
}

pub fn open_path_in_os(path: &Path) -> Result<(), String> {
    let path_str = path.to_string_lossy().to_string();
    #[cfg(target_os = "windows")]
    {
        std::process::Command::new("cmd")
            .args(["/C", "start", "", &path_str])
            .spawn()
            .map_err(|e| format!("无法打开路径: {e}"))?;
        Ok(())
    }
    #[cfg(target_os = "macos")]
    {
        std::process::Command::new("open")
            .arg(&path_str)
            .spawn()
            .map_err(|e| format!("无法打开路径: {e}"))?;
        Ok(())
    }
    #[cfg(all(unix, not(target_os = "macos"), not(target_os = "android")))]
    {
        std::process::Command::new("xdg-open")
            .arg(&path_str)
            .spawn()
            .map_err(|e| format!("无法打开路径: {e}"))?;
        Ok(())
    }
    #[cfg(any(target_os = "android", target_os = "ios"))]
    {
        let _ = path_str;
        Err("移动端暂不支持直接打开本地路径".to_string())
    }
}

pub fn open_url_in_os(url: &str) -> Result<(), String> {
    let trimmed = url.trim();
    if !trimmed.starts_with("http://") && !trimmed.starts_with("https://") {
        return Err("仅允许打开 http/https 链接".to_string());
    }
    #[cfg(target_os = "windows")]
    {
        std::process::Command::new("rundll32")
            .args(["url.dll,FileProtocolHandler", trimmed])
            .spawn()
            .map_err(|e| format!("无法打开浏览器: {e}"))?;
        Ok(())
    }
    #[cfg(target_os = "macos")]
    {
        std::process::Command::new("open")
            .arg(trimmed)
            .spawn()
            .map_err(|e| format!("无法打开浏览器: {e}"))?;
        Ok(())
    }
    #[cfg(all(unix, not(target_os = "macos"), not(target_os = "android")))]
    {
        std::process::Command::new("xdg-open")
            .arg(trimmed)
            .spawn()
            .map_err(|e| format!("无法打开浏览器: {e}"))?;
        Ok(())
    }
    #[cfg(any(target_os = "android", target_os = "ios"))]
    {
        Err("mobile_use_window_open".to_string())
    }
}

fn seed_welcome_if_empty(store: &Store) {
    if let Ok(folders) = store.list_folders() {
        if folders.is_empty() {
            if let Ok(folder) = store.create_folder("默认笔记本", None) {
                let welcome_body = r#"# 欢迎使用 JotLite 原生桌面版

JotLite 是一款面向极低内存与高响应设计的开源笔记工具（纯原生 Qt 6 + Rust 核心，无 WebView 常驻）：

- **Rust 核心**：SQLite + FTS5 全文检索（支持中文短词与长词）
- **双模式编辑**：支持 Markdown 分屏源码高亮与原生所见即所得（WYSIWYG）富文本编辑
- **附件与图片**：支持剪贴板粘贴、拖拽上传与自动增量同步
- **标签、待办、回收站与冲突处理**：对标 Joplin 日常工作流
- **无缝迁移**：支持 10 种格式导入（JEX / Joplin SQLite / Obsidian / Evernote / Markdown / HTML / TXT）与 7 种格式导出

## 快速试一试

- [x] 支持 GFM 任务列表、表格、==高亮==、++下划线++ 与 ~~删除线~~
- [ ] 直接在编辑器里粘贴或拖入一张图片试试
- [ ] 点击「工具 → 选项」配置 `jot-server` 或 WebDAV 同步
"#;
                let _ = store.create_note(Some(folder.id), "欢迎使用 JotLite", welcome_body);
            }
        }
    }
}

/// Distinguishes omitted JSON field (`None`) from explicit `null` (`Some(None)`) or value (`Some(Some(v))`).
fn deserialize_double_opt<'de, T, D>(deserializer: D) -> Result<Option<Option<T>>, D::Error>
where
    T: Deserialize<'de>,
    D: serde::Deserializer<'de>,
{
    Option::<T>::deserialize(deserializer).map(Some)
}

#[cfg(test)]
mod tests {
    use super::*;
    use tempfile::tempdir;

    #[tokio::test]
    async fn runtime_dispatch_crud_and_html_roundtrip() {
        let dir = tempdir().unwrap();
        let rt = JotRuntime::open(dir.path(), Arc::new(NoopEventSink)).unwrap();

        let folders = rt.dispatch_json("list_folders", json!({})).await.unwrap();
        assert_eq!(folders.as_array().unwrap().len(), 1);

        let created = rt
            .dispatch_json(
                "create_note",
                json!({ "title": "Native Note", "body": "Hello **Qt**" }),
            )
            .await
            .unwrap();
        let note_id = created["id"].as_str().unwrap().to_string();

        let rendered = rt
            .dispatch_json(
                "render_markdown_cmd",
                json!({ "markdown": "Hello **Qt** ==mark==" }),
            )
            .await
            .unwrap();
        assert!(rendered["html"]
            .as_str()
            .unwrap()
            .contains("<strong>Qt</strong>"));

        let md = rt
            .dispatch_json(
                "html_to_markdown",
                json!({ "html": "<p><span style=\"font-weight:700;\">Bold</span></p>" }),
            )
            .await
            .unwrap();
        assert_eq!(md.as_str().unwrap(), "**Bold**");

        let hits = rt
            .dispatch_json("search", json!({ "query": "Native" }))
            .await
            .unwrap();
        assert_eq!(hits.as_array().unwrap().len(), 1);

        // Verify duplicate_note copies content and tags, and todo_due can be set & cleared with explicit null
        let _ = rt
            .dispatch_json(
                "add_tag_to_note",
                json!({ "note_id": note_id, "title": "dup-tag" }),
            )
            .await
            .unwrap();
        let _ = rt
            .dispatch_json(
                "save_note",
                json!({ "id": note_id, "is_todo": true, "todo_due": 1_800_000_000_000i64 }),
            )
            .await
            .unwrap();
        let dup = rt
            .dispatch_json("duplicate_note", json!({ "id": note_id }))
            .await
            .unwrap();
        let dup_id = dup["id"].as_str().unwrap().to_string();
        assert_ne!(dup_id, note_id);
        assert_eq!(dup["title"].as_str().unwrap(), "Native Note");
        assert_eq!(dup["todo_due"].as_i64(), Some(1_800_000_000_000));
        let dup_tags = rt
            .dispatch_json("get_note_tags", json!({ "note_id": dup_id }))
            .await
            .unwrap();
        assert_eq!(dup_tags.as_array().unwrap().len(), 1);

        let cleared = rt
            .dispatch_json("save_note", json!({ "id": dup_id, "todo_due": null }))
            .await
            .unwrap();
        assert!(cleared["todo_due"].is_null());

        let _ = rt
            .dispatch_json("trash_note", json!({ "id": note_id }))
            .await
            .unwrap();
        let trash_cnt = rt.dispatch_json("trash_count", json!({})).await.unwrap();
        assert_eq!(trash_cnt.as_u64().unwrap(), 1);
    }
}
