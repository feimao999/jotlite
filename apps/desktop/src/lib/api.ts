import { invoke as tauriInvoke } from '@tauri-apps/api/core';
import { listen as tauriListen, type UnlistenFn } from '@tauri-apps/api/event';

function isTauriRuntime(): boolean {
  return typeof window !== 'undefined' && '__TAURI_INTERNALS__' in window;
}

async function invoke<T>(cmd: string, args?: Record<string, unknown>): Promise<T> {
  if (import.meta.env.DEV && !isTauriRuntime()) {
    const { devInvoke } = await import('./devMock');
    return devInvoke<T>(cmd, args);
  }
  return tauriInvoke<T>(cmd, args);
}

async function listen<T>(
  event: string,
  handler: (e: { payload: T }) => void,
): Promise<UnlistenFn> {
  if (import.meta.env.DEV && !isTauriRuntime()) {
    return () => {};
  }
  return tauriListen<T>(event, handler);
}
import type {
  AppSettings,
  AuthProvidersResponse,
  ClipperStatus,
  CustomCssBundle,
  E2eeStatus,
  ExportReport,
  FolderSummary,
  ImportReport,
  Note,
  NoteSort,
  NoteSummary,
  OidcPollResponse,
  OidcStartResponse,
  RenderedMarkdown,
  Resource,
  ResourceBlobDto,
  ResourceUsage,
  Revision,
  RevisionSummary,
  SearchHit,
  ShareInfo,
  SyncDiagnostics,
  SyncProgress,
  SyncReport,
  Tag,
  TagSummary,
  TrashedNoteSummary,
} from './types';

// Folders
export async function listFolders(): Promise<FolderSummary[]> {
  return invoke<FolderSummary[]>('list_folders');
}

export async function createFolder(title: string, parentId: string | null): Promise<FolderSummary> {
  return invoke<FolderSummary>('create_folder', { title, parentId });
}

export async function updateFolder(
  id: string,
  title?: string,
  parentId?: string | null,
): Promise<FolderSummary> {
  return invoke<FolderSummary>('update_folder', { id, title, parentId });
}

export async function trashFolder(id: string): Promise<void> {
  return invoke<void>('trash_folder', { id });
}

// Notes & Todos
export async function listNotes(
  folderId: string | null,
  sort: NoteSort = 'updated_desc',
  offset = 0,
  limit = 500,
): Promise<NoteSummary[]> {
  return invoke<NoteSummary[]>('list_notes', { folderId, sort, offset, limit });
}

export async function getNote(id: string): Promise<Note | null> {
  return invoke<Note | null>('get_note', { id });
}

export async function createNote(
  parentId: string | null,
  title: string,
  body: string,
): Promise<Note> {
  return invoke<Note>('create_note', { parentId, title, body });
}

export async function createTodo(
  parentId: string | null,
  title: string,
  body: string,
  todoDue: number | null = null,
): Promise<Note> {
  return invoke<Note>('create_todo', { parentId, title, body, todoDue });
}

export async function toggleTodoCompleted(id: string): Promise<Note> {
  return invoke<Note>('toggle_todo_completed', { id });
}

export async function listTodos(
  includeCompleted = true,
  sort: NoteSort = 'updated_desc',
  offset = 0,
  limit = 500,
): Promise<NoteSummary[]> {
  return invoke<NoteSummary[]>('list_todos', { includeCompleted, sort, offset, limit });
}

export async function openTodoCount(): Promise<number> {
  return invoke<number>('open_todo_count');
}

export async function saveNote(payload: {
  id: string;
  parent_id?: string | null;
  title?: string;
  body?: string;
  is_todo?: boolean;
  todo_due?: number | null;
  todo_completed?: number | null;
}): Promise<Note> {
  return invoke<Note>('save_note', { payload });
}

// Trash & Conflicts
export async function trashNote(id: string): Promise<void> {
  return invoke<void>('trash_note', { id });
}

export async function restoreNote(id: string): Promise<Note> {
  return invoke<Note>('restore_note', { id });
}

export async function purgeNote(id: string): Promise<void> {
  return invoke<void>('purge_note', { id });
}

export async function emptyTrash(): Promise<number> {
  return invoke<number>('empty_trash');
}

export async function listTrashedNotes(offset = 0, limit = 500): Promise<TrashedNoteSummary[]> {
  return invoke<TrashedNoteSummary[]>('list_trashed_notes', { offset, limit });
}

