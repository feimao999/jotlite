//! Axum HTTP router and API handlers for `jot-server` (v1).

use std::str::FromStr;
use std::sync::Arc;

use axum::body::Bytes;
use axum::extract::{FromRequestParts, Path, Query, State};
use axum::http::header::{HeaderMap, IF_MATCH};
use axum::http::request::Parts;
use axum::http::{HeaderValue, Method, StatusCode};
use axum::response::{IntoResponse, Response};
use axum::routing::{delete, get, post};
use axum::{Json, Router};
use jot_model::{
    BatchItemResult, BatchOp, BatchRequest, BatchResponse, ConflictResponse, DeleteItemResponse,
    DeltaResponse, GetItemResponse, ItemEnvelope, JotId, LoginRequest, PutItemResponse,
    SessionResponse, SyncInfo,
};
use serde::{Deserialize, Serialize};
use tower_http::cors::{Any, CorsLayer};
use tower_http::limit::RequestBodyLimitLayer;
use tower_http::trace::TraceLayer;

use crate::config::Config;
use crate::db::{ServerDbError, ServerStore, UserRecord};

#[derive(Clone)]
pub struct AppState {
    pub store: Arc<ServerStore>,
}

/// Authenticated user extracted from the `X-API-AUTH` request header.
pub struct AuthUser {
    pub user: UserRecord,
    pub token: String,
}

impl FromRequestParts<AppState> for AuthUser {
    type Rejection = ApiError;

    async fn from_request_parts(
        parts: &mut Parts,
        state: &AppState,
    ) -> Result<Self, Self::Rejection> {
        let token = parts
            .headers
            .get("X-API-AUTH")
            .and_then(|v| v.to_str().ok())
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .ok_or(ApiError::Unauthorized)?;

        let user = state
            .store
            .verify_session(token)
            .map_err(|_| ApiError::Unauthorized)?;

        Ok(AuthUser {
            user,
            token: token.to_string(),
        })
    }
}

#[derive(Debug)]
pub enum ApiError {
    Unauthorized,
    BadRequest(String),
    NotFound(String),
    Conflict {
        id: JotId,
        current_rev: i64,
        deleted: bool,
    },
    Internal(String),
}

#[derive(Serialize)]
struct ErrorBody {
    error: String,
}

impl IntoResponse for ApiError {
    fn into_response(self) -> Response {
        match self {
            ApiError::Unauthorized => (
                StatusCode::UNAUTHORIZED,
                Json(ErrorBody {
                    error: "unauthorized".to_string(),
                }),
            )
                .into_response(),
            ApiError::BadRequest(msg) => {
                (StatusCode::BAD_REQUEST, Json(ErrorBody { error: msg })).into_response()
            }
            ApiError::NotFound(msg) => {
                (StatusCode::NOT_FOUND, Json(ErrorBody { error: msg })).into_response()
            }
            ApiError::Conflict {
                id,
                current_rev,
                deleted,
            } => (
                StatusCode::PRECONDITION_FAILED,
                Json(ConflictResponse {
                    id,
                    current_rev,
                    deleted,
                    message: "revision mismatch".to_string(),
                }),
            )
                .into_response(),
            ApiError::Internal(msg) => (
                StatusCode::INTERNAL_SERVER_ERROR,
                Json(ErrorBody { error: msg }),
            )
                .into_response(),
        }
    }
}

/// Builds the complete Axum router for `jot-server`.
pub fn build_router(state: AppState, cfg: &Config) -> Router {
    let body_limit = cfg.max_body_mb.saturating_mul(1024 * 1024);

    let mut router = Router::new()
        .route("/api/ping", get(ping))
        .route("/api/sessions", post(login))
        .route("/api/sessions/current", delete(logout))
        .route("/api/info", get(get_info).put(put_info))
        .route("/api/items/delta", get(get_delta))
        .route(
            "/api/items/{id}",
            get(get_item).put(put_item).delete(delete_item),
        )
        .route("/api/batch", post(batch))
        .route(
            "/api/blobs/{id}",
            get(get_blob).put(put_blob).delete(delete_blob),
        )
        .layer(RequestBodyLimitLayer::new(body_limit))
        .layer(TraceLayer::new_for_http())
        .with_state(state);

    if let Some(origin) = &cfg.cors_origin {
        let cors = if origin == "*" {
            CorsLayer::new()
                .allow_origin(Any)
                .allow_methods([Method::GET, Method::POST, Method::PUT, Method::DELETE])
                .allow_headers(Any)
        } else if let Ok(val) = HeaderValue::from_str(origin) {
            CorsLayer::new()
                .allow_origin(val)
                .allow_methods([Method::GET, Method::POST, Method::PUT, Method::DELETE])
                .allow_headers(Any)
        } else {
            CorsLayer::new()
        };
        router = router.layer(cors);
    }

    router
}

