<script lang="ts">
  import { onMount } from 'svelte';
  import { EditorState } from '@codemirror/state';
  import { EditorView, keymap, placeholder as cmPlaceholder } from '@codemirror/view';
  import { defaultKeymap, history, historyKeymap, indentWithTab } from '@codemirror/commands';
  import { markdown } from '@codemirror/lang-markdown';
  import { languages } from '@codemirror/language-data';
  import { HighlightStyle, syntaxHighlighting } from '@codemirror/language';
  import { tags } from '@lezer/highlight';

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

  export function insertAtCursor(snippet: string) {
    if (!view || !snippet) return;
    const { from, to } = view.state.selection.main;
    view.dispatch({
      changes: { from, to, insert: snippet },
      selection: { anchor: from + snippet.length },
    });
    view.focus();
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
      backgroundColor: 'var(--bg-editor)',
      color: 'var(--text-primary)',
      fontSize: '14.5px',
    },
    '.cm-scroller': {
      fontFamily: 'var(--font-mono)',
      lineHeight: '1.7',
      padding: '16px 20px',
      overflow: 'auto',
    },
    '.cm-content': {
      caretColor: 'var(--accent)',
    },
    '.cm-cursor': {
      borderLeftColor: 'var(--accent)',
    },
    '&.cm-focused': {
      outline: 'none',
    },
    '.cm-activeLine': {
      backgroundColor: 'transparent',
    },
  });

  const mdHighlight = HighlightStyle.define([
    { tag: tags.heading1, fontSize: '1.4em', fontWeight: '700', color: 'var(--text-primary)' },
    { tag: tags.heading2, fontSize: '1.22em', fontWeight: '700', color: 'var(--text-primary)' },
    { tag: tags.heading3, fontSize: '1.1em', fontWeight: '600', color: 'var(--text-primary)' },
    { tag: tags.strong, fontWeight: '700' },
    { tag: tags.emphasis, fontStyle: 'italic' },
    { tag: tags.monospace, fontFamily: 'var(--font-mono)', color: 'var(--accent)' },
    { tag: tags.link, color: 'var(--accent)', textDecoration: 'underline' },
    { tag: tags.quote, color: 'var(--text-secondary)', fontStyle: 'italic' },
    { tag: tags.meta, color: 'var(--text-muted)' },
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
  }

  .cm-host {
    width: 100%;
    height: 100%;
    overflow: hidden;
  }

  .cm-wrap.drag-over {
    outline: 2px dashed var(--accent);
    outline-offset: -4px;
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