export async function trashCount(): Promise<number> {
  return invoke<number>('trash_count');
}

export async function listConflictNotes(offset = 0, limit = 500): Promise<NoteSummary[]> {
  return invoke<NoteSummary[]>('list_conflict_notes', { offset, limit });
}

export async function conflictCount(): Promise<number> {
  return invoke<number>('conflict_count');
}

export async function resolveConflict(id: string, targetFolderId: string | null): Promise<Note> {
  return invoke<Note>('resolve_conflict', { id, targetFolderId });
}

// Tags
export async function listTags(): Promise<TagSummary[]> {
  return invoke<TagSummary[]>('list_tags');
}

export async function renameTag(id: string, title: string): Promise<Tag> {
  return invoke<Tag>('rename_tag', { id, title });
}

export async function deleteTag(id: string): Promise<void> {
  return invoke<void>('delete_tag', { id });
}

export async function getNoteTags(noteId: string): Promise<Tag[]> {
  return invoke<Tag[]>('get_note_tags', { noteId });
}

export async function addTagToNote(noteId: string, tagTitle: string): Promise<Tag> {
  return invoke<Tag>('add_tag_to_note', { noteId, tagTitle });
}

export async function removeTagFromNote(noteId: string, tagId: string): Promise<void> {
  return invoke<void>('remove_tag_from_note', { noteId, tagId });
}

export async function listNotesByTag(
  tagId: string,
  sort: NoteSort = 'updated_desc',
  offset = 0,
  limit = 500,
): Promise<NoteSummary[]> {
  return invoke<NoteSummary[]>('list_notes_by_tag', { tagId, sort, offset, limit });
}

// Resources (Attachments / Images)
export async function attachBytes(
  filename: string,
  mime: string,
  data: Uint8Array,
): Promise<Resource> {
  return invoke<Resource>('attach_bytes', {
    filename,
    mime,
    data: Array.from(data),
  });
}

export async function attachFilePath(path: string): Promise<Resource> {
  return invoke<Resource>('attach_file_path', { path });
}

export async function readResourceBlob(id: string): Promise<ResourceBlobDto | null> {
  return invoke<ResourceBlobDto | null>('read_resource_blob', { id });
}

export async function saveResourceAs(id: string, targetPath: string): Promise<void> {
  return invoke<void>('save_resource_as', { id, targetPath });
}

// Import / Export
export async function importJex(path: string): Promise<ImportReport> {
  return invoke<ImportReport>('import_jex_cmd', { path });
}

export async function importJoplinDb(path: string): Promise<ImportReport> {
  return invoke<ImportReport>('import_joplin_db_cmd', { path });
}

export async function importRawDir(path: string): Promise<ImportReport> {
  return invoke<ImportReport>('import_raw_dir_cmd', { path });
}

export async function importMarkdown(
  path: string,
  folderId: string | null = null,
): Promise<ImportReport> {
  return invoke<ImportReport>('import_markdown_cmd', { path, folderId });
}

export async function importMarkdownFrontmatter(
  path: string,
  folderId: string | null = null,
): Promise<ImportReport> {
  return invoke<ImportReport>('import_markdown_frontmatter_cmd', { path, folderId });
}

export async function importObsidianVault(
  path: string,
  folderId: string | null = null,
): Promise<ImportReport> {
  return invoke<ImportReport>('import_obsidian_vault_cmd', { path, folderId });
}

export async function importEnex(
  path: string,
  asHtml = false,
  folderId: string | null = null,
): Promise<ImportReport> {
  return invoke<ImportReport>('import_enex_cmd', { path, folderId, asHtml });
}

export async function importHtml(
  path: string,
  folderId: string | null = null,
): Promise<ImportReport> {
  return invoke<ImportReport>('import_html_cmd', { path, folderId });
}

export async function importTxt(
  path: string,
  folderId: string | null = null,
): Promise<ImportReport> {
  return invoke<ImportReport>('import_txt_cmd', { path, folderId });
}

export async function exportNoteMd(noteId: string, outputDir: string): Promise<ExportReport> {
  return invoke<ExportReport>('export_note_md_cmd', { noteId, outputDir });
}

export async function exportAllMd(
  outputDir: string,
  folderId: string | null = null,
): Promise<ExportReport> {
  return invoke<ExportReport>('export_all_md_cmd', { outputDir, folderId });
}

