//! Integration tests for all Joplin-compatible importers, exporters, diagnostics, and WebDAV sync.

use std::collections::HashMap;
use std::sync::{Arc, Mutex};

use base64::engine::general_purpose::STANDARD;
use base64::Engine;
use jot_core::{
    export_all_markdown, export_all_markdown_frontmatter, export_html_dir, export_html_file,
    export_jex, export_raw_dir, import_enex, import_html, import_jex, import_markdown,
    import_markdown_frontmatter, import_obsidian_vault, import_raw_dir, import_txt, AppSettings,
    ExportScope, MarkdownRenderOptions, NetOptions, Store, WebDavSyncClient,
};
use tempfile::TempDir;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpListener;

#[test]
fn jex_and_raw_export_import_lossless_roundtrip() {
    let src = Store::open_in_memory().unwrap();
    let root = src.create_folder("技术", None).unwrap();
    let sub = src.create_folder("Rust", Some(root.id)).unwrap();
    let res = src
        .create_resource("arch.png", "image/png", b"\x89PNGFAKE")
        .unwrap();
    let note = src
        .create_note(
            Some(sub.id),
            "JEX 往返测试",
            format!("正文图片：\n\n![架构](:/{})", res.id),
        )
        .unwrap();
    src.add_tag_to_note(note.id, "rust").unwrap();
    src.add_tag_to_note(note.id, "backup").unwrap();

    let tmp = TempDir::new().unwrap();

    // 1. Export -> Import JEX
    let jex_path = tmp.path().join("vault.jex");
    let exp_jex = export_jex(&src, &jex_path, ExportScope::All).unwrap();
    assert_eq!(exp_jex.notes, 1);
    assert_eq!(exp_jex.resources, 1);

    let dst_jex = Store::open_in_memory().unwrap();
    let imp_jex = import_jex(&dst_jex, &jex_path).unwrap();
    assert_eq!(imp_jex.folders, 2);
    assert_eq!(imp_jex.notes, 1);
    assert_eq!(imp_jex.tags, 2);
    assert_eq!(imp_jex.resources, 1);
    let restored = dst_jex.get_note(note.id).unwrap().unwrap();
    assert_eq!(restored.title, "JEX 往返测试");
    assert!(restored.body.contains(&format!(":/{}", res.id)));
    let (_, blob) = dst_jex.read_resource_blob(res.id).unwrap().unwrap();
    assert_eq!(blob, b"\x89PNGFAKE");

    // 2. Export -> Import RAW directory
    let raw_dir = tmp.path().join("raw-export");
    let exp_raw = export_raw_dir(&src, &raw_dir, ExportScope::All).unwrap();
    assert_eq!(exp_raw.notes, 1);
    assert_eq!(exp_raw.resources, 1);

    let dst_raw = Store::open_in_memory().unwrap();
    let imp_raw = import_raw_dir(&dst_raw, &raw_dir).unwrap();
    assert_eq!(imp_raw.folders, 2);
    assert_eq!(imp_raw.notes, 1);
    assert_eq!(imp_raw.resources, 1);
}

