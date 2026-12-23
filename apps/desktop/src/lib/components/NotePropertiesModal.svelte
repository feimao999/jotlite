<script lang="ts">
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';
  import { computeTextStats } from '../textStats';
  import type { FolderSummary, Note } from '../types';

  interface Props {
    note: Note;
    body: string;
    title: string;
    folders: FolderSummary[];
    revisionCount: number;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onClose: () => void;
    onMoveToFolder: (folderId: string | null) => Promise<void>;
    onOpenHistory: () => void;
  }

  let {
    note,
    body,
    title,
    folders,
    revisionCount,
    t,
    onClose,
    onMoveToFolder,
    onOpenHistory,
  }: Props = $props();

  let dialogEl: HTMLDialogElement | undefined = $state();
  let selectedFolderId = $state<string>('');
  let copiedKind = $state<'id' | 'link' | null>(null);
  let moving = $state(false);

  let stats = $derived(computeTextStats(body));

  $effect(() => {
    selectedFolderId = note.parent_id ?? '';
  });

  function formatDateTime(ms: number | null): string {
    if (!ms) return '—';
    const d = new Date(ms);
    const pad = (n: number) => String(n).padStart(2, '0');
    return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`;
  }

  async function copyText(text: string, kind: 'id' | 'link') {
    try {
      await navigator.clipboard.writeText(text);
      copiedKind = kind;
      setTimeout(() => {
        if (copiedKind === kind) copiedKind = null;
      }, 1800);
    } catch {
      // Clipboard unavailable
    }
  }

  async function handleFolderChange(nextVal: string) {
    selectedFolderId = nextVal;
    moving = true;
    try {
      await onMoveToFolder(nextVal || null);
    } finally {
      moving = false;
    }
  }

  onMount(() => {
    if (dialogEl && !dialogEl.open) {
      dialogEl.showModal();
    }
    // Light-dismiss fallback when closedby is unsupported
    if (dialogEl && !('closedBy' in HTMLDialogElement.prototype)) {
      const dlg = dialogEl;
      let pressedOutside = false;
      const outside = (e: PointerEvent) => {
        const r = dlg.getBoundingClientRect();
        return e.clientX < r.left || e.clientX > r.right || e.clientY < r.top || e.clientY > r.bottom;
      };
      const onDown = (e: PointerEvent) => {
        pressedOutside = outside(e);
      };
      const onUp = (e: PointerEvent) => {
        if (pressedOutside && outside(e)) dlg.close();
      };
      dlg.addEventListener('pointerdown', onDown);
      dlg.addEventListener('pointerup', onUp);
      return () => {
        dlg.removeEventListener('pointerdown', onDown);
        dlg.removeEventListener('pointerup', onUp);
      };
    }
  });
</script>

<dialog
  bind:this={dialogEl}
  class="props-dialog"
  aria-labelledby="props-dialog-title"
  closedby="any"
  onclose={() => {
    if (dialogEl) dialogEl.returnValue = '';
    onClose();
  }}
>
  <div class="props-header">
    <div class="props-title-row">
      <Icon name="info" size={16} />
      <h1 id="props-dialog-title">{t('properties.title')}</h1>
    </div>
    <button
      type="button"
      class="close-btn"
      aria-label={t('settings.close')}
      onclick={() => dialogEl?.close()}
    >
      <Icon name="close" size={15} />
    </button>
  </div>

  <div class="props-body">
    <!-- Word & character statistics grid -->
    <div class="stats-grid" aria-label={t('properties.stats')}>
      <div class="stat-tile">
        <span class="stat-val">{stats.words.toLocaleString()}</span>
        <span class="stat-lbl">{t('properties.words')}</span>
      </div>
      <div class="stat-tile">
        <span class="stat-val">{stats.charsNoSpaces.toLocaleString()}</span>
        <span class="stat-lbl">{t('properties.charsNoSpaces')}</span>
      </div>
      <div class="stat-tile">
        <span class="stat-val">{stats.lines.toLocaleString()}</span>
        <span class="stat-lbl">{t('properties.lines')}</span>
      </div>
      <div class="stat-tile">
        <span class="stat-val">
          {stats.readingMinutes > 0
            ? t('properties.readTimeVal', { min: stats.readingMinutes })
            : '—'}
        </span>
        <span class="stat-lbl">{t('properties.readTime')}</span>
      </div>
    </div>

    <div class="prop-table">
      <div class="prop-row">
        <span class="prop-key">{t('properties.notebook')}</span>
        <div class="prop-val">
          <select
            class="folder-select"
            value={selectedFolderId}
            disabled={moving}
            onchange={(e) => void handleFolderChange((e.currentTarget as HTMLSelectElement).value)}
          >
            {#each folders as f (f.id)}
              <option value={f.id}>{f.title}</option>
            {/each}
          </select>
        </div>
      </div>

      <div class="prop-row">
        <span class="prop-key">{t('properties.created')}</span>
        <span class="prop-val mono">{formatDateTime(note.user_created_time)}</span>
      </div>

      <div class="prop-row">
        <span class="prop-key">{t('properties.updated')}</span>
        <span class="prop-val mono">{formatDateTime(note.user_updated_time)}</span>
      </div>

      <div class="prop-row">
        <span class="prop-key">{t('properties.charsWithSpaces')}</span>
        <span class="prop-val mono">{stats.charsWithSpaces.toLocaleString()}</span>
      </div>

      {#if note.is_todo}
        <div class="prop-row">
          <span class="prop-key">{t('properties.todoStatus')}</span>
          <span class="prop-val">
            {note.todo_completed
              ? `${t('properties.completedAt')} ${formatDateTime(note.todo_completed)}`
              : t('properties.todoOpen')}
          </span>
        </div>
        {#if note.todo_due}
          <div class="prop-row">
            <span class="prop-key">{t('editor.todoDue')}</span>
            <span class="prop-val mono">{formatDateTime(note.todo_due)}</span>
          </div>
        {/if}
      {/if}

      <div class="prop-row">
        <span class="prop-key">{t('properties.history')}</span>
        <div class="prop-val">
          <button
            type="button"
            class="link-btn"
            onclick={() => {
              dialogEl?.close();
              onOpenHistory();
            }}
          >
            {t('properties.revisionCount', { count: revisionCount })} →
          </button>
        </div>
      </div>

      <div class="prop-row">
        <span class="prop-key">{t('properties.noteId')}</span>
        <div class="prop-val id-row">
          <code class="id-code">{note.id}</code>
          <button
            type="button"
            class="mini-btn"
            onclick={() => void copyText(note.id, 'id')}
          >
            <Icon name={copiedKind === 'id' ? 'check' : 'copy'} size={12} />
            <span>{copiedKind === 'id' ? t('properties.copied') : t('properties.copyId')}</span>
          </button>
        </div>
      </div>
    </div>
  </div>

  <div class="props-footer">
    <button
      type="button"
      class="btn-outline"
      onclick={() => void copyText(`[${title || t('list.untitled')}](:/${note.id})`, 'link')}
    >
      <Icon name={copiedKind === 'link' ? 'check' : 'link'} size={13} />
      <span>
        {copiedKind === 'link' ? t('properties.linkCopied') : t('properties.copyMarkdownLink')}
      </span>
    </button>
    <!-- svelte-ignore a11y_autofocus -->
    <button type="button" class="btn-primary" autofocus onclick={() => dialogEl?.close()}>
      {t('settings.close')}
    </button>
  </div>
</dialog>

<style>
  .props-dialog {
    padding: 0;
    border: 1px solid var(--j-divider);
    border-radius: 6px;
    background: var(--j-bg-1);
    color: var(--j-color-1);
    width: min(500px, calc(100vw - 28px));
    max-height: min(640px, calc(100vh - 36px));
    box-shadow: var(--shadow-modal);
    overflow: hidden;
  }

  .props-dialog[open] {
    display: flex;
    flex-direction: column;
  }

  .props-dialog:modal {
    overscroll-behavior: contain;
  }

  .props-dialog::backdrop {
    background: rgba(0, 0, 0, 0.45);
    overflow: hidden;
    overscroll-behavior: contain;
  }

  .props-header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 12px 16px;
    background: var(--j-bg-3);
    border-bottom: 1px solid var(--j-divider);
  }

  .props-title-row {
    display: flex;
    align-items: center;
    gap: 8px;
    color: var(--j-color-1);
  }

  .props-title-row h1 {
    margin: 0;
    font-size: 14.5px;
    font-weight: 600;
  }

  .close-btn {
    width: 26px;
    height: 26px;
    border-radius: 4px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-3);
  }

  .close-btn:hover {
    background: var(--j-hover-3);
    color: var(--j-color-1);
  }

  .props-body {
    padding: 14px 16px;
    overflow-y: auto;
    display: flex;
    flex-direction: column;
    gap: 14px;
  }

  .stats-grid {
    display: grid;
    grid-template-columns: repeat(4, minmax(0, 1fr));
    gap: 8px;
  }

  .stat-tile {
    background: var(--j-bg-3);
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    padding: 8px 6px;
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 2px;
  }

  .stat-val {
    font-size: 15px;
    font-weight: 700;
    color: var(--j-color-1);
    font-variant-numeric: tabular-nums;
  }

  .stat-lbl {
    font-size: 11px;
    color: var(--j-color-faded);
  }

  .prop-table {
    display: flex;
    flex-direction: column;
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    overflow: hidden;
  }

  .prop-row {
    display: grid;
    grid-template-columns: 118px minmax(0, 1fr);
    align-items: center;
    gap: 10px;
    padding: 8px 12px;
    border-bottom: 1px solid var(--j-divider);
    font-size: 12.5px;
  }

  .prop-row:last-child {
    border-bottom: none;
  }

  .prop-key {
    color: var(--j-color-faded);
    font-weight: 500;
  }

  .prop-val {
    color: var(--j-color-1);
    min-width: 0;
    word-break: break-all;
  }

  .prop-val.mono {
    font-family: var(--font-mono);
    font-size: 12px;
    font-variant-numeric: tabular-nums;
  }

  .folder-select {
    width: 100%;
    height: 28px;
    padding: 0 8px;
    font-size: 12.5px;
  }

  .link-btn {
    color: var(--j-url);
    font-size: 12.5px;
    padding: 0;
  }

  .link-btn:hover {
    text-decoration: underline;
  }

  .id-row {
    display: flex;
    align-items: center;
    gap: 8px;
  }

  .id-code {
    flex: 1;
    min-width: 0;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    font-family: var(--font-mono);
    font-size: 11.5px;
    background: var(--j-code-bg);
    padding: 2px 6px;
    border-radius: 3px;
  }

  .mini-btn {
    height: 24px;
    padding: 0 8px;
    border-radius: 3px;
    border: 1px solid var(--j-divider);
    background: var(--j-bg-3);
    color: var(--j-color-1);
    font-size: 11.5px;
    display: inline-flex;
    align-items: center;
    gap: 4px;
    flex-shrink: 0;
  }

  .mini-btn:hover {
    background: var(--j-hover-3);
  }

  .props-footer {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
    padding: 10px 16px;
    background: var(--j-bg-3);
    border-top: 1px solid var(--j-divider);
  }

  .btn-outline {
    height: 30px;
    padding: 0 12px;
    border-radius: 3px;
    border: 1px solid var(--j-divider);
    background: var(--j-bg-1);
    color: var(--j-color-1);
    font-size: 12.5px;
    display: inline-flex;
    align-items: center;
    gap: 6px;
  }

  .btn-outline:hover {
    background: var(--j-hover-3);
  }

  .btn-primary {
    height: 30px;
    padding: 0 16px;
    border-radius: 3px;
    background: var(--j-bg-5);
    color: var(--j-color-5);
    font-size: 12.5px;
    font-weight: 500;
  }

  .btn-primary:hover {
    background: var(--j-bg-5-hover);
  }
</style>