export async function exportNoteMdFrontmatter(
  noteId: string,
  outputDir: string,
): Promise<ExportReport> {
  return invoke<ExportReport>('export_note_md_frontmatter_cmd', { noteId, outputDir });
}

export async function exportAllMdFrontmatter(
  outputDir: string,
  folderId: string | null = null,
): Promise<ExportReport> {
  return invoke<ExportReport>('export_all_md_frontmatter_cmd', { outputDir, folderId });
}

export async function exportJex(
  destFile: string,
  folderId: string | null = null,
  noteId: string | null = null,
): Promise<ExportReport> {
  return invoke<ExportReport>('export_jex_cmd', { destFile, folderId, noteId });
}

export async function exportRawDir(
  outputDir: string,
  folderId: string | null = null,
  noteId: string | null = null,
): Promise<ExportReport> {
  return invoke<ExportReport>('export_raw_dir_cmd', { outputDir, folderId, noteId });
}

export async function exportHtmlFile(noteId: string, destFile: string): Promise<ExportReport> {
  return invoke<ExportReport>('export_html_file_cmd', { noteId, destFile });
}

export async function exportHtmlDir(
  outputDir: string,
  folderId: string | null = null,
  noteId: string | null = null,
): Promise<ExportReport> {
  return invoke<ExportReport>('export_html_dir_cmd', { outputDir, folderId, noteId });
}

// Tools: Attachments, Diagnostics, Custom CSS, Sync Maintenance
export async function listResourcesWithUsage(): Promise<ResourceUsage[]> {
  return invoke<ResourceUsage[]>('list_resources_with_usage');
}

export async function deleteResource(id: string): Promise<void> {
  return invoke<void>('delete_resource_cmd', { id });
}

export async function getSyncDiagnostics(): Promise<SyncDiagnostics> {
  return invoke<SyncDiagnostics>('get_sync_diagnostics');
}

export async function getAppDataDir(): Promise<string> {
  return invoke<string>('get_app_data_dir');
}

export async function openAppDataDir(): Promise<void> {
  return invoke<void>('open_app_data_dir');
}

export async function getCustomCss(): Promise<CustomCssBundle> {
  return invoke<CustomCssBundle>('get_custom_css');
}

export async function saveCustomCss(
  kind: 'userchrome' | 'userstyle',
  content: string,
): Promise<void> {
  return invoke<void>('save_custom_css', { kind, content });
}

export async function openCustomCssExternal(kind: 'userchrome' | 'userstyle'): Promise<string> {
  return invoke<string>('open_custom_css_external', { kind });
}

export async function pruneRevisionsNow(days: number): Promise<number> {
  return invoke<number>('prune_revisions_now', { days });
}

export async function pruneTrashNow(days: number): Promise<number> {
  return invoke<number>('prune_trash_now', { days });
}

export async function checkSyncConfig(settings: AppSettings): Promise<string> {
  return invoke<string>('check_sync_config', { settings });
}

export async function requeueAllForUpload(): Promise<SyncReport> {
  return invoke<SyncReport>('requeue_all_for_upload');
}

export async function clearLocalDataForResync(): Promise<SyncReport> {
  return invoke<SyncReport>('clear_local_data_for_resync');
}

export async function onTrayAction(handler: (action: string) => void): Promise<UnlistenFn> {
  return listen<string>('tray-action', (event) => {
    handler(event.payload);
  });
}

// Note Revision History (P3)
export async function listRevisions(noteId: string): Promise<RevisionSummary[]> {
  return invoke<RevisionSummary[]>('list_revisions', { noteId });
}

export async function getRevision(id: string): Promise<Revision | null> {
  return invoke<Revision | null>('get_revision', { id });
}

export async function createRevisionSnapshot(noteId: string): Promise<Revision> {
  return invoke<Revision>('create_revision_snapshot', { noteId });
}

export async function restoreRevision(id: string): Promise<Note> {
  return invoke<Note>('restore_revision', { id });
}

// End-to-End Encryption (P3)
export async function getE2eeStatus(): Promise<E2eeStatus> {
  return invoke<E2eeStatus>('e2ee_status');
}

export async function enableE2ee(passphrase: string): Promise<E2eeStatus> {
  return invoke<E2eeStatus>('enable_e2ee', { passphrase });
}

