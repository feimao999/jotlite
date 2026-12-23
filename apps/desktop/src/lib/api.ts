import { invoke } from '@tauri-apps/api/core';
import { listen, type UnlistenFn } from '@tauri-apps/api/event';
import type {
  AppSettings,
  ExportReport,
  FolderSummary,
  ImportReport,
  Note,
  NoteSort,
  NoteSummary,
  RenderedMarkdown,
  Resource,
  ResourceBlobDto,
  SearchHit,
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

export async function exportNoteMd(noteId: string, outputDir: string): Promise<ExportReport> {
  return invoke<ExportReport>('export_note_md_cmd', { noteId, outputDir });
}

export async function exportAllMd(
  outputDir: string,
  folderId: string | null = null,
): Promise<ExportReport> {
  return invoke<ExportReport>('export_all_md_cmd', { outputDir, folderId });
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
