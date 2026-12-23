<script lang="ts">
  import { onMount } from 'svelte';
  import { open, save } from '@tauri-apps/plugin-dialog';
  import MenuBar from './lib/components/MenuBar.svelte';
  import Sidebar from './lib/components/Sidebar.svelte';
  import NoteList from './lib/components/NoteList.svelte';
  import EditorToolbar, { type EditorFormatAction } from './lib/components/EditorToolbar.svelte';
  import CodeMirrorEditor from './lib/components/CodeMirrorEditor.svelte';
  import WysiwygEditor from './lib/components/WysiwygEditor.svelte';
  import MarkdownPreview from './lib/components/MarkdownPreview.svelte';
  import SettingsModal from './lib/components/SettingsModal.svelte';
  import AttachmentsModal from './lib/components/AttachmentsModal.svelte';
  import SyncStatusModal from './lib/components/SyncStatusModal.svelte';
  import HistoryModal from './lib/components/HistoryModal.svelte';
  import ShareModal from './lib/components/ShareModal.svelte';
  import NotePropertiesModal from './lib/components/NotePropertiesModal.svelte';
  import Icon from './lib/components/Icon.svelte';
  import { computeTextStats } from './lib/textStats';
  import { formatDateTime } from './lib/dateFormat';
  import { getEffectiveAccelerator, matchesAccelerator } from './lib/keymap';
  import * as api from './lib/api';
  import { translate } from './i18n';
  import {
    defaultAppSettings,
    type AppSettings,
    type E2eeStatus,
    type EditorMode,
    type FolderSummary,
    type FolderTreeItem,
    type Note,
    type NoteSort,
    type NoteSummary,
    type RenderedMarkdown,
    type SearchHit,
    type SidebarFilter,
    type Tag,
    type TagSummary,
    type ThemeId,
    type TrashedNoteSummary,
  } from './lib/types';

  let folders = $state<FolderSummary[]>([]);
  let tags = $state<TagSummary[]>([]);
  let notes = $state<NoteSummary[]>([]);
  let trashedNotes = $state<TrashedNoteSummary[]>([]);
  let openTodoCount = $state(0);
  let conflictCount = $state(0);
  let trashCount = $state(0);

  let filter = $state<SidebarFilter>({ kind: 'all' });
  let searchQuery = $state('');
  let searchHits = $state<SearchHit[] | null>(null);
  let selectedNoteId = $state<string | null>(null);
  let activeNote = $state<Note | null>(null);
  let activeNoteTags = $state<Tag[]>([]);
  let newTagInput = $state('');
  let editTitle = $state('');
  let editBody = $state('');
  let rendered = $state<RenderedMarkdown>({ html: '', has_math: false, has_mermaid: false });
  let editorMode = $state<EditorMode>('split');
  let lastMarkdownMode = $state<'split' | 'edit' | 'preview'>('split');
  let listDensity = $state<'compact' | 'detailed'>('compact');
  let sort = $state<NoteSort>('updated_desc');
  let saving = $state(false);
  let syncing = $state(false);
  let syncError = $state(false);
  let syncDone = $state(false);
  let syncStatusText = $state('');
  let showSettings = $state(false);
  let showAttachments = $state(false);
  let showSyncStatus = $state(false);
  let showHistory = $state(false);
  let showShare = $state(false);
  let showProperties = $state(false);
  let titleInputEl: HTMLInputElement | undefined = $state();
  let propertiesRevisionCount = $state(0);
  let externalEditingIds = $state<string[]>([]);
  let infoDialog = $state<'shortcuts' | 'about' | null>(null);

  // Desktop 3-pane Joplin layout state (resizable + toggleable)
  let showSidebar = $state(true);
  let showNoteList = $state(true);
  let sidebarWidth = $state(240);
  let noteListWidth = $state(250);
  let splitRatio = $state(50);
  let resizing = $state<'sidebar' | 'list' | 'split' | null>(null);

  // Note navigation history (Back / Forward like Joplin)
  let navHistory = $state<string[]>([]);
  let navIndex = $state(-1);
  let navigatingHistory = false;

  // Right-click context menus (Note, Notebook, Tag)
  let noteContextMenu = $state<{ x: number; y: number; note: NoteSummary } | null>(null);
  let folderContextMenu = $state<{ x: number; y: number; folder: FolderTreeItem } | null>(null);
  let tagContextMenu = $state<{ x: number; y: number; tag: TagSummary } | null>(null);

  let isMobile = $state(false);
  let mobilePane = $state<'sidebar' | 'list' | 'editor'>('list');
  let mobileFileInput: HTMLInputElement | undefined = $state();
  let quickUnlockPass = $state('');
  let quickUnlockBusy = $state(false);
  let e2eeStatus = $state<E2eeStatus>({
    enabled: false,
    unlocked: false,
    active_master_key_id: null,
    active_key_checksum: null,
    master_key_count: 0,
  });

  let editorRef:
    | {
        insertAtCursor: (s: string) => void | Promise<void>;
        execFormat?: (action: EditorFormatAction) => void;
        openFind?: (withReplace?: boolean) => void;
        focus?: () => void;
      }
    | undefined = $state();
  let noteListRef: { focusSearch: () => void } | undefined = $state();
  let workspaceEl: HTMLDivElement | undefined = $state();

  let settings = $state<AppSettings>(defaultAppSettings());

  let saveTimer: ReturnType<typeof setTimeout> | undefined;
  let renderTimer: ReturnType<typeof setTimeout> | undefined;
  let searchTimer: ReturnType<typeof setTimeout> | undefined;

  const t = (key: string, vars?: Record<string, string | number>) =>
    translate(settings.locale, key, vars);

  let totalNoteCount = $derived(folders.reduce((acc, f) => acc + f.note_count, 0));
  let isTrashView = $derived(filter.kind === 'trash');
  let isWysiwyg = $derived(editorMode === 'wysiwyg');
  let canGoBack = $derived(navIndex > 0);
  let canGoForward = $derived(navIndex >= 0 && navIndex < navHistory.length - 1);
  let bodyStats = $derived(computeTextStats(editBody));
  let isActiveExternalEditing = $derived(
    activeNote ? externalEditingIds.includes(activeNote.id) : false,
  );

  function resolveActiveTheme(s: AppSettings): ThemeId {
    if (s.theme_auto_detect || s.theme === 'system') {
      const prefersDark =
        typeof window !== 'undefined' &&
        window.matchMedia('(prefers-color-scheme: dark)').matches;
      return (prefersDark ? s.preferred_dark_theme : s.preferred_light_theme) as ThemeId;
    }
    return (s.theme || 'light') as ThemeId;
  }

  function applySettingsToDom(s: AppSettings) {
    const root = document.documentElement;
    root.dataset.theme = resolveActiveTheme(s);
    root.dataset.scrollbar = s.scrollbar_size || 'default';
    root.style.setProperty('--editor-font-size', `${s.editor_font_size || 14}px`);
    const viewerFont = s.viewer_font_family?.trim() ? s.viewer_font_family.trim() : 'var(--font-sans)';
    const customMono = s.editor_monospace_font?.trim() || '';
    root.style.setProperty('--viewer-font-family', viewerFont);
    root.style.setProperty('--editor-font-mono', customMono || 'var(--font-mono)');
    // Match Joplin Desktop: Markdown editor inherits the same sans-serif font as viewer/WYSIWYG
    // unless the user explicitly sets a custom monospace font in Appearance.
    root.style.setProperty('--editor-font-family', customMono || viewerFont);
    root.style.setProperty(
      '--editor-max-width',
      s.editor_max_width && s.editor_max_width > 0 ? `${s.editor_max_width}px` : 'none',
    );
    // Keep dynamic @page print rule synced for PDF export
    let pageStyle = document.getElementById('jotlite-print-page') as HTMLStyleElement | null;
    if (!pageStyle) {
      pageStyle = document.createElement('style');
      pageStyle.id = 'jotlite-print-page';
      document.head.appendChild(pageStyle);
    }
    pageStyle.textContent = `@page { size: ${s.export_pdf_page_size || 'A4'} ${s.export_pdf_page_orientation || 'portrait'}; margin: 16mm; }`;
  }

  function injectCustomCss(kind: 'userchrome' | 'userstyle', css: string) {
    const id = kind === 'userchrome' ? 'jotlite-userchrome' : 'jotlite-userstyle';
    let el = document.getElementById(id) as HTMLStyleElement | null;
    if (!el) {
      el = document.createElement('style');
      el.id = id;
      document.head.appendChild(el);
    }
    el.textContent = css || '';
  }

  function loadLayoutPrefs() {
    try {
      const sw = Number(localStorage.getItem('jot.sidebarWidth'));
      if (sw >= 170 && sw <= 420) sidebarWidth = sw;
      const lw = Number(localStorage.getItem('jot.noteListWidth'));
      if (lw >= 195 && lw <= 460) noteListWidth = lw;
      const sr = Number(localStorage.getItem('jot.splitRatio'));
      if (sr >= 25 && sr <= 75) splitRatio = sr;
      const dens = localStorage.getItem('jot.listDensity');
      if (dens === 'compact' || dens === 'detailed') listDensity = dens;
    } catch {
      // ignore storage restrictions
    }
  }

  function saveLayoutPrefs() {
    try {
      localStorage.setItem('jot.sidebarWidth', String(Math.round(sidebarWidth)));
      localStorage.setItem('jot.noteListWidth', String(Math.round(noteListWidth)));
      localStorage.setItem('jot.splitRatio', String(Math.round(splitRatio)));
      localStorage.setItem('jot.listDensity', listDensity);
    } catch {
      // ignore
    }
  }

  function startResize(kind: 'sidebar' | 'list' | 'split', e: PointerEvent) {
    e.preventDefault();
    resizing = kind;
    const startX = e.clientX;
    const initialSidebar = sidebarWidth;
    const initialList = noteListWidth;

    const onMove = (ev: PointerEvent) => {
      if (kind === 'sidebar') {
        sidebarWidth = Math.max(170, Math.min(420, initialSidebar + (ev.clientX - startX)));
      } else if (kind === 'list') {
        noteListWidth = Math.max(195, Math.min(460, initialList + (ev.clientX - startX)));
      } else if (kind === 'split' && workspaceEl) {
        const rect = workspaceEl.getBoundingClientRect();
        if (rect.width > 0) {
          const pct = ((ev.clientX - rect.left) / rect.width) * 100;
          splitRatio = Math.max(25, Math.min(75, pct));
        }
      }
    };

    const onUp = () => {
      resizing = null;
      saveLayoutPrefs();
      window.removeEventListener('pointermove', onMove);
      window.removeEventListener('pointerup', onUp);
    };

    window.addEventListener('pointermove', onMove);
    window.addEventListener('pointerup', onUp);
  }

  function formatFullTimestamp(ms: number): string {
    return formatDateTime(ms, settings.date_format, settings.time_format);
  }

  async function loadCurrentList(): Promise<NoteSummary[]> {
    switch (filter.kind) {
      case 'all':
        return api.listNotes(null, sort, 0, 500);
      case 'folder':
        return api.listNotes(filter.id, sort, 0, 500);
      case 'todos':
        return api.listTodos(true, sort, 0, 500);
      case 'tag':
        return api.listNotesByTag(filter.id, sort, 0, 500);
      case 'conflicts':
        return api.listConflictNotes(0, 500);
      case 'trash':
        trashedNotes = await api.listTrashedNotes(0, 500);
        return [];
    }
  }

  async function refreshAll(preserveSelection = true) {
    const [nextFolders, nextTags, nextTodos, nextConflicts, nextTrash, nextNotes] =
      await Promise.all([
        api.listFolders(),
        api.listTags(),
        api.openTodoCount(),
        api.conflictCount(),
        api.trashCount(),
        loadCurrentList(),
      ]);

    folders = nextFolders;
    tags = nextTags;
    openTodoCount = nextTodos;
    conflictCount = nextConflicts;
    trashCount = nextTrash;
    notes = nextNotes;

    if (isTrashView) {
      selectedNoteId = null;
      activeNote = null;
      activeNoteTags = [];
      return;
    }

    if (!preserveSelection || (selectedNoteId && !nextNotes.some((n) => n.id === selectedNoteId))) {
      if (nextNotes.length > 0 && !selectedNoteId) {
        await selectNote(nextNotes[0].id);
      } else if (selectedNoteId && !nextNotes.some((n) => n.id === selectedNoteId)) {
        const fetched = await api.getNote(selectedNoteId);
        if (!fetched || fetched.deleted_time !== null) {
          selectedNoteId = null;
          activeNote = null;
          activeNoteTags = [];
        }
      }
    }
  }

  async function selectNote(id: string, openMobileEditor = true) {
    await flushPendingSave();
    selectedNoteId = id;

    if (!navigatingHistory) {
      if (navHistory[navIndex] !== id) {
        const nextHistory = navHistory.slice(0, navIndex + 1);
        nextHistory.push(id);
        if (nextHistory.length > 50) nextHistory.shift();
        navHistory = nextHistory;
        navIndex = nextHistory.length - 1;
      }
    }

    const [note, noteTags] = await Promise.all([api.getNote(id), api.getNoteTags(id)]);
    activeNote = note;
    activeNoteTags = noteTags;
    if (note) {
      editTitle = note.title;
      editBody = note.body;
      await updatePreview(note.body);
      if (isMobile && openMobileEditor) {
        mobilePane = 'editor';
      }
    }
  }

  async function goHistory(delta: -1 | 1) {
    const targetIdx = navIndex + delta;
    if (targetIdx < 0 || targetIdx >= navHistory.length) return;
    navigatingHistory = true;
    try {
      navIndex = targetIdx;
      await selectNote(navHistory[targetIdx], false);
    } finally {
      navigatingHistory = false;
    }
  }

  async function updatePreview(markdownText: string) {
    rendered = await api.renderMarkdown(markdownText);
  }

  async function flushPendingSave() {
    if (!saveTimer || !activeNote) return;
    clearTimeout(saveTimer);
    saveTimer = undefined;
    await persistActiveNote();
  }

  async function persistActiveNote() {
    if (!activeNote) return;
    saving = true;
    try {
      const updated = await api.saveNote({
        id: activeNote.id,
        title: editTitle,
        body: editBody,
      });
      activeNote = updated;
      await refreshAll(true);
    } finally {
      saving = false;
    }
  }

  function scheduleSave() {
    if (saveTimer) clearTimeout(saveTimer);
    saving = true;
    saveTimer = setTimeout(() => {
      saveTimer = undefined;
      void persistActiveNote();
    }, 500);
  }

  function handleTitleInput(nextTitle: string) {
    editTitle = nextTitle;
    scheduleSave();
  }

  function handleBodyChange(nextBody: string) {
    editBody = nextBody;
    scheduleSave();
    if (editorMode === 'split' || editorMode === 'preview') {
      if (renderTimer) clearTimeout(renderTimer);
      renderTimer = setTimeout(() => {
        void updatePreview(nextBody);
      }, 150);
    }
  }

  function handleModeChange(mode: EditorMode) {
    editorMode = mode;
    if (mode !== 'wysiwyg') {
      lastMarkdownMode = mode;
    }
    if (mode !== 'edit' && activeNote) {
      void updatePreview(editBody);
    }
  }

  function cycleEditorLayout() {
    if (editorMode === 'wysiwyg') {
      handleModeChange(isMobile ? 'edit' : 'split');
      return;
    }
    if (isMobile) {
      handleModeChange(editorMode === 'edit' ? 'preview' : 'edit');
      return;
    }
    const order: Array<'split' | 'edit' | 'preview'> = ['split', 'edit', 'preview'];
    const idx = order.indexOf(editorMode as 'split' | 'edit' | 'preview');
    handleModeChange(order[(idx + 1) % order.length]);
  }

  function toggleWysiwygMode() {
    if (editorMode === 'wysiwyg') {
      handleModeChange(isMobile ? 'edit' : lastMarkdownMode);
    } else {
      handleModeChange('wysiwyg');
    }
  }

  function handleFormatAction(action: EditorFormatAction) {
    if (!activeNote) return;
    if (editorMode === 'preview') {
      handleModeChange(isMobile ? 'edit' : 'split');
      queueMicrotask(() => editorRef?.execFormat?.(action));
      return;
    }
    editorRef?.execFormat?.(action);
  }

  function handleOpenFindInNote(withReplace = false) {
    if (!activeNote) return;
    if (editorMode === 'preview' || editorMode === 'wysiwyg') {
      handleModeChange(isMobile ? 'edit' : 'split');
      queueMicrotask(() => editorRef?.openFind?.(withReplace));
      return;
    }
    editorRef?.openFind?.(withReplace);
  }

  async function handleOpenProperties() {
    if (!activeNote) return;
    await flushPendingSave();
    try {
      const revs = await api.listRevisions(activeNote.id);
      propertiesRevisionCount = revs.length;
    } catch {
      propertiesRevisionCount = 0;
    }
    showProperties = true;
  }

  async function handleMoveActiveNoteToFolder(folderId: string | null) {
    if (!activeNote) return;
    const updated = await api.saveNote({
      id: activeNote.id,
      parent_id: folderId,
    });
    activeNote = updated;
    await refreshAll(true);
  }

  async function handleCopyMarkdownLink(noteId?: string, title?: string) {
    const id = noteId ?? activeNote?.id;
    if (!id) return;
    const label = (title ?? editTitle).trim() || t('list.untitled');
    const mdLink = `[${label}](:/${id})`;
    try {
      await navigator.clipboard.writeText(mdLink);
      syncStatusText = t('properties.linkCopied');
    } catch {
      // ignore
    }
  }

  async function handleToggleExternalEditor(noteId?: string) {
    const id = noteId ?? activeNote?.id;
    if (!id) return;
    await flushPendingSave();
    const isWatching = externalEditingIds.includes(id);
    try {
      if (isWatching) {
        await api.stopExternalEditor(id);
        externalEditingIds = externalEditingIds.filter((x) => x !== id);
        syncStatusText = t('editor.externalStopped');
      } else {
        await api.openInExternalEditor(id);
        if (!externalEditingIds.includes(id)) {
          externalEditingIds = [...externalEditingIds, id];
        }
        syncStatusText = t('editor.externalStarted');
      }
    } catch (err) {
      syncError = true;
      syncStatusText = String(err);
    }
  }

  async function handleExportFolder(folderId: string) {
    await flushPendingSave();
    const selected = await open({ directory: true, multiple: false });
    if (!selected || typeof selected !== 'string') return;
    const rep = await api.exportAllMd(selected, folderId);
    syncStatusText = t('settings.exportResult', {
      notes: rep.notes,
      resources: rep.resources,
      dir: rep.output_dir,
    });
  }

  async function handleSetTheme(nextTheme: ThemeId | 'system') {
    const updated: AppSettings =
      nextTheme === 'system'
        ? { ...settings, theme_auto_detect: true }
        : { ...settings, theme_auto_detect: false, theme: nextTheme };
    applySettingsToDom(updated);
    try {
      settings = await api.setSettings(updated);
    } catch {
      settings = updated;
    }
  }

  async function handleSelectFilter(nextFilter: SidebarFilter) {
    await flushPendingSave();
    filter = nextFilter;
    searchQuery = '';
    searchHits = null;
    if (isMobile) {
      mobilePane = 'list';
    }
    await refreshAll(false);
    if (!isMobile && nextFilter.kind !== 'trash' && notes.length > 0) {
      await selectNote(notes[0].id, false);
    } else if (notes.length === 0) {
      selectedNoteId = null;
      activeNote = null;
      activeNoteTags = [];
    }
  }

  async function handleCreateFolder(parentId: string | null) {
    const title = window.prompt(t('sidebar.promptNewNotebook'));
    if (!title || !title.trim()) return;
    const created = await api.createFolder(title.trim(), parentId);
    await refreshAll(true);
    await handleSelectFilter({ kind: 'folder', id: created.id });
  }

  async function handleRenameFolder(node: FolderTreeItem) {
    const title = window.prompt(t('sidebar.promptRenameNotebook'), node.title);
    if (!title || !title.trim() || title.trim() === node.title) return;
    await api.updateFolder(node.id, title.trim());
    await refreshAll(true);
  }

  async function handleDeleteFolder(node: FolderTreeItem) {
    if (!window.confirm(t('sidebar.confirmDeleteNotebook', { title: node.title }))) return;
    await api.trashFolder(node.id);
    if (filter.kind === 'folder' && filter.id === node.id) {
      filter = { kind: 'all' };
    }
    await refreshAll(false);
  }

  async function handleRenameTag(tag: TagSummary) {
    const title = window.prompt(t('sidebar.promptRenameTag'), tag.title);
    if (!title || !title.trim() || title.trim() === tag.title) return;
    await api.renameTag(tag.id, title.trim());
    await refreshAll(true);
    if (activeNote) {
      activeNoteTags = await api.getNoteTags(activeNote.id);
    }
  }

  async function handleDeleteTag(tag: TagSummary) {
    if (!window.confirm(t('sidebar.confirmDeleteTag', { title: tag.title }))) return;
    await api.deleteTag(tag.id);
    if (filter.kind === 'tag' && filter.id === tag.id) {
      filter = { kind: 'all' };
    }
    await refreshAll(true);
    if (activeNote) {
      activeNoteTags = await api.getNoteTags(activeNote.id);
    }
  }

  function targetFolderForNewItem(): string | null {
    if (filter.kind === 'folder') return filter.id;
    return folders[0]?.id ?? null;
  }

  async function handleCreateNote() {
    await flushPendingSave();
    const created = await api.createNote(targetFolderForNewItem(), '', '');
    if (filter.kind === 'trash' || filter.kind === 'conflicts' || filter.kind === 'todos') {
      filter = { kind: 'all' };
    }
    await refreshAll(true);
    await selectNote(created.id);
    queueMicrotask(() => {
      if (settings.new_note_focus === 'body') {
        editorRef?.focus?.();
      } else {
        titleInputEl?.focus();
      }
    });
  }

  async function handleCreateTodo() {
    await flushPendingSave();
    const created = await api.createTodo(targetFolderForNewItem(), '', '', null);
    if (filter.kind === 'trash' || filter.kind === 'conflicts') {
      filter = { kind: 'todos' };
    }
    await refreshAll(true);
    await selectNote(created.id);
    queueMicrotask(() => {
      if (settings.new_todo_focus === 'body') {
        editorRef?.focus?.();
      } else {
        titleInputEl?.focus();
      }
    });
  }

  async function handleToggleTodo(noteId: string) {
    const updated = await api.toggleTodoCompleted(noteId);
    if (activeNote?.id === noteId) {
      activeNote = updated;
    }
    await refreshAll(true);
  }

  async function handleToggleActiveIsTodo() {
    if (!activeNote) return;
    await flushPendingSave();
    const nextIsTodo = !activeNote.is_todo;
    const updated = await api.saveNote({
      id: activeNote.id,
      is_todo: nextIsTodo,
      todo_completed: nextIsTodo ? activeNote.todo_completed : null,
      todo_due: nextIsTodo ? activeNote.todo_due : null,
    });
    activeNote = updated;
    await refreshAll(true);
  }

  async function handleDueDateChange(dateStr: string) {
    if (!activeNote) return;
    const dueMs = dateStr ? new Date(`${dateStr}T23:59:59`).getTime() : null;
    const updated = await api.saveNote({
      id: activeNote.id,
      todo_due: dueMs,
    });
    activeNote = updated;
    await refreshAll(true);
  }

  function formatDueInput(ms: number | null): string {
    if (!ms) return '';
    const d = new Date(ms);
    const yyyy = d.getFullYear();
    const mm = String(d.getMonth() + 1).padStart(2, '0');
    const dd = String(d.getDate()).padStart(2, '0');
    return `${yyyy}-${mm}-${dd}`;
  }

  async function handleTrashNoteById(noteId: string) {
    if (!window.confirm(t('editor.confirmDeleteNote'))) return;
    if (activeNote?.id === noteId && saveTimer) {
      clearTimeout(saveTimer);
      saveTimer = undefined;
    }
    await api.trashNote(noteId);
    if (selectedNoteId === noteId) {
      selectedNoteId = null;
      activeNote = null;
      activeNoteTags = [];
    }
    await refreshAll(false);
  }

  async function handleTrashActiveNote() {
    if (!activeNote) return;
    await handleTrashNoteById(activeNote.id);
  }

  async function handleRestoreNote(id: string) {
    await api.restoreNote(id);
    await refreshAll(false);
  }

  async function handlePurgeNote(id: string) {
    if (!window.confirm(t('list.confirmPurge'))) return;
    await api.purgeNote(id);
    await refreshAll(false);
  }

  async function handleEmptyTrash() {
    if (!window.confirm(t('list.confirmEmptyTrash'))) return;
    await api.emptyTrash();
    await refreshAll(false);
  }

  async function handleResolveConflict() {
    if (!activeNote) return;
    const defaultFolder = folders.find((f) => f.title !== '冲突')?.id ?? null;
    const resolved = await api.resolveConflict(activeNote.id, defaultFolder);
    activeNote = resolved;
    editTitle = resolved.title;
    await refreshAll(true);
  }

  async function handleAddTagToActiveNote() {
    const label = newTagInput.trim();
    if (!activeNote || !label) return;
    newTagInput = '';
    await api.addTagToNote(activeNote.id, label);
    activeNoteTags = await api.getNoteTags(activeNote.id);
    tags = await api.listTags();
  }

  async function handleRemoveTagFromActiveNote(tagId: string) {
    if (!activeNote) return;
    await api.removeTagFromNote(activeNote.id, tagId);
    activeNoteTags = await api.getNoteTags(activeNote.id);
    tags = await api.listTags();
  }

  async function maybeResizeImageFile(file: File): Promise<{ bytes: Uint8Array; mime: string }> {
    const mode = settings.image_resizing;
    const maxDim = Math.max(320, Number(settings.image_max_dimension) || 1920);
    const origBytes = new Uint8Array(await file.arrayBuffer());
    if (
      mode === 'never' ||
      !file.type.startsWith('image/') ||
      file.type === 'image/svg+xml' ||
      file.type === 'image/gif'
    ) {
      return { bytes: origBytes, mime: file.type || '' };
    }
    try {
      const bitmap = await createImageBitmap(file);
      const { width, height } = bitmap;
      if (width <= maxDim && height <= maxDim) {
        bitmap.close();
        return { bytes: origBytes, mime: file.type };
      }
      if (
        mode === 'ask' &&
        !window.confirm(t('settings.confirmResizeImage', { name: file.name, max: maxDim }))
      ) {
        bitmap.close();
        return { bytes: origBytes, mime: file.type };
      }
      const scale = maxDim / Math.max(width, height);
      const canvas = document.createElement('canvas');
      canvas.width = Math.round(width * scale);
      canvas.height = Math.round(height * scale);
      const ctx = canvas.getContext('2d');
      if (!ctx) {
        bitmap.close();
        return { bytes: origBytes, mime: file.type };
      }
      ctx.drawImage(bitmap, 0, 0, canvas.width, canvas.height);
      bitmap.close();
      const outMime = file.type === 'image/png' ? 'image/png' : 'image/jpeg';
      const blob = await new Promise<Blob | null>((resolve) =>
        canvas.toBlob(resolve, outMime, 0.88),
      );
      if (!blob) return { bytes: origBytes, mime: file.type };
      return { bytes: new Uint8Array(await blob.arrayBuffer()), mime: outMime };
    } catch {
      return { bytes: origBytes, mime: file.type || '' };
    }
  }

  async function handleAttachDroppedOrPastedFiles(files: FileList | File[]): Promise<string[]> {
    const snippets: string[] = [];
    for (const file of Array.from(files)) {
      const { bytes, mime } = await maybeResizeImageFile(file);
      const name = file.name || `pasted-${Date.now()}.png`;
      const res = await api.attachBytes(name, mime, bytes);
      const isImg = res.mime.startsWith('image/');
      snippets.push(isImg ? `![${res.filename}](:/${res.id})` : `[${res.filename}](:/${res.id})`);
    }
    return snippets;
  }

  async function handleMobileFilePicked(event: Event) {
    const input = event.currentTarget as HTMLInputElement;
    if (!input.files || input.files.length === 0) return;
    const snippets = await handleAttachDroppedOrPastedFiles(input.files);
    input.value = '';
    if (snippets.length > 0) {
      if (editorRef) {
        editorRef.insertAtCursor(snippets.join('\n'));
      } else {
        handleBodyChange(`${editBody}\n${snippets.join('\n')}`);
      }
    }
  }

  async function handlePickAttachment() {
    if (!activeNote) return;
    if (isMobile && mobileFileInput) {
      mobileFileInput.click();
      return;
    }
    const selected = await open({ multiple: true });
    if (!selected) return;
    const paths = Array.isArray(selected) ? selected : [selected];
    const snippets: string[] = [];
    for (const p of paths) {
      if (typeof p !== 'string') continue;
      const res = await api.attachFilePath(p);
      const isImg = res.mime.startsWith('image/');
      snippets.push(isImg ? `![${res.filename}](:/${res.id})` : `[${res.filename}](:/${res.id})`);
    }
    if (snippets.length > 0) {
      if (editorRef) {
        editorRef.insertAtCursor(snippets.join('\n'));
      } else {
        handleBodyChange(`${editBody}\n${snippets.join('\n')}`);
      }
    }
  }

  async function handleImportFormat(format: string) {
    const targetFolderId = filter.kind === 'folder' ? filter.id : null;
    try {
      let rep;
      switch (format) {
        case 'jex': {
          const p = await open({
            multiple: false,
            filters: [{ name: 'Joplin Export (.jex)', extensions: ['jex'] }],
          });
          if (!p || typeof p !== 'string') return;
          rep = await api.importJex(p);
          break;
        }
        case 'joplin_db': {
          const p = await open({
            multiple: false,
            filters: [{ name: 'Joplin SQLite (database.sqlite)', extensions: ['sqlite', 'db'] }],
          });
          if (!p || typeof p !== 'string') return;
          rep = await api.importJoplinDb(p);
          break;
        }
        case 'raw': {
          const p = await open({ directory: true, multiple: false });
          if (!p || typeof p !== 'string') return;
          rep = await api.importRawDir(p);
          break;
        }
        case 'md_file': {
          const p = await open({
            multiple: false,
            filters: [{ name: 'Markdown', extensions: ['md', 'markdown', 'txt'] }],
          });
          if (!p || typeof p !== 'string') return;
          rep = await api.importMarkdown(p, targetFolderId);
          break;
        }
        case 'md_dir': {
          const p = await open({ directory: true, multiple: false });
          if (!p || typeof p !== 'string') return;
          rep = await api.importMarkdown(p, targetFolderId);
          break;
        }
        case 'md_fm_file': {
          const p = await open({
            multiple: false,
            filters: [{ name: 'Markdown + Front Matter', extensions: ['md', 'markdown'] }],
          });
          if (!p || typeof p !== 'string') return;
          rep = await api.importMarkdownFrontmatter(p, targetFolderId);
          break;
        }
        case 'md_fm_dir': {
          const p = await open({ directory: true, multiple: false });
          if (!p || typeof p !== 'string') return;
          rep = await api.importMarkdownFrontmatter(p, targetFolderId);
          break;
        }
        case 'obsidian': {
          const p = await open({ directory: true, multiple: false });
          if (!p || typeof p !== 'string') return;
          rep = await api.importObsidianVault(p, targetFolderId);
          break;
        }
        case 'enex_md':
        case 'enex_html': {
          const p = await open({
            multiple: false,
            filters: [{ name: 'Evernote Export (.enex)', extensions: ['enex'] }],
          });
          if (!p || typeof p !== 'string') return;
          rep = await api.importEnex(p, format === 'enex_html', targetFolderId);
          break;
        }
        case 'enex_md_dir':
        case 'enex_html_dir': {
          const p = await open({ directory: true, multiple: false });
          if (!p || typeof p !== 'string') return;
          rep = await api.importEnex(p, format === 'enex_html_dir', targetFolderId);
          break;
        }
        case 'html_file': {
          const p = await open({
            multiple: false,
            filters: [{ name: 'HTML', extensions: ['html', 'htm'] }],
          });
          if (!p || typeof p !== 'string') return;
          rep = await api.importHtml(p, targetFolderId);
          break;
        }
        case 'html_dir': {
          const p = await open({ directory: true, multiple: false });
          if (!p || typeof p !== 'string') return;
          rep = await api.importHtml(p, targetFolderId);
          break;
        }
        case 'txt_file': {
          const p = await open({
            multiple: false,
            filters: [{ name: 'Text', extensions: ['txt'] }],
          });
          if (!p || typeof p !== 'string') return;
          rep = await api.importTxt(p, targetFolderId);
          break;
        }
        case 'txt_dir': {
          const p = await open({ directory: true, multiple: false });
          if (!p || typeof p !== 'string') return;
          rep = await api.importTxt(p, targetFolderId);
          break;
        }
        default:
          return;
      }
      if (rep) {
        syncError = false;
        syncStatusText = t('settings.importResult', {
          folders: rep.folders,
          notes: rep.notes,
          tags: rep.tags,
          resources: rep.resources,
          skipped: rep.skipped_encrypted,
        });
        await refreshAll(false);
      }
    } catch (err) {
      syncError = true;
      syncStatusText = String(err);
    }
  }

  async function handleExportAllFormat(format: string, folderId: string | null = null) {
    await flushPendingSave();
    try {
      let rep;
      if (format === 'jex') {
        const dest = await save({
          defaultPath: 'jotlite-backup.jex',
          filters: [{ name: 'Joplin Export (.jex)', extensions: ['jex'] }],
        });
        if (!dest) return;
        rep = await api.exportJex(dest, folderId, null);
      } else {
        const dir = await open({ directory: true, multiple: false });
        if (!dir || typeof dir !== 'string') return;
        if (format === 'raw') rep = await api.exportRawDir(dir, folderId, null);
        else if (format === 'md_fm') rep = await api.exportAllMdFrontmatter(dir, folderId);
        else if (format === 'html_dir') rep = await api.exportHtmlDir(dir, folderId, null);
        else rep = await api.exportAllMd(dir, folderId);
      }
      if (rep) {
        syncError = false;
        syncStatusText = t('settings.exportResult', {
          notes: rep.notes,
          resources: rep.resources,
          dir: rep.output_dir,
        });
      }
    } catch (err) {
      syncError = true;
      syncStatusText = String(err);
    }
  }

  async function handleExportNoteFormat(format: string) {
    if (!activeNote) return;
    await flushPendingSave();
    const safeName = (editTitle || 'note').replace(/[\\/:*?"<>|]/g, '_').slice(0, 60);
    try {
      let rep;
      if (format === 'jex') {
        const dest = await save({
          defaultPath: `${safeName}.jex`,
          filters: [{ name: 'Joplin Export (.jex)', extensions: ['jex'] }],
        });
        if (!dest) return;
        rep = await api.exportJex(dest, null, activeNote.id);
      } else if (format === 'html_file') {
        const dest = await save({
          defaultPath: `${safeName}.html`,
          filters: [{ name: 'HTML File (.html)', extensions: ['html'] }],
        });
        if (!dest) return;
        rep = await api.exportHtmlFile(activeNote.id, dest);
      } else {
        const dir = await open({ directory: true, multiple: false });
        if (!dir || typeof dir !== 'string') return;
        if (format === 'md_fm') rep = await api.exportNoteMdFrontmatter(activeNote.id, dir);
        else rep = await api.exportNoteMd(activeNote.id, dir);
      }
      if (rep) {
        syncError = false;
        syncStatusText = t('editor.exported', { dir: rep.output_dir });
      }
    } catch (err) {
      syncError = true;
      syncStatusText = String(err);
    }
  }

  async function handleExportActiveNote() {
    await handleExportNoteFormat('md');
  }

  function handlePrintPdf() {
    if (!activeNote) return;
    if (editorMode === 'edit') {
      editorMode = 'preview';
      setTimeout(() => window.print(), 150);
    } else {
      window.print();
    }
  }

  async function handleInternalLink(id: string) {
    const targetNote = await api.getNote(id);
    if (targetNote && targetNote.deleted_time === null) {
      await selectNote(id);
      return;
    }
    const blob = await api.readResourceBlob(id);
    if (!blob) return;
    const savePath = await save({ defaultPath: blob.filename });
    if (savePath) {
      await api.saveResourceAs(id, savePath);
    }
  }

  function handleSearchChange(query: string) {
    searchQuery = query;
    if (searchTimer) clearTimeout(searchTimer);
    if (!query.trim()) {
      searchHits = null;
      return;
    }
    searchTimer = setTimeout(async () => {
      searchHits = await api.searchNotes(query, 50);
    }, 150);
  }

  async function handleSortChange(nextSort: NoteSort) {
    sort = nextSort;
    notes = await loadCurrentList();
  }

  async function refreshE2eeStatus() {
    e2eeStatus = await api.getE2eeStatus();
  }

  async function handleQuickUnlock() {
    if (!quickUnlockPass || quickUnlockBusy) return;
    quickUnlockBusy = true;
    try {
      e2eeStatus = await api.unlockE2ee(quickUnlockPass);
      quickUnlockPass = '';
      await handleSyncNow();
    } catch (err) {
      syncError = true;
      syncStatusText = t('sync.status.error', { message: String(err) });
    } finally {
      quickUnlockBusy = false;
    }
  }

  async function handleSyncNow() {
    if (syncing) return;
    await flushPendingSave();
    syncing = true;
    syncError = false;
    try {
      const report = await api.syncNow();
      syncDone = true;
      syncStatusText = t('sync.status.done', {
        pushed: report.pushed,
        pulled: report.pulled,
        conflicts: report.conflicts,
      });
      await Promise.all([refreshAll(true), refreshE2eeStatus()]);
      if (selectedNoteId) {
        const refreshed = await api.getNote(selectedNoteId);
        if (refreshed && refreshed.deleted_time === null) {
          activeNote = refreshed;
          editTitle = refreshed.title;
          editBody = refreshed.body;
          activeNoteTags = await api.getNoteTags(refreshed.id);
          await updatePreview(refreshed.body);
        }
      }
    } catch (err) {
      syncError = true;
      syncDone = false;
      syncStatusText = t('sync.status.error', { message: String(err) });
      await refreshE2eeStatus();
    } finally {
      syncing = false;
    }
  }

  function openNoteContextMenu(e: MouseEvent, note: NoteSummary) {
    folderContextMenu = null;
    tagContextMenu = null;
    const menuWidth = 200;
    const menuHeight = 250;
    const x = Math.min(e.clientX, window.innerWidth - menuWidth - 8);
    const y = Math.min(e.clientY, window.innerHeight - menuHeight - 8);
    noteContextMenu = { x: Math.max(8, x), y: Math.max(8, y), note };
  }

  function openFolderContextMenu(e: MouseEvent, folder: FolderTreeItem) {
    noteContextMenu = null;
    tagContextMenu = null;
    const menuWidth = 190;
    const menuHeight = 160;
    const x = Math.min(e.clientX, window.innerWidth - menuWidth - 8);
    const y = Math.min(e.clientY, window.innerHeight - menuHeight - 8);
    folderContextMenu = { x: Math.max(8, x), y: Math.max(8, y), folder };
  }

  function openTagContextMenu(e: MouseEvent, tag: TagSummary) {
    noteContextMenu = null;
    folderContextMenu = null;
    const menuWidth = 170;
    const menuHeight = 90;
    const x = Math.min(e.clientX, window.innerWidth - menuWidth - 8);
    const y = Math.min(e.clientY, window.innerHeight - menuHeight - 8);
    tagContextMenu = { x: Math.max(8, x), y: Math.max(8, y), tag };
  }

  function handleGlobalKeydown(e: KeyboardEvent) {
    // Do not hijack shortcuts while recording a keymap inside Options
    if (showSettings && (e.target as HTMLElement | null)?.classList?.contains('record-input')) {
      return;
    }
    const km = settings.custom_keymaps;
    const hit = (actionId: string) => matchesAccelerator(e, getEffectiveAccelerator(actionId, km));

    if (hit('toggleSidebar')) {
      e.preventDefault();
      showSidebar = !showSidebar;
      return;
    }
    if (hit('toggleNoteList')) {
      e.preventDefault();
      showNoteList = !showNoteList;
      return;
    }
    if (hit('searchAllNotes') || ((e.ctrlKey || e.metaKey) && e.shiftKey && e.key.toLowerCase() === 'f')) {
      e.preventDefault();
      showNoteList = true;
      queueMicrotask(() => noteListRef?.focusSearch());
      return;
    }
    if (hit('findInNote')) {
      e.preventDefault();
      if (activeNote) {
        handleOpenFindInNote(false);
      } else {
        showNoteList = true;
        queueMicrotask(() => noteListRef?.focusSearch());
      }
      return;
    }
    if (hit('replaceInNote') && activeNote) {
      e.preventDefault();
      handleOpenFindInNote(true);
      return;
    }
    if (hit('externalEditor')) {
      e.preventDefault();
      if (activeNote && !isMobile) {
        void handleToggleExternalEditor();
      }
      return;
    }
    if (hit('noteProperties')) {
      e.preventDefault();
      if (activeNote) void handleOpenProperties();
      return;
    }
    if (hit('noteHistory') && activeNote) {
      e.preventDefault();
      void flushPendingSave().then(() => (showHistory = true));
      return;
    }
    if (hit('shareNote') && activeNote) {
      e.preventDefault();
      void flushPendingSave().then(() => (showShare = true));
      return;
    }
    if (hit('newNote')) {
      e.preventDefault();
      void handleCreateNote();
      return;
    }
    if (hit('newTodo')) {
      e.preventDefault();
      void handleCreateTodo();
      return;
    }
    if (hit('newNotebook')) {
      e.preventDefault();
      void handleCreateFolder(null);
      return;
    }
    if (hit('printPdf') && activeNote) {
      e.preventDefault();
      handlePrintPdf();
      return;
    }
    if (hit('cycleLayout')) {
      e.preventDefault();
      cycleEditorLayout();
      return;
    }
    if (hit('openSettings')) {
      e.preventDefault();
      showSettings = true;
      return;
    }
    if (hit('openAttachments')) {
      e.preventDefault();
      showAttachments = true;
      return;
    }
    if (hit('openSyncStatus')) {
      e.preventDefault();
      showSyncStatus = true;
      return;
    }
    if (hit('syncNow')) {
      e.preventDefault();
      void handleSyncNow();
      return;
    }
    if (e.altKey && e.key === 'ArrowLeft') {
      e.preventDefault();
      void goHistory(-1);
      return;
    }
    if (e.altKey && e.key === 'ArrowRight') {
      e.preventDefault();
      void goHistory(1);
      return;
    }
    if (e.key === 'Escape') {
      noteContextMenu = null;
      folderContextMenu = null;
      tagContextMenu = null;
      infoDialog = null;
    }
  }

  onMount(() => {
    loadLayoutPrefs();
    let unlisten: (() => void) | undefined;
    let unlistenClipper: (() => void) | undefined;
    let unlistenExternal: (() => void) | undefined;
    let unlistenTray: (() => void) | undefined;
    const mq = window.matchMedia('(max-width: 820px)');
    const darkMq = window.matchMedia('(prefers-color-scheme: dark)');
    const syncColorScheme = () => {
      if (settings.theme_auto_detect || settings.theme === 'system') {
        applySettingsToDom(settings);
      }
    };
    darkMq.addEventListener('change', syncColorScheme);
    const syncMobile = () => {
      isMobile = mq.matches;
      if (isMobile && editorMode === 'split') {
        editorMode = 'edit';
      }
    };
    syncMobile();
    mq.addEventListener('change', syncMobile);

    const onPointerDown = (e: PointerEvent) => {
      if (noteContextMenu || folderContextMenu || tagContextMenu) {
        const target = e.target as HTMLElement | null;
        if (!target?.closest('.note-context-menu')) {
          noteContextMenu = null;
          folderContextMenu = null;
          tagContextMenu = null;
        }
      }
    };

    window.addEventListener('keydown', handleGlobalKeydown);
    document.addEventListener('pointerdown', onPointerDown);

    void (async () => {
      settings = { ...defaultAppSettings(), ...(await api.getSettings()) };
      applySettingsToDom(settings);
      try {
        const css = await api.getCustomCss();
        injectCustomCss('userchrome', css.userchrome);
        injectCustomCss('userstyle', css.userstyle);
      } catch {
        // ignore
      }
      syncStatusText = t('sync.status.idle');

      await Promise.all([refreshAll(false), refreshE2eeStatus()]);
      if (!isMobile && notes.length > 0 && !selectedNoteId) {
        await selectNote(notes[0].id, false);
      }

      unlistenClipper = await api.onClipperNoteCreated(() => {
        void refreshAll(true);
      });

      unlistenTray = await api.onTrayAction((action) => {
        if (action === 'new-note') void handleCreateNote();
        else if (action === 'sync-now') void handleSyncNow();
      });

      unlistenExternal = await api.onExternalEditorUpdated((payload) => {
        if (activeNote && activeNote.id === payload.note_id) {
          editBody = payload.body;
          void updatePreview(payload.body);
        }
        void refreshAll(true);
      });

      try {
        externalEditingIds = await api.listExternalEditing();
      } catch {
        // ignore
      }

      unlisten = await api.onSyncProgress((progress) => {
        switch (progress.stage) {
          case 'started':
            syncing = true;
            syncError = false;
            syncStatusText = t('sidebar.syncing');
            break;
          case 'pushing':
            syncStatusText = t('sync.status.pushing', { total: progress.total });
            break;
          case 'pulling':
            syncStatusText = t('sync.status.pulling', { fetched: progress.fetched });
            break;
          case 'completed':
            syncing = false;
            syncError = false;
            syncDone = true;
            syncStatusText = t('sync.status.done', {
              pushed: progress.report.pushed,
              pulled: progress.report.pulled,
              conflicts: progress.report.conflicts,
            });
            void Promise.all([refreshAll(true), refreshE2eeStatus()]);
            break;
          case 'failed':
            syncing = false;
            syncError = true;
            syncDone = false;
            syncStatusText = t('sync.status.error', { message: progress.message });
            void refreshE2eeStatus();
            break;
        }
      });
    })();

    return () => {
      mq.removeEventListener('change', syncMobile);
      darkMq.removeEventListener('change', syncColorScheme);
      window.removeEventListener('keydown', handleGlobalKeydown);
      document.removeEventListener('pointerdown', onPointerDown);
      unlisten?.();
      unlistenClipper?.();
      unlistenExternal?.();
      unlistenTray?.();
    };
  });
</script>

<input
  type="file"
  multiple
  class="hidden-file-input"
  bind:this={mobileFileInput}
  onchange={handleMobileFilePicked}
/>

<div class={['app-frame', { resizing: resizing !== null }]}>
  {#if !isMobile}
    <MenuBar
      hasActiveNote={activeNote !== null}
      activeNoteIsTodo={activeNote?.is_todo ?? false}
      {showSidebar}
      {showNoteList}
      {editorMode}
      {listDensity}
      theme={settings.theme}
      themeAutoDetect={settings.theme_auto_detect}
      customKeymaps={settings.custom_keymaps ?? {}}
      {t}
      onNewNote={() => void handleCreateNote()}
      onNewTodo={() => void handleCreateTodo()}
      onNewNotebook={() => void handleCreateFolder(null)}
      onImportFormat={(fmt) => void handleImportFormat(fmt)}
      onExportAllFormat={(fmt) => void handleExportAllFormat(fmt, null)}
      onExportNoteFormat={(fmt) => void handleExportNoteFormat(fmt)}
      onPrintPdf={handlePrintPdf}
      onSyncNow={() => void handleSyncNow()}
      onFormat={handleFormatAction}
      onAttachFile={() => void handlePickAttachment()}
      onOpenFind={() => handleOpenFindInNote(false)}
      onFocusSearch={() => {
        showNoteList = true;
        queueMicrotask(() => noteListRef?.focusSearch());
      }}
      onToggleSidebar={() => (showSidebar = !showSidebar)}
      onToggleNoteList={() => (showNoteList = !showNoteList)}
      onCycleLayout={cycleEditorLayout}
      onSetEditorMode={handleModeChange}
      onSetListDensity={(d) => {
        listDensity = d;
        saveLayoutPrefs();
      }}
      onSetTheme={(th) => void handleSetTheme(th)}
      onToggleTodo={() => void handleToggleActiveIsTodo()}
      onToggleExternalEditor={() => void handleToggleExternalEditor()}
      onCopyMarkdownLink={() => void handleCopyMarkdownLink()}
      onOpenProperties={() => void handleOpenProperties()}
      onOpenShare={async () => {
        await flushPendingSave();
        showShare = true;
      }}
      onOpenHistory={async () => {
        await flushPendingSave();
        showHistory = true;
      }}
      onDeleteNote={() => void handleTrashActiveNote()}
      onOpenAttachments={() => (showAttachments = true)}
      onOpenSyncStatus={() => (showSyncStatus = true)}
      onOpenSettings={() => (showSettings = true)}
      onShowShortcuts={() => (infoDialog = 'shortcuts')}
      onShowAbout={() => (infoDialog = 'about')}
    />
  {/if}

  <main class={['shell', { mobile: isMobile }]}>
    {#if (!isMobile && showSidebar) || (isMobile && mobilePane === 'sidebar')}
      <div
        class="pane-wrapper sidebar-wrap"
        style={!isMobile ? `width: ${sidebarWidth}px` : undefined}
      >
        {#if isMobile}
          <div class="mobile-topbar">
            <span class="mobile-topbar-title">{t('mobile.openMenu')}</span>
            <button type="button" class="mobile-nav-btn" onclick={() => (mobilePane = 'list')}>
              {t('mobile.backToList')} →
            </button>
          </div>
        {/if}
        <Sidebar
          {folders}
          {tags}
          {filter}
          {totalNoteCount}
          {openTodoCount}
          {conflictCount}
          {trashCount}
          {syncing}
          {syncStatusText}
          {syncError}
          {syncDone}
          {t}
          onSelectFilter={handleSelectFilter}
          onCreateFolder={handleCreateFolder}
          onRenameFolder={handleRenameFolder}
          onDeleteFolder={handleDeleteFolder}
          onRenameTag={handleRenameTag}
          onDeleteTag={handleDeleteTag}
          onFolderContextMenu={openFolderContextMenu}
          onTagContextMenu={openTagContextMenu}
          onSyncNow={handleSyncNow}
          onOpenSettings={() => (showSettings = true)}
        />
      </div>

      {#if !isMobile}
        <!-- svelte-ignore a11y_no_noninteractive_element_interactions -->
        <div
          class={['resize-handle', { active: resizing === 'sidebar' }]}
          role="separator"
          aria-orientation="vertical"
          aria-label="Resize sidebar"
          onpointerdown={(e) => startResize('sidebar', e)}
        ></div>
      {/if}
    {/if}

    {#if (!isMobile && showNoteList) || (isMobile && mobilePane === 'list')}
      <div
        class="pane-wrapper list-wrap"
        style={!isMobile ? `width: ${noteListWidth}px` : undefined}
      >
        {#if isMobile}
          <div class="mobile-topbar">
            <button type="button" class="mobile-nav-btn" onclick={() => (mobilePane = 'sidebar')}>
              <Icon name="sidebar" size={14} /> {t('sidebar.notebooks')}
            </button>
            <div class="mobile-topbar-actions">
              <button
                type="button"
                class="mobile-nav-btn"
                disabled={syncing}
                onclick={handleSyncNow}
                aria-label={t('sidebar.sync')}
              >
                <Icon name="sync" size={14} />
              </button>
              <button
                type="button"
                class="mobile-nav-btn"
                onclick={() => (showSettings = true)}
                aria-label={t('sidebar.settings')}
              >
                <Icon name="settings" size={14} />
              </button>
            </div>
          </div>
        {/if}
        <NoteList
          bind:this={noteListRef}
          {notes}
          {trashedNotes}
          {isTrashView}
          {searchHits}
          {searchQuery}
          {selectedNoteId}
          {sort}
          density={listDensity}
          showSortButtons={settings.show_sort_order_buttons}
          showCheckboxChart={settings.show_checkbox_completion_chart}
          dateFormat={settings.date_format}
          timeFormat={settings.time_format}
          {t}
          onSearchChange={handleSearchChange}
          onSortChange={handleSortChange}
          onCreateNote={handleCreateNote}
          onCreateTodo={handleCreateTodo}
          onSelectNote={selectNote}
          onToggleTodo={handleToggleTodo}
          onRestoreNote={handleRestoreNote}
          onPurgeNote={handlePurgeNote}
          onEmptyTrash={handleEmptyTrash}
          onNoteContextMenu={openNoteContextMenu}
        />
      </div>

      {#if !isMobile}
        <!-- svelte-ignore a11y_no_noninteractive_element_interactions -->
        <div
          class={['resize-handle', { active: resizing === 'list' }]}
          role="separator"
          aria-orientation="vertical"
          aria-label="Resize note list"
          onpointerdown={(e) => startResize('list', e)}
        ></div>
      {/if}
    {/if}

    {#if !isMobile || mobilePane === 'editor'}
      <section class="editor-pane" aria-label="Note Editor">
        {#if e2eeStatus.enabled && !e2eeStatus.unlocked}
          <div class="e2ee-lock-banner">
            <span class="banner-label">
              <Icon name="lock" size={14} />
              <span>{t('e2ee.lockedBanner')}</span>
            </span>
            <div class="unlock-inline">
              <input
                type="password"
                class="unlock-input"
                bind:value={quickUnlockPass}
                placeholder={t('e2ee.passphrase')}
                onkeydown={(e) => {
                  if (e.key === 'Enter') {
                    e.preventDefault();
                    void handleQuickUnlock();
                  }
                }}
              />
              <button
                type="button"
                class="resolve-btn"
                disabled={quickUnlockBusy || !quickUnlockPass}
                onclick={() => void handleQuickUnlock()}
              >
                {t('e2ee.unlock')}
              </button>
            </div>
          </div>
        {/if}

        {#if activeNote}
          {#if activeNote.is_conflict}
            <div class="conflict-banner">
              <span class="banner-label">
                <Icon name="conflict" size={14} />
                <span>{t('editor.conflictBanner')}</span>
              </span>
              <button type="button" class="resolve-btn" onclick={handleResolveConflict}>
                {t('editor.resolveConflict')}
              </button>
            </div>
          {/if}

          <!-- Row 1: Authentic Joplin NoteTitleBar + NoteToolbar -->
          <header class="note-title-bar">
            {#if isMobile}
              <button
                type="button"
                class="mobile-back-btn"
                title={t('mobile.backToList')}
                onclick={async () => {
                  await flushPendingSave();
                  mobilePane = 'list';
                }}
              >
                <Icon name="back" size={15} />
              </button>
            {/if}

            {#if activeNote.is_todo}
              <input
                type="checkbox"
                class="header-todo-check"
                checked={activeNote.todo_completed !== null}
                onchange={() => activeNote && handleToggleTodo(activeNote.id)}
                aria-label={t('editor.toggleTodo')}
              />
            {/if}

            <input
              bind:this={titleInputEl}
              type="text"
              class="title-input"
              placeholder={t('editor.titlePlaceholder')}
              aria-label="Note title"
              value={editTitle}
              oninput={(e) => handleTitleInput((e.currentTarget as HTMLInputElement).value)}
              onkeydown={(e) => {
                if (e.key === 'Enter' || e.key === 'ArrowDown') {
                  e.preventDefault();
                  editorRef?.focus?.();
                }
              }}
            />

            <div class="note-title-info-group">
              {#if !isMobile}
                <span class="updated-time-label">
                  {formatFullTimestamp(activeNote.user_updated_time)}
                </span>
              {/if}

              {#if activeNote.is_todo && !isMobile}
                <input
                  type="date"
                  class="due-input"
                  title={t('editor.todoDue')}
                  value={formatDueInput(activeNote.todo_due)}
                  onchange={(e) => handleDueDateChange((e.currentTarget as HTMLInputElement).value)}
                />
              {/if}

              <div class="note-toolbar">
                {#if !isMobile}
                  <button
                    type="button"
                    class={['nt-btn', { active: !showSidebar }]}
                    title={`${t('menu.toggleSidebar')} (F10)`}
                    aria-label={t('menu.toggleSidebar')}
                    onclick={() => (showSidebar = !showSidebar)}
                  >
                    <Icon name="sidebar" size={15} />
                  </button>
                  <button
                    type="button"
                    class={['nt-btn', { active: !showNoteList }]}
                    title={`${t('menu.toggleNoteList')} (F11)`}
                    aria-label={t('menu.toggleNoteList')}
                    onclick={() => (showNoteList = !showNoteList)}
                  >
                    <Icon name="list" size={15} />
                  </button>
                {/if}

                <button
                  type="button"
                  class={['nt-btn', { active: activeNote.is_todo }]}
                  title={t('editor.toggleTodo')}
                  aria-label={t('editor.toggleTodo')}
                  onclick={handleToggleActiveIsTodo}
                >
                  <Icon name="todo" size={15} />
                </button>

                <button
                  type="button"
                  class="nt-btn"
                  title={`${t('menu.toggleEditorLayout')} (Ctrl+L)`}
                  aria-label={t('menu.toggleEditorLayout')}
                  onclick={cycleEditorLayout}
                >
                  <Icon
                    name={editorMode === 'preview'
                      ? 'layout-preview'
                      : editorMode === 'edit'
                        ? 'layout-edit'
                        : 'layout-split'}
                    size={15}
                  />
                </button>

                <button
                  type="button"
                  class="nt-btn"
                  title={t('editor.history')}
                  aria-label={t('editor.history')}
                  onclick={async () => {
                    await flushPendingSave();
                    showHistory = true;
                  }}
                >
                  <Icon name="history" size={15} />
                </button>

                <button
                  type="button"
                  class="nt-btn"
                  title={t('editor.share')}
                  aria-label={t('editor.share')}
                  onclick={async () => {
                    await flushPendingSave();
                    showShare = true;
                  }}
                >
                  <Icon name="share" size={15} />
                </button>

                {#if !isMobile}
                  <button
                    type="button"
                    class="nt-btn"
                    title={t('editor.exportNote')}
                    aria-label={t('editor.exportNote')}
                    onclick={handleExportActiveNote}
                  >
                    <Icon name="export" size={15} />
                  </button>
                {/if}

                <button
                  type="button"
                  class="nt-btn"
                  title={`${t('properties.title')} (Ctrl+Shift+I)`}
                  aria-label={t('properties.title')}
                  onclick={() => void handleOpenProperties()}
                >
                  <Icon name="info" size={15} />
                </button>

                <button
                  type="button"
                  class="nt-btn danger"
                  title={t('editor.deleteNote')}
                  aria-label={t('editor.deleteNote')}
                  onclick={handleTrashActiveNote}
                >
                  <Icon name="trash" size={15} />
                </button>
              </div>
            </div>
          </header>

          <!-- Row 2: Unified Joplin EditorToolbar (Markdown + Rich Text + ToggleEditorsButton) -->
          <EditorToolbar
            {isWysiwyg}
            {canGoBack}
            {canGoForward}
            isExternalEditing={isActiveExternalEditing}
            showExternalEditor={!isMobile}
            disabled={editorMode === 'preview'}
            {t}
            onBack={() => void goHistory(-1)}
            onForward={() => void goHistory(1)}
            onToggleExternalEditor={() => void handleToggleExternalEditor()}
            onFormat={handleFormatAction}
            onAttachFile={() => void handlePickAttachment()}
            onOpenFind={() => handleOpenFindInNote(false)}
            onToggleWysiwyg={toggleWysiwygMode}
          />

          <!-- Row 3: Editor / Viewer Workspace -->
          <div
            bind:this={workspaceEl}
            class={['editor-workspace', { split: editorMode === 'split' }]}
          >
            {#if editorMode === 'wysiwyg'}
              <div class="pane-col editor-col">
                <WysiwygEditor
                  bind:this={editorRef}
                  noteId={activeNote.id}
                  value={editBody}
                  {rendered}
                  dropHint={t('editor.dropHint')}
                  spellcheck={settings.editor_spellcheck}
                  enableTextPatterns={settings.editor_enable_text_patterns}
                  pastePreserveColors={settings.editor_paste_preserve_colors}
                  {t}
                  onChange={handleBodyChange}
                  onSaveShortcut={() => void flushPendingSave()}
                  onAttachFiles={handleAttachDroppedOrPastedFiles}
                />
              </div>
            {/if}

            {#if editorMode === 'edit' || editorMode === 'split'}
              <div
                class="pane-col editor-col"
                style={editorMode === 'split' ? `flex: 0 0 ${splitRatio}%` : undefined}
              >
                <CodeMirrorEditor
                  bind:this={editorRef}
                  noteId={activeNote.id}
                  value={editBody}
                  dropHint={t('editor.dropHint')}
                  autoMatchingBraces={settings.editor_auto_matching_braces}
                  highlightLine={settings.editor_highlight_active_line}
                  wordWrap={settings.editor_word_wrap}
                  showLineNumbers={settings.editor_line_numbers}
                  spellcheck={settings.editor_spellcheck}
                  dateFormat={settings.date_format}
                  timeFormat={settings.time_format}
                  {t}
                  onChange={handleBodyChange}
                  onSaveShortcut={() => void flushPendingSave()}
                  onAttachFiles={handleAttachDroppedOrPastedFiles}
                />
              </div>
            {/if}

            {#if editorMode === 'split'}
              <!-- svelte-ignore a11y_no_noninteractive_element_interactions -->
              <div
                class={['resize-handle', 'split-handle', { active: resizing === 'split' }]}
                role="separator"
                aria-orientation="vertical"
                aria-label="Resize split preview"
                onpointerdown={(e) => startResize('split', e)}
              ></div>
            {/if}

            {#if editorMode === 'preview' || editorMode === 'split'}
              <div class="pane-col preview-col">
                <MarkdownPreview
                  {rendered}
                  mediaPlayer={settings.markdown?.media_player ?? true}
                  showNoteLinkIcon={settings.notes_show_note_link_icon}
                  onOpenInternalLink={(id) => void handleInternalLink(id)}
                />
              </div>
            {/if}
          </div>

          <!-- Row 4: Authentic Joplin Bottom StatusBar + TagBar -->
          <footer class="editor-status-bar">
            <div class="tag-bar">
              <span class="tag-bar-icon" aria-hidden="true">
                <Icon name="tag" size={14} />
              </span>
              {#each activeNoteTags as tag (tag.id)}
                <span class="tag-pill">
                  <span>{tag.title}</span>
                  <button
                    type="button"
                    class="pill-x"
                    onclick={() => handleRemoveTagFromActiveNote(tag.id)}
                    aria-label="remove tag"
                  >
                    <Icon name="close" size={10} />
                  </button>
                </span>
              {/each}
              <input
                type="text"
                list="jot-existing-tags"
                class="tag-input"
                placeholder={t('editor.clickToAddTags')}
                bind:value={newTagInput}
                onkeydown={(e) => {
                  if (e.key === 'Enter') {
                    e.preventDefault();
                    void handleAddTagToActiveNote();
                  }
                }}
              />
              <datalist id="jot-existing-tags">
                {#each tags as tag (tag.id)}
                  <option value={tag.title}></option>
                {/each}
              </datalist>
            </div>

            <div class="status-meta">
              {#if isActiveExternalEditing}
                <button
                  type="button"
                  class="ext-badge"
                  title={t('editor.stopExternalEditor')}
                  onclick={() => void handleToggleExternalEditor()}
                >
                  <Icon name="external" size={11} />
                  <span>{t('editor.externalBadge')}</span>
                </button>
                <span class="status-sep">·</span>
              {/if}
              <button
                type="button"
                class="status-stats-btn"
                title={t('properties.title')}
                onclick={() => void handleOpenProperties()}
              >
                <span class="stat-words">{t('editor.statsWords', { words: bodyStats.words })}</span>
                <span class="stat-detail">
                  · {t('editor.statsCharsLines', { chars: bodyStats.charsNoSpaces, lines: bodyStats.lines })}
                </span>
              </button>
              <span class="status-sep">·</span>
              <span class="save-indicator">
                {saving ? t('editor.saving') : t('editor.saved')}
              </span>
            </div>
          </footer>
        {:else}
          <div class="empty-editor">
            <div class="empty-topbar">
              {#if !isMobile && (!showSidebar || !showNoteList)}
                <button
                  type="button"
                  class="nt-btn"
                  title={t('menu.toggleSidebar')}
                  onclick={() => (showSidebar = !showSidebar)}
                >
                  <Icon name="sidebar" size={15} />
                </button>
                <button
                  type="button"
                  class="nt-btn"
                  title={t('menu.toggleNoteList')}
                  onclick={() => (showNoteList = !showNoteList)}
                >
                  <Icon name="list" size={15} />
                </button>
              {/if}
            </div>
            <div class="empty-center">
              <p>{t('editor.noNoteSelected')}</p>
              {#if !isTrashView}
                <button type="button" class="empty-cta" onclick={handleCreateNote}>
                  <Icon name="plus" size={13} />
                  <span>{t('list.newNote')}</span>
                </button>
              {/if}
            </div>
          </div>
        {/if}
      </section>
    {/if}
  </main>
</div>

<!-- Right-click context menu for Note List items -->
{#if noteContextMenu}
  <div
    class="note-context-menu"
    role="menu"
    style="left: {noteContextMenu.x}px; top: {noteContextMenu.y}px"
  >
    <button
      type="button"
      role="menuitem"
      onclick={async () => {
        const target = noteContextMenu?.note;
        noteContextMenu = null;
        if (!target) return;
        await selectNote(target.id);
        await handleToggleActiveIsTodo();
      }}
    >
      <Icon name="todo" size={13} />
      <span>{t('editor.toggleTodo')}</span>
    </button>
    <button
      type="button"
      role="menuitem"
      onclick={async () => {
        const target = noteContextMenu?.note;
        noteContextMenu = null;
        if (!target) return;
        await selectNote(target.id);
        showHistory = true;
      }}
    >
      <Icon name="history" size={13} />
      <span>{t('editor.history')}</span>
    </button>
    <button
      type="button"
      role="menuitem"
      onclick={async () => {
        const target = noteContextMenu?.note;
        noteContextMenu = null;
        if (!target) return;
        await selectNote(target.id);
        showShare = true;
      }}
    >
      <Icon name="share" size={13} />
      <span>{t('editor.share')}</span>
    </button>
    <button
      type="button"
      role="menuitem"
      onclick={async () => {
        const target = noteContextMenu?.note;
        noteContextMenu = null;
        if (!target) return;
        await handleCopyMarkdownLink(target.id, target.title);
      }}
    >
      <Icon name="link" size={13} />
      <span>{t('properties.copyMarkdownLink')}</span>
    </button>
    {#if !isMobile}
      <button
        type="button"
        role="menuitem"
        onclick={async () => {
          const target = noteContextMenu?.note;
          noteContextMenu = null;
          if (!target) return;
          await selectNote(target.id);
          await handleToggleExternalEditor(target.id);
        }}
      >
        <Icon name="external" size={13} />
        <span>{t('editor.externalEditor')}</span>
      </button>
    {/if}
    <button
      type="button"
      role="menuitem"
      onclick={async () => {
        const target = noteContextMenu?.note;
        noteContextMenu = null;
        if (!target) return;
        await selectNote(target.id);
        await handleOpenProperties();
      }}
    >
      <Icon name="info" size={13} />
      <span>{t('properties.title')}</span>
    </button>
    <button
      type="button"
      role="menuitem"
      onclick={async () => {
        const target = noteContextMenu?.note;
        noteContextMenu = null;
        if (!target) return;
        await selectNote(target.id);
        await handleExportActiveNote();
      }}
    >
      <Icon name="export" size={13} />
      <span>{t('editor.exportNote')}</span>
    </button>
    <div class="ctx-sep" role="separator"></div>
    <button
      type="button"
      role="menuitem"
      class="danger"
      onclick={async () => {
        const target = noteContextMenu?.note;
        noteContextMenu = null;
        if (!target) return;
        await handleTrashNoteById(target.id);
      }}
    >
      <Icon name="trash" size={13} />
      <span>{t('editor.deleteNote')}</span>
    </button>
  </div>
{/if}

{#if folderContextMenu}
  <div
    class="note-context-menu"
    role="menu"
    style="left: {folderContextMenu.x}px; top: {folderContextMenu.y}px"
  >
    <button
      type="button"
      role="menuitem"
      onclick={async () => {
        const target = folderContextMenu?.folder;
        folderContextMenu = null;
        if (!target) return;
        await handleCreateFolder(target.id);
      }}
    >
      <Icon name="plus" size={13} />
      <span>{t('sidebar.newSubNotebook')}</span>
    </button>
    <button
      type="button"
      role="menuitem"
      onclick={async () => {
        const target = folderContextMenu?.folder;
        folderContextMenu = null;
        if (!target) return;
        await handleRenameFolder(target);
      }}
    >
      <Icon name="edit" size={13} />
      <span>{t('sidebar.renameNotebook')}</span>
    </button>
    <button
      type="button"
      role="menuitem"
      onclick={async () => {
        const target = folderContextMenu?.folder;
        folderContextMenu = null;
        if (!target) return;
        await handleExportFolder(target.id);
      }}
    >
      <Icon name="export" size={13} />
      <span>{t('sidebar.exportNotebook')}</span>
    </button>
    <div class="ctx-sep" role="separator"></div>
    <button
      type="button"
      role="menuitem"
      class="danger"
      onclick={async () => {
        const target = folderContextMenu?.folder;
        folderContextMenu = null;
        if (!target) return;
        await handleDeleteFolder(target);
      }}
    >
      <Icon name="trash" size={13} />
      <span>{t('sidebar.deleteNotebook')}</span>
    </button>
  </div>
{/if}

{#if tagContextMenu}
  <div
    class="note-context-menu"
    role="menu"
    style="left: {tagContextMenu.x}px; top: {tagContextMenu.y}px"
  >
    <button
      type="button"
      role="menuitem"
      onclick={async () => {
        const target = tagContextMenu?.tag;
        tagContextMenu = null;
        if (!target) return;
        await handleRenameTag(target);
      }}
    >
      <Icon name="edit" size={13} />
      <span>{t('sidebar.renameTag')}</span>
    </button>
    <button
      type="button"
      role="menuitem"
      class="danger"
      onclick={async () => {
        const target = tagContextMenu?.tag;
        tagContextMenu = null;
        if (!target) return;
        await handleDeleteTag(target);
      }}
    >
      <Icon name="trash" size={13} />
      <span>{t('sidebar.deleteTag')}</span>
    </button>
  </div>
{/if}

{#if showSettings}
  <SettingsModal
    {settings}
    {e2eeStatus}
    {t}
    onClose={() => (showSettings = false)}
    onSettingsUpdated={(next) => {
      settings = next;
      applySettingsToDom(next);
      if (activeNote) void updatePreview(editBody);
    }}
    onE2eeUpdated={(next, triggerSync) => {
      e2eeStatus = next;
      if (triggerSync) void handleSyncNow();
    }}
    onLoginCompleted={() => void handleSyncNow()}
    onDataChanged={() => void refreshAll(false)}
    onCustomCssSaved={(kind, css) => injectCustomCss(kind, css)}
    onImportFormat={(fmt) => void handleImportFormat(fmt)}
    onExportFormat={(fmt) => void handleExportAllFormat(fmt, null)}
  />
{/if}

{#if showAttachments}
  <AttachmentsModal
    {t}
    onClose={() => (showAttachments = false)}
    onNavigateNote={(id) => {
      showAttachments = false;
      void selectNote(id);
    }}
  />
{/if}

{#if showSyncStatus}
  <SyncStatusModal
    {t}
    onClose={() => (showSyncStatus = false)}
    onSyncNow={() => void handleSyncNow()}
  />
{/if}

{#if showHistory && activeNote}
  <HistoryModal
    noteId={activeNote.id}
    noteTitle={editTitle}
    {t}
    onClose={() => (showHistory = false)}
    onRestored={() => {
      if (activeNote) void selectNote(activeNote.id);
      void refreshAll(true);
    }}
  />
{/if}

{#if showShare && activeNote}
  <ShareModal
    noteId={activeNote.id}
    noteTitle={editTitle}
    serverUrl={settings.server_url}
    loggedIn={Boolean(settings.auth_token)}
    {e2eeStatus}
    {t}
    onClose={() => (showShare = false)}
  />
{/if}

{#if showProperties && activeNote}
  <NotePropertiesModal
    note={activeNote}
    body={editBody}
    title={editTitle}
    {folders}
    revisionCount={propertiesRevisionCount}
    {t}
    onClose={() => (showProperties = false)}
    onMoveToFolder={handleMoveActiveNoteToFolder}
    onOpenHistory={() => {
      showProperties = false;
      showHistory = true;
    }}
  />
{/if}

{#if infoDialog}
  <div class="info-backdrop" role="dialog" aria-modal="true">
    <div class="info-card">
      <div class="info-header">
        <h2>{infoDialog === 'shortcuts' ? t('menu.shortcuts') : t('menu.about')}</h2>
        <button type="button" class="info-close" onclick={() => (infoDialog = null)}>
          <Icon name="close" size={14} />
        </button>
      </div>
      <div class="info-body">
        {#if infoDialog === 'shortcuts'}
          <pre class="shortcuts-list">{t('menu.shortcutsBody')}</pre>
        {:else}
          <p>{t('menu.aboutBody')}</p>
        {/if}
      </div>
      <div class="info-footer">
        <button type="button" class="btn-ok" onclick={() => (infoDialog = null)}>
          {t('settings.close')}
        </button>
      </div>
    </div>
  </div>
{/if}

<style>
  .hidden-file-input {
    display: none;
  }

  .app-frame {
    display: flex;
    flex-direction: column;
    width: 100%;
    height: 100%;
    overflow: hidden;
    background: var(--j-bg-1);
  }

  .app-frame.resizing {
    cursor: col-resize;
    user-select: none;
  }

  .shell {
    flex: 1;
    min-height: 0;
    display: flex;
    width: 100%;
    overflow: hidden;
  }

  .pane-wrapper {
    display: flex;
    flex-direction: column;
    height: 100%;
    flex-shrink: 0;
    min-width: 0;
  }

  .shell.mobile .pane-wrapper {
    width: 100%;
    flex: 1;
    min-width: 0;
  }

  /* Crisp 1px divider with wider grab area for dragging pane widths */
  .resize-handle {
    width: 1px;
    background: var(--j-divider);
    position: relative;
    flex-shrink: 0;
    cursor: col-resize;
    z-index: 10;
  }

  .resize-handle::after {
    content: '';
    position: absolute;
    top: 0;
    bottom: 0;
    left: -3px;
    right: -3px;
  }

  .resize-handle:hover,
  .resize-handle.active {
    background: var(--j-color-4);
  }

  .mobile-topbar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 8px 12px;
    background: var(--j-bg-3);
    border-bottom: 1px solid var(--j-divider);
    flex-shrink: 0;
  }

  .mobile-topbar-title {
    font-weight: 600;
    font-size: 14px;
  }

  .mobile-topbar-actions {
    display: flex;
    gap: 6px;
  }

  .mobile-nav-btn,
  .mobile-back-btn {
    padding: 4px 9px;
    border-radius: 3px;
    border: 1px solid var(--j-divider);
    background: var(--j-bg-1);
    font-size: 12.5px;
    display: inline-flex;
    align-items: center;
    gap: 5px;
  }

  .editor-pane {
    flex: 1;
    min-width: 0;
    height: 100%;
    display: flex;
    flex-direction: column;
    background: var(--j-bg-1);
  }

  .e2ee-lock-banner,
  .conflict-banner {
    display: flex;
    align-items: center;
    justify-content: space-between;
    flex-wrap: wrap;
    gap: 10px;
    padding: 7px 14px;
    font-size: 12.5px;
    border-bottom: 1px solid var(--j-divider);
    flex-shrink: 0;
  }

  .e2ee-lock-banner {
    background: var(--j-bg-4-dimmed);
    color: var(--j-color-1);
  }

  .conflict-banner {
    background: var(--j-warn-bg);
    color: var(--j-warn-text);
  }

  .banner-label {
    display: inline-flex;
    align-items: center;
    gap: 7px;
  }

  .unlock-inline {
    display: flex;
    align-items: center;
    gap: 6px;
  }

  .unlock-input {
    height: 26px;
    padding: 0 8px;
    width: 190px;
    font-size: 12px;
  }

  .resolve-btn {
    height: 26px;
    padding: 0 10px;
    border-radius: 3px;
    background: var(--j-bg-4);
    color: var(--j-color-1);
    border: 1px solid var(--j-border-4);
    font-size: 12px;
    font-weight: 500;
  }

  /* Row 1: Authentic Joplin NoteTitleBar */
  .note-title-bar {
    display: flex;
    align-items: center;
    gap: 8px;
    min-height: 42px;
    padding: 3px 10px 3px 14px;
    background: var(--j-bg-1);
    flex-shrink: 0;
  }

  .header-todo-check {
    appearance: none;
    -webkit-appearance: none;
    width: 13.5px;
    height: 13.5px;
    margin: 0;
    border: 1px solid color-mix(in srgb, var(--j-color-3) 68%, transparent);
    border-radius: 2px;
    background: var(--j-bg-1);
    cursor: pointer;
    flex-shrink: 0;
    position: relative;
  }

  .header-todo-check:hover {
    border-color: var(--j-color-4);
  }

  .header-todo-check:checked {
    border-color: var(--j-color-3);
    background: color-mix(in srgb, var(--j-color-3) 14%, var(--j-bg-1));
  }

  .header-todo-check:checked::after {
    content: '';
    position: absolute;
    left: 3.5px;
    top: 1px;
    width: 3.5px;
    height: 7.5px;
    border: solid var(--j-color-1);
    border-width: 0 1.5px 1.5px 0;
    transform: rotate(45deg);
  }

  .title-input {
    flex: 1;
    min-width: 120px;
    border: none;
    background: transparent;
    color: var(--j-color-1);
    font-size: 18px;
    font-weight: 700;
    padding: 4px 2px;
    height: 36px;
  }

  .title-input::placeholder {
    color: var(--j-color-faded);
    font-weight: 500;
  }

  .note-title-info-group {
    display: flex;
    align-items: center;
    gap: 8px;
    flex-shrink: 0;
  }

  .updated-time-label {
    font-size: 12px;
    color: var(--j-color-faded);
    white-space: nowrap;
    font-variant-numeric: tabular-nums;
  }

  @media (max-width: 1020px) {
    .updated-time-label {
      display: none;
    }
  }

  .due-input {
    height: 25px;
    padding: 0 6px;
    font-size: 11.5px;
    font-variant-numeric: tabular-nums;
  }

  .note-toolbar {
    display: inline-flex;
    align-items: center;
    gap: 2px;
  }

  .nt-btn {
    width: 26px;
    height: 26px;
    border-radius: 3px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-3);
    transition: background-color 0.1s ease;
  }

  .nt-btn:hover {
    background: var(--j-hover-3);
    color: var(--j-color-1);
  }

  .nt-btn.active {
    background: var(--j-bg-4-dimmed);
    color: var(--j-color-4);
  }

  .nt-btn.danger:hover {
    background: var(--j-danger-bg);
    color: var(--j-danger);
  }

  /* Row 3: Editor / Viewer split workspace */
  .editor-workspace {
    flex: 1;
    min-height: 0;
    display: flex;
    background: var(--j-bg-1);
  }

  .pane-col {
    flex: 1;
    min-width: 0;
    height: 100%;
    overflow: hidden;
  }

  /* Row 4: Authentic Joplin bottom StatusBar & TagBar */
  .editor-status-bar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
    min-height: 36px;
    padding: 4px 12px 4px 12px;
    background: var(--j-bg-1);
    border-top: 1px solid var(--j-divider);
    flex-shrink: 0;
  }

  .tag-bar {
    display: flex;
    align-items: center;
    flex-wrap: nowrap;
    overflow-x: auto;
    gap: 6px;
    flex: 1;
    min-width: 0;
  }

  .tag-bar-icon {
    display: inline-flex;
    align-items: center;
    color: var(--j-color-3);
    margin-right: 2px;
    flex-shrink: 0;
  }

  .tag-pill {
    display: inline-flex;
    align-items: center;
    gap: 5px;
    padding: 3px 9px;
    border-radius: 100px;
    background: var(--j-bg-3);
    color: var(--j-color-3);
    font-size: 12px;
    line-height: 1.2;
    flex-shrink: 0;
  }

  .pill-x {
    width: 14px;
    height: 14px;
    border-radius: 50%;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: inherit;
    opacity: 0.6;
  }

  .pill-x:hover {
    opacity: 1;
    background: var(--j-hover-3);
  }

  .tag-input {
    border: none;
    background: transparent;
    font-size: 12px;
    color: var(--j-color-1);
    padding: 2px 4px;
    min-width: 120px;
    flex: 1;
  }

  .tag-input::placeholder {
    color: var(--j-color-faded);
  }

  .status-meta {
    display: inline-flex;
    align-items: center;
    gap: 6px;
    font-size: 11.5px;
    color: var(--j-color-faded);
    white-space: nowrap;
    flex-shrink: 0;
    font-variant-numeric: tabular-nums;
  }

  .status-sep {
    opacity: 0.6;
  }

  .status-stats-btn {
    color: var(--j-color-faded);
    padding: 2px 5px;
    border-radius: 3px;
    font-size: 11.5px;
    display: inline-flex;
    align-items: center;
    gap: 4px;
  }

  .status-stats-btn:hover {
    background: var(--j-hover-3-dim);
    color: var(--j-color-1);
  }

  @media (max-width: 1020px) {
    .stat-detail {
      display: none;
    }
  }

  .ext-badge {
    display: inline-flex;
    align-items: center;
    gap: 4px;
    padding: 2px 7px;
    border-radius: 100px;
    background: var(--j-bg-4-dimmed);
    color: var(--j-color-4);
    font-size: 11px;
    font-weight: 500;
  }

  .ext-badge:hover {
    background: var(--j-hover-3);
  }

  .empty-editor {
    flex: 1;
    display: flex;
    flex-direction: column;
    background: var(--j-bg-1);
  }

  .empty-topbar {
    padding: 8px 10px;
    display: flex;
    gap: 4px;
  }

  .empty-center {
    flex: 1;
    display: flex;
    flex-direction: column;
    align-items: center;
    justify-content: center;
    gap: 12px;
    color: var(--j-color-faded);
  }

  .empty-cta {
    height: 30px;
    padding: 0 14px;
    border-radius: 3px;
    background: var(--j-bg-5);
    color: var(--j-color-5);
    font-weight: 500;
    display: inline-flex;
    align-items: center;
    gap: 6px;
  }

  .empty-cta:hover {
    background: var(--j-bg-5-hover);
  }

  /* Note list context menu */
  .note-context-menu {
    position: fixed;
    min-width: 180px;
    padding: 4px 0;
    background: var(--j-bg-1);
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    box-shadow: var(--shadow-popover);
    z-index: 80;
    display: flex;
    flex-direction: column;
  }

  .note-context-menu button {
    display: flex;
    align-items: center;
    gap: 8px;
    height: 28px;
    padding: 0 12px;
    font-size: 12.5px;
    color: var(--j-color-1);
    text-align: left;
  }

  .note-context-menu button:hover {
    background: var(--j-hover-3);
  }

  .note-context-menu button.danger {
    color: var(--j-danger);
  }

  .ctx-sep {
    height: 1px;
    background: var(--j-divider);
    margin: 4px 0;
  }

  /* Info / Shortcuts dialog */
  .info-backdrop {
    position: fixed;
    inset: 0;
    background: rgba(0, 0, 0, 0.45);
    display: flex;
    align-items: center;
    justify-content: center;
    z-index: 120;
  }

  .info-card {
    width: 420px;
    max-width: 92vw;
    background: var(--j-bg-1);
    border: 1px solid var(--j-divider);
    border-radius: 5px;
    box-shadow: var(--shadow-modal);
    overflow: hidden;
  }

  .info-header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 12px 16px;
    border-bottom: 1px solid var(--j-divider);
  }

  .info-header h2 {
    margin: 0;
    font-size: 15px;
  }

  .info-close {
    width: 26px;
    height: 26px;
    border-radius: 3px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-faded);
  }

  .info-close:hover {
    background: var(--j-hover-3-dim);
    color: var(--j-color-1);
  }

  .info-body {
    padding: 16px;
    font-size: 13px;
    line-height: 1.6;
  }

  .info-body p {
    margin: 0;
  }

  .shortcuts-list {
    margin: 0;
    font-family: var(--font-mono);
    font-size: 12.5px;
    line-height: 1.8;
    white-space: pre-wrap;
  }

  .info-footer {
    padding: 10px 16px;
    border-top: 1px solid var(--j-divider);
    background: var(--j-bg-3);
    display: flex;
    justify-content: flex-end;
  }

  .btn-ok {
    height: 28px;
    padding: 0 14px;
    border-radius: 3px;
    background: var(--j-bg-5);
    color: var(--j-color-5);
    font-size: 12.5px;
    font-weight: 500;
  }
</style>
