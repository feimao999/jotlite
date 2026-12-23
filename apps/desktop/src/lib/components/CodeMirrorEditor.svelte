<script lang="ts">
  import { onMount } from 'svelte';
  import { Compartment, EditorState } from '@codemirror/state';
  import {
    EditorView,
    highlightActiveLine,
    keymap,
    lineNumbers,
    placeholder as cmPlaceholder,
  } from '@codemirror/view';
  import {
    defaultKeymap,
    history,
    historyKeymap,
    indentWithTab,
    redo,
    undo,
  } from '@codemirror/commands';
  import { markdown } from '@codemirror/lang-markdown';
  import { languages } from '@codemirror/language-data';
  import { HighlightStyle, syntaxHighlighting } from '@codemirror/language';
  import { tags } from '@lezer/highlight';
  import Icon from './Icon.svelte';
  import { formatDateTime } from '../dateFormat';
  import type { EditorFormatAction } from './EditorToolbar.svelte';

  interface Props {
    noteId: string;
    value: string;
    dropHint: string;
    autoMatchingBraces?: boolean;
    highlightLine?: boolean;
    wordWrap?: boolean;
    showLineNumbers?: boolean;
    spellcheck?: boolean;
    dateFormat?: string;
    timeFormat?: string;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onChange: (nextValue: string) => void;
    onSaveShortcut: () => void;
    onAttachFiles: (files: FileList | File[]) => Promise<string[]>;
  }

  let {
    noteId,
    value,
    dropHint,
    autoMatchingBraces = true,
    highlightLine = true,
    wordWrap = true,
    showLineNumbers = false,
    spellcheck = false,
    dateFormat = 'YYYY-MM-DD',
    timeFormat = 'HH:mm',
    t,
    onChange,
    onSaveShortcut,
    onAttachFiles,
  }: Props = $props();

  const wrapComp = new Compartment();
  const activeLineComp = new Compartment();
  const lineNumComp = new Compartment();
  const braceComp = new Compartment();
  const spellComp = new Compartment();

  const BRACE_PAIRS: Record<string, string> = {
    '(': ')',
    '[': ']',
    '{': '}',
    '"': '"',
    "'": "'",
    '`': '`',
  };

  function makeAutoPairExtension() {
    return EditorView.inputHandler.of((edView, from, to, text) => {
      if (text.length !== 1 || !BRACE_PAIRS[text]) return false;
      const close = BRACE_PAIRS[text];
      const selected = edView.state.sliceDoc(from, to);
      edView.dispatch({
        changes: { from, to, insert: `${text}${selected}${close}` },
        selection: { anchor: from + 1, head: from + 1 + selected.length },
      });
      return true;
    });
  }

  let hostEl: HTMLDivElement | undefined = $state();
  let view: EditorView | undefined;
  let lastNoteId = '';
  let applyingExternal = false;
  let dragOver = $state(false);

  // Lightweight in-note Find & Replace state
  let findOpen = $state(false);
  let showReplace = $state(false);
  let findQuery = $state('');
  let replaceText = $state('');
  let caseSensitive = $state(false);
  let matchRanges = $state<Array<{ from: number; to: number }>>([]);
  let activeMatchIdx = $state(-1);
  let findInputEl: HTMLInputElement | undefined = $state();

  export function focus() {
    view?.focus();
  }

  export function openFind(withReplace = false) {
    findOpen = true;
    if (withReplace) showReplace = true;
    if (view) {
      const { from, to } = view.state.selection.main;
      if (to > from && to - from < 120) {
        const sel = view.state.sliceDoc(from, to);
        if (!sel.includes('\n')) {
          findQuery = sel;
        }
      }
    }
    recomputeMatches(false);
    queueMicrotask(() => {
      findInputEl?.focus();
      findInputEl?.select();
    });
  }

  function closeFind() {
    findOpen = false;
    view?.focus();
  }

  function recomputeMatches(jumpToNearest = false) {
    if (!view || !findQuery) {
      matchRanges = [];
      activeMatchIdx = -1;
      return;
    }
    const doc = view.state.doc.toString();
    const hay = caseSensitive ? doc : doc.toLowerCase();
    const needle = caseSensitive ? findQuery : findQuery.toLowerCase();
    const found: Array<{ from: number; to: number }> = [];
    let start = 0;
    while (start <= hay.length) {
      const idx = hay.indexOf(needle, start);
      if (idx === -1) break;
      found.push({ from: idx, to: idx + needle.length });
      start = idx + Math.max(1, needle.length);
      if (found.length >= 2000) break;
    }
    matchRanges = found;
    if (found.length === 0) {
      activeMatchIdx = -1;
      return;
    }
    const cursor = view.state.selection.main.from;
    let nearest = found.findIndex((r) => r.from >= cursor);
    if (nearest === -1) nearest = 0;
    activeMatchIdx = nearest;
    if (jumpToNearest) {
      selectMatch(nearest, false);
    }
  }

  function selectMatch(idx: number, focusEditor = false) {
    if (!view || matchRanges.length === 0) return;
    const clamped = ((idx % matchRanges.length) + matchRanges.length) % matchRanges.length;
    activeMatchIdx = clamped;
    const r = matchRanges[clamped];
    view.dispatch({
      selection: { anchor: r.from, head: r.to },
      effects: EditorView.scrollIntoView(r.from, { y: 'center' }),
    });
    if (focusEditor) view.focus();
  }

  function findStep(delta: 1 | -1) {
    if (matchRanges.length === 0) {
      recomputeMatches(true);
      return;
    }
    selectMatch(activeMatchIdx + delta, false);
  }

  function replaceCurrent() {
    if (!view || matchRanges.length === 0 || activeMatchIdx < 0) return;
    const r = matchRanges[activeMatchIdx];
    view.dispatch({
      changes: { from: r.from, to: r.to, insert: replaceText },
      selection: { anchor: r.from + replaceText.length },
    });
    recomputeMatches(true);
  }

  function replaceAll() {
    if (!view || matchRanges.length === 0) return;
    const changes = matchRanges.map((r) => ({ from: r.from, to: r.to, insert: replaceText }));
    view.dispatch({ changes });
    recomputeMatches(false);
  }

  export function insertAtCursor(snippet: string) {
    if (!view || !snippet) return;
    const { from, to } = view.state.selection.main;
    view.dispatch({
      changes: { from, to, insert: snippet },
      selection: { anchor: from + snippet.length },
    });
    view.focus();
  }

  function wrapSelection(prefix: string, suffix: string, fallback = '') {
    if (!view) return;
    const { from, to } = view.state.selection.main;
    const selected = view.state.sliceDoc(from, to);
    // Toggle off if already wrapped with identical markers
    if (
      selected &&
      from >= prefix.length &&
      to + suffix.length <= view.state.doc.length &&
      view.state.sliceDoc(from - prefix.length, from) === prefix &&
      view.state.sliceDoc(to, to + suffix.length) === suffix
    ) {
      view.dispatch({
        changes: { from: from - prefix.length, to: to + suffix.length, insert: selected },
        selection: { anchor: from - prefix.length, head: from - prefix.length + selected.length },
      });
      view.focus();
      return;
    }
    const inner = selected || fallback;
    const inserted = `${prefix}${inner}${suffix}`;
    view.dispatch({
      changes: { from, to, insert: inserted },
      selection: { anchor: from + prefix.length, head: from + prefix.length + inner.length },
    });
    view.focus();
  }

  function prefixSelectedLines(prefix: string, numbered = false) {
    if (!view) return;
    const { from, to } = view.state.selection.main;
    const startLine = view.state.doc.lineAt(from);
    const endLine = view.state.doc.lineAt(to);
    const changes: Array<{ from: number; to: number; insert: string }> = [];
    let idx = 1;
    for (let ln = startLine.number; ln <= endLine.number; ln++) {
      const line = view.state.doc.line(ln);
      const token = numbered ? `${idx++}. ` : prefix;
      if (!numbered && line.text.startsWith(prefix)) {
        changes.push({ from: line.from, to: line.from + prefix.length, insert: '' });
      } else {
        changes.push({ from: line.from, to: line.from, insert: token });
      }
    }
    view.dispatch({ changes });
    view.focus();
  }

  function setHeadingLevel(level: number) {
    if (!view) return;
    const { from, to } = view.state.selection.main;
    const startLine = view.state.doc.lineAt(from);
    const endLine = view.state.doc.lineAt(to);
    const changes: Array<{ from: number; to: number; insert: string }> = [];
    const targetPrefix = level > 0 ? `${'#'.repeat(level)} ` : '';
    for (let ln = startLine.number; ln <= endLine.number; ln++) {
      const line = view.state.doc.line(ln);
      const match = line.text.match(/^(#{1,6})\s+/);
      if (match) {
        changes.push({ from: line.from, to: line.from + match[0].length, insert: targetPrefix });
      } else if (targetPrefix) {
        changes.push({ from: line.from, to: line.from, insert: targetPrefix });
      }
    }
    if (changes.length > 0) {
      view.dispatch({ changes });
    }
    view.focus();
  }

  function cycleHeading() {
    if (!view) return;
    const { from } = view.state.selection.main;
    const line = view.state.doc.lineAt(from);
    const match = line.text.match(/^(#{1,6})\s+/);
    if (!match) {
      setHeadingLevel(2);
    } else if (match[1].length >= 4) {
      setHeadingLevel(0);
    } else {
      setHeadingLevel(match[1].length + 1);
    }
  }

  function clearInlineFormatting() {
    if (!view) return;
    const { from, to } = view.state.selection.main;
    if (to === from) {
      // Clear heading/quote/list prefix on current line
      const line = view.state.doc.lineAt(from);
      const cleaned = line.text
        .replace(/^(?:#{1,6}\s+|>\s+|-\s+\[[ xX]\]\s+|[-*+]\s+|\d+\.\s+)/, '')
        .replace(/(\*\*|__|~~|==|\+\+|`|\^|~)([^`]+?)\1/g, '$2');
      view.dispatch({ changes: { from: line.from, to: line.to, insert: cleaned } });
      view.focus();
      return;
    }
    const selected = view.state.sliceDoc(from, to);
    const cleaned = selected
      .replace(/^(?:#{1,6}\s+|>\s+|-\s+\[[ xX]\]\s+|[-*+]\s+|\d+\.\s+)/gm, '')
      .replace(/\*\*([^*]+)\*\*/g, '$1')
      .replace(/__([^_]+)__/g, '$1')
      .replace(/\*([^*]+)\*/g, '$1')
      .replace(/~~([^~]+)~~/g, '$1')
      .replace(/==([^=]+)==/g, '$1')
      .replace(/\+\+([^+]+)\+\+/g, '$1')
      .replace(/`([^`]+)`/g, '$1')
      .replace(/\^([^^\s]+)\^/g, '$1')
      .replace(/~([^~\s]+)~/g, '$1');
    view.dispatch({
      changes: { from, to, insert: cleaned },
      selection: { anchor: from, head: from + cleaned.length },
    });
    view.focus();
  }

  export function execFormat(action: EditorFormatAction) {
    if (!view) return;
    switch (action) {
      case 'undo':
        undo(view);
        view.focus();
        return;
      case 'redo':
        redo(view);
        view.focus();
        return;
      case 'bold':
        wrapSelection('**', '**', 'bold');
        return;
      case 'italic':
        wrapSelection('*', '*', 'italic');
        return;
      case 'underline':
        wrapSelection('++', '++', 'text');
        return;
      case 'strike':
        wrapSelection('~~', '~~', 'text');
        return;
      case 'highlight':
        wrapSelection('==', '==', 'highlight');
        return;
      case 'superscript':
        wrapSelection('^', '^', '2');
        return;
      case 'subscript':
        wrapSelection('~', '~', '2');
        return;
      case 'clearFormat':
        clearInlineFormatting();
        return;
      case 'link': {
        const { from, to } = view.state.selection.main;
        const selected = view.state.sliceDoc(from, to) || 'link';
        const snippet = `[${selected}](https://)`;
        view.dispatch({
          changes: { from, to, insert: snippet },
          selection: { anchor: from + selected.length + 3, head: from + snippet.length - 1 },
        });
        view.focus();
        return;
      }
      case 'inlineCode':
        wrapSelection('`', '`', 'code');
        return;
      case 'codeBlock':
        wrapSelection('\n```\n', '\n```\n', '');
        return;
      case 'bulletList':
        prefixSelectedLines('- ');
        return;
      case 'orderedList':
        prefixSelectedLines('1. ', true);
        return;
      case 'taskList':
        prefixSelectedLines('- [ ] ');
        return;
      case 'heading':
        cycleHeading();
        return;
      case 'heading0':
        setHeadingLevel(0);
        return;
      case 'heading1':
        setHeadingLevel(1);
        return;
      case 'heading2':
        setHeadingLevel(2);
        return;
      case 'heading3':
        setHeadingLevel(3);
        return;
      case 'heading4':
        setHeadingLevel(4);
        return;
      case 'heading5':
        setHeadingLevel(5);
        return;
      case 'heading6':
        setHeadingLevel(6);
        return;
      case 'hr':
        insertAtCursor('\n---\n');
        return;
      case 'quote':
        prefixSelectedLines('> ');
        return;
      case 'table':
        insertAtCursor('\n| Column 1 | Column 2 |\n| --- | --- |\n|  |  |\n');
        return;
      case 'mathInline':
        wrapSelection('$', '$', 'E = mc^2');
        return;
      case 'mathBlock':
        wrapSelection('\n$$\n', '\n$$\n', '\\sum_{i=1}^{n} i = \\frac{n(n+1)}{2}');
        return;
      case 'mermaid':
        insertAtCursor('\n```mermaid\nflowchart LR\n  A[Start] --> B[End]\n```\n');
        return;
      case 'toc':
        insertAtCursor('\n[toc]\n\n');
        return;
      case 'dateTime': {
        insertAtCursor(formatDateTime(Date.now(), dateFormat, timeFormat));
        return;
      }
    }
  }

  async function processFiles(files: FileList | File[]) {
    if (!files || files.length === 0) return;
    const snippets = await onAttachFiles(files);
    if (snippets.length > 0) {
      insertAtCursor(snippets.join('\n'));
    }
  }

  const jotTheme = EditorView.theme({
    '&': {
      height: '100%',
      backgroundColor: 'var(--j-bg-1)',
      color: 'var(--j-color-1)',
      fontSize: 'var(--editor-font-size, 14px)',
    },
    '.cm-scroller': {
      fontFamily: 'var(--editor-font-family, var(--font-sans))',
      lineHeight: '1.65',
      padding: '18px 26px 40px',
      overflow: 'auto',
    },
    '.cm-content': {
      caretColor: 'var(--j-color-4)',
      maxWidth: 'var(--editor-max-width, none)',
      marginInline: 'auto',
    },
    '.cm-cursor': {
      borderLeftColor: 'var(--j-color-4)',
    },
    '&.cm-focused .cm-selectionBackground, .cm-selectionBackground': {
      backgroundColor: 'var(--j-selection)',
    },
    '&.cm-focused': {
      outline: 'none',
    },
    '.cm-activeLine': {
      backgroundColor: 'var(--j-hover-3-dim)',
    },
    '.cm-gutters': {
      backgroundColor: 'var(--j-bg-3)',
      color: 'var(--j-color-faded)',
      borderRight: '1px solid var(--j-divider)',
    },
  });

  const mdHighlight = HighlightStyle.define([
    { tag: tags.heading1, fontSize: '1.4em', fontWeight: '700', color: 'var(--j-color-1)' },
    { tag: tags.heading2, fontSize: '1.22em', fontWeight: '700', color: 'var(--j-color-1)' },
    { tag: tags.heading3, fontSize: '1.1em', fontWeight: '600', color: 'var(--j-color-1)' },
    { tag: tags.strong, fontWeight: '700' },
    { tag: tags.emphasis, fontStyle: 'italic' },
    { tag: tags.monospace, fontFamily: 'var(--editor-font-mono, var(--font-mono))', color: 'var(--j-url)' },
    { tag: tags.link, color: 'var(--j-url)', textDecoration: 'underline' },
    { tag: tags.quote, color: 'var(--j-color-faded)', fontStyle: 'italic' },
    { tag: tags.meta, color: 'var(--j-color-faded)' },
  ]);

  onMount(() => {
    if (!hostEl) return;

    const state = EditorState.create({
      doc: value,
      extensions: [
        history(),
        wrapComp.of(wordWrap ? EditorView.lineWrapping : []),
        activeLineComp.of(highlightLine ? highlightActiveLine() : []),
        lineNumComp.of(showLineNumbers ? lineNumbers() : []),
        braceComp.of(autoMatchingBraces ? makeAutoPairExtension() : []),
        spellComp.of(
          EditorView.contentAttributes.of({
            spellcheck: spellcheck ? 'true' : 'false',
          }),
        ),
        markdown({ codeLanguages: languages }),
        syntaxHighlighting(mdHighlight),
        jotTheme,
        cmPlaceholder('Markdown...'),
        keymap.of([
          {
            key: 'Mod-s',
            run: () => {
              onSaveShortcut();
              return true;
            },
          },
          {
            key: 'Mod-b',
            run: () => {
              execFormat('bold');
              return true;
            },
          },
          {
            key: 'Mod-i',
            run: () => {
              execFormat('italic');
              return true;
            },
          },
          {
            key: 'Mod-u',
            run: () => {
              execFormat('underline');
              return true;
            },
          },
          {
            key: 'Mod-k',
            run: () => {
              execFormat('link');
              return true;
            },
          },
          {
            key: 'Mod-f',
            run: () => {
              openFind(false);
              return true;
            },
          },
          {
            key: 'Mod-h',
            run: () => {
              openFind(true);
              return true;
            },
          },
          indentWithTab,
          ...defaultKeymap,
          ...historyKeymap,
        ]),
        EditorView.domEventHandlers({
          paste(event) {
            const files = event.clipboardData?.files;
            if (files && files.length > 0) {
              event.preventDefault();
              void processFiles(files);
              return true;
            }
            return false;
          },
          dragover(event) {
            if (event.dataTransfer?.types.includes('Files')) {
              event.preventDefault();
              dragOver = true;
            }
            return false;
          },
          dragleave() {
            dragOver = false;
            return false;
          },
          drop(event) {
            dragOver = false;
            const files = event.dataTransfer?.files;
            if (files && files.length > 0) {
              event.preventDefault();
              void processFiles(files);
              return true;
            }
            return false;
          },
        }),
        EditorView.updateListener.of((update) => {
          if (update.docChanged && !applyingExternal) {
            onChange(update.state.doc.toString());
            if (findOpen && findQuery) {
              recomputeMatches(false);
            }
          }
        }),
      ],
    });

    view = new EditorView({ state, parent: hostEl });
    lastNoteId = noteId;

    return () => {
      view?.destroy();
      view = undefined;
    };
  });

  $effect(() => {
    const w = wordWrap;
    const h = highlightLine;
    const ln = showLineNumbers;
    const b = autoMatchingBraces;
    const sp = spellcheck;
    if (!view) return;
    view.dispatch({
      effects: [
        wrapComp.reconfigure(w ? EditorView.lineWrapping : []),
        activeLineComp.reconfigure(h ? highlightActiveLine() : []),
        lineNumComp.reconfigure(ln ? lineNumbers() : []),
        braceComp.reconfigure(b ? makeAutoPairExtension() : []),
        spellComp.reconfigure(
          EditorView.contentAttributes.of({ spellcheck: sp ? 'true' : 'false' }),
        ),
      ],
    });
  });

  $effect(() => {
    const currentId = noteId;
    const currentVal = value;
    if (!view) return;
    if (currentId !== lastNoteId || currentVal !== view.state.doc.toString()) {
      applyingExternal = true;
      view.dispatch({
        changes: { from: 0, to: view.state.doc.length, insert: currentVal },
      });
      applyingExternal = false;
      lastNoteId = currentId;
      if (findOpen && findQuery) {
        recomputeMatches(false);
      }
    }
  });
</script>

<div class={['cm-wrap', { 'drag-over': dragOver }]}>
  {#if findOpen}
    <div class="find-bar" role="search" aria-label={t('editor.findInNote')}>
      <div class="find-row">
        <button
          type="button"
          class="find-icon-btn"
          title={t('editor.toggleReplace')}
          aria-label={t('editor.toggleReplace')}
          aria-expanded={showReplace}
          onclick={() => (showReplace = !showReplace)}
        >
          <Icon name={showReplace ? 'chevron-down' : 'chevron-right'} size={12} />
        </button>
        <input
          bind:this={findInputEl}
          type="search"
          class="find-input"
          placeholder={t('editor.findPlaceholder')}
          bind:value={findQuery}
          oninput={() => recomputeMatches(true)}
          onkeydown={(e) => {
            if (e.key === 'Enter') {
              e.preventDefault();
              findStep(e.shiftKey ? -1 : 1);
            } else if (e.key === 'Escape') {
              e.preventDefault();
              closeFind();
            }
          }}
        />
        <span class="find-count">
          {#if findQuery}
            {matchRanges.length > 0 ? `${activeMatchIdx + 1} / ${matchRanges.length}` : '0 / 0'}
          {/if}
        </span>
        <button
          type="button"
          class={['find-case-btn', { active: caseSensitive }]}
          title={t('editor.matchCase')}
          aria-pressed={caseSensitive}
          onclick={() => {
            caseSensitive = !caseSensitive;
            recomputeMatches(true);
          }}
        >
          Aa
        </button>
        <button
          type="button"
          class="find-icon-btn"
          disabled={matchRanges.length === 0}
          title={t('editor.findPrev')}
          aria-label={t('editor.findPrev')}
          onclick={() => findStep(-1)}
        >
          <Icon name="chevron-up" size={13} />
        </button>
        <button
          type="button"
          class="find-icon-btn"
          disabled={matchRanges.length === 0}
          title={t('editor.findNext')}
          aria-label={t('editor.findNext')}
          onclick={() => findStep(1)}
        >
          <Icon name="chevron-down" size={13} />
        </button>
        <button
          type="button"
          class="find-icon-btn"
          title={t('settings.close')}
          aria-label={t('settings.close')}
          onclick={closeFind}
        >
          <Icon name="close" size={13} />
        </button>
      </div>

      {#if showReplace}
        <div class="find-row replace-row">
          <span class="replace-spacer"></span>
          <input
            type="text"
            class="find-input"
            placeholder={t('editor.replacePlaceholder')}
            bind:value={replaceText}
            onkeydown={(e) => {
              if (e.key === 'Enter') {
                e.preventDefault();
                replaceCurrent();
              } else if (e.key === 'Escape') {
                e.preventDefault();
                closeFind();
              }
            }}
          />
          <button
            type="button"
            class="find-text-btn"
            disabled={matchRanges.length === 0}
            onclick={replaceCurrent}
          >
            {t('editor.replaceOne')}
          </button>
          <button
            type="button"
            class="find-text-btn"
            disabled={matchRanges.length === 0}
            onclick={replaceAll}
          >
            {t('editor.replaceAll')}
          </button>
        </div>
      {/if}
    </div>
  {/if}

  <div class="cm-host" bind:this={hostEl}></div>
  {#if dragOver}
    <div class="drop-overlay">{dropHint}</div>
  {/if}
</div>

<style>
  .cm-wrap {
    position: relative;
    display: flex;
    flex-direction: column;
    width: 100%;
    height: 100%;
    overflow: hidden;
    background: var(--j-bg-1);
  }

  .find-bar {
    display: flex;
    flex-direction: column;
    gap: 5px;
    padding: 6px 10px;
    background: var(--j-bg-3);
    border-bottom: 1px solid var(--j-divider);
    flex-shrink: 0;
  }

  .find-row {
    display: flex;
    align-items: center;
    gap: 4px;
  }

  .replace-spacer {
    width: 22px;
    flex-shrink: 0;
  }

  .find-input {
    flex: 1;
    min-width: 100px;
    height: 24px;
    padding: 0 7px;
    font-size: 12px;
    background: var(--j-bg-1);
    border: 1px solid var(--j-divider);
    border-radius: 3px;
  }

  .find-count {
    font-size: 11px;
    color: var(--j-color-faded);
    min-width: 38px;
    text-align: center;
    font-variant-numeric: tabular-nums;
  }

  .find-icon-btn,
  .find-case-btn,
  .find-text-btn {
    height: 24px;
    border-radius: 3px;
    color: var(--j-color-3);
    display: inline-flex;
    align-items: center;
    justify-content: center;
    font-size: 11.5px;
    flex-shrink: 0;
  }

  .find-icon-btn {
    width: 24px;
  }

  .find-case-btn {
    padding: 0 6px;
    font-weight: 600;
    border: 1px solid transparent;
  }

  .find-case-btn.active {
    background: var(--j-bg-4-dimmed);
    color: var(--j-color-4);
    border-color: var(--j-color-4);
  }

  .find-text-btn {
    padding: 0 8px;
    background: var(--j-bg-1);
    border: 1px solid var(--j-divider);
    color: var(--j-color-1);
  }

  .find-icon-btn:hover:not(:disabled),
  .find-case-btn:hover:not(:disabled),
  .find-text-btn:hover:not(:disabled) {
    background: var(--j-hover-3);
    color: var(--j-color-1);
  }

  .find-icon-btn:disabled,
  .find-text-btn:disabled {
    opacity: 0.4;
  }

  .cm-host {
    flex: 1;
    min-height: 0;
    width: 100%;
    overflow: hidden;
  }

  .cm-wrap.drag-over {
    outline: 2px dashed var(--j-color-4);
    outline-offset: -4px;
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
