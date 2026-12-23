//! Lightweight Authentik / standard OIDC Authorization Code + PKCE S256 login flow.
//!
//! Designed for desktop and mobile clients without requiring custom OS URL schemes:
//! 1. Client calls `POST /api/auth/oidc/start` -> receives `{ flow_id, auth_url, expires_at }`.
//! 2. Client opens `auth_url` in the system browser (Authentik login page).
//! 3. Authentik redirects back to `GET /api/auth/oidc/callback?code=...&state=...`.
//! 4. Server exchanges the code with PKCE `code_verifier`, resolves user identity (`sub` + `email`),
//!    creates a JotLite session token, and marks `flow_id` completed.
//! 5. Client polls `GET /api/auth/oidc/poll/{flow_id}` once to retrieve and consume the session.

use std::collections::HashMap;
use std::sync::Mutex;
use std::time::Duration;

use base64::engine::general_purpose::URL_SAFE_NO_PAD;
use base64::Engine;
use jot_model::{now_ms, OidcPollResponse, OidcStartResponse, SessionResponse};
use rand::RngCore;
use serde::Deserialize;
use sha2::{Digest, Sha256};

use crate::config::OidcConfig;
use crate::db::ServerStore;

const FLOW_TTL_MS: i64 = 10 * 60 * 1000;

#[derive(Debug, Clone, Deserialize)]
struct DiscoveryDoc {
    authorization_endpoint: String,
    token_endpoint: String,
    #[serde(default)]
    userinfo_endpoint: Option<String>,
}

#[derive(Debug, Deserialize)]
struct TokenResponse {
    access_token: String,
    #[serde(default)]
    id_token: Option<String>,
}

#[derive(Debug, Deserialize)]
struct UserInfoClaims {
    sub: String,
    #[serde(default)]
    email: Option<String>,
    #[serde(default)]
    preferred_username: Option<String>,
}

#[derive(Debug, Clone)]
enum FlowState {
    Pending {
        state_param: String,
        code_verifier: String,
        expires_at: i64,
    },
    Completed {
        session: SessionResponse,
        expires_at: i64,
    },
    Failed {
        message: String,
        expires_at: i64,
    },
}

pub struct OidcManager {
    config: OidcConfig,
    http: reqwest::Client,
    discovery: tokio::sync::Mutex<Option<DiscoveryDoc>>,
    flows: Mutex<HashMap<String, FlowState>>,
    state_to_flow: Mutex<HashMap<String, String>>,
}

impl OidcManager {
    pub fn new(config: OidcConfig) -> Self {
        let http = reqwest::Client::builder()
            .timeout(Duration::from_secs(15))
            .build()
            .unwrap_or_else(|_| reqwest::Client::new());
        Self {
            config,
            http,
            discovery: tokio::sync::Mutex::new(None),
            flows: Mutex::new(HashMap::new()),
            state_to_flow: Mutex::new(HashMap::new()),
        }
    }

    pub fn display_name(&self) -> String {
        self.config.display_name.clone()
    }

    async fn get_discovery(&self) -> Result<DiscoveryDoc, String> {
        let mut guard = self.discovery.lock().await;
        if let Some(doc) = guard.as_ref() {
            return Ok(doc.clone());
        }

        let issuer = self.config.issuer.trim_end_matches('/');
        let url = format!("{issuer}/.well-known/openid-configuration");
        let resp = self
            .http
            .get(&url)
            .send()
            .await
            .map_err(|e| format!("failed to fetch OIDC discovery {url}: {e}"))?;
        if !resp.status().is_success() {
            return Err(format!(
                "OIDC discovery {url} returned status {}",
                resp.status()
            ));
        }
        let doc = resp
            .json::<DiscoveryDoc>()
            .await
            .map_err(|e| format!("invalid OIDC discovery document: {e}"))?;
        *guard = Some(doc.clone());
        Ok(doc)
    }

