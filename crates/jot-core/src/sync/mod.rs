//! Incremental cursor-based sync engine (JotLite Server & WebDAV) with optimistic concurrency,
//! bounded concurrent item fetching, proxy/TLS options, and E2EE support.

pub mod webdav;
pub use webdav::WebDavSyncClient;

use std::collections::{HashMap, HashSet};
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::Duration;

use futures::stream::{self, StreamExt};
use jot_model::{
    AuthProvidersResponse, BatchItemResult, BatchOp, BatchRequest, BatchResponse, ChangeKind,
    CreateShareRequest, DeltaChange, DeltaResponse, GetItemResponse, ItemEnvelope, ItemType, JotId,
    LoginRequest, OidcPollResponse, OidcStartResponse, SessionResponse, ShareInfo, SyncInfo,
};
use reqwest::StatusCode;
use serde::{Deserialize, Serialize};
use tracing::{debug, warn};

use crate::store::{AppSettings, RemoteChange, Store};
use crate::{CoreError, CoreResult};

const BATCH_SIZE: usize = 50;
const DELTA_LIMIT: usize = 200;
const FETCH_CONCURRENCY: usize = 4;

/// Shared network & sync behaviour options built from `AppSettings`.
#[derive(Debug, Clone)]
pub struct NetOptions {
    pub ignore_tls_errors: bool,
    pub proxy_enabled: bool,
    pub proxy_url: String,
    pub timeout_secs: u64,
    pub max_concurrent_connections: usize,
    pub resource_download_mode: String,
    pub wipe_out_fail_safe: bool,
}

impl Default for NetOptions {
    fn default() -> Self {
        Self {
            ignore_tls_errors: false,
            proxy_enabled: false,
            proxy_url: String::new(),
            timeout_secs: 30,
            max_concurrent_connections: FETCH_CONCURRENCY,
            resource_download_mode: "always".to_string(),
            wipe_out_fail_safe: true,
        }
    }
}

impl NetOptions {
    pub fn from_settings(s: &AppSettings) -> Self {
        Self {
            ignore_tls_errors: s.net_ignore_tls_errors,
            proxy_enabled: s.net_proxy_enabled,
            proxy_url: s.net_proxy_url.trim().to_string(),
            timeout_secs: s.net_proxy_timeout_secs.clamp(5, 600),
            max_concurrent_connections: (s.sync_max_concurrent_connections as usize).clamp(1, 20),
            resource_download_mode: s.sync_resource_download_mode.clone(),
            wipe_out_fail_safe: s.sync_wipe_out_fail_safe,
        }
    }

    pub fn build_http_client(&self) -> CoreResult<reqwest::Client> {
        let mut builder = reqwest::Client::builder()
            .timeout(Duration::from_secs(self.timeout_secs))
            .danger_accept_invalid_certs(self.ignore_tls_errors);

        if self.proxy_enabled && !self.proxy_url.is_empty() {
            let proxy = reqwest::Proxy::all(&self.proxy_url)
                .map_err(|e| CoreError::Sync(format!("invalid proxy URL: {e}")))?;
            builder = builder.proxy(proxy);
        }

        builder
            .build()
            .map_err(|e| CoreError::Sync(format!("failed to construct HTTP client: {e}")))
    }
}

/// Summary returned after completing a sync cycle.
#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct SyncReport {
    pub pushed: usize,
    pub pulled: usize,
    pub deleted: usize,
    pub conflicts: usize,
    pub cursor: i64,
}

/// Progress events emitted during a sync cycle for UI feedback.
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(tag = "stage", rename_all = "snake_case")]
pub enum SyncProgress {
    Started,
    Pushing {
        #[serde(default)]
        done: usize,
        total: usize,
    },
    Pulling {
        cursor: i64,
        fetched: usize,
        #[serde(default)]
        blobs_done: usize,
        #[serde(default)]
        blobs_total: usize,
    },
    Completed {
        report: SyncReport,
    },
    Cancelled,
    Failed {
        message: String,
    },
}

/// Result of checking GitHub Releases for a newer JotLite version.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct UpdateCheckResult {
    pub current_version: String,
    pub latest_version: String,
    pub has_update: bool,
    pub release_url: String,
    pub published_at: String,
    pub body: String,
}

