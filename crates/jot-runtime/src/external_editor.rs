//! External Markdown editor launcher and temp-file change watcher.

use std::collections::HashMap;
use std::str::FromStr;
use std::sync::Arc;
use std::time::Duration;

use jot_core::{NoteUpdate, Store};
use jot_model::JotId;
use tokio::sync::{Mutex as AsyncMutex, Notify};
use tokio::task::JoinHandle;

use crate::events::{EventSink, ExternalEditorUpdateEvent, RuntimeEvent};

pub struct ExternalEditorManager {
    watchers: Arc<AsyncMutex<HashMap<String, JoinHandle<()>>>>,
}

impl Default for ExternalEditorManager {
    fn default() -> Self {
        Self::new()
    }
}

impl ExternalEditorManager {
    pub fn new() -> Self {
        Self {
            watchers: Arc::new(AsyncMutex::new(HashMap::new())),
        }
    }

    pub async fn open(
        &self,
        store: Arc<Store>,
        edit_notify: Arc<Notify>,
        events: Arc<dyn EventSink>,
        note_id: String,
    ) -> Result<String, String> {
        let nid = JotId::from_str(&note_id).map_err(|e| e.to_string())?;
        let note = store
            .get_note(nid)
            .map_err(|e| e.to_string())?
            .ok_or_else(|| "笔记不存在".to_string())?;
        let settings = store.get_settings().map_err(|e| e.to_string())?;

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
            crate::open_path_in_os(&file_path)?;
        }

        let mut watchers = self.watchers.lock().await;
        if let Some(old) = watchers.remove(&note_id) {
            old.abort();
        }

        let watch_path = file_path.clone();
        let watch_note_id = note_id.clone();
        let mut last_body = note.body;
        let mut last_mtime = std::fs::metadata(&watch_path)
            .and_then(|m| m.modified())
            .ok();

        let handle = tokio::spawn(async move {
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
                            events.emit(RuntimeEvent::ExternalEditorUpdated(
                                ExternalEditorUpdateEvent {
                                    note_id: watch_note_id.clone(),
                                    body: content,
                                },
                            ));
                        }
                    }
                }
            }
        });

        watchers.insert(note_id, handle);
        Ok(path_str)
    }

    pub async fn stop(&self, note_id: &str) -> Result<(), String> {
        let mut watchers = self.watchers.lock().await;
        if let Some(handle) = watchers.remove(note_id) {
            handle.abort();
        }
        let file_path = std::env::temp_dir()
            .join("jotlite-external")
            .join(format!("{note_id}.md"));
        let _ = std::fs::remove_file(file_path);
        Ok(())
    }

    pub async fn list(&self) -> Vec<String> {
        let watchers = self.watchers.lock().await;
        watchers.keys().cloned().collect()
    }

    pub async fn stop_all(&self) {
        let mut watchers = self.watchers.lock().await;
        for (_, handle) in watchers.drain() {
            handle.abort();
        }
    }
}
