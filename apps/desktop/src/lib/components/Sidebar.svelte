<script lang="ts">
  import FolderNode from './FolderNode.svelte';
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
    t: (key: string, vars?: Record<string, string | number>) => string;
    onSelectFilter: (filter: SidebarFilter) => void;
    onCreateFolder: (parentId: string | null) => void;
    onRenameFolder: (node: FolderTreeItem) => void;
    onDeleteFolder: (node: FolderTreeItem) => void;
    onRenameTag: (tag: TagSummary) => void;
    onDeleteTag: (tag: TagSummary) => void;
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
    t,
    onSelectFilter,
    onCreateFolder,
    onRenameFolder,
    onDeleteFolder,
    onRenameTag,
    onDeleteTag,
    onSyncNow,
    onOpenSettings,
  }: Props = $props();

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

<aside class="sidebar">
  <div class="brand">
    <span class="logo-dot"></span>
    <span class="brand-name">{t('app.name')}</span>
  </div>

  <div class="smart-views">
    <button
      class={['nav-btn', { active: filter.kind === 'all' }]}
      onclick={() => onSelectFilter({ kind: 'all' })}
    >
      <span>{t('sidebar.allNotes')}</span>
      <span class="count">{totalNoteCount}</span>
    </button>

    <button
      class={['nav-btn', { active: filter.kind === 'todos' }]}
      onclick={() => onSelectFilter({ kind: 'todos' })}
    >
      <span>☑ {t('sidebar.todos')}</span>
      <span class="count">{openTodoCount}</span>
    </button>

    {#if conflictCount > 0 || filter.kind === 'conflicts'}
      <button
        class={['nav-btn', 'conflict-nav', { active: filter.kind === 'conflicts' }]}
        onclick={() => onSelectFilter({ kind: 'conflicts' })}
      >
        <span>⚠ {t('sidebar.conflicts')}</span>
        <span class="count">{conflictCount}</span>
      </button>
    {/if}

    <button
      class={['nav-btn', { active: filter.kind === 'trash' }]}
      onclick={() => onSelectFilter({ kind: 'trash' })}
    >
      <span>🗑 {t('sidebar.trash')}</span>
      <span class="count">{trashCount}</span>
    </button>
  </div>

  <div class="scroll-body">
    <div class="section-header">
      <span>{t('sidebar.notebooks')}</span>
      <button
        class="add-btn"
        title={t('sidebar.newNotebook')}
        onclick={() => onCreateFolder(null)}
      >
        +
      </button>
    </div>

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
        />
      {/each}
    </div>

    {#if tags.length > 0}
      <div class="section-header tags-header">
        <span>{t('sidebar.tags')}</span>
      </div>
      <div class="tag-list">
        {#each tags as tag (tag.id)}
          <div class={['tag-row', { active: filter.kind === 'tag' && filter.id === tag.id }]}>
            <button
              class="tag-label"
              onclick={() => onSelectFilter({ kind: 'tag', id: tag.id })}
              title={tag.title}
            >
              <span class="tag-name">#{tag.title}</span>
              <span class="count">{tag.note_count}</span>
            </button>
            <div class="tag-actions">
              <button
                class="icon-btn"
                title={t('sidebar.renameTag')}
                onclick={() => onRenameTag(tag)}
              >
                ✎
              </button>
              <button
                class="icon-btn danger"
                title={t('sidebar.deleteTag')}
                onclick={() => onDeleteTag(tag)}
              >
                ×
              </button>
            </div>
          </div>
        {/each}
      </div>
    {/if}
  </div>

  <div class="sidebar-footer">
    <div class="sync-status" title={syncStatusText}>{syncStatusText}</div>
    <div class="footer-actions">
      <button class="sync-btn" disabled={syncing} onclick={onSyncNow}>
        {syncing ? t('sidebar.syncing') : t('sidebar.sync')}
      </button>
      <button class="settings-btn" onclick={onOpenSettings}>
        {t('sidebar.settings')}
      </button>
    </div>
  </div>
</aside>

<style>
  .sidebar {
    width: 230px;
    min-width: 195px;
    height: 100%;
    background: var(--bg-sidebar);
    border-right: 1px solid var(--border);
    display: flex;
    flex-direction: column;
    user-select: none;
  }

  @media (max-width: 820px) {
    .sidebar {
      width: 100%;
      min-width: 0;
      border-right: none;
    }
  }

  .brand {
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 14px 14px 8px;
    font-weight: 700;
    font-size: 15px;
  }

  .logo-dot {
    width: 10px;
    height: 10px;
    border-radius: 3px;
    background: var(--accent);
  }

  .smart-views {
    display: flex;
    flex-direction: column;
    gap: 1px;
    padding: 2px 6px 6px;
    border-bottom: 1px solid var(--border);
  }

  .nav-btn {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 6px 10px;
    border-radius: 6px;
    font-size: 13px;
    text-align: left;
  }

  .nav-btn:hover {
    background: var(--bg-hover);
  }

  .nav-btn.active {
    background: var(--bg-active);
    font-weight: 600;
  }

  .nav-btn.conflict-nav {
    color: var(--conflict-text);
  }

  .count {
    font-size: 11px;
    color: var(--text-muted);
  }

  .scroll-body {
    flex: 1;
    overflow-y: auto;
    padding-bottom: 10px;
  }

  .section-header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 10px 14px 4px;
    font-size: 11px;
    font-weight: 600;
    letter-spacing: 0.04em;
    text-transform: uppercase;
    color: var(--text-muted);
  }

  .tags-header {
    margin-top: 6px;
    border-top: 1px solid var(--border);
    padding-top: 10px;
  }

  .add-btn {
    width: 20px;
    height: 20px;
    border-radius: 4px;
    font-size: 15px;
    line-height: 1;
    color: var(--text-secondary);
  }

  .add-btn:hover {
    background: var(--bg-hover);
    color: var(--text-primary);
  }

  .tag-row {
    display: flex;
    align-items: center;
    height: 28px;
    padding: 0 6px 0 12px;
    margin: 1px 6px;
    border-radius: 6px;
  }

  .tag-row:hover {
    background: var(--bg-hover);
  }

  .tag-row.active {
    background: var(--bg-active);
    font-weight: 600;
  }

  .tag-label {
    display: flex;
    align-items: center;
    justify-content: space-between;
    flex: 1;
    min-width: 0;
    gap: 6px;
    text-align: left;
  }

  .tag-name {
    font-size: 12.5px;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .tag-actions {
    display: none;
    align-items: center;
    gap: 2px;
  }

  .tag-row:hover .tag-actions {
    display: flex;
  }

  .icon-btn {
    width: 18px;
    height: 18px;
    border-radius: 4px;
    font-size: 12px;
    color: var(--text-secondary);
  }

  .icon-btn:hover {
    background: var(--bg-app);
    color: var(--text-primary);
  }

  .icon-btn.danger:hover {
    color: var(--danger);
  }

  .sidebar-footer {
    border-top: 1px solid var(--border);
    padding: 10px 10px 12px;
    display: flex;
    flex-direction: column;
    gap: 8px;
  }

  .sync-status {
    font-size: 11px;
    color: var(--text-muted);
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
  }

  .footer-actions {
    display: flex;
    gap: 6px;
  }

  .sync-btn {
    flex: 1;
    padding: 6px 8px;
    border-radius: 6px;
    background: var(--accent);
    color: #ffffff;
    font-size: 12px;
    font-weight: 500;
  }

  .sync-btn:hover:not(:disabled) {
    background: var(--accent-hover);
  }

  .sync-btn:disabled {
    opacity: 0.65;
    cursor: default;
  }

  .settings-btn {
    padding: 6px 10px;
    border-radius: 6px;
    border: 1px solid var(--border);
    font-size: 12px;
    color: var(--text-secondary);
  }

  .settings-btn:hover {
    background: var(--bg-hover);
    color: var(--text-primary);
  }
</style>
