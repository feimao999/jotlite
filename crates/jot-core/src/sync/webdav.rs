//! Standard WebDAV incremental two-way sync client (compatible with Nextcloud, Nutstore/坚果云,
//! Synology NAS, Alist, Apache/Nginx WebDAV).
//!
//! Remote directory layout under configured WebDAV URL:
//! - `sync_info.json`     : E2EE master keys metadata (`SyncInfo`)
//! - `items/<id>.json`    : Item envelope JSON (plaintext or E2EE-encrypted)
//! - `resources/<id>`     : Raw or E2EE-encrypted binary attachment blob

use std::collections::{HashMap, HashSet};
use std::str::FromStr;
use std::sync::atomic::{AtomicBool, Ordering};

use futures::stream::{self, StreamExt};
use jot_model::{ItemEnvelope, ItemType, JotId, SyncInfo};
use quick_xml::events::Event;
use quick_xml::Reader;
use reqwest::{Method, StatusCode};
use serde::{Deserialize, Serialize};

use super::{NetOptions, SyncProgress, SyncReport};
use crate::store::{RemoteChange, Store};
use crate::{CoreError, CoreResult};

const KV_WEBDAV_REMOTE_STATE: &str = "webdav_remote_state";

#[derive(Debug, Clone, Serialize, Deserialize)]
struct WebDavItemDoc {
    id: JotId,
    item_type: ItemType,
    rev: i64,
    envelope: ItemEnvelope,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct KnownRemoteEntry {
    tag: String,
    item_type: u8,
    rev: i64,
}

#[derive(Clone)]
pub struct WebDavSyncClient {
    base_url: String,
    username: String,
    password: String,
    http: reqwest::Client,
    net: NetOptions,
}

impl WebDavSyncClient {
    pub fn new(
        base_url: impl Into<String>,
        username: impl Into<String>,
        password: impl Into<String>,
        net: NetOptions,
    ) -> CoreResult<Self> {
        let normalized = super::validate_http_url(&base_url.into(), "WebDAV 地址")?;
        let http = net.build_http_client()?;
        Ok(Self {
            base_url: normalized,
            username: username.into(),
            password: password.into(),
            http,
            net,
        })
    }

    fn apply_auth(&self, req: reqwest::RequestBuilder) -> reqwest::RequestBuilder {
        if !self.username.is_empty() || !self.password.is_empty() {
            req.basic_auth(&self.username, Some(&self.password))
        } else {
            req
        }
    }

    /// Verifies WebDAV reachability, credentials, and WebDAV protocol support via `PROPFIND Depth: 0`.
    pub async fn check_config(&self) -> CoreResult<String> {
        let method = Method::from_bytes(b"PROPFIND")
            .map_err(|e| CoreError::Internal(format!("invalid HTTP method: {e}")))?;
        let req = self
            .apply_auth(self.http.request(method, format!("{}/", self.base_url)))
            .header("Depth", "0")
            .header("Content-Type", "application/xml; charset=utf-8")
            .body(r#"<?xml version="1.0" encoding="utf-8"?><d:propfind xmlns:d="DAV:"><d:prop><d:resourcetype/></d:prop></d:propfind>"#);

        let resp = req
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("WebDAV connection failed: {e}")))?;

        match resp.status() {
            StatusCode::UNAUTHORIZED | StatusCode::FORBIDDEN => Err(CoreError::Unauthorized),
            s if s.is_success() || s.as_u16() == 207 => {
                Ok(format!("WebDAV connected: {}", self.base_url))
            }
            s => {
                let text = resp.text().await.unwrap_or_default();
                Err(CoreError::Sync(format!(
                    "WebDAV PROPFIND failed ({s}): {}",
                    text.chars().take(200).collect::<String>()
                )))
            }
        }
    }