fn parse_semver_tuple(v: &str) -> (u64, u64, u64) {
    let clean = v.trim().trim_start_matches(['v', 'V']);
    let core = clean.split('-').next().unwrap_or(clean);
    let mut parts = core.split('.');
    let major = parts.next().and_then(|s| s.parse().ok()).unwrap_or(0);
    let minor = parts.next().and_then(|s| s.parse().ok()).unwrap_or(0);
    let patch = parts.next().and_then(|s| s.parse().ok()).unwrap_or(0);
    (major, minor, patch)
}

/// Checks `https://api.github.com/repos/<repo>/releases/latest` using user network/proxy settings.
pub async fn check_github_latest_release(
    repo: &str,
    current_version: &str,
    net: &NetOptions,
) -> CoreResult<UpdateCheckResult> {
    let mut short_net = net.clone();
    short_net.timeout_secs = short_net.timeout_secs.min(12);
    let client = short_net.build_http_client()?;
    let url = format!("https://api.github.com/repos/{repo}/releases/latest");
    let resp = client
        .get(&url)
        .header("User-Agent", format!("JotLite/{current_version}"))
        .header("Accept", "application/vnd.github+json")
        .send()
        .await
        .map_err(|e| CoreError::Sync(format!("检查更新网络请求失败: {e}")))?;

    if !resp.status().is_success() {
        return Err(CoreError::Sync(format!(
            "GitHub API 返回状态 {}",
            resp.status()
        )));
    }
    let val: serde_json::Value = resp
        .json()
        .await
        .map_err(|e| CoreError::Sync(format!("解析更新信息失败: {e}")))?;

    let tag = val
        .get("tag_name")
        .and_then(|v| v.as_str())
        .unwrap_or("")
        .trim()
        .to_string();
    let latest_clean = tag.trim_start_matches(['v', 'V']).to_string();
    let release_url = val
        .get("html_url")
        .and_then(|v| v.as_str())
        .unwrap_or("https://github.com/feimao999/jotlite/releases")
        .to_string();
    let published_at = val
        .get("published_at")
        .and_then(|v| v.as_str())
        .unwrap_or("")
        .to_string();
    let body = val
        .get("body")
        .and_then(|v| v.as_str())
        .unwrap_or("")
        .to_string();

    let has_update = !latest_clean.is_empty()
        && parse_semver_tuple(&latest_clean) > parse_semver_tuple(current_version);

    Ok(UpdateCheckResult {
        current_version: current_version.trim_start_matches(['v', 'V']).to_string(),
        latest_version: if latest_clean.is_empty() {
            current_version.to_string()
        } else {
            latest_clean
        },
        has_update,
        release_url,
        published_at,
        body,
    })
}

pub(crate) fn validate_http_url(raw: &str, label: &str) -> CoreResult<String> {
    let normalized = raw.trim().trim_end_matches('/').to_string();
    if normalized.is_empty() {
        return Err(CoreError::InvalidInput(format!("{label} 不能为空")));
    }
    if !(normalized.starts_with("http://") || normalized.starts_with("https://")) {
        return Err(CoreError::InvalidInput(format!(
            "{label} 格式无效，请以 http:// 或 https:// 开头"
        )));
    }
    let parsed = reqwest::Url::parse(&normalized)
        .map_err(|_| CoreError::InvalidInput(format!("{label} 格式无效，请检查地址是否完整")))?;
    if parsed.host_str().is_none() {
        return Err(CoreError::InvalidInput(format!("{label} 缺少有效主机名")));
    }
    Ok(normalized)
}

/// HTTP client talking to `jot-server` v1 API.
#[derive(Clone)]
pub struct SyncClient {
    base_url: String,
    token: String,
    http: reqwest::Client,
    net: NetOptions,
}

impl SyncClient {
    pub fn new(base_url: impl Into<String>, token: impl Into<String>) -> CoreResult<Self> {
        Self::with_net_options(base_url, token, NetOptions::default())
    }

