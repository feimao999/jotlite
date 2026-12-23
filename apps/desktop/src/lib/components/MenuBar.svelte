<script lang="ts">
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';
  import type { AppSettings, EditorMode } from '../types';
  import type { EditorFormatAction } from './EditorToolbar.svelte';

  export interface MenuItemDef {
    kind: 'item' | 'separator';
    label?: string;
    shortcut?: string;
    checked?: boolean;
    disabled?: boolean;
    danger?: boolean;
    action?: () => void;
  }

  export interface MenuGroupDef {
    id: string;
    label: string;
    items: MenuItemDef[];
  }

  interface Props {
    hasActiveNote: boolean;
    activeNoteIsTodo: boolean;
    showSidebar: boolean;
    showNoteList: boolean;
    editorMode: EditorMode;
    listDensity: 'compact' | 'detailed';
    theme: AppSettings['theme'];
    t: (key: string, vars?: Record<string, string | number>) => string;
    onNewNote: () => void;
    onNewTodo: () => void;
    onNewNotebook: () => void;
    onImportJex: () => void;
    onImportJoplinDb: () => void;
    onExportAll: () => void;
    onExportNote: () => void;
    onSyncNow: () => void;
    onFormat: (action: EditorFormatAction) => void;
    onAttachFile: () => void;
    onOpenFind: () => void;
    onFocusSearch: () => void;
    onToggleSidebar: () => void;
    onToggleNoteList: () => void;
    onCycleLayout: () => void;
    onSetEditorMode: (mode: EditorMode) => void;
    onSetListDensity: (density: 'compact' | 'detailed') => void;
    onSetTheme: (theme: AppSettings['theme']) => void;
    onToggleTodo: () => void;
    onToggleExternalEditor: () => void;
    onCopyMarkdownLink: () => void;
    onOpenProperties: () => void;
    onOpenShare: () => void;
    onOpenHistory: () => void;
    onDeleteNote: () => void;
    onOpenSettings: () => void;
    onShowShortcuts: () => void;
    onShowAbout: () => void;
  }

  let {
    hasActiveNote,
    activeNoteIsTodo,
    showSidebar,
    showNoteList,
    editorMode,
    listDensity,
    theme,
    t,
    onNewNote,
    onNewTodo,
    onNewNotebook,
    onImportJex,
    onImportJoplinDb,
    onExportAll,
    onExportNote,
    onSyncNow,
    onFormat,
    onAttachFile,
    onOpenFind,
    onFocusSearch,
    onToggleSidebar,
    onToggleNoteList,
    onCycleLayout,
    onSetEditorMode,
    onSetListDensity,
    onSetTheme,
    onToggleTodo,
    onToggleExternalEditor,
    onCopyMarkdownLink,
    onOpenProperties,
    onOpenShare,
    onOpenHistory,
    onDeleteNote,
    onOpenSettings,
    onShowShortcuts,
    onShowAbout,
  }: Props = $props();

  let barEl: HTMLDivElement | undefined = $state();
  let openMenuId = $state<string | null>(null);
  let activeTriggerIdx = $state(0);

  let menus = $derived<MenuGroupDef[]>([
    {
      id: 'file',
      label: t('menu.file'),
      items: [
        { kind: 'item', label: t('list.newNote'), shortcut: 'Ctrl+N', action: onNewNote },
        { kind: 'item', label: t('list.newTodoShort'), shortcut: 'Ctrl+T', action: onNewTodo },
        { kind: 'item', label: t('sidebar.newNotebook'), action: onNewNotebook },
        { kind: 'separator' },
        { kind: 'item', label: t('settings.importJex'), action: onImportJex },
        { kind: 'item', label: t('settings.importJoplinDb'), action: onImportJoplinDb },
        { kind: 'separator' },
        {
          kind: 'item',
          label: t('editor.exportNote'),
          disabled: !hasActiveNote,
          action: onExportNote,
        },
        { kind: 'item', label: t('settings.exportMarkdown'), action: onExportAll },
        { kind: 'separator' },
        { kind: 'item', label: t('sidebar.sync'), shortcut: 'Ctrl+Shift+S', action: onSyncNow },
      ],
    },
    {
      id: 'edit',
      label: t('menu.edit'),
      items: [
        {
          kind: 'item',
          label: t('wysiwyg.undo'),
          shortcut: 'Ctrl+Z',
          disabled: !hasActiveNote,
          action: () => onFormat('undo'),
        },
        {
          kind: 'item',
          label: t('wysiwyg.redo'),
          shortcut: 'Ctrl+Y',
          disabled: !hasActiveNote,
          action: () => onFormat('redo'),
        },
        { kind: 'separator' },
        {
          kind: 'item',
          label: t('wysiwyg.bold'),
          shortcut: 'Ctrl+B',
          disabled: !hasActiveNote,
          action: () => onFormat('bold'),
        },
        {
          kind: 'item',
          label: t('wysiwyg.italic'),
          shortcut: 'Ctrl+I',
          disabled: !hasActiveNote,
          action: () => onFormat('italic'),
        },
        {
          kind: 'item',
          label: t('editor.underline'),
          shortcut: 'Ctrl+U',
          disabled: !hasActiveNote,
          action: () => onFormat('underline'),
        },
        {
          kind: 'item',
          label: t('editor.highlight'),
          disabled: !hasActiveNote,
          action: () => onFormat('highlight'),
        },
        {
          kind: 'item',
          label: t('wysiwyg.link'),
          shortcut: 'Ctrl+K',
          disabled: !hasActiveNote,
          action: () => onFormat('link'),
        },
        {
          kind: 'item',
          label: t('wysiwyg.codeBlock'),
          disabled: !hasActiveNote,
          action: () => onFormat('codeBlock'),
        },
        {
          kind: 'item',
          label: t('editor.mathInline'),
          disabled: !hasActiveNote,
          action: () => onFormat('mathInline'),
        },
        {
          kind: 'item',
          label: t('editor.insertToc'),
          disabled: !hasActiveNote,
          action: () => onFormat('toc'),
        },
        {
          kind: 'item',
          label: t('editor.attachFile'),
          disabled: !hasActiveNote,
          action: onAttachFile,
        },
        {
          kind: 'item',
          label: t('editor.insertDateTime'),
          disabled: !hasActiveNote,
          action: () => onFormat('dateTime'),
        },
        { kind: 'separator' },
        {
          kind: 'item',
          label: t('editor.findInNote'),
          shortcut: 'Ctrl+F',
          disabled: !hasActiveNote,
          action: onOpenFind,
        },
        {
          kind: 'item',
          label: t('menu.searchAllNotes'),
          shortcut: 'F6',
          action: onFocusSearch,
        },
      ],
    },
    {
      id: 'view',
      label: t('menu.view'),
      items: [
        {
          kind: 'item',
          label: t('menu.toggleSidebar'),
          shortcut: 'F10',
          checked: showSidebar,
          action: onToggleSidebar,
        },
        {
          kind: 'item',
          label: t('menu.toggleNoteList'),
          shortcut: 'F11',
          checked: showNoteList,
          action: onToggleNoteList,
        },
        {
          kind: 'item',
          label: t('menu.toggleEditorLayout'),
          shortcut: 'Ctrl+L',
          action: onCycleLayout,
        },
        { kind: 'separator' },
        {
          kind: 'item',
          label: t('menu.layoutSplit'),
          checked: editorMode === 'split',
          action: () => onSetEditorMode('split'),
        },
        {
          kind: 'item',
          label: t('menu.layoutEdit'),
          checked: editorMode === 'edit',
          action: () => onSetEditorMode('edit'),
        },
        {
          kind: 'item',
          label: t('menu.layoutPreview'),
          checked: editorMode === 'preview',
          action: () => onSetEditorMode('preview'),
        },
        {
          kind: 'item',
          label: t('menu.layoutWysiwyg'),
          checked: editorMode === 'wysiwyg',
          action: () => onSetEditorMode('wysiwyg'),
        },
        { kind: 'separator' },
        {
          kind: 'item',
          label: t('menu.listDensityCompact'),
          checked: listDensity === 'compact',
          action: () => onSetListDensity('compact'),
        },
        {
          kind: 'item',
          label: t('menu.listDensityDetailed'),
          checked: listDensity === 'detailed',
          action: () => onSetListDensity('detailed'),
        },
        { kind: 'separator' },
        {
          kind: 'item',
          label: t('settings.theme.light'),
          checked: theme === 'light',
          action: () => onSetTheme('light'),
        },
        {
          kind: 'item',
          label: t('settings.theme.dark'),
          checked: theme === 'dark',
          action: () => onSetTheme('dark'),
        },
        {
          kind: 'item',
          label: t('settings.theme.system'),
          checked: theme === 'system',
          action: () => onSetTheme('system'),
        },
      ],
    },
    {
      id: 'note',
      label: t('menu.note'),
      items: [
        {
          kind: 'item',
          label: t('editor.toggleTodo'),
          checked: activeNoteIsTodo,
          disabled: !hasActiveNote,
          action: onToggleTodo,
        },
        {
          kind: 'item',
          label: t('editor.externalEditor'),
          shortcut: 'Ctrl+E',
          disabled: !hasActiveNote,
          action: onToggleExternalEditor,
        },
        {
          kind: 'item',
          label: t('properties.copyMarkdownLink'),
          disabled: !hasActiveNote,
          action: onCopyMarkdownLink,
        },
        {
          kind: 'item',
          label: t('properties.title'),
          shortcut: 'Ctrl+Shift+I',
          disabled: !hasActiveNote,
          action: onOpenProperties,
        },
        { kind: 'separator' },
        {
          kind: 'item',
          label: t('editor.history'),
          disabled: !hasActiveNote,
          action: onOpenHistory,
        },
        {
          kind: 'item',
          label: t('editor.share'),
          disabled: !hasActiveNote,
          action: onOpenShare,
        },
        { kind: 'separator' },
        {
          kind: 'item',
          label: t('editor.deleteNote'),
          disabled: !hasActiveNote,
          danger: true,
          action: onDeleteNote,
        },
      ],
    },
    {
      id: 'tools',
      label: t('menu.tools'),
      items: [
        { kind: 'item', label: t('sidebar.sync'), shortcut: 'Ctrl+Shift+S', action: onSyncNow },
        { kind: 'separator' },
        { kind: 'item', label: t('menu.options'), shortcut: 'Ctrl+,', action: onOpenSettings },
      ],
    },
    {
      id: 'help',
      label: t('menu.help'),
      items: [
        { kind: 'item', label: t('menu.shortcuts'), action: onShowShortcuts },
        { kind: 'item', label: t('menu.about'), action: onShowAbout },
      ],
    },
  ]);

  function closeMenus() {
    openMenuId = null;
  }

  function runItem(item: MenuItemDef) {
    if (item.disabled || !item.action) return;
    closeMenus();
    item.action();
  }

  function handleTriggerKeydown(e: KeyboardEvent, idx: number, menuId: string) {
    if (!barEl) return;
    const triggers = Array.from(barEl.querySelectorAll<HTMLButtonElement>('.menubar-trigger'));
    if (e.key === 'ArrowRight' || e.key === 'ArrowLeft') {
      e.preventDefault();
      const delta = e.key === 'ArrowRight' ? 1 : -1;
      const next = (idx + delta + triggers.length) % triggers.length;
      activeTriggerIdx = next;
      triggers[next].focus();
      if (openMenuId !== null) {
        openMenuId = menus[next].id;
      }
    } else if (e.key === 'ArrowDown') {
      e.preventDefault();
      openMenuId = menuId;
      queueMicrotask(() => {
        const first = barEl?.querySelector<HTMLButtonElement>(
          `.menu-dropdown[data-menu="${menuId}"] button:not(:disabled)`,
        );
        first?.focus();
      });
    } else if (e.key === 'Escape') {
      closeMenus();
    }
  }

  function handleDropdownKeydown(e: KeyboardEvent, menuIdx: number) {
    if (!barEl) return;
    const container = e.currentTarget as HTMLElement;
    const items = Array.from(container.querySelectorAll<HTMLButtonElement>('button:not(:disabled)'));
    const current = items.indexOf(document.activeElement as HTMLButtonElement);
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      e.preventDefault();
      if (items.length === 0) return;
      const next =
        e.key === 'ArrowDown'
          ? (current + 1) % items.length
          : (current - 1 + items.length) % items.length;
      items[next].focus();
    } else if (e.key === 'Home' && items.length > 0) {
      e.preventDefault();
      items[0].focus();
    } else if (e.key === 'End' && items.length > 0) {
      e.preventDefault();
      items[items.length - 1].focus();
    } else if (e.key === 'ArrowRight' || e.key === 'ArrowLeft') {
      e.preventDefault();
      const triggers = Array.from(barEl.querySelectorAll<HTMLButtonElement>('.menubar-trigger'));
      const delta = e.key === 'ArrowRight' ? 1 : -1;
      const next = (menuIdx + delta + triggers.length) % triggers.length;
      activeTriggerIdx = next;
      openMenuId = menus[next].id;
      triggers[next].focus();
    } else if (e.key === 'Escape' || e.key === 'Tab') {
      closeMenus();
      if (e.key === 'Escape') {
        const triggers = Array.from(barEl.querySelectorAll<HTMLButtonElement>('.menubar-trigger'));
        triggers[menuIdx]?.focus();
      }
    }
  }

  onMount(() => {
    const onPointerDown = (e: PointerEvent) => {
      if (openMenuId && barEl && !barEl.contains(e.target as Node)) {
        closeMenus();
      }
    };
    const onWindowBlur = () => closeMenus();
    document.addEventListener('pointerdown', onPointerDown);
    window.addEventListener('blur', onWindowBlur);
    return () => {
      document.removeEventListener('pointerdown', onPointerDown);
      window.removeEventListener('blur', onWindowBlur);
    };
  });
