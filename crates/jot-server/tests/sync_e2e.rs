//! End-to-end server API and dual-client synchronization integration tests.

use std::sync::Arc;

use base64::engine::general_purpose::STANDARD;
use base64::Engine;
use jot_core::{NoteUpdate, Store, SyncClient, CONFLICTS_FOLDER_TITLE};
use jot_model::{
    CreateShareRequest, ItemEnvelope, JotId, Note, NoteSort, OidcPollResponse,
    SharedResourceUpload, SyncInfo,
};
use jot_server::{build_router, AppState, Config, OidcConfig, ServerStore};
use reqwest::StatusCode;
use tempfile::TempDir;
use tokio::net::TcpListener;

struct TestServer {
    base_url: String,
    _dir: TempDir,
    store: Arc<ServerStore>,
}

async fn spawn_test_server() -> TestServer {
    spawn_test_server_with_oidc(None).await
}

async fn spawn_test_server_with_oidc(oidc: Option<OidcConfig>) -> TestServer {
    let dir = TempDir::new().unwrap();
    let cfg = Config {
        listen: "127.0.0.1:0".to_string(),
        data_dir: dir.path().to_path_buf(),
        session_ttl_days: 30,
        max_body_mb: 16,
        cors_origin: None,
        oidc,
    };
    let store = Arc::new(
        ServerStore::open(&cfg.db_path(), &cfg.blobs_dir(), cfg.session_ttl_days).unwrap(),
    );
    let app = build_router(AppState::new(store.clone(), &cfg), &cfg);
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();

    tokio::spawn(async move {
        axum::serve(listener, app).await.unwrap();
    });

    TestServer {
        base_url: format!("http://{addr}"),
        _dir: dir,
        store,
    }
}

