<script lang="ts">
  import { onMount } from 'svelte';
  import Sidebar from './lib/components/Sidebar.svelte';
  import NoteList from './lib/components/NoteList.svelte';
  import CodeMirrorEditor from './lib/components/CodeMirrorEditor.svelte';
  import MarkdownPreview from './lib/components/MarkdownPreview.svelte';
  import SettingsModal from './lib/components/SettingsModal.svelte';
  import * as api from './lib/api';
  import { translate } from './i18n';
  import type {
    AppSettings,
    EditorMode,
    FolderSummary,
    FolderTreeItem,
    Note,
    NoteSort,
    NoteSummary,
    RenderedMarkdown,
    SearchHit,
  } from './lib/types';

  let folders = $state<FolderSummary[]>([]);
  let notes = $state<NoteSummary[]>([]);
  let searchQuery = $state('');
  let searchHits = $state<SearchHit[] | null>(null);
  let selectedFolderId = $state<string | null>(null);
  let selectedNoteId = $state<string | null>(null);
  let activeNote = $state<Note | null>(null);
  let editTitle = $state('');
  let editBody = $state('');
  let rendered = $state<RenderedMarkdown>({ html: '', has_math: false, has_mermaid: false });
  let editorMode = $state<EditorMode>('split');
  let sort = $state<NoteSort>('updated_desc');
  let saving = $state(false);
  let syncing = $state(false);
  let syncStatusText = $state('');
  let showSettings = $state(false);
  let settings = $state<AppSettings>({
    server_url: '',
    email: '',
    auth_token: '',
    sync_interval_secs: 300,
    theme: 'system',
    locale: 'zh-CN',
  });

  let saveTimer: ReturnType<typeof setTimeout> | undefined;
  let renderTimer: ReturnType<typeof setTimeout> | undefined;
  let searchTimer: ReturnType<typeof setTimeout> | undefined;

  const t = (key: string, vars?: Record<string, string | number>) =>
    translate(settings.locale, key, vars);

  let totalNoteCount = $derived(folders.reduce((acc, f) => acc + f.note_count, 0));

  function applyTheme(theme: AppSettings['theme']) {
    document.documentElement.dataset.theme = theme;
  }

  async function refreshFoldersAndNotes(preserveSelection = true) {
    const [nextFolders, nextNotes] = await Promise.all([
      api.listFolders(),
      api.listNotes(selectedFolderId, sort, 0, 500),
    ]);
    folders = nextFolders;
    notes = nextNotes;

    if (!preserveSelection || (selectedNoteId && !nextNotes.some((n) => n.id === selectedNoteId))) {
      if (nextNotes.length > 0 && !selectedNoteId) {
        await selectNote(nextNotes[0].id);
      } else if (selectedNoteId && !nextNotes.some((n) => n.id === selectedNoteId)) {
        const fetched = await api.getNote(selectedNoteId);
        if (!fetched) {
          selectedNoteId = null;
          activeNote = null;
        }
      }
    }
  }

  async function selectNote(id: string) {
    await flushPendingSave();
    selectedNoteId = id;
    const note = await api.getNote(id);
    activeNote = note;
    if (note) {
      editTitle = note.title;
      editBody = note.body;
      await updatePreview(note.body);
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
      await refreshFoldersAndNotes(true);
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
    if (editorMode !== 'edit') {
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

  async function handleSelectFolder(folderId: string | null) {
    await flushPendingSave();
    selectedFolderId = folderId;
    searchQuery = '';
    searchHits = null;
    notes = await api.listNotes(folderId, sort, 0, 500);
    if (notes.length > 0) {
      await selectNote(notes[0].id);
    } else {
      selectedNoteId = null;
      activeNote = null;
    }
  }

  async function handleCreateFolder(parentId: string | null) {
    const title = window.prompt(t('sidebar.promptNewNotebook'));
    if (!title || !title.trim()) return;
    const created = await api.createFolder(title.trim(), parentId);
    await refreshFoldersAndNotes(true);
    await handleSelectFolder(created.id);
  }

  async function handleRenameFolder(node: FolderTreeItem) {
    const title = window.prompt(t('sidebar.promptRenameNotebook'), node.title);
    if (!title || !title.trim() || title.trim() === node.title) return;
    await api.updateFolder(node.id, title.trim());
    await refreshFoldersAndNotes(true);
  }

  async function handleDeleteFolder(node: FolderTreeItem) {
    if (!window.confirm(t('sidebar.confirmDeleteNotebook', { title: node.title }))) return;
    await api.deleteFolder(node.id);
    if (selectedFolderId === node.id) {
      selectedFolderId = null;
    }
    await refreshFoldersAndNotes(false);
  }

  async function handleCreateNote() {
    await flushPendingSave();
    const targetFolder = selectedFolderId ?? folders[0]?.id ?? null;
    const created = await api.createNote(targetFolder, '', '');
    await refreshFoldersAndNotes(true);
    await selectNote(created.id);
  }

  async function handleDeleteNote() {
    if (!activeNote) return;
    if (!window.confirm(t('editor.confirmDeleteNote'))) return;
    const deletingId = activeNote.id;
    if (saveTimer) {
      clearTimeout(saveTimer);
      saveTimer = undefined;
    }
    await api.deleteNote(deletingId);
    selectedNoteId = null;
    activeNote = null;
    await refreshFoldersAndNotes(false);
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
    notes = await api.listNotes(selectedFolderId, sort, 0, 500);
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
      await refreshFoldersAndNotes(true);
      if (selectedNoteId) {
        const refreshed = await api.getNote(selectedNoteId);
        if (refreshed) {
          activeNote = refreshed;
          editTitle = refreshed.title;
          editBody = refreshed.body;
          await updatePreview(refreshed.body);
        }
      }
    } catch (err) {
      syncStatusText = t('sync.status.error', { message: String(err) });
    } finally {
      syncing = false;
    }
  }

  onMount(() => {
    let unlisten: (() => void) | undefined;

    void (async () => {
      settings = await api.getSettings();
      applyTheme(settings.theme);
      syncStatusText = t('sync.status.idle');

      await refreshFoldersAndNotes(false);
      if (notes.length > 0 && !selectedNoteId) {
        await selectNote(notes[0].id);
      }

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
            void refreshFoldersAndNotes(true);
            break;
          case 'failed':
            syncing = false;
            syncStatusText = t('sync.status.error', { message: progress.message });
            break;
        }
      });
    })();

    return () => {
      unlisten?.();
    };
  });
