//! UI-agnostic sync orchestration, config verification, and background scheduler.

use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::Duration;

use jot_core::{
    AppSettings, NetOptions, Store, SyncClient, SyncProgress, SyncReport, WebDavSyncClient,
};
use tokio::sync::{Mutex as AsyncMutex, Notify};
use tokio::task::JoinHandle;
use tracing::{info, warn};

use crate::events::{EventSink, RuntimeEvent};

const EDIT_SYNC_DEBOUNCE_SECS: u64 = 10;
const MAX_BACKOFF_SECS: u64 = 1800;

pub async fn check_sync_config(settings: AppSettings) -> Result<String, String> {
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

pub async fn run_sync_once(
    events: &Arc<dyn EventSink>,
    store: &Arc<Store>,
    sync_lock: &Arc<AsyncMutex<()>>,
    sync_cancel: &Arc<AtomicBool>,
) -> Result<SyncReport, String> {
    let _guard = sync_lock.lock().await;
    sync_cancel.store(false, Ordering::SeqCst);
    let settings = store.get_settings().map_err(|e| e.to_string())?;
    let net = NetOptions::from_settings(&settings);
    let target = settings.effective_sync_target().to_string();

    let events_clone = events.clone();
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
                .sync_with_cancel(store, sync_cancel, move |progress| {
                    events_clone.emit(RuntimeEvent::SyncProgress(progress));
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
                .sync_once_with_cancel(store, sync_cancel, {
                    let ev = events_clone.clone();
                    move |progress| {
                        ev.emit(RuntimeEvent::SyncProgress(progress));
                    }
                })
                .await;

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
                    .sync_once_with_cancel(store, sync_cancel, move |progress| {
                        events_clone.emit(RuntimeEvent::SyncProgress(progress));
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
        Err(jot_core::CoreError::SyncCancelled) => {
            events.emit(RuntimeEvent::SyncProgress(SyncProgress::Cancelled));
            Err("同步已取消".to_string())
        }
        Err(err) => {
            let msg = err.to_string();
            events.emit(RuntimeEvent::SyncProgress(SyncProgress::Failed {
                message: msg.clone(),
            }));
            Err(msg)
        }
    }
}

pub fn spawn_background_sync(
    events: Arc<dyn EventSink>,
    store: Arc<Store>,
    sync_lock: Arc<AsyncMutex<()>>,
    sync_cancel: Arc<AtomicBool>,
    edit_notify: Arc<Notify>,
) -> JoinHandle<()> {
    tokio::spawn(async move {
        let mut consecutive_failures: u32 = 0;

        loop {
            let interval_secs = store
                .get_settings()
                .map(|s| s.sync_interval_secs)
                .unwrap_or(300);

            if interval_secs == 0 {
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

            match run_sync_once(&events, &store, &sync_lock, &sync_cancel).await {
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
    })
}