#[tokio::test]
async fn server_api_auth_if_match_delta_info_and_blobs() {
    let srv = spawn_test_server().await;
    srv.store
        .create_user("alice@example.com", "secret-pass-123")
        .unwrap();

    let http = reqwest::Client::new();

    // Ping succeeds without auth
    let ping = http
        .get(format!("{}/api/ping", srv.base_url))
        .send()
        .await
        .unwrap();
    assert_eq!(ping.status(), StatusCode::OK);

    // Unauthenticated delta fails with 401
    let unauth = http
        .get(format!("{}/api/items/delta?cursor=0", srv.base_url))
        .send()
        .await
        .unwrap();
    assert_eq!(unauth.status(), StatusCode::UNAUTHORIZED);

    // Bad password fails
    assert!(
        SyncClient::login(&srv.base_url, "alice@example.com", "wrong")
            .await
            .is_err()
    );

    // Valid login succeeds
    let session = SyncClient::login(&srv.base_url, "alice@example.com", "secret-pass-123")
        .await
        .unwrap();
    let token = session.token.clone();

    // Info GET / PUT
    let client = SyncClient::new(&srv.base_url, &token).unwrap();
    let info = client.get_info().await.unwrap();
    assert_eq!(info.version, 1);
    assert!(!info.e2ee_enabled);

    let updated_info = SyncInfo {
        version: 1,
        e2ee_enabled: false,
        active_master_key_id: None,
        master_keys: vec![],
    };
    let put_info = http
        .put(format!("{}/api/info", srv.base_url))
        .header("X-API-AUTH", &token)
        .json(&updated_info)
        .send()
        .await
        .unwrap();
    assert_eq!(put_info.status(), StatusCode::OK);

    // PUT item with If-Match: 0 creates rev 1
    let note = Note::new(None, "API 测试", "内容 v1");
    let env = ItemEnvelope::from_note(&note).unwrap();
    let r1 = http
        .put(format!("{}/api/items/{}", srv.base_url, note.id.to_hex()))
        .header("X-API-AUTH", &token)
        .header("If-Match", "0")
        .json(&env)
        .send()
        .await
        .unwrap();
    assert_eq!(r1.status(), StatusCode::OK);

    // PUT with stale If-Match: 0 returns 412 Precondition Failed
    let r_conflict = http
        .put(format!("{}/api/items/{}", srv.base_url, note.id.to_hex()))
        .header("X-API-AUTH", &token)
        .header("If-Match", "0")
        .json(&env)
        .send()
        .await
        .unwrap();
    assert_eq!(r_conflict.status(), StatusCode::PRECONDITION_FAILED);

    // PUT with matching If-Match: 1 succeeds -> rev 2
    let r2 = http
        .put(format!("{}/api/items/{}", srv.base_url, note.id.to_hex()))
        .header("X-API-AUTH", &token)
        .header("If-Match", "1")
        .json(&env)
        .send()
        .await
        .unwrap();
    assert_eq!(r2.status(), StatusCode::OK);

    // DELETE with stale If-Match: 1 returns 412
    let del_conflict = http
        .delete(format!("{}/api/items/{}", srv.base_url, note.id.to_hex()))
        .header("X-API-AUTH", &token)
        .header("If-Match", "1")
        .send()
        .await
        .unwrap();
    assert_eq!(del_conflict.status(), StatusCode::PRECONDITION_FAILED);

    // DELETE with matching If-Match: 2 succeeds
    let del_ok = http
        .delete(format!("{}/api/items/{}", srv.base_url, note.id.to_hex()))
        .header("X-API-AUTH", &token)
        .header("If-Match", "2")
        .send()
        .await
        .unwrap();
    assert_eq!(del_ok.status(), StatusCode::OK);

    // Binary blob PUT / GET / DELETE
    let blob_id = JotId::new();
    let payload = b"binary-attachment-payload-bytes".to_vec();
    let put_b = http
        .put(format!("{}/api/blobs/{}", srv.base_url, blob_id.to_hex()))
        .header("X-API-AUTH", &token)
        .body(payload.clone())
        .send()
        .await
        .unwrap();
    assert_eq!(put_b.status(), StatusCode::OK);

    let got_b = http
        .get(format!("{}/api/blobs/{}", srv.base_url, blob_id.to_hex()))
        .header("X-API-AUTH", &token)
        .send()
        .await
        .unwrap();
    assert_eq!(got_b.status(), StatusCode::OK);
    assert_eq!(got_b.bytes().await.unwrap().as_ref(), payload.as_slice());

    // Logout revokes token
    client.logout().await.unwrap();
    let after_logout = http
        .get(format!("{}/api/info", srv.base_url))
        .header("X-API-AUTH", &token)
        .send()
        .await
        .unwrap();
    assert_eq!(after_logout.status(), StatusCode::UNAUTHORIZED);
}

