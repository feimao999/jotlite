<script lang="ts">
  import FolderNode from './FolderNode.svelte';
  import Icon from './Icon.svelte';
  import type { FolderSummary, FolderTreeItem, SidebarFilter, TagSummary } from '../types';

  interface Props {
    folders: FolderSummary[];
    tags: TagSummary[];
    filter: SidebarFilter;
    totalNoteCount: number;
    openTodoCount: number;
    conflictCount: number;
    trashCount: number;
    syncing: boolean;
    syncStatusText: string;
    syncError?: boolean;
    syncDone?: boolean;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onSelectFilter: (filter: SidebarFilter) => void;
    onCreateFolder: (parentId: string | null) => void;
    onRenameFolder: (node: FolderTreeItem) => void;
    onDeleteFolder: (node: FolderTreeItem) => void;
    onRenameTag: (tag: TagSummary) => void;
    onDeleteTag: (tag: TagSummary) => void;
    onFolderContextMenu?: (e: MouseEvent, node: FolderTreeItem) => void;
    onTagContextMenu?: (e: MouseEvent, tag: TagSummary) => void;
    onSyncNow: () => void;
    onOpenSettings: () => void;
  }

  let {
    folders,
    tags,
    filter,
    totalNoteCount,
    openTodoCount,
    conflictCount,
    trashCount,
    syncing,
    syncStatusText,
    syncError = false,
    syncDone = false,
    t,
    onSelectFilter,
    onCreateFolder,
    onRenameFolder,
    onDeleteFolder,
    onRenameTag,
    onDeleteTag,
    onFolderContextMenu,
    onTagContextMenu,
    onSyncNow,
    onOpenSettings,
  }: Props = $props();

  let notebooksExpanded = $state(true);
  let tagsExpanded = $state(true);
  let showSyncReport = $state(true);

  let selectedFolderId = $derived(filter.kind === 'folder' ? filter.id : null);

  let tree = $derived.by(() => {
    const byId = new Map<string, FolderTreeItem>();
    for (const f of folders) {
      byId.set(f.id, { ...f, children: [] });
    }
    const roots: FolderTreeItem[] = [];
    for (const node of byId.values()) {
      if (node.parent_id && byId.has(node.parent_id)) {
        byId.get(node.parent_id)!.children.push(node);
      } else {
        roots.push(node);
      }
    }
    return roots;
  });
</script>

