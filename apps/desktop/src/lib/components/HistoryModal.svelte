<script lang="ts">
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';
  import * as api from '../api';
  import MarkdownPreview from './MarkdownPreview.svelte';
  import type { RenderedMarkdown, Revision, RevisionSummary } from '../types';

  interface Props {
    noteId: string;
    noteTitle: string;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onClose: () => void;
    onRestored: () => void;
  }

  let { noteId, noteTitle, t, onClose, onRestored }: Props = $props();

  let revisions = $state<RevisionSummary[]>([]);
  let selectedId = $state<string | null>(null);
  let selectedRevision = $state<Revision | null>(null);
  let rendered = $state<RenderedMarkdown>({ html: '', has_math: false, has_mermaid: false });
  let showRaw = $state(false);
  let busy = $state(false);
  let errorMsg = $state('');

  function formatDateTime(ms: number): string {
    const d = new Date(ms);
    const yyyy = d.getFullYear();
    const mm = String(d.getMonth() + 1).padStart(2, '0');
    const dd = String(d.getDate()).padStart(2, '0');
    const hh = String(d.getHours()).padStart(2, '0');
    const min = String(d.getMinutes()).padStart(2, '0');
    const ss = String(d.getSeconds()).padStart(2, '0');
    return `${yyyy}-${mm}-${dd} ${hh}:${min}:${ss}`;
  }

  async function loadList() {
    revisions = await api.listRevisions(noteId);
    if (revisions.length > 0 && !selectedId) {
      await selectRevision(revisions[0].id);
    }
  }

  async function selectRevision(id: string) {
    selectedId = id;
    selectedRevision = await api.getRevision(id);
    if (selectedRevision) {
      rendered = await api.renderMarkdown(selectedRevision.body);
    }
  }

  async function handleSaveSnapshot() {
    busy = true;
    errorMsg = '';
    try {
      const created = await api.createRevisionSnapshot(noteId);
      await loadList();
      await selectRevision(created.id);
    } catch (err) {
      errorMsg = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleRestore() {
    if (!selectedRevision) return;
    if (!window.confirm(t('history.confirmRestore'))) return;
    busy = true;
    errorMsg = '';
    try {
      await api.restoreRevision(selectedRevision.id);
      onRestored();
      onClose();
    } catch (err) {
      errorMsg = String(err);
    } finally {
      busy = false;
    }
  }

  onMount(() => {
    void loadList();
  });
</script>

<div class="modal-backdrop" role="dialog" aria-modal="true">
  <div class="history-card">
    <header class="history-header">
      <div class="title-wrap">
        <h2><Icon name="history" size={16} /> <span>{t('history.title')}</span></h2>
        <span class="subtitle">{noteTitle || t('list.untitled')}</span>
      </div>
      <div class="header-actions">
        <button class="btn-outline" disabled={busy} onclick={handleSaveSnapshot}>
          + {t('history.saveSnapshot')}
        </button>
        <button class="close-btn" onclick={onClose} aria-label="close">×</button>
      </div>
    </header>

    {#if errorMsg}
      <div class="error-bar">{errorMsg}</div>
    {/if}

    <div class="history-body">
      <aside class="rev-list">
        {#if revisions.length === 0}
          <div class="empty">{t('history.empty')}</div>
        {:else}
          {#each revisions as rev (rev.id)}
            <button
              class={['rev-row', { active: selectedId === rev.id }]}
              onclick={() => void selectRevision(rev.id)}
            >
              <div class="rev-time">{formatDateTime(rev.created_time)}</div>
              <div class="rev-meta">
                <span class="rev-title">{rev.title || t('list.untitled')}</span>
                <span class="rev-len">{t('history.chars', { count: rev.body_len })}</span>
              </div>
            </button>
          {/each}
        {/if}
      </aside>

      <section class="rev-preview">
        {#if selectedRevision}
          <div class="preview-toolbar">
            <span class="preview-title">{selectedRevision.title || t('list.untitled')}</span>
            <div class="preview-actions">
              <button class="btn-outline" onclick={() => (showRaw = !showRaw)}>
                {showRaw ? t('history.renderedView') : t('history.rawView')}
              </button>
              <button class="btn-primary" disabled={busy} onclick={handleRestore}>
                {t('history.restore')}
              </button>
            </div>
          </div>

          <div class="preview-content">
            {#if showRaw}
              <pre class="raw-body">{selectedRevision.body}</pre>
            {:else}
              <MarkdownPreview {rendered} onOpenInternalLink={() => {}} />
            {/if}
          </div>
        {:else}
          <div class="empty-preview">{t('history.selectHint')}</div>
        {/if}
      </section>
    </div>
  </div>
</div>

<style>
  .modal-backdrop {
    position: fixed;
    inset: 0;
    background: rgba(0, 0, 0, 0.48);
    display: flex;
    align-items: center;
    justify-content: center;
    z-index: 110;
  }

  .history-card {
    width: 860px;
    max-width: 94vw;
    height: 78vh;
    background: var(--bg-app);
    border: 1px solid var(--border);
    border-radius: 5px;
    box-shadow: var(--shadow-modal);
    display: flex;
    flex-direction: column;
    overflow: hidden;
  }

  .history-header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 12px 16px;
    border-bottom: 1px solid var(--border);
    gap: 12px;
  }

  .title-wrap {
    display: flex;
    align-items: baseline;
    gap: 10px;
    min-width: 0;
  }

  .history-header h2 {
    margin: 0;
    font-size: 15px;
    white-space: nowrap;
    display: inline-flex;
    align-items: center;
    gap: 7px;
  }

  .subtitle {
    font-size: 13px;
    color: var(--text-muted);
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .header-actions {
    display: flex;
    align-items: center;
    gap: 8px;
    flex-shrink: 0;
  }

  .close-btn {
    font-size: 20px;
    color: var(--text-muted);
    width: 28px;
    height: 28px;
    border-radius: 6px;
  }

  .close-btn:hover {
    background: var(--bg-hover);
    color: var(--text-primary);
  }

  .error-bar {
    padding: 8px 16px;
    background: rgba(220, 38, 38, 0.12);
    color: var(--danger);
    font-size: 12.5px;
  }

  .history-body {
    flex: 1;
    min-height: 0;
    display: flex;
  }

  .rev-list {
    width: 250px;
    border-right: 1px solid var(--border);
    background: var(--bg-list);
    overflow-y: auto;
  }

  @media (max-width: 720px) {
    .history-card {
      width: 100vw;
      max-width: 100vw;
      height: 92vh;
      border-radius: 10px 10px 0 0;
    }

    .history-body {
      flex-direction: column;
    }

    .rev-list {
      width: 100%;
      max-height: 32%;
      border-right: none;
      border-bottom: 1px solid var(--border);
    }
  }

  .rev-row {
    width: 100%;
    padding: 10px 12px;
    border-bottom: 1px solid var(--border);
    text-align: left;
    display: flex;
    flex-direction: column;
    gap: 4px;
  }

  .rev-row:hover {
    background: var(--bg-hover);
  }

  .rev-row.active {
    background: var(--bg-active);
  }

  .rev-time {
    font-size: 12px;
    font-weight: 600;
  }

  .rev-meta {
    display: flex;
    justify-content: space-between;
    gap: 6px;
    font-size: 11.5px;
    color: var(--text-muted);
  }

  .rev-title {
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    flex: 1;
  }

  .rev-preview {
    flex: 1;
    min-width: 0;
    display: flex;
    flex-direction: column;
  }

  .preview-toolbar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
    padding: 10px 16px;
    border-bottom: 1px solid var(--border);
  }

  .preview-title {
    font-weight: 600;
    font-size: 14px;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .preview-actions {
    display: flex;
    gap: 8px;
    flex-shrink: 0;
  }

  .preview-content {
    flex: 1;
    min-height: 0;
    overflow: hidden;
  }

  .raw-body {
    margin: 0;
    padding: 16px 20px;
    height: 100%;
    overflow: auto;
    font-family: var(--font-mono);
    font-size: 13px;
    line-height: 1.65;
    white-space: pre-wrap;
    word-break: break-word;
  }

  .empty,
  .empty-preview {
    padding: 36px 16px;
    text-align: center;
    color: var(--text-muted);
    font-size: 13px;
  }

  .btn-primary {
    padding: 5px 12px;
    border-radius: 3px;
    background: var(--j-bg-5);
    color: var(--j-color-5);
    font-size: 12.5px;
    font-weight: 500;
  }

  .btn-primary:hover:not(:disabled) {
    background: var(--j-bg-5-hover);
  }

  .btn-outline {
    padding: 5px 10px;
    border-radius: 3px;
    border: 1px solid var(--j-border-4);
    background: var(--j-bg-4);
    color: var(--j-color-4);
    font-size: 12.5px;
  }

  .btn-outline:hover {
    background: var(--j-hover-3-dim);
  }
</style>