#[test]
fn markdown_frontmatter_and_html_export_import() {
    let src = Store::open_in_memory().unwrap();
    let folder = src.create_folder("工作", None).unwrap();
    let res = src
        .create_resource("pic.png", "image/png", b"PNG_BYTES_123")
        .unwrap();
    let note = src
        .create_note(
            Some(folder.id),
            "周报",
            format!("本周进度 ==完成==\n\n![图](:/{})", res.id),
        )
        .unwrap();
    src.add_tag_to_note(note.id, "weekly").unwrap();

    let tmp = TempDir::new().unwrap();

    // MD + Front Matter export & re-import
    let fm_dir = tmp.path().join("fm-out");
    let fm_rep = export_all_markdown_frontmatter(&src, &fm_dir, None).unwrap();
    assert_eq!(fm_rep.notes, 1);
    assert_eq!(fm_rep.resources, 1);
    let fm_text = std::fs::read_to_string(fm_dir.join("工作").join("周报.md")).unwrap();
    assert!(fm_text.starts_with("---\n"));
    assert!(fm_text.contains("title: 周报"));
    assert!(fm_text.contains("  - weekly"));

    let dst_fm = Store::open_in_memory().unwrap();
    let imp_fm = import_markdown_frontmatter(&dst_fm, &fm_dir, None).unwrap();
    assert_eq!(imp_fm.notes, 1);
    assert_eq!(imp_fm.resources, 1);
    let imported_notes = dst_fm.list_all_notes_full().unwrap();
    assert_eq!(imported_notes[0].title, "周报");
    let imported_tags = dst_fm.get_note_tags(imported_notes[0].id).unwrap();
    assert_eq!(imported_tags[0].title, "weekly");

    // Plain MD export & re-import
    let md_dir = tmp.path().join("md-out");
    export_all_markdown(&src, &md_dir, None).unwrap();
    let dst_md = Store::open_in_memory().unwrap();
    let imp_md = import_markdown(&dst_md, &md_dir, None).unwrap();
    assert_eq!(imp_md.notes, 1);
    assert_eq!(imp_md.resources, 1);

    // Self-contained HTML single file (inline Data URI)
    let html_file = tmp.path().join("report.html");
    let html_rep = export_html_file(
        &src,
        note.id,
        &html_file,
        &MarkdownRenderOptions::default(),
        "",
    )
    .unwrap();
    assert_eq!(html_rep.notes, 1);
    assert_eq!(html_rep.resources, 1);
    let html_str = std::fs::read_to_string(&html_file).unwrap();
    assert!(html_str.contains("data:image/png;base64,"));
    assert!(html_str.contains("<mark>完成</mark>"));

    // HTML directory export + HTML import + TXT import
    let html_dir = tmp.path().join("html-dir");
    let hdir_rep = export_html_dir(
        &src,
        &html_dir,
        ExportScope::All,
        &MarkdownRenderOptions::default(),
        "",
    )
    .unwrap();
    assert_eq!(hdir_rep.notes, 1);
    assert!(html_dir.join("index.html").is_file());

    let dst_html = Store::open_in_memory().unwrap();
    let imp_html = import_html(&dst_html, &html_file, None).unwrap();
    assert_eq!(imp_html.notes, 1);
    assert_eq!(imp_html.resources, 1);

    let txt_file = tmp.path().join("memo.txt");
    std::fs::write(&txt_file, "纯文本备忘录内容").unwrap();
    let imp_txt = import_txt(&dst_html, &txt_file, None).unwrap();
    assert_eq!(imp_txt.notes, 1);
}

#[test]
fn obsidian_vault_converts_wikilinks_embeds_and_tags() {
    let tmp = TempDir::new().unwrap();
    let vault = tmp.path().join("MyVault");
    std::fs::create_dir_all(vault.join(".obsidian")).unwrap();
    std::fs::create_dir_all(vault.join("Projects")).unwrap();
    std::fs::create_dir_all(vault.join("Assets")).unwrap();

    std::fs::write(vault.join(".obsidian").join("workspace.json"), "{}").unwrap();
    std::fs::write(vault.join("Assets").join("cover.png"), b"COVERPNG").unwrap();
    std::fs::write(
        vault.join("Projects").join("Roadmap.md"),
        "---\ntags:\n  - planning\n---\n\n# 路线图\n\n目标章节\n",
    )
    .unwrap();
    std::fs::write(
        vault.join("Home.md"),
        "参考 [[Roadmap|项目规划]] 和 ![[cover.png]] #obsidian-sync\n",
    )
    .unwrap();

    let store = Store::open_in_memory().unwrap();
    let rep = import_obsidian_vault(&store, &vault, None).unwrap();
    assert_eq!(rep.notes, 2);
    assert_eq!(rep.resources, 1);

    let notes = store.list_all_notes_full().unwrap();
    let roadmap = notes.iter().find(|n| n.title == "Roadmap").unwrap();
    let home = notes.iter().find(|n| n.title == "Home").unwrap();
    assert!(home.body.contains(&format!("[项目规划](:/{})", roadmap.id)));
    assert!(home.body.contains("![cover.png](:/"));
    let home_tags = store.get_note_tags(home.id).unwrap();
    assert!(home_tags.iter().any(|t| t.title == "obsidian-sync"));
}