    pub async fn start_flow(&self) -> Result<OidcStartResponse, String> {
        let doc = self.get_discovery().await?;
        self.prune_expired();

        let flow_id = random_urlsafe(24);
        let state_param = random_urlsafe(24);
        let code_verifier = random_urlsafe(32);
        let code_challenge = URL_SAFE_NO_PAD.encode(Sha256::digest(code_verifier.as_bytes()));
        let expires_at = now_ms().saturating_add(FLOW_TTL_MS);

        let redirect_uri = self.config.redirect_uri();
        let query = form_encode(&[
            ("response_type", "code"),
            ("client_id", &self.config.client_id),
            ("redirect_uri", &redirect_uri),
            ("scope", &self.config.scopes),
            ("state", &state_param),
            ("code_challenge", &code_challenge),
            ("code_challenge_method", "S256"),
        ]);

        let sep = if doc.authorization_endpoint.contains('?') {
            "&"
        } else {
            "?"
        };
        let auth_url = format!("{}{sep}{query}", doc.authorization_endpoint);

        {
            let mut flows = self.flows.lock().map_err(|_| "oidc mutex poisoned")?;
            flows.insert(
                flow_id.clone(),
                FlowState::Pending {
                    state_param: state_param.clone(),
                    code_verifier,
                    expires_at,
                },
            );
        }
        {
            let mut map = self
                .state_to_flow
                .lock()
                .map_err(|_| "oidc state mutex poisoned")?;
            map.insert(state_param, flow_id.clone());
        }

        Ok(OidcStartResponse {
            flow_id,
            auth_url,
            expires_at,
        })
    }

    pub async fn handle_callback(
        &self,
        store: &ServerStore,
        code: Option<&str>,
        state_param: Option<&str>,
        error: Option<&str>,
        error_description: Option<&str>,
    ) -> Result<String, String> {
        let Some(state_val) = state_param.filter(|s| !s.is_empty()) else {
            return Err("missing OIDC state parameter".to_string());
        };

        let flow_id = {
            let mut map = self
                .state_to_flow
                .lock()
                .map_err(|_| "oidc state mutex poisoned")?;
            map.remove(state_val)
        }
        .ok_or_else(|| "invalid or expired OIDC login session".to_string())?;

        if let Some(err_code) = error.filter(|s| !s.is_empty()) {
            let msg = match error_description.filter(|s| !s.is_empty()) {
                Some(desc) => format!("{err_code}: {desc}"),
                None => err_code.to_string(),
            };
            self.record_failure(&flow_id, msg.clone());
            return Err(msg);
        }

        let Some(code_val) = code.filter(|s| !s.is_empty()) else {
            let msg = "missing authorization code".to_string();
            self.record_failure(&flow_id, msg.clone());
            return Err(msg);
        };

        let code_verifier = {
            let flows = self.flows.lock().map_err(|_| "oidc mutex poisoned")?;
            match flows.get(&flow_id) {
                Some(FlowState::Pending {
                    state_param: expected,
                    code_verifier,
                    expires_at,
                }) if expected == state_val && *expires_at > now_ms() => code_verifier.clone(),
                _ => {
                    return Err("OIDC login session has expired, please retry from JotLite".into());
                }
            }
        };

        let result = self
            .exchange_and_create_session(store, code_val, &code_verifier)
            .await;

        match result {
            Ok(session) => {
                let email = session.email.clone();
                if let Ok(mut flows) = self.flows.lock() {
                    flows.insert(
                        flow_id,
                        FlowState::Completed {
                            session,
                            expires_at: now_ms().saturating_add(FLOW_TTL_MS),
                        },
                    );
                }
                Ok(email)
            }
            Err(err) => {
                self.record_failure(&flow_id, err.clone());
                Err(err)
            }
        }
    }

