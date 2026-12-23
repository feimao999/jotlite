<script lang="ts">
  import Self from './FolderNode.svelte';
  import Icon from './Icon.svelte';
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
    onContextMenu?: (e: MouseEvent, node: FolderTreeItem) => void;
  }

  let {
    node,
    depth,
    selectedFolderId,
    t,
    onSelect,
    onCreateSub,
    onRename,
    onDelete,
    onContextMenu,
  }: Props = $props();
  let expanded = $state(true);
</script>

<!-- svelte-ignore a11y_no_static_element_interactions -->
<div
  class={['folder-row', { selected: selectedFolderId === node.id }]}
  style="padding-left: {12 + depth * 16}px"
  oncontextmenu={(e) => {
    if (!onContextMenu) return;
    e.preventDefault();
    onContextMenu(e, node);
  }}
>
  <button
    type="button"
    class={['chevron-btn', { invisible: node.children.length === 0 }]}
    onclick={(e) => {
      e.stopPropagation();
      expanded = !expanded;
    }}
    aria-label={expanded ? 'Collapse' : 'Expand'}
    tabindex={node.children.length === 0 ? -1 : 0}
  >
    <Icon name={expanded ? 'chevron-down' : 'chevron-right'} size={12} />
  </button>

  <button
    type="button"
    class="folder-label"
    onclick={() => onSelect(node.id)}
    title={node.title}
  >
    <span class="folder-name">{node.title}</span>
    {#if node.note_count > 0}
      <span class="count">{node.note_count}</span>
    {/if}
  </button>

  <div class="folder-actions">
    <button
      type="button"
      class="icon-btn"
      title={t('sidebar.newSubNotebook')}
      aria-label={t('sidebar.newSubNotebook')}
      onclick={(e) => {
        e.stopPropagation();
        onCreateSub(node.id);
      }}
    >
      <Icon name="plus" size={12} />
    </button>
    <button
      type="button"
      class="icon-btn"
      title={t('sidebar.renameNotebook')}
      aria-label={t('sidebar.renameNotebook')}
      onclick={(e) => {
        e.stopPropagation();
        onRename(node);
      }}
    >
      <Icon name="edit" size={12} />
    </button>
    <button
      type="button"
      class="icon-btn danger"
      title={t('sidebar.deleteNotebook')}
      aria-label={t('sidebar.deleteNotebook')}
      onclick={(e) => {
        e.stopPropagation();
        onDelete(node);
      }}
    >
      <Icon name="trash" size={12} />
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
      {onContextMenu}
    />
  {/each}
{/if}

<style>
  .folder-row {
    display: flex;
    align-items: center;
    height: 30px;
    padding-right: 8px;
    color: var(--j-color-2);
    transition: background-color 0.1s ease;
  }

  .folder-row:not(.selected):hover {
    background-color: var(--j-hover-2);
  }

  .folder-row.selected {
    background-color: var(--j-selected-2);
  }

  .chevron-btn {
    width: 18px;
    height: 22px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-2-faded);
    flex-shrink: 0;
    padding: 0;
  }

  .chevron-btn:hover {
    color: var(--j-color-2);
  }

  .chevron-btn.invisible {
    visibility: hidden;
  }

  .folder-label {
    display: flex;
    align-items: center;
    flex: 1;
    min-width: 0;
    height: 100%;
    padding: 0 4px 0 2px;
    gap: 6px;
    text-align: left;
    color: var(--j-color-2);
    opacity: 0.84;
  }

  .folder-row.selected .folder-label,
  .folder-row:hover .folder-label {
    opacity: 1;
  }

  .folder-name {
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    font-size: 13px;
  }

  .count {
    font-size: 11.5px;
    color: var(--j-color-2-faded);
    font-variant-numeric: tabular-nums;
    flex-shrink: 0;
    margin-left: 2px;
  }

  .folder-actions {
    display: none;
    align-items: center;
    gap: 2px;
    flex-shrink: 0;
  }

  .folder-row:hover .folder-actions,
  .folder-row:focus-within .folder-actions {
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
</style>
