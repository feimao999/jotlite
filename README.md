# JotLite

低资源占用的跨平台笔记系统（功能思路对标 Joplin），核心与服务端使用 **Rust** 编写，桌面端使用 **Tauri 2 + Svelte 5 + CodeMirror 6**。

## 特性（P1 + P2 + P3）

- **单文件低占用服务端（`jot-server`）**：Axum + SQLite（WAL）+ 本地文件存储 + Argon2id 账号认证 + 乐观并发增量同步协议（`If-Match` / `rev` + `delta` + `batch` + `/api/blobs` 附件流式传输）；开启 E2EE 后服务端仅存不可读密文。
- **Rust 客户端核心（`jot-core`）**：
  - 本地 SQLite + FTS5（`trigram` 分词 + 中文 1–2 字短词回退）全文检索
  - 列表只加载标题与摘要，正文按需加载以降低内存占用
  - Rust 端 `comrak`（GFM）+ `ammonia` HTML 清洗，支持 Joplin `:/resourceId` 内部链接与附件渲染
  - **端到端加密（E2EE）**：Argon2id（32 MiB）派生 KEK 包裹 256-bit 随机主密钥，所有条目与附件二进制流均使用带 AAD 绑定的 AES-256-GCM 加密，支持锁定/解锁、修改主口令无需重传全部笔记
  - **笔记历史版本**：自动节流保存编辑快照（默认 10 分钟间隔）+ 手动快照、历史版本预览（渲染/源码切换）、安全恢复与跨端加密同步
  - 附件 / 图片管理、标签系统、待办事项（含截止日期与勾选）、回收站（软删除 / 恢复 / 清空）、冲突副本管理与一键恢复
  - **Joplin 迁移与导出**：支持导入 Joplin `.jex` 备份、只读直连迁移 Joplin `database.sqlite` + `resources/`，以及导出嵌套目录结构的 Markdown + `_resources/`
  - 双向增量同步引擎：批量上传、附件二进制流同步、并发拉取（4 并发）、412 冲突自动保留本地副本、带防抖（10s）与退避的自动后台同步
- **轻量桌面端（`apps/desktop`）**：Tauri 2 + Svelte 5 三栏布局（嵌套笔记本树 / 待办 / 冲突 / 回收站 / 标签 | 虚拟滚动笔记列表 | CodeMirror 6 编辑 / 分栏 / 预览 + 图片粘贴与拖拽上传 + 历史版本弹窗 + E2EE 锁定/解锁条），KaTeX 与 Mermaid 仅在笔记中实际出现时按需懒加载，内置简体中文 / English 双语字典与深浅色主题。

## 项目结构

```text
jotlite/
├─ crates/
│  ├─ jot-model/       # 共享模型（Note/Folder/Tag/Resource）与 v1 同步协议 DTO
│  ├─ jot-core/        # SQLite+FTS5 存储、Markdown 渲染、同步引擎
│  └─ jot-server/      # Axum 服务端二进制与用户管理 CLI
├─ apps/
│  └─ desktop/         # Tauri 2 + Svelte 5 + CodeMirror 6 桌面应用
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

### 2. 开发 / 构建桌面端

```bash
cd apps/desktop
npm install
npm run check
npm run build
npm run tauri dev
```

### 3. 运行测试

```bash
cargo fmt --all -- --check
cargo clippy --workspace --all-targets -- -D warnings
cargo test --workspace
```

## 许可证

本项目采用 **AGPL-3.0-or-later** 许可证，详见 [LICENSE](LICENSE)。
