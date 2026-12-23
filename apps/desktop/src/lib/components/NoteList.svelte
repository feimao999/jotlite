<script lang="ts">
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';
  import { formatDate, formatDateTime } from '../dateFormat';
  import type { NoteSort, NoteSummary, SearchHit, TrashedNoteSummary } from '../types';

  interface Props {
    notes: NoteSummary[];
    trashedNotes: TrashedNoteSummary[];
    isTrashView: boolean;
    searchHits: SearchHit[] | null;
    searchQuery: string;
    selectedNoteId: string | null;
    sort: NoteSort;
    density?: 'compact' | 'detailed';
    showSortButtons?: boolean;
    showCheckboxChart?: boolean;
    dateFormat?: string;
    timeFormat?: string;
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
    onNoteContextMenu?: (e: MouseEvent, note: NoteSummary) => void;
  }

  let {
    notes,
    trashedNotes,
    isTrashView,
    searchHits,
    searchQuery,
    selectedNoteId,
    sort,
    density = 'compact',
    showSortButtons = true,
    showCheckboxChart = true,
    dateFormat = 'YYYY-MM-DD',
    timeFormat = 'HH:mm',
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
    onNoteContextMenu,
  }: Props = $props();

  const OVERSCAN = 8;

  let containerEl: HTMLDivElement | undefined = $state();
  let searchInputEl: HTMLInputElement | undefined = $state();
  let scrollTop = $state(0);
  let viewportHeight = $state(600);

  export function focusSearch() {
    searchInputEl?.focus();
    searchInputEl?.select();
  }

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
  let rowHeight = $derived(
    isTrashView ? 58 : isSearching ? 58 : density === 'detailed' ? 62 : 34,
  );
  let totalItems = $derived(
    isTrashView ? trashedNotes.length : isSearching ? (searchHits?.length ?? 0) : notes.length,
  );
  let totalHeight = $derived(totalItems * rowHeight);
  let startIndex = $derived(Math.max(0, Math.floor(scrollTop / rowHeight) - OVERSCAN));
  let endIndex = $derived(
    Math.min(totalItems, Math.ceil((scrollTop + viewportHeight) / rowHeight) + OVERSCAN),
  );
  let visibleNotes = $derived(notes.slice(startIndex, endIndex));
  let visibleHits = $derived((searchHits ?? []).slice(startIndex, endIndex));
  let visibleTrashed = $derived(trashedNotes.slice(startIndex, endIndex));

  // Joplin paired sort field & reverse buttons
  let sortField = $derived<'updated' | 'created' | 'title'>(
    sort.startsWith('title_') ? 'title' : sort === 'created_desc' ? 'created' : 'updated',
  );
  let sortAsc = $derived(sort === 'updated_asc' || sort === 'title_asc');

  function cycleSortField() {
    if (sortField === 'updated') {
      onSortChange('created_desc');
    } else if (sortField === 'created') {
      onSortChange('title_asc');
    } else {
      onSortChange('updated_desc');
    }
  }

  function toggleSortOrder() {
    if (sort === 'updated_desc') onSortChange('updated_asc');
    else if (sort === 'updated_asc') onSortChange('updated_desc');
    else if (sort === 'title_asc') onSortChange('title_desc');
    else if (sort === 'title_desc') onSortChange('title_asc');
    else onSortChange('updated_asc');
  }

  function sortFieldLabel(): string {
    return t(`list.sortField.${sortField}`);
  }

  function formatTime(ms: number): string {
    return formatDateTime(ms, dateFormat, timeFormat);
  }

  function formatDateShort(ms: number): string {
    return formatDate(ms, dateFormat);
  }
</script>

