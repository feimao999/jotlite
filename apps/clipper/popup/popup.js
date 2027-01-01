import {
  checkClipperAuth,
  discoverClipperPort,
  ext,
  fetchFolders,
  fetchTags,
  loadConfig,
  resolvePendingImages,
  saveConfig,
  sendClippedNote,
  startClipperAuth,
} from '../lib/client.js';
import { extractPageInTab } from '../lib/extract.js';

const connBadge = document.getElementById('conn-badge');
const clipForm = document.getElementById('clip-form');
const noteTitleInput = document.getElementById('note-title');
const clipModeSelect = document.getElementById('clip-mode');
const folderSelect = document.getElementById('folder-select');
const tagsInput = document.getElementById('tags-input');
const knownTagsList = document.getElementById('known-tags');
const saveImagesCheck = document.getElementById('save-images');
const isTodoCheck = document.getElementById('is-todo');
const clipBtn = document.getElementById('clip-btn');
const statusBox = document.getElementById('status-box');
const settingsPanel = document.getElementById('settings-panel');
const cfgPortInput = document.getElementById('cfg-port');
const cfgTokenInput = document.getElementById('cfg-token');
const authBtn = document.getElementById('auth-btn');
const saveCfgBtn = document.getElementById('save-cfg-btn');

let activeTabId = null;
let activeTabUrl = '';
let activeTabTitle = '';
let authPolling = false;

function setStatus(text, kind = '') {
  statusBox.textContent = text;
  statusBox.className = kind ? `status ${kind}` : 'status';
}

function setBadge(text, kind = '') {
  connBadge.textContent = text;
  connBadge.className = kind ? `badge ${kind}` : 'badge';
}

async function refreshConnection(cfg) {
  const discoveredPort = await discoverClipperPort(cfg.port);
  if (!discoveredPort) {
    setBadge('桌面端未运行', 'err');
    clipBtn.disabled = true;
    setStatus(`无法连接 http://127.0.0.1:${cfg.port}，请先启动 JotLite 桌面端。`, 'err');
    settingsPanel.open = true;
    return;
  }

  if (discoveredPort !== cfg.port) {
    cfg.port = discoveredPort;
    cfgPortInput.value = String(discoveredPort);
    await saveConfig({ port: discoveredPort });
  }

  if (!cfg.token) {
    setBadge('未授权', 'err');
    clipBtn.disabled = true;
    setStatus('点击下方「一键请求桌面端授权」，或在 JotLite「设置 → Web Clipper」中复制 Token。', 'err');
    settingsPanel.open = true;
    return;
  }

  try {
    const [folders, tags] = await Promise.all([
      fetchFolders(cfg.port, cfg.token),
      fetchTags(cfg.port, cfg.token),
    ]);

    folderSelect.replaceChildren();
    if (folders.length === 0) {
      const opt = document.createElement('option');
      opt.value = '';
      opt.textContent = '默认笔记本';
      folderSelect.append(opt);
    } else {
      for (const f of folders) {
        const opt = document.createElement('option');
        opt.value = f.id;
        opt.textContent = f.title;
        folderSelect.append(opt);
      }
      if (cfg.lastFolderId && folders.some((f) => f.id === cfg.lastFolderId)) {
        folderSelect.value = cfg.lastFolderId;
      }
    }

    knownTagsList.replaceChildren();
    for (const tag of tags) {
      const opt = document.createElement('option');
      opt.value = tag.title;
      knownTagsList.append(opt);
    }

    setBadge('已连接', 'ok');
    clipBtn.disabled = false;
    setStatus('');
  } catch (err) {
    setBadge('认证失败', 'err');
    clipBtn.disabled = true;
    setStatus(err instanceof Error ? err.message : String(err), 'err');
    settingsPanel.open = true;
  }
}

async function initPopup() {
  const cfg = await loadConfig();
  cfgPortInput.value = String(cfg.port);
  cfgTokenInput.value = cfg.token;
  clipModeSelect.value = cfg.lastMode || 'article';
  if (saveImagesCheck) saveImagesCheck.checked = cfg.saveImages !== false;

  const [tab] = await ext.tabs.query({ active: true, currentWindow: true });
  if (tab) {
    activeTabId = tab.id ?? null;
    activeTabUrl = tab.url || '';
    activeTabTitle = (tab.title || '').trim();
    noteTitleInput.value = activeTabTitle;
  }

  await refreshConnection(cfg);
}