    async fn exchange_and_create_session(
        &self,
        store: &ServerStore,
        code: &str,
        code_verifier: &str,
    ) -> Result<SessionResponse, String> {
        let doc = self.get_discovery().await?;
        let redirect_uri = self.config.redirect_uri();

        let mut form = vec![
            ("grant_type", "authorization_code".to_string()),
            ("code", code.to_string()),
            ("redirect_uri", redirect_uri),
            ("client_id", self.config.client_id.clone()),
            ("code_verifier", code_verifier.to_string()),
        ];
        if let Some(secret) = self
            .config
            .client_secret
            .as_ref()
            .filter(|s| !s.trim().is_empty())
        {
            form.push(("client_secret", secret.clone()));
        }

        let token_resp = self
            .http
            .post(&doc.token_endpoint)
            .form(&form)
            .send()
            .await
            .map_err(|e| format!("OIDC token request failed: {e}"))?;

        if !token_resp.status().is_success() {
            let status = token_resp.status();
            let text = token_resp.text().await.unwrap_or_default();
            return Err(format!("OIDC token exchange failed ({status}): {text}"));
        }

        let tokens = token_resp
            .json::<TokenResponse>()
            .await
            .map_err(|e| format!("invalid OIDC token response: {e}"))?;

        let claims = self.resolve_claims(&doc, &tokens).await?;
        let email = claims
            .email
            .filter(|e| !e.trim().is_empty())
            .or_else(|| {
                claims
                    .preferred_username
                    .filter(|u| u.contains('@') && !u.trim().is_empty())
            })
            .ok_or_else(|| {
                "OIDC provider did not return an email claim (ensure 'email' scope is granted)"
                    .to_string()
            })?;

        let (user, token, expires_at) = store
            .authenticate_oidc(
                self.config.issuer.trim_end_matches('/'),
                &claims.sub,
                &email,
                self.config.auto_provision,
            )
            .map_err(|e| format!("failed to create JotLite session for {email}: {e}"))?;

        Ok(SessionResponse {
            token,
            user_id: user.id,
            email: user.email,
            expires_at,
        })
    }

    async fn resolve_claims(
        &self,
        doc: &DiscoveryDoc,
        tokens: &TokenResponse,
    ) -> Result<UserInfoClaims, String> {
        if let Some(userinfo_url) = &doc.userinfo_endpoint {
            let resp = self
                .http
                .get(userinfo_url)
                .bearer_auth(&tokens.access_token)
                .send()
                .await
                .map_err(|e| format!("OIDC userinfo request failed: {e}"))?;
            if resp.status().is_success() {
                if let Ok(claims) = resp.json::<UserInfoClaims>().await {
                    return Ok(claims);
                }
            }
        }

        if let Some(id_token) = &tokens.id_token {
            if let Some(claims) = decode_jwt_payload(id_token) {
                return Ok(claims);
            }
        }

        Err("unable to obtain user identity from OIDC userinfo or id_token".to_string())
    }

    pub fn poll(&self, flow_id: &str) -> OidcPollResponse {
        self.prune_expired();
        let Ok(mut flows) = self.flows.lock() else {
            return OidcPollResponse::Error {
                message: "internal OIDC state lock error".to_string(),
            };
        };

        let now = now_ms();
        match flows.get(flow_id) {
            None => OidcPollResponse::Expired,
            Some(FlowState::Pending { expires_at, .. }) => {
                if *expires_at <= now {
                    flows.remove(flow_id);
                    OidcPollResponse::Expired
                } else {
                    OidcPollResponse::Pending
                }
            }
            Some(FlowState::Completed { .. }) => {
                if let Some(FlowState::Completed { session, .. }) = flows.remove(flow_id) {
                    OidcPollResponse::Completed { session }
                } else {
                    OidcPollResponse::Expired
                }
            }
            Some(FlowState::Failed { .. }) => {
                if let Some(FlowState::Failed { message, .. }) = flows.remove(flow_id) {
                    OidcPollResponse::Error { message }
                } else {
                    OidcPollResponse::Expired
                }
            }
        }
    }