#[tokio::test]
async fn dual_client_sync_create_update_delete_and_conflict() {
    let srv = spawn_test_server().await;
    srv.store
        .create_user("sync@example.com", "sync-pass-123")
        .unwrap();

    let sess_a = SyncClient::login(&srv.base_url, "sync@example.com", "sync-pass-123")
        .await
        .unwrap();
    let sess_b = SyncClient::login(&srv.base_url, "sync@example.com", "sync-pass-123")
        .await
        .unwrap();

    let client_a = SyncClient::new(&srv.base_url, &sess_a.token).unwrap();
    let client_b = SyncClient::new(&srv.base_url, &sess_b.token).unwrap();

    let store_a = Store::open_in_memory().unwrap();
    let store_b = Store::open_in_memory().unwrap();

    // 1. Client A creates nested folders + two notes, then syncs.
    let root_f = store_a.create_folder("工作", None).unwrap();
    let sub_f = store_a.create_folder("JotLite", Some(root_f.id)).unwrap();
    let n1 = store_a
        .create_note(Some(sub_f.id), "架构笔记", "第一版内容")
        .unwrap();
    let n2 = store_a
        .create_note(Some(root_f.id), "待删笔记", "稍后删除")
        .unwrap();

    let rep_a1 = client_a.sync_once(&store_a, |_| {}).await.unwrap();
    assert_eq!(rep_a1.pushed, 4);
    assert_eq!(rep_a1.conflicts, 0);

    // 2. Client B syncs and receives both folders and both notes.
    let rep_b1 = client_b.sync_once(&store_b, |_| {}).await.unwrap();
    assert_eq!(rep_b1.pulled, 4);
    assert_eq!(store_b.get_note(n1.id).unwrap().unwrap().body, "第一版内容");
    assert_eq!(
        store_b.get_folder(sub_f.id).unwrap().unwrap().parent_id,
        Some(root_f.id)
    );

    // 3. Client A deletes n2 -> syncs -> Client B syncs and sees deletion.
    store_a.delete_note(n2.id).unwrap();
    let rep_a2 = client_a.sync_once(&store_a, |_| {}).await.unwrap();
    assert_eq!(rep_a2.pushed, 1);

    let rep_b2 = client_b.sync_once(&store_b, |_| {}).await.unwrap();
    assert_eq!(rep_b2.deleted, 1);
    assert!(store_b.get_note(n2.id).unwrap().is_none());

    // 4. Both A and B edit n1 concurrently while offline!
    store_a
        .update_note(
            n1.id,
            NoteUpdate {
                body: Some("来自 A 的版本".to_string()),
                ..Default::default()
            },
        )
        .unwrap();
    store_b
        .update_note(
            n1.id,
            NoteUpdate {
                body: Some("来自 B 的冲突版本".to_string()),
                ..Default::default()
            },
        )
        .unwrap();

    // A syncs first -> succeeds and becomes authoritative rev 2 (plus 1 auto-saved revision snapshot).
    let rep_a3 = client_a.sync_once(&store_a, |_| {}).await.unwrap();
    assert_eq!(rep_a3.pushed, 2);
    assert_eq!(rep_a3.conflicts, 0);

    // B syncs second -> hits 412 conflict, preserves B's edit in "冲突" folder,
    // pulls A's authoritative version onto n1, and pushes the conflict copy + folder!
    let rep_b3 = client_b.sync_once(&store_b, |_| {}).await.unwrap();
    assert_eq!(rep_b3.conflicts, 1);

    // Original note on B now has A's authoritative content.
    let b_orig = store_b.get_note(n1.id).unwrap().unwrap();
    assert_eq!(b_orig.body, "来自 A 的版本");

    // B has a conflict copy inside the "冲突" folder with B's local edits intact.
    let b_folders = store_b.list_folders().unwrap();
    let conflict_folder = b_folders
        .iter()
        .find(|f| f.title == CONFLICTS_FOLDER_TITLE)
        .expect("Conflicts folder should exist on B");
    let conflict_notes = store_b
        .list_notes(Some(conflict_folder.id), NoteSort::UpdatedDesc, 0, 20)
        .unwrap();
    assert_eq!(conflict_notes.len(), 1);
    assert!(conflict_notes[0].is_conflict);
    let conflict_full = store_b.get_note(conflict_notes[0].id).unwrap().unwrap();
    assert_eq!(conflict_full.body, "来自 B 的冲突版本");
    assert_eq!(conflict_full.conflict_original_id, Some(n1.id));

    // A syncs once more and also receives the conflict folder + conflict copy!
    let rep_a4 = client_a.sync_once(&store_a, |_| {}).await.unwrap();
    assert!(rep_a4.pulled >= 2);
    let a_conflict_full = store_a.get_note(conflict_full.id).unwrap().unwrap();
    assert_eq!(a_conflict_full.body, "来自 B 的冲突版本");
}

