<script lang="ts">
  import FolderNode from './FolderNode.svelte';
  import type { FolderSummary, FolderTreeItem } from '../types';

  interface Props {
    folders: FolderSummary[];
    selectedFolderId: string | null;
    totalNoteCount: number;
    syncing: boolean;
    syncStatusText: string;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onSelectFolder: (id: string | null) => void;
    onCreateFolder: (parentId: string | null) => void;
    onRenameFolder: (node: FolderTreeItem) => void;
    onDeleteFolder: (node: FolderTreeItem) => void;
    onSyncNow: () => void;
    onOpenSettings: () => void;
  }

  let {
    folders,
    selectedFolderId,
    totalNoteCount,
    syncing,
    syncStatusText,
    t,
    onSelectFolder,
    onCreateFolder,
    onRenameFolder,
    onDeleteFolder,
    onSyncNow,
    onOpenSettings,
  }: Props = $props();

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

  <button
    class={['all-notes-btn', { active: selectedFolderId === null }]}
    onclick={() => onSelectFolder(null)}
  >
    <span>{t('sidebar.allNotes')}</span>
    <span class="count">{totalNoteCount}</span>
  </button>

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

  <div class="folder-scroll">
    {#each tree as node (node.id)}
      <FolderNode
        {node}
        depth={0}
        {selectedFolderId}
        {t}
        onSelect={(id) => onSelectFolder(id)}
        onCreateSub={(pid) => onCreateFolder(pid)}
        onRename={onRenameFolder}
        onDelete={onDeleteFolder}
      />
    {/each}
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
    width: 225px;
    min-width: 190px;
    height: 100%;
    background: var(--bg-sidebar);
    border-right: 1px solid var(--border);
    display: flex;
    flex-direction: column;
    user-select: none;
  }

  .brand {
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 14px 14px 10px;
    font-weight: 700;
    font-size: 15px;
  }

  .logo-dot {
    width: 10px;
    height: 10px;
    border-radius: 3px;
    background: var(--accent);
  }

  .all-notes-btn {
    display: flex;
    align-items: center;
    justify-content: space-between;
    margin: 2px 6px 8px;
    padding: 7px 12px;
    border-radius: 6px;
    font-size: 13px;
    text-align: left;
  }

  .all-notes-btn:hover {
    background: var(--bg-hover);
  }

  .all-notes-btn.active {
    background: var(--bg-active);
    font-weight: 600;
  }

  .count {
    font-size: 11px;
    color: var(--text-muted);
  }

  .section-header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 6px 14px 4px;
    font-size: 11px;
    font-weight: 600;
    letter-spacing: 0.04em;
    text-transform: uppercase;
    color: var(--text-muted);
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

  .folder-scroll {
    flex: 1;
    overflow-y: auto;
    padding-bottom: 8px;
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