#[test]
fn enex_imports_markdown_and_html_modes_with_md5_resources() {
    let tmp = TempDir::new().unwrap();
    let img_bytes = b"EVERNOTE_PNG_DATA";
    // Compute MD5 of b"EVERNOTE_PNG_DATA" via import_enex matching
    let b64 = STANDARD.encode(img_bytes);
    // Let's verify exact MD5 via a known test payload: MD5("abc") = 900150983cd24fb0d6963f7d28e17f72
    let abc_b64 = STANDARD.encode(b"abc");
    let enex_xml = format!(
        r#"<?xml version="1.0" encoding="UTF-8"?>
<en-export>
  <note>
    <title>印象笔记迁移</title>
    <content><![CDATA[<?xml version="1.0" encoding="UTF-8"?>
<en-note>
  <div><en-todo checked="true"/>已完成任务</div>
  <div><en-todo checked="false"/>待办任务</div>
  <p>附件图片：<en-media type="image/png" hash="900150983cd24fb0d6963f7d28e17f72"/></p>
</en-note>]]></content>
    <created>20250115T083000Z</created>
    <updated>20250116T090000Z</updated>
    <tag>evernote</tag>
    <note-attributes><author>Alice</author></note-attributes>
    <resource>
      <data encoding="base64">{abc_b64}</data>
      <mime>image/png</mime>
      <resource-attributes><file-name>demo.png</file-name></resource-attributes>
    </resource>
  </note>
</en-export>"#
    );
    let _ = b64;
    let enex_path = tmp.path().join("notebook.enex");
    std::fs::write(&enex_path, enex_xml).unwrap();

    // Markdown mode
    let store_md = Store::open_in_memory().unwrap();
    let rep_md = import_enex(&store_md, &enex_path, None, false).unwrap();
    assert_eq!(rep_md.notes, 1);
    assert_eq!(rep_md.resources, 1);
    let note_md = &store_md.list_all_notes_full().unwrap()[0];
    assert_eq!(note_md.title, "印象笔记迁移");
    assert_eq!(note_md.author.as_deref(), Some("Alice"));
    assert!(note_md.body.contains("[x] 已完成任务"));
    assert!(note_md.body.contains("[ ] 待办任务"));
    assert!(note_md.body.contains("![demo.png](:/"));

    // HTML mode
    let store_html = Store::open_in_memory().unwrap();
    let rep_html = import_enex(&store_html, &enex_path, None, true).unwrap();
    assert_eq!(rep_html.notes, 1);
    let note_html = &store_html.list_all_notes_full().unwrap()[0];
    assert_eq!(note_html.markup_language, 2);
    assert!(note_html.body.contains("<img src=\":/"));
}