#[tokio::test]
async fn paginated_delta_sync_over_200_items() {
    let srv = spawn_test_server().await;
    srv.store
        .create_user("bulk@example.com", "bulk-pass-123")
        .unwrap();
    let sess = SyncClient::login(&srv.base_url, "bulk@example.com", "bulk-pass-123")
        .await
        .unwrap();
    let client = SyncClient::new(&srv.base_url, &sess.token).unwrap();

    let store_a = Store::open_in_memory().unwrap();
    let folder = store_a.create_folder("批量测试", None).unwrap();
    for i in 0..215 {
        store_a
            .create_note(
                Some(folder.id),
                format!("笔记 #{i}"),
                format!("第 {i} 条正文"),
            )
            .unwrap();
    }

    let push_report = client.sync_once(&store_a, |_| {}).await.unwrap();
    assert_eq!(push_report.pushed, 216);

    // Fresh client B pulls across multiple delta pages (page size = 200).
    let store_b = Store::open_in_memory().unwrap();
    let pull_report = client.sync_once(&store_b, |_| {}).await.unwrap();
    assert_eq!(pull_report.pulled, 216);
    assert_eq!(store_b.all_note_ids().unwrap().len(), 215);
}

#[tokio::test]
async fn dual_client_sync_resources_tags_todos_and_trash() {
    let srv = spawn_test_server().await;
    srv.store
        .create_user("p2@example.com", "p2-pass-123")
        .unwrap();
    let sess_a = SyncClient::login(&srv.base_url, "p2@example.com", "p2-pass-123")
        .await
        .unwrap();
    let sess_b = SyncClient::login(&srv.base_url, "p2@example.com", "p2-pass-123")
        .await
        .unwrap();

    let client_a = SyncClient::new(&srv.base_url, &sess_a.token).unwrap();
    let client_b = SyncClient::new(&srv.base_url, &sess_b.token).unwrap();

    let store_a = Store::open_in_memory().unwrap();
    let store_b = Store::open_in_memory().unwrap();

    let folder = store_a.create_folder("附件与标签", None).unwrap();
    let img_bytes = b"\x89PNG\r\n\x1a\nSYNC_IMAGE_BYTES_12345".to_vec();
    let res = store_a
        .create_resource("pic.png", "image/png", &img_bytes)
        .unwrap();
    let todo = store_a
        .create_todo(
            Some(folder.id),
            "上传截图",
            format!("![pic](:/{})", res.id),
            Some(1_850_000_000_000),
        )
        .unwrap();
    store_a.add_tag_to_note(todo.id, "P2验收").unwrap();

    client_a.sync_once(&store_a, |_| {}).await.unwrap();
    client_b.sync_once(&store_b, |_| {}).await.unwrap();

    // Client B should have the todo, tag, and exact binary blob bytes!
    let b_note = store_b.get_note(todo.id).unwrap().unwrap();
    assert!(b_note.is_todo);
    assert_eq!(b_note.todo_due, Some(1_850_000_000_000));

    let b_tags = store_b.get_note_tags(todo.id).unwrap();
    assert_eq!(b_tags.len(), 1);
    assert_eq!(b_tags[0].title, "P2验收");

    let (b_res, b_blob) = store_b.read_resource_blob(res.id).unwrap().unwrap();
    assert_eq!(b_res.filename, "pic.png");
    assert_eq!(b_blob, img_bytes);

    // Client B moves note to Trash -> sync -> Client A sees it in Trash!
    store_b.trash_note(todo.id).unwrap();
    client_b.sync_once(&store_b, |_| {}).await.unwrap();
    client_a.sync_once(&store_a, |_| {}).await.unwrap();

    assert_eq!(store_a.trash_count().unwrap(), 1);
    assert!(store_a
        .list_notes(Some(folder.id), NoteSort::UpdatedDesc, 0, 20)
        .unwrap()
        .is_empty());
}

