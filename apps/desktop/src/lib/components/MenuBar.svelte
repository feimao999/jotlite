<script lang="ts">
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';
  import { getEffectiveAccelerator } from '../keymap';
  import type { AppSettings, EditorMode, ThemeId } from '../types';
  import type { EditorFormatAction } from './EditorToolbar.svelte';

  export interface MenuItemDef {
    kind: 'item' | 'separator';
    label?: string;
    shortcut?: string;
    checked?: boolean;
    disabled?: boolean;
    danger?: boolean;
    action?: () => void;
    submenu?: MenuItemDef[];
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
    themeAutoDetect: boolean;
    customKeymaps: Record<string, string>;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onNewNote: () => void;
    onNewTodo: () => void;
    onNewNotebook: () => void;
    onImportFormat: (format: string) => void;
    onExportAllFormat: (format: string) => void;
    onExportNoteFormat: (format: string) => void;
    onPrintPdf: () => void;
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
    onSetTheme: (theme: ThemeId | 'system') => void;
    onToggleTodo: () => void;
    onToggleExternalEditor: () => void;
    onCopyMarkdownLink: () => void;
    onOpenProperties: () => void;
    onOpenShare: () => void;
    onOpenHistory: () => void;
    onDeleteNote: () => void;
    onOpenAttachments: () => void;
    onOpenSyncStatus: () => void;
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
    themeAutoDetect,
    customKeymaps,
    t,
    onNewNote,
    onNewTodo,
    onNewNotebook,
    onImportFormat,
    onExportAllFormat,
    onExportNoteFormat,
    onPrintPdf,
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
    onOpenAttachments,
    onOpenSyncStatus,
    onOpenSettings,
    onShowShortcuts,
    onShowAbout,
  }: Props = $props();

  let barEl: HTMLDivElement | undefined = $state();
  let openMenuId = $state<string | null>(null);
  let openSubmenuIdx = $state<number | null>(null);
  let activeTriggerIdx = $state(0);

  function sc(actionId: string): string | undefined {
    const val = getEffectiveAccelerator(actionId, customKeymaps);
    return val || undefined;
  }

  let menus = $derived<MenuGroupDef[]>([
    {
      id: 'file',
      label: t('menu.file'),
      items: [
        { kind: 'item', label: t('list.newNote'), shortcut: sc('newNote'), action: onNewNote },
        { kind: 'item', label: t('list.newTodoShort'), shortcut: sc('newTodo'), action: onNewTodo },
        { kind: 'item', label: t('sidebar.newNotebook'), shortcut: sc('newNotebook'), action: onNewNotebook },
        { kind: 'separator' },
        {
          kind: 'item',
          label: t('menu.import'),
          submenu: [
            { kind: 'item', label: t('import.jex'), action: () => onImportFormat('jex') },
            { kind: 'item', label: t('import.raw'), action: () => onImportFormat('raw') },
            { kind: 'separator' },
            { kind: 'item', label: t('import.mdFile'), action: () => onImportFormat('md_file') },
            { kind: 'item', label: t('import.mdDir'), action: () => onImportFormat('md_dir') },
            { kind: 'item', label: t('import.mdFmFile'), action: () => onImportFormat('md_fm_file') },
            { kind: 'item', label: t('import.mdFmDir'), action: () => onImportFormat('md_fm_dir') },
            { kind: 'item', label: t('import.obsidian'), action: () => onImportFormat('obsidian') },
            { kind: 'separator' },
            { kind: 'item', label: t('import.enexMd'), action: () => onImportFormat('enex_md') },
            { kind: 'item', label: t('import.enexMdDir'), action: () => onImportFormat('enex_md_dir') },
            { kind: 'item', label: t('import.enexHtml'), action: () => onImportFormat('enex_html') },
            { kind: 'item', label: t('import.enexHtmlDir'), action: () => onImportFormat('enex_html_dir') },
            { kind: 'separator' },
            { kind: 'item', label: t('import.htmlFile'), action: () => onImportFormat('html_file') },
            { kind: 'item', label: t('import.htmlDir'), action: () => onImportFormat('html_dir') },
            { kind: 'item', label: t('import.txtFile'), action: () => onImportFormat('txt_file') },
            { kind: 'item', label: t('import.txtDir'), action: () => onImportFormat('txt_dir') },
            { kind: 'separator' },
            { kind: 'item', label: t('settings.importJoplinDb'), action: () => onImportFormat('joplin_db') },
          ],
        },
        {
          kind: 'item',
          label: t('menu.exportAll'),
          submenu: [
            { kind: 'item', label: t('export.jex'), action: () => onExportAllFormat('jex') },
            { kind: 'item', label: t('export.raw'), action: () => onExportAllFormat('raw') },
            { kind: 'separator' },
            { kind: 'item', label: t('export.md'), action: () => onExportAllFormat('md') },
            { kind: 'item', label: t('export.mdFm'), action: () => onExportAllFormat('md_fm') },
            { kind: 'item', label: t('export.htmlDir'), action: () => onExportAllFormat('html_dir') },
          ],
        },
        {
          kind: 'item',
          label: t('menu.exportNote'),
          disabled: !hasActiveNote,
          submenu: [
            { kind: 'item', label: t('export.pdf'), action: onPrintPdf },
            { kind: 'item', label: t('export.htmlFile'), action: () => onExportNoteFormat('html_file') },
            { kind: 'item', label: t('export.mdSingle'), action: () => onExportNoteFormat('md') },
            { kind: 'item', label: t('export.mdFmSingle'), action: () => onExportNoteFormat('md_fm') },
            { kind: 'item', label: t('export.jexSingle'), action: () => onExportNoteFormat('jex') },
          ],
        },
        { kind: 'separator' },
        {
          kind: 'item',
          label: t('menu.printPdf'),
          shortcut: sc('printPdf'),
          disabled: !hasActiveNote,
          action: onPrintPdf,
        },
        { kind: 'item', label: t('sidebar.sync'), shortcut: sc('syncNow'), action: onSyncNow },
      ],
    },
    {
      id: 'edit',
      label: t('menu.edit'),
      items: [
        { kind: 'item', label: t('wysiwyg.undo'), shortcut: 'Ctrl+Z', disabled: !hasActiveNote, action: () => onFormat('undo') },
        { kind: 'item', label: t('wysiwyg.redo'), shortcut: 'Ctrl+Y', disabled: !hasActiveNote, action: () => onFormat('redo') },
        { kind: 'separator' },
        { kind: 'item', label: t('wysiwyg.bold'), shortcut: sc('bold'), disabled: !hasActiveNote, action: () => onFormat('bold') },
        { kind: 'item', label: t('wysiwyg.italic'), shortcut: sc('italic'), disabled: !hasActiveNote, action: () => onFormat('italic') },
        { kind: 'item', label: t('editor.underline'), shortcut: sc('underline'), disabled: !hasActiveNote, action: () => onFormat('underline') },
        { kind: 'item', label: t('editor.highlight'), disabled: !hasActiveNote, action: () => onFormat('highlight') },
        { kind: 'item', label: t('wysiwyg.link'), shortcut: sc('link'), disabled: !hasActiveNote, action: () => onFormat('link') },
        { kind: 'item', label: t('wysiwyg.codeBlock'), disabled: !hasActiveNote, action: () => onFormat('codeBlock') },
        { kind: 'item', label: t('editor.mathInline'), disabled: !hasActiveNote, action: () => onFormat('mathInline') },
        { kind: 'item', label: t('editor.insertToc'), disabled: !hasActiveNote, action: () => onFormat('toc') },
        { kind: 'item', label: t('editor.attachFile'), disabled: !hasActiveNote, action: onAttachFile },
        { kind: 'item', label: t('editor.insertDateTime'), disabled: !hasActiveNote, action: () => onFormat('dateTime') },
        { kind: 'separator' },
        { kind: 'item', label: t('editor.findInNote'), shortcut: sc('findInNote'), disabled: !hasActiveNote, action: onOpenFind },
        { kind: 'item', label: t('menu.searchAllNotes'), shortcut: sc('searchAllNotes'), action: onFocusSearch },
      ],
    },
    {
      id: 'view',
      label: t('menu.view'),
      items: [
        { kind: 'item', label: t('menu.toggleSidebar'), shortcut: sc('toggleSidebar'), checked: showSidebar, action: onToggleSidebar },
        { kind: 'item', label: t('menu.toggleNoteList'), shortcut: sc('toggleNoteList'), checked: showNoteList, action: onToggleNoteList },
        { kind: 'item', label: t('menu.toggleEditorLayout'), shortcut: sc('cycleLayout'), action: onCycleLayout },
        { kind: 'separator' },
        { kind: 'item', label: t('menu.layoutSplit'), checked: editorMode === 'split', action: () => onSetEditorMode('split') },
        { kind: 'item', label: t('menu.layoutEdit'), checked: editorMode === 'edit', action: () => onSetEditorMode('edit') },
        { kind: 'item', label: t('menu.layoutPreview'), checked: editorMode === 'preview', action: () => onSetEditorMode('preview') },
        { kind: 'item', label: t('menu.layoutWysiwyg'), checked: editorMode === 'wysiwyg', action: () => onSetEditorMode('wysiwyg') },
        { kind: 'separator' },
        { kind: 'item', label: t('menu.listDensityCompact'), checked: listDensity === 'compact', action: () => onSetListDensity('compact') },
        { kind: 'item', label: t('menu.listDensityDetailed'), checked: listDensity === 'detailed', action: () => onSetListDensity('detailed') },
        { kind: 'separator' },
        {
          kind: 'item',
          label: t('settings.theme'),
          submenu: [
            { kind: 'item', label: t('settings.theme.system'), checked: themeAutoDetect, action: () => onSetTheme('system') },
            { kind: 'separator' },
            { kind: 'item', label: t('settings.theme.light'), checked: !themeAutoDetect && theme === 'light', action: () => onSetTheme('light') },
            { kind: 'item', label: t('settings.theme.dark'), checked: !themeAutoDetect && theme === 'dark', action: () => onSetTheme('dark') },
            { kind: 'item', label: t('settings.theme.dracula'), checked: !themeAutoDetect && theme === 'dracula', action: () => onSetTheme('dracula') },
            { kind: 'item', label: t('settings.theme.solarizedLight'), checked: !themeAutoDetect && theme === 'solarized-light', action: () => onSetTheme('solarized-light') },
            { kind: 'item', label: t('settings.theme.solarizedDark'), checked: !themeAutoDetect && theme === 'solarized-dark', action: () => onSetTheme('solarized-dark') },
            { kind: 'item', label: t('settings.theme.nord'), checked: !themeAutoDetect && theme === 'nord', action: () => onSetTheme('nord') },
            { kind: 'item', label: t('settings.theme.aritimDark'), checked: !themeAutoDetect && theme === 'aritim-dark', action: () => onSetTheme('aritim-dark') },
            { kind: 'item', label: t('settings.theme.oledDark'), checked: !themeAutoDetect && theme === 'oled-dark', action: () => onSetTheme('oled-dark') },
          ],
        },
      ],
    },
    {
      id: 'note',
      label: t('menu.note'),
      items: [
        { kind: 'item', label: t('editor.toggleTodo'), checked: activeNoteIsTodo, disabled: !hasActiveNote, action: onToggleTodo },
        { kind: 'item', label: t('editor.externalEditor'), shortcut: sc('externalEditor'), disabled: !hasActiveNote, action: onToggleExternalEditor },
        { kind: 'item', label: t('properties.copyMarkdownLink'), disabled: !hasActiveNote, action: onCopyMarkdownLink },
        { kind: 'item', label: t('properties.title'), shortcut: sc('noteProperties'), disabled: !hasActiveNote, action: onOpenProperties },
        { kind: 'separator' },
        { kind: 'item', label: t('editor.history'), shortcut: sc('noteHistory'), disabled: !hasActiveNote, action: onOpenHistory },
        { kind: 'item', label: t('editor.share'), shortcut: sc('shareNote'), disabled: !hasActiveNote, action: onOpenShare },
        { kind: 'separator' },
        { kind: 'item', label: t('editor.deleteNote'), disabled: !hasActiveNote, danger: true, action: onDeleteNote },
      ],
    },
    {
      id: 'tools',
      label: t('menu.tools'),
      items: [
        { kind: 'item', label: t('menu.options'), shortcut: sc('openSettings'), action: onOpenSettings },
        { kind: 'separator' },
        { kind: 'item', label: t('menu.attachments'), shortcut: sc('openAttachments'), action: onOpenAttachments },
        { kind: 'item', label: t('menu.syncStatus'), shortcut: sc('openSyncStatus'), action: onOpenSyncStatus },
        { kind: 'separator' },
        { kind: 'item', label: t('sidebar.sync'), shortcut: sc('syncNow'), action: onSyncNow },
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
    openSubmenuIdx = null;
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
        openSubmenuIdx = null;
      }
    } else if (e.key === 'ArrowDown') {
      e.preventDefault();
      openMenuId = menuId;
      openSubmenuIdx = null;
      queueMicrotask(() => {
        const first = barEl?.querySelector<HTMLButtonElement>(
          `.menu-dropdown[data-menu="${menuId}"] > .menu-item:not(:disabled), .menu-dropdown[data-menu="${menuId}"] > .submenu-slot > .menu-item:not(:disabled)`,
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
    const items = Array.from(
      container.querySelectorAll<HTMLButtonElement>(':scope > button:not(:disabled), :scope > .submenu-slot > button:not(:disabled)'),
    );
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
      if (e.key === 'ArrowRight') {
        const activeBtn = document.activeElement as HTMLButtonElement | null;
        const subIdxAttr = activeBtn?.dataset.submenuIdx;
        if (subIdxAttr !== undefined) {
          e.preventDefault();
          openSubmenuIdx = Number(subIdxAttr);
          queueMicrotask(() => {
            const firstSub = activeBtn?.parentElement?.querySelector<HTMLButtonElement>('.submenu-dropdown button:not(:disabled)');
            firstSub?.focus();
          });
          return;
        }
      }
      e.preventDefault();
      const triggers = Array.from(barEl.querySelectorAll<HTMLButtonElement>('.menubar-trigger'));
      const delta = e.key === 'ArrowRight' ? 1 : -1;
      const next = (menuIdx + delta + triggers.length) % triggers.length;
      activeTriggerIdx = next;
      openMenuId = menus[next].id;
      openSubmenuIdx = null;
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
          openSubmenuIdx = null;
          openMenuId = openMenuId === menu.id ? null : menu.id;
        }}
        onpointerenter={() => {
          if (openMenuId !== null && openMenuId !== menu.id) {
            activeTriggerIdx = idx;
            openSubmenuIdx = null;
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
            {:else if item.submenu}
              <div
                class="submenu-slot"
                role="none"
                onpointerenter={() => {
                  if (!item.disabled) openSubmenuIdx = itemIdx;
                }}
              >
                <button
                  type="button"
                  class={['menu-item', { open: openSubmenuIdx === itemIdx }]}
                  role="menuitem"
                  aria-haspopup="menu"
                  aria-expanded={openSubmenuIdx === itemIdx}
                  data-submenu-idx={itemIdx}
                  disabled={item.disabled}
                  onclick={() => {
                    if (!item.disabled) {
                      openSubmenuIdx = openSubmenuIdx === itemIdx ? null : itemIdx;
                    }
                  }}
                >
                  <span class="menu-check"></span>
                  <span class="menu-label">{item.label}</span>
                  <span class="submenu-arrow"><Icon name="chevron-right" size={12} /></span>
                </button>

                {#if openSubmenuIdx === itemIdx && !item.disabled}
                  <div
                    class="submenu-dropdown"
                    role="menu"
                    aria-label={item.label}
                    tabindex="-1"
                    onkeydown={(e) => {
                      if (e.key === 'ArrowLeft' || e.key === 'Escape') {
                        e.stopPropagation();
                        e.preventDefault();
                        openSubmenuIdx = null;
                        const parentBtn = (e.currentTarget as HTMLElement).previousElementSibling as HTMLButtonElement | null;
                        parentBtn?.focus();
                      }
                    }}
                  >
                    {#each item.submenu as sub, subIdx (subIdx)}
                      {#if sub.kind === 'separator'}
                        <div class="menu-sep" role="separator"></div>
                      {:else}
                        <button
                          type="button"
                          class={['menu-item', { danger: sub.danger }]}
                          role={sub.checked !== undefined ? 'menuitemcheckbox' : 'menuitem'}
                          aria-checked={sub.checked}
                          disabled={sub.disabled}
                          onclick={() => runItem(sub)}
                        >
                          <span class="menu-check">
                            {#if sub.checked}
                              <Icon name="check" size={12} />
                            {/if}
                          </span>
                          <span class="menu-label">{sub.label}</span>
                          {#if sub.shortcut}
                            <span class="menu-shortcut">{sub.shortcut}</span>
                          {/if}
                        </button>
                      {/if}
                    {/each}
                  </div>
                {/if}
              </div>
            {:else}
              <button
                type="button"
                class={['menu-item', { danger: item.danger }]}
                role={item.checked !== undefined ? 'menuitemcheckbox' : 'menuitem'}
                aria-checked={item.checked}
                disabled={item.disabled}
                onpointerenter={() => (openSubmenuIdx = null)}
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
    height: 22px;
    padding: 0 3px;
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
    height: 19px;
    padding: 0 6px;
    border-radius: 2px;
    font-size: 11.5px;
    line-height: 1;
    color: var(--j-color-1);
    display: inline-flex;
    align-items: center;
  }

  .menubar-trigger:hover,
  .menubar-trigger.open {
    background: var(--j-hover-3);
    color: var(--j-color-1);
  }

  .menu-dropdown,
  .submenu-dropdown {
    position: absolute;
    min-width: 230px;
    padding: 4px 0;
    background: var(--j-bg-1);
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    box-shadow: var(--shadow-popover);
    z-index: 60;
    display: flex;
    flex-direction: column;
  }

  .menu-dropdown {
    top: 100%;
    left: 0;
  }

  .submenu-slot {
    position: relative;
  }

  .submenu-dropdown {
    top: -5px;
    left: 100%;
    max-height: 76vh;
    overflow-y: auto;
    z-index: 70;
  }

  .menu-sep {
    height: 1px;
    background: var(--j-divider);
    margin: 4px 0;
  }

  .menu-item {
    display: flex;
    align-items: center;
    gap: 6px;
    width: 100%;
    height: 24px;
    padding: 0 10px 0 6px;
    text-align: left;
    font-size: 12px;
    color: var(--j-color-1);
  }

  .menu-item:hover:not(:disabled),
  .menu-item:focus-visible:not(:disabled),
  .menu-item.open:not(:disabled) {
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
    font-size: 10.5px;
    color: var(--j-color-faded);
    margin-left: 14px;
    font-variant-numeric: tabular-nums;
  }

  .submenu-arrow {
    color: var(--j-color-faded);
    margin-left: 12px;
    display: inline-flex;
    align-items: center;
  }
</style>
