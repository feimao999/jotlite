<script lang="ts">
  import { onMount } from 'svelte';
  import type { NoteSort, NoteSummary, SearchHit } from '../types';

  interface Props {
    notes: NoteSummary[];
    searchHits: SearchHit[] | null;
    searchQuery: string;
    selectedNoteId: string | null;
    sort: NoteSort;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onSearchChange: (q: string) => void;
    onSortChange: (sort: NoteSort) => void;
    onCreateNote: () => void;
    onSelectNote: (id: string) => void;
  }

  let {
    notes,
    searchHits,
    searchQuery,
    selectedNoteId,
    sort,
    t,
    onSearchChange,
    onSortChange,
    onCreateNote,
    onSelectNote,
  }: Props = $props();

  const ROW_HEIGHT = 76;
  const OVERSCAN = 6;

  let containerEl: HTMLDivElement | undefined = $state();
  let scrollTop = $state(0);
  let viewportHeight = $state(600);

  onMount(() => {
    if (!containerEl) return;
    viewportHeight = containerEl.clientHeight || 600;
    const ro = new ResizeObserver(() => {
      if (containerEl) viewportHeight = containerEl.clientHeight || 600;
    });
    ro.observe(containerEl);
    return () => ro.disconnect();
  });

  let isSearching = $derived(searchHits !== null);
  let totalItems = $derived(isSearching ? (searchHits?.length ?? 0) : notes.length);
  let totalHeight = $derived(totalItems * ROW_HEIGHT);
  let startIndex = $derived(Math.max(0, Math.floor(scrollTop / ROW_HEIGHT) - OVERSCAN));
  let endIndex = $derived(
    Math.min(totalItems, Math.ceil((scrollTop + viewportHeight) / ROW_HEIGHT) + OVERSCAN),
  );
  let visibleNotes = $derived(notes.slice(startIndex, endIndex));
  let visibleHits = $derived((searchHits ?? []).slice(startIndex, endIndex));

  function formatTime(ms: number): string {
    const d = new Date(ms);
    const mm = String(d.getMonth() + 1).padStart(2, '0');
    const dd = String(d.getDate()).padStart(2, '0');
    const hh = String(d.getHours()).padStart(2, '0');
    const min = String(d.getMinutes()).padStart(2, '0');
    return `${mm}-${dd} ${hh}:${min}`;
  }
</script>

<section class="note-list-pane">
  <div class="list-toolbar">
    <div class="search-wrap">
      <input
        type="search"
        class="search-input"
        placeholder={t('list.searchPlaceholder')}
        value={searchQuery}
        oninput={(e) => onSearchChange((e.currentTarget as HTMLInputElement).value)}
      />
    </div>
    <div class="toolbar-row">
      <select
        class="sort-select"
        value={sort}
        onchange={(e) => onSortChange((e.currentTarget as HTMLSelectElement).value as NoteSort)}
      >
        <option value="updated_desc">{t('list.sort.updated_desc')}</option>
        <option value="updated_asc">{t('list.sort.updated_asc')}</option>
        <option value="created_desc">{t('list.sort.created_desc')}</option>
        <option value="title_asc">{t('list.sort.title_asc')}</option>
        <option value="title_desc">{t('list.sort.title_desc')}</option>
      </select>
      <button class="new-note-btn" onclick={onCreateNote}>
        + {t('list.newNote')}
      </button>
    </div>
  </div>

  <div
    class="virtual-scroll"
    bind:this={containerEl}
    onscroll={(e) => {
      scrollTop = (e.currentTarget as HTMLDivElement).scrollTop;
    }}
  >
    {#if totalItems === 0}
      <div class="empty-hint">
        {isSearching ? t('list.noSearchResults') : t('list.empty')}
      </div>
    {:else}
      <div class="virtual-spacer" style="height: {totalHeight}px">
        {#if isSearching}
          {#each visibleHits as hit, idx (hit.note_id)}
            <button
              class={['note-item', { active: selectedNoteId === hit.note_id }]}
              style="top: {(startIndex + idx) * ROW_HEIGHT}px; height: {ROW_HEIGHT}px"
              onclick={() => onSelectNote(hit.note_id)}
            >
              <div class="note-header">
                <span class="note-title">{hit.title || t('list.untitled')}</span>
                <span class="note-time">{formatTime(hit.updated_time)}</span>
              </div>
              <div class="note-excerpt">{@html hit.snippet}</div>
            </button>
          {/each}
        {:else}
          {#each visibleNotes as note, idx (note.id)}
            <button
              class={['note-item', { active: selectedNoteId === note.id }]}
              style="top: {(startIndex + idx) * ROW_HEIGHT}px; height: {ROW_HEIGHT}px"
              onclick={() => onSelectNote(note.id)}
            >
              <div class="note-header">
                <span class="note-title">
                  {#if note.is_conflict}
                    <span class="conflict-badge">{t('list.conflictBadge')}</span>
                  {/if}
                  {note.title || t('list.untitled')}
                </span>
                <span class="note-time">{formatTime(note.user_updated_time)}</span>
              </div>
              <div class="note-excerpt">{note.excerpt || '\u00a0'}</div>
            </button>
          {/each}
        {/if}
      </div>
    {/if}
  </div>
</section>

<style>
  .note-list-pane {
    width: 280px;
    min-width: 240px;
    height: 100%;
    background: var(--bg-list);
    border-right: 1px solid var(--border);
    display: flex;
    flex-direction: column;
  }

  .list-toolbar {
    padding: 10px;
    border-bottom: 1px solid var(--border);
    display: flex;
    flex-direction: column;
    gap: 8px;
  }

  .search-input {
    width: 100%;
    padding: 6px 10px;
  }

  .toolbar-row {
    display: flex;
    gap: 6px;
    align-items: center;
  }

  .sort-select {
    flex: 1;
    min-width: 0;
    padding: 5px 6px;
    font-size: 12px;
  }

  .new-note-btn {
    padding: 5px 10px;
    border-radius: 6px;
    background: var(--accent);
    color: #fff;
    font-size: 12px;
    font-weight: 500;
    white-space: nowrap;
  }

  .new-note-btn:hover {
    background: var(--accent-hover);
  }

  .virtual-scroll {
    flex: 1;
    overflow-y: auto;
    position: relative;
  }

  .virtual-spacer {
    position: relative;
    width: 100%;
  }

  .note-item {
    position: absolute;
    left: 0;
    right: 0;
    width: 100%;
    padding: 10px 12px;
    border-bottom: 1px solid var(--border);
    text-align: left;
    display: flex;
    flex-direction: column;
    justify-content: center;
    gap: 5px;
  }

  .note-item:hover {
    background: var(--bg-hover);
  }

  .note-item.active {
    background: var(--bg-active);
  }

  .note-header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 8px;
  }

  .note-title {
    font-size: 13.5px;
    font-weight: 600;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    flex: 1;
    min-width: 0;
  }

  .note-time {
    font-size: 11px;
    color: var(--text-muted);
    flex-shrink: 0;
  }

  .note-excerpt {
    font-size: 12px;
    color: var(--text-secondary);
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .conflict-badge {
    display: inline-block;
    font-size: 10px;
    padding: 1px 5px;
    border-radius: 4px;
    margin-right: 4px;
    background: var(--conflict-bg);
    color: var(--conflict-text);
    vertical-align: middle;
  }

  .empty-hint {
    padding: 36px 16px;
    text-align: center;
    font-size: 13px;
    color: var(--text-muted);
  }
</style>