#[test]
fn settings_backward_compat_and_diagnostics() {
    let store = Store::open_in_memory().unwrap();
    // Simulate legacy v0.1.1 settings JSON
    let legacy = r#"{"server_url":"https://notes.example.com","email":"a@b.com","auth_token":"tok","sync_interval_secs":300,"theme":"system","locale":"zh-CN","clipper_enabled":true,"clipper_port":41184,"clipper_token":"abc","external_editor_path":""}"#;
    store.set_kv("app_settings", legacy).unwrap();

    let loaded: AppSettings = store.get_settings().unwrap();
    assert!(loaded.theme_auto_detect);
    assert_eq!(loaded.sync_target, "jot_server");
    assert_eq!(loaded.date_format, "YYYY-MM-DD");
    assert!(loaded.markdown.katex);

    // Diagnostics & resource usage
    let folder = store.create_folder("Test", None).unwrap();
    let res_used = store
        .create_resource("used.png", "image/png", b"1234")
        .unwrap();
    let res_orphan = store
        .create_resource("orphan.pdf", "application/pdf", b"567890")
        .unwrap();
    store
        .create_note(
            Some(folder.id),
            "With Image",
            format!("![](:/{})", res_used.id),
        )
        .unwrap();

    let usages = store.list_resources_with_usage().unwrap();
    assert_eq!(usages.len(), 2);
    let used_u = usages
        .iter()
        .find(|u| u.resource.id == res_used.id)
        .unwrap();
    assert_eq!(used_u.referenced_by.len(), 1);
    let orphan_u = usages
        .iter()
        .find(|u| u.resource.id == res_orphan.id)
        .unwrap();
    assert!(orphan_u.referenced_by.is_empty());

    let diag = store.sync_diagnostics().unwrap();
    assert_eq!(diag.folders, 1);
    assert_eq!(diag.notes, 1);
    assert_eq!(diag.resources, 2);
    assert_eq!(diag.total_resource_bytes, 10);
}

type MockDavFiles = Arc<Mutex<HashMap<String, (Vec<u8>, u64)>>>;

/// Minimal in-memory WebDAV HTTP server for testing `WebDavSyncClient` end-to-end.
async fn spawn_mock_webdav() -> String {
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let addr = listener.local_addr().unwrap();
    let files: MockDavFiles = Arc::new(Mutex::new(HashMap::new()));
    let ver = Arc::new(Mutex::new(1u64));

    tokio::spawn(async move {
        loop {
            let Ok((mut socket, _)) = listener.accept().await else {
                break;
            };
            let files = files.clone();
            let ver = ver.clone();
            tokio::spawn(async move {
                let mut buf = vec![0u8; 65536];
                let mut total = 0usize;
                let mut header_end = None;
                let mut content_len = 0usize;
                loop {
                    let Ok(n) = socket.read(&mut buf[total..]).await else {
                        return;
                    };
                    if n == 0 {
                        break;
                    }
                    total += n;
                    if header_end.is_none() {
                        if let Some(pos) = buf[..total].windows(4).position(|w| w == b"\r\n\r\n") {
                            header_end = Some(pos + 4);
                            let hdr_str = String::from_utf8_lossy(&buf[..pos]);
                            for line in hdr_str.lines() {
                                if let Some((k, v)) = line.split_once(':') {
                                    if k.trim().eq_ignore_ascii_case("content-length") {
                                        content_len = v.trim().parse().unwrap_or(0);
                                    }
                                }
                            }
                        }
                    }
                    if let Some(he) = header_end {
                        if total >= he + content_len {
                            break;
                        }
                    }
                }
                let Some(he) = header_end else { return };
                let hdr_str = String::from_utf8_lossy(&buf[..he]);
                let first_line = hdr_str.lines().next().unwrap_or("");
                let mut parts = first_line.split_whitespace();
                let method = parts.next().unwrap_or("");
                let path = parts.next().unwrap_or("/").to_string();
                let body = buf[he..he + content_len].to_vec();

                let (status, extra_hdrs, resp_body): (&str, String, Vec<u8>) = match method {
                    "MKCOL" => ("201 Created", String::new(), Vec::new()),
                    "PUT" => {
                        let next_v = {
                            let mut g = ver.lock().unwrap();
                            *g += 1;
                            *g
                        };
                        files.lock().unwrap().insert(path.clone(), (body, next_v));
                        (
                            "201 Created",
                            format!("ETag: \"v{next_v}\"\r\n"),
                            Vec::new(),
                        )
                    }
                    "GET" => {
                        let found = files.lock().unwrap().get(&path).cloned();
                        if let Some((data, v)) = found {
                            ("200 OK", format!("ETag: \"v{v}\"\r\n"), data)
                        } else {
                            ("404 Not Found", String::new(), Vec::new())
                        }
                    }
                    "DELETE" => {
                        files.lock().unwrap().remove(&path);
                        ("204 No Content", String::new(), Vec::new())
                    }
                    "PROPFIND" => {
                        let prefix = if path.ends_with('/') {
                            path.clone()
                        } else {
                            format!("{path}/")
                        };
                        let mut xml = String::from(
                            r#"<?xml version="1.0" encoding="utf-8"?><d:multistatus xmlns:d="DAV:">"#,
                        );
                        let snapshot: Vec<(String, u64)> = files
                            .lock()
                            .unwrap()
                            .iter()
                            .filter(|(k, _)| k.starts_with(&prefix))
                            .map(|(k, (_, v))| (k.clone(), *v))
                            .collect();
                        for (k, v) in snapshot {
                            xml.push_str(&format!(
                                "<d:response><d:href>{k}</d:href><d:propstat><d:prop><d:getetag>\"v{v}\"</d:getetag></d:prop></d:propstat></d:response>"
                            ));
                        }
                        xml.push_str("</d:multistatus>");
                        (
                            "207 Multi-Status",
                            "Content-Type: application/xml\r\n".to_string(),
                            xml.into_bytes(),
                        )
                    }
                    _ => ("405 Method Not Allowed", String::new(), Vec::new()),
                };

                let response = format!(
                    "HTTP/1.1 {status}\r\n{extra_hdrs}Content-Length: {}\r\nConnection: close\r\n\r\n",
                    resp_body.len()
                );
                let _ = socket.write_all(response.as_bytes()).await;
                let _ = socket.write_all(&resp_body).await;
            });
        }
    });

    format!("http://{addr}/dav")
}

