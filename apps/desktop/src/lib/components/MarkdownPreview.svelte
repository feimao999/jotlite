<script lang="ts">
  import type { RenderedMarkdown } from '../types';

  interface Props {
    rendered: RenderedMarkdown;
    onOpenInternalLink: (id: string) => void;
  }

  let { rendered, onOpenInternalLink }: Props = $props();

  let containerEl: HTMLElement | undefined = $state();
  let katexCssLoaded = false;

  $effect(() => {
    const html = rendered.html;
    const hasMath = rendered.has_math;
    const hasMermaid = rendered.has_mermaid;
    if (!containerEl) return;

    containerEl.innerHTML = html;

    let cancelled = false;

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
        const isDark =
          document.documentElement.dataset.theme === 'dark' ||
          (document.documentElement.dataset.theme === 'system' &&
            window.matchMedia('(prefers-color-scheme: dark)').matches);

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
