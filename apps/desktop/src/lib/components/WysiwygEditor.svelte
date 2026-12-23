<script lang="ts">
  import { onDestroy } from 'svelte';
  import * as api from '../api';
  import { domToMarkdown } from '../htmlToMarkdown';
  import type { RenderedMarkdown } from '../types';

  interface Props {
    noteId: string;
    value: string;
    rendered: RenderedMarkdown;
    dropHint: string;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onChange: (nextMarkdown: string) => void;
    onSaveShortcut: () => void;
    onAttachFiles: (files: FileList | File[]) => Promise<string[]>;
  }

  let {
    noteId,
    value,
    rendered,
    dropHint,
    t,
    onChange,
    onSaveShortcut,
    onAttachFiles,
  }: Props = $props();

  let surfaceEl: HTMLDivElement | undefined = $state();
  let toolbarEl: HTMLDivElement | undefined = $state();
  let lastHydratedKey = '';
  let localMarkdown = '';
  let dragOver = $state(false);
  let activeFormats = $state({
    bold: false,
    italic: false,
    strike: false,
    ul: false,
    ol: false,
    block: 'p',
  });

  const blobUrlCache = new Map<string, string>();
  let emitTimer: ReturnType<typeof setTimeout> | undefined;

  onDestroy(() => {
    clearTimeout(emitTimer);
    for (const url of blobUrlCache.values()) {
      URL.revokeObjectURL(url);
    }
    blobUrlCache.clear();
  });

  async function resolveResourceUrl(id: string): Promise<string | null> {
    const cached = blobUrlCache.get(id);
    if (cached) return cached;
    try {
      const dto = await api.readResourceBlob(id);
      if (!dto) return null;
      const bytes = new Uint8Array(dto.data);
      const blob = new Blob([bytes], { type: dto.mime || 'application/octet-stream' });
      const url = URL.createObjectURL(blob);
      blobUrlCache.set(id, url);
      return url;
    } catch {
      return null;
    }
  }

  async function hydrateEditableSurface(html: string) {
    if (!surfaceEl) return;

    // Parse Rust-sanitized HTML into an inert document before mounting nodes.
    const parsed = new DOMParser().parseFromString(html, 'text/html');

    // Make GFM task list checkboxes interactive in WYSIWYG mode.
    for (const cb of Array.from(parsed.body.querySelectorAll('input[type="checkbox"]'))) {
      cb.removeAttribute('disabled');
    }

    // Preserve `jot://` resource origins in `data-jot-src` / `data-jot-href` before swapping blob URLs.
    const imgsToHydrate: Array<{ img: HTMLImageElement; resId: string }> = [];
    for (const img of Array.from(parsed.body.querySelectorAll('img'))) {
      const src = img.getAttribute('src') ?? '';
      if (src.startsWith('jot://')) {
        const resId = src.slice('jot://'.length);
        img.setAttribute('data-jot-src', src);
        imgsToHydrate.push({ img, resId });
      }
    }
    for (const a of Array.from(parsed.body.querySelectorAll('a'))) {
      const href = a.getAttribute('href') ?? '';
      if (href.startsWith('jot://')) {
        a.setAttribute('data-jot-href', href);
      }
    }

    surfaceEl.replaceChildren(...Array.from(parsed.body.childNodes));
    if (surfaceEl.childNodes.length === 0) {
      const p = document.createElement('p');
      p.append(document.createElement('br'));
      surfaceEl.append(p);
    }

    for (const { img, resId } of imgsToHydrate) {
      const blobUrl = await resolveResourceUrl(resId);
      if (blobUrl && img.isConnected) {
        img.src = blobUrl;
      }
    }
  }

  $effect(() => {
    const currentId = noteId;
    const currentVal = value;
    const currentHtml = rendered.html;
    if (!surfaceEl) return;

    // Re-hydrate when switching notes or when external content changed (e.g. restore revision / sync).
    const key = `${currentId}::${currentHtml}`;
    if (currentId !== lastHydratedKey.split('::')[0] || currentVal !== localMarkdown) {
      lastHydratedKey = key;
      localMarkdown = currentVal;
      void hydrateEditableSurface(currentHtml);
    }
  });

  function scheduleEmitMarkdown() {
    clearTimeout(emitTimer);
    emitTimer = setTimeout(() => {
      flushMarkdown();
    }, 120);
  }

  function flushMarkdown() {
    if (!surfaceEl) return;
    const md = domToMarkdown(surfaceEl);
    if (md !== localMarkdown) {
      localMarkdown = md;
      onChange(md);
    }
  }

  function updateToolbarStates() {
    if (!surfaceEl) return;
    try {
      activeFormats = {
        bold: document.queryCommandState('bold'),
        italic: document.queryCommandState('italic'),
        strike: document.queryCommandState('strikeThrough'),
        ul: document.queryCommandState('insertUnorderedList'),
        ol: document.queryCommandState('insertOrderedList'),
        block: (document.queryCommandValue('formatBlock') || 'p').toLowerCase().replace(/[<>]/g, ''),
      };
    } catch {
      // Ignore unsupported command query in restricted webviews.
    }
  }

  function runCommand(cmd: string, val?: string) {
    if (!surfaceEl) return;
    surfaceEl.focus();
    document.execCommand(cmd, false, val);
    updateToolbarStates();
    scheduleEmitMarkdown();
  }

  function toggleInlineCode() {
    if (!surfaceEl) return;
    surfaceEl.focus();
    const sel = window.getSelection();
    if (!sel || sel.rangeCount === 0) return;
    const range = sel.getRangeAt(0);
    const selectedText = range.toString() || 'code';
    const codeEl = document.createElement('code');
    codeEl.textContent = selectedText;
    range.deleteContents();
    range.insertNode(codeEl);
    range.setStartAfter(codeEl);
    range.collapse(true);
    sel.removeAllRanges();
    sel.addRange(range);
    scheduleEmitMarkdown();
  }

  function insertCodeBlock() {
    if (!surfaceEl) return;
    surfaceEl.focus();
    const pre = document.createElement('pre');
    const code = document.createElement('code');
    code.textContent = '\n';
    pre.append(code);
    insertBlockElement(pre);
  }

  function insertTaskItem() {
    if (!surfaceEl) return;
    surfaceEl.focus();
    const ul = document.createElement('ul');
    const li = document.createElement('li');
    const cb = document.createElement('input');
    cb.type = 'checkbox';
    li.append(cb, document.createTextNode(' ' + t('wysiwyg.taskPlaceholder')));
    ul.append(li);
    insertBlockElement(ul);
  }

  function insertTable() {
    if (!surfaceEl) return;
    surfaceEl.focus();
    const table = document.createElement('table');
    const thead = document.createElement('thead');
    const headRow = document.createElement('tr');
    for (const label of [t('wysiwyg.col1'), t('wysiwyg.col2')]) {
      const th = document.createElement('th');
      th.textContent = label;
      headRow.append(th);
    }
    thead.append(headRow);
    const tbody = document.createElement('tbody');
    const bodyRow = document.createElement('tr');
    for (let i = 0; i < 2; i++) {
      const td = document.createElement('td');
      td.textContent = '…';
      bodyRow.append(td);
    }
    tbody.append(bodyRow);
    table.append(thead, tbody);
    insertBlockElement(table);
  }

  function insertLink() {
    if (!surfaceEl) return;
    const url = window.prompt(t('wysiwyg.promptLinkUrl'), 'https://');
    if (!url || !url.trim()) return;
    runCommand('createLink', url.trim());
  }

  function insertBlockElement(el: HTMLElement) {
    if (!surfaceEl) return;
    const sel = window.getSelection();
    if (sel && sel.rangeCount > 0 && surfaceEl.contains(sel.anchorNode)) {
      const range = sel.getRangeAt(0);
      range.collapse(false);
      range.insertNode(el);
      const after = document.createElement('p');
      after.append(document.createElement('br'));
      el.after(after);
    } else {
      surfaceEl.append(el);
    }
    scheduleEmitMarkdown();
  }

  export async function insertAtCursor(markdownSnippet: string) {
    if (!surfaceEl || !markdownSnippet) return;
    // Support image / link attachment markdown snippets emitted by App.svelte.
    const lines = markdownSnippet.split('\n').filter(Boolean);
    for (const line of lines) {
      const imgMatch = line.match(/^!\[([^\]]*)\]\(:\/([a-fA-F0-9-]+)\)$/);
      if (imgMatch) {
        const [, alt, resId] = imgMatch;
        const img = document.createElement('img');
        img.alt = alt;
        img.setAttribute('data-jot-src', `jot://${resId}`);
        const blobUrl = await resolveResourceUrl(resId);
        if (blobUrl) img.src = blobUrl;
        const p = document.createElement('p');
        p.append(img);
        insertBlockElement(p);
        continue;
      }
      const linkMatch = line.match(/^\[([^\]]+)\]\(:\/([a-fA-F0-9-]+)\)$/);
      if (linkMatch) {
        const [, label, resId] = linkMatch;
        const a = document.createElement('a');
        a.textContent = label;
        a.setAttribute('href', `jot://${resId}`);
        a.setAttribute('data-jot-href', `jot://${resId}`);
        const p = document.createElement('p');
        p.append(a);
        insertBlockElement(p);
        continue;
      }
      const p = document.createElement('p');
      p.textContent = line;
      insertBlockElement(p);
    }
    flushMarkdown();
  }

  async function handleFiles(files: FileList | File[]) {
    if (!files || files.length === 0) return;
    const snippets = await onAttachFiles(files);
    if (snippets.length > 0) {
      await insertAtCursor(snippets.join('\n'));
    }
  }

  function handleKeydown(e: KeyboardEvent) {
    if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 's') {
      e.preventDefault();
      flushMarkdown();
      onSaveShortcut();
    }
  }

  // Roving tabindex keyboard navigation fallback for role="toolbar" (Modern Web Guidance)
  function handleToolbarKeydown(e: KeyboardEvent) {
    if (!toolbarEl) return;
    if (!['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(e.key)) return;
    const buttons = Array.from(toolbarEl.querySelectorAll<HTMLButtonElement>('button'));
    if (buttons.length === 0) return;
    const idx = buttons.indexOf(document.activeElement as HTMLButtonElement);
    if (idx === -1) return;
    e.preventDefault();
    let next = idx;
    if (e.key === 'ArrowRight') next = (idx + 1) % buttons.length;
    else if (e.key === 'ArrowLeft') next = (idx - 1 + buttons.length) % buttons.length;
    else if (e.key === 'Home') next = 0;
    else if (e.key === 'End') next = buttons.length - 1;
    buttons.forEach((b, i) => (b.tabIndex = i === next ? 0 : -1));
    buttons[next].focus();
  }
</script>

<div class={['wysiwyg-shell', { 'drag-over': dragOver }]}>
  <div
    bind:this={toolbarEl}
    class="wysiwyg-toolbar"
    role="toolbar"
    aria-label={t('wysiwyg.toolbarLabel')}
    aria-controls="jot-wysiwyg-surface"
    tabindex="-1"
    onkeydown={handleToolbarKeydown}
  >
    <div class="tb-group" role="group" aria-label={t('wysiwyg.groupHeadings')}>
      <button
        type="button"
        tabindex="0"
        aria-pressed={activeFormats.block === 'h1'}
        title="H1"
        onclick={() => runCommand('formatBlock', activeFormats.block === 'h1' ? 'P' : 'H1')}
      >
        H1
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-pressed={activeFormats.block === 'h2'}
        title="H2"
        onclick={() => runCommand('formatBlock', activeFormats.block === 'h2' ? 'P' : 'H2')}
      >
        H2
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-pressed={activeFormats.block === 'h3'}
        title="H3"
        onclick={() => runCommand('formatBlock', activeFormats.block === 'h3' ? 'P' : 'H3')}
      >
        H3
      </button>
    </div>

    <span class="tb-sep" role="separator" aria-orientation="vertical"></span>

    <div class="tb-group" role="group" aria-label={t('wysiwyg.groupStyle')}>
      <button
        type="button"
        tabindex="-1"
        aria-pressed={activeFormats.bold}
        aria-label={t('wysiwyg.bold')}
        title={t('wysiwyg.bold')}
        onclick={() => runCommand('bold')}
      >
        <strong>B</strong>
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-pressed={activeFormats.italic}
        aria-label={t('wysiwyg.italic')}
        title={t('wysiwyg.italic')}
        onclick={() => runCommand('italic')}
      >
        <em>I</em>
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-pressed={activeFormats.strike}
        aria-label={t('wysiwyg.strike')}
        title={t('wysiwyg.strike')}
        onclick={() => runCommand('strikeThrough')}
      >
        <s>S</s>
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-label={t('wysiwyg.inlineCode')}
        title={t('wysiwyg.inlineCode')}
        onclick={toggleInlineCode}
      >
        &lt;/&gt;
      </button>
    </div>

    <span class="tb-sep" role="separator" aria-orientation="vertical"></span>

    <div class="tb-group" role="group" aria-label={t('wysiwyg.groupLists')}>
      <button
        type="button"
        tabindex="-1"
        aria-pressed={activeFormats.ul}
        aria-label={t('wysiwyg.bulletList')}
        title={t('wysiwyg.bulletList')}
        onclick={() => runCommand('insertUnorderedList')}
      >
        •
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-pressed={activeFormats.ol}
        aria-label={t('wysiwyg.orderedList')}
        title={t('wysiwyg.orderedList')}
        onclick={() => runCommand('insertOrderedList')}
      >
        1.
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-label={t('wysiwyg.taskList')}
        title={t('wysiwyg.taskList')}
        onclick={insertTaskItem}
      >
        ☑
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-pressed={activeFormats.block === 'blockquote'}
        aria-label={t('wysiwyg.quote')}
        title={t('wysiwyg.quote')}
        onclick={() =>
          runCommand('formatBlock', activeFormats.block === 'blockquote' ? 'P' : 'BLOCKQUOTE')}
      >
        “
      </button>
    </div>

    <span class="tb-sep" role="separator" aria-orientation="vertical"></span>

    <div class="tb-group" role="group" aria-label={t('wysiwyg.groupInsert')}>
      <button
        type="button"
        tabindex="-1"
        aria-label={t('wysiwyg.codeBlock')}
        title={t('wysiwyg.codeBlock')}
        onclick={insertCodeBlock}
      >
        {`{}`}
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-label={t('wysiwyg.table')}
        title={t('wysiwyg.table')}
        onclick={insertTable}
      >
        ⊞
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-label={t('wysiwyg.link')}
        title={t('wysiwyg.link')}
        onclick={insertLink}
      >
        🔗
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-label={t('wysiwyg.hr')}
        title={t('wysiwyg.hr')}
        onclick={() => runCommand('insertHorizontalRule')}
      >
        ―
      </button>
    </div>

    <span class="tb-sep" role="separator" aria-orientation="vertical"></span>

    <div class="tb-group" role="group" aria-label={t('wysiwyg.groupHistory')}>
      <button
        type="button"
        tabindex="-1"
        aria-label={t('wysiwyg.undo')}
        title={t('wysiwyg.undo')}
        onclick={() => runCommand('undo')}
      >
        ↶
      </button>
      <button
        type="button"
        tabindex="-1"
        aria-label={t('wysiwyg.redo')}
        title={t('wysiwyg.redo')}
        onclick={() => runCommand('redo')}
      >
        ↷
      </button>
    </div>
  </div>

  <!-- svelte-ignore a11y_no_static_element_interactions -->
  <div
    id="jot-wysiwyg-surface"
    bind:this={surfaceEl}
    class="wysiwyg-surface markdown-body"
    contenteditable="true"
    role="textbox"
    tabindex="0"
    aria-multiline="true"
    aria-label={t('wysiwyg.editorLabel')}
    spellcheck="true"
    oninput={() => {
      updateToolbarStates();
      scheduleEmitMarkdown();
    }}
    onchange={(e) => {
      if ((e.target as HTMLElement)?.tagName === 'INPUT') {
        scheduleEmitMarkdown();
      }
    }}
    onkeyup={updateToolbarStates}
    onmouseup={updateToolbarStates}
    onkeydown={handleKeydown}
    onblur={flushMarkdown}
    onpaste={(e) => {
      const files = e.clipboardData?.files;
      if (files && files.length > 0) {
        e.preventDefault();
        void handleFiles(files);
      }
    }}
    ondragover={(e) => {
      if (e.dataTransfer?.types.includes('Files')) {
        e.preventDefault();
        dragOver = true;
      }
    }}
    ondragleave={() => (dragOver = false)}
    ondrop={(e) => {
      dragOver = false;
      const files = e.dataTransfer?.files;
      if (files && files.length > 0) {
        e.preventDefault();
        void handleFiles(files);
      }
    }}
  ></div>

  {#if dragOver}
    <div class="drop-overlay">{dropHint}</div>
  {/if}
</div>

<style>
  .wysiwyg-shell {
    position: relative;
    display: flex;
    flex-direction: column;
    width: 100%;
    height: 100%;
    overflow: hidden;
    background: var(--bg-editor);
  }

  .wysiwyg-shell.drag-over {
    outline: 2px dashed var(--accent);
    outline-offset: -4px;
  }

  .wysiwyg-toolbar {
    display: flex;
    align-items: center;
    flex-wrap: wrap;
    gap: 4px;
    padding: 6px 12px;
    border-bottom: 1px solid var(--border);
    background: var(--bg-sidebar);
    flex-shrink: 0;
  }

  .tb-group {
    display: flex;
    align-items: center;
    gap: 2px;
  }

  .tb-sep {
    inline-size: 0;
    block-size: 18px;
    border-inline-start: 1px solid var(--border);
    margin: 0 4px;
  }

  .wysiwyg-toolbar button {
    min-inline-size: 28px;
    min-block-size: 28px;
    padding: 0 7px;
    border-radius: 5px;
    font-size: 12.5px;
    color: var(--text-secondary);
    border: 1px solid transparent;
  }

  @media (hover: hover) {
    .wysiwyg-toolbar button:hover {
      background: var(--bg-hover);
      color: var(--text-primary);
    }
  }

  .wysiwyg-toolbar button[aria-pressed='true'] {
    background: var(--bg-active);
    color: var(--accent);
    border-color: var(--accent);
    font-weight: 600;
  }

  .wysiwyg-toolbar button:focus-visible {
    outline: 2px solid var(--accent);
    outline-offset: 2px;
  }

  .wysiwyg-surface {
    flex: 1;
    overflow-y: auto;
    padding: 18px 24px 48px;
    outline: none;
    line-height: 1.75;
    font-size: 15px;
    color: var(--text-primary);
  }

  .wysiwyg-surface :global(h1),
  .wysiwyg-surface :global(h2),
  .wysiwyg-surface :global(h3) {
    margin-top: 1.2em;
    margin-bottom: 0.45em;
    line-height: 1.3;
  }

  .wysiwyg-surface :global(p) {
    margin: 0.55em 0;
  }

  .wysiwyg-surface :global(pre) {
    background: var(--bg-code);
    border: 1px solid var(--border);
    border-radius: 6px;
    padding: 12px 14px;
    overflow-x: auto;
    font-family: var(--font-mono);
    font-size: 13px;
  }

  .wysiwyg-surface :global(code) {
    background: var(--bg-code);
    padding: 2px 5px;
    border-radius: 4px;
    font-family: var(--font-mono);
    font-size: 0.9em;
  }

  .wysiwyg-surface :global(pre code) {
    background: transparent;
    padding: 0;
  }

  .wysiwyg-surface :global(blockquote) {
    margin: 0.8em 0;
    padding: 4px 14px;
    border-left: 3px solid var(--accent);
    color: var(--text-secondary);
    background: var(--bg-sidebar);
  }

  .wysiwyg-surface :global(table) {
    width: 100%;
    border-collapse: collapse;
    margin: 12px 0;
  }

  .wysiwyg-surface :global(th),
  .wysiwyg-surface :global(td) {
    border: 1px solid var(--border);
    padding: 6px 10px;
    text-align: left;
    min-width: 60px;
  }

  .wysiwyg-surface :global(th) {
    background: var(--bg-sidebar);
  }

  .wysiwyg-surface :global(img) {
    max-width: 100%;
    height: auto;
    border-radius: 6px;
  }

  .drop-overlay {
    position: absolute;
    inset: 12px;
    border-radius: 8px;
    background: rgba(37, 99, 235, 0.12);
    color: var(--accent);
    font-weight: 600;
    font-size: 15px;
    display: flex;
    align-items: center;
    justify-content: center;
    pointer-events: none;
  }
</style>