#[tokio::test]
async fn webdav_two_device_sync_and_check_config() {
    let url = spawn_mock_webdav().await;
    let client = WebDavSyncClient::new(&url, "user", "pass", NetOptions::default()).unwrap();

    // Config check succeeds
    let msg = client.check_config().await.unwrap();
    assert!(msg.contains("WebDAV connected"));

    // Device A creates folder, attachment, and note, then syncs up
    let dev_a = Store::open_in_memory().unwrap();
    let folder = dev_a.create_folder("WebDAV测试", None).unwrap();
    let res = dev_a
        .create_resource("hello.txt", "text/plain", b"WebDAV Blob")
        .unwrap();
    let note = dev_a
        .create_note(
            Some(folder.id),
            "云端笔记",
            format!("内容 ![](:/{})", res.id),
        )
        .unwrap();

    let rep_a = client.sync(&dev_a, |_| {}).await.unwrap();
    assert_eq!(rep_a.pushed, 3);

    // Device B pulls everything cleanly
    let dev_b = Store::open_in_memory().unwrap();
    let rep_b = client.sync(&dev_b, |_| {}).await.unwrap();
    assert_eq!(rep_b.pulled, 3);
    let pulled_note = dev_b.get_note(note.id).unwrap().unwrap();
    assert_eq!(pulled_note.title, "云端笔记");
    let (_, pulled_blob) = dev_b.read_resource_blob(res.id).unwrap().unwrap();
    assert_eq!(pulled_blob, b"WebDAV Blob");

    // Device B deletes note -> Device A receives deletion
    dev_b.delete_note(note.id).unwrap();
    let rep_b2 = client.sync(&dev_b, |_| {}).await.unwrap();
    assert_eq!(rep_b2.pushed, 1);

    let rep_a2 = client.sync(&dev_a, |_| {}).await.unwrap();
    assert_eq!(rep_a2.deleted, 1);
    assert!(dev_a.get_note(note.id).unwrap().is_none());
}