#[tokio::test]
async fn dual_client_e2ee_sync_encrypts_items_blobs_and_revisions() {
    let srv = spawn_test_server().await;
    let user = srv
        .store
        .create_user("e2ee@example.com", "login-pass-123")
        .unwrap();

    let sess_a = SyncClient::login(&srv.base_url, "e2ee@example.com", "login-pass-123")
        .await
        .unwrap();
    let sess_b = SyncClient::login(&srv.base_url, "e2ee@example.com", "login-pass-123")
        .await
        .unwrap();
    let sess_c = SyncClient::login(&srv.base_url, "e2ee@example.com", "login-pass-123")
        .await
        .unwrap();

    let client_a = SyncClient::new(&srv.base_url, &sess_a.token).unwrap();
    let client_b = SyncClient::new(&srv.base_url, &sess_b.token).unwrap();
    let client_c = SyncClient::new(&srv.base_url, &sess_c.token).unwrap();

    let store_a = Store::open_in_memory().unwrap();
    store_a.set_revision_interval_ms(0).unwrap();

    let folder = store_a.create_folder("加密笔记本", None).unwrap();
    let secret_bytes = b"\x89PNG\r\n\x1a\nTOP_SECRET_ATTACHMENT_BYTES_999".to_vec();
    let res = store_a
        .create_resource("secret.png", "image/png", &secret_bytes)
        .unwrap();
    let note = store_a
        .create_note(Some(folder.id), "绝密初稿", "初稿内容：银行卡号与私钥")
        .unwrap();
    store_a
        .update_note(
            note.id,
            NoteUpdate {
                title: Some("绝密终稿".into()),
                body: Some(format!("终稿内容：见附件 ![s](:/{})", res.id)),
                ..Default::default()
            },
        )
        .unwrap();

    // Enable E2EE on client A and sync.
    let st_a = store_a.enable_e2ee("master-pass-v1").unwrap();
    assert!(st_a.enabled && st_a.unlocked);

    let rep_a = client_a.sync_once(&store_a, |_| {}).await.unwrap();
    assert!(rep_a.pushed >= 4); // folder + resource + note + revision

    // Zero-knowledge check: server ONLY stores opaque ciphertext for items and blobs!
    let srv_note = srv.store.get_item(&user.id, note.id).unwrap();
    assert!(matches!(srv_note.envelope, ItemEnvelope::Encrypted { .. }));
    let srv_note_json = serde_json::to_string(&srv_note.envelope).unwrap();
    assert!(!srv_note_json.contains("绝密终稿"));
    assert!(!srv_note_json.contains("终稿内容"));

    let srv_blob = srv.store.get_blob(&user.id, res.id).unwrap();
    assert!(jot_core::crypto::is_encrypted_blob(&srv_blob));
    assert!(!srv_blob.windows(10).any(|w| w == b"TOP_SECRET"));

    // Fresh client B tries to sync before unlocking -> must receive E2eeLocked,
    // while having downloaded the remote MasterKey metadata.
    let store_b = Store::open_in_memory().unwrap();
    let err = client_b.sync_once(&store_b, |_| {}).await.unwrap_err();
    assert!(matches!(err, jot_core::CoreError::E2eeLocked(_)));
    let st_b_locked = store_b.e2ee_status().unwrap();
    assert!(st_b_locked.enabled);
    assert!(!st_b_locked.unlocked);
    assert_eq!(st_b_locked.master_key_count, 1);

    // Wrong passphrase fails; correct passphrase unlocks and syncs everything decrypted!
    assert!(store_b.unlock_e2ee("wrong-pass").is_err());
    assert!(store_b.unlock_e2ee("master-pass-v1").unwrap().unlocked);

    let rep_b = client_b.sync_once(&store_b, |_| {}).await.unwrap();
    assert!(rep_b.pulled >= 4);

    let b_note = store_b.get_note(note.id).unwrap().unwrap();
    assert_eq!(b_note.title, "绝密终稿");
    assert!(b_note.body.contains(&res.id.to_hex()));

    let b_revs = store_b.list_revisions(note.id).unwrap();
    assert_eq!(b_revs.len(), 1);
    let b_rev_full = store_b.get_revision(b_revs[0].id).unwrap().unwrap();
    assert_eq!(b_rev_full.title, "绝密初稿");
    assert_eq!(b_rev_full.body, "初稿内容：银行卡号与私钥");

    let (_, b_blob) = store_b.read_resource_blob(res.id).unwrap().unwrap();
    assert_eq!(b_blob, secret_bytes);

    // Client B rotates the E2EE passphrase and syncs /api/info -> fresh client C unlocks with new passphrase!
    store_b
        .change_e2ee_passphrase("master-pass-v1", "master-pass-v2")
        .unwrap();
    client_b.sync_once(&store_b, |_| {}).await.unwrap();

    let store_c = Store::open_in_memory().unwrap();
    assert!(matches!(
        client_c.sync_once(&store_c, |_| {}).await,
        Err(jot_core::CoreError::E2eeLocked(_))
    ));
    assert!(store_c.unlock_e2ee("master-pass-v1").is_err());
    assert!(store_c.unlock_e2ee("master-pass-v2").unwrap().unlocked);
    client_c.sync_once(&store_c, |_| {}).await.unwrap();
    assert_eq!(
        store_c.get_note(note.id).unwrap().unwrap().title,
        "绝密终稿"
    );
}

