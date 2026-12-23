/**
 * Shared storage & HTTP client helpers for JotLite Web Clipper (Chrome / Edge / Firefox MV3).
 * Never caches state in module globals so ephemeral background workers stay reliable.
 */

export const ext = globalThis.browser ?? globalThis.chrome;

export const DEFAULT_CONFIG = {
  port: 41184,
  token: '',
  lastFolderId: '',
  lastMode: 'article',
};

export async function loadConfig() {
  const stored = await ext.storage.local.get(DEFAULT_CONFIG);
  return {
    port: Number(stored.port) || 41184,
    token: String(stored.token || '').trim(),
    lastFolderId: String(stored.lastFolderId || ''),
    lastMode: String(stored.lastMode || 'article'),
  };
}

export async function saveConfig(patch) {
  await ext.storage.local.set(patch);
}

export function baseUrl(port) {
  return `http://127.0.0.1:${Number(port) || 41184}`;
}

export async function pingClipper(port) {
  try {
    const resp = await fetch(`${baseUrl(port)}/ping`, { method: 'GET' });
    if (!resp.ok) return false;
    const text = await resp.text();
    return text.trim() === 'JotLiteClipperServer';
  } catch {
    return false;
  }
}

export async function fetchFolders(port, token) {
  const resp = await fetch(`${baseUrl(port)}/folders`, {
    headers: { Authorization: `Bearer ${token}` },
  });
  if (!resp.ok) {
    throw new Error(`获取笔记本失败 (${resp.status})，请检查 Clipper Token`);
  }
  return await resp.json();
}

export async function fetchTags(port, token) {
  const resp = await fetch(`${baseUrl(port)}/tags`, {
    headers: { Authorization: `Bearer ${token}` },
  });
  if (!resp.ok) {
    throw new Error(`获取标签失败 (${resp.status})`);
  }
  return await resp.json();
}

export async function sendClippedNote(port, token, payload) {
  const resp = await fetch(`${baseUrl(port)}/notes`, {
    method: 'POST',
    headers: {
      Authorization: `Bearer ${token}`,
      'Content-Type': 'application/json',
    },
    body: JSON.stringify(payload),
  });
  if (!resp.ok) {
    let detail = '';
    try {
      const errBody = await resp.json();
      detail = errBody.error || '';
    } catch {
      detail = await resp.text();
    }
    throw new Error(detail || `剪藏失败 (${resp.status})`);
  }
  return await resp.json();
}
