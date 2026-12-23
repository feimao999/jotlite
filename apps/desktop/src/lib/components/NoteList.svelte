<script lang="ts">
  import { onMount } from 'svelte';
  import type { NoteSort, NoteSummary, SearchHit, TrashedNoteSummary } from '../types';

  interface Props {
    notes: NoteSummary[];
    trashedNotes: TrashedNoteSummary[];
    isTrashView: boolean;
    searchHits: SearchHit[] | null;
    searchQuery: string;
    selectedNoteId: string | null;
    sort: NoteSort;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onSearchChange: (q: string) => void;
    onSortChange: (sort: NoteSort) => void;
    onCreateNote: () => void;
    onCreateTodo: () => void;
    onSelectNote: (id: string) => void;
    onToggleTodo: (id: string) => void;
    onRestoreNote: (id: string) => void;
    onPurgeNote: (id: string) => void;
    onEmptyTrash: () => void;
  }

  let {
    notes,
    trashedNotes,
    isTrashView,
    searchHits,
    searchQuery,
    selectedNoteId,
    sort,
    t,
    onSearchChange,
    onSortChange,
    onCreateNote,
    onCreateTodo,
    onSelectNote,
    onToggleTodo,
    onRestoreNote,
    onPurgeNote,
    onEmptyTrash,
  }: Props = $props();

  const ROW_HEIGHT = 78;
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

  let isSearching = $derived(searchHits !== null && !isTrashView);
  let totalItems = $derived(
    isTrashView ? trashedNotes.length : isSearching ? (searchHits?.length ?? 0) : notes.length,
  );
  let totalHeight = $derived(totalItems * ROW_HEIGHT);
  let startIndex = $derived(Math.max(0, Math.floor(scrollTop / ROW_HEIGHT) - OVERSCAN));
  let endIndex = $derived(
    Math.min(totalItems, Math.ceil((scrollTop + viewportHeight) / ROW_HEIGHT) + OVERSCAN),
  );
  let visibleNotes = $derived(notes.slice(startIndex, endIndex));
  let visibleHits = $derived((searchHits ?? []).slice(startIndex, endIndex));
  let visibleTrashed = $derived(trashedNotes.slice(startIndex, endIndex));

  function formatTime(ms: number): string {
    const d = new Date(ms);
    const mm = String(d.getMonth() + 1).padStart(2, '0');
    const dd = String(d.getDate()).padStart(2, '0');
    const hh = String(d.getHours()).padStart(2, '0');
    const min = String(d.getMinutes()).padStart(2, '0');
    return `${mm}-${dd} ${hh}:${min}`;
  }

  function formatDateShort(ms: number): string {
    const d = new Date(ms);
    return `${d.getMonth() + 1}/${d.getDate()}`;
  }
</script>