#[tokio::test]
async fn public_note_sharing_renders_html_resources_and_supports_revocation() {
    let srv = spawn_test_server().await;
    srv.store
        .create_user("sharer@example.com", "share-pass-123")
        .unwrap();

    let sess = SyncClient::login(&srv.base_url, "sharer@example.com", "share-pass-123")
        .await
        .unwrap();
    let client = SyncClient::new(&srv.base_url, &sess.token).unwrap();

    let note_id = JotId::new();
    let res_id = JotId::new();
    let img_bytes = b"\x89PNG\r\n\x1a\nfake-png-bytes".to_vec();

    let body_md = format!(
        "# 公开文档\n\n内嵌图片：![示意图](:/{})\n\n<script>alert('xss')</script>\n\n- [x] 已完成",
        res_id.to_hex()
    );

    let created = client
        .create_share(&CreateShareRequest {
            note_id,
            title: "公开分享测试".to_string(),
            body_md,
            expires_in_secs: Some(3600),
            resources: vec![SharedResourceUpload {
                id: res_id,
                filename: "diagram.png".to_string(),
                mime: "image/png".to_string(),
                data_base64: STANDARD.encode(&img_bytes),
            }],
        })
        .await
        .unwrap();

    assert!(created.url_path.starts_with("/s/"));
    assert!(created.expires_at.is_some());

    // Public reading page accessible without auth header, sanitizes XSS, rewrites image URL.
    let http = reqwest::Client::new();
    let page_resp = http
        .get(format!("{}{}", srv.base_url, created.url_path))
        .send()
        .await
        .unwrap();
    assert_eq!(page_resp.status(), StatusCode::OK);
    let html = page_resp.text().await.unwrap();
    assert!(html.contains("公开分享测试"));
    assert!(html.contains(&format!("/s/{}/r/{}", created.share_id, res_id.to_hex())));
    assert!(!html.contains("<script>alert"));

    // Embedded resource accessible without auth and carries security headers.
    let res_resp = http
        .get(format!(
            "{}/s/{}/r/{}",
            srv.base_url,
            created.share_id,
            res_id.to_hex()
        ))
        .send()
        .await
        .unwrap();
    assert_eq!(res_resp.status(), StatusCode::OK);
    assert_eq!(
        res_resp
            .headers()
            .get("content-type")
            .unwrap()
            .to_str()
            .unwrap(),
        "image/png"
    );
    assert_eq!(
        res_resp.bytes().await.unwrap().as_ref(),
        img_bytes.as_slice()
    );

    // Listing shares returns the active share; revoking makes public page return 404.
    let list = client.list_shares(Some(note_id)).await.unwrap();
    assert_eq!(list.len(), 1);
    assert_eq!(list[0].share_id, created.share_id);

    client.delete_share(&created.share_id).await.unwrap();
    let after_revoke = http
        .get(format!("{}{}", srv.base_url, created.url_path))
        .send()
        .await
        .unwrap();
    assert_eq!(after_revoke.status(), StatusCode::NOT_FOUND);
}