    async fn ensure_dir(&self, sub: &str) -> CoreResult<()> {
        let method = Method::from_bytes(b"MKCOL")
            .map_err(|e| CoreError::Internal(format!("invalid HTTP method: {e}")))?;
        let url = format!("{}/{}/", self.base_url, sub.trim_matches('/'));
        let resp = self
            .apply_auth(self.http.request(method, &url))
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("MKCOL {sub} failed: {e}")))?;

        match resp.status() {
            StatusCode::UNAUTHORIZED | StatusCode::FORBIDDEN => Err(CoreError::Unauthorized),
            StatusCode::CREATED
            | StatusCode::OK
            | StatusCode::NO_CONTENT
            | StatusCode::METHOD_NOT_ALLOWED
            | StatusCode::MOVED_PERMANENTLY
            | StatusCode::CONFLICT => Ok(()),
            s => {
                let body = resp.text().await.unwrap_or_default();
                Err(CoreError::Sync(format!("MKCOL {sub} failed ({s}): {body}")))
            }
        }
    }

    async fn propfind_items(&self) -> CoreResult<HashMap<JotId, String>> {
        let method = Method::from_bytes(b"PROPFIND")
            .map_err(|e| CoreError::Internal(format!("invalid HTTP method: {e}")))?;
        let url = format!("{}/items/", self.base_url);
        let resp = self
            .apply_auth(self.http.request(method, &url))
            .header("Depth", "1")
            .header("Content-Type", "application/xml; charset=utf-8")
            .body(r#"<?xml version="1.0" encoding="utf-8"?><d:propfind xmlns:d="DAV:"><d:prop><d:getetag/><d:getlastmodified/><d:getcontentlength/></d:prop></d:propfind>"#)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("WebDAV PROPFIND items/ failed: {e}")))?;

        if resp.status() == StatusCode::UNAUTHORIZED || resp.status() == StatusCode::FORBIDDEN {
            return Err(CoreError::Unauthorized);
        }
        if resp.status() == StatusCode::NOT_FOUND {
            return Ok(HashMap::new());
        }
        if !resp.status().is_success() && resp.status().as_u16() != 207 {
            let s = resp.status();
            let text = resp.text().await.unwrap_or_default();
            return Err(CoreError::Sync(format!(
                "WebDAV PROPFIND items/ failed ({s}): {text}"
            )));
        }

        let xml = resp
            .text()
            .await
            .map_err(|e| CoreError::Sync(format!("failed to read PROPFIND XML: {e}")))?;
        Ok(parse_propfind_item_tags(&xml))
    }

    async fn get_bytes(&self, rel: &str) -> CoreResult<Option<Vec<u8>>> {
        let url = format!("{}/{}", self.base_url, rel.trim_start_matches('/'));
        let resp = self
            .apply_auth(self.http.get(&url))
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("WebDAV GET {rel} failed: {e}")))?;

        if resp.status() == StatusCode::UNAUTHORIZED || resp.status() == StatusCode::FORBIDDEN {
            return Err(CoreError::Unauthorized);
        }
        if resp.status() == StatusCode::NOT_FOUND {
            return Ok(None);
        }
        if !resp.status().is_success() {
            let s = resp.status();
            let body = resp.text().await.unwrap_or_default();
            return Err(CoreError::Sync(format!(
                "WebDAV GET {rel} failed ({s}): {body}"
            )));
        }
        let bytes = resp
            .bytes()
            .await
            .map_err(|e| CoreError::Sync(format!("WebDAV read {rel} failed: {e}")))?;
        Ok(Some(bytes.to_vec()))
    }

    /// Downloads a single attachment blob (`resources/<id>`) on demand.
    pub async fn get_blob(&self, id: JotId) -> CoreResult<Option<Vec<u8>>> {
        self.get_bytes(&format!("resources/{}", id.to_hex())).await
    }

    async fn put_bytes(
        &self,
        rel: &str,
        data: Vec<u8>,
        content_type: &str,
    ) -> CoreResult<Option<String>> {
        let url = format!("{}/{}", self.base_url, rel.trim_start_matches('/'));
        let resp = self
            .apply_auth(self.http.put(&url))
            .header("Content-Type", content_type)
            .body(data)
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("WebDAV PUT {rel} failed: {e}")))?;

        if resp.status() == StatusCode::UNAUTHORIZED || resp.status() == StatusCode::FORBIDDEN {
            return Err(CoreError::Unauthorized);
        }
        if !resp.status().is_success() {
            let s = resp.status();
            let body = resp.text().await.unwrap_or_default();
            return Err(CoreError::Sync(format!(
                "WebDAV PUT {rel} failed ({s}): {body}"
            )));
        }
        let etag = resp
            .headers()
            .get("etag")
            .and_then(|v| v.to_str().ok())
            .map(|s| s.trim_matches('"').to_string());
        Ok(etag)
    }

    async fn delete_path(&self, rel: &str) -> CoreResult<()> {
        let url = format!("{}/{}", self.base_url, rel.trim_start_matches('/'));
        let resp = self
            .apply_auth(self.http.delete(&url))
            .send()
            .await
            .map_err(|e| CoreError::Sync(format!("WebDAV DELETE {rel} failed: {e}")))?;

        if resp.status() == StatusCode::UNAUTHORIZED || resp.status() == StatusCode::FORBIDDEN {
            return Err(CoreError::Unauthorized);
        }
        if resp.status() == StatusCode::NOT_FOUND || resp.status().is_success() {
            return Ok(());
        }
        let s = resp.status();
        let body = resp.text().await.unwrap_or_default();
        Err(CoreError::Sync(format!(
            "WebDAV DELETE {rel} failed ({s}): {body}"
        )))
    }

    /// Executes a complete incremental two-way sync cycle against WebDAV.
    pub async fn sync<F>(&self, store: &Store, on_progress: F) -> CoreResult<SyncReport>
    where
        F: FnMut(SyncProgress),
    {
        let never = AtomicBool::new(false);
        self.sync_with_cancel(store, &never, on_progress).await
    }

    pub async fn sync_with_cancel<F>(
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

        // Phase 0: Ensure remote collections exist.
        self.ensure_dir("items").await?;
        self.ensure_dir("resources").await?;
        check_cancel()?;

        // Phase 1: Exchange E2EE `sync_info.json`.
        if let Some(raw_info) = self.get_bytes("sync_info.json").await? {
            if let Ok(remote_info) = serde_json::from_slice::<SyncInfo>(&raw_info) {
                store.merge_remote_sync_info(&remote_info)?;
            }
        }
        if store.is_sync_info_dirty()? {
            let local_info = store.build_local_sync_info()?;
            let bytes = serde_json::to_vec(&local_info)?;
            self.put_bytes("sync_info.json", bytes, "application/json")
                .await?;
            store.clear_sync_info_dirty()?;
        }

        // Load previously synced remote ETag state.
        let mut known_remote: HashMap<String, KnownRemoteEntry> = store
            .get_kv(KV_WEBDAV_REMOTE_STATE)?
            .and_then(|s| serde_json::from_str(&s).ok())
            .unwrap_or_default();

        // Phase 2: PROPFIND remote `items/` directory.
        let mut remote_tags = self.propfind_items().await?;

        // Wipe-out fail-safe: refuse to wipe local notes if remote suddenly returned empty.
        if self.net.wipe_out_fail_safe
            && remote_tags.is_empty()
            && known_remote.len() >= 5
            && store.all_note_ids()?.len() >= 5
        {
            return Err(CoreError::Sync(
                "Fail-safe triggered: remote WebDAV folder appears empty while local vault has notes. Disable fail-safe in Options -> Sync (Advanced) if you intentionally wiped remote."
                    .to_string(),
            ));
        }

        // Phase 3: Push local dirty items.
        check_cancel()?;
        let dirty = store.list_dirty_items()?;
        let dirty_total = dirty.len();
        if !dirty.is_empty() {
            on_progress(SyncProgress::Pushing {
                done: 0,
                total: dirty_total,
            });
        }

        let mut conflicted_ids: HashSet<JotId> = HashSet::new();
        let mut pushed_ids: HashSet<JotId> = HashSet::new();
        let mut pushed_done = 0usize;

        for item in dirty {
            check_cancel()?;
            let id_hex = item.item_id.to_hex();
            let remote_tag = remote_tags.get(&item.item_id).cloned();
            let known = known_remote.get(&id_hex).cloned();

            // Detect concurrent remote modification (ETag changed since last sync).
            let remote_changed = match (&remote_tag, &known) {
                (Some(rt), Some(k)) => rt != &k.tag,
                (Some(_), None) => !item.deleted_locally,
                _ => false,
            };

            if remote_changed {
                if item.item_type == ItemType::Note && !item.deleted_locally {
                    let _ = store.handle_note_conflict(item.item_id)?;
                } else {
                    store.clear_dirty(item.item_id)?;
                }
                report.conflicts += 1;
                conflicted_ids.insert(item.item_id);
                continue;
            }

            if item.deleted_locally {
                self.delete_path(&format!("items/{id_hex}.json")).await?;
                if item.item_type == ItemType::Resource {
                    let _ = self.delete_path(&format!("resources/{id_hex}")).await;
                }
                remote_tags.remove(&item.item_id);
                known_remote.remove(&id_hex);
                store.mark_synced(item.item_id, item.item_type, item.rev + 1, true)?;
                report.pushed += 1;
                pushed_ids.insert(item.item_id);
                continue;
            }

            let Some(plain_envelope) = item.envelope else {
                continue;
            };
            let outgoing_env = store.prepare_outgoing_envelope(item.item_id, plain_envelope)?;
            if item.item_type == ItemType::Resource {
                if let Some(blob) = store.read_raw_blob(item.item_id)? {
                    let out_blob = store.prepare_outgoing_blob(item.item_id, blob)?;
                    self.put_bytes(
                        &format!("resources/{id_hex}"),
                        out_blob,
                        "application/octet-stream",
                    )
                    .await?;
                }
            }

            let next_rev = item.rev + 1;
            let doc = WebDavItemDoc {
                id: item.item_id,
                item_type: item.item_type,
                rev: next_rev,
                envelope: outgoing_env,
            };
            let body_bytes = serde_json::to_vec(&doc)?;
            let new_etag = self
                .put_bytes(
                    &format!("items/{id_hex}.json"),
                    body_bytes,
                    "application/json",
                )
                .await?;

            store.mark_synced(item.item_id, item.item_type, next_rev, false)?;
            if let Some(etag) = new_etag {
                remote_tags.insert(item.item_id, etag.clone());
                known_remote.insert(
                    id_hex,
                    KnownRemoteEntry {
                        tag: etag,
                        item_type: item.item_type.as_u8(),
                        rev: next_rev,
                    },
                );
            }
            report.pushed += 1;
            pushed_ids.insert(item.item_id);
            pushed_done += 1;
            on_progress(SyncProgress::Pushing {
                done: pushed_done,
                total: dirty_total,
            });
        }

        // Refresh PROPFIND if any server omitted ETag on PUT so we record accurate server tags.
        let need_tag_refresh = pushed_ids
            .iter()
            .any(|id| !known_remote.contains_key(&id.to_hex()) && remote_tags.contains_key(id));
        if need_tag_refresh || !pushed_ids.is_empty() {
            if let Ok(fresh) = self.propfind_items().await {
                for id in &pushed_ids {
                    if let Some(tag) = fresh.get(id) {
                        known_remote
                            .entry(id.to_hex())
                            .and_modify(|e| e.tag = tag.clone())
                            .or_insert(KnownRemoteEntry {
                                tag: tag.clone(),
                                item_type: 1,
                                rev: 1,
                            });
                    }
                }
                remote_tags = fresh;
            }
        }

        // Phase 4: Pull remote additions/updates and propagate remote deletions.
        let mut to_download: Vec<(JotId, String)> = Vec::new();
        for (&id, tag) in &remote_tags {
            if pushed_ids.contains(&id) {
                continue;
            }
            let id_hex = id.to_hex();
            let unchanged = !conflicted_ids.contains(&id)
                && known_remote.get(&id_hex).is_some_and(|k| &k.tag == tag);
            if !unchanged {
                to_download.push((id, tag.clone()));
            }
        }

        let download_blobs = !matches!(
            self.net.resource_download_mode.as_str(),
            "manual" | "on_demand"
        );
        let concurrency = self.net.max_concurrent_connections.clamp(1, 20);

        struct FetchedDavItem {
            id: JotId,
            tag: String,
            doc: Option<WebDavItemDoc>,
            blob: Option<Vec<u8>>,
        }

        let downloaded: Vec<CoreResult<FetchedDavItem>> =
            stream::iter(to_download.into_iter().map(|(id, tag)| async move {
                if cancel.load(Ordering::Relaxed) {
                    return Err(CoreError::SyncCancelled);
                }
                let raw = self
                    .get_bytes(&format!("items/{}.json", id.to_hex()))
                    .await?;
                let doc = match raw {
                    Some(b) => Some(serde_json::from_slice::<WebDavItemDoc>(&b)?),
                    None => None,
                };
                let blob = if download_blobs {
                    if let Some(ref d) = doc {
                        if d.item_type == ItemType::Resource {
                            if cancel.load(Ordering::Relaxed) {
                                return Err(CoreError::SyncCancelled);
                            }
                            self.get_bytes(&format!("resources/{}", id.to_hex()))
                                .await?
                        } else {
                            None
                        }
                    } else {
                        None
                    }
                } else {
                    None
                };
                Ok(FetchedDavItem { id, tag, doc, blob })
            }))
            .buffer_unordered(concurrency)
            .collect()
            .await;

        check_cancel()?;
        let mut blobs_done = 0usize;
        let mut remote_changes: Vec<RemoteChange> = Vec::new();
        for res in downloaded {
            let item = res?;
            if let Some(doc) = item.doc {
                let was_encrypted = matches!(doc.envelope, ItemEnvelope::Encrypted { .. });
                let plain_env = store.decode_incoming_envelope(doc.id, doc.envelope)?;
                if let Some(blob_bytes) = item.blob {
                    let plain_blob =
                        store.decode_incoming_blob(doc.id, blob_bytes, was_encrypted)?;
                    store.write_resource_blob(doc.id, &plain_blob)?;
                    blobs_done += 1;
                }
                known_remote.insert(
                    doc.id.to_hex(),
                    KnownRemoteEntry {
                        tag: item.tag,
                        item_type: doc.item_type.as_u8(),
                        rev: doc.rev,
                    },
                );
                remote_changes.push(RemoteChange::Upsert {
                    id: doc.id,
                    item_type: doc.item_type,
                    rev: doc.rev,
                    envelope: plain_env,
                });
            } else {
                known_remote.remove(&item.id.to_hex());
            }
        }

        // Detect remote deletions (items present in `known_remote` but absent from `remote_tags`).
        let mut deleted_keys = Vec::new();
        for (id_hex, entry) in &known_remote {
            if let Ok(id) = JotId::from_str(id_hex) {
                if !remote_tags.contains_key(&id) && !pushed_ids.contains(&id) {
                    if let Ok(ty) = ItemType::try_from(entry.item_type) {
                        remote_changes.push(RemoteChange::Delete {
                            id,
                            item_type: ty,
                            rev: entry.rev + 1,
                        });
                    }
                    deleted_keys.push(id_hex.clone());
                }
            }
        }
        for k in deleted_keys {
            known_remote.remove(&k);
        }

        // Apply folders before notes/other items.
        remote_changes.sort_by_key(|c| match c {
            RemoteChange::Upsert {
                item_type: ItemType::Folder,
                ..
            } => 0,
            RemoteChange::Upsert { .. } => 1,
            RemoteChange::Delete { .. } => 2,
        });

        let (applied, deleted) = store.apply_remote_changes(&remote_changes, None)?;
        report.pulled += applied;
        report.deleted += deleted;

        // Persist updated WebDAV remote ETag cache.
        store.set_kv(
            KV_WEBDAV_REMOTE_STATE,
            &serde_json::to_string(&known_remote)?,
        )?;

        on_progress(SyncProgress::Pulling {
            cursor: 0,
            fetched: report.pulled + report.deleted,
            blobs_done,
            blobs_total: blobs_done,
        });
        on_progress(SyncProgress::Completed {
            report: report.clone(),
        });
        Ok(report)
    }
}

