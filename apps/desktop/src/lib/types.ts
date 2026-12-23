export type NoteSort =
  | 'updated_desc'
  | 'updated_asc'
  | 'created_desc'
  | 'title_asc'
  | 'title_desc';

export type EditorMode = 'edit' | 'split' | 'preview' | 'wysiwyg';

export type SidebarFilter =
  | { kind: 'all' }
  | { kind: 'folder'; id: string }
  | { kind: 'todos' }
  | { kind: 'tag'; id: string }
  | { kind: 'conflicts' }
  | { kind: 'trash' };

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

export interface TagSummary {
  id: string;
  title: string;
  note_count: number;
  updated_time: number;
}

export interface Tag {
  id: string;
  title: string;
  created_time: number;
  updated_time: number;
}

export interface Resource {
  id: string;
  title: string;
  mime: string;
  filename: string;
  file_extension: string;
  size: number;
}

export interface ResourceBlobDto {
  id: string;
  filename: string;
  mime: string;
  data: number[];
}

export interface NoteSummary {
  id: string;
  parent_id: string | null;
  title: string;
  excerpt: string;
  updated_time: number;
  user_updated_time: number;
  is_todo: boolean;
  todo_due: number | null;
  todo_completed: number | null;
  is_conflict: boolean;
}

export interface TrashedNoteSummary {
  id: string;
  parent_id: string | null;
  title: string;
  excerpt: string;
  deleted_time: number;
  updated_time: number;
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
  deleted_time: number | null;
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

export interface ImportReport {
  folders: number;
  notes: number;
  tags: number;
  note_tags: number;
  resources: number;
  skipped_encrypted: number;
}

export interface ExportReport {
  notes: number;
  resources: number;
  output_dir: string;
}

export interface Revision {
  id: string;
  item_type: number;
  item_id: string;
  title: string;
  body: string;
  created_time: number;
  updated_time: number;
}

export interface RevisionSummary {
  id: string;
  item_id: string;
  title: string;
  body_len: number;
  created_time: number;
}

export interface E2eeStatus {
  enabled: boolean;
  unlocked: boolean;
  active_master_key_id: string | null;
  active_key_checksum: string | null;
  master_key_count: number;
}

export interface AppSettings {
  server_url: string;
  email: string;
  auth_token: string;
  sync_interval_secs: number;
  theme: 'system' | 'light' | 'dark';
  locale: 'zh-CN' | 'en-US';
  clipper_enabled: boolean;
  clipper_port: number;
  clipper_token: string;
  external_editor_path: string;
}

export interface ClipperStatus {
  enabled: boolean;
  running: boolean;
  port: number;
  error: string | null;
}

export interface AuthProvidersResponse {
  password: boolean;
  oidc: {
    enabled: boolean;
    display_name: string | null;
  };
}

export interface OidcStartResponse {
  flow_id: string;
  auth_url: string;
  expires_at: number;
}

export type OidcPollResponse =
  | { status: 'pending' }
  | {
      status: 'completed';
      session: { token: string; user_id: string; email: string; expires_at: number };
    }
  | { status: 'expired' }
  | { status: 'error'; message: string };

export interface ShareInfo {
  share_id: string;
  note_id: string;
  title: string;
  url_path: string;
  created: number;
  updated: number;
  expires_at: number | null;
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
