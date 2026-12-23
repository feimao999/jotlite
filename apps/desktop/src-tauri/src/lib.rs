//! Tauri 2 command bridge and background sync scheduler delegating all logic to `jot-core`.

use std::str::FromStr;
use std::sync::Arc;
use std::time::Duration;

use jot_core::{
    render_markdown, AppSettings, NoteUpdate, RenderedMarkdown, Store, SyncClient, SyncProgress,
    SyncReport,
};
use jot_model::{Folder, FolderSummary, JotId, Note, NoteSort, NoteSummary, SearchHit};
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
            limit.unwrap_or(200),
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
                // Debounce rapid edits for 10 seconds before pushing.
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
- **增量同步**：基于游标与 `If-Match` 乐观并发的轻量同步引擎
- **按需渲染**：KaTeX 公式与 Mermaid 图表仅在笔记中出现时加载

## 快速试一试

- [x] 支持 GFM 任务列表与表格
- [ ] 点击左下角「设置」配置 `jot-server` 同步地址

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
    tracing_subscriber::fmt()
        .with_env_filter(
            tracing_subscriber::EnvFilter::try_from_default_env()
                .unwrap_or_else(|_| tracing_subscriber::EnvFilter::new("info")),
        )
        .init();

    tauri::Builder::default()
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
            list_notes,
            get_note,
            create_note,
            save_note,
            delete_note,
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
