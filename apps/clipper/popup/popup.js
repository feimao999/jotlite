import {
  ext,
  fetchFolders,
  fetchTags,
  loadConfig,
  pingClipper,
  saveConfig,
  sendClippedNote,
} from '../lib/client.js';
import { extractPageInTab } from '../lib/extract.js';

const connBadge = document.getElementById('conn-badge');
const clipForm = document.getElementById('clip-form');
const noteTitleInput = document.getElementById('note-title');
const clipModeSelect = document.getElementById('clip-mode');
const folderSelect = document.getElementById('folder-select');
const tagsInput = document.getElementById('tags-input');
const knownTagsList = document.getElementById('known-tags');
const isTodoCheck = document.getElementById('is-todo');
const clipBtn = document.getElementById('clip-btn');
const statusBox = document.getElementById('status-box');
const settingsPanel = document.getElementById('settings-panel');
const cfgPortInput = document.getElementById('cfg-port');
const cfgTokenInput = document.getElementById('cfg-token');
const saveCfgBtn = document.getElementById('save-cfg-btn');

let activeTabId = null;

function setStatus(text, kind = '') {
  statusBox.textContent = text;
  statusBox.className = kind ? `status ${kind}` : 'status';
}

function setBadge(text, kind = '') {
  connBadge.textContent = text;
  connBadge.className = kind ? `badge ${kind}` : 'badge';
}

async function refreshConnection(cfg) {
  const alive = await pingClipper(cfg.port);
  if (!alive) {
    setBadge('桌面端未运行', 'err');
    clipBtn.disabled = true;
    setStatus(`无法连接 http://127.0.0.1:${cfg.port}，请先启动 JotLite 桌面端。`, 'err');
    settingsPanel.open = true;
    return;
  }

  if (!cfg.token) {
    setBadge('缺少 Token', 'err');
    clipBtn.disabled = true;
    setStatus('请在 JotLite「设置 → Web Clipper」中复制 Token 并粘贴到下方。', 'err');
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

  const [tab] = await ext.tabs.query({ active: true, currentWindow: true });
  if (tab) {
    activeTabId = tab.id ?? null;
    noteTitleInput.value = (tab.title || '').trim();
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

clipForm.addEventListener('submit', async (event) => {
  event.preventDefault();
  if (!activeTabId) {
    setStatus('未找到当前活动标签页。', 'err');
    return;
  }

  const cfg = await loadConfig();
  const mode = clipModeSelect.value;
  const folderId = folderSelect.value || null;
  const tags = tagsInput.value
    .split(/[,，]/)
    .map((s) => s.trim())
    .filter(Boolean);

  clipBtn.disabled = true;
  setStatus('正在提取并保存网页内容…');

  try {
    const [execResult] = await ext.scripting.executeScript({
      target: { tabId: activeTabId },
      func: extractPageInTab,
      args: [mode],
    });
    const extracted = execResult?.result;
    if (!extracted) {
      throw new Error('当前页面不允许脚本读取（例如浏览器内置页面）');
    }

    const title = noteTitleInput.value.trim() || extracted.title;
    await sendClippedNote(cfg.port, cfg.token, {
      title,
      body: extracted.body,
      parent_id: folderId,
      source_url: extracted.url,
      is_todo: isTodoCheck.checked,
      tags,
    });

    await saveConfig({ lastFolderId: folderId || '', lastMode: mode });
    setStatus(`✓ 已成功剪藏到 JotLite：${title}`, 'ok');
  } catch (err) {
    setStatus(err instanceof Error ? err.message : String(err), 'err');
  } finally {
    clipBtn.disabled = false;
  }
});

void initPopup();
