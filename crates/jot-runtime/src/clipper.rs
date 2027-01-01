//! Desktop-only local Web Clipper HTTP server (bound strictly to `127.0.0.1`).

use std::collections::HashMap;
use std::net::SocketAddr;
use std::str::FromStr;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use axum::extract::{Query, State};
use axum::http::header::{AUTHORIZATION, CONTENT_TYPE};
use axum::http::{HeaderMap, HeaderValue, Method, StatusCode};
use axum::response::{IntoResponse, Response};
use axum::routing::{get, post};
use axum::{Json, Router};
use base64::engine::general_purpose::STANDARD;
use base64::Engine;
use jot_core::Store;
use jot_model::{FolderSummary, JotId, TagSummary};
use rand::RngCore;
use serde::{Deserialize, Serialize};
use tokio::net::TcpListener;
use tokio::sync::{oneshot, Notify};
use tower_http::cors::{AllowOrigin, CorsLayer};
use tower_http::limit::RequestBodyLimitLayer;
use tracing::{info, warn};

use crate::events::{ClipperAuthRequestEvent, EventSink, RuntimeEvent};

const MAX_CLIP_BODY_BYTES: usize = 25 * 1024 * 1024;
const AUTH_REQUEST_TTL: Duration = Duration::from_secs(180);

#[derive(Debug, Clone, PartialEq, Eq)]
enum AuthDecision {
    Waiting,
    Accepted,
    Rejected,
}

#[derive(Debug, Clone)]
struct PendingAuthEntry {
    decision: AuthDecision,
    created_at: Instant,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ClipperStatus {
    pub enabled: bool,
    pub running: bool,
    pub port: u16,
    pub error: Option<String>,
}

struct RunningServer {
    port: u16,
    shutdown: oneshot::Sender<()>,
}

pub struct ClipperController {
    inner: Mutex<Option<RunningServer>>,
    last_error: Mutex<Option<String>>,
    pending_auth: Arc<Mutex<HashMap<String, PendingAuthEntry>>>,
}

impl Default for ClipperController {
    fn default() -> Self {
        Self::new()
    }
}

impl ClipperController {
    pub fn new() -> Self {
        Self {
            inner: Mutex::new(None),
            last_error: Mutex::new(None),
            pending_auth: Arc::new(Mutex::new(HashMap::new())),
        }
    }

    pub fn respond_auth(&self, auth_token: &str, accept: bool) -> bool {
        if let Ok(mut guard) = self.pending_auth.lock() {
            if let Some(entry) = guard.get_mut(auth_token.trim()) {
                entry.decision = if accept {
                    AuthDecision::Accepted
                } else {
                    AuthDecision::Rejected
                };
                return true;
            }
        }
        false
    }

    pub fn status(&self, enabled: bool, configured_port: u16) -> ClipperStatus {
        let running_port = self
            .inner
            .lock()
            .ok()
            .and_then(|g| g.as_ref().map(|r| r.port));
        let error = self.last_error.lock().ok().and_then(|g| g.clone());
        ClipperStatus {
            enabled,
            running: running_port.is_some(),
            port: running_port.unwrap_or(configured_port),
            error,
        }
    }

    pub fn stop(&self) {
        if let Ok(mut guard) = self.inner.lock() {
            if let Some(running) = guard.take() {
                let _ = running.shutdown.send(());
                info!(port = running.port, "stopped local Web Clipper server");
            }
        }
        if let Ok(mut err) = self.last_error.lock() {
            *err = None;
        }
    }

