# JotLite

低资源占用的跨平台笔记客户端（功能与界面体验对标 Joplin），核心使用 **Rust** 编写，桌面端采用**零 WebView 原生 Qt 6 Widgets（C++20）+ 共享 Rust 核心（`jot-runtime` / `jot-ffi`）**（支持 Windows / Linux）。

> 自建同步服务端已独立至仓库：**[feimao999/jotlite-server](https://github.com/feimao999/jotlite-server)**（Docker 镜像 `ghcr.io/feimao999/jotlite-server:latest`）。

## 特性

- **极低内存原生桌面客户端（`apps/desktop-qt` — Windows / Linux）**：
  - Qt 6 Widgets 原生三栏布局（视觉、快捷键与交互对齐 Joplin Desktop），内嵌开源 `Roboto` 字体（Apache-2.0）、8 套主题与单色矢量 SVG 图标
  - **四种编辑视图（分栏 / 仅编辑 / 仅预览 / 原生所见即所得 WYSIWYG）**，工具栏随 Markdown / 富文本模式动态切换，支持图片粘贴拖拽压缩、代码语法高亮、原生 PDF 打印导出、笔记历史版本对比、公开分享、E2EE 与单实例防双开唤醒
  - **高级交互搜索筛选**：支持 `notebook:`、`tag:`、`type:todo`、`iscompleted:`、`has:`、`updated:`、`created:` 等 Joplin 语法与实时下拉联想
- **Rust 客户端核心（`jot-core` / `jot-runtime` / `jot-ffi`）**：
  - 本地 SQLite + FTS5（`trigram` 分词 + 中文短词回退）全文检索，列表按需加载正文以降低内存占用
  - **端到端加密（E2EE）**：Argon2id 派生 KEK 包裹 256-bit 主密钥 + AES-256-GCM 加密所有条目与附件
  - **同步支持**：支持自建 [JotLite Server](https://github.com/feimao999/jotlite-server)（密码登录 + Authentik / OIDC SSO）与 WebDAV 双向增量同步
  - **导入与导出**：支持 10 种导入格式（含 Joplin `.jex`、Joplin `database.sqlite` 只读直连迁移、Markdown、HTML、Enex 等）与 7 种导出格式
- **本地 Web Clipper（`127.0.0.1:41184`）+ Manifest V3 浏览器扩展（`apps/clipper`）**：支持 Chrome / Edge / Firefox 网页剪藏

## 项目结构

```text
jotlite/
├─ crates/
│  ├─ jot-model/       # 共享模型（Note/Folder/Tag/Resource/Revision）与同步协议 DTO
│  ├─ jot-core/        # SQLite+FTS5 存储、E2EE、历史版本、Markdown 渲染、迁移与同步引擎
│  ├─ jot-runtime/     # 与 UI 无关的客户端运行时（命令调度、后台同步、Web Clipper、外部编辑器）
│  └─ jot-ffi/         # C ABI 桥接层（供原生桌面端与未来移动端调用）
├─ apps/
│  ├─ desktop-qt/      # 零 WebView 原生 Qt 6 Widgets 桌面端（Windows / Linux）
│  └─ clipper/         # Manifest V3 Chrome / Edge / Firefox Web Clipper 浏览器扩展
└─ docs/               # 同步协议说明（docs/sync-protocol.md）
```

## 快速开始

### 1. 构建原生桌面端（Windows & Linux，Qt 6 + Rust）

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

### 2. 运行 Rust 检查与测试

```bash
cargo fmt --all -- --check
cargo clippy --workspace --all-targets -- -D warnings
cargo test --workspace
```

## 许可证

本项目采用 **GNU Affero General Public License v3.0 or later (AGPL-3.0-or-later)** 许可证，详见 [LICENSE](LICENSE)。
内嵌字体 `Roboto` 遵循 Apache License 2.0；桌面端动态链接开源 Qt 6（LGPL-3.0）。
