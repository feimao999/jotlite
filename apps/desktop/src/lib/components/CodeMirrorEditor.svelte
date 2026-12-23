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
    onChange: (nextValue: string) => void;
    onSaveShortcut: () => void;
  }

  let { noteId, value, onChange, onSaveShortcut }: Props = $props();

  let hostEl: HTMLDivElement | undefined = $state();
  let view: EditorView | undefined;
  let lastNoteId = '';
  let applyingExternal = false;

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

<div class="cm-host" bind:this={hostEl}></div>

<style>
  .cm-host {
    width: 100%;
    height: 100%;
    overflow: hidden;
  }
</style>
