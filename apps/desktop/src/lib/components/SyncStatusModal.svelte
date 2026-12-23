<script lang="ts">
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';
  import * as api from '../api';
  import { formatBytes } from '../dateFormat';
  import type { SyncDiagnostics } from '../types';

  interface Props {
    t: (key: string, vars?: Record<string, string | number>) => string;
    onClose: () => void;
    onSyncNow: () => void;
  }

  let { t, onClose, onSyncNow }: Props = $props();

  let dialogEl: HTMLDialogElement | undefined = $state();
  let diag = $state<SyncDiagnostics | null>(null);
  let error = $state('');
  let copied = $state(false);

  async function refresh() {
    error = '';
    try {
      diag = await api.getSyncDiagnostics();
    } catch (err) {
      error = String(err);
    }
  }

  onMount(() => {
    if (dialogEl && !dialogEl.open) {
      dialogEl.showModal();
    }
    void refresh();
  });

  async function handleCopyReport() {
    if (!diag) return;
    const lines = [
      `JotLite Sync Diagnostics`,
      `Sync target: ${diag.sync_target}`,
      `Notebooks: ${diag.folders}`,
      `Notes: ${diag.notes} (Todos: ${diag.todos})`,
      `Tags: ${diag.tags}`,
      `Resources: ${diag.resources} (${formatBytes(diag.total_resource_bytes)})`,
      `Revisions: ${diag.revisions}`,
      `Trash: ${diag.trashed_notes}`,
      `Conflicts: ${diag.conflicts}`,
      `Pending upload (dirty): ${diag.dirty_items}`,
      `Sync cursor: ${diag.sync_cursor}`,
      `E2EE: ${diag.e2ee_enabled ? (diag.e2ee_unlocked ? 'Enabled (Unlocked)' : 'Enabled (Locked)') : 'Disabled'}`,
      `Database size: ${formatBytes(diag.db_size_bytes)}`,
      `Data dir: ${diag.data_dir}`,
    ];
    try {
      await navigator.clipboard.writeText(lines.join('\n'));
      copied = true;
      setTimeout(() => (copied = false), 1800);
    } catch {
      // ignore
    }
  }
</script>

<dialog
  bind:this={dialogEl}
  class="diag-dialog"
  aria-labelledby="sync-status-title"
  onclose={() => {
    if (dialogEl) dialogEl.returnValue = '';
    onClose();
  }}
  onclick={(e) => {
    if (e.target === dialogEl) dialogEl?.close();
  }}