#[tokio::test]
async fn oidc_pkce_login_flow_provisions_user_and_issues_session() {
    use axum::routing::{get, post};
    use axum::{Json, Router};

    // Spin up a minimal mock Authentik OIDC provider locally.
    let mock_listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let mock_addr = mock_listener.local_addr().unwrap();
    let mock_base = format!("http://{mock_addr}");
    let mock_base_for_disc = mock_base.clone();

    let mock_app = Router::new()
        .route(
            "/.well-known/openid-configuration",
            get(move || {
                let base = mock_base_for_disc.clone();
                async move {
                    Json(serde_json::json!({
                        "issuer": base,
                        "authorization_endpoint": format!("{base}/authorize"),
                        "token_endpoint": format!("{base}/token"),
                        "userinfo_endpoint": format!("{base}/userinfo"),
                    }))
                }
            }),
        )
        .route(
            "/token",
            post(|| async {
                Json(serde_json::json!({
                    "access_token": "mock-access-token-xyz",
                    "token_type": "Bearer"
                }))
            }),
        )
        .route(
            "/userinfo",
            get(|| async {
                Json(serde_json::json!({
                    "sub": "authentik-user-001",
                    "email": "sso-user@example.com",
                    "preferred_username": "sso-user"
                }))
            }),
        );

    tokio::spawn(async move {
        axum::serve(mock_listener, mock_app).await.unwrap();
    });

    let srv = spawn_test_server_with_oidc(Some(OidcConfig {
        issuer: mock_base,
        client_id: "jotlite-client".to_string(),
        client_secret: Some("jotlite-secret".to_string()),
        public_base_url: "http://127.0.0.1:22300".to_string(),
        display_name: "Authentik".to_string(),
        scopes: "openid email profile".to_string(),
        auto_provision: true,
    }))
    .await;

    // 1. Discover providers
    let providers = SyncClient::get_auth_providers(&srv.base_url).await.unwrap();
    assert!(providers.password);
    assert!(providers.oidc.enabled);
    assert_eq!(providers.oidc.display_name.as_deref(), Some("Authentik"));

    // 2. Start OIDC login flow -> pending on poll
    let started = SyncClient::oidc_start(&srv.base_url).await.unwrap();
    assert!(started.auth_url.contains("code_challenge_method=S256"));
    assert_eq!(
        SyncClient::oidc_poll(&srv.base_url, &started.flow_id)
            .await
            .unwrap(),
        OidcPollResponse::Pending
    );

    // Extract `state` parameter from auth_url and invoke server callback like Authentik would.
    let state_param = started
        .auth_url
        .split('&')
        .find_map(|kv| kv.strip_prefix("state="))
        .unwrap()
        .to_string();

    let http = reqwest::Client::new();
    let cb = http
        .get(format!(
            "{}/api/auth/oidc/callback?code=auth-code-123&state={state_param}",
            srv.base_url
        ))
        .send()
        .await
        .unwrap();
    assert_eq!(cb.status(), StatusCode::OK);
    let cb_html = cb.text().await.unwrap();
    assert!(cb_html.contains("sso-user@example.com"));

    // 3. Poll returns completed session and immediately consumes the flow.
    let completed = SyncClient::oidc_poll(&srv.base_url, &started.flow_id)
        .await
        .unwrap();
    let session = match completed {
        OidcPollResponse::Completed { session } => session,
        other => panic!("expected Completed, got {other:?}"),
    };
    assert_eq!(session.email, "sso-user@example.com");

    // Re-polling the consumed flow returns Expired.
    assert_eq!(
        SyncClient::oidc_poll(&srv.base_url, &started.flow_id)
            .await
            .unwrap(),
        OidcPollResponse::Expired
    );

    // 4. Returned session token works for normal sync API calls!
    let client = SyncClient::new(&srv.base_url, &session.token).unwrap();
    let info = client.get_info().await.unwrap();
    assert_eq!(info.version, 1);
}
