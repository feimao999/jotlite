export type NoteSort =
  | 'updated_desc'
  | 'updated_asc'
  | 'created_desc'
  | 'title_asc'
  | 'title_desc';

export type EditorMode = 'edit' | 'split' | 'preview';

export interface FolderSummary {
  id: string;
  parent_id: string | null;
  title: string;
  note_count: number;
  updated_time: number;
}

export interface FolderTreeItem extends FolderSummary {
  children: FolderTreeItem[];
}

export interface NoteSummary {
  id: string;
  parent_id: string | null;
  title: string;
  excerpt: string;
  updated_time: number;
  user_updated_time: number;
  is_todo: boolean;
  todo_completed: number | null;
  is_conflict: boolean;
}

export interface Note {
  id: string;
  parent_id: string | null;
  title: string;
  body: string;
  created_time: number;
  updated_time: number;
  user_created_time: number;
  user_updated_time: number;
  is_todo: boolean;
  todo_due: number | null;
  todo_completed: number | null;
  is_conflict: boolean;
  conflict_original_id: string | null;
}

export interface SearchHit {
  note_id: string;
  parent_id: string | null;
  title: string;
  snippet: string;
  updated_time: number;
  rank: number;
}

export interface RenderedMarkdown {
  html: string;
  has_math: boolean;
  has_mermaid: boolean;
}

export interface AppSettings {
  server_url: string;
  email: string;
  auth_token: string;
  sync_interval_secs: number;
  theme: 'system' | 'light' | 'dark';
  locale: 'zh-CN' | 'en-US';
}

export interface SyncReport {
  pushed: number;
  pulled: number;
  deleted: number;
  conflicts: number;
  cursor: number;
}

export type SyncProgress =
  | { stage: 'started' }
  | { stage: 'pushing'; total: number }
  | { stage: 'pulling'; cursor: number; fetched: number }
  | { stage: 'completed'; report: SyncReport }
  | { stage: 'failed'; message: string };
