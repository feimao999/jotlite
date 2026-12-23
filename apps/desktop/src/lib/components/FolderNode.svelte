<script lang="ts">
  import Self from './FolderNode.svelte';
  import type { FolderTreeItem } from '../types';

  interface Props {
    node: FolderTreeItem;
    depth: number;
    selectedFolderId: string | null;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onSelect: (id: string) => void;
    onCreateSub: (parentId: string) => void;
    onRename: (node: FolderTreeItem) => void;
    onDelete: (node: FolderTreeItem) => void;
  }

  let { node, depth, selectedFolderId, t, onSelect, onCreateSub, onRename, onDelete }: Props =
    $props();
  let expanded = $state(true);
</script>

<div
  class={['folder-row', { active: selectedFolderId === node.id }]}
  style="padding-left: {10 + depth * 14}px"
>
  <button
    class={['chevron', { invisible: node.children.length === 0 }]}
    onclick={(e) => {
      e.stopPropagation();
      expanded = !expanded;
    }}
    aria-label="toggle"
  >
    {expanded ? '▾' : '▸'}
  </button>

  <button class="folder-label" onclick={() => onSelect(node.id)} title={node.title}>
    <span class="folder-name">{node.title}</span>
    <span class="count">{node.note_count}</span>
  </button>

  <div class="folder-actions">
    <button
      class="icon-btn"
      title={t('sidebar.newSubNotebook')}
      onclick={(e) => {
        e.stopPropagation();
        onCreateSub(node.id);
      }}
    >
      +
    </button>
    <button
      class="icon-btn"
      title={t('sidebar.renameNotebook')}
      onclick={(e) => {
        e.stopPropagation();
        onRename(node);
      }}
    >
      ✎
    </button>
    <button
      class="icon-btn danger"
      title={t('sidebar.deleteNotebook')}
      onclick={(e) => {
        e.stopPropagation();
        onDelete(node);
      }}
    >
      ×
    </button>
  </div>
</div>

{#if expanded && node.children.length > 0}
  {#each node.children as child (child.id)}
    <Self
      node={child}
      depth={depth + 1}
      {selectedFolderId}
      {t}
      {onSelect}
      {onCreateSub}
      {onRename}
      {onDelete}
    />
  {/each}
{/if}

<style>
  .folder-row {
    display: flex;
    align-items: center;
    gap: 2px;
    padding-right: 6px;
    height: 30px;
    border-radius: 6px;
    margin: 1px 6px;
    transition: background 0.12s ease;
  }

  .folder-row:hover {
    background: var(--bg-hover);
  }

  .folder-row.active {
    background: var(--bg-active);
    font-weight: 600;
  }

  .chevron {
    width: 16px;
    height: 16px;
    padding: 0;
    font-size: 11px;
    color: var(--text-muted);
    flex-shrink: 0;
  }

  .chevron.invisible {
    visibility: hidden;
  }

  .folder-label {
    display: flex;
    align-items: center;
    justify-content: space-between;
    flex: 1;
    min-width: 0;
    text-align: left;
    padding: 2px 4px;
    gap: 6px;
  }

  .folder-name {
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    font-size: 13px;
  }

  .count {
    font-size: 11px;
    color: var(--text-muted);
    flex-shrink: 0;
  }

  .folder-actions {
    display: none;
    align-items: center;
    gap: 2px;
  }

  .folder-row:hover .folder-actions {
    display: flex;
  }

  .icon-btn {
    width: 18px;
    height: 18px;
    border-radius: 4px;
    font-size: 12px;
    line-height: 1;
    color: var(--text-secondary);
    display: flex;
    align-items: center;
    justify-content: center;
  }

  .icon-btn:hover {
    background: var(--bg-app);
    color: var(--text-primary);
  }

  .icon-btn.danger:hover {
    color: var(--danger);
  }
</style>
