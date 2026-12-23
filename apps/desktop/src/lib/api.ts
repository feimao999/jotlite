import { invoke } from '@tauri-apps/api/core';
import { listen, type UnlistenFn } from '@tauri-apps/api/event';
import type {
  AppSettings,
  FolderSummary,
  Note,
  NoteSort,
  NoteSummary,
  RenderedMarkdown,
  SearchHit,
  SyncProgress,
  SyncReport,
} from './types';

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

export async function deleteFolder(id: string): Promise<void> {
  return invoke<void>('delete_folder', { id });
}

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

export async function saveNote(payload: {
  id: string;
  parent_id?: string | null;
  title?: string;
  body?: string;
}): Promise<Note> {
  return invoke<Note>('save_note', { payload });
}

export async function deleteNote(id: string): Promise<void> {
  return invoke<void>('delete_note', { id });
}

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
