<script lang="ts">
  import { onMount } from 'svelte';
  import { EditorState } from '@codemirror/state';
  import { EditorView, keymap, placeholder as cmPlaceholder } from '@codemirror/view';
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
  import type { EditorFormatAction } from './EditorToolbar.svelte';

  interface Props {
    noteId: string;
    value: string;
    dropHint: string;
    onChange: (nextValue: string) => void;
    onSaveShortcut: () => void;
    onAttachFiles: (files: FileList | File[]) => Promise<string[]>;
  }

  let { noteId, value, dropHint, onChange, onSaveShortcut, onAttachFiles }: Props = $props();

  let hostEl: HTMLDivElement | undefined = $state();
  let view: EditorView | undefined;
  let lastNoteId = '';
  let applyingExternal = false;
  let dragOver = $state(false);

  export function focus() {
    view?.focus();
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
    const selected = view.state.sliceDoc(from, to) || fallback;
    const inserted = `${prefix}${selected}${suffix}`;
    view.dispatch({
      changes: { from, to, insert: inserted },
      selection: { anchor: from + prefix.length, head: from + prefix.length + selected.length },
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

  function cycleHeading() {
    if (!view) return;
    const { from } = view.state.selection.main;
    const line = view.state.doc.lineAt(from);
    const match = line.text.match(/^(#{1,6})\s+/);
    if (!match) {
      view.dispatch({ changes: { from: line.from, to: line.from, insert: '## ' } });
    } else if (match[1].length >= 4) {
      view.dispatch({ changes: { from: line.from, to: line.from + match[0].length, insert: '' } });
    } else {
      view.dispatch({
        changes: {
          from: line.from,
          to: line.from + match[0].length,
          insert: `${match[1]}# `,
        },
      });
    }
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
      case 'strike':
        wrapSelection('~~', '~~', 'text');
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
      case 'hr':
        insertAtCursor('\n---\n');
        return;
      case 'quote':
        prefixSelectedLines('> ');
        return;
      case 'table':
        insertAtCursor('\n| Column 1 | Column 2 |\n| --- | --- |\n|  |  |\n');
        return;
      case 'dateTime': {
        const d = new Date();
        const pad = (n: number) => String(n).padStart(2, '0');
        const formatted = `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ${pad(d.getHours())}:${pad(d.getMinutes())}`;
        insertAtCursor(formatted);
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
      fontSize: '14px',
    },
    '.cm-scroller': {
      fontFamily: 'var(--font-mono)',
      lineHeight: '1.65',
      padding: '14px 18px 40px',
      overflow: 'auto',
    },
    '.cm-content': {
      caretColor: 'var(--j-color-4)',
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
      backgroundColor: 'transparent',
    },
  });

  const mdHighlight = HighlightStyle.define([
    { tag: tags.heading1, fontSize: '1.4em', fontWeight: '700', color: 'var(--j-color-1)' },
    { tag: tags.heading2, fontSize: '1.22em', fontWeight: '700', color: 'var(--j-color-1)' },
    { tag: tags.heading3, fontSize: '1.1em', fontWeight: '600', color: 'var(--j-color-1)' },
    { tag: tags.strong, fontWeight: '700' },
    { tag: tags.emphasis, fontStyle: 'italic' },
    { tag: tags.monospace, fontFamily: 'var(--font-mono)', color: 'var(--j-url)' },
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
        EditorView.lineWrapping,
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
    }
  });
</script>

<div class={['cm-wrap', { 'drag-over': dragOver }]}>
  <div class="cm-host" bind:this={hostEl}></div>
  {#if dragOver}
    <div class="drop-overlay">{dropHint}</div>
  {/if}
</div>

<style>
  .cm-wrap {
    position: relative;
    width: 100%;
    height: 100%;
    overflow: hidden;
    background: var(--j-bg-1);
  }

  .cm-host {
    width: 100%;
    height: 100%;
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