<section class="note-list-pane" aria-label="Note List">
  <!-- Joplin NoteListControls: Row 1 = New note + New to-do; Row 2 = Search + Sort pair -->
  <div class="list-controls">
    {#if isTrashView}
      <div class="trash-bar">
        <span class="trash-title">
          <Icon name="trash" size={14} />
          <span>{t('sidebar.trash')} ({trashedNotes.length})</span>
        </span>
        {#if trashedNotes.length > 0}
          <button type="button" class="danger-btn" onclick={onEmptyTrash}>
            {t('list.emptyTrash')}
          </button>
        {/if}
      </div>
    {:else}
      <div class="new-buttons-row">
        <button type="button" class="btn-new-note" onclick={onCreateNote}>
          <Icon name="plus" size={11} />
          <span>{t('list.newNoteShort')}</span>
        </button>
        <button type="button" class="btn-new-todo" onclick={onCreateTodo}>
          <Icon name="plus" size={11} />
          <span>{t('list.newTodoShort')}</span>
        </button>
      </div>

      <div class="search-sort-row">
        <div class="search-box">
          <span class="search-icon"><Icon name="search" size={12} /></span>
          <input
            bind:this={searchInputEl}
            type="text"
            class="search-input"
            placeholder={t('list.searchShort')}
            aria-label={t('list.searchPlaceholder')}
            value={searchQuery}
            oninput={(e) => onSearchChange((e.currentTarget as HTMLInputElement).value)}
            onkeydown={(e) => {
              if (e.key === 'Escape' && searchQuery) {
                e.preventDefault();
                onSearchChange('');
              }
            }}
          />
          {#if searchQuery}
            <button
              type="button"
              class="search-clear"
              aria-label="Clear search"
              onclick={() => onSearchChange('')}
            >
              <Icon name="close" size={11} />
            </button>
          {/if}
        </div>

        {#if !isSearching && showSortButtons}
          <div class="sort-pair">
            <button
              type="button"
              class="sort-btn left"
              title={t('list.sortFieldTooltip', { current: sortFieldLabel() })}
              aria-label={t('list.sortFieldTooltip', { current: sortFieldLabel() })}
              onclick={cycleSortField}
            >
              <Icon
                name={sortField === 'title'
                  ? 'sort-title'
                  : sortField === 'created'
                    ? 'sort-created'
                    : 'sort-updated'}
                size={12}
              />
            </button>
            <button
              type="button"
              class="sort-btn right"
              title={t('list.sortOrderTooltip')}
              aria-label={t('list.sortOrderTooltip')}
              onclick={toggleSortOrder}
            >
              <Icon name={sortAsc ? 'arrow-up' : 'arrow-down'} size={11} />
            </button>
          </div>
        {/if}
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
              style="top: {(startIndex + idx) * rowHeight}px; height: {rowHeight}px"
            >
              <div class="note-header">
                <span class="note-title">{item.title || t('list.untitled')}</span>
                <span class="note-time">{formatTime(item.deleted_time)}</span>
              </div>
              <div class="trash-bottom">
                <span class="note-excerpt">{item.excerpt || '\u00a0'}</span>
                <div class="trash-actions">
                  <button type="button" class="mini-btn" onclick={() => onRestoreNote(item.id)}>
                    {t('list.restore')}
                  </button>
                  <button
                    type="button"
                    class="mini-btn danger"
                    onclick={() => onPurgeNote(item.id)}
                  >
                    {t('list.purge')}
                  </button>
                </div>
              </div>
            </div>
          {/each}
        {:else if isSearching}
          {#each visibleHits as hit, idx (hit.note_id)}
            <button
              type="button"
              class={['note-item', 'search-hit-item', { selected: selectedNoteId === hit.note_id }]}
              style="top: {(startIndex + idx) * rowHeight}px; height: {rowHeight}px"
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
            <!-- svelte-ignore a11y_no_static_element_interactions -->
            <div
              class={[
                'note-item-wrap',
                { selected: selectedNoteId === note.id, detailed: density === 'detailed' },
              ]}
              style="top: {(startIndex + idx) * rowHeight}px; height: {rowHeight}px"
              oncontextmenu={(e) => {
                if (onNoteContextMenu) {
                  e.preventDefault();
                  onNoteContextMenu(e, note);
                }
              }}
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
              <button
                type="button"
                class="note-item-btn"
                title={note.title || t('list.untitled')}
                onclick={() => onSelectNote(note.id)}
              >
                <div class="note-header">
                  <span
                    class={[
                      'note-title',
                      { completed: note.is_todo && note.todo_completed !== null },
                    ]}
                  >
                    {#if note.is_conflict}
                      <span class="conflict-badge">{t('list.conflictBadge')}</span>
                    {/if}
                    {note.title || t('list.untitled')}
                  </span>
                  {#if density === 'detailed' || (note.is_todo && note.todo_due)}
                    <span class="note-time">
                      {#if note.is_todo && note.todo_due}
                        <span class="due-pill">{formatDateShort(note.todo_due)}</span>
                      {/if}
                      {#if density === 'detailed'}
                        {formatTime(note.user_updated_time)}
                      {/if}
                    </span>
                  {/if}
                </div>
                {#if density === 'detailed'}
                  <div class="note-excerpt">{note.excerpt || '\u00a0'}</div>
                {/if}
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
    width: 100%;
    height: 100%;
    background: var(--j-bg-3);
    display: flex;
    flex-direction: column;
    overflow: hidden;
  }

  .list-controls {
    padding: 8px 8px 6px;
    border-bottom: 1px solid var(--j-divider);
    background: var(--j-bg-3);
    display: flex;
    flex-direction: column;
    gap: 5px;
    flex-shrink: 0;
  }

  .new-buttons-row {
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 6px;
  }

  .btn-new-note,
  .btn-new-todo {
    height: 25px;
    border-radius: 3px;
    font-size: 12px;
    font-weight: 400;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 4px;
    padding: 0 6px;
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
    transition:
      background-color 0.12s ease,
      border-color 0.12s ease;
  }

  .btn-new-note {
    background: var(--j-bg-5);
    color: var(--j-color-5);
    border: 1px solid transparent;
  }

  .btn-new-note:hover {
    background: var(--j-bg-5-hover);
  }

  .btn-new-note:active {
    background: var(--j-bg-5-active);
  }

  .btn-new-todo {
    background: var(--j-bg-4);
    color: var(--j-color-4);
    border: 1px solid var(--j-border-4);
  }

  .btn-new-todo:hover {
    background: var(--j-hover-3-dim);
  }

  .btn-new-todo:active {
    background: var(--j-active-3);
  }

  .search-sort-row {
    display: flex;
    align-items: center;
    gap: 5px;
  }

  .search-box {
    position: relative;
    flex: 1;
    min-width: 0;
    display: flex;
    align-items: center;
  }

  .search-icon {
    position: absolute;
    left: 6px;
    color: var(--j-color-faded);
    pointer-events: none;
    display: inline-flex;
  }

  .search-input {
    width: 100%;
    height: 25px;
    padding: 0 22px 0 23px;
    border-radius: 3px;
    border: 1px solid var(--j-divider);
    background: var(--j-bg-1);
    color: var(--j-color-1);
    font-size: 12px;
  }

  .search-input:focus {
    border-color: var(--j-color-4);
  }

  .search-clear {
    position: absolute;
    right: 4px;
    width: 18px;
    height: 18px;
    border-radius: 3px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-faded);
  }

  .search-clear:hover {
    background: var(--j-hover-3-dim);
    color: var(--j-color-1);
  }

  .sort-pair {
    display: inline-flex;
    flex-shrink: 0;
  }

  .sort-btn {
    height: 25px;
    background: var(--j-bg-4);
    color: var(--j-color-4);
    border: 1px solid var(--j-border-4);
    display: inline-flex;
    align-items: center;
    justify-content: center;
    padding: 0;
    transition: background-color 0.12s ease;
  }

  .sort-btn.left {
    width: 25px;
    border-radius: 3px 0 0 3px;
  }

  .sort-btn.right {
    width: 16px;
    border-radius: 0 3px 3px 0;
    border-left: none;
  }

  .sort-btn:hover {
    background: var(--j-hover-3-dim);
  }

  .sort-btn:active {
    background: var(--j-active-3);
  }

  .trash-bar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 8px;
    min-height: 28px;
  }

  .trash-title {
    display: inline-flex;
    align-items: center;
    gap: 6px;
    font-weight: 600;
    font-size: 13px;
    color: var(--j-color-1);
  }

  .danger-btn {
    padding: 4px 8px;
    border-radius: 3px;
    border: 1px solid var(--j-danger);
    color: var(--j-danger);
    font-size: 12px;
  }

  .danger-btn:hover {
    background: var(--j-danger-bg);
  }

  .virtual-scroll {
    flex: 1;
    overflow-y: auto;
    overflow-x: hidden;
    position: relative;
    background: var(--j-bg-3);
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
  }

  .note-item::after,
  .note-item-wrap::after,
  .trash-item::after {
    content: '';
    position: absolute;
    bottom: 0;
    left: 5%;
    width: 90%;
    border-bottom: 1px solid var(--j-divider);
    pointer-events: none;
  }

  .note-item-wrap {
    display: flex;
    align-items: center;
    padding: 0 12px;
    gap: 8px;
    background: var(--j-bg-3);
    transition: background-color 0.08s ease;
  }

  .note-item-wrap:not(.selected):hover,
  .note-item:not(.selected):hover {
    background: var(--j-hover-3);
  }

  .note-item-wrap.selected,
  .note-item.selected {
    background: var(--j-selected-1);
  }

  /* Compact refined Joplin-style checkbox (12.5px subtle box, never bulky bright-blue block) */
  .todo-check {
    appearance: none;
    -webkit-appearance: none;
    flex-shrink: 0;
    width: 12.5px;
    height: 12.5px;
    margin: 0;
    border: 1px solid color-mix(in srgb, var(--j-color-3) 68%, transparent);
    border-radius: 2px;
    background: var(--j-bg-1);
    cursor: pointer;
    position: relative;
    transition: border-color 0.1s ease, background-color 0.1s ease;
  }

  .todo-check:hover {
    border-color: var(--j-color-4);
  }

  .todo-check:checked {
    border-color: var(--j-color-3);
    background: color-mix(in srgb, var(--j-color-3) 14%, var(--j-bg-1));
  }

  .todo-check:checked::after {
    content: '';
    position: absolute;
    left: 3px;
    top: 0.5px;
    width: 3.5px;
    height: 7px;
    border: solid var(--j-color-1);
    border-width: 0 1.5px 1.5px 0;
    transform: rotate(45deg);
  }

  .note-item-btn {
    flex: 1;
    min-width: 0;
    height: 100%;
    text-align: left;
    display: flex;
    flex-direction: column;
    justify-content: center;
    gap: 3px;
    padding: 0;
    color: var(--j-color-1);
  }

  .search-hit-item {
    padding: 6px 10px;
    text-align: left;
    display: flex;
    flex-direction: column;
    justify-content: center;
    gap: 3px;
    background: var(--j-bg-3);
    color: var(--j-color-1);
  }

  .trash-item {
    padding: 6px 10px;
    display: flex;
    flex-direction: column;
    justify-content: center;
    gap: 4px;
    background: var(--j-bg-3);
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
    border-radius: 3px;
    border: 1px solid var(--j-border-4);
    background: var(--j-bg-4);
    color: var(--j-color-1);
    font-size: 11px;
  }

  .mini-btn:hover {
    background: var(--j-hover-3-dim);
  }

  .mini-btn.danger {
    color: var(--j-danger);
    border-color: var(--j-danger);
  }

  .note-header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 6px;
    width: 100%;
  }

  .note-title {
    font-size: 12px;
    font-weight: 400;
    color: var(--j-color-1);
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    flex: 1;
    min-width: 0;
  }

  .note-item-wrap.selected .note-title,
  .note-item.selected .note-title {
    font-weight: 400;
  }

  .note-item-wrap.detailed .note-title {
    font-weight: 500;
  }

  .note-title.completed {
    text-decoration: line-through;
    color: var(--j-color-faded);
  }

  .note-time {
    font-size: 11px;
    color: var(--j-color-faded);
    font-variant-numeric: tabular-nums;
    flex-shrink: 0;
    display: inline-flex;
    align-items: center;
    gap: 4px;
  }

  .due-pill {
    padding: 1px 4px;
    border-radius: 2px;
    background: var(--j-bg-4-dimmed);
    color: var(--j-color-4);
    font-size: 10.5px;
    font-variant-numeric: tabular-nums;
  }

  .note-excerpt {
    font-size: 11.5px;
    color: var(--j-color-faded);
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    flex: 1;
    min-width: 0;
  }

  .conflict-badge {
    display: inline-block;
    font-size: 10px;
    padding: 0 4px;
    border-radius: 2px;
    margin-right: 4px;
    background: var(--j-warn-bg);
    color: var(--j-warn-text);
    vertical-align: middle;
  }

  .empty-hint {
    padding: 24px 12px;
    text-align: center;
    font-size: 12.5px;
    color: var(--j-color-faded);
  }
</style>
