//! Tauri 2 command bridge and background sync scheduler delegating all logic to `jot-core`.

#[cfg(not(any(target_os = "android", target_os = "ios")))]
mod clipper;
#[cfg(not(any(target_os = "android", target_os = "ios")))]
mod desktop_sys;

use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::str::FromStr;
use std::sync::Arc;
use std::time::Duration;

use base64::engine::general_purpose::STANDARD;
use base64::Engine;
use jot_core::{
    export_all_markdown, export_all_markdown_frontmatter, export_html_dir, export_html_file,
    export_jex, export_note_markdown, export_note_markdown_frontmatter, export_raw_dir,
    import_enex, import_html, import_jex, import_joplin_database, import_markdown,
    import_markdown_frontmatter, import_obsidian_vault, import_raw_dir, import_txt,
    render_markdown_with_options, AppSettings, ExportScope, NetOptions, NoteUpdate,
    RenderedMarkdown, ResourceUsage, Store, SyncClient, SyncDiagnostics, SyncProgress, SyncReport,
    WebDavSyncClient,
};
use jot_model::{
    extract_joplin_link_ids, AuthProvidersResponse, CreateShareRequest, E2eeStatus, ExportReport,
    Folder, FolderSummary, ImportReport, JotId, Note, NoteSort, NoteSummary, OidcPollResponse,
    OidcStartResponse, Resource, Revision, RevisionSummary, SearchHit, ShareInfo,
    SharedResourceUpload, Tag, TagSummary, TrashedNoteSummary,
};
use rand::RngCore;
use serde::{Deserialize, Serialize};
use tauri::{AppHandle, Emitter, Manager, State};
use tokio::sync::{Mutex as AsyncMutex, Notify};
use tracing::{error, info, warn};

const EDIT_SYNC_DEBOUNCE_SECS: u64 = 10;
const MAX_BACKOFF_SECS: u64 = 1800;

#[cfg(any(target_os = "android", target_os = "ios"))]
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ClipperStatus {
    pub enabled: bool,
    pub running: bool,
    pub port: u16,
    pub error: Option<String>,
}

#[cfg(not(any(target_os = "android", target_os = "ios")))]
use clipper::{ClipperController, ClipperStatus};

