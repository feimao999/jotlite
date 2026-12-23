//! Tauri 2 command bridge and background sync scheduler delegating all logic to `jot-core`.

use std::path::Path;
use std::str::FromStr;
use std::sync::Arc;
use std::time::Duration;

use jot_core::{
    export_all_markdown, export_note_markdown, import_jex, import_joplin_database, render_markdown,
    AppSettings, NoteUpdate, RenderedMarkdown, Store, SyncClient, SyncProgress, SyncReport,
};
use jot_model::{
    E2eeStatus, ExportReport, Folder, FolderSummary, ImportReport, JotId, Note, NoteSort,
    NoteSummary, Resource, Revision, RevisionSummary, SearchHit, Tag, TagSummary,
    TrashedNoteSummary,
};
use serde::{Deserialize, Serialize};
use tauri::{AppHandle, Emitter, Manager, State};
use tokio::sync::{Mutex as AsyncMutex, Notify};
use tracing::{error, info, warn};

const EDIT_SYNC_DEBOUNCE_SECS: u64 = 10;
const MAX_BACKOFF_SECS: u64 = 1800;

struct DesktopState {
    store: Arc<Store>,
    sync_lock: Arc<AsyncMutex<()>>,
    edit_notify: Arc<Notify>,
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
fn render_markdown_cmd(markdown: String) -> RenderedMarkdown {
    render_markdown(&markdown)
}

#[tauri::command]
fn get_settings(state: State<'_, DesktopState>) -> Result<AppSettings, String> {
    state.store.get_settings().map_err(|e| e.to_string())
}

#[tauri::command]
fn set_settings(
    state: State<'_, DesktopState>,
    settings: AppSettings,
) -> Result<AppSettings, String> {
    state
        .store
        .set_settings(&settings)
        .map_err(|e| e.to_string())?;
    Ok(settings)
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
    settings.server_url = server_url.trim_end_matches('/').to_string();
    settings.email = sess.email.clone();
    settings.auth_token = sess.token;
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
    if settings.server_url.trim().is_empty() || settings.auth_token.trim().is_empty() {
        return Err("尚未配置同步服务器或登录账号".to_string());
    }

    let client =
        SyncClient::new(&settings.server_url, &settings.auth_token).map_err(|e| e.to_string())?;

    let app_clone = app.clone();
    let result = client
        .sync_once(store, move |progress| {
            let _ = app_clone.emit("sync-progress", &progress);
        })
        .await;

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
                .map(|s| s.sync_interval_secs.max(30))
                .unwrap_or(300);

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
                .map(|s| !s.server_url.trim().is_empty() && !s.auth_token.trim().is_empty())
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

    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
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

            spawn_background_sync(
                app.handle().clone(),
                store.clone(),
                sync_lock.clone(),
                edit_notify.clone(),
            );

            app.manage(DesktopState {
                store,
                sync_lock,
                edit_notify,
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
            export_note_md_cmd,
            export_all_md_cmd,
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
            login,
            logout,
            sync_now,
        ])
        .run(tauri::generate_context!())
        .expect("error while running JotLite");
}