export async function unlockE2ee(passphrase: string): Promise<E2eeStatus> {
  return invoke<E2eeStatus>('unlock_e2ee', { passphrase });
}

export async function lockE2ee(): Promise<E2eeStatus> {
  return invoke<E2eeStatus>('lock_e2ee');
}

export async function changeE2eePassphrase(
  oldPassphrase: string,
  newPassphrase: string,
): Promise<E2eeStatus> {
  return invoke<E2eeStatus>('change_e2ee_passphrase', { oldPassphrase, newPassphrase });
}

export async function disableE2ee(): Promise<E2eeStatus> {
  return invoke<E2eeStatus>('disable_e2ee');
}

// Search, Render, Settings, Auth & Sync
export async function searchNotes(query: string, limit = 50): Promise<SearchHit[]> {
  return invoke<SearchHit[]>('search', { query, limit });
}

export async function renderMarkdown(markdown: string): Promise<RenderedMarkdown> {
  return invoke<RenderedMarkdown>('render_markdown_cmd', { markdown });
}

export async function getSettings(): Promise<AppSettings> {
  return invoke<AppSettings>('get_settings');
}

export async function setSettings(settings: AppSettings): Promise<AppSettings> {
  return invoke<AppSettings>('set_settings', { settings });
}

export async function login(
  serverUrl: string,
  email: string,
  password: string,
): Promise<{ email: string; expires_at: number }> {
  return invoke('login', { serverUrl, email, password });
}

export async function logout(): Promise<void> {
  return invoke<void>('logout');
}

export async function syncNow(): Promise<SyncReport> {
  return invoke<SyncReport>('sync_now');
}

export async function onSyncProgress(
  handler: (progress: SyncProgress) => void,
): Promise<UnlistenFn> {
  return listen<SyncProgress>('sync-progress', (event) => {
    handler(event.payload);
  });
}

// Web Clipper (P5)
export async function getClipperStatus(): Promise<ClipperStatus> {
  return invoke<ClipperStatus>('clipper_status');
}

export async function regenerateClipperToken(): Promise<AppSettings> {
  return invoke<AppSettings>('regenerate_clipper_token');
}

export async function onClipperNoteCreated(handler: (note: Note) => void): Promise<UnlistenFn> {
  return listen<Note>('clipper-note-created', (event) => {
    handler(event.payload);
  });
}

// Authentik / OIDC Login (P5)
export async function getAuthProviders(serverUrl: string): Promise<AuthProvidersResponse> {
  return invoke<AuthProvidersResponse>('get_auth_providers', { serverUrl });
}

export async function oidcStartLogin(serverUrl: string): Promise<OidcStartResponse> {
  return invoke<OidcStartResponse>('oidc_start_login', { serverUrl });
}

export async function oidcPollLogin(
  serverUrl: string,
  flowId: string,
): Promise<OidcPollResponse> {
  return invoke<OidcPollResponse>('oidc_poll_login', { serverUrl, flowId });
}

export async function openExternalUrl(url: string): Promise<void> {
  try {
    await invoke<void>('open_external_url', { url });
  } catch {
    window.open(url, '_blank', 'noopener,noreferrer');
  }
}

// Public Note Sharing (P5)
export async function shareNote(
  noteId: string,
  expiresInSecs: number | null = null,
): Promise<ShareInfo> {
  return invoke<ShareInfo>('share_note', { noteId, expiresInSecs });
}

export async function listNoteShares(noteId: string | null = null): Promise<ShareInfo[]> {
  return invoke<ShareInfo[]>('list_note_shares', { noteId });
}

export async function unshareNote(shareId: string): Promise<void> {
  return invoke<void>('unshare_note', { shareId });
}

// External Editor (Desktop)
export async function openInExternalEditor(noteId: string): Promise<string> {
  return invoke<string>('open_in_external_editor', { noteId });
}

export async function stopExternalEditor(noteId: string): Promise<void> {
  return invoke<void>('stop_external_editor', { noteId });
}

export async function listExternalEditing(): Promise<string[]> {
  return invoke<string[]>('list_external_editing');
}

export async function onExternalEditorUpdated(
  handler: (payload: { note_id: string; body: string }) => void,
): Promise<UnlistenFn> {
  return listen<{ note_id: string; body: string }>('external-editor-updated', (event) => {
    handler(event.payload);
  });
}