struct DesktopState {
    store: Arc<Store>,
    data_dir: PathBuf,
    sync_lock: Arc<AsyncMutex<()>>,
    edit_notify: Arc<Notify>,
    #[cfg(not(any(target_os = "android", target_os = "ios")))]
    clipper: Arc<ClipperController>,
    #[cfg(not(any(target_os = "android", target_os = "ios")))]
    external_watchers: Arc<AsyncMutex<HashMap<String, tauri::async_runtime::JoinHandle<()>>>>,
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

fn parse_id(raw: &str) -> Result<JotId, String> {
    JotId::from_str(raw).map_err(|e| e.to_string())
}

fn parse_opt_id(raw: Option<String>) -> Result<Option<JotId>, String> {
    match raw {
        Some(s) if !s.trim().is_empty() => Ok(Some(parse_id(&s)?)),
        _ => Ok(None),
    }
}

// ============================================================================
// Folders
// ============================================================================

#[tauri::command]
fn list_folders(state: State<'_, DesktopState>) -> Result<Vec<FolderSummary>, String> {
    state.store.list_folders().map_err(|e| e.to_string())
}

#[tauri::command]
fn create_folder(
    state: State<'_, DesktopState>,
    title: String,
    parent_id: Option<String>,
) -> Result<Folder, String> {
    let parent = parse_opt_id(parent_id)?;
    let folder = state
        .store
        .create_folder(title, parent)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(folder)
}

#[tauri::command]
fn update_folder(
    state: State<'_, DesktopState>,
    id: String,
    title: Option<String>,
    parent_id: Option<Option<String>>,
) -> Result<Folder, String> {
    let fid = parse_id(&id)?;
    let parsed_parent = match parent_id {
        Some(opt) => Some(parse_opt_id(opt)?),
        None => None,
    };
    let folder = state
        .store
        .update_folder(fid, title, parsed_parent)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(folder)
}

#[tauri::command]
fn delete_folder(state: State<'_, DesktopState>, id: String) -> Result<(), String> {
    let fid = parse_id(&id)?;
    state.store.delete_folder(fid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(())
}

#[tauri::command]
fn trash_folder(state: State<'_, DesktopState>, id: String) -> Result<(), String> {
    let fid = parse_id(&id)?;
    state.store.trash_folder(fid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(())
}

// ============================================================================
// Notes & Todos
// ============================================================================

#[tauri::command]
fn list_notes(
    state: State<'_, DesktopState>,
    folder_id: Option<String>,
    sort: Option<NoteSort>,
    offset: Option<usize>,
    limit: Option<usize>,
) -> Result<Vec<NoteSummary>, String> {
    let fid = parse_opt_id(folder_id)?;
    state
        .store
        .list_notes(
            fid,
            sort.unwrap_or_default(),
            offset.unwrap_or(0),
            limit.unwrap_or(500),
        )
        .map_err(|e| e.to_string())
}

#[tauri::command]
fn get_note(state: State<'_, DesktopState>, id: String) -> Result<Option<Note>, String> {
    let nid = parse_id(&id)?;
    state.store.get_note(nid).map_err(|e| e.to_string())
}

#[tauri::command]
fn create_note(
    state: State<'_, DesktopState>,
    parent_id: Option<String>,
    title: String,
    body: String,
) -> Result<Note, String> {
    let pid = parse_opt_id(parent_id)?;
    let note = state
        .store
        .create_note(pid, title, body)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(note)
}

#[tauri::command]
fn create_todo(
    state: State<'_, DesktopState>,
    parent_id: Option<String>,
    title: String,
    body: String,
    todo_due: Option<i64>,
) -> Result<Note, String> {
    let pid = parse_opt_id(parent_id)?;
    let note = state
        .store
        .create_todo(pid, title, body, todo_due)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(note)
}

#[tauri::command]
fn toggle_todo_completed(state: State<'_, DesktopState>, id: String) -> Result<Note, String> {
    let nid = parse_id(&id)?;
    let note = state
        .store
        .toggle_todo_completed(nid)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(note)
}

#[tauri::command]
fn list_todos(
    state: State<'_, DesktopState>,
    include_completed: Option<bool>,
    sort: Option<NoteSort>,
    offset: Option<usize>,
    limit: Option<usize>,
) -> Result<Vec<NoteSummary>, String> {
    state
        .store
        .list_todos(
            include_completed.unwrap_or(true),
            sort.unwrap_or_default(),
            offset.unwrap_or(0),
            limit.unwrap_or(500),
        )
        .map_err(|e| e.to_string())
}

#[tauri::command]
fn open_todo_count(state: State<'_, DesktopState>) -> Result<usize, String> {
    state.store.open_todo_count().map_err(|e| e.to_string())
}

#[derive(Debug, Deserialize)]
struct SaveNotePayload {
    id: String,
    parent_id: Option<Option<String>>,
    title: Option<String>,
    body: Option<String>,
    is_todo: Option<bool>,
    todo_due: Option<Option<i64>>,
    todo_completed: Option<Option<i64>>,
}

#[tauri::command]
fn save_note(state: State<'_, DesktopState>, payload: SaveNotePayload) -> Result<Note, String> {
    let nid = parse_id(&payload.id)?;
    let parsed_parent = match payload.parent_id {
        Some(opt) => Some(parse_opt_id(opt)?),
        None => None,
    };
    let note = state
        .store
        .update_note(
            nid,
            NoteUpdate {
                parent_id: parsed_parent,
                title: payload.title,
                body: payload.body,
                is_todo: payload.is_todo,
                todo_due: payload.todo_due,
                todo_completed: payload.todo_completed,
            },
        )
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(note)
}

#[tauri::command]
fn delete_note(state: State<'_, DesktopState>, id: String) -> Result<(), String> {
    let nid = parse_id(&id)?;
    state.store.delete_note(nid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(())
}

// ============================================================================
// Trash & Conflicts
// ============================================================================

#[tauri::command]
fn trash_note(state: State<'_, DesktopState>, id: String) -> Result<(), String> {
    let nid = parse_id(&id)?;
    state.store.trash_note(nid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(())
}

#[tauri::command]
fn restore_note(state: State<'_, DesktopState>, id: String) -> Result<Note, String> {
    let nid = parse_id(&id)?;
    let note = state.store.restore_note(nid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(note)
}

#[tauri::command]
fn purge_note(state: State<'_, DesktopState>, id: String) -> Result<(), String> {
    let nid = parse_id(&id)?;
    state.store.purge_note(nid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(())
}

#[tauri::command]
fn empty_trash(state: State<'_, DesktopState>) -> Result<usize, String> {
    let purged = state.store.empty_trash().map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(purged)
}

#[tauri::command]
fn list_trashed_notes(
    state: State<'_, DesktopState>,
    offset: Option<usize>,
    limit: Option<usize>,
) -> Result<Vec<TrashedNoteSummary>, String> {
    state
        .store
        .list_trashed_notes(offset.unwrap_or(0), limit.unwrap_or(500))
        .map_err(|e| e.to_string())
}

#[tauri::command]
fn trash_count(state: State<'_, DesktopState>) -> Result<usize, String> {
    state.store.trash_count().map_err(|e| e.to_string())
}

#[tauri::command]
fn list_conflict_notes(
    state: State<'_, DesktopState>,
    offset: Option<usize>,
    limit: Option<usize>,
) -> Result<Vec<NoteSummary>, String> {
    state
        .store
        .list_conflict_notes(offset.unwrap_or(0), limit.unwrap_or(500))
        .map_err(|e| e.to_string())
}

#[tauri::command]
fn conflict_count(state: State<'_, DesktopState>) -> Result<usize, String> {
    state.store.conflict_count().map_err(|e| e.to_string())
}

#[tauri::command]
fn resolve_conflict(
    state: State<'_, DesktopState>,
    id: String,
    target_folder_id: Option<String>,
) -> Result<Note, String> {
    let nid = parse_id(&id)?;
    let target = parse_opt_id(target_folder_id)?;
    let note = state
        .store
        .resolve_conflict(nid, target)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(note)
}

// ============================================================================
// Tags
// ============================================================================

#[tauri::command]
fn list_tags(state: State<'_, DesktopState>) -> Result<Vec<TagSummary>, String> {
    state.store.list_tags().map_err(|e| e.to_string())
}

#[tauri::command]
fn rename_tag(state: State<'_, DesktopState>, id: String, title: String) -> Result<Tag, String> {
    let tid = parse_id(&id)?;
    let tag = state
        .store
        .rename_tag(tid, title)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(tag)
}

#[tauri::command]
fn delete_tag(state: State<'_, DesktopState>, id: String) -> Result<(), String> {
    let tid = parse_id(&id)?;
    state.store.delete_tag(tid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(())
}

#[tauri::command]
fn get_note_tags(state: State<'_, DesktopState>, note_id: String) -> Result<Vec<Tag>, String> {
    let nid = parse_id(&note_id)?;
    state.store.get_note_tags(nid).map_err(|e| e.to_string())
}

#[tauri::command]
fn add_tag_to_note(
    state: State<'_, DesktopState>,
    note_id: String,
    tag_title: String,
) -> Result<Tag, String> {
    let nid = parse_id(&note_id)?;
    let tag = state
        .store
        .add_tag_to_note(nid, &tag_title)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(tag)
}

#[tauri::command]
fn remove_tag_from_note(
    state: State<'_, DesktopState>,
    note_id: String,
    tag_id: String,
) -> Result<(), String> {
    let nid = parse_id(&note_id)?;
    let tid = parse_id(&tag_id)?;
    state
        .store
        .remove_tag_from_note(nid, tid)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(())
}

#[tauri::command]
fn list_notes_by_tag(
    state: State<'_, DesktopState>,
    tag_id: String,
    sort: Option<NoteSort>,
    offset: Option<usize>,
    limit: Option<usize>,
) -> Result<Vec<NoteSummary>, String> {
    let tid = parse_id(&tag_id)?;
    state
        .store
        .list_notes_by_tag(
            tid,
            sort.unwrap_or_default(),
            offset.unwrap_or(0),
            limit.unwrap_or(500),
        )
        .map_err(|e| e.to_string())
}

// ============================================================================
// Resources (Attachments / Images)
// ============================================================================

#[tauri::command]
fn attach_bytes(
    state: State<'_, DesktopState>,
    filename: String,
    mime: String,
    data: Vec<u8>,
) -> Result<Resource, String> {
    let res = state
        .store
        .create_resource(&filename, &mime, &data)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(res)
}

#[tauri::command]
fn attach_file_path(state: State<'_, DesktopState>, path: String) -> Result<Resource, String> {
    let p = Path::new(&path);
    let data = std::fs::read(p).map_err(|e| format!("failed to read {}: {e}", p.display()))?;
    let filename = p
        .file_name()
        .and_then(|s| s.to_str())
        .unwrap_or("attachment")
        .to_string();
    let res = state
        .store
        .create_resource(&filename, "", &data)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(res)
}

#[derive(Debug, Serialize)]
struct ResourceBlobDto {
    id: JotId,
    filename: String,
    mime: String,
    data: Vec<u8>,
}

#[tauri::command]
fn read_resource_blob(
    state: State<'_, DesktopState>,
    id: String,
) -> Result<Option<ResourceBlobDto>, String> {
    let rid = parse_id(&id)?;
    match state
        .store
        .read_resource_blob(rid)
        .map_err(|e| e.to_string())?
    {
        Some((res, data)) => Ok(Some(ResourceBlobDto {
            id: res.id,
            filename: res.filename,
            mime: res.mime,
            data,
        })),
        None => Ok(None),
    }
}

#[tauri::command]
fn save_resource_as(
    state: State<'_, DesktopState>,
    id: String,
    target_path: String,
) -> Result<(), String> {
    let rid = parse_id(&id)?;
    let Some((_, data)) = state
        .store
        .read_resource_blob(rid)
        .map_err(|e| e.to_string())?
    else {
        return Err("attachment blob not found".to_string());
    };
    std::fs::write(&target_path, data).map_err(|e| e.to_string())?;
    Ok(())
}

// ============================================================================
// Import / Export (Joplin JEX, Joplin SQLite DB, Markdown Export)
// ============================================================================

#[tauri::command]
fn import_jex_cmd(state: State<'_, DesktopState>, path: String) -> Result<ImportReport, String> {
    let report = import_jex(&state.store, &path).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(report)
}

#[tauri::command]
fn import_joplin_db_cmd(
    state: State<'_, DesktopState>,
    path: String,
) -> Result<ImportReport, String> {
    let report = import_joplin_database(&state.store, &path).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(report)
}

#[tauri::command]
fn export_note_md_cmd(
    state: State<'_, DesktopState>,
    note_id: String,
    output_dir: String,
) -> Result<ExportReport, String> {
    let nid = parse_id(&note_id)?;
    export_note_markdown(&state.store, nid, &output_dir).map_err(|e| e.to_string())
}

#[tauri::command]
fn export_all_md_cmd(
    state: State<'_, DesktopState>,
    output_dir: String,
    folder_id: Option<String>,
) -> Result<ExportReport, String> {
    let fid = parse_opt_id(folder_id)?;
    export_all_markdown(&state.store, &output_dir, fid).map_err(|e| e.to_string())
}

#[tauri::command]
fn import_raw_dir_cmd(
    state: State<'_, DesktopState>,
    path: String,
) -> Result<ImportReport, String> {
    let report = import_raw_dir(&state.store, &path).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(report)
}

#[tauri::command]
fn import_markdown_cmd(
    state: State<'_, DesktopState>,
    path: String,
    folder_id: Option<String>,
) -> Result<ImportReport, String> {
    let fid = parse_opt_id(folder_id)?;
    let report = import_markdown(&state.store, &path, fid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(report)
}

#[tauri::command]
fn import_markdown_frontmatter_cmd(
    state: State<'_, DesktopState>,
    path: String,
    folder_id: Option<String>,
) -> Result<ImportReport, String> {
    let fid = parse_opt_id(folder_id)?;
    let report =
        import_markdown_frontmatter(&state.store, &path, fid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(report)
}

#[tauri::command]
fn import_obsidian_vault_cmd(
    state: State<'_, DesktopState>,
    path: String,
    folder_id: Option<String>,
) -> Result<ImportReport, String> {
    let fid = parse_opt_id(folder_id)?;
    let report = import_obsidian_vault(&state.store, &path, fid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(report)
}

#[tauri::command]
fn import_enex_cmd(
    state: State<'_, DesktopState>,
    path: String,
    folder_id: Option<String>,
    as_html: bool,
) -> Result<ImportReport, String> {
    let fid = parse_opt_id(folder_id)?;
    let report = import_enex(&state.store, &path, fid, as_html).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(report)
}

#[tauri::command]
fn import_html_cmd(
    state: State<'_, DesktopState>,
    path: String,
    folder_id: Option<String>,
) -> Result<ImportReport, String> {
    let fid = parse_opt_id(folder_id)?;
    let report = import_html(&state.store, &path, fid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(report)
}

#[tauri::command]
fn import_txt_cmd(
    state: State<'_, DesktopState>,
    path: String,
    folder_id: Option<String>,
) -> Result<ImportReport, String> {
    let fid = parse_opt_id(folder_id)?;
    let report = import_txt(&state.store, &path, fid).map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(report)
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

fn read_userstyle_css(data_dir: &Path) -> String {
    std::fs::read_to_string(data_dir.join("userstyle.css")).unwrap_or_default()
}

#[tauri::command]
fn export_jex_cmd(
    state: State<'_, DesktopState>,
    dest_file: String,
    folder_id: Option<String>,
    note_id: Option<String>,
) -> Result<ExportReport, String> {
    let scope = parse_export_scope(folder_id, note_id)?;
    export_jex(&state.store, &dest_file, scope).map_err(|e| e.to_string())
}

#[tauri::command]
fn export_raw_dir_cmd(
    state: State<'_, DesktopState>,
    output_dir: String,
    folder_id: Option<String>,
    note_id: Option<String>,
) -> Result<ExportReport, String> {
    let scope = parse_export_scope(folder_id, note_id)?;
    export_raw_dir(&state.store, &output_dir, scope).map_err(|e| e.to_string())
}

#[tauri::command]
fn export_note_md_frontmatter_cmd(
    state: State<'_, DesktopState>,
    note_id: String,
    output_dir: String,
) -> Result<ExportReport, String> {
    let nid = parse_id(&note_id)?;
    export_note_markdown_frontmatter(&state.store, nid, &output_dir).map_err(|e| e.to_string())
}

#[tauri::command]
fn export_all_md_frontmatter_cmd(
    state: State<'_, DesktopState>,
    output_dir: String,
    folder_id: Option<String>,
) -> Result<ExportReport, String> {
    let fid = parse_opt_id(folder_id)?;
    export_all_markdown_frontmatter(&state.store, &output_dir, fid).map_err(|e| e.to_string())
}

#[tauri::command]
fn export_html_file_cmd(
    state: State<'_, DesktopState>,
    note_id: String,
    dest_file: String,
) -> Result<ExportReport, String> {
    let nid = parse_id(&note_id)?;
    let settings = state.store.get_settings().unwrap_or_default();
    let custom_css = read_userstyle_css(&state.data_dir);
    export_html_file(
        &state.store,
        nid,
        &dest_file,
        &settings.markdown,
        &custom_css,
    )
    .map_err(|e| e.to_string())
}

#[tauri::command]
fn export_html_dir_cmd(
    state: State<'_, DesktopState>,
    output_dir: String,
    folder_id: Option<String>,
    note_id: Option<String>,
) -> Result<ExportReport, String> {
    let scope = parse_export_scope(folder_id, note_id)?;
    let settings = state.store.get_settings().unwrap_or_default();
    let custom_css = read_userstyle_css(&state.data_dir);
    export_html_dir(
        &state.store,
        &output_dir,
        scope,
        &settings.markdown,
        &custom_css,
    )
    .map_err(|e| e.to_string())
}

// ============================================================================
// Tools: Attachments Manager, Diagnostics, Custom CSS, Maintenance
// ============================================================================

#[tauri::command]
fn list_resources_with_usage(state: State<'_, DesktopState>) -> Result<Vec<ResourceUsage>, String> {
    state
        .store
        .list_resources_with_usage()
        .map_err(|e| e.to_string())
}

#[tauri::command]
fn delete_resource_cmd(state: State<'_, DesktopState>, id: String) -> Result<(), String> {
    let rid = parse_id(&id)?;
    state
        .store
        .delete_resource(rid)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(())
}

#[derive(Debug, Clone, Serialize)]
struct SyncDiagnosticsDto {
    #[serde(flatten)]
    inner: SyncDiagnostics,
    data_dir: String,
    db_size_bytes: u64,
}

#[tauri::command]
fn get_sync_diagnostics(state: State<'_, DesktopState>) -> Result<SyncDiagnosticsDto, String> {
    let inner = state.store.sync_diagnostics().map_err(|e| e.to_string())?;
    let db_size_bytes = std::fs::metadata(state.data_dir.join("jotlite.db"))
        .map(|m| m.len())
        .unwrap_or(0);
    Ok(SyncDiagnosticsDto {
        inner,
        data_dir: state.data_dir.to_string_lossy().to_string(),
        db_size_bytes,
    })
}

#[tauri::command]
fn get_app_data_dir(state: State<'_, DesktopState>) -> String {
    state.data_dir.to_string_lossy().to_string()
}

#[tauri::command]
fn open_app_data_dir(state: State<'_, DesktopState>) -> Result<(), String> {
    open_path_in_os(&state.data_dir)
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct CustomCssBundle {
    userchrome: String,
    userstyle: String,
}

#[tauri::command]
fn get_custom_css(state: State<'_, DesktopState>) -> Result<CustomCssBundle, String> {
    let userchrome =
        std::fs::read_to_string(state.data_dir.join("userchrome.css")).unwrap_or_default();
    let userstyle =
        std::fs::read_to_string(state.data_dir.join("userstyle.css")).unwrap_or_default();
    Ok(CustomCssBundle {
        userchrome,
        userstyle,
    })
}

#[tauri::command]
fn save_custom_css(
    state: State<'_, DesktopState>,
    kind: String,
    content: String,
) -> Result<(), String> {
    let filename = match kind.as_str() {
        "userchrome" => "userchrome.css",
        "userstyle" => "userstyle.css",
        _ => return Err("未知的自定义样式类型".to_string()),
    };
    std::fs::create_dir_all(&state.data_dir).map_err(|e| e.to_string())?;
    std::fs::write(state.data_dir.join(filename), content.as_bytes()).map_err(|e| e.to_string())
}

#[tauri::command]
fn open_custom_css_external(
    state: State<'_, DesktopState>,
    kind: String,
) -> Result<String, String> {
    let filename = match kind.as_str() {
        "userchrome" => "userchrome.css",
        "userstyle" => "userstyle.css",
        _ => return Err("未知的自定义样式类型".to_string()),
    };
    std::fs::create_dir_all(&state.data_dir).map_err(|e| e.to_string())?;
    let target = state.data_dir.join(filename);
    if !target.exists() {
        let header = if kind == "userchrome" {
            "/* JotLite custom UI styles (userchrome.css) */\n"
        } else {
            "/* JotLite custom rendered Markdown styles (userstyle.css) */\n"
        };
        std::fs::write(&target, header).map_err(|e| e.to_string())?;
    }
    open_path_in_os(&target)?;
    Ok(target.to_string_lossy().to_string())
}

#[tauri::command]
fn prune_revisions_now(state: State<'_, DesktopState>, days: u64) -> Result<usize, String> {
    state
        .store
        .prune_revisions(days, 200)
        .map_err(|e| e.to_string())
}

#[tauri::command]
fn prune_trash_now(state: State<'_, DesktopState>, days: u64) -> Result<usize, String> {
    state.store.prune_trash(days).map_err(|e| e.to_string())
}

#[tauri::command]
async fn check_sync_config(settings: AppSettings) -> Result<String, String> {
    let net = NetOptions::from_settings(&settings);
    match settings.effective_sync_target() {
        "webdav" => {
            let client = WebDavSyncClient::new(
                &settings.webdav_url,
                &settings.webdav_username,
                &settings.webdav_password,
                net,
            )
            .map_err(|e| e.to_string())?;
            client.check_config().await.map_err(|e| e.to_string())
        }
        "jot_server" => {
            let server_url = settings.server_url.trim();
            if server_url.is_empty() {
                return Err("请先填写服务器地址".to_string());
            }
            if settings.effective_server_auth_mode() == "oidc" {
                if settings.auth_token.trim().is_empty() {
                    return Err("请先点击“使用 OIDC / SSO 登录”完成认证".to_string());
                }
                let client = SyncClient::with_net_options(server_url, &settings.auth_token, net)
                    .map_err(|e| e.to_string())?;
                return client.check_config().await.map_err(|e| e.to_string());
            }

            // Password mode (aligned with Joplin Server): test directly with URL + email + password
            let email = settings.email.trim();
            let password = settings.server_password.as_str();
            let token = if !email.is_empty() && !password.is_empty() {
                let sess = SyncClient::login_with_net_options(server_url, email, password, &net)
                    .await
                    .map_err(|e| e.to_string())?;
                sess.token
            } else if !settings.auth_token.trim().is_empty() {
                settings.auth_token.clone()
            } else {
                return Err("请填写邮箱和密码".to_string());
            };
            let client =
                SyncClient::with_net_options(server_url, &token, net).map_err(|e| e.to_string())?;
            client.check_config().await.map_err(|e| e.to_string())
        }
        _ => Err("当前同步目标已设为“无”".to_string()),
    }
}

#[tauri::command]
async fn requeue_all_for_upload(
    app: AppHandle,
    state: State<'_, DesktopState>,
) -> Result<SyncReport, String> {
    state
        .store
        .requeue_all_for_upload()
        .map_err(|e| e.to_string())?;
    run_sync_once(&app, &state.store, &state.sync_lock).await
}

#[tauri::command]
async fn clear_local_data_for_resync(
    app: AppHandle,
    state: State<'_, DesktopState>,
) -> Result<SyncReport, String> {
    state
        .store
        .clear_local_data_for_resync()
        .map_err(|e| e.to_string())?;
    run_sync_once(&app, &state.store, &state.sync_lock).await
}

fn open_path_in_os(path: &Path) -> Result<(), String> {
    #[cfg(target_os = "windows")]
    {
        std::process::Command::new("cmd")
            .args(["/C", "start", "", &path.to_string_lossy()])
            .spawn()
            .map_err(|e| format!("无法打开路径: {e}"))?;
        Ok(())
    }
    #[cfg(target_os = "macos")]
    {
        std::process::Command::new("open")
            .arg(path)
            .spawn()
            .map_err(|e| format!("无法打开路径: {e}"))?;
        Ok(())
    }
    #[cfg(all(unix, not(target_os = "macos"), not(target_os = "android")))]
    {
        std::process::Command::new("xdg-open")
            .arg(path)
            .spawn()
            .map_err(|e| format!("无法打开路径: {e}"))?;
        Ok(())
    }
    #[cfg(any(target_os = "android", target_os = "ios"))]
    {
        let _ = path;
        Err("仅桌面端支持打开本地路径".to_string())
    }
}

// ============================================================================
// Note Revision History (P3)
// ============================================================================

#[tauri::command]
fn list_revisions(
    state: State<'_, DesktopState>,
    note_id: String,
) -> Result<Vec<RevisionSummary>, String> {
    let nid = parse_id(&note_id)?;
    state.store.list_revisions(nid).map_err(|e| e.to_string())
}

#[tauri::command]
fn get_revision(state: State<'_, DesktopState>, id: String) -> Result<Option<Revision>, String> {
    let rid = parse_id(&id)?;
    state.store.get_revision(rid).map_err(|e| e.to_string())
}

#[tauri::command]
fn create_revision_snapshot(
    state: State<'_, DesktopState>,
    note_id: String,
) -> Result<Revision, String> {
    let nid = parse_id(&note_id)?;
    let rev = state
        .store
        .create_revision_snapshot(nid)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(rev)
}

#[tauri::command]
fn restore_revision(state: State<'_, DesktopState>, id: String) -> Result<Note, String> {
    let rid = parse_id(&id)?;
    let note = state
        .store
        .restore_revision(rid)
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(note)
}

// ============================================================================
// End-to-End Encryption (P3: Argon2id + AES-256-GCM)
// ============================================================================

#[tauri::command]
fn e2ee_status(state: State<'_, DesktopState>) -> Result<E2eeStatus, String> {
    state.store.e2ee_status().map_err(|e| e.to_string())
}

#[tauri::command]
async fn enable_e2ee(
    state: State<'_, DesktopState>,
    passphrase: String,
) -> Result<E2eeStatus, String> {
    let store = state.store.clone();
    let st = tauri::async_runtime::spawn_blocking(move || store.enable_e2ee(&passphrase))
        .await
        .map_err(|e| e.to_string())?
        .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(st)
}

#[tauri::command]
async fn unlock_e2ee(
    state: State<'_, DesktopState>,
    passphrase: String,
) -> Result<E2eeStatus, String> {
    let store = state.store.clone();
    tauri::async_runtime::spawn_blocking(move || store.unlock_e2ee(&passphrase))
        .await
        .map_err(|e| e.to_string())?
        .map_err(|e| e.to_string())
}

#[tauri::command]
fn lock_e2ee(state: State<'_, DesktopState>) -> Result<E2eeStatus, String> {
    state.store.lock_e2ee().map_err(|e| e.to_string())
}

#[tauri::command]
async fn change_e2ee_passphrase(
    state: State<'_, DesktopState>,
    old_passphrase: String,
    new_passphrase: String,
) -> Result<E2eeStatus, String> {
    let store = state.store.clone();
    let st = tauri::async_runtime::spawn_blocking(move || {
        store.change_e2ee_passphrase(&old_passphrase, &new_passphrase)
    })
    .await
    .map_err(|e| e.to_string())?
    .map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(st)
}

#[tauri::command]
fn disable_e2ee(state: State<'_, DesktopState>) -> Result<E2eeStatus, String> {
    let st = state.store.disable_e2ee().map_err(|e| e.to_string())?;
    state.edit_notify.notify_one();
    Ok(st)
}

// ============================================================================
// Search, Render, Settings, Auth & Sync
// ============================================================================

#[tauri::command]
fn search(
    state: State<'_, DesktopState>,
    query: String,
    limit: Option<usize>,
) -> Result<Vec<SearchHit>, String> {
    state
        .store
        .search(&query, limit.unwrap_or(50))
        .map_err(|e| e.to_string())
}

#[tauri::command]
fn render_markdown_cmd(state: State<'_, DesktopState>, markdown: String) -> RenderedMarkdown {
    let settings = state.store.get_settings().unwrap_or_default();
    render_markdown_with_options(&markdown, &settings.markdown)
}

#[tauri::command]
fn get_settings(state: State<'_, DesktopState>) -> Result<AppSettings, String> {
    Ok(ensure_clipper_token(&state.store))
}

#[tauri::command]
async fn set_settings(
    app: AppHandle,
    state: State<'_, DesktopState>,
    mut settings: AppSettings,
) -> Result<AppSettings, String> {
    if settings.clipper_token.trim().is_empty() {
        settings.clipper_token = generate_clipper_token();
    }
    if settings.clipper_port < 1024 {
        settings.clipper_port = 41184;
    }
    let previous = state.store.get_settings().ok();
    if let Some(prev) = previous {
        let creds_changed = prev.server_url.trim() != settings.server_url.trim()
            || prev.email.trim() != settings.email.trim()
            || prev.server_password != settings.server_password
            || prev.effective_server_auth_mode() != settings.effective_server_auth_mode();
        if creds_changed && settings.effective_server_auth_mode() == "password" {
            // Force a fresh session acquisition with the updated credentials on next sync.
            settings.auth_token.clear();
        }
    }
    state
        .store
        .set_settings(&settings)
        .map_err(|e| e.to_string())?;

    #[cfg(not(any(target_os = "android", target_os = "ios")))]
    {
        desktop_sys::configure_tray(&app, settings.show_tray_icon);
        if let Err(err) = desktop_sys::apply_global_hotkey(&app, &settings.global_hotkey) {
            warn!(error = %err, "failed to apply global hotkey");
        }
        let _ = state
            .clipper
            .reconfigure(
                app,
                state.store.clone(),
                state.edit_notify.clone(),
                settings.clipper_enabled,
                settings.clipper_port,
            )
            .await;
    }
    #[cfg(any(target_os = "android", target_os = "ios"))]
    let _ = app;

    Ok(settings)
}

#[tauri::command]
fn clipper_status(state: State<'_, DesktopState>) -> Result<ClipperStatus, String> {
    let settings = ensure_clipper_token(&state.store);
    #[cfg(not(any(target_os = "android", target_os = "ios")))]
    {
        Ok(state
            .clipper
            .status(settings.clipper_enabled, settings.clipper_port))
    }
    #[cfg(any(target_os = "android", target_os = "ios"))]
    {
        Ok(ClipperStatus {
            enabled: false,
            running: false,
            port: settings.clipper_port,
            error: Some("Web Clipper 仅支持桌面端".to_string()),
        })
    }
}

#[tauri::command]
fn regenerate_clipper_token(state: State<'_, DesktopState>) -> Result<AppSettings, String> {
    let mut settings = ensure_clipper_token(&state.store);
    settings.clipper_token = generate_clipper_token();
    let previous = state.store.get_settings().ok();
    if let Some(prev) = previous {
        let creds_changed = prev.server_url.trim() != settings.server_url.trim()
            || prev.email.trim() != settings.email.trim()
            || prev.server_password != settings.server_password
            || prev.effective_server_auth_mode() != settings.effective_server_auth_mode();
        if creds_changed && settings.effective_server_auth_mode() == "password" {
            // Force a fresh session acquisition with the updated credentials on next sync.
            settings.auth_token.clear();
        }
    }
    state
        .store
        .set_settings(&settings)
        .map_err(|e| e.to_string())?;
    Ok(settings)
}

// ============================================================================
// Authentik / OIDC Login & External Browser Launcher (P5)
// ============================================================================

#[tauri::command]
async fn get_auth_providers(server_url: String) -> Result<AuthProvidersResponse, String> {
    SyncClient::get_auth_providers(&server_url)
        .await
        .map_err(|e| e.to_string())
}

#[tauri::command]
async fn oidc_start_login(server_url: String) -> Result<OidcStartResponse, String> {
    SyncClient::oidc_start(&server_url)
        .await
        .map_err(|e| e.to_string())
}

#[tauri::command]
async fn oidc_poll_login(
    state: State<'_, DesktopState>,
    server_url: String,
    flow_id: String,
) -> Result<OidcPollResponse, String> {
    let resp = SyncClient::oidc_poll(&server_url, &flow_id)
        .await
        .map_err(|e| e.to_string())?;

    if let OidcPollResponse::Completed { ref session } = resp {
        let mut settings = ensure_clipper_token(&state.store);
        settings.sync_target = "jot_server".to_string();
        settings.server_auth_mode = "oidc".to_string();
        settings.server_url = server_url.trim_end_matches('/').to_string();
        settings.email = session.email.clone();
        settings.auth_token = session.token.clone();
        state
            .store
            .set_settings(&settings)
            .map_err(|e| e.to_string())?;
    }

    Ok(resp)
}

#[tauri::command]
fn open_external_url(url: String) -> Result<(), String> {
    let trimmed = url.trim();
    if !(trimmed.starts_with("https://") || trimmed.starts_with("http://")) {
        return Err("仅支持打开 http:// 或 https:// 链接".to_string());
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

#[derive(Debug, Clone, Serialize)]
struct ExternalEditorUpdateEvent {
    note_id: String,
    body: String,
}

#[tauri::command]
async fn open_in_external_editor(
    app: AppHandle,
    state: State<'_, DesktopState>,
    note_id: String,
) -> Result<String, String> {
    #[cfg(any(target_os = "android", target_os = "ios"))]
    {
        let _ = (app, state, note_id);
        return Err("外部编辑器仅支持桌面端".to_string());
    }

    #[cfg(not(any(target_os = "android", target_os = "ios")))]
    {
        let nid = parse_id(&note_id)?;
        let note = state
            .store
            .get_note(nid)
            .map_err(|e| e.to_string())?
            .ok_or_else(|| "笔记不存在".to_string())?;
        let settings = state.store.get_settings().map_err(|e| e.to_string())?;

        let dir = std::env::temp_dir().join("jotlite-external");
        std::fs::create_dir_all(&dir).map_err(|e| format!("无法创建临时目录: {e}"))?;
        let file_path = dir.join(format!("{note_id}.md"));
        std::fs::write(&file_path, note.body.as_bytes())
            .map_err(|e| format!("无法写入临时文件: {e}"))?;

        let path_str = file_path.to_string_lossy().to_string();
        let custom_editor = settings.external_editor_path.trim().to_string();

        if !custom_editor.is_empty() {
            let mut cmd = std::process::Command::new(&custom_editor);
            for arg in settings.external_editor_args.split_whitespace() {
                cmd.arg(arg);
            }
            cmd.arg(&file_path)
                .spawn()
                .map_err(|e| format!("无法启动外部编辑器 ({custom_editor}): {e}"))?;
        } else {
            #[cfg(target_os = "windows")]
            {
                std::process::Command::new("cmd")
                    .args(["/C", "start", "", &path_str])
                    .spawn()
                    .map_err(|e| format!("无法使用默认程序打开文件: {e}"))?;
            }
            #[cfg(target_os = "macos")]
            {
                std::process::Command::new("open")
                    .arg(&file_path)
                    .spawn()
                    .map_err(|e| format!("无法使用默认程序打开文件: {e}"))?;
            }
            #[cfg(all(unix, not(target_os = "macos"), not(target_os = "android")))]
            {
                std::process::Command::new("xdg-open")
                    .arg(&file_path)
                    .spawn()
                    .map_err(|e| format!("无法使用默认程序打开文件: {e}"))?;
            }
        }

        // Start or replace file-change watcher for this note
        let mut watchers = state.external_watchers.lock().await;
        if let Some(old) = watchers.remove(&note_id) {
            old.abort();
        }

        let store = state.store.clone();
        let edit_notify = state.edit_notify.clone();
        let watch_path = file_path.clone();
        let watch_note_id = note_id.clone();
        let mut last_body = note.body;
        let mut last_mtime = std::fs::metadata(&watch_path)
            .and_then(|m| m.modified())
            .ok();

        let handle = tauri::async_runtime::spawn(async move {
            loop {
                tokio::time::sleep(Duration::from_millis(1200)).await;
                let Ok(meta) = std::fs::metadata(&watch_path) else {
                    break;
                };
                let cur_mtime = meta.modified().ok();
                if cur_mtime == last_mtime {
                    continue;
                }
                last_mtime = cur_mtime;
                if let Ok(content) = std::fs::read_to_string(&watch_path) {
                    if content != last_body {
                        last_body = content.clone();
                        let updated = store.update_note(
                            nid,
                            NoteUpdate {
                                body: Some(content.clone()),
                                ..Default::default()
                            },
                        );
                        if updated.is_ok() {
                            edit_notify.notify_one();
                            let _ = app.emit(
                                "external-editor-updated",
                                ExternalEditorUpdateEvent {
                                    note_id: watch_note_id.clone(),
                                    body: content,
                                },
                            );
                        }
                    }
                }
            }
        });

        watchers.insert(note_id, handle);
        Ok(path_str)
    }
}

#[tauri::command]
async fn stop_external_editor(
    state: State<'_, DesktopState>,
    note_id: String,
) -> Result<(), String> {
    #[cfg(not(any(target_os = "android", target_os = "ios")))]
    {
        let mut watchers = state.external_watchers.lock().await;
        if let Some(handle) = watchers.remove(&note_id) {
            handle.abort();
        }
        let file_path = std::env::temp_dir()
            .join("jotlite-external")
            .join(format!("{note_id}.md"));
        let _ = std::fs::remove_file(file_path);
    }
    #[cfg(any(target_os = "android", target_os = "ios"))]
    let _ = (state, note_id);
    Ok(())
}

#[tauri::command]
async fn list_external_editing(state: State<'_, DesktopState>) -> Result<Vec<String>, String> {
    #[cfg(not(any(target_os = "android", target_os = "ios")))]
    {
        let watchers = state.external_watchers.lock().await;
        Ok(watchers.keys().cloned().collect())
    }
    #[cfg(any(target_os = "android", target_os = "ios"))]
    {
        let _ = state;
        Ok(Vec::new())
    }
}

// ============================================================================
// Public Note Sharing (P5)
// ============================================================================

#[tauri::command]
async fn share_note(
    state: State<'_, DesktopState>,
    note_id: String,
    expires_in_secs: Option<i64>,
) -> Result<ShareInfo, String> {
    let nid = parse_id(&note_id)?;
    let settings = state.store.get_settings().map_err(|e| e.to_string())?;
    if settings.server_url.trim().is_empty() || settings.auth_token.trim().is_empty() {
        return Err("尚未登录同步服务器，无法发布公开分享".to_string());
    }

    let note = state
        .store
        .get_note(nid)
        .map_err(|e| e.to_string())?
        .ok_or_else(|| "笔记不存在".to_string())?;

    let mut resources = Vec::new();
    for res_id in extract_joplin_link_ids(&note.body) {
        if let Ok(Some((res, bytes))) = state.store.read_resource_blob(res_id) {
            resources.push(SharedResourceUpload {
                id: res.id,
                filename: res.filename,
                mime: res.mime,
                data_base64: STANDARD.encode(bytes),
            });
        }
    }

    let client =
        SyncClient::new(&settings.server_url, &settings.auth_token).map_err(|e| e.to_string())?;
    client
        .create_share(&CreateShareRequest {
            note_id: note.id,
            title: note.title,
            body_md: note.body,
            expires_in_secs,
            resources,
        })
        .await
        .map_err(|e| e.to_string())
}

#[tauri::command]
async fn list_note_shares(
    state: State<'_, DesktopState>,
    note_id: Option<String>,
) -> Result<Vec<ShareInfo>, String> {
    let settings = state.store.get_settings().map_err(|e| e.to_string())?;
    if settings.server_url.trim().is_empty() || settings.auth_token.trim().is_empty() {
        return Ok(Vec::new());
    }
    let nid = parse_opt_id(note_id)?;
    let client =
        SyncClient::new(&settings.server_url, &settings.auth_token).map_err(|e| e.to_string())?;
    client.list_shares(nid).await.map_err(|e| e.to_string())
}

#[tauri::command]
async fn unshare_note(state: State<'_, DesktopState>, share_id: String) -> Result<(), String> {
    let settings = state.store.get_settings().map_err(|e| e.to_string())?;
    if settings.server_url.trim().is_empty() || settings.auth_token.trim().is_empty() {
        return Err("尚未登录同步服务器".to_string());
    }
    let client =
        SyncClient::new(&settings.server_url, &settings.auth_token).map_err(|e| e.to_string())?;
    client
        .delete_share(&share_id)
        .await
        .map_err(|e| e.to_string())
}

#[derive(Debug, Serialize)]
struct LoginOutcome {
    email: String,
    expires_at: i64,
}

#[tauri::command]
async fn login(
    state: State<'_, DesktopState>,
    server_url: String,
    email: String,
    password: String,
) -> Result<LoginOutcome, String> {
    let sess = SyncClient::login(&server_url, &email, &password)
        .await
        .map_err(|e| e.to_string())?;

    let mut settings = state.store.get_settings().map_err(|e| e.to_string())?;
    settings.sync_target = "jot_server".to_string();
    settings.server_auth_mode = "password".to_string();
    settings.server_url = server_url.trim_end_matches('/').to_string();
    settings.email = sess.email.clone();
    settings.server_password = password;
    settings.auth_token = sess.token;
    let previous = state.store.get_settings().ok();
    if let Some(prev) = previous {
        let creds_changed = prev.server_url.trim() != settings.server_url.trim()
            || prev.email.trim() != settings.email.trim()
            || prev.server_password != settings.server_password
            || prev.effective_server_auth_mode() != settings.effective_server_auth_mode();
        if creds_changed && settings.effective_server_auth_mode() == "password" {
            // Force a fresh session acquisition with the updated credentials on next sync.
            settings.auth_token.clear();
        }
    }
    state
        .store
        .set_settings(&settings)
        .map_err(|e| e.to_string())?;

    Ok(LoginOutcome {
        email: sess.email,
        expires_at: sess.expires_at,
    })
}

#[tauri::command]
async fn logout(state: State<'_, DesktopState>) -> Result<(), String> {
    let mut settings = state.store.get_settings().map_err(|e| e.to_string())?;
    if !settings.server_url.is_empty() && !settings.auth_token.is_empty() {
        if let Ok(client) = SyncClient::new(&settings.server_url, &settings.auth_token) {
            let _ = client.logout().await;
        }
    }
    settings.auth_token.clear();
    let previous = state.store.get_settings().ok();
    if let Some(prev) = previous {
        let creds_changed = prev.server_url.trim() != settings.server_url.trim()
            || prev.email.trim() != settings.email.trim()
            || prev.server_password != settings.server_password
            || prev.effective_server_auth_mode() != settings.effective_server_auth_mode();
        if creds_changed && settings.effective_server_auth_mode() == "password" {
            // Force a fresh session acquisition with the updated credentials on next sync.
            settings.auth_token.clear();
        }
    }
    state
        .store
        .set_settings(&settings)
        .map_err(|e| e.to_string())?;
    Ok(())
}

#[tauri::command]
async fn sync_now(app: AppHandle, state: State<'_, DesktopState>) -> Result<SyncReport, String> {
    run_sync_once(&app, &state.store, &state.sync_lock).await
}

async fn run_sync_once(
    app: &AppHandle,
    store: &Arc<Store>,
    sync_lock: &Arc<AsyncMutex<()>>,
) -> Result<SyncReport, String> {
    let _guard = sync_lock.lock().await;
    let settings = store.get_settings().map_err(|e| e.to_string())?;
    let net = NetOptions::from_settings(&settings);
    let target = settings.effective_sync_target().to_string();

    let app_clone = app.clone();
    let result = match target.as_str() {
        "webdav" => {
            if settings.webdav_url.trim().is_empty() {
                return Err("尚未配置 WebDAV 地址".to_string());
            }
            let client = WebDavSyncClient::new(
                &settings.webdav_url,
                &settings.webdav_username,
                &settings.webdav_password,
                net,
            )
            .map_err(|e| e.to_string())?;
            client
                .sync(store, move |progress| {
                    let _ = app_clone.emit("sync-progress", &progress);
                })
                .await
        }
        "jot_server" => {
            let server_url = settings.server_url.trim().to_string();
            if server_url.is_empty() {
                return Err("尚未配置同步服务器地址".to_string());
            }
            let auth_mode = settings.effective_server_auth_mode().to_string();
            let can_auto_login = auth_mode == "password"
                && !settings.email.trim().is_empty()
                && !settings.server_password.is_empty();

            let mut token = settings.auth_token.clone();
            if token.trim().is_empty() {
                if can_auto_login {
                    let sess = SyncClient::login_with_net_options(
                        &server_url,
                        settings.email.trim(),
                        &settings.server_password,
                        &net,
                    )
                    .await
                    .map_err(|e| e.to_string())?;
                    token = sess.token.clone();
                    if let Ok(mut latest) = store.get_settings() {
                        latest.auth_token = sess.token;
                        let _ = store.set_settings(&latest);
                    }
                } else if auth_mode == "oidc" {
                    return Err("请先在“选项 → 同步”中使用 OIDC / SSO 登录".to_string());
                } else {
                    return Err("请在“选项 → 同步”中填写服务器邮箱和密码".to_string());
                }
            }

            let client = SyncClient::with_net_options(&server_url, &token, net.clone())
                .map_err(|e| e.to_string())?;
            let first_try = client
                .sync_once(store, {
                    let app_p = app_clone.clone();
                    move |progress| {
                        let _ = app_p.emit("sync-progress", &progress);
                    }
                })
                .await;

            // If token expired (401) in password mode, transparently renew session and retry once.
            if matches!(first_try, Err(jot_core::CoreError::Unauthorized)) && can_auto_login {
                let sess = SyncClient::login_with_net_options(
                    &server_url,
                    settings.email.trim(),
                    &settings.server_password,
                    &net,
                )
                .await
                .map_err(|e| e.to_string())?;
                if let Ok(mut latest) = store.get_settings() {
                    latest.auth_token = sess.token.clone();
                    let _ = store.set_settings(&latest);
                }
                let retry_client = SyncClient::with_net_options(&server_url, &sess.token, net)
                    .map_err(|e| e.to_string())?;
                retry_client
                    .sync_once(store, move |progress| {
                        let _ = app_clone.emit("sync-progress", &progress);
                    })
                    .await
            } else {
                first_try
            }
        }
        _ => return Err("当前未启用同步目标（请在“选项 → 同步”中配置）".to_string()),
    };

    match result {
        Ok(report) => Ok(report),
        Err(err) => {
            let msg = err.to_string();
            let _ = app.emit(
                "sync-progress",
                &SyncProgress::Failed {
                    message: msg.clone(),
                },
            );
            Err(msg)
        }
    }
}

fn spawn_background_sync(
    app: AppHandle,
    store: Arc<Store>,
    sync_lock: Arc<AsyncMutex<()>>,
    edit_notify: Arc<Notify>,
) {
    tauri::async_runtime::spawn(async move {
        let mut consecutive_failures: u32 = 0;

        loop {
            let interval_secs = store
                .get_settings()
                .map(|s| s.sync_interval_secs)
                .unwrap_or(300);

            if interval_secs == 0 {
                // Auto-sync disabled; wait for edit notification or check again later.
                tokio::select! {
                    _ = tokio::time::sleep(Duration::from_secs(60)) => continue,
                    _ = edit_notify.notified() => continue,
                }
            }
            let interval_secs = interval_secs.max(30);

            let wait_secs = if consecutive_failures == 0 {
                interval_secs
            } else {
                let backoff = 30u64.saturating_mul(1u64 << consecutive_failures.min(6));
                backoff.min(MAX_BACKOFF_SECS).min(interval_secs)
            };

            let triggered_by_edit = tokio::select! {
                _ = tokio::time::sleep(Duration::from_secs(wait_secs)) => false,
                _ = edit_notify.notified() => true,
            };

            if triggered_by_edit {
                loop {
                    tokio::select! {
                        _ = tokio::time::sleep(Duration::from_secs(EDIT_SYNC_DEBOUNCE_SECS)) => break,
                        _ = edit_notify.notified() => continue,
                    }
                }
            }

            let configured = store
                .get_settings()
                .map(|s| match s.effective_sync_target() {
                    "webdav" => !s.webdav_url.trim().is_empty(),
                    "jot_server" => {
                        !s.server_url.trim().is_empty()
                            && (!s.auth_token.trim().is_empty()
                                || (s.effective_server_auth_mode() == "password"
                                    && !s.email.trim().is_empty()
                                    && !s.server_password.is_empty()))
                    }
                    _ => false,
                })
                .unwrap_or(false);
            if !configured {
                consecutive_failures = 0;
                continue;
            }

            match run_sync_once(&app, &store, &sync_lock).await {
                Ok(report) => {
                    consecutive_failures = 0;
                    info!(
                        pushed = report.pushed,
                        pulled = report.pulled,
                        conflicts = report.conflicts,
                        "background sync succeeded"
                    );
                }
                Err(err) => {
                    consecutive_failures = consecutive_failures.saturating_add(1);
                    warn!(consecutive_failures, error = %err, "background sync failed");
                }
            }
        }
    });
}

fn seed_welcome_if_empty(store: &Store) {
    if let Ok(folders) = store.list_folders() {
        if folders.is_empty() {
            if let Ok(folder) = store.create_folder("默认笔记本", None) {
                let welcome_body = r#"# 欢迎使用 JotLite

JotLite 是一款面向低资源占用设计的开源笔记工具：

- **Rust 核心**：SQLite + FTS5 全文检索（支持中文短词与长词）
- **附件与图片**：支持剪贴板粘贴、拖拽上传与自动增量同步
- **标签、待办、回收站与冲突处理**：对标 Joplin 日常工作流
- **无缝迁移**：在「设置」里支持直接导入 Joplin `.jex` 备份或只读迁移 Joplin `database.sqlite`，以及导出 Markdown
- **按需渲染**：KaTeX 公式与 Mermaid 图表仅在笔记中出现时加载

## 快速试一试

- [x] 支持 GFM 任务列表与表格
- [ ] 直接在编辑器里粘贴或拖入一张图片试试
- [ ] 点击左下角「设置」配置 `jot-server` 同步地址或迁移 Joplin 笔记

### 公式示例

行内公式 $E = mc^2$ 与块级公式：

$$\sum_{i=1}^{n} i = \frac{n(n+1)}{2}$$

### 图表示例

```mermaid
flowchart LR
  Client[JotLite 桌面端] --> Server[jot-server]
  Server --> SQLite[(SQLite WAL)]
```
"#;
                let _ = store.create_note(Some(folder.id), "欢迎使用 JotLite", welcome_body);
            }
        }
    }
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    let _ = tracing_subscriber::fmt()
        .with_env_filter(
            tracing_subscriber::EnvFilter::try_from_default_env()
                .unwrap_or_else(|_| tracing_subscriber::EnvFilter::new("info")),
        )
        .try_init();

    let builder = tauri::Builder::default().plugin(tauri_plugin_dialog::init());
    #[cfg(not(any(target_os = "android", target_os = "ios")))]
    let builder = builder
        .plugin(tauri_plugin_global_shortcut::Builder::new().build())
        .on_window_event(|window, event| {
            if let tauri::WindowEvent::CloseRequested { api, .. } = event {
                if !desktop_sys::is_force_quit() {
                    if let Some(state) = window.app_handle().try_state::<DesktopState>() {
                        let hide_to_tray = state
                            .store
                            .get_settings()
                            .map(|s| s.show_tray_icon)
                            .unwrap_or(false);
                        if hide_to_tray {
                            api.prevent_close();
                            let _ = window.hide();
                        }
                    }
                }
            }
        });

    builder
        .setup(|app| {
            let data_dir = app
                .path()
                .app_data_dir()
                .unwrap_or_else(|_| std::path::PathBuf::from("."));
            let db_path = data_dir.join("jotlite.db");
            info!(path = %db_path.display(), "opening local JotLite database");

            let store = Arc::new(Store::open(&db_path).map_err(|e| {
                error!(error = %e, "failed to open local database");
                e
            })?);
            seed_welcome_if_empty(&store);

            let sync_lock = Arc::new(AsyncMutex::new(()));
            let edit_notify = Arc::new(Notify::new());
            let initial_settings = ensure_clipper_token(&store);

            // Background startup maintenance: prune expired trash & revisions per user settings.
            {
                let store_m = store.clone();
                let trash_auto = initial_settings.trash_auto_delete;
                let trash_ttl = initial_settings.trash_ttl_days.max(1) as u64;
                let rev_enabled = initial_settings.revision_enabled;
                let rev_ttl = initial_settings.revision_ttl_days.max(1) as u64;
                tauri::async_runtime::spawn_blocking(move || {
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

            spawn_background_sync(
                app.handle().clone(),
                store.clone(),
                sync_lock.clone(),
                edit_notify.clone(),
            );

            #[cfg(not(any(target_os = "android", target_os = "ios")))]
            let clipper = {
                desktop_sys::configure_tray(app.handle(), initial_settings.show_tray_icon);
                if initial_settings.show_tray_icon && initial_settings.start_minimized {
                    if let Some(win) = app.get_webview_window("main") {
                        let _ = win.hide();
                    }
                }
                if !initial_settings.global_hotkey.trim().is_empty() {
                    if let Err(err) = desktop_sys::apply_global_hotkey(
                        app.handle(),
                        &initial_settings.global_hotkey,
                    ) {
                        warn!(error = %err, "failed to register startup global hotkey");
                    }
                }

                let ctrl = Arc::new(ClipperController::new());
                let ctrl_bg = ctrl.clone();
                let handle = app.handle().clone();
                let store_bg = store.clone();
                let notify_bg = edit_notify.clone();
                let enabled = initial_settings.clipper_enabled;
                let port = initial_settings.clipper_port;
                tauri::async_runtime::spawn(async move {
                    let _ = ctrl_bg
                        .reconfigure(handle, store_bg, notify_bg, enabled, port)
                        .await;
                });
                ctrl
            };

            #[cfg(any(target_os = "android", target_os = "ios"))]
            let _ = initial_settings;

            app.manage(DesktopState {
                store,
                data_dir,
                sync_lock,
                edit_notify,
                #[cfg(not(any(target_os = "android", target_os = "ios")))]
                clipper,
                #[cfg(not(any(target_os = "android", target_os = "ios")))]
                external_watchers: Arc::new(AsyncMutex::new(HashMap::new())),
            });
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            list_folders,
            create_folder,
            update_folder,
            delete_folder,
            trash_folder,
            list_notes,
            get_note,
            create_note,
            create_todo,
            toggle_todo_completed,
            list_todos,
            open_todo_count,
            save_note,
            delete_note,
            trash_note,
            restore_note,
            purge_note,
            empty_trash,
            list_trashed_notes,
            trash_count,
            list_conflict_notes,
            conflict_count,
            resolve_conflict,
            list_tags,
            rename_tag,
            delete_tag,
            get_note_tags,
            add_tag_to_note,
            remove_tag_from_note,
            list_notes_by_tag,
            attach_bytes,
            attach_file_path,
            read_resource_blob,
            save_resource_as,
            import_jex_cmd,
            import_joplin_db_cmd,
            import_raw_dir_cmd,
            import_markdown_cmd,
            import_markdown_frontmatter_cmd,
            import_obsidian_vault_cmd,
            import_enex_cmd,
            import_html_cmd,
            import_txt_cmd,
            export_note_md_cmd,
            export_all_md_cmd,
            export_jex_cmd,
            export_raw_dir_cmd,
            export_note_md_frontmatter_cmd,
            export_all_md_frontmatter_cmd,
            export_html_file_cmd,
            export_html_dir_cmd,
            list_resources_with_usage,
            delete_resource_cmd,
            get_sync_diagnostics,
            get_app_data_dir,
            open_app_data_dir,
            get_custom_css,
            save_custom_css,
            open_custom_css_external,
            prune_revisions_now,
            prune_trash_now,
            check_sync_config,
            requeue_all_for_upload,
            clear_local_data_for_resync,
            list_revisions,
            get_revision,
            create_revision_snapshot,
            restore_revision,
            e2ee_status,
            enable_e2ee,
            unlock_e2ee,
            lock_e2ee,
            change_e2ee_passphrase,
            disable_e2ee,
            search,
            render_markdown_cmd,
            get_settings,
            set_settings,
            clipper_status,
            regenerate_clipper_token,
            get_auth_providers,
            oidc_start_login,
            oidc_poll_login,
            open_external_url,
            open_in_external_editor,
            stop_external_editor,
            list_external_editing,
            share_note,
            list_note_shares,
            unshare_note,
            login,
            logout,
            sync_now,
        ])
        .run(tauri::generate_context!())
        .expect("error while running JotLite");
}