>
  <div class="shell">
    <header class="head">
      <h2 id="sync-status-title">{t('syncStatus.title')}</h2>
      <button type="button" class="icon-close" onclick={() => dialogEl?.close()} aria-label={t('settings.close')}>
        <Icon name="close" size={16} />
      </button>
    </header>

    <div class="body">
      {#if error}
        <div class="err">{error}</div>
      {:else if !diag}
        <div class="loading">{t('attachments.loading')}</div>
      {:else}
        <div class="stat-grid">
          <div class="tile"><span class="val">{diag.folders}</span><span class="lbl">{t('syncStatus.folders')}</span></div>
          <div class="tile"><span class="val">{diag.notes}</span><span class="lbl">{t('syncStatus.notes')}</span></div>
          <div class="tile"><span class="val">{diag.todos}</span><span class="lbl">{t('syncStatus.todos')}</span></div>
          <div class="tile"><span class="val">{diag.tags}</span><span class="lbl">{t('syncStatus.tags')}</span></div>
          <div class="tile"><span class="val">{diag.resources}</span><span class="lbl">{t('syncStatus.resources')}</span></div>
          <div class="tile"><span class="val">{diag.revisions}</span><span class="lbl">{t('syncStatus.revisions')}</span></div>
          <div class="tile"><span class="val">{diag.trashed_notes}</span><span class="lbl">{t('syncStatus.trash')}</span></div>
          <div class="tile"><span class="val">{diag.dirty_items}</span><span class="lbl">{t('syncStatus.dirty')}</span></div>
        </div>

        <dl class="meta-list">
          <div>
            <dt>{t('syncStatus.target')}</dt>
            <dd>{diag.sync_target === 'webdav' ? 'WebDAV' : diag.sync_target === 'jot_server' ? 'JotLite Server' : t('settings.syncTarget.none')}</dd>
          </div>
          <div>
            <dt>{t('syncStatus.e2ee')}</dt>
            <dd>{diag.e2ee_enabled ? (diag.e2ee_unlocked ? t('syncStatus.e2eeUnlocked') : t('syncStatus.e2eeLocked')) : t('syncStatus.e2eeOff')}</dd>
          </div>
          <div>
            <dt>{t('syncStatus.resourceSize')}</dt>
            <dd>{formatBytes(diag.total_resource_bytes)}</dd>
          </div>
          <div>
            <dt>{t('syncStatus.dbSize')}</dt>
            <dd>{formatBytes(diag.db_size_bytes)}</dd>
          </div>
          <div>
            <dt>{t('syncStatus.cursor')}</dt>
            <dd>{diag.sync_cursor}</dd>
          </div>
          <div>
            <dt>{t('syncStatus.conflicts')}</dt>
            <dd>{diag.conflicts}</dd>
          </div>
          <div class="full">
            <dt>{t('syncStatus.dataDir')}</dt>
            <dd class="mono">{diag.data_dir}</dd>
          </div>
        </dl>
      {/if}
    </div>

    <footer class="foot">
      <div class="left-btns">
        <button type="button" class="btn-outline" onclick={() => void api.openAppDataDir()}>
          <Icon name="folder" size={13} />
          <span>{t('settings.openDataDir')}</span>
        </button>
        <button type="button" class="btn-outline" onclick={() => void handleCopyReport()}>
          <Icon name="copy" size={13} />
          <span>{copied ? t('properties.copied') : t('syncStatus.copyReport')}</span>
        </button>
      </div>
      <div class="right-btns">
        <button
          type="button"
          class="btn-primary"
          onclick={() => {
            onSyncNow();
            setTimeout(() => void refresh(), 800);
          }}
        >
          <Icon name="sync" size={13} />
          <span>{t('sidebar.sync')}</span>
        </button>
        <button type="button" class="btn-outline" onclick={() => dialogEl?.close()}>
          {t('settings.close')}
        </button>
      </div>
    </footer>
  </div>
</dialog>

<style>
  dialog.diag-dialog {
    margin: auto;
    padding: 0;
    border: 1px solid var(--j-divider);
    border-radius: 6px;
    background: var(--j-bg-1);
    color: var(--j-color-1);
    width: min(580px, 92vw);
    box-shadow: var(--shadow-modal);
    overscroll-behavior: contain;
  }

  dialog.diag-dialog::backdrop {
    background: rgba(0, 0, 0, 0.48);
  }

  .head {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 14px 18px;
    border-bottom: 1px solid var(--j-divider);
  }

  .head h2 {
    margin: 0;
    font-size: 15.5px;
    font-weight: 600;
  }

  .icon-close {
    width: 28px;
    height: 28px;
    border-radius: 4px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
  }

  .icon-close:hover {
    background: var(--j-hover-3-dim);
  }

  .body {
    padding: 16px 18px;
    display: flex;
    flex-direction: column;
    gap: 14px;
  }

  .stat-grid {
    display: grid;
    grid-template-columns: repeat(4, 1fr);
    gap: 8px;
  }

  .tile {
    background: var(--j-bg-3);
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    padding: 10px 8px;
    text-align: center;
    display: flex;
    flex-direction: column;
    gap: 2px;
  }

  .val {
    font-size: 18px;
    font-weight: 700;
    font-variant-numeric: tabular-nums;
    color: var(--j-color-4);
  }

  .lbl {
    font-size: 11.5px;
    color: var(--j-color-faded);
  }

  .meta-list {
    margin: 0;
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 8px 16px;
    font-size: 12.5px;
  }

  .meta-list > div {
    display: flex;
    flex-direction: column;
    gap: 2px;
  }

  .meta-list > div.full {
    grid-column: 1 / -1;
  }

  dt {
    font-size: 11px;
    color: var(--j-color-faded);
  }

  dd {
    margin: 0;
    font-weight: 500;
    word-break: break-all;
  }

  dd.mono {
    font-family: var(--font-mono);
    font-size: 11.5px;
    background: var(--j-bg-3);
    padding: 6px 8px;
    border-radius: 4px;
    border: 1px solid var(--j-divider);
  }

  .foot {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 8px;
    padding: 12px 18px;
    border-top: 1px solid var(--j-divider);
    background: var(--j-bg-3);
    flex-wrap: wrap;
  }

  .left-btns,
  .right-btns {
    display: flex;
    gap: 8px;
  }

  .btn-outline,
  .btn-primary {
    height: 30px;
    padding: 0 12px;
    border-radius: 4px;
    font-size: 12.5px;
    display: inline-flex;
    align-items: center;
    gap: 6px;
  }

  .btn-outline {
    border: 1px solid var(--j-border-4);
    background: var(--j-bg-4);
    color: var(--j-color-1);
  }

  .btn-primary {
    background: var(--j-bg-5);
    color: var(--j-color-5);
  }

  .err {
    color: var(--j-danger);
    font-size: 12.5px;
  }
</style>
