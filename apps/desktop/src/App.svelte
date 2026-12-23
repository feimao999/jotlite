<script lang="ts">
  import { onMount } from 'svelte';
  import { open, save } from '@tauri-apps/plugin-dialog';
  import Sidebar from './lib/components/Sidebar.svelte';
  import NoteList from './lib/components/NoteList.svelte';
  import CodeMirrorEditor from './lib/components/CodeMirrorEditor.svelte';
  import WysiwygEditor from './lib/components/WysiwygEditor.svelte';
  import MarkdownPreview from './lib/components/MarkdownPreview.svelte';
  import SettingsModal from './lib/components/SettingsModal.svelte';
  import HistoryModal from './lib/components/HistoryModal.svelte';
  import ShareModal from './lib/components/ShareModal.svelte';
  import * as api from './lib/api';
  import { translate } from './i18n';
  import type {
    AppSettings,
    E2eeStatus,
    EditorMode,
    FolderSummary,
    FolderTreeItem,
    Note,
    NoteSort,
    NoteSummary,
    RenderedMarkdown,
    SearchHit,
    SidebarFilter,
    Tag,
    TagSummary,
    TrashedNoteSummary,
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
  let sort = $state<NoteSort>('updated_desc');
  let saving = $state(false);
  let syncing = $state(false);
  let syncStatusText = $state('');
  let showSettings = $state(false);
  let showHistory = $state(false);
  let showShare = $state(false);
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
  let editorRef: { insertAtCursor: (s: string) => void | Promise<void> } | undefined = $state();

  let settings = $state<AppSettings>({
    server_url: '',
    email: '',
    auth_token: '',
    sync_interval_secs: 300,
    theme: 'system',
    locale: 'zh-CN',
    clipper_enabled: true,
    clipper_port: 41184,
    clipper_token: '',
  });

  let saveTimer: ReturnType<typeof setTimeout> | undefined;
  let renderTimer: ReturnType<typeof setTimeout> | undefined;
  let searchTimer: ReturnType<typeof setTimeout> | undefined;

  const t = (key: string, vars?: Record<string, string | number>) =>
    translate(settings.locale, key, vars);

  let totalNoteCount = $derived(folders.reduce((acc, f) => acc + f.note_count, 0));
  let isTrashView = $derived(filter.kind === 'trash');

  function applyTheme(theme: AppSettings['theme']) {
    document.documentElement.dataset.theme = theme;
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
    if (mode !== 'edit' && activeNote) {
      void updatePreview(editBody);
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
  }

  async function handleCreateTodo() {
    await flushPendingSave();
    const created = await api.createTodo(targetFolderForNewItem(), '', '', null);
    if (filter.kind === 'trash' || filter.kind === 'conflicts') {
      filter = { kind: 'todos' };
    }
    await refreshAll(true);
    await selectNote(created.id);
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

  async function handleTrashActiveNote() {
    if (!activeNote) return;
    if (!window.confirm(t('editor.confirmDeleteNote'))) return;
    const targetId = activeNote.id;
    if (saveTimer) {
      clearTimeout(saveTimer);
      saveTimer = undefined;
    }
    await api.trashNote(targetId);
    selectedNoteId = null;
    activeNote = null;
    activeNoteTags = [];
    await refreshAll(false);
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

  async function handleAttachDroppedOrPastedFiles(files: FileList | File[]): Promise<string[]> {
    const snippets: string[] = [];
    for (const file of Array.from(files)) {
      const buf = await file.arrayBuffer();
      const name = file.name || `pasted-${Date.now()}.png`;
      const res = await api.attachBytes(name, file.type || '', new Uint8Array(buf));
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

  async function handleExportActiveNote() {
    if (!activeNote) return;
    await flushPendingSave();
    const dir = await open({ directory: true, multiple: false });
    if (!dir || typeof dir !== 'string') return;
    const report = await api.exportNoteMd(activeNote.id, dir);
    syncStatusText = t('editor.exported', { dir: report.output_dir });
  }

  async function handleInternalLink(id: string) {
    const targetNote = await api.getNote(id);
    if (targetNote && targetNote.deleted_time === null) {
      await selectNote(id);
      return;
    }
    // Otherwise check if it's an attachment resource and offer native save dialog.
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
      syncStatusText = t('sync.status.error', { message: String(err) });
    } finally {
      quickUnlockBusy = false;
    }
  }

  async function handleSyncNow() {
    if (syncing) return;
    await flushPendingSave();
    syncing = true;
    try {
      const report = await api.syncNow();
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
      syncStatusText = t('sync.status.error', { message: String(err) });
      await refreshE2eeStatus();
    } finally {
      syncing = false;
    }
  }

  onMount(() => {
    let unlisten: (() => void) | undefined;
    let unlistenClipper: (() => void) | undefined;
    const mq = window.matchMedia('(max-width: 820px)');
    const syncMobile = () => {
      isMobile = mq.matches;
      if (isMobile && editorMode === 'split') {
        editorMode = 'edit';
      }
    };
    syncMobile();
    mq.addEventListener('change', syncMobile);

    void (async () => {
      settings = await api.getSettings();
      applyTheme(settings.theme);
      syncStatusText = t('sync.status.idle');

      await Promise.all([refreshAll(false), refreshE2eeStatus()]);
      if (!isMobile && notes.length > 0 && !selectedNoteId) {
        await selectNote(notes[0].id, false);
      }

      unlistenClipper = await api.onClipperNoteCreated(() => {
        void refreshAll(true);
      });

      unlisten = await api.onSyncProgress((progress) => {
        switch (progress.stage) {
          case 'started':
            syncing = true;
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
            syncStatusText = t('sync.status.done', {
              pushed: progress.report.pushed,
              pulled: progress.report.pulled,
              conflicts: progress.report.conflicts,
            });
            void Promise.all([refreshAll(true), refreshE2eeStatus()]);
            break;
          case 'failed':
            syncing = false;
            syncStatusText = t('sync.status.error', { message: progress.message });
            void refreshE2eeStatus();
            break;
        }
      });
    })();

    return () => {
      mq.removeEventListener('change', syncMobile);
      unlisten?.();
      unlistenClipper?.();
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

<main class={['shell', { mobile: isMobile }]}>
  {#if !isMobile || mobilePane === 'sidebar'}
    <div class="pane-wrapper sidebar-wrap">
      {#if isMobile}
        <div class="mobile-topbar">
          <span class="mobile-topbar-title">{t('mobile.openMenu')}</span>
          <button class="mobile-nav-btn" onclick={() => (mobilePane = 'list')}>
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
        {t}
        onSelectFilter={handleSelectFilter}
        onCreateFolder={handleCreateFolder}
        onRenameFolder={handleRenameFolder}
        onDeleteFolder={handleDeleteFolder}
        onRenameTag={handleRenameTag}
        onDeleteTag={handleDeleteTag}
        onSyncNow={handleSyncNow}
        onOpenSettings={() => (showSettings = true)}
      />
    </div>
  {/if}

  {#if !isMobile || mobilePane === 'list'}
    <div class="pane-wrapper list-wrap">
      {#if isMobile}
        <div class="mobile-topbar">
          <button class="mobile-nav-btn" onclick={() => (mobilePane = 'sidebar')}>
            ☰ {t('sidebar.notebooks')}
          </button>
          <div class="mobile-topbar-actions">
            <button class="mobile-nav-btn" disabled={syncing} onclick={handleSyncNow}>
              {syncing ? '…' : '↻'}
            </button>
            <button class="mobile-nav-btn" onclick={() => (showSettings = true)}>⚙</button>
          </div>
        </div>
      {/if}
      <NoteList
        {notes}
        {trashedNotes}
        {isTrashView}
        {searchHits}
        {searchQuery}
        {selectedNoteId}
        {sort}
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
      />
    </div>
  {/if}

  {#if !isMobile || mobilePane === 'editor'}
    <section class="editor-pane">
      {#if e2eeStatus.enabled && !e2eeStatus.unlocked}
        <div class="e2ee-lock-banner">
          <span>{t('e2ee.lockedBanner')}</span>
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
            <span>⚠ {t('editor.conflictBanner')}</span>
            <button class="resolve-btn" onclick={handleResolveConflict}>
              {t('editor.resolveConflict')}
            </button>
          </div>
        {/if}

        <header class="editor-header">
          {#if isMobile}
            <button
              class="mobile-back-btn"
              title={t('mobile.backToList')}
              onclick={async () => {
                await flushPendingSave();
                mobilePane = 'list';
              }}
            >
              ←
            </button>
          {/if}

          {#if activeNote.is_todo}
            <input
              type="checkbox"
              class="header-todo-check"
              checked={activeNote.todo_completed !== null}
              onchange={() => activeNote && handleToggleTodo(activeNote.id)}
            />
          {/if}

          <input
            type="text"
            class="title-input"
            placeholder={t('editor.titlePlaceholder')}
            value={editTitle}
            oninput={(e) => handleTitleInput((e.currentTarget as HTMLInputElement).value)}
          />

          <div class="editor-controls">
            {#if !isMobile}
              <span class="save-indicator">
                {saving ? t('editor.saving') : t('editor.saved')}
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

            <button
              class={['tool-btn', { active: activeNote.is_todo }]}
              title={t('editor.toggleTodo')}
              onclick={handleToggleActiveIsTodo}
            >
              ☑
            </button>

            <button class="tool-btn" title={t('editor.attachFile')} onclick={handlePickAttachment}>
              📎
            </button>

            <button
              class="tool-btn"
              title={t('editor.history')}
              onclick={async () => {
                await flushPendingSave();
                showHistory = true;
              }}
            >
              🕒
            </button>

            <button
              class="tool-btn"
              title={t('editor.share')}
              onclick={async () => {
                await flushPendingSave();
                showShare = true;
              }}
            >
              🔗
            </button>

            {#if !isMobile}
              <button
                class="tool-btn"
                title={t('editor.exportNote')}
                onclick={handleExportActiveNote}
              >
                📤
              </button>
            {/if}

            <div class="mode-group">
              <button
                class={{ active: editorMode === 'edit' }}
                onclick={() => handleModeChange('edit')}
              >
                {t('editor.mode.edit')}
              </button>
              {#if !isMobile}
                <button
                  class={{ active: editorMode === 'split' }}
                  onclick={() => handleModeChange('split')}
                >
                  {t('editor.mode.split')}
                </button>
              {/if}
              <button
                class={{ active: editorMode === 'wysiwyg' }}
                onclick={() => handleModeChange('wysiwyg')}
              >
                {t('editor.mode.wysiwyg')}
              </button>
              <button
                class={{ active: editorMode === 'preview' }}
                onclick={() => handleModeChange('preview')}
              >
                {t('editor.mode.preview')}
              </button>
            </div>

          <button
            class="delete-note-btn"
            title={t('editor.deleteNote')}
            onclick={handleTrashActiveNote}
          >
            🗑
          </button>
        </div>
      </header>

      <div class="tag-bar">
        {#each activeNoteTags as tag (tag.id)}
          <span class="tag-pill">
            #{tag.title}
            <button
              class="pill-x"
              onclick={() => handleRemoveTagFromActiveNote(tag.id)}
              aria-label="remove tag"
            >
              ×
            </button>
          </span>
        {/each}
        <input
          type="text"
          list="jot-existing-tags"
          class="tag-input"
          placeholder={t('editor.tagPlaceholder')}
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

      <div class={['editor-workspace', { split: editorMode === 'split' }]}>
        {#if editorMode === 'wysiwyg'}
          <div class="pane-col editor-col">
            <WysiwygEditor
              bind:this={editorRef}
              noteId={activeNote.id}
              value={editBody}
              {rendered}
              dropHint={t('editor.dropHint')}
              {t}
              onChange={handleBodyChange}
              onSaveShortcut={() => void flushPendingSave()}
              onAttachFiles={handleAttachDroppedOrPastedFiles}
            />
          </div>
        {/if}

        {#if editorMode === 'edit' || editorMode === 'split'}
          <div class="pane-col editor-col">
            <CodeMirrorEditor
              bind:this={editorRef}
              noteId={activeNote.id}
              value={editBody}
              dropHint={t('editor.dropHint')}
              onChange={handleBodyChange}
              onSaveShortcut={() => void flushPendingSave()}
              onAttachFiles={handleAttachDroppedOrPastedFiles}
            />
          </div>
        {/if}

        {#if editorMode === 'preview' || editorMode === 'split'}
          <div class="pane-col preview-col">
            <MarkdownPreview {rendered} onOpenInternalLink={(id) => void handleInternalLink(id)} />
          </div>
        {/if}
      </div>
    {:else}
      <div class="empty-editor">
        <p>{t('editor.noNoteSelected')}</p>
        {#if !isTrashView}
          <button class="empty-cta" onclick={handleCreateNote}>+ {t('list.newNote')}</button>
        {/if}
      </div>
      {/if}
    </section>
  {/if}
</main>

{#if showSettings}
  <SettingsModal
    {settings}
    {e2eeStatus}
    {t}
    onClose={() => (showSettings = false)}
    onSettingsUpdated={(next) => {
      settings = next;
      applyTheme(next.theme);
    }}
    onE2eeUpdated={(next, triggerSync) => {
      e2eeStatus = next;
      if (triggerSync) void handleSyncNow();
    }}
    onLoginCompleted={() => void handleSyncNow()}
    onDataChanged={() => void refreshAll(false)}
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

<style>
  .hidden-file-input {
    display: none;
  }

  .pane-wrapper {
    display: flex;
    flex-direction: column;
    height: 100%;
    flex-shrink: 0;
  }

  .shell.mobile .pane-wrapper {
    width: 100%;
    flex: 1;
    min-width: 0;
  }

  .mobile-topbar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 8px 12px;
    background: var(--bg-sidebar);
    border-bottom: 1px solid var(--border);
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
    padding: 5px 10px;
    border-radius: 6px;
    border: 1px solid var(--border);
    background: var(--bg-app);
    font-size: 13px;
    font-weight: 500;
  }

  .mobile-back-btn {
    padding: 4px 8px;
    flex-shrink: 0;
  }

  .e2ee-lock-banner {
    display: flex;
    align-items: center;
    justify-content: space-between;
    flex-wrap: wrap;
    gap: 10px;
    padding: 8px 14px;
    background: var(--bg-active);
    color: var(--text-primary);
    font-size: 12.5px;
    border-bottom: 1px solid var(--border);
  }

  .unlock-inline {
    display: flex;
    align-items: center;
    gap: 6px;
  }

  .unlock-input {
    padding: 4px 8px;
    width: 190px;
    font-size: 12px;
  }

  .shell {
    display: flex;
    width: 100%;
    height: 100%;
    overflow: hidden;
  }

  .editor-pane {
    flex: 1;
    min-width: 0;
    height: 100%;
    display: flex;
    flex-direction: column;
    background: var(--bg-editor);
  }

  .conflict-banner {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 8px 14px;
    background: var(--conflict-bg);
    color: var(--conflict-text);
    font-size: 13px;
    border-bottom: 1px solid var(--border);
  }

  .resolve-btn {
    padding: 4px 10px;
    border-radius: 6px;
    background: var(--bg-app);
    color: var(--text-primary);
    border: 1px solid var(--border);
    font-size: 12px;
    font-weight: 500;
  }

  .editor-header {
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 8px 14px;
    border-bottom: 1px solid var(--border);
  }

  .header-todo-check {
    width: 17px;
    height: 17px;
    accent-color: var(--accent);
    cursor: pointer;
    flex-shrink: 0;
  }

  .title-input {
    flex: 1;
    min-width: 0;
    border: none;
    background: transparent;
    font-size: 17px;
    font-weight: 600;
    padding: 4px 2px;
  }

  .editor-controls {
    display: flex;
    align-items: center;
    gap: 6px;
    flex-shrink: 0;
  }

  .save-indicator {
    font-size: 11.5px;
    color: var(--text-muted);
    margin-right: 2px;
  }

  .due-input {
    padding: 3px 6px;
    font-size: 12px;
  }

  .tool-btn {
    padding: 4px 7px;
    border-radius: 6px;
    font-size: 14px;
    color: var(--text-secondary);
  }

  .tool-btn:hover {
    background: var(--bg-hover);
    color: var(--text-primary);
  }

  .tool-btn.active {
    background: var(--bg-active);
    color: var(--accent);
  }

  .mode-group {
    display: inline-flex;
    border: 1px solid var(--border);
    border-radius: 6px;
    overflow: hidden;
  }

  .mode-group button {
    padding: 4px 9px;
    font-size: 12px;
    color: var(--text-secondary);
  }

  .mode-group button.active {
    background: var(--bg-active);
    color: var(--accent);
    font-weight: 600;
  }

  .delete-note-btn {
    padding: 4px 7px;
    border-radius: 6px;
    font-size: 14px;
    color: var(--text-muted);
  }

  .delete-note-btn:hover {
    background: var(--bg-hover);
    color: var(--danger);
  }

  .tag-bar {
    display: flex;
    align-items: center;
    flex-wrap: wrap;
    gap: 6px;
    padding: 5px 14px;
    border-bottom: 1px solid var(--border);
    background: var(--bg-list);
  }

  .tag-pill {
    display: inline-flex;
    align-items: center;
    gap: 4px;
    padding: 2px 7px;
    border-radius: 12px;
    background: var(--bg-active);
    color: var(--accent);
    font-size: 11.5px;
    font-weight: 500;
  }

  .pill-x {
    font-size: 12px;
    line-height: 1;
    color: inherit;
    opacity: 0.7;
  }

  .pill-x:hover {
    opacity: 1;
  }

  .tag-input {
    border: none;
    background: transparent;
    font-size: 12px;
    padding: 2px 4px;
    min-width: 140px;
    flex: 1;
  }

  .editor-workspace {
    flex: 1;
    min-height: 0;
    display: flex;
  }

  .pane-col {
    flex: 1;
    min-width: 0;
    height: 100%;
    overflow: hidden;
  }

  .editor-workspace.split .editor-col {
    border-right: 1px solid var(--border);
  }

  .empty-editor {
    flex: 1;
    display: flex;
    flex-direction: column;
    align-items: center;
    justify-content: center;
    gap: 14px;
    color: var(--text-muted);
  }

  .empty-cta {
    padding: 8px 16px;
    border-radius: 8px;
    background: var(--accent);
    color: #fff;
    font-weight: 500;
  }

  .empty-cta:hover {
    background: var(--accent-hover);
  }
</style>
