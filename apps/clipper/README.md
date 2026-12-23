# JotLite Web Clipper (Chrome / Edge / Firefox Manifest V3)

将任意网页正文、选中内容或书签一键剪藏为 Markdown，通过本地回环端口（默认 `127.0.0.1:41184`）直接保存到 JotLite 桌面客户端。

## 安装步骤

先启动 JotLite 桌面客户端，打开左下角 **「设置 → Web Clipper 网页剪藏服务」**，确认服务为「运行中」并点击 **「复制 Token」**。

### Chrome / Edge

1. 打开 `chrome://extensions`（或 `edge://extensions`），开启右上角 **「开发者模式」**。
2. 点击 **「加载已解压的扩展程序」**，直接选择 `apps/clipper` 目录（或下载 Release 中的 `JotLite-*-web-clipper-chrome-mv3.zip` 解压后加载）。
3. 点击浏览器工具栏的 JotLite 图标，在 **「连接设置」** 中粘贴 Token 并点击 **「保存并重连」**。

### Firefox（115+）

- **方式一（使用构建产物）**：从 GitHub Releases / Actions Artifacts 下载 `JotLite-*-web-clipper-firefox-mv3.xpi`（在 Firefox Developer Edition / Nightly 或开启临时附加组件调试的 `about:debugging#/runtime/this-firefox` 中加载）。
- **方式二（本地源码加载）**：
  1. 在仓库根目录执行 `node apps/clipper/build.mjs`，生成 `apps/clipper/dist/firefox/`（内置 Firefox MV3 专用 `manifest.json`，使用 `background.scripts` 与 `gecko` 标识）。
  2. 打开 `about:debugging#/runtime/this-firefox` → 点击 **「临时载入附加组件…」** → 选择 `apps/clipper/dist/firefox/manifest.json`。
  3. 点击扩展图标并在 **「连接设置」** 中粘贴 Token 即可；如 Firefox 提示本地主机权限，允许访问 `127.0.0.1` 即可。

## 功能特性

- **跨浏览器兼容**：同一份 MV3 源码同时支持 Chrome / Edge 与 Firefox（通过 `globalThis.browser ?? globalThis.chrome` 适配 Promise API）。
- **4 种剪藏模式**：正文简化提取（Markdown）、当前选中内容、完整页面、仅书签链接。
- **右键快捷剪藏**：在页面或选中文本上右键直接剪藏到 JotLite，并显示页面内 Toast 反馈。
- **安全边界**：桌面端本地服务仅监听 `127.0.0.1`，所有读写请求强制校验 Bearer Token，并仅放行 `chrome-extension://`、`moz-extension://` 等扩展来源的 CORS 请求。