<section class="note-list-pane">
  <div class="list-toolbar">
    {#if isTrashView}
      <div class="trash-bar">
        <span class="trash-title">🗑 {t('sidebar.trash')} ({trashedNotes.length})</span>
        {#if trashedNotes.length > 0}
          <button class="danger-btn" onclick={onEmptyTrash}>
            {t('list.emptyTrash')}
          </button>
        {/if}
      </div>
    {:else}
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
        <button class="new-todo-btn" title={t('list.newTodo')} onclick={onCreateTodo}>
          ☑
        </button>
      </div>
    {/if}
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
        {#if isTrashView}
          {t('list.trashEmpty')}
        {:else if isSearching}
          {t('list.noSearchResults')}
        {:else}
          {t('list.empty')}
        {/if}
      </div>
    {:else}
      <div class="virtual-spacer" style="height: {totalHeight}px">
        {#if isTrashView}
          {#each visibleTrashed as item, idx (item.id)}
            <div
              class="trash-item"
              style="top: {(startIndex + idx) * ROW_HEIGHT}px; height: {ROW_HEIGHT}px"
            >
              <div class="note-header">
                <span class="note-title">{item.title || t('list.untitled')}</span>
                <span class="note-time">{formatTime(item.deleted_time)}</span>
              </div>
              <div class="trash-bottom">
                <span class="note-excerpt">{item.excerpt || '\u00a0'}</span>
                <div class="trash-actions">
                  <button class="mini-btn" onclick={() => onRestoreNote(item.id)}>
                    {t('list.restore')}
                  </button>
                  <button class="mini-btn danger" onclick={() => onPurgeNote(item.id)}>
                    {t('list.purge')}
                  </button>
                </div>
              </div>
            </div>
          {/each}
        {:else if isSearching}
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
            <div
              class={['note-item-wrap', { active: selectedNoteId === note.id }]}
              style="top: {(startIndex + idx) * ROW_HEIGHT}px; height: {ROW_HEIGHT}px"
            >
              {#if note.is_todo}
                <input
                  type="checkbox"
                  class="todo-check"
                  checked={note.todo_completed !== null}
                  onchange={() => onToggleTodo(note.id)}
                  aria-label="toggle todo"
                />
              {/if}
              <button class="note-item-btn" onclick={() => onSelectNote(note.id)}>
                <div class="note-header">
                  <span
                    class={['note-title', { completed: note.is_todo && note.todo_completed !== null }]}
                  >
                    {#if note.is_conflict}
                      <span class="conflict-badge">{t('list.conflictBadge')}</span>
                    {/if}
                    {note.title || t('list.untitled')}
                  </span>
                  <span class="note-time">
                    {#if note.is_todo && note.todo_due}
                      <span class="due-pill">{formatDateShort(note.todo_due)}</span>
                    {/if}
                    {formatTime(note.user_updated_time)}
                  </span>
                </div>
                <div class="note-excerpt">{note.excerpt || '\u00a0'}</div>
              </button>
            </div>
          {/each}
        {/if}
      </div>
    {/if}
  </div>
</section>

<style>
  .note-list-pane {
    width: 288px;
    min-width: 245px;
    height: 100%;
    background: var(--bg-list);
    border-right: 1px solid var(--border);
    display: flex;
    flex-direction: column;
  }

  @media (max-width: 820px) {
    .note-list-pane {
      width: 100%;
      min-width: 0;
      border-right: none;
    }
  }

  .list-toolbar {
    padding: 10px;
    border-bottom: 1px solid var(--border);
    display: flex;
    flex-direction: column;
    gap: 8px;
  }

  .trash-bar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 8px;
  }

  .trash-title {
    font-weight: 600;
    font-size: 13px;
  }

  .danger-btn {
    padding: 4px 8px;
    border-radius: 6px;
    border: 1px solid var(--danger);
    color: var(--danger);
    font-size: 12px;
  }

  .danger-btn:hover {
    background: rgba(220, 38, 38, 0.1);
  }

  .search-input {
    width: 100%;
    padding: 6px 10px;
  }

  .toolbar-row {
    display: flex;
    gap: 5px;
    align-items: center;
  }

  .sort-select {
    flex: 1;
    min-width: 0;
    padding: 5px 6px;
    font-size: 12px;
  }

  .new-note-btn {
    padding: 5px 9px;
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

  .new-todo-btn {
    padding: 4px 8px;
    border-radius: 6px;
    border: 1px solid var(--border);
    font-size: 13px;
    color: var(--text-secondary);
  }

  .new-todo-btn:hover {
    background: var(--bg-hover);
    color: var(--text-primary);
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

  .note-item,
  .note-item-wrap,
  .trash-item {
    position: absolute;
    left: 0;
    right: 0;
    width: 100%;
    border-bottom: 1px solid var(--border);
  }

  .note-item {
    padding: 10px 12px;
    text-align: left;
    display: flex;
    flex-direction: column;
    justify-content: center;
    gap: 5px;
  }

  .note-item-wrap {
    display: flex;
    align-items: center;
    padding: 0 10px;
    gap: 6px;
  }

  .note-item:hover,
  .note-item-wrap:hover {
    background: var(--bg-hover);
  }

  .note-item.active,
  .note-item-wrap.active {
    background: var(--bg-active);
  }

  .todo-check {
    flex-shrink: 0;
    width: 15px;
    height: 15px;
    accent-color: var(--accent);
    cursor: pointer;
  }

  .note-item-btn {
    flex: 1;
    min-width: 0;
    height: 100%;
    text-align: left;
    display: flex;
    flex-direction: column;
    justify-content: center;
    gap: 5px;
    padding: 8px 2px;
  }

  .trash-item {
    padding: 10px 12px;
    display: flex;
    flex-direction: column;
    justify-content: center;
    gap: 6px;
  }

  .trash-bottom {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 6px;
  }

  .trash-actions {
    display: flex;
    gap: 4px;
    flex-shrink: 0;
  }

  .mini-btn {
    padding: 2px 7px;
    border-radius: 4px;
    border: 1px solid var(--border);
    font-size: 11px;
  }

  .mini-btn:hover {
    background: var(--bg-hover);
  }

  .mini-btn.danger {
    color: var(--danger);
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

  .note-title.completed {
    text-decoration: line-through;
    color: var(--text-muted);
  }

  .note-time {
    font-size: 11px;
    color: var(--text-muted);
    flex-shrink: 0;
    display: flex;
    align-items: center;
    gap: 4px;
  }

  .due-pill {
    padding: 0 4px;
    border-radius: 3px;
    background: var(--bg-hover);
    color: var(--text-secondary);
    font-size: 10px;
  }

  .note-excerpt {
    font-size: 12px;
    color: var(--text-secondary);
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    flex: 1;
    min-width: 0;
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