    fn record_failure(&self, flow_id: &str, message: String) {
        if let Ok(mut flows) = self.flows.lock() {
            flows.insert(
                flow_id.to_string(),
                FlowState::Failed {
                    message,
                    expires_at: now_ms().saturating_add(FLOW_TTL_MS),
                },
            );
        }
    }

    fn prune_expired(&self) {
        let now = now_ms();
        if let Ok(mut flows) = self.flows.lock() {
            let mut expired_states = Vec::new();
            flows.retain(|_, v| match v {
                FlowState::Pending {
                    state_param,
                    expires_at,
                    ..
                } => {
                    if *expires_at <= now {
                        expired_states.push(state_param.clone());
                        false
                    } else {
                        true
                    }
                }
                FlowState::Completed { expires_at, .. } | FlowState::Failed { expires_at, .. } => {
                    *expires_at > now
                }
            });
            if !expired_states.is_empty() {
                if let Ok(mut map) = self.state_to_flow.lock() {
                    for s in expired_states {
                        map.remove(&s);
                    }
                }
            }
        }
    }
}

pub fn render_callback_html(success: bool, title: &str, detail: &str) -> String {
    let accent = if success { "#16a34a" } else { "#dc2626" };
    let icon = if success { "✓" } else { "✕" };
    let title_esc = escape_html(title);
    let detail_esc = escape_html(detail);
    format!(
        r#"<!doctype html>
<html lang="zh-CN">
<head>
  <meta charset="utf-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1" />
  <title>JotLite — {title_esc}</title>
  <style>
    :root {{ color-scheme: light dark; }}
    body {{
      margin: 0; min-height: 100vh; display: grid; place-items: center;
      font-family: system-ui, -apple-system, "Segoe UI", sans-serif;
      background: Canvas; color: CanvasText; padding: 24px;
    }}
    main {{
      max-width: 420px; width: 100%; text-align: center;
      border: 1px solid color-mix(in srgb, CanvasText 16%, transparent);
      border-radius: 14px; padding: 28px 24px;
    }}
    .badge {{
      width: 48px; height: 48px; margin: 0 auto 14px; border-radius: 999px;
      display: grid; place-items: center; font-size: 24px; font-weight: 700;
      color: #fff; background: {accent};
    }}
    h1 {{ margin: 0 0 8px; font-size: 20px; }}
    p {{ margin: 0; opacity: 0.78; font-size: 14px; line-height: 1.6; }}
  </style>
</head>
<body>
  <main>
    <div class="badge" aria-hidden="true">{icon}</div>
    <h1>{title_esc}</h1>
    <p>{detail_esc}</p>
  </main>
</body>
</html>"#
    )
}

fn decode_jwt_payload(jwt: &str) -> Option<UserInfoClaims> {
    let part = jwt.split('.').nth(1)?;
    let bytes = URL_SAFE_NO_PAD.decode(part).ok()?;
    serde_json::from_slice::<UserInfoClaims>(&bytes).ok()
}

fn random_urlsafe(num_bytes: usize) -> String {
    let mut buf = vec![0u8; num_bytes];
    rand::rngs::OsRng.fill_bytes(&mut buf);
    URL_SAFE_NO_PAD.encode(buf)
}

fn form_encode(pairs: &[(&str, &str)]) -> String {
    pairs
        .iter()
        .map(|(k, v)| format!("{}={}", pct_encode(k), pct_encode(v)))
        .collect::<Vec<_>>()
        .join("&")
}

fn pct_encode(input: &str) -> String {
    let mut out = String::with_capacity(input.len());
    for b in input.bytes() {
        match b {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'_' | b'.' | b'~' => {
                out.push(b as char);
            }
            _ => {
                out.push_str(&format!("%{b:02X}"));
            }
        }
    }
    out
}

fn escape_html(s: &str) -> String {
    s.replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
        .replace('"', "&quot;")
        .replace('\'', "&#39;")
}
