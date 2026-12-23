<script lang="ts">
  import { onDestroy } from 'svelte';
  import * as api from '../api';
  import { domToMarkdown } from '../htmlToMarkdown';
  import type { RenderedMarkdown } from '../types';
  import type { EditorFormatAction } from './EditorToolbar.svelte';

  interface Props {
    noteId: string;
    value: string;
    rendered: RenderedMarkdown;
    dropHint: string;
    spellcheck?: boolean;
    enableTextPatterns?: boolean;
    pastePreserveColors?: boolean;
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
    spellcheck = true,
    enableTextPatterns = true,
    pastePreserveColors = false,
    t,
    onChange,
    onSaveShortcut,
    onAttachFiles,
  }: Props = $props();

  let surfaceEl: HTMLDivElement | undefined = $state();
  let lastHydratedKey = '';
  let localMarkdown = '';
  let dragOver = $state(false);

  const blobUrlCache = new Map<string, string>();
  let emitTimer: ReturnType<typeof setTimeout> | undefined;

  onDestroy(() => {
    clearTimeout(emitTimer);
    for (const url of blobUrlCache.values()) {
      URL.revokeObjectURL(url);
    }
    blobUrlCache.clear();
  });

  export function focus() {
    surfaceEl?.focus();
  }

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

    const parsed = new DOMParser().parseFromString(html, 'text/html');

    for (const cb of Array.from(parsed.body.querySelectorAll('input[type="checkbox"]'))) {
      cb.removeAttribute('disabled');
    }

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

  function runCommand(cmd: string, val?: string) {
    if (!surfaceEl) return;
    surfaceEl.focus();
    document.execCommand(cmd, false, val);
    scheduleEmitMarkdown();
  }

  function wrapInlineTag(tagName: string, fallbackText: string, attrs?: Record<string, string>) {
    if (!surfaceEl) return;
    surfaceEl.focus();
    const sel = window.getSelection();
    if (!sel || sel.rangeCount === 0) return;
    const range = sel.getRangeAt(0);
    const selectedText = range.toString() || fallbackText;
    const el = document.createElement(tagName);
    if (attrs) {
      for (const [k, v] of Object.entries(attrs)) {
        el.setAttribute(k, v);
      }
    }
    el.textContent = selectedText;
    range.deleteContents();
    range.insertNode(el);
    range.setStartAfter(el);
    range.collapse(true);
    sel.removeAllRanges();
    sel.addRange(range);
    scheduleEmitMarkdown();
  }

  function toggleInlineCode() {
    wrapInlineTag('code', 'code');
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

  export function execFormat(action: EditorFormatAction) {
    if (!surfaceEl) return;
    switch (action) {
      case 'undo':
        runCommand('undo');
        return;
      case 'redo':
        runCommand('redo');
        return;
      case 'bold':
        runCommand('bold');
        return;
      case 'italic':
        runCommand('italic');
        return;
      case 'underline':
        runCommand('underline');
        return;
      case 'strike':
        runCommand('strikeThrough');
        return;
      case 'highlight':
        wrapInlineTag('mark', 'highlight');
        return;
      case 'superscript':
        runCommand('superscript');
        return;
      case 'subscript':
        runCommand('subscript');
        return;
      case 'clearFormat':
        runCommand('removeFormat');
        return;
      case 'link': {
        const url = window.prompt(t('wysiwyg.promptLinkUrl'), 'https://');
        if (url && url.trim()) runCommand('createLink', url.trim());
        return;
      }
      case 'inlineCode':
        toggleInlineCode();
        return;
      case 'codeBlock': {
        surfaceEl.focus();
        const pre = document.createElement('pre');
        const code = document.createElement('code');
        code.textContent = '\n';
        pre.append(code);
        insertBlockElement(pre);
        return;
      }
      case 'bulletList':
        runCommand('insertUnorderedList');
        return;
      case 'orderedList':
        runCommand('insertOrderedList');
        return;
      case 'taskList': {
        surfaceEl.focus();
        const ul = document.createElement('ul');
        const li = document.createElement('li');
        const cb = document.createElement('input');
        cb.type = 'checkbox';
        li.append(cb, document.createTextNode(' ' + t('wysiwyg.taskPlaceholder')));
        ul.append(li);
        insertBlockElement(ul);
        return;
      }
      case 'heading': {
        const cur = (document.queryCommandValue('formatBlock') || 'p')
          .toLowerCase()
          .replace(/[<>]/g, '');
        const next = cur === 'h2' ? 'H3' : cur === 'h3' ? 'P' : 'H2';
        runCommand('formatBlock', next);
        return;
      }
      case 'heading0':
        runCommand('formatBlock', 'P');
        return;
      case 'heading1':
        runCommand('formatBlock', 'H1');
        return;
      case 'heading2':
        runCommand('formatBlock', 'H2');
        return;
      case 'heading3':
        runCommand('formatBlock', 'H3');
        return;
      case 'heading4':
        runCommand('formatBlock', 'H4');
        return;
      case 'heading5':
        runCommand('formatBlock', 'H5');
        return;
      case 'heading6':
        runCommand('formatBlock', 'H6');
        return;
      case 'mathInline':
        wrapInlineTag('span', 'E = mc^2', { 'data-math-style': 'inline' });
        return;
      case 'mathBlock': {
        surfaceEl.focus();
        const div = document.createElement('div');
        div.setAttribute('data-math-style', 'display');
        div.textContent = '\\sum_{i=1}^{n} i = \\frac{n(n+1)}{2}';
        insertBlockElement(div);
        return;
      }
      case 'mermaid': {
        surfaceEl.focus();
        const pre = document.createElement('pre');
        const code = document.createElement('code');
        code.className = 'language-mermaid';
        code.textContent = 'flowchart LR\n  A[Start] --> B[End]';
        pre.append(code);
        insertBlockElement(pre);
        return;
      }
      case 'toc': {
        surfaceEl.focus();
        const nav = document.createElement('nav');
        nav.className = 'table-of-contents';
        const p = document.createElement('p');
        p.textContent = '[TOC]';
        nav.append(p);
        insertBlockElement(nav);
        return;
      }
      case 'hr':
        runCommand('insertHorizontalRule');
        return;
      case 'quote': {
        const cur = (document.queryCommandValue('formatBlock') || 'p')
          .toLowerCase()
          .replace(/[<>]/g, '');
        runCommand('formatBlock', cur === 'blockquote' ? 'P' : 'BLOCKQUOTE');
        return;
      }
      case 'table': {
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
        return;
      }
      case 'dateTime': {
        const d = new Date();
        const pad = (n: number) => String(n).padStart(2, '0');
        const formatted = `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ${pad(d.getHours())}:${pad(d.getMinutes())}`;
        runCommand('insertText', formatted);
        return;
      }
    }
  }

  export async function insertAtCursor(markdownSnippet: string) {
    if (!surfaceEl || !markdownSnippet) return;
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
      return;
    }
    if (enableTextPatterns && e.key === ' ') {
      const sel = window.getSelection();
      if (sel && sel.isCollapsed && sel.anchorNode?.nodeType === Node.TEXT_NODE) {
        const text = sel.anchorNode.textContent ?? '';
        const prefix = text.slice(0, sel.anchorOffset);
        if (/^#{1,6}$/.test(prefix)) {
          e.preventDefault();
          sel.anchorNode.textContent = text.slice(sel.anchorOffset);
          document.execCommand('formatBlock', false, `H${prefix.length}`);
          scheduleEmitMarkdown();
        } else if (prefix === '-' || prefix === '*') {
          e.preventDefault();
          sel.anchorNode.textContent = text.slice(sel.anchorOffset);
          document.execCommand('insertUnorderedList');
          scheduleEmitMarkdown();
        } else if (prefix === '1.') {
          e.preventDefault();
          sel.anchorNode.textContent = text.slice(sel.anchorOffset);
          document.execCommand('insertOrderedList');
          scheduleEmitMarkdown();
        } else if (prefix === '>') {
          e.preventDefault();
          sel.anchorNode.textContent = text.slice(sel.anchorOffset);
          document.execCommand('formatBlock', false, 'BLOCKQUOTE');
          scheduleEmitMarkdown();
        }
      }
    }
  }
