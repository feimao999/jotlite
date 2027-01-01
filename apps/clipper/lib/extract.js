/**
 * Self-contained page extractor executed via `chrome.scripting.executeScript({ func })`.
 * Converts the active tab's article, selection, full page, or bookmark into clean GFM Markdown,
 * optionally downloading embedded images locally as base64 attachments.
 */
export async function extractPageInTab(mode, saveImages = true) {
  const pageTitle = (document.title || location.hostname || '网页剪藏').trim();
  const pageUrl = location.href;
  const imagePlaceholders = new Map(); // url -> { placeholder, url, filename }

  function guessImageFilename(url, idx) {
    try {
      const u = new URL(url);
      const seg = u.pathname.split('/').filter(Boolean).pop() || '';
      const clean = seg.replace(/[^A-Za-z0-9._-]/g, '_');
      if (clean && /\.(png|jpe?g|webp|gif|svg|bmp|avif)$/i.test(clean)) {
        return clean.slice(0, 64);
      }
    } catch {
      // ignore
    }
    return `clip-image-${idx + 1}.png`;
  }

  function registerImage(src) {
    if (!saveImages || !src) return src;
    if (imagePlaceholders.has(src)) {
      return imagePlaceholders.get(src).placeholder;
    }
    if (imagePlaceholders.size >= 25) return src;
    const idx = imagePlaceholders.size;
    const placeholder = `__JOTLITE_CLIP_IMG_${idx}__`;
    imagePlaceholders.set(src, {
      placeholder,
      url: src,
      filename: guessImageFilename(src, idx),
    });
    return placeholder;
  }

  function absolutize(url) {
    if (!url) return '';
    try {
      return new URL(url, pageUrl).href;
    } catch {
      return url;
    }
  }

  function cleanClone(root) {
    const clone = root.cloneNode(true);
    const junkSelector = [
      'script',
      'style',
      'noscript',
      'template',
      'iframe',
      'nav',
      'footer',
      'aside',
      'form',
      'button',
      '[role="navigation"]',
      '[role="banner"]',
      '[role="complementary"]',
      '[aria-hidden="true"]',
      '.advertisement',
      '.ads',
      '.sidebar',
    ].join(',');
    for (const el of clone.querySelectorAll(junkSelector)) {
      el.remove();
    }
    return clone;
  }

  function pickArticleRoot() {
    const candidates = [
      document.querySelector('article'),
      document.querySelector('main'),
      document.querySelector('[role="main"]'),
      document.querySelector('.post-content, .article-content, .entry-content, .markdown-body'),
    ].filter(Boolean);

    let best = candidates[0] || document.body;
    let bestScore = best ? (best.innerText || '').trim().length : 0;

    for (const cand of candidates) {
      const len = (cand.innerText || '').trim().length;
      if (len > bestScore) {
        best = cand;
        bestScore = len;
      }
    }
    return best || document.body;
  }

  function inlineMd(node) {
    if (node.nodeType === Node.TEXT_NODE) {
      return (node.textContent || '').replace(/\s+/g, ' ');
    }
    if (node.nodeType !== Node.ELEMENT_NODE) return '';
    const el = node;
    const tag = el.tagName.toLowerCase();

    if (tag === 'br') return '  \n';
    if (tag === 'strong' || tag === 'b') {
      const t = Array.from(el.childNodes).map(inlineMd).join('').trim();
      return t ? `**${t}**` : '';
    }
    if (tag === 'em' || tag === 'i') {
      const t = Array.from(el.childNodes).map(inlineMd).join('').trim();
      return t ? `*${t}*` : '';
    }
    if (tag === 'del' || tag === 's') {
      const t = Array.from(el.childNodes).map(inlineMd).join('').trim();
      return t ? `~~${t}~~` : '';
    }
    if (tag === 'code') {
      const raw = el.textContent || '';
      return raw ? `\`${raw}\`` : '';
    }
    if (tag === 'a') {
      const href = absolutize(el.getAttribute('href') || '');
      const text = Array.from(el.childNodes).map(inlineMd).join('').trim() || href;
      if (!href || href.startsWith('javascript:')) return text;
      return `[${text}](${href})`;
    }
    if (tag === 'img') {
      const src = absolutize(
        el.getAttribute('src') ||
          el.getAttribute('data-src') ||
          el.getAttribute('data-original') ||
          '',
      );
      if (!src) return '';
      if (src.startsWith('data:image/')) {
        if (!saveImages) return '';
        const alt = (el.getAttribute('alt') || '').replace(/[\[\]]/g, '').trim();
        return `![${alt}](${registerImage(src)})`;
      }
      if (src.startsWith('data:')) return '';
      const alt = (el.getAttribute('alt') || '').replace(/[\[\]]/g, '').trim();
      return `![${alt}](${registerImage(src)})`;
    }
    return Array.from(el.childNodes).map(inlineMd).join('');
  }

  function tableMd(table) {
    const rows = Array.from(table.querySelectorAll('tr')).map((tr) =>
      Array.from(tr.children)
        .filter((c) => c.tagName === 'TH' || c.tagName === 'TD')
        .map((cell) =>
          Array.from(cell.childNodes)
            .map(inlineMd)
            .join('')
            .replace(/\s+/g, ' ')
            .replace(/\|/g, '\\|')
            .trim(),
        ),
    );
    if (rows.length === 0) return '';
    const cols = Math.max(...rows.map((r) => r.length), 1);
    const pad = (r) => {
      const a = [...r];
      while (a.length < cols) a.push('');
      return `| ${a.join(' | ')} |`;
    };
    const sep = `| ${Array(cols).fill('---').join(' | ')} |`;
    return `\n${[pad(rows[0]), sep, ...rows.slice(1).map(pad)].join('\n')}\n\n`;
  }

  function listMd(list, ordered, depth) {
    const indent = '  '.repeat(depth);
    let idx = Number(list.getAttribute('start')) || 1;
    const lines = [];
    for (const li of Array.from(list.children)) {
      if (li.tagName !== 'LI') continue;
      const prefix = ordered ? `${idx++}. ` : '- ';
      let text = '';
      const subs = [];
      for (const child of Array.from(li.childNodes)) {
        if (child.nodeType === Node.ELEMENT_NODE) {
          const t = child.tagName.toLowerCase();
          if (t === 'ul') {
            subs.push(listMd(child, false, depth + 1));
            continue;
          }
          if (t === 'ol') {
            subs.push(listMd(child, true, depth + 1));
            continue;
          }
        }
        text += inlineMd(child);
      }
      const cleaned = text.replace(/\s+/g, ' ').trim();
      if (cleaned) lines.push(`${indent}${prefix}${cleaned}`);
      for (const s of subs) {
        if (s.trim()) lines.push(s.replace(/\n+$/, ''));
      }
    }
    return (depth === 0 ? '\n' : '') + lines.join('\n') + (depth === 0 ? '\n\n' : '\n');
  }

  function blockMd(node) {
    if (node.nodeType === Node.TEXT_NODE) {
      const t = (node.textContent || '').replace(/\s+/g, ' ');
      return t.trim() ? t : '';
    }
    if (node.nodeType !== Node.ELEMENT_NODE) return '';
    const el = node;
    const tag = el.tagName.toLowerCase();

    if (/^h[1-6]$/.test(tag)) {
      const lvl = Number(tag[1]);
      const t = Array.from(el.childNodes).map(inlineMd).join('').trim();
      return t ? `\n${'#'.repeat(lvl)} ${t}\n\n` : '';
    }
    if (tag === 'p') {
      const t = Array.from(el.childNodes).map(inlineMd).join('').trim();
      return t ? `${t}\n\n` : '';
    }
    if (tag === 'pre') {
      const code = el.querySelector('code');
      const cls = (code && code.className) || el.className || '';
      const m = cls.match(/language-([a-zA-Z0-9_+-]+)/);
      const lang = m ? m[1] : '';
      const raw = ((code ? code.textContent : el.textContent) || '').replace(/\n$/, '');
      return `\n\`\`\`${lang}\n${raw}\n\`\`\`\n\n`;
    }
    if (tag === 'blockquote') {
      const inner = Array.from(el.childNodes).map(blockMd).join('').trim();
      if (!inner) return '';
      return (
        '\n' +
        inner
          .split('\n')
          .map((l) => `> ${l}`)
          .join('\n') +
        '\n\n'
      );
    }
    if (tag === 'ul') return listMd(el, false, 0);
    if (tag === 'ol') return listMd(el, true, 0);
    if (tag === 'table') return tableMd(el);
    if (tag === 'hr') return '\n---\n\n';
    if (tag === 'img') {
      const md = inlineMd(el);
      return md ? `${md}\n\n` : '';
    }

    const hasBlockChild = Array.from(el.children).some((c) =>
      [
        'P',
        'DIV',
        'SECTION',
        'ARTICLE',
        'MAIN',
        'HEADER',
        'H1',
        'H2',
        'H3',
        'H4',
        'H5',
        'H6',
        'UL',
        'OL',
        'PRE',
        'BLOCKQUOTE',
        'TABLE',
        'HR',
        'FIGURE',
      ].includes(c.tagName),
    );
    if (hasBlockChild) {
      return Array.from(el.childNodes).map(blockMd).join('');
    }
    const inline = Array.from(el.childNodes).map(inlineMd).join('').trim();
    return inline ? `${inline}\n\n` : '';
  }

  let contentMd = '';
  if (mode === 'bookmark') {
    const descMeta =
      document.querySelector('meta[name="description"]')?.getAttribute('content') ||
      document.querySelector('meta[property="og:description"]')?.getAttribute('content') ||
      '';
    contentMd = `[${pageTitle}](${pageUrl})` + (descMeta.trim() ? `\n\n> ${descMeta.trim()}` : '');
  } else if (mode === 'selection') {
    const sel = window.getSelection();
    if (sel && sel.rangeCount > 0 && !sel.isCollapsed) {
      const container = document.createElement('div');
      for (let i = 0; i < sel.rangeCount; i++) {
        container.append(sel.getRangeAt(i).cloneContents());
      }
      contentMd = blockMd(cleanClone(container));
    }
    if (!contentMd.trim()) {
      contentMd = (sel ? sel.toString() : '').trim();
    }
  } else if (mode === 'full') {
    contentMd = blockMd(cleanClone(document.body));
  } else {
    contentMd = blockMd(cleanClone(pickArticleRoot()));
  }

  const normalized = contentMd.replace(/\r\n/g, '\n').replace(/\n{3,}/g, '\n\n').trim();
  let body =
    mode === 'bookmark'
      ? normalized
      : `> 来源：[${pageTitle}](${pageUrl})\n\n${normalized}`;

  const attachments = [];
  const pendingImages = [];

  if (saveImages && imagePlaceholders.size > 0) {
    const bufToB64 = (buf) => {
      const bytes = new Uint8Array(buf);
      let bin = '';
      const step = 0x8000;
      for (let i = 0; i < bytes.length; i += step) {
        bin += String.fromCharCode(...bytes.subarray(i, i + step));
      }
      return btoa(bin);
    };

    for (const entry of imagePlaceholders.values()) {
      if (entry.url.startsWith('data:image/')) {
        const m = entry.url.match(/^data:(image\/[a-zA-Z0-9.+-]+);base64,(.+)$/);
        if (m && m[2].length <= 8 * 1024 * 1024) {
          attachments.push({
            placeholder: entry.placeholder,
            filename: entry.filename,
            mime: m[1],
            data_base64: m[2],
          });
        } else {
          body = body.replaceAll(entry.placeholder, '');
        }
        continue;
      }

      let fetched = false;
      try {
        const ctrl = new AbortController();
        const timer = setTimeout(() => ctrl.abort(), 4000);
        const resp = await fetch(entry.url, { credentials: 'include', signal: ctrl.signal });
        clearTimeout(timer);
        if (resp.ok) {
          const buf = await resp.arrayBuffer();
          if (buf.byteLength > 0 && buf.byteLength <= 6 * 1024 * 1024) {
            const mime = (resp.headers.get('content-type') || 'image/png').split(';')[0].trim();
            if (mime.startsWith('image/')) {
              attachments.push({
                placeholder: entry.placeholder,
                filename: entry.filename,
                mime,
                data_base64: bufToB64(buf),
              });
              fetched = true;
            }
          }
        }
      } catch {
        // Cross-origin blocked in page context — hand off to extension context
      }
      if (!fetched) {
        pendingImages.push(entry);
      }
    }
  }

  return {
    title: pageTitle,
    url: pageUrl,
    body,
    attachments,
    pendingImages,
    hasSelection: Boolean(window.getSelection()?.toString().trim()),
  };
}