saveCfgBtn.addEventListener('click', async () => {
  const port = Math.max(1024, Math.min(65535, Number(cfgPortInput.value) || 41184));
  const token = cfgTokenInput.value.trim();
  await saveConfig({ port, token });
  const cfg = await loadConfig();
  await refreshConnection(cfg);
});

authBtn?.addEventListener('click', async () => {
  if (authPolling) return;
  const preferredPort = Math.max(1024, Math.min(65535, Number(cfgPortInput.value) || 41184));
  const port = await discoverClipperPort(preferredPort);
  if (!port) {
    setStatus('未检测到运行中的 JotLite 桌面端，请先打开 JotLite。', 'err');
    return;
  }
  cfgPortInput.value = String(port);
  authPolling = true;
  authBtn.disabled = true;
  setStatus('已向 JotLite 桌面端发送授权请求，请在弹出的确认窗口中点击「允许」…');

  try {
    const { auth_token } = await startClipperAuth(port);
    const deadline = Date.now() + 90_000;
    while (Date.now() < deadline) {
      await new Promise((r) => setTimeout(r, 800));
      const res = await checkClipperAuth(port, auth_token);
      if (res.status === 'accepted' && res.token) {
        cfgTokenInput.value = res.token;
        await saveConfig({ port, token: res.token });
        settingsPanel.open = false;
        setStatus('✓ 桌面端已授权，连接成功！', 'ok');
        await refreshConnection(await loadConfig());
        return;
      }
      if (res.status === 'rejected') {
        setStatus('桌面端拒绝了本次授权请求。', 'err');
        return;
      }
    }
    setStatus('等待桌面端确认超时，请重试。', 'err');
  } catch (err) {
    setStatus(err instanceof Error ? err.message : String(err), 'err');
  } finally {
    authPolling = false;
    authBtn.disabled = false;
  }
});

clipForm.addEventListener('submit', async (event) => {
  event.preventDefault();
  if (!activeTabId) {
    setStatus('未找到当前活动标签页。', 'err');
    return;
  }

  const cfg = await loadConfig();
  const mode = clipModeSelect.value;
  const folderId = folderSelect.value || null;
  const saveImages = saveImagesCheck ? saveImagesCheck.checked : true;
  const tags = tagsInput.value
    .split(/[,，]/)
    .map((s) => s.trim())
    .filter(Boolean);

  clipBtn.disabled = true;
  setStatus(mode === 'screenshot' ? '正在截取当前页面…' : '正在提取内容并保存图片附件…');

  try {
    let title = noteTitleInput.value.trim() || activeTabTitle || '网页剪藏';
    let body = '';
    let sourceUrl = activeTabUrl;
    let attachments = [];

    if (mode === 'screenshot') {
      const dataUrl = await ext.tabs.captureVisibleTab(null, { format: 'png' });
      const b64 = String(dataUrl || '').replace(/^data:image\/png;base64,/, '');
      if (!b64) throw new Error('无法截取当前页面（受限页面不支持截图）');
      const placeholder = '__JOTLITE_CLIP_SCREENSHOT__';
      body = `> 来源：[${title}](${sourceUrl})\n\n![${title}](${placeholder})`;
      attachments = [
        {
          placeholder,
          filename: 'screenshot.png',
          mime: 'image/png',
          data_base64: b64,
        },
      ];
    } else {
      const [execResult] = await ext.scripting.executeScript({
        target: { tabId: activeTabId },
        func: extractPageInTab,
        args: [mode, saveImages],
      });
      const extracted = execResult?.result;
      if (!extracted) {
        throw new Error('当前页面不允许脚本读取（例如浏览器内置页面）');
      }
      title = noteTitleInput.value.trim() || extracted.title;
      sourceUrl = extracted.url;
      const resolved = await resolvePendingImages(
        extracted.body,
        extracted.attachments,
        extracted.pendingImages,
      );
      body = resolved.body;
      attachments = resolved.attachments;
    }

    await sendClippedNote(cfg.port, cfg.token, {
      title,
      body,
      parent_id: folderId,
      source_url: sourceUrl,
      is_todo: isTodoCheck.checked,
      tags,
      attachments,
    });

    await saveConfig({ lastFolderId: folderId || '', lastMode: mode, saveImages });
    const attHint = attachments.length > 0 ? `（含 ${attachments.length} 张本地图片）` : '';
    setStatus(`✓ 已成功剪藏到 JotLite：${title}${attHint}`, 'ok');
  } catch (err) {
    setStatus(err instanceof Error ? err.message : String(err), 'err');
  } finally {
    clipBtn.disabled = false;
  }
});

void initPopup();