</script>

<main class="shell">
  <Sidebar
    {folders}
    {selectedFolderId}
    {totalNoteCount}
    {syncing}
    {syncStatusText}
    {t}
    onSelectFolder={handleSelectFolder}
    onCreateFolder={handleCreateFolder}
    onRenameFolder={handleRenameFolder}
    onDeleteFolder={handleDeleteFolder}
    onSyncNow={handleSyncNow}
    onOpenSettings={() => (showSettings = true)}
  />

  <NoteList
    {notes}
    {searchHits}
    {searchQuery}
    {selectedNoteId}
    {sort}
    {t}
    onSearchChange={handleSearchChange}
    onSortChange={handleSortChange}
    onCreateNote={handleCreateNote}
    onSelectNote={selectNote}
  />

  <section class="editor-pane">
    {#if activeNote}
      <header class="editor-header">
        <input
          type="text"
          class="title-input"
          placeholder={t('editor.titlePlaceholder')}
          value={editTitle}
          oninput={(e) => handleTitleInput((e.currentTarget as HTMLInputElement).value)}
        />

        <div class="editor-controls">
          <span class="save-indicator">
            {saving ? t('editor.saving') : t('editor.saved')}
          </span>

          <div class="mode-group">
            <button
              class={{ active: editorMode === 'edit' }}
              onclick={() => handleModeChange('edit')}
            >
              {t('editor.mode.edit')}
            </button>
            <button
              class={{ active: editorMode === 'split' }}
              onclick={() => handleModeChange('split')}
            >
              {t('editor.mode.split')}
            </button>
            <button
              class={{ active: editorMode === 'preview' }}
              onclick={() => handleModeChange('preview')}
            >
              {t('editor.mode.preview')}
            </button>
          </div>

          <button class="delete-note-btn" title={t('editor.deleteNote')} onclick={handleDeleteNote}>
            🗑
          </button>
        </div>
      </header>

      <div class={['editor-workspace', { split: editorMode === 'split' }]}>
        {#if editorMode === 'edit' || editorMode === 'split'}
          <div class="pane-col editor-col">
            <CodeMirrorEditor
              noteId={activeNote.id}
              value={editBody}
              onChange={handleBodyChange}
              onSaveShortcut={() => void flushPendingSave()}
            />
          </div>
        {/if}

        {#if editorMode === 'preview' || editorMode === 'split'}
          <div class="pane-col preview-col">
            <MarkdownPreview {rendered} onOpenInternalLink={(id) => void selectNote(id)} />
          </div>
        {/if}
      </div>
    {:else}
      <div class="empty-editor">
        <p>{t('editor.noNoteSelected')}</p>
        <button class="empty-cta" onclick={handleCreateNote}>+ {t('list.newNote')}</button>
      </div>
    {/if}
  </section>
</main>

{#if showSettings}
  <SettingsModal
    {settings}
    {t}
    onClose={() => (showSettings = false)}
    onSettingsUpdated={(next) => {
      settings = next;
      applyTheme(next.theme);
    }}
    onLoginCompleted={() => void handleSyncNow()}
  />
{/if}

<style>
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

  .editor-header {
    display: flex;
    align-items: center;
    gap: 10px;
    padding: 8px 14px;
    border-bottom: 1px solid var(--border);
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
    gap: 10px;
    flex-shrink: 0;
  }

  .save-indicator {
    font-size: 11.5px;
    color: var(--text-muted);
  }

  .mode-group {
    display: inline-flex;
    border: 1px solid var(--border);
    border-radius: 6px;
    overflow: hidden;
  }

  .mode-group button {
    padding: 4px 10px;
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