<aside class="sidebar j-scrollbar-dark" aria-label="Sidebar">
  <div class="scroll-body">
    <!-- Joplin top primary navigation -->
    <button
      type="button"
      class={['top-item', { selected: filter.kind === 'all' }]}
      onclick={() => onSelectFilter({ kind: 'all' })}
    >
      <span class="item-icon muted"><Icon name="all-notes" size={14} /></span>
      <span class="item-title">{t('sidebar.allNotes')}</span>
      {#if totalNoteCount > 0}
        <span class="count">{totalNoteCount}</span>
      {/if}
    </button>

    <button
      type="button"
      class={['top-item', { selected: filter.kind === 'todos' }]}
      onclick={() => onSelectFilter({ kind: 'todos' })}
    >
      <span class="item-icon muted"><Icon name="todo" size={14} /></span>
      <span class="item-title">{t('sidebar.todos')}</span>
      {#if openTodoCount > 0}
        <span class="count">{openTodoCount}</span>
      {/if}
    </button>

    <!-- NOTEBOOKS collapsible section -->
    <div class="section-header-row">
      <button
        type="button"
        class="section-toggle"
        onclick={() => (notebooksExpanded = !notebooksExpanded)}
        aria-expanded={notebooksExpanded}
      >
        <span class="section-chevron">
          <Icon name={notebooksExpanded ? 'chevron-down' : 'chevron-right'} size={12} />
        </span>
        <span class="section-icon"><Icon name="book" size={14} /></span>
        <span class="section-label">{t('sidebar.notebooks')}</span>
      </button>
      <button
        type="button"
        class="header-add-btn"
        title={t('sidebar.newNotebook')}
        aria-label={t('sidebar.newNotebook')}
        onclick={() => onCreateFolder(null)}
      >
        <Icon name="plus" size={14} />
      </button>
    </div>

    {#if notebooksExpanded}
      <div class="folder-list">
        {#each tree as node (node.id)}
          <FolderNode
            {node}
            depth={0}
            {selectedFolderId}
            {t}
            onSelect={(id) => onSelectFilter({ kind: 'folder', id })}
            onCreateSub={(pid) => onCreateFolder(pid)}
            onRename={onRenameFolder}
            onDelete={onDeleteFolder}
            onContextMenu={onFolderContextMenu}
          />
        {/each}

        {#if conflictCount > 0 || filter.kind === 'conflicts'}
          <button
            type="button"
            class={['special-item', 'conflict-item', { selected: filter.kind === 'conflicts' }]}
            onclick={() => onSelectFilter({ kind: 'conflicts' })}
          >
            <span class="item-icon"><Icon name="conflict" size={14} /></span>
            <span class="item-title">{t('sidebar.conflicts')}</span>
            <span class="count">{conflictCount}</span>
          </button>
        {/if}

        <button
          type="button"
          class={['special-item', { selected: filter.kind === 'trash' }]}
          onclick={() => onSelectFilter({ kind: 'trash' })}
        >
          <span class="item-icon"><Icon name="trash" size={14} /></span>
          <span class="item-title">{t('sidebar.trash')}</span>
          {#if trashCount > 0}
            <span class="count">{trashCount}</span>
          {/if}
        </button>
      </div>
    {/if}

    <!-- TAGS collapsible section -->
    <div class="section-header-row tags-section">
      <button
        type="button"
        class="section-toggle"
        onclick={() => (tagsExpanded = !tagsExpanded)}
        aria-expanded={tagsExpanded}
      >
        <span class="section-chevron">
          <Icon name={tagsExpanded ? 'chevron-down' : 'chevron-right'} size={12} />
        </span>
        <span class="section-icon"><Icon name="tag" size={14} /></span>
        <span class="section-label">{t('sidebar.tags')}</span>
      </button>
    </div>

    {#if tagsExpanded && tags.length > 0}
      <div class="tag-list">
        {#each tags as tag (tag.id)}
          <!-- svelte-ignore a11y_no_static_element_interactions -->
          <div
            class={['tag-row', { selected: filter.kind === 'tag' && filter.id === tag.id }]}
            oncontextmenu={(e) => {
              if (!onTagContextMenu) return;
              e.preventDefault();
              onTagContextMenu(e, tag);
            }}
          >
            <button
              type="button"
              class="tag-label"
              onclick={() => onSelectFilter({ kind: 'tag', id: tag.id })}
              title={tag.title}
            >
              <span class="tag-name">{tag.title}</span>
              {#if tag.note_count > 0}
                <span class="count">{tag.note_count}</span>
              {/if}
            </button>
            <div class="tag-actions">
              <button
                type="button"
                class="icon-btn"
                title={t('sidebar.renameTag')}
                aria-label={t('sidebar.renameTag')}
                onclick={() => onRenameTag(tag)}
              >
                <Icon name="edit" size={12} />
              </button>
              <button
                type="button"
                class="icon-btn danger"
                title={t('sidebar.deleteTag')}
                aria-label={t('sidebar.deleteTag')}
                onclick={() => onDeleteTag(tag)}
              >
                <Icon name="trash" size={12} />
              </button>
            </div>
          </div>
        {/each}
      </div>
    {/if}
  </div>

  <!-- Joplin pinned Synchronise footer -->
  <div class="sidebar-footer">
    <button
      type="button"
      class="sync-report-toggle"
      onclick={() => (showSyncReport = !showSyncReport)}
      aria-label={t('sidebar.syncReportToggle')}
      aria-expanded={showSyncReport}
      title={t('sidebar.syncReportToggle')}
    >
      <Icon name={showSyncReport ? 'chevron-down' : 'chevron-up'} size={13} />
    </button>

    {#if showSyncReport || syncing || syncError}
      <div class={['sync-report', { error: syncError }]} title={syncStatusText}>
        {syncStatusText}
      </div>
    {/if}

    <div class="footer-actions">
      <button
        type="button"
        class={['sync-btn', { syncing, error: syncError }]}
        disabled={syncing}
        onclick={onSyncNow}
      >
        <span class={['sync-icon', { spin: syncing }]}>
          <Icon name={syncError ? 'alert' : syncDone && !syncing ? 'check' : 'sync'} size={14} />
        </span>
        <span>{syncing ? t('sidebar.syncing') : t('sidebar.sync')}</span>
      </button>
      <button
        type="button"
        class="options-icon-btn"
        title={t('sidebar.options')}
        aria-label={t('sidebar.options')}
        onclick={onOpenSettings}
      >
        <Icon name="settings" size={15} />
      </button>
    </div>
  </div>
</aside>

<style>
  .sidebar {
    width: 100%;
    height: 100%;
    background: var(--j-bg-2);
    color: var(--j-color-2);
    display: flex;
    flex-direction: column;
    user-select: none;
    overflow: hidden;
  }

  .scroll-body {
    flex: 1;
    min-height: 0;
    overflow-y: auto;
    overflow-x: hidden;
    padding: 8px 0 12px;
  }

  .top-item,
  .special-item {
    width: 100%;
    height: 30px;
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 0 12px;
    color: var(--j-color-2);
    text-align: left;
    transition: background-color 0.1s ease;
  }

  .top-item {
    height: 32px;
  }

  .special-item {
    padding-left: 30px;
    color: var(--j-color-2-faded);
  }

  .special-item.conflict-item {
    color: var(--j-error-2);
  }

  .top-item:not(.selected):hover,
  .special-item:not(.selected):hover {
    background-color: var(--j-hover-2);
  }

  .top-item.selected,
  .special-item.selected {
    background-color: var(--j-selected-2);
    color: var(--j-color-2);
  }

  .item-icon {
    display: inline-flex;
    align-items: center;
    justify-content: center;
    flex-shrink: 0;
  }

  .item-icon.muted {
    color: var(--j-color-2-faded);
  }

  .top-item.selected .item-icon.muted {
    color: var(--j-color-2);
  }

  .item-title {
    font-size: 13px;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .count {
    font-size: 11.5px;
    color: var(--j-color-2-faded);
    font-variant-numeric: tabular-nums;
    flex-shrink: 0;
  }

  .section-header-row {
    display: flex;
    align-items: center;
    margin-top: 8px;
    height: 32px;
    padding-right: 8px;
  }

  .section-toggle {
    flex: 1;
    height: 100%;
    display: flex;
    align-items: center;
    gap: 6px;
    padding: 0 8px 0 10px;
    color: var(--j-color-2);
    text-transform: uppercase;
    letter-spacing: 0.03em;
    font-size: 12px;
    font-weight: 700;
    text-align: left;
    transition: background-color 0.12s ease;
  }

  .section-toggle:hover {
    background-color: var(--j-hover-2);
  }

  .section-chevron {
    width: 14px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-2-faded);
  }

  .section-icon {
    display: inline-flex;
    align-items: center;
    color: var(--j-color-2);
  }

  .section-label {
    flex: 1;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .header-add-btn {
    width: 24px;
    height: 24px;
    border-radius: 3px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-2-faded);
    flex-shrink: 0;
  }

  .header-add-btn:hover {
    background: rgba(255, 255, 255, 0.14);
    color: var(--j-color-2);
  }

  .tags-section {
    margin-top: 10px;
  }

  .tag-row {
    display: flex;
    align-items: center;
    height: 28px;
    padding: 0 8px 0 32px;
    color: var(--j-color-2);
    transition: background-color 0.1s ease;
  }

  .tag-row:not(.selected):hover {
    background-color: var(--j-hover-2);
  }

  .tag-row.selected {
    background-color: var(--j-selected-2);
  }

  .tag-label {
    display: flex;
    align-items: center;
    flex: 1;
    min-width: 0;
    height: 100%;
    gap: 6px;
    text-align: left;
    color: var(--j-color-2);
    opacity: 0.84;
  }

  .tag-row.selected .tag-label,
  .tag-row:hover .tag-label {
    opacity: 1;
  }

  .tag-name {
    font-size: 13px;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .tag-actions {
    display: none;
    align-items: center;
    gap: 2px;
  }

  .tag-row:hover .tag-actions,
  .tag-row:focus-within .tag-actions {
    display: flex;
  }

  .icon-btn {
    width: 20px;
    height: 20px;
    border-radius: 3px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-2-faded);
  }

  .icon-btn:hover {
    background: rgba(255, 255, 255, 0.14);
    color: var(--j-color-2);
  }

  .icon-btn.danger:hover {
    color: var(--j-error-2);
  }

  .sidebar-footer {
    flex-shrink: 0;
    padding: 4px 12px 12px;
    border-top: 1px solid var(--j-border-2);
    display: flex;
    flex-direction: column;
    gap: 6px;
  }

  .sync-report-toggle {
    width: 100%;
    height: 16px;
    display: flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-2-faded);
    padding: 0;
  }

  .sync-report-toggle:hover {
    color: var(--j-color-2);
  }

  .sync-report {
    font-size: 11px;
    line-height: 1.45;
    color: var(--j-color-2-faded);
    word-break: break-word;
    max-height: 48px;
    overflow: hidden;
    text-overflow: ellipsis;
    padding: 0 2px;
  }

  .sync-report.error {
    color: var(--j-error-2);
  }

  .footer-actions {
    display: flex;
    align-items: center;
    gap: 6px;
  }

  .sync-btn {
    flex: 1;
    height: 32px;
    border-radius: 3px;
    border: 1px solid rgba(255, 255, 255, 0.78);
    background: transparent;
    color: var(--j-color-2);
    font-size: 13px;
    font-weight: 500;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 8px;
    transition:
      background-color 0.12s ease,
      border-color 0.12s ease,
      color 0.12s ease;
  }

  .sync-btn:hover:not(:disabled) {
    background: rgba(255, 255, 255, 0.08);
    border-color: var(--j-color-2);
  }

  .sync-btn:active:not(:disabled) {
    background: rgba(255, 255, 255, 0.14);
  }

  .sync-btn:disabled {
    opacity: 0.7;
  }

  .sync-btn.error {
    border-color: var(--j-error-2);
    color: var(--j-error-2);
  }

  .sync-icon {
    display: inline-flex;
    align-items: center;
    justify-content: center;
  }

  .sync-icon.spin {
    animation: j-spin 1s linear infinite;
  }

  @keyframes j-spin {
    to {
      transform: rotate(360deg);
    }
  }

  @media (prefers-reduced-motion: reduce) {
    .sync-icon.spin {
      animation: none;
    }
  }

  .options-icon-btn {
    width: 32px;
    height: 32px;
    flex-shrink: 0;
    border-radius: 3px;
    border: 1px solid rgba(255, 255, 255, 0.35);
    color: var(--j-color-2-faded);
    display: inline-flex;
    align-items: center;
    justify-content: center;
    transition:
      background-color 0.12s ease,
      color 0.12s ease,
      border-color 0.12s ease;
  }

  .options-icon-btn:hover {
    background: rgba(255, 255, 255, 0.08);
    border-color: rgba(255, 255, 255, 0.78);
    color: var(--j-color-2);
  }
</style>
