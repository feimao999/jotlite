import { ext, loadConfig, resolvePendingImages, sendClippedNote } from '../lib/client.js';
import { extractPageInTab } from '../lib/extract.js';

const MENU_CLIP_PAGE = 'jotlite-clip-page';
const MENU_CLIP_SELECTION = 'jotlite-clip-selection';

async function registerContextMenus() {
  try {
    await ext.contextMenus.removeAll();
  } catch {
    // Ignore if no prior menus exist.
  }
  ext.contextMenus.create({
    id: MENU_CLIP_PAGE,
    title: '剪藏当前网页到 JotLite',
    contexts: ['page'],
  });
  ext.contextMenus.create({
    id: MENU_CLIP_SELECTION,
    title: '剪藏选中内容到 JotLite',
    contexts: ['selection'],
  });
}

ext.runtime.onInstalled.addListener(() => {
  void registerContextMenus();
});

ext.runtime.onStartup?.addListener(() => {
  void registerContextMenus();
});

function showPageToast(message, isError) {
  const existing = document.getElementById('jotlite-clipper-toast');
  if (existing) existing.remove();

  const el = document.createElement('div');
  el.id = 'jotlite-clipper-toast';
  el.setAttribute('role', 'status');
  el.textContent = message;
  el.style.cssText = [
    'position:fixed',
    'right:20px',
    'bottom:20px',
    'z-index:2147483647',
    'padding:10px 16px',
    'border-radius:8px',
    'font:500 13px/1.4 system-ui,-apple-system,sans-serif',
    'color:#ffffff',
    `background:${isError ? '#dc2626' : '#16a34a'}`,
    'box-shadow:0 8px 24px rgba(0,0,0,0.22)',
    'transition:opacity 0.25s ease',
  ].join(';');
  document.body.append(el);
  setTimeout(() => {
    el.style.opacity = '0';
    setTimeout(() => el.remove(), 300);
  }, 2600);
}

async function notifyTab(tabId, message, isError) {
  try {
    await ext.scripting.executeScript({
      target: { tabId },
      func: showPageToast,
      args: [message, isError],
    });
  } catch {
    // Restricted pages (e.g. chrome:// or about:) cannot inject scripts.
  }
}

ext.contextMenus.onClicked.addListener(async (info, tab) => {
  if (!tab?.id) return;
  const mode = info.menuItemId === MENU_CLIP_SELECTION ? 'selection' : 'article';
  const cfg = await loadConfig();

  if (!cfg.token) {
    await notifyTab(tab.id, '请先点击 JotLite 扩展图标配置 Clipper Token', true);
    return;
  }

  try {
    const [result] = await ext.scripting.executeScript({
      target: { tabId: tab.id },
      func: extractPageInTab,
      args: [mode, cfg.saveImages !== false],
    });
    const extracted = result?.result;
    if (!extracted) {
      throw new Error('无法读取当前页面内容');
    }

    const resolved = await resolvePendingImages(
      extracted.body,
      extracted.attachments,
      extracted.pendingImages,
    );

    await sendClippedNote(cfg.port, cfg.token, {
      title: extracted.title,
      body: resolved.body,
      parent_id: cfg.lastFolderId || null,
      source_url: extracted.url,
      is_todo: false,
      tags: ['web-clipper'],
      attachments: resolved.attachments,
    });

    await notifyTab(tab.id, `✓ 已剪藏到 JotLite：${extracted.title}`, false);
  } catch (err) {
    const msg = err instanceof Error ? err.message : String(err);
    await notifyTab(tab.id, `✕ 剪藏失败：${msg}`, true);
  }
});