</script>

<div bind:this={barEl} class="menubar" role="menubar" aria-label="Application menu">
  {#each menus as menu, idx (menu.id)}
    <div class="menubar-slot">
      <button
        type="button"
        class={['menubar-trigger', { open: openMenuId === menu.id }]}
        role="menuitem"
        aria-haspopup="menu"
        aria-expanded={openMenuId === menu.id}
        tabindex={idx === activeTriggerIdx ? 0 : -1}
        onclick={() => {
          activeTriggerIdx = idx;
          openMenuId = openMenuId === menu.id ? null : menu.id;
        }}
        onpointerenter={() => {
          if (openMenuId !== null && openMenuId !== menu.id) {
            activeTriggerIdx = idx;
            openMenuId = menu.id;
          }
        }}
        onkeydown={(e) => handleTriggerKeydown(e, idx, menu.id)}
      >
        {menu.label}
      </button>

      {#if openMenuId === menu.id}
        <div
          class="menu-dropdown"
          role="menu"
          data-menu={menu.id}
          aria-label={menu.label}
          tabindex="-1"
          onkeydown={(e) => handleDropdownKeydown(e, idx)}
        >
          {#each menu.items as item, itemIdx (itemIdx)}
            {#if item.kind === 'separator'}
              <div class="menu-sep" role="separator"></div>
            {:else}
              <button
                type="button"
                class={['menu-item', { danger: item.danger }]}
                role={item.checked !== undefined ? 'menuitemcheckbox' : 'menuitem'}
                aria-checked={item.checked}
                disabled={item.disabled}
                onclick={() => runItem(item)}
              >
                <span class="menu-check">
                  {#if item.checked}
                    <Icon name="check" size={12} />
                  {/if}
                </span>
                <span class="menu-label">{item.label}</span>
                {#if item.shortcut}
                  <span class="menu-shortcut">{item.shortcut}</span>
                {/if}
              </button>
            {/if}
          {/each}
        </div>
      {/if}
    </div>
  {/each}
</div>

<style>
  .menubar {
    display: flex;
    align-items: center;
    height: 28px;
    padding: 0 4px;
    background: var(--j-header-bg);
    border-bottom: 1px solid var(--j-divider);
    user-select: none;
    flex-shrink: 0;
    position: relative;
    z-index: 40;
  }

  .menubar-slot {
    position: relative;
    height: 100%;
    display: flex;
    align-items: center;
  }

  .menubar-trigger {
    height: 22px;
    padding: 0 9px;
    border-radius: 3px;
    font-size: 12.5px;
    color: var(--j-color-1);
    display: inline-flex;
    align-items: center;
  }

  .menubar-trigger:hover,
  .menubar-trigger.open {
    background: var(--j-hover-3);
    color: var(--j-color-1);
  }

  .menu-dropdown {
    position: absolute;
    top: 100%;
    left: 0;
    min-width: 224px;
    padding: 4px 0;
    background: var(--j-bg-1);
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    box-shadow: var(--shadow-popover);
    z-index: 60;
    display: flex;
    flex-direction: column;
  }

  .menu-sep {
    height: 1px;
    background: var(--j-divider);
    margin: 4px 0;
  }

  .menu-item {
    display: flex;
    align-items: center;
    gap: 8px;
    width: 100%;
    height: 28px;
    padding: 0 12px 0 8px;
    text-align: left;
    font-size: 12.5px;
    color: var(--j-color-1);
  }

  .menu-item:hover:not(:disabled),
  .menu-item:focus-visible:not(:disabled) {
    background: var(--j-hover-3);
    outline: none;
  }

  .menu-item:disabled {
    opacity: 0.4;
  }

  .menu-item.danger {
    color: var(--j-danger);
  }

  .menu-check {
    width: 14px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-4);
    flex-shrink: 0;
  }

  .menu-label {
    flex: 1;
    white-space: nowrap;
  }

  .menu-shortcut {
    font-size: 11px;
    color: var(--j-color-faded);
    margin-left: 16px;
    font-variant-numeric: tabular-nums;
  }
</style>
