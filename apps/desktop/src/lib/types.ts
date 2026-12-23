export type NoteSort =
  | 'updated_desc'
  | 'updated_asc'
  | 'created_desc'
  | 'title_asc'
  | 'title_desc';

export type EditorMode = 'edit' | 'split' | 'preview' | 'wysiwyg';

export type ThemeId =
  | 'light'
  | 'dark'
  | 'dracula'
  | 'solarized-light'
  | 'solarized-dark'
  | 'nord'
  | 'aritim-dark'
  | 'oled-dark';

export type SyncTarget = 'none' | 'jot_server' | 'webdav';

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

export interface ResourceNoteRef {
  id: string;
  title: string;
}

export interface ResourceUsage {
  resource: Resource;
  has_blob: boolean;
  referenced_by: ResourceNoteRef[];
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

export interface MarkdownRenderOptions {
  softbreaks: boolean;
  typographer: boolean;
  linkify: boolean;
  katex: boolean;
  mermaid: boolean;
  mark: boolean;
  insert: boolean;
  sub: boolean;
  sup: boolean;
  footnote: boolean;
  toc: boolean;
  deflist: boolean;
  emoji: boolean;
  media_player: boolean;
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
  // Sync target & network
  sync_target: SyncTarget | string;
  server_auth_mode: 'password' | 'oidc' | string;
  server_url: string;
  email: string;
  server_password: string;
  auth_token: string;
  webdav_url: string;
  webdav_username: string;
  webdav_password: string;
  sync_interval_secs: number;
  sync_resource_download_mode: 'always' | 'auto' | 'manual' | string;
  sync_max_concurrent_connections: number;
  sync_wipe_out_fail_safe: boolean;
  net_ignore_tls_errors: boolean;
  net_proxy_enabled: boolean;
  net_proxy_url: string;
  net_proxy_timeout_secs: number;
  encryption_allow_unencrypted_uploads: boolean;

  // General
  locale: 'zh-CN' | 'en-US';
  date_format: string;
  time_format: string;
  external_editor_path: string;
  external_editor_args: string;
  trash_auto_delete: boolean;
  trash_ttl_days: number;
  export_pdf_page_size: string;
  export_pdf_page_orientation: 'portrait' | 'landscape' | string;

  // Application
  show_tray_icon: boolean;
  start_minimized: boolean;
  global_hotkey: string;

  // Appearance
  theme: ThemeId | 'system' | string;
  theme_auto_detect: boolean;
  preferred_light_theme: ThemeId | string;
  preferred_dark_theme: ThemeId | string;
  show_sort_order_buttons: boolean;
  show_checkbox_completion_chart: boolean;
  viewer_font_family: string;
  scrollbar_size: 'default' | 'compact' | 'wide' | string;

  // Editor
  editor_font_size: number;
  editor_monospace_font: string;
  editor_max_width: number;
  editor_auto_matching_braces: boolean;
  editor_highlight_active_line: boolean;
  editor_spellcheck: boolean;
  editor_word_wrap: boolean;
  editor_line_numbers: boolean;
  editor_enable_text_patterns: boolean;
  editor_paste_preserve_colors: boolean;

  // Markdown
  markdown: MarkdownRenderOptions;

  // Note & History
  new_note_focus: 'title' | 'body' | string;
  new_todo_focus: 'title' | 'body' | string;
  image_resizing: 'never' | 'always' | 'ask' | string;
  image_max_dimension: number;
  notes_show_note_link_icon: boolean;
  revision_enabled: boolean;
  revision_ttl_days: number;

  // Web Clipper
  clipper_enabled: boolean;
  clipper_port: number;
  clipper_token: string;

  // Keyboard shortcuts
  custom_keymaps: Record<string, string>;
}

export function defaultMarkdownOptions(): MarkdownRenderOptions {
  return {
    softbreaks: false,
    typographer: false,
    linkify: true,
    katex: true,
    mermaid: true,
    mark: true,
    insert: true,
    sub: true,
    sup: true,
    footnote: true,
    toc: true,
    deflist: true,
    emoji: false,
    media_player: true,
  };
}

export function defaultAppSettings(): AppSettings {
  return {
    sync_target: 'none',
    server_auth_mode: 'password',
    server_url: '',
    email: '',
    server_password: '',
    auth_token: '',
    webdav_url: '',
    webdav_username: '',
    webdav_password: '',
    sync_interval_secs: 300,
    sync_resource_download_mode: 'always',
    sync_max_concurrent_connections: 5,
    sync_wipe_out_fail_safe: true,
    net_ignore_tls_errors: false,
    net_proxy_enabled: false,
    net_proxy_url: '',
    net_proxy_timeout_secs: 60,
    encryption_allow_unencrypted_uploads: false,
    locale: 'zh-CN',
    date_format: 'YYYY-MM-DD',
    time_format: 'HH:mm',
    external_editor_path: '',
    external_editor_args: '',
    trash_auto_delete: true,
    trash_ttl_days: 90,
    export_pdf_page_size: 'A4',
    export_pdf_page_orientation: 'portrait',
    show_tray_icon: true,
    start_minimized: false,
    global_hotkey: '',
    theme: 'light',
    theme_auto_detect: false,
    preferred_light_theme: 'light',
    preferred_dark_theme: 'dark',
    show_sort_order_buttons: true,
    show_checkbox_completion_chart: true,
    viewer_font_family: '',
    scrollbar_size: 'default',
    editor_font_size: 14,
    editor_monospace_font: '',
    editor_max_width: 0,
    editor_auto_matching_braces: true,
    editor_highlight_active_line: true,
    editor_spellcheck: false,
    editor_word_wrap: true,
    editor_line_numbers: false,
    editor_enable_text_patterns: true,
    editor_paste_preserve_colors: false,
    markdown: defaultMarkdownOptions(),
    new_note_focus: 'title',
    new_todo_focus: 'title',
    image_resizing: 'never',
    image_max_dimension: 1920,
    notes_show_note_link_icon: true,
    revision_enabled: true,
    revision_ttl_days: 90,
    clipper_enabled: true,
    clipper_port: 41184,
    clipper_token: '',
    custom_keymaps: {},
  };
}

export interface CustomCssBundle {
  userchrome: string;
  userstyle: string;
}

export interface SyncDiagnostics {
  sync_target: string;
  folders: number;
  notes: number;
  todos: number;
  tags: number;
  resources: number;
  revisions: number;
  trashed_notes: number;
  conflicts: number;
  dirty_items: number;
  sync_cursor: number;
  e2ee_enabled: boolean;
  e2ee_unlocked: boolean;
  total_resource_bytes: number;
  data_dir: string;
  db_size_bytes: number;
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
