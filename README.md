# JotLite

低资源占用的跨平台笔记系统（功能与界面体验对标 Joplin），核心与服务端使用 **Rust** 编写，桌面端使用**零 WebView 原生 Qt 6 Widgets（C++20）+ 共享 Rust 核心（`jot-runtime` / `jot-ffi`）**（支持 Windows / Linux）。

## 特性（P1 + P2 + P3 + P4 + P5）

- **单文件低占用服务端（`jot-server`）**：
  - Axum + SQLite（WAL）+ 本地文件存储 + Argon2id 账号认证 + **Authentik / 标准 OIDC（PKCE S256）单点登录**（支持首次登录自动建号）
  - 乐观并发增量同步协议（`If-Match` / `rev` + `delta` + `batch` + `/api/blobs` 附件流式传输）；开启 E2EE 后服务端仅存不可读密文
  - **公开笔记分享页（`/s/{share_id}`）**：显式明文快照发布、支持链接有效期与撤销、内嵌附件直出（`/s/{share_id}/r/{res_id}`），KaTeX / Mermaid 按需加载，普通分享页纯 HTML+CSS 零 JS
- **Rust 客户端核心（`jot-core`）**：
  - 本地 SQLite + FTS5（`trigram` 分词 + 中文 1–2 字短词回退）全文检索
  - 列表只加载标题与摘要，正文按需加载以降低内存占用
  - Rust 端 `comrak`（GFM）+ `ammonia` HTML 清洗，支持 Joplin `:/resourceId` 内部链接与附件渲染
  - **端到端加密（E2EE）**：Argon2id（32 MiB）派生 KEK 包裹 256-bit 随机主密钥，所有条目与附件二进制流均使用带 AAD 绑定的 AES-256-GCM 加密，支持锁定/解锁、修改主口令无需重传全部笔记
  - **笔记历史版本**：自动节流保存编辑快照（默认 10 分钟间隔）+ 手动快照、历史版本预览（渲染/源码切换）、安全恢复与跨端加密同步
  - 附件 / 图片管理、标签系统、待办事项（含截止日期与勾选）、回收站（软删除 / 恢复 / 清空）、冲突副本管理与一键恢复
  - **Joplin 迁移与导出**：支持导入 Joplin `.jex` 备份、只读直连迁移 Joplin `database.sqlite` + `resources/`，以及导出嵌套目录结构的 Markdown + `_resources/`
  - 双向增量同步引擎：批量上传、附件二进制流同步、并发拉取（4 并发）、412 冲突自动保留本地副本、带防抖（10s）与退避的自动后台同步
- **零 WebView 原生桌面客户端（`apps/desktop-qt` — Windows / Linux）**：
  - Qt 6 Widgets 原生三栏布局（视觉与快捷键对齐 Joplin Desktop），内嵌开源 `Roboto` 字体、8 套主题与 50+ 单色矢量 SVG 图标
  - **四种编辑视图（分栏 / 仅编辑 / 仅预览 / 原生所见即所得 WYSIWYG）**，工具栏随 Markdown / 富文本模式动态切换，支持图片粘贴拖拽、原生 PDF 打印导出、历史版本、公开分享、E2EE 与单实例防双开唤醒
  - **本地 Web Clipper 端口服务（`127.0.0.1:41184`）** + **Manifest V3 Chrome / Edge / Firefox 浏览器剪藏扩展（`apps/clipper`）**，支持正文简化、选中内容、完整页面与书签剪藏以及右键菜单快捷剪藏
  - 独立 `jot-runtime` + `jot-ffi` 架构，为后续原生 Android 客户端（Kotlin + Jetpack Compose）直接复用同一份 Rust 业务内核预留清晰边界

## 项目结构

```text
jotlite/
├─ crates/
│  ├─ jot-model/       # 共享模型（Note/Folder/Tag/Resource/Revision）与 v1 同步/分享/OIDC DTO
│  ├─ jot-core/        # SQLite+FTS5 存储、E2EE、历史版本、Markdown 渲染、迁移与同步引擎
│  ├─ jot-runtime/     # 与 UI 无关的客户端运行时（命令调度、后台同步、Web Clipper、外部编辑器）
│  ├─ jot-ffi/         # C ABI 桥接层（供原生桌面端与未来移动端调用）
│  └─ jot-server/      # Axum 服务端二进制（同步 API、公开分享页、Authentik OIDC 与用户 CLI）
├─ apps/
│  ├─ desktop-qt/      # 零 WebView 原生 Qt 6 Widgets 桌面端（Windows / Linux）
│  └─ clipper/         # Manifest V3 Chrome / Edge / Firefox Web Clipper 浏览器扩展
├─ deploy/             # scratch 静态编译 Dockerfile、Traefik+Authentik compose 示例
└─ docs/               # 同步协议说明（docs/sync-protocol.md）
```

## 快速开始

### 1. 运行服务端

```bash
# 添加用户
cargo run -p jot-server -- user add you@example.com

# 启动服务端（默认监听 0.0.0.0:22300，数据目录 ./data）
cargo run -p jot-server -- serve
```

Docker + Traefik + Authentik 部署示例见 [`deploy/docker-compose.example.yml`](deploy/docker-compose.example.yml)。

### 2. 开发 / 构建原生桌面端（Windows & Linux，Qt 6 + Rust）

```bash
# 1) 编译 Rust FFI 动态库
cargo build --release -p jot-ffi

# 2) 配置并编译 Qt 6 原生客户端及测试
cmake -S apps/desktop-qt -B apps/desktop-qt/build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DJOT_FFI_LIB_DIR="$PWD/target/release"
cmake --build apps/desktop-qt/build
ctest --test-dir apps/desktop-qt/build --output-on-failure
```

### 3. 运行 Rust 测试

```bash
cargo fmt --all -- --check
cargo clippy --workspace --all-targets -- -D warnings
cargo test --workspace
```

## 许可证

本项目采用 **AGPL-3.0-or-later** 许可证，详见 [LICENSE](LICENSE)。
