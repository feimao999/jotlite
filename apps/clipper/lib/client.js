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
  saveImages: true,
};

export async function loadConfig() {
  const stored = await ext.storage.local.get(DEFAULT_CONFIG);
  return {
    port: Number(stored.port) || 41184,
    token: String(stored.token || '').trim(),
    lastFolderId: String(stored.lastFolderId || ''),
    lastMode: String(stored.lastMode || 'article'),
    saveImages: stored.saveImages !== false,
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

/**
 * Probes the configured port first, then scans 41184..41194 (Joplin-compatible range)
 * so users don't have to manually type a port when the default is occupied.
 */
export async function discoverClipperPort(preferredPort = 41184) {
  const candidates = [Number(preferredPort) || 41184];
  for (let p = 41184; p <= 41194; p++) {
    if (!candidates.includes(p)) candidates.push(p);
  }
  for (const p of candidates) {
    if (await pingClipper(p)) return p;
  }
  return null;
}

export async function startClipperAuth(port) {
  const resp = await fetch(`${baseUrl(port)}/auth`, { method: 'POST' });
  if (!resp.ok) {
    throw new Error(`无法发起桌面端授权 (${resp.status})`);
  }
  return await resp.json();
}

export async function checkClipperAuth(port, authToken) {
  const url = `${baseUrl(port)}/auth/check?auth_token=${encodeURIComponent(authToken)}`;
  const resp = await fetch(url, { method: 'GET' });
  if (!resp.ok) {
    throw new Error(`查询授权状态失败 (${resp.status})`);
  }
  return await resp.json();
}

export function arrayBufferToBase64(buf) {
  const bytes = new Uint8Array(buf);
  let binary = '';
  const chunk = 0x8000;
  for (let i = 0; i < bytes.length; i += chunk) {
    binary += String.fromCharCode(...bytes.subarray(i, i + chunk));
  }
  return btoa(binary);
}

/**
 * Resolves any remaining remote image placeholders that couldn't be fetched inside the page
 * due to CORS, falling back cleanly to the original URL if inaccessible.
 */
export async function resolvePendingImages(body, attachments, pendingImages) {
  let finalBody = body;
  const finalAtts = Array.isArray(attachments) ? [...attachments] : [];
  if (!Array.isArray(pendingImages) || pendingImages.length === 0) {
    return { body: finalBody, attachments: finalAtts };
  }

  for (const item of pendingImages) {
    let ok = false;
    try {
      const ctrl = new AbortController();
      const timer = setTimeout(() => ctrl.abort(), 4500);
      const resp = await fetch(item.url, { signal: ctrl.signal });
      clearTimeout(timer);
      if (resp.ok) {
        const buf = await resp.arrayBuffer();
        if (buf.byteLength > 0 && buf.byteLength <= 6 * 1024 * 1024) {
          const mime = (resp.headers.get('content-type') || 'image/png').split(';')[0].trim();
          finalAtts.push({
            placeholder: item.placeholder,
            filename: item.filename || 'image.png',
            mime,
            data_base64: arrayBufferToBase64(buf),
          });
          ok = true;
        }
      }
    } catch {
      // Fall back to original URL below
    }
    if (!ok) {
      finalBody = finalBody.replaceAll(item.placeholder, item.url);
    }
  }
  return { body: finalBody, attachments: finalAtts };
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