</script>

<div class={['wysiwyg-shell', { 'drag-over': dragOver }]}>
  <!-- svelte-ignore a11y_click_events_have_key_events -->
  <!-- svelte-ignore a11y_no_static_element_interactions -->
  <div
    class="wysiwyg-scroll"
    onclick={(e) => {
      if (e.target === e.currentTarget) {
        surfaceEl?.focus();
      }
    }}
  >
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
      spellcheck={spellcheck}
      oninput={scheduleEmitMarkdown}
      onchange={(e) => {
        if ((e.target as HTMLElement)?.tagName === 'INPUT') {
          scheduleEmitMarkdown();
        }
      }}
      onkeydown={handleKeydown}
      onblur={flushMarkdown}
      onpaste={(e) => {
        const files = e.clipboardData?.files;
        if (files && files.length > 0) {
          e.preventDefault();
          void handleFiles(files);
          return;
        }
        if (!pastePreserveColors) {
          const html = e.clipboardData?.getData('text/html');
          if (html) {
            e.preventDefault();
            const cleaned = html
              .replace(/\sstyle="[^"]*"/gi, '')
              .replace(/\scolor="[^"]*"/gi, '');
            document.execCommand('insertHTML', false, cleaned);
            scheduleEmitMarkdown();
          }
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
  </div>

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
    background: var(--j-bg-1);
  }

  .wysiwyg-shell.drag-over {
    outline: 2px dashed var(--j-color-4);
    outline-offset: -4px;
  }

  .wysiwyg-scroll {
    flex: 1;
    width: 100%;
    min-height: 0;
    overflow-y: auto;
    padding: 18px 26px 48px;
    cursor: text;
    background: var(--j-bg-1);
  }

  .wysiwyg-surface {
    width: 100%;
    min-height: 100%;
    outline: none;
    text-align: left;
    line-height: 1.65;
    font-family: var(--viewer-font-family, var(--font-sans));
    font-size: var(--editor-font-size, 14px);
    color: var(--j-color-1);
  }

  .drop-overlay {
    position: absolute;
    inset: 12px;
    border-radius: 6px;
    background: rgba(45, 91, 229, 0.12);
    color: var(--j-color-4);
    font-weight: 600;
    font-size: 14px;
    display: flex;
    align-items: center;
    justify-content: center;
    pointer-events: none;
  }
</style>