    pub fn with_net_options(
        base_url: impl Into<String>,
        token: impl Into<String>,
        net: NetOptions,
    ) -> CoreResult<Self> {
        let normalized = validate_http_url(&base_url.into(), "服务器地址")?;
        let http = net.build_http_client()?;

        Ok(Self {
            base_url: normalized,
            token: token.into(),
            http,
            net,
        })
    }

    /// Tests server reachability and authentication token validity.
    pub async fn check_config(&self) -> CoreResult<String> {
        let resp = self
            .http
            .get(format!("{}/api/delta?cursor=0&limit=1", self.base_url))
            .header("X-API-AUTH", &self.token)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("cannot reach server: {e}")))?;

        if resp.status() == StatusCode::UNAUTHORIZED {
            return Err(CoreError::Unauthorized);
        }
        if !resp.status().is_success() {
            let status = resp.status();
            let text = resp.text().await.unwrap_or_default();
            return Err(CoreError::Sync(format!(
                "server check failed ({status}): {text}"
            )));
        }
        Ok(format!("Connected to {}", self.base_url))
    }

    /// Authenticates against `POST /api/sessions` and returns a session token.
    pub async fn login(base_url: &str, email: &str, password: &str) -> CoreResult<SessionResponse> {
        Self::login_with_net_options(base_url, email, password, &NetOptions::default()).await
    }

    /// Authenticates against `POST /api/sessions` using the configured proxy/TLS/timeout options.
    pub async fn login_with_net_options(
        base_url: &str,
        email: &str,
        password: &str,
        net: &NetOptions,
    ) -> CoreResult<SessionResponse> {
        let normalized = validate_http_url(base_url, "服务器地址")?;
        let http = net.build_http_client()?;

        let resp = http
            .post(format!("{normalized}/api/sessions"))
            .json(&LoginRequest {
                email: email.to_string(),
                password: password.to_string(),
            })
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("login request failed: {e}")))?;

        if resp.status() == StatusCode::UNAUTHORIZED {
            return Err(CoreError::Unauthorized);
        }
        if !resp.status().is_success() {
            let status = resp.status();
            let text = resp.text().await.unwrap_or_default();
            return Err(CoreError::Sync(format!("login failed ({status}): {text}")));
        }
        resp.json::<SessionResponse>()
            .await
            .map_err(|e| CoreError::Sync(format!("invalid login response: {e}")))
    }

    /// Queries enabled authentication providers (`GET /api/auth/providers`).
    pub async fn get_auth_providers(base_url: &str) -> CoreResult<AuthProvidersResponse> {
        let normalized = validate_http_url(base_url, "服务器地址")?;
        let http = reqwest::Client::builder()
            .timeout(Duration::from_secs(10))
            .build()
            .map_err(|e| CoreError::Sync(format!("HTTP client error: {e}")))?;

        let resp = http
            .get(format!("{normalized}/api/auth/providers"))
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("GET /api/auth/providers failed: {e}")))?;

        if !resp.status().is_success() {
            let status = resp.status();
            let text = resp.text().await.unwrap_or_default();
            return Err(CoreError::Sync(format!(
                "GET /api/auth/providers failed ({status}): {text}"
            )));
        }
        resp.json::<AuthProvidersResponse>()
            .await
            .map_err(|e| CoreError::Sync(format!("invalid auth providers response: {e}")))
    }

    /// Starts an Authentik/OIDC login flow (`POST /api/auth/oidc/start`).
    pub async fn oidc_start(base_url: &str) -> CoreResult<OidcStartResponse> {
        let normalized = validate_http_url(base_url, "服务器地址")?;
        let http = reqwest::Client::builder()
            .timeout(Duration::from_secs(15))
            .build()
            .map_err(|e| CoreError::Sync(format!("HTTP client error: {e}")))?;

        let resp = http
            .post(format!("{normalized}/api/auth/oidc/start"))
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("POST /api/auth/oidc/start failed: {e}")))?;

        if !resp.status().is_success() {
            let status = resp.status();
            let text = resp.text().await.unwrap_or_default();
            return Err(CoreError::Sync(format!(
                "OIDC start failed ({status}): {text}"
            )));
        }
        resp.json::<OidcStartResponse>()
            .await
            .map_err(|e| CoreError::Sync(format!("invalid OIDC start response: {e}")))
    }

    /// Polls an in-flight OIDC login (`GET /api/auth/oidc/poll/{flow_id}`).
    pub async fn oidc_poll(base_url: &str, flow_id: &str) -> CoreResult<OidcPollResponse> {
        let normalized = validate_http_url(base_url, "服务器地址")?;
        let http = reqwest::Client::builder()
            .timeout(Duration::from_secs(15))
            .build()
            .map_err(|e| CoreError::Sync(format!("HTTP client error: {e}")))?;

        let resp = http
            .get(format!("{normalized}/api/auth/oidc/poll/{flow_id}"))
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("GET /api/auth/oidc/poll failed: {e}")))?;

        if !resp.status().is_success() {
            let status = resp.status();
            let text = resp.text().await.unwrap_or_default();
            return Err(CoreError::Sync(format!(
                "OIDC poll failed ({status}): {text}"
            )));
        }
        resp.json::<OidcPollResponse>()
            .await
            .map_err(|e| CoreError::Sync(format!("invalid OIDC poll response: {e}")))
    }

    /// Publishes or refreshes a public note snapshot (`POST /api/shares`).
    pub async fn create_share(&self, req: &CreateShareRequest) -> CoreResult<ShareInfo> {
        let resp = self
            .http
            .post(format!("{}/api/shares", self.base_url))
            .header("X-API-AUTH", &self.token)
            .json(req)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("POST /api/shares failed: {e}")))?;
        self.parse_json_response(resp).await
    }

    /// Lists active public note shares for the authenticated user (`GET /api/shares`).
    pub async fn list_shares(&self, note_id: Option<JotId>) -> CoreResult<Vec<ShareInfo>> {
        let url = match note_id {
            Some(id) => format!("{}/api/shares?note_id={}", self.base_url, id.to_hex()),
            None => format!("{}/api/shares", self.base_url),
        };
        let resp = self
            .http
            .get(url)
            .header("X-API-AUTH", &self.token)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("GET /api/shares failed: {e}")))?;
        self.parse_json_response(resp).await
    }

    /// Revokes a published note share (`DELETE /api/shares/{share_id}`).
    pub async fn delete_share(&self, share_id: &str) -> CoreResult<()> {
        let resp = self
            .http
            .delete(format!("{}/api/shares/{share_id}", self.base_url))
            .header("X-API-AUTH", &self.token)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("DELETE /api/shares/{share_id} failed: {e}")))?;
        if resp.status() == StatusCode::UNAUTHORIZED {
            return Err(CoreError::Unauthorized);
        }
        if resp.status() == StatusCode::NOT_FOUND || resp.status().is_success() {
            return Ok(());
        }
        let status = resp.status();
        let body = resp.text().await.unwrap_or_default();
        Err(CoreError::Sync(format!(
            "DELETE /api/shares/{share_id} failed ({status}): {body}"
        )))
    }

    /// Revokes the current session token on the server (`DELETE /api/sessions/current`).
    pub async fn logout(&self) -> CoreResult<()> {
        let resp = self
            .http
            .delete(format!("{}/api/sessions/current", self.base_url))
            .header("X-API-AUTH", &self.token)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("logout request failed: {e}")))?;

        if resp.status() == StatusCode::UNAUTHORIZED || resp.status().is_success() {
            Ok(())
        } else {
            Err(CoreError::Sync(format!(
                "logout failed with status {}",
                resp.status()
            )))
        }
    }

    pub async fn get_info(&self) -> CoreResult<SyncInfo> {
        let resp = self
            .http
            .get(format!("{}/api/info", self.base_url))
            .header("X-API-AUTH", &self.token)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("GET /api/info failed: {e}")))?;
        self.parse_json_response(resp).await
    }

    pub async fn put_info(&self, info: &SyncInfo) -> CoreResult<SyncInfo> {
        let resp = self
            .http
            .put(format!("{}/api/info", self.base_url))
            .header("X-API-AUTH", &self.token)
            .json(info)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("PUT /api/info failed: {e}")))?;
        self.parse_json_response(resp).await
    }

    pub async fn post_batch(&self, req: &BatchRequest) -> CoreResult<BatchResponse> {
        let resp = self
            .http
            .post(format!("{}/api/batch", self.base_url))
            .header("X-API-AUTH", &self.token)
            .json(req)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("POST /api/batch failed: {e}")))?;
        self.parse_json_response(resp).await
    }

    pub async fn get_delta(&self, cursor: i64, limit: usize) -> CoreResult<DeltaResponse> {
        let resp = self
            .http
            .get(format!(
                "{}/api/items/delta?cursor={cursor}&limit={limit}",
                self.base_url
            ))
            .header("X-API-AUTH", &self.token)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("GET /api/items/delta failed: {e}")))?;
        self.parse_json_response(resp).await
    }

    pub async fn get_item(&self, id: JotId) -> CoreResult<Option<GetItemResponse>> {
        let resp = self
            .http
            .get(format!("{}/api/items/{}", self.base_url, id.to_hex()))
            .header("X-API-AUTH", &self.token)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("GET /api/items/{id} failed: {e}")))?;

        if resp.status() == StatusCode::NOT_FOUND {
            return Ok(None);
        }
        Ok(Some(self.parse_json_response(resp).await?))
    }

    pub async fn put_blob(&self, id: JotId, data: Vec<u8>) -> CoreResult<()> {
        let resp = self
            .http
            .put(format!("{}/api/blobs/{}", self.base_url, id.to_hex()))
            .header("X-API-AUTH", &self.token)
            .body(data)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("PUT /api/blobs/{id} failed: {e}")))?;

        if resp.status() == StatusCode::UNAUTHORIZED {
            return Err(CoreError::Unauthorized);
        }
        if !resp.status().is_success() {
            let status = resp.status();
            let body = resp.text().await.unwrap_or_default();
            return Err(CoreError::Sync(format!(
                "PUT /api/blobs/{id} failed ({status}): {body}"
            )));
        }
        Ok(())
    }

    pub async fn get_blob(&self, id: JotId) -> CoreResult<Option<Vec<u8>>> {
        let resp = self
            .http
            .get(format!("{}/api/blobs/{}", self.base_url, id.to_hex()))
            .header("X-API-AUTH", &self.token)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("GET /api/blobs/{id} failed: {e}")))?;

        if resp.status() == StatusCode::NOT_FOUND {
            return Ok(None);
        }
        if resp.status() == StatusCode::UNAUTHORIZED {
            return Err(CoreError::Unauthorized);
        }
        if !resp.status().is_success() {
            let status = resp.status();
            let body = resp.text().await.unwrap_or_default();
            return Err(CoreError::Sync(format!(
                "GET /api/blobs/{id} failed ({status}): {body}"
            )));
        }
        let bytes = resp
            .bytes()
            .await
            .map_err(|e| CoreError::Sync(format!("failed reading blob bytes for {id}: {e}")))?;
        Ok(Some(bytes.to_vec()))
    }

    pub async fn delete_blob(&self, id: JotId) -> CoreResult<()> {
        let resp = self
            .http
            .delete(format!("{}/api/blobs/{}", self.base_url, id.to_hex()))
            .header("X-API-AUTH", &self.token)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("DELETE /api/blobs/{id} failed: {e}")))?;

        if resp.status() == StatusCode::UNAUTHORIZED {
            return Err(CoreError::Unauthorized);
        }
        Ok(())
    }

    async fn parse_json_response<T: for<'de> Deserialize<'de>>(
        &self,
        resp: reqwest::Response,
    ) -> CoreResult<T> {
        if resp.status() == StatusCode::UNAUTHORIZED {
            return Err(CoreError::Unauthorized);
        }
        if !resp.status().is_success() {
            let status = resp.status();
            let body = resp.text().await.unwrap_or_default();
            return Err(CoreError::Sync(format!("server error ({status}): {body}")));
        }
        resp.json::<T>()
            .await
            .map_err(|e| CoreError::Sync(format!("failed to decode server response: {e}")))
    }

    /// Executes one full bidirectional sync cycle:
    /// 0. Sync `/api/info` (E2EE master keys & status) and verify E2EE is unlocked if enabled
    /// 1. Push dirty local items via `/api/batch` (uploading encrypted/plain blobs first for resources,
    ///    and resolving 412 conflicts into the "冲突" folder)
    /// 2. Pull incremental remote changes via `/api/items/delta` + concurrent `GET /api/items/{id}`
    ///    (decrypting envelopes & resource blobs transparently when E2EE is active)
    /// 3. Apply each page atomically into SQLite and persist the new cursor
    pub async fn sync_once<F>(&self, store: &Store, on_progress: F) -> CoreResult<SyncReport>
    where
        F: FnMut(SyncProgress),
    {
        let never = AtomicBool::new(false);
        self.sync_once_with_cancel(store, &never, on_progress).await
    }

    pub async fn sync_once_with_cancel<F>(
        &self,
        store: &Store,
        cancel: &AtomicBool,
        mut on_progress: F,
    ) -> CoreResult<SyncReport>
    where
        F: FnMut(SyncProgress),
    {
        let check_cancel = || -> CoreResult<()> {
            if cancel.load(Ordering::Relaxed) {
                Err(CoreError::SyncCancelled)
            } else {
                Ok(())
            }
        };

        on_progress(SyncProgress::Started);
        check_cancel()?;
        let mut report = SyncReport::default();

        // --------------------------------------------------------------------
        // Phase 0: Sync `/api/info` (E2EE master keys & enabled flag)
        // --------------------------------------------------------------------
        let remote_info = self.get_info().await?;
        check_cancel()?;
        let should_push_info = store.merge_remote_sync_info(&remote_info)?;
        if should_push_info {
            let local_info = store.build_local_sync_info()?;
            self.put_info(&local_info).await?;
            store.clear_sync_info_dirty()?;
        }

        let e2ee_st = store.e2ee_status()?;
        if e2ee_st.enabled && !e2ee_st.unlocked {
            let key_hint = e2ee_st
                .active_master_key_id
                .map(|id| id.to_hex())
                .unwrap_or_default();
            return Err(CoreError::E2eeLocked(key_hint));
        }

        // --------------------------------------------------------------------
        // Phase 1: Push local dirty items (max 2 passes to also push newly created conflict copies)
        // --------------------------------------------------------------------
        let mut forced_conflict_refetch: HashMap<JotId, (ItemType, i64, bool)> = HashMap::new();

        for pass in 0..2 {
            check_cancel()?;
            let dirty_items = store.list_dirty_items()?;
            if dirty_items.is_empty() {
                break;
            }
            let pass_total = dirty_items.len();
            let mut pass_done = 0usize;
            if pass == 0 {
                on_progress(SyncProgress::Pushing {
                    done: 0,
                    total: pass_total,
                });
            }

            let mut any_new_conflicts = false;
            for chunk in dirty_items.chunks(BATCH_SIZE) {
                check_cancel()?;
                let mut ops = Vec::with_capacity(chunk.len());
                let mut meta_by_id = HashMap::new();

                for item in chunk {
                    check_cancel()?;
                    meta_by_id.insert(item.item_id, (item.item_type, item.deleted_locally));
                    if item.deleted_locally {
                        ops.push(BatchOp::Delete {
                            id: item.item_id,
                            expected_rev: if item.rev > 0 { Some(item.rev) } else { None },
                        });
                    } else if let Some(envelope) = item.envelope.clone() {
                        // Upload resource binary blob (encrypted when E2EE is on) before metadata.
                        if item.item_type == ItemType::Resource {
                            if let Some(bytes) = store.read_raw_blob(item.item_id)? {
                                let wire_blob = store.prepare_outgoing_blob(item.item_id, bytes)?;
                                self.put_blob(item.item_id, wire_blob).await?;
                            }
                        }
                        let wire_envelope =
                            store.prepare_outgoing_envelope(item.item_id, envelope)?;
                        ops.push(BatchOp::Put {
                            id: item.item_id,
                            expected_rev: Some(item.rev),
                            envelope: wire_envelope,
                        });
                    }
                }

                if ops.is_empty() {
                    continue;
                }

                let batch_resp = self.post_batch(&BatchRequest { ops }).await?;
                for result in batch_resp.results {
                    match result {
                        BatchItemResult::Ok { id, rev, .. } => {
                            if let Some(&(item_type, was_delete)) = meta_by_id.get(&id) {
                                if was_delete && item_type == ItemType::Resource {
                                    let _ = self.delete_blob(id).await;
                                }
                                store.mark_synced(id, item_type, rev, was_delete)?;
                                report.pushed += 1;
                            }
                        }
                        BatchItemResult::NotFound { id } => {
                            if let Some(&(item_type, was_delete)) = meta_by_id.get(&id) {
                                if was_delete {
                                    if item_type == ItemType::Resource {
                                        let _ = self.delete_blob(id).await;
                                    }
                                    store.mark_synced(id, item_type, 0, true)?;
                                }
                            }
                        }
                        BatchItemResult::Conflict {
                            id,
                            current_rev,
                            deleted,
                        } => {
                            if let Some(&(item_type, was_delete)) = meta_by_id.get(&id) {
                                warn!(%id, current_rev, deleted, "sync conflict detected");
                                if item_type == ItemType::Note && !was_delete {
                                    if store.handle_note_conflict(id)?.is_some() {
                                        report.conflicts += 1;
                                        any_new_conflicts = true;
                                    }
                                } else {
                                    store.clear_dirty(id)?;
                                    report.conflicts += 1;
                                }
                                forced_conflict_refetch
                                    .insert(id, (item_type, current_rev, deleted));
                            }
                        }
                        BatchItemResult::Error { id, message } => {
                            return Err(CoreError::Sync(format!(
                                "batch operation failed for {id}: {message}"
                            )));
                        }
                    }
                }
                pass_done = (pass_done + chunk.len()).min(pass_total);
                if pass == 0 {
                    on_progress(SyncProgress::Pushing {
                        done: pass_done,
                        total: pass_total,
                    });
                }
            }

            if !any_new_conflicts {
                break;
            }
        }

        // --------------------------------------------------------------------
        // Phase 2: Pull remote delta pages
        // --------------------------------------------------------------------
        let mut cursor = store.get_sync_cursor()?;
        let mut seen_from_delta: HashSet<JotId> = HashSet::new();
        let mut total_blobs_done = 0usize;
        let mut total_blobs_expected = 0usize;

        loop {
            check_cancel()?;
            let page = self.get_delta(cursor, DELTA_LIMIT).await?;
            check_cancel()?;
            debug!(
                cursor,
                next_cursor = page.cursor,
                count = page.items.len(),
                has_more = page.has_more,
                "fetched delta page"
            );

            // Deduplicate changes in this page, keeping the highest seq per item_id.
            let mut latest_by_id: HashMap<JotId, DeltaChange> = HashMap::new();
            for change in page.items {
                latest_by_id
                    .entry(change.id)
                    .and_modify(|existing| {
                        if change.seq >= existing.seq {
                            *existing = change.clone();
                        }
                    })
                    .or_insert(change);
            }

            let ids: Vec<JotId> = latest_by_id.keys().copied().collect();
            let clean_revs = store.get_clean_revs(&ids)?;

            let mut to_fetch = Vec::new();
            let mut remote_changes = Vec::new();

            for (id, change) in latest_by_id {
                seen_from_delta.insert(id);
                // Skip items already synced at the exact same revision (e.g., our own push).
                if !forced_conflict_refetch.contains_key(&id)
                    && clean_revs.get(&id).copied() == Some(change.rev)
                {
                    continue;
                }

                match change.change {
                    ChangeKind::Delete => {
                        remote_changes.push(RemoteChange::Delete {
                            id,
                            item_type: change.item_type,
                            rev: change.rev,
                        });
                    }
                    ChangeKind::Create | ChangeKind::Update => {
                        to_fetch.push(change);
                    }
                }
            }

            struct FetchedRemoteItem {
                change: DeltaChange,
                item: Option<GetItemResponse>,
                blob: Option<Vec<u8>>,
            }

            // Download changed items (and attachment blobs for resources) concurrently.
            let download_blobs = !matches!(
                self.net.resource_download_mode.as_str(),
                "manual" | "on_demand"
            );
            if download_blobs {
                let page_blobs = to_fetch
                    .iter()
                    .filter(|c| c.item_type == ItemType::Resource)
                    .count();
                total_blobs_expected += page_blobs;
            }
            let concurrency = self.net.max_concurrent_connections.clamp(1, 20);
            let fetched_items: Vec<CoreResult<FetchedRemoteItem>> =
                stream::iter(to_fetch.into_iter().map(|change| async move {
                    if cancel.load(Ordering::Relaxed) {
                        return Err(CoreError::SyncCancelled);
                    }
                    let item = self.get_item(change.id).await?;
                    let blob = if download_blobs {
                        if let Some(ref it) = item {
                            if it.item_type == ItemType::Resource {
                                if cancel.load(Ordering::Relaxed) {
                                    return Err(CoreError::SyncCancelled);
                                }
                                self.get_blob(it.id).await?
                            } else {
                                None
                            }
                        } else {
                            None
                        }
                    } else {
                        None
                    };
                    Ok(FetchedRemoteItem { change, item, blob })
                }))
                .buffer_unordered(concurrency)
                .collect()
                .await;

            check_cancel()?;
            for res in fetched_items {
                let FetchedRemoteItem {
                    change,
                    item: maybe_item,
                    blob: maybe_blob,
                } = res?;
                match maybe_item {
                    Some(item) => {
                        let was_encrypted = matches!(item.envelope, ItemEnvelope::Encrypted { .. });
                        let plain_envelope =
                            store.decode_incoming_envelope(item.id, item.envelope)?;
                        if let Some(blob_bytes) = maybe_blob {
                            let plain_blob =
                                store.decode_incoming_blob(item.id, blob_bytes, was_encrypted)?;
                            store.write_resource_blob(item.id, &plain_blob)?;
                            total_blobs_done += 1;
                        }
                        remote_changes.push(RemoteChange::Upsert {
                            id: item.id,
                            item_type: item.item_type,
                            rev: item.rev,
                            envelope: plain_envelope,
                        });
                    }
                    None => {
                        remote_changes.push(RemoteChange::Delete {
                            id: change.id,
                            item_type: change.item_type,
                            rev: change.rev,
                        });
                    }
                }
            }

            // Ensure folders are applied before notes inside the transaction.
            remote_changes.sort_by_key(|c| match c {
                RemoteChange::Upsert {
                    item_type: ItemType::Folder,
                    ..
                } => 0,
                RemoteChange::Upsert { .. } => 1,
                RemoteChange::Delete { .. } => 2,
            });

            let (applied, deleted) =
                store.apply_remote_changes(&remote_changes, Some(page.cursor))?;
            report.pulled += applied;
            report.deleted += deleted;
            cursor = page.cursor;

            on_progress(SyncProgress::Pulling {
                cursor,
                fetched: report.pulled + report.deleted,
                blobs_done: total_blobs_done,
                blobs_total: total_blobs_expected,
            });

            if !page.has_more {
                break;
            }
        }

        // If any conflicted item was not covered by the delta window, fetch it explicitly.
        let remaining_conflicts: Vec<(JotId, ItemType, i64, bool)> = forced_conflict_refetch
            .into_iter()
            .filter(|(id, _)| !seen_from_delta.contains(id))
            .map(|(id, (ty, rev, del))| (id, ty, rev, del))
            .collect();

        if !remaining_conflicts.is_empty() {
            let mut extra_changes = Vec::new();
            for (id, item_type, rev, deleted) in remaining_conflicts {
                if deleted {
                    extra_changes.push(RemoteChange::Delete { id, item_type, rev });
                } else if let Some(item) = self.get_item(id).await? {
                    let plain_envelope = store.decode_incoming_envelope(item.id, item.envelope)?;
                    extra_changes.push(RemoteChange::Upsert {
                        id: item.id,
                        item_type: item.item_type,
                        rev: item.rev,
                        envelope: plain_envelope,
                    });
                } else {
                    extra_changes.push(RemoteChange::Delete { id, item_type, rev });
                }
            }
            let (applied, deleted) = store.apply_remote_changes(&extra_changes, None)?;
            report.pulled += applied;
            report.deleted += deleted;
        }

        report.cursor = cursor;
        on_progress(SyncProgress::Completed {
            report: report.clone(),
        });
        Ok(report)
    }
}