/// Parses a WebDAV `PROPFIND Depth: 1` XML `<multistatus>` document into `JotId -> etag_or_mtime`.
fn parse_propfind_item_tags(xml: &str) -> HashMap<JotId, String> {
    let mut reader = Reader::from_str(xml);
    reader.config_mut().trim_text(true);

    let mut out = HashMap::new();
    let mut in_response = false;
    let mut current_field: Option<&'static str> = None;
    let mut href = String::new();
    let mut etag = String::new();
    let mut last_mod = String::new();
    let mut content_len = String::new();

    loop {
        match reader.read_event() {
            Ok(Event::Start(e)) => {
                let local = local_xml_name(e.name().as_ref());
                if local.eq_ignore_ascii_case("response") {
                    in_response = true;
                    href.clear();
                    etag.clear();
                    last_mod.clear();
                    content_len.clear();
                } else if in_response {
                    current_field = match local.to_ascii_lowercase().as_str() {
                        "href" => Some("href"),
                        "getetag" => Some("etag"),
                        "getlastmodified" => Some("lastmod"),
                        "getcontentlength" => Some("len"),
                        _ => None,
                    };
                }
            }
            Ok(Event::Text(e)) => {
                if let (true, Some(field)) = (in_response, current_field) {
                    let t = e.as_ref();
                    match field {
                        "href" => href.push_str(t),
                        "etag" => etag.push_str(t),
                        "lastmod" => last_mod.push_str(t),
                        "len" => content_len.push_str(t),
                        _ => {}
                    }
                }
            }
            Ok(Event::End(e)) => {
                let local = local_xml_name(e.name().as_ref());
                if local.eq_ignore_ascii_case("response") {
                    if let Some(id) = extract_item_id_from_href(&href) {
                        let tag = if !etag.trim().is_empty() {
                            etag.trim().trim_matches('"').to_string()
                        } else if !last_mod.trim().is_empty() {
                            format!("{}:{}", last_mod.trim(), content_len.trim())
                        } else {
                            format!("len:{}", content_len.trim())
                        };
                        out.insert(id, tag);
                    }
                    in_response = false;
                    current_field = None;
                } else {
                    current_field = None;
                }
            }
            Ok(Event::Eof) => break,
            Err(_) => break,
            _ => {}
        }
    }

    out
}

fn local_xml_name(raw: &str) -> String {
    match raw.rsplit_once(':') {
        Some((_, local)) => local.to_string(),
        None => raw.to_string(),
    }
}

fn extract_item_id_from_href(href: &str) -> Option<JotId> {
    let clean = href.trim().trim_end_matches('/');
    let file = clean.rsplit('/').next()?;
    let stem = file.strip_suffix(".json")?;
    JotId::from_str(stem).ok()
}
