<script lang="ts">
  import { onDestroy } from 'svelte';
  import * as api from '../api';
  import type { RenderedMarkdown } from '../types';

  interface Props {
    rendered: RenderedMarkdown;
    mediaPlayer?: boolean;
    showNoteLinkIcon?: boolean;
    onOpenInternalLink: (id: string) => void;
  }

  let {
    rendered,
    mediaPlayer = true,
    showNoteLinkIcon = true,
    onOpenInternalLink,
  }: Props = $props();

  let containerEl: HTMLElement | undefined = $state();
  let katexCssLoaded = false;
  const blobUrlCache = new Map<string, string>();

  onDestroy(() => {
    for (const url of blobUrlCache.values()) {
      URL.revokeObjectURL(url);
    }
    blobUrlCache.clear();
  });

  async function resolveResourceUrl(id: string): Promise<string | null> {
    const cached = blobUrlCache.get(id);
    if (cached) return cached;
    const dto = await api.readResourceBlob(id);
    if (!dto) return null;
    const blob = new Blob([new Uint8Array(dto.data)], { type: dto.mime });
    const url = URL.createObjectURL(blob);
    blobUrlCache.set(id, url);
    return url;
  }

  async function resolveResourceMeta(id: string): Promise<{ url: string; mime: string; filename: string } | null> {
    const dto = await api.readResourceBlob(id);
    if (!dto) return null;
    let url = blobUrlCache.get(id);
    if (!url) {
      const blob = new Blob([new Uint8Array(dto.data)], { type: dto.mime });
      url = URL.createObjectURL(blob);
      blobUrlCache.set(id, url);
    }
    return { url, mime: dto.mime || '', filename: dto.filename || id };
  }

  $effect(() => {
    const html = rendered.html;
    const hasMath = rendered.has_math;
    const hasMermaid = rendered.has_mermaid;
    const enableMedia = mediaPlayer;
    const enableNoteIcon = showNoteLinkIcon;
    if (!containerEl) return;

    containerEl.innerHTML = html;

    let cancelled = false;

    // Resolve Joplin/JotLite `jot://<resourceId>` images into Blob URLs.
    const imgs = containerEl.querySelectorAll<HTMLImageElement>('img[src^="jot://"]');
    for (const img of imgs) {
      const src = img.getAttribute('src') ?? '';
      const resId = src.slice('jot://'.length);
      if (!resId) continue;
      void resolveResourceUrl(resId).then((url) => {
        if (!cancelled && url) {
          img.src = url;
        }
      });
    }

    // Resolve internal `jot://` links: inline audio/video/PDF players or optional note link icon.
    const links = containerEl.querySelectorAll<HTMLAnchorElement>('a[href^="jot://"]');
    for (const a of links) {
      const href = a.getAttribute('href') ?? '';
      const rawTarget = href.slice('jot://'.length);
      const resId = rawTarget.split('#')[0];
      if (!resId) continue;

      if (enableMedia) {
        void resolveResourceMeta(resId).then((meta) => {
          if (cancelled || !a.isConnected) return;
          if (meta) {
            if (meta.mime.startsWith('audio/')) {
              const audio = document.createElement('audio');
              audio.controls = true;
              audio.src = meta.url;
              audio.title = meta.filename;
              a.replaceWith(audio);
              return;
            }
            if (meta.mime.startsWith('video/')) {
              const video = document.createElement('video');
              video.controls = true;
              video.src = meta.url;
              video.title = meta.filename;
              a.replaceWith(video);
              return;
            }
            if (meta.mime === 'application/pdf') {
              const wrap = document.createElement('div');
              const iframe = document.createElement('iframe');
              iframe.className = 'jot-pdf-embed';
              iframe.src = meta.url;
              iframe.title = meta.filename;
              wrap.append(iframe);
              a.after(wrap);
              return;
            }
          } else if (enableNoteIcon && !a.querySelector('.jot-note-link-icon')) {
            const badge = document.createElement('span');
            badge.className = 'jot-note-link-icon';
            badge.setAttribute('aria-hidden', 'true');
            badge.textContent = '📄';
            a.prepend(badge);
          }
        });
      } else if (enableNoteIcon && !a.querySelector('.jot-note-link-icon')) {
        const badge = document.createElement('span');
        badge.className = 'jot-note-link-icon';
        badge.setAttribute('aria-hidden', 'true');
        badge.textContent = '📄';
        a.prepend(badge);
      }
    }

    // Lazy-load KaTeX ONLY when math exists in this note.
    if (hasMath) {
      void (async () => {
        const katexMod = await import('katex');
        if (!katexCssLoaded) {
          await import('katex/dist/katex.min.css');
          katexCssLoaded = true;
        }
        if (cancelled || !containerEl) return;
        const katex = katexMod.default;
        const nodes = containerEl.querySelectorAll<HTMLElement>('[data-math-style]');
        for (const el of nodes) {
          const tex = el.textContent ?? '';
          const displayMode = el.getAttribute('data-math-style') === 'display';
          try {
            katex.render(tex, el, { displayMode, throwOnError: false });
          } catch {
            // Keep raw TeX text if rendering fails
          }
        }
      })();
    }

    // Lazy-load Mermaid ONLY when a mermaid code block exists in this note.
    if (hasMermaid) {
      void (async () => {
        const mermaidMod = await import('mermaid');
        if (cancelled || !containerEl) return;
        const mermaid = mermaidMod.default;
        const currentTheme = document.documentElement.dataset.theme ?? 'light';
        const isDark =
          currentTheme !== 'light' &&
          currentTheme !== 'solarized-light' &&
          (currentTheme !== 'system' || window.matchMedia('(prefers-color-scheme: dark)').matches);

        mermaid.initialize({
          startOnLoad: false,
          securityLevel: 'strict',
          theme: isDark ? 'dark' : 'default',
        });

        const codeBlocks = containerEl.querySelectorAll<HTMLElement>('pre > code.language-mermaid');
        let idx = 0;
        for (const codeEl of codeBlocks) {
          const pre = codeEl.parentElement;
          const definition = codeEl.textContent ?? '';
          if (!pre) continue;
          try {
            const id = `jot-mermaid-${Date.now()}-${idx++}`;
            const { svg } = await mermaid.render(id, definition);
            if (cancelled) return;
            const wrapper = document.createElement('div');
            wrapper.className = 'mermaid-rendered';
            wrapper.innerHTML = svg;
            pre.replaceWith(wrapper);
          } catch {
            // Leave code block intact if diagram syntax is incomplete while typing
          }
        }
      })();
    }

    return () => {
      cancelled = true;
    };
  });

  function handleClick(e: MouseEvent) {
    const target = (e.target as HTMLElement | null)?.closest('a');
    if (!target) return;
    const href = target.getAttribute('href') ?? '';
    if (href.startsWith('#') && containerEl) {
      e.preventDefault();
      const id = decodeURIComponent(href.slice(1));
      const heading = containerEl.querySelector(`[id="${CSS.escape(id)}"]`);
      heading?.scrollIntoView({ behavior: 'smooth', block: 'start' });
      return;
    }
    if (href.startsWith('jot://')) {
      e.preventDefault();
      onOpenInternalLink(href.slice('jot://'.length));
    }
  }

  $effect(() => {
    const el = containerEl;
    if (!el) return;
    const listener = (e: MouseEvent) => handleClick(e);
    el.addEventListener('click', listener);
    return () => el.removeEventListener('click', listener);
  });
</script>

<div class="preview-scroll">
  <article class="markdown-body" bind:this={containerEl}></article>
</div>

<style>
  .preview-scroll {
    width: 100%;
    height: 100%;
    overflow-y: auto;
    padding: 18px 26px 40px;
    background: var(--bg-editor);
  }
</style>
