<div align="center">

# JotLite

**超轻量、零 WebView 的原生跨平台 Markdown 笔记软件**  
*功能与界面体验对齐 Joplin · Rust 核心 + 原生 Qt 6 Widgets · 内存占用低至 ~30 MB*

[![Release](https://img.shields.io/github/v/release/feimao999/jotlite?style=flat-square&color=2D6CDF)](https://github.com/feimao999/jotlite/releases)
[![CI](https://img.shields.io/github/actions/workflow/status/feimao999/jotlite/ci.yml?style=flat-square&label=CI)](https://github.com/feimao999/jotlite/actions/workflows/ci.yml)
[![License: AGPL-3.0](https://img.shields.io/github/license/feimao999/jotlite?style=flat-square&color=blue)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux-555555?style=flat-square)](https://github.com/feimao999/jotlite/releases)

[下载最新版](https://github.com/feimao999/jotlite/releases/latest) · [自建同步服务端 (`jotlite-server`)](https://github.com/feimao999/jotlite-server) · [同步协议文档](docs/sync-protocol.md)

</div>

---

## 为什么选择 JotLite？

JotLite 旨在保留 Joplin 经典的三栏工作流与核心能力，同时用 **Rust + 原生 Qt 6 Widgets** 彻底摆脱 Electron / WebView 带来的高内存占用：

- **极低资源占用**：零 WebView 渲染架构，常规运行内存约 **30 MB**，最小化至系统托盘后可降至 **< 5 MB**。
- **开箱即用的 Joplin 习惯**：界面比例、字体、快捷键、排序规则、Markdown 与所见即所得双模式工具栏均贴合 Joplin Desktop，支持无痛迁移。
- **数据完全自主可控**：本地 SQLite 存储、端到端加密（E2EE）、支持自建 [JotLite Server](https://github.com/feimao999/jotlite-server) 或任意 WebDAV 服务。

---

## 核心功能

| 模块 | 能力一览 |
| :--- | :--- |
| **原生编辑体验** | 四种视图（分栏 / 仅编辑 / 仅预览 / 原生所见即所得 WYSIWYG）、纯 Rust 代码块语法高亮、图片粘贴自动压缩提示、PDF 打印导出、外部编辑器联动、独立多窗口编辑 |
| **检索与组织** | SQLite FTS5 全文检索（支持中文短词回退）、交互式高级筛选面板（`/` 或 `Ctrl+Space` 触发 `notebook:` / `tag:` / `type:todo` / `iscompleted:` / `has:` / `updated:` / `created:`）、`Ctrl+P` 随心跳转、自定义拖拽排序与笔记本图标 |
| **数据与安全** | 端到端加密（Argon2id + AES-256-GCM，改口令无需重传全部笔记）、笔记历史版本与差异对比（LCS Diff）、回收站与冲突副本管理、附件管理与孤立附件清理 |
| **同步与分享** | 自建 [JotLite Server](https://github.com/feimao999/jotlite-server)（密码登录 + Authentik / OIDC 单点登录）与 WebDAV 双向增量同步；一键发布公开只读分享页 |
| **迁移与生态** | **10 种导入格式**（含 Joplin `.jex`、Joplin `database.sqlite` 只读直连迁移、Markdown、HTML、Enex、Obsidian 等）与 **7 种导出格式**；内置本地 Web Clipper 服务（`127.0.0.1:41184`）+ Chrome / Edge / Firefox MV3 剪藏扩展 |

---

## 下载与安装

前往 **[GitHub Releases](https://github.com/feimao999/jotlite/releases/latest)** 下载对应平台安装包：

- **Windows (x64)**
  - `JotLite-v*-windows-x64-setup.exe`：标准向导安装版（推荐）
  - `JotLite-v*-windows-x64.msi`：标准 Windows MSI 安装包
  - `JotLite-v*-windows-x64-portable.zip`：解压即用便携版（单实例防双开）
- **Linux (x86_64)**
  - `JotLite-v*-linux-amd64.deb`：Debian / Ubuntu 安装包
  - `JotLite-v*-linux-x86_64-portable.tar.gz`：通用便携压缩包
- **浏览器剪藏扩展（Web Clipper）**
  - `JotLite-v*-web-clipper-chrome-mv3.zip`（Chrome / Edge）
  - `JotLite-v*-web-clipper-firefox-mv3.xpi`（Firefox）

> **需要自建云同步服务？** 请移步独立服务端仓库：**[feimao999/jotlite-server](https://github.com/feimao999/jotlite-server)**（< 15 MB 静态 Docker 镜像，支持网页后台管理与 Authentik OIDC SSO）。

---

## 高级搜索快捷提示

在搜索框输入 **`/`**、按 **`Ctrl+Space`**，或点击搜索框右侧的漏斗图标即可唤出交互式筛选面板：

- `notebook:工作/文档` — 按笔记本（含父子层级路径）筛选
- `tag:重要` / `-tag:*` — 按标签筛选 / 查找未打标签的笔记
- `type:todo iscompleted:0` — 仅看未完成待办
- `has:image` / `has:attachment` — 查找含图片或附件的笔记
- `updated:7d` / `created:30d` — 按最近更新或创建时间筛选

---

## 项目结构

```text
jotlite/
├─ crates/
│  ├─ jot-model/       # 共享数据模型（Note / Folder / Tag / Resource / Revision）与同步协议 DTO
│  ├─ jot-core/        # SQLite + FTS5 存储、E2EE、历史版本、Markdown 渲染、语法高亮、导入导出与同步引擎
│  ├─ jot-runtime/     # 与 UI 无关的运行时层（命令调度、后台同步、Web Clipper、外部编辑器）
│  └─ jot-ffi/         # C ABI 桥接层（供原生桌面端与后续移动端复用）
├─ apps/
│  ├─ desktop-qt/      # 零 WebView 原生 Qt 6 Widgets 桌面端（Windows / Linux 共享一套代码）
│  └─ clipper/         # Manifest V3 Chrome / Edge / Firefox Web Clipper 扩展
└─ docs/               # 同步协议规范（docs/sync-protocol.md）
```

---

## 从源码构建

### 环境要求

- **Rust**（stable）
- **Qt 6.8+**（`Core`, `Gui`, `Widgets`, `Network`, `PrintSupport`, `Svg`, `Concurrent`）
- **CMake 3.24+** & **Ninja** + C++20 编译器（MSVC 2022 / GCC / Clang）

### 编译与测试

```bash
# 1. 编译 Rust FFI 动态库
cargo build --release -p jot-ffi

# 2. 配置并编译原生 Qt 6 桌面客户端与测试
cmake -S apps/desktop-qt -B apps/desktop-qt/build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DJOT_FFI_LIB_DIR="$PWD/target/release"
cmake --build apps/desktop-qt/build

# 3. 运行 Rust 与 Qt 自动化测试
cargo fmt --all -- --check
cargo clippy --workspace --all-targets -- -D warnings
cargo test --workspace
ctest --test-dir apps/desktop-qt/build --output-on-failure
```

---

## 许可证与第三方声明

- 本项目采用 **GNU Affero General Public License v3.0 or later ([AGPL-3.0-or-later](LICENSE))** 开源。
- 内嵌字体 **Roboto** 遵循 Apache License 2.0。
- 桌面端动态链接开源 **Qt 6**（LGPL-3.0）。