    pub async fn reconfigure(
        &self,
        events: Arc<dyn EventSink>,
        store: Arc<Store>,
        edit_notify: Arc<Notify>,
        enabled: bool,
        port: u16,
    ) -> ClipperStatus {
        self.stop();

        if !enabled {
            return self.status(false, port);
        }

        let addr = SocketAddr::from(([127, 0, 0, 1], port));
        let listener = match TcpListener::bind(addr).await {
            Ok(l) => l,
            Err(e) => {
                let msg = format!("无法监听 127.0.0.1:{port}: {e}");
                warn!(error = %e, port, "failed to bind Web Clipper local server");
                if let Ok(mut err) = self.last_error.lock() {
                    *err = Some(msg);
                }
                return self.status(true, port);
            }
        };

        let (tx, rx) = oneshot::channel::<()>();
        let state = ClipperAppState {
            events,
            store,
            edit_notify,
            pending_auth: self.pending_auth.clone(),
        };
        let router = build_clipper_router(state);

        tokio::spawn(async move {
            let server = axum::serve(listener, router).with_graceful_shutdown(async move {
                let _ = rx.await;
            });
            if let Err(e) = server.await {
                warn!(error = %e, "Web Clipper HTTP server exited with error");
            }
        });

        if let Ok(mut guard) = self.inner.lock() {
            *guard = Some(RunningServer { port, shutdown: tx });
        }
        if let Ok(mut err) = self.last_error.lock() {
            *err = None;
        }

        info!(port, "Web Clipper local server listening on 127.0.0.1");
        self.status(true, port)
    }
}

#[derive(Clone)]
struct ClipperAppState {
    events: Arc<dyn EventSink>,
    store: Arc<Store>,
    edit_notify: Arc<Notify>,
    pending_auth: Arc<Mutex<HashMap<String, PendingAuthEntry>>>,
}

fn build_clipper_router(state: ClipperAppState) -> Router {
    let cors = CorsLayer::new()
        .allow_origin(AllowOrigin::predicate(|origin: &HeaderValue, _| {
            let b = origin.as_bytes();
            b.starts_with(b"chrome-extension://")
                || b.starts_with(b"moz-extension://")
                || b.starts_with(b"safari-web-extension://")
                || b.starts_with(b"http://127.0.0.1")
                || b.starts_with(b"http://localhost")
        }))
        .allow_methods([Method::GET, Method::POST, Method::OPTIONS])
        .allow_headers([AUTHORIZATION, CONTENT_TYPE]);

    Router::new()
        .route("/ping", get(ping))
        .route("/auth", post(start_auth))
        .route("/auth/check", get(check_auth))
        .route("/folders", get(list_folders))
        .route("/tags", get(list_tags))
        .route("/notes", post(create_note))
        .layer(RequestBodyLimitLayer::new(MAX_CLIP_BODY_BYTES))
        .layer(cors)
        .with_state(state)
}

#[derive(Serialize)]
struct StartAuthResponse {
    auth_token: String,
}

#[derive(Deserialize)]
struct CheckAuthQuery {
    auth_token: String,
}

#[derive(Serialize)]
struct CheckAuthResponse {
    status: &'static str,
    #[serde(skip_serializing_if = "Option::is_none")]
    token: Option<String>,
}

async fn start_auth(State(state): State<ClipperAppState>) -> Json<StartAuthResponse> {
    let mut bytes = [0u8; 16];
    rand::rngs::OsRng.fill_bytes(&mut bytes);
    let auth_token = hex::encode(bytes);
    if let Ok(mut guard) = state.pending_auth.lock() {
        let now = Instant::now();
        guard.retain(|_, v| now.duration_since(v.created_at) < AUTH_REQUEST_TTL);
        guard.insert(
            auth_token.clone(),
            PendingAuthEntry {
                decision: AuthDecision::Waiting,
                created_at: now,
            },
        );
    }
    state.events.emit(RuntimeEvent::ClipperAuthRequested(
        ClipperAuthRequestEvent {
            auth_token: auth_token.clone(),
        },
    ));
    Json(StartAuthResponse { auth_token })
}

async fn check_auth(
    State(state): State<ClipperAppState>,
    Query(q): Query<CheckAuthQuery>,
) -> Json<CheckAuthResponse> {
    let key = q.auth_token.trim().to_string();
    let decision = state.pending_auth.lock().ok().and_then(|mut guard| {
        let now = Instant::now();
        guard.retain(|_, v| now.duration_since(v.created_at) < AUTH_REQUEST_TTL);
        let entry = guard.get(&key)?.clone();
        if entry.decision != AuthDecision::Waiting {
            guard.remove(&key);
        }
        Some(entry.decision)
    });

    match decision {
        Some(AuthDecision::Waiting) => Json(CheckAuthResponse {
            status: "waiting",
            token: None,
        }),
        Some(AuthDecision::Accepted) => {
            let token = state
                .store
                .get_settings()
                .ok()
                .map(|s| s.clipper_token)
                .filter(|t| !t.trim().is_empty());
            Json(CheckAuthResponse {
                status: "accepted",
                token,
            })
        }
        _ => Json(CheckAuthResponse {
            status: "rejected",
            token: None,
        }),
    }
}

#[derive(Deserialize, Default)]
struct TokenQuery {
    token: Option<String>,
}

#[derive(Serialize)]
struct ClipperErrorBody {
    error: String,
}

fn err_resp(status: StatusCode, msg: impl Into<String>) -> Response {
    (status, Json(ClipperErrorBody { error: msg.into() })).into_response()
}

fn verify_token(store: &Store, headers: &HeaderMap, query: &TokenQuery) -> Result<(), Response> {
    let settings = store
        .get_settings()
        .map_err(|e| err_resp(StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;
    let expected = settings.clipper_token.trim();
    if expected.is_empty() {
        return Err(err_resp(
            StatusCode::UNAUTHORIZED,
            "clipper token is not configured",
        ));
    }

    let provided = headers
        .get(AUTHORIZATION)
        .and_then(|v| v.to_str().ok())
        .and_then(|s| {
            s.strip_prefix("Bearer ")
                .or_else(|| s.strip_prefix("bearer "))
        })
        .map(str::trim)
        .or_else(|| query.token.as_deref().map(str::trim))
        .unwrap_or("");

    if constant_time_eq(expected.as_bytes(), provided.as_bytes()) {
        Ok(())
    } else {
        Err(err_resp(StatusCode::UNAUTHORIZED, "invalid clipper token"))
    }
}

fn constant_time_eq(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    let mut diff = 0u8;
    for (x, y) in a.iter().zip(b.iter()) {
        diff |= x ^ y;
    }
    diff == 0
}

async fn ping() -> &'static str {
    "JotLiteClipperServer"
}

async fn list_folders(
    State(state): State<ClipperAppState>,
    headers: HeaderMap,
    Query(q): Query<TokenQuery>,
) -> Result<Json<Vec<FolderSummary>>, Response> {
    verify_token(&state.store, &headers, &q)?;
    let folders = state
        .store
        .list_folders()
        .map_err(|e| err_resp(StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;
    Ok(Json(folders))
}

async fn list_tags(
    State(state): State<ClipperAppState>,
    headers: HeaderMap,
    Query(q): Query<TokenQuery>,
) -> Result<Json<Vec<TagSummary>>, Response> {
    verify_token(&state.store, &headers, &q)?;
    let tags = state
        .store
        .list_tags()
        .map_err(|e| err_resp(StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;
    Ok(Json(tags))
}

#[derive(Deserialize)]
struct ClipAttachment {
    placeholder: String,
    filename: String,
    #[serde(default)]
    mime: String,
    data_base64: String,
}

#[derive(Deserialize)]
struct ClipNoteRequest {
    title: String,
    #[serde(default)]
    body: String,
    #[serde(default)]
    parent_id: Option<String>,
    #[serde(default)]
    source_url: Option<String>,
    #[serde(default)]
    is_todo: bool,
    #[serde(default)]
    tags: Vec<String>,
    #[serde(default)]
    attachments: Vec<ClipAttachment>,
}

#[derive(Serialize)]
struct ClipNoteResponse {
    id: JotId,
    title: String,
    parent_id: Option<JotId>,
}

async fn create_note(
    State(state): State<ClipperAppState>,
    headers: HeaderMap,
    Query(q): Query<TokenQuery>,
    Json(req): Json<ClipNoteRequest>,
) -> Result<(StatusCode, Json<ClipNoteResponse>), Response> {
    verify_token(&state.store, &headers, &q)?;

    let parent_id =
        match req.parent_id.as_deref().filter(|s| !s.trim().is_empty()) {
            Some(raw) => Some(JotId::from_str(raw).map_err(|e| {
                err_resp(StatusCode::BAD_REQUEST, format!("invalid parent_id: {e}"))
            })?),
            None => state
                .store
                .list_folders()
                .ok()
                .and_then(|fs| fs.first().map(|f| f.id)),
        };

    let mut body = req.body;
    for att in req.attachments {
        let bytes = STANDARD.decode(att.data_base64.trim()).map_err(|e| {
            err_resp(
                StatusCode::BAD_REQUEST,
                format!("invalid base64 attachment '{}': {e}", att.filename),
            )
        })?;
        let res = state
            .store
            .create_resource(&att.filename, &att.mime, &bytes)
            .map_err(|e| err_resp(StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;
        if !att.placeholder.is_empty() {
            body = body.replace(&att.placeholder, &format!(":/{}", res.id.to_hex()));
        }
    }

    let title = if req.title.trim().is_empty() {
        "网页剪藏".to_string()
    } else {
        req.title.trim().to_string()
    };

    let note = state
        .store
        .create_clipped_note(
            parent_id,
            title,
            body,
            req.source_url,
            req.is_todo,
            &req.tags,
        )
        .map_err(|e| err_resp(StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;

    state.edit_notify.notify_one();
    state
        .events
        .emit(RuntimeEvent::ClipperNoteCreated(Box::new(note.clone())));

    Ok((
        StatusCode::CREATED,
        Json(ClipNoteResponse {
            id: note.id,
            title: note.title,
            parent_id: note.parent_id,
        }),
    ))
}