async fn ping() -> &'static str {
    "JotLite Server OK"
}

async fn login(
    State(state): State<AppState>,
    Json(req): Json<LoginRequest>,
) -> Result<Json<SessionResponse>, ApiError> {
    let (user, token, expires_at) = state
        .store
        .authenticate(&req.email, &req.password)
        .map_err(|_| ApiError::Unauthorized)?;

    Ok(Json(SessionResponse {
        token,
        user_id: user.id,
        email: user.email,
        expires_at,
    }))
}

async fn logout(State(state): State<AppState>, auth: AuthUser) -> Result<StatusCode, ApiError> {
    state
        .store
        .revoke_session(&auth.token)
        .map_err(|e| ApiError::Internal(e.to_string()))?;
    Ok(StatusCode::NO_CONTENT)
}

async fn get_info(
    State(state): State<AppState>,
    auth: AuthUser,
) -> Result<Json<SyncInfo>, ApiError> {
    let info = state
        .store
        .get_sync_info(&auth.user.id)
        .map_err(|e| ApiError::Internal(e.to_string()))?;
    Ok(Json(info))
}

async fn put_info(
    State(state): State<AppState>,
    auth: AuthUser,
    Json(info): Json<SyncInfo>,
) -> Result<Json<SyncInfo>, ApiError> {
    let saved = state
        .store
        .put_sync_info(&auth.user.id, &info)
        .map_err(|e| ApiError::Internal(e.to_string()))?;
    Ok(Json(saved))
}

#[derive(Deserialize)]
struct DeltaQuery {
    #[serde(default)]
    cursor: i64,
    #[serde(default = "default_delta_limit")]
    limit: usize,
}

fn default_delta_limit() -> usize {
    200
}

async fn get_delta(
    State(state): State<AppState>,
    auth: AuthUser,
    Query(q): Query<DeltaQuery>,
) -> Result<Json<DeltaResponse>, ApiError> {
    let page = state
        .store
        .get_delta(&auth.user.id, q.cursor, q.limit)
        .map_err(|e| ApiError::Internal(e.to_string()))?;
    Ok(Json(page))
}

async fn get_item(
    State(state): State<AppState>,
    auth: AuthUser,
    Path(raw_id): Path<String>,
) -> Result<Json<GetItemResponse>, ApiError> {
    let id = JotId::from_str(&raw_id).map_err(|e| ApiError::BadRequest(e.to_string()))?;
    let stored = state
        .store
        .get_item(&auth.user.id, id)
        .map_err(|e| match e {
            ServerDbError::NotFound(m) => ApiError::NotFound(m),
            other => ApiError::Internal(other.to_string()),
        })?;

    Ok(Json(GetItemResponse {
        id: stored.id,
        item_type: stored.item_type,
        rev: stored.rev,
        updated: stored.updated,
        envelope: stored.envelope,
    }))
}

async fn put_item(
    State(state): State<AppState>,
    auth: AuthUser,
    Path(raw_id): Path<String>,
    headers: HeaderMap,
    Json(envelope): Json<ItemEnvelope>,
) -> Result<Json<PutItemResponse>, ApiError> {
    let id = JotId::from_str(&raw_id).map_err(|e| ApiError::BadRequest(e.to_string()))?;
    let expected_rev = parse_if_match(&headers)?;

    let out = state
        .store
        .put_item(&auth.user.id, id, expected_rev, &envelope)
        .map_err(|e| match e {
            ServerDbError::Conflict {
                current_rev,
                deleted,
            } => ApiError::Conflict {
                id,
                current_rev,
                deleted,
            },
            other => ApiError::Internal(other.to_string()),
        })?;

    Ok(Json(PutItemResponse {
        id: out.id,
        rev: out.rev,
        updated: out.updated,
    }))
}

async fn delete_item(
    State(state): State<AppState>,
    auth: AuthUser,
    Path(raw_id): Path<String>,
    headers: HeaderMap,
) -> Result<Json<DeleteItemResponse>, ApiError> {
    let id = JotId::from_str(&raw_id).map_err(|e| ApiError::BadRequest(e.to_string()))?;
    let expected_rev = parse_if_match(&headers)?;

    let out = state
        .store
        .delete_item(&auth.user.id, id, expected_rev)
        .map_err(|e| match e {
            ServerDbError::NotFound(m) => ApiError::NotFound(m),
            ServerDbError::Conflict {
                current_rev,
                deleted,
            } => ApiError::Conflict {
                id,
                current_rev,
                deleted,
            },
            other => ApiError::Internal(other.to_string()),
        })?;

    Ok(Json(DeleteItemResponse {
        id: out.id,
        rev: out.rev,
        deleted: true,
    }))
}

