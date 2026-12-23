<script lang="ts">
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';
  import * as api from '../api';
  import { formatBytes } from '../dateFormat';
  import type { ResourceUsage } from '../types';

  interface Props {
    t: (key: string, vars?: Record<string, string | number>) => string;
    onClose: () => void;
    onNavigateNote: (noteId: string) => void;
  }

  let { t, onClose, onNavigateNote }: Props = $props();

  type SortCol = 'filename' | 'mime' | 'size' | 'refs';

  let dialogEl: HTMLDialogElement | undefined = $state();
  let items = $state<ResourceUsage[]>([]);
  let loading = $state(true);
  let busy = $state(false);
  let query = $state('');
  let onlyUnused = $state(false);
  let sortCol = $state<SortCol>('size');
  let sortDir = $state<'ascending' | 'descending'>('descending');
  let statusAnnouncement = $state('');
  let feedback = $state('');

  const collator = new Intl.Collator(undefined, { numeric: true, sensitivity: 'base' });

  async function load() {
    loading = true;
    try {
      items = await api.listResourcesWithUsage();
    } catch (err) {
      feedback = String(err);
    } finally {
      loading = false;
    }
  }

  onMount(() => {
    if (dialogEl && !dialogEl.open) {
      dialogEl.showModal();
    }
    void load();
  });

  function toggleSort(col: SortCol) {
    if (sortCol === col) {
      sortDir = sortDir === 'ascending' ? 'descending' : 'ascending';
    } else {
      sortCol = col;
      sortDir = col === 'size' || col === 'refs' ? 'descending' : 'ascending';
    }
    statusAnnouncement = `${col} ${sortDir}`;
  }

  let filtered = $derived.by(() => {
    const q = query.trim().toLowerCase();
    const list = items.filter((item) => {
      if (onlyUnused && item.referenced_by.length > 0) return false;
      if (!q) return true;
      return (
        item.resource.filename.toLowerCase().includes(q) ||
        item.resource.mime.toLowerCase().includes(q) ||
        item.resource.id.toLowerCase().includes(q) ||
        item.referenced_by.some((n) => n.title.toLowerCase().includes(q))
      );
    });
    const factor = sortDir === 'ascending' ? 1 : -1;
    return list.slice().sort((a, b) => {
      switch (sortCol) {
        case 'filename':
          return factor * collator.compare(a.resource.filename, b.resource.filename);
        case 'mime':
          return factor * collator.compare(a.resource.mime, b.resource.mime);
        case 'size':
          return factor * (a.resource.size - b.resource.size);
        case 'refs':
          return factor * (a.referenced_by.length - b.referenced_by.length);
      }
    });
  });

  let totalBytes = $derived(items.reduce((acc, it) => acc + (it.resource.size || 0), 0));
  let unusedCount = $derived(items.filter((it) => it.referenced_by.length === 0).length);

  async function handleDelete(item: ResourceUsage) {
    const msg =
      item.referenced_by.length > 0
        ? t('attachments.confirmDeleteUsed', {
            name: item.resource.filename,
            count: item.referenced_by.length,
          })
        : t('attachments.confirmDelete', { name: item.resource.filename });
    if (!window.confirm(msg)) return;
    busy = true;
    try {
      await api.deleteResource(item.resource.id);
      items = items.filter((x) => x.resource.id !== item.resource.id);
      feedback = t('attachments.deletedOne', { name: item.resource.filename });
    } catch (err) {
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleCleanUnused() {
    const unused = items.filter((it) => it.referenced_by.length === 0);
    if (unused.length === 0) return;
    if (!window.confirm(t('attachments.confirmCleanUnused', { count: unused.length }))) return;
    busy = true;
    try {
      for (const u of unused) {
        await api.deleteResource(u.resource.id);
      }
      await load();
      feedback = t('attachments.cleanedUnused', { count: unused.length });
    } catch (err) {
      feedback = String(err);
    } finally {
      busy = false;
    }
  }
</script>

<dialog
  bind:this={dialogEl}
  class="tools-dialog"
  aria-labelledby="attachments-title"
  onclose={() => {
    if (dialogEl) dialogEl.returnValue = '';
    onClose();
  }}
  onclick={(e) => {
    if (e.target === dialogEl) dialogEl?.close();
  }}
>
  <div class="modal-shell">
    <header class="modal-head">
      <div>
        <h2 id="attachments-title">{t('attachments.title')}</h2>
        <p class="subtitle">
          {t('attachments.summary', {
            count: items.length,
            size: formatBytes(totalBytes),
            unused: unusedCount,
          })}
        </p>
      </div>
      <button type="button" class="icon-close" onclick={() => dialogEl?.close()} aria-label={t('settings.close')}>
        <Icon name="close" size={16} />
      </button>
    </header>

    <div class="toolbar-row">
      <div class="search-wrap">
        <Icon name="search" size={13} />
        <input
          type="search"
          bind:value={query}
          placeholder={t('attachments.searchPlaceholder')}
          aria-label={t('attachments.searchPlaceholder')}
        />
      </div>
      <label class="chk">
        <input type="checkbox" bind:checked={onlyUnused} />
        <span>{t('attachments.onlyUnused')} ({unusedCount})</span>
      </label>
      {#if unusedCount > 0}
        <button type="button" class="btn-outline danger" disabled={busy} onclick={handleCleanUnused}>
          <Icon name="trash" size={13} />
          <span>{t('attachments.cleanUnused')}</span>
        </button>
      {/if}
    </div>

    <span class="sr-only" role="status">{statusAnnouncement}</span>

    <!-- svelte-ignore a11y_no_noninteractive_tabindex -->
    <div
      class="table-region"
      role="region"
      aria-labelledby="attachments-caption"
      tabindex="0"
    >
      {#if loading}
        <div class="empty">{t('attachments.loading')}</div>
      {:else if filtered.length === 0}
        <div class="empty">{t('attachments.empty')}</div>
      {:else}
        <table class="att-table">
          <caption id="attachments-caption" class="sr-only">{t('attachments.title')}</caption>
          <thead>
            <tr>
              <th scope="col" aria-sort={sortCol === 'filename' ? sortDir : undefined}>
                <button
                  type="button"
                  {...({ 'aria-description': 'Sortable' } as Record<string, string>)}
                  onclick={() => toggleSort('filename')}
                >
                  <span>{t('attachments.colName')}</span>
                  <span class="sort-ind" aria-hidden="true"></span>
                </button>
              </th>
              <th scope="col" aria-sort={sortCol === 'mime' ? sortDir : undefined}>
                <button
                  type="button"
                  {...({ 'aria-description': 'Sortable' } as Record<string, string>)}
                  onclick={() => toggleSort('mime')}
                >
                  <span>{t('attachments.colType')}</span>
                  <span class="sort-ind" aria-hidden="true"></span>
                </button>
              </th>
              <th scope="col" aria-sort={sortCol === 'size' ? sortDir : undefined}>
                <button
                  type="button"
                  {...({ 'aria-description': 'Sortable' } as Record<string, string>)}
                  onclick={() => toggleSort('size')}
                >
                  <span>{t('attachments.colSize')}</span>
                  <span class="sort-ind" aria-hidden="true"></span>
                </button>
              </th>
              <th scope="col" aria-sort={sortCol === 'refs' ? sortDir : undefined}>
                <button
                  type="button"
                  {...({ 'aria-description': 'Sortable' } as Record<string, string>)}
                  onclick={() => toggleSort('refs')}
                >
                  <span>{t('attachments.colRefs')}</span>
                  <span class="sort-ind" aria-hidden="true"></span>
                </button>
              </th>
              <th scope="col" class="actions-col">{t('attachments.colActions')}</th>
            </tr>
          </thead>
          <tbody>
            {#each filtered as item (item.resource.id)}
              <tr>
                <td class="name-cell">
                  <div class="fname" title={item.resource.filename}>{item.resource.filename}</div>
                  <div class="fid">{item.resource.id}</div>
                </td>
                <td class="mime-cell">{item.resource.mime}</td>
                <td class="size-cell">{formatBytes(item.resource.size)}</td>
                <td class="refs-cell">
                  {#if item.referenced_by.length === 0}
                    <span class="unused-badge">{t('attachments.unusedBadge')}</span>
                  {:else}
                    <div class="ref-pills">
                      {#each item.referenced_by as refNote (refNote.id)}
                        <button
                          type="button"
                          class="ref-pill"
                          onclick={() => {
                            dialogEl?.close();
                            onNavigateNote(refNote.id);
                          }}
                        >
                          {refNote.title || t('list.untitled')}
                        </button>
                      {/each}
                    </div>
                  {/if}
                </td>
                <td class="actions-col">
                  <button
                    type="button"
                    class="del-btn"
                    disabled={busy}
                    title={t('attachments.delete')}
                    onclick={() => void handleDelete(item)}
                  >
                    <Icon name="trash" size={14} />
                  </button>
                </td>
              </tr>
            {/each}
          </tbody>
        </table>
      {/if}
    </div>

    {#if feedback}
      <div class="feedback" role="status">{feedback}</div>
    {/if}

    <footer class="modal-foot">
      <button type="button" class="btn-outline" onclick={() => dialogEl?.close()}>
        {t('settings.close')}
      </button>
    </footer>
  </div>
</dialog>

<style>
  dialog.tools-dialog {
    margin: auto;
    padding: 0;
    border: 1px solid var(--j-divider);
    border-radius: 6px;
    background: var(--j-bg-1);
    color: var(--j-color-1);
    width: min(860px, 94vw);
    max-height: 84vh;
    box-shadow: var(--shadow-modal);
    overscroll-behavior: contain;
  }

  dialog.tools-dialog::backdrop {
    background: rgba(0, 0, 0, 0.48);
  }

  .modal-shell {
    display: flex;
    flex-direction: column;
    max-height: 84vh;
  }

  .modal-head {
    display: flex;
    align-items: flex-start;
    justify-content: space-between;
    padding: 16px 20px 12px;
    border-bottom: 1px solid var(--j-divider);
  }

  .modal-head h2 {
    margin: 0;
    font-size: 16px;
    font-weight: 600;
  }

  .subtitle {
    margin: 4px 0 0;
    font-size: 12px;
    color: var(--j-color-faded);
  }

  .icon-close {
    width: 28px;
    height: 28px;
    border-radius: 4px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-3);
  }

  .icon-close:hover {
    background: var(--j-hover-3-dim);
  }

  .toolbar-row {
    display: flex;
    align-items: center;
    gap: 10px;
    padding: 10px 20px;
    background: var(--j-bg-3);
    border-bottom: 1px solid var(--j-divider);
    flex-wrap: wrap;
  }

  .search-wrap {
    flex: 1;
    min-width: 180px;
    display: flex;
    align-items: center;
    gap: 6px;
    background: var(--j-bg-1);
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    padding: 0 8px;
    height: 30px;
    color: var(--j-color-faded);
  }

  .search-wrap input {
    flex: 1;
    border: none;
    background: transparent;
    height: 100%;
    padding: 0;
    font-size: 12.5px;
  }

  .chk {
    display: inline-flex;
    align-items: center;
    gap: 6px;
    font-size: 12.5px;
    cursor: pointer;
    user-select: none;
  }

  .table-region {
    flex: 1;
    overflow: auto;
    min-height: 220px;
  }

  .empty {
    padding: 40px 20px;
    text-align: center;
    color: var(--j-color-faded);
    font-size: 13px;
  }

  .att-table {
    width: 100%;
    min-inline-size: 620px;
    border-collapse: collapse;
    font-size: 12.5px;
  }

  .att-table thead th {
    position: sticky;
    top: 0;
    background: var(--j-bg-3);
    border-bottom: 1px solid var(--j-divider);
    text-align: left;
    font-weight: 600;
    color: var(--j-color-3);
    padding: 8px 12px;
    z-index: 1;
  }

  .att-table thead th:has(> button) {
    padding: 0;
  }

  .att-table thead th > button {
    width: 100%;
    min-height: 32px;
    padding: 6px 12px;
    display: inline-flex;
    align-items: center;
    gap: 6px;
    font-weight: 600;
    color: inherit;
    text-align: left;
  }

  .att-table thead th > button:hover {
    background: var(--j-hover-3-dim);
  }

  .sort-ind::after {
    content: '';
    font-size: 10px;
    opacity: 0.7;
  }

  th[aria-sort='ascending'] .sort-ind::after {
    content: '▲';
  }

  th[aria-sort='descending'] .sort-ind::after {
    content: '▼';
  }

  .att-table tbody td {
    padding: 8px 12px;
    border-bottom: 1px solid var(--j-divider);
    vertical-align: middle;
  }

  .att-table tbody tr:hover {
    background: var(--j-hover-3-dim);
  }

  .fname {
    font-weight: 500;
    max-width: 240px;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .fid {
    font-family: var(--font-mono);
    font-size: 10.5px;
    color: var(--j-color-faded);
  }

  .mime-cell {
    color: var(--j-color-faded);
    white-space: nowrap;
  }

  .size-cell {
    white-space: nowrap;
    font-variant-numeric: tabular-nums;
  }

  .ref-pills {
    display: flex;
    flex-wrap: wrap;
    gap: 4px;
  }

  .ref-pill {
    padding: 2px 7px;
    border-radius: 10px;
    font-size: 11.5px;
    background: var(--j-bg-4-dimmed);
    color: var(--j-color-4);
    max-width: 180px;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .ref-pill:hover {
    text-decoration: underline;
  }

  .unused-badge {
    display: inline-block;
    padding: 2px 7px;
    border-radius: 10px;
    font-size: 11px;
    background: var(--j-warn-bg);
    color: var(--j-warn-text);
  }

  .actions-col {
    width: 64px;
    text-align: center;
  }

  .del-btn {
    width: 28px;
    height: 28px;
    border-radius: 4px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-danger);
  }

  .del-btn:hover:not(:disabled) {
    background: var(--j-danger-bg);
  }

  .btn-outline {
    height: 30px;
    padding: 0 12px;
    border-radius: 4px;
    border: 1px solid var(--j-border-4);
    background: var(--j-bg-4);
    color: var(--j-color-1);
    display: inline-flex;
    align-items: center;
    gap: 6px;
    font-size: 12.5px;
  }

  .btn-outline.danger {
    color: var(--j-danger);
    border-color: var(--j-danger);
  }

  .feedback {
    padding: 8px 20px;
    font-size: 12px;
    color: var(--j-success);
    border-top: 1px solid var(--j-divider);
  }

  .modal-foot {
    display: flex;
    justify-content: flex-end;
    padding: 12px 20px;
    border-top: 1px solid var(--j-divider);
    background: var(--j-bg-3);
  }

  .sr-only {
    position: absolute;
    width: 1px;
    height: 1px;
    overflow: hidden;
    clip-path: inset(50%);
    white-space: nowrap;
  }
</style>