async fn batch(
    State(state): State<AppState>,
    auth: AuthUser,
    Json(req): Json<BatchRequest>,
) -> Result<Json<BatchResponse>, ApiError> {
    if req.ops.len() > 500 {
        return Err(ApiError::BadRequest(
            "batch supports at most 500 operations per request".to_string(),
        ));
    }

    let mut results = Vec::with_capacity(req.ops.len());
    for op in req.ops {
        match op {
            BatchOp::Put {
                id,
                expected_rev,
                envelope,
            } => match state
                .store
                .put_item(&auth.user.id, id, expected_rev, &envelope)
            {
                Ok(out) => results.push(BatchItemResult::Ok {
                    id: out.id,
                    rev: out.rev,
                    updated: out.updated,
                }),
                Err(ServerDbError::Conflict {
                    current_rev,
                    deleted,
                }) => results.push(BatchItemResult::Conflict {
                    id,
                    current_rev,
                    deleted,
                }),
                Err(e) => results.push(BatchItemResult::Error {
                    id,
                    message: e.to_string(),
                }),
            },
            BatchOp::Delete { id, expected_rev } => {
                match state.store.delete_item(&auth.user.id, id, expected_rev) {
                    Ok(out) => results.push(BatchItemResult::Ok {
                        id: out.id,
                        rev: out.rev,
                        updated: jot_model::now_ms(),
                    }),
                    Err(ServerDbError::NotFound(_)) => {
                        results.push(BatchItemResult::NotFound { id })
                    }
                    Err(ServerDbError::Conflict {
                        current_rev,
                        deleted,
                    }) => results.push(BatchItemResult::Conflict {
                        id,
                        current_rev,
                        deleted,
                    }),
                    Err(e) => results.push(BatchItemResult::Error {
                        id,
                        message: e.to_string(),
                    }),
                }
            }
        }
    }

    Ok(Json(BatchResponse { results }))
}

#[derive(Serialize)]
struct BlobUploadResponse {
    id: JotId,
    size: i64,
    sha256: String,
}

async fn put_blob(
    State(state): State<AppState>,
    auth: AuthUser,
    Path(raw_id): Path<String>,
    body: Bytes,
) -> Result<Json<BlobUploadResponse>, ApiError> {
    let id = JotId::from_str(&raw_id).map_err(|e| ApiError::BadRequest(e.to_string()))?;
    let (size, sha256) = state
        .store
        .put_blob(&auth.user.id, id, &body)
        .map_err(|e| ApiError::Internal(e.to_string()))?;
    Ok(Json(BlobUploadResponse { id, size, sha256 }))
}

async fn get_blob(
    State(state): State<AppState>,
    auth: AuthUser,
    Path(raw_id): Path<String>,
) -> Result<Bytes, ApiError> {
    let id = JotId::from_str(&raw_id).map_err(|e| ApiError::BadRequest(e.to_string()))?;
    let bytes = state
        .store
        .get_blob(&auth.user.id, id)
        .map_err(|e| match e {
            ServerDbError::NotFound(m) => ApiError::NotFound(m),
            other => ApiError::Internal(other.to_string()),
        })?;
    Ok(Bytes::from(bytes))
}

async fn delete_blob(
    State(state): State<AppState>,
    auth: AuthUser,
    Path(raw_id): Path<String>,
) -> Result<StatusCode, ApiError> {
    let id = JotId::from_str(&raw_id).map_err(|e| ApiError::BadRequest(e.to_string()))?;
    state
        .store
        .delete_blob(&auth.user.id, id)
        .map_err(|e| ApiError::Internal(e.to_string()))?;
    Ok(StatusCode::NO_CONTENT)
}

fn parse_if_match(headers: &HeaderMap) -> Result<Option<i64>, ApiError> {
    let Some(val) = headers.get(IF_MATCH) else {
        return Ok(None);
    };
    let s = val
        .to_str()
        .map_err(|_| ApiError::BadRequest("invalid If-Match header".to_string()))?
        .trim()
        .trim_matches('"');
    if s.is_empty() || s == "*" {
        return Ok(None);
    }
    let rev = s.parse::<i64>().map_err(|_| {
        ApiError::BadRequest(format!("If-Match must be an integer revision, got '{s}'"))
    })?;
    Ok(Some(rev))
}
