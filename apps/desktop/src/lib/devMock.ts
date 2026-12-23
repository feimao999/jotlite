// Development-only browser preview mock (tree-shaken out of production Tauri builds).
import {
  defaultAppSettings,
  type AppSettings,
  type AuthProvidersResponse,
  type ClipperStatus,
  type CustomCssBundle,
  type E2eeStatus,
  type ExportReport,
  type FolderSummary,
  type ImportReport,
  type Note,
  type NoteSort,
  type NoteSummary,
  type RenderedMarkdown,
  type ResourceUsage,
  type Revision,
  type RevisionSummary,
  type SearchHit,
  type ShareInfo,
  type SyncDiagnostics,
  type SyncReport,
  type Tag,
  type TagSummary,
  type TrashedNoteSummary,
} from './types';

const now = Date.now();
const hour = 3600_000;

let mockSettings: AppSettings = {
  ...defaultAppSettings(),
  sync_target: 'jot_server',
  server_url: 'https://notes.example.com',
  email: 'demo@jotlite.local',
  auth_token: 'preview-token',
  sync_interval_secs: 300,
  theme: 'light',
  locale: 'zh-CN',
  clipper_enabled: true,
  clipper_port: 41184,
  clipper_token: 'jl_preview_8f92a01c4b77d2e1',
};

let mockCustomCss: CustomCssBundle = {
  userchrome: '/* Custom UI CSS (userchrome.css) */\n',
  userstyle: '/* Custom Markdown preview CSS (userstyle.css) */\n',
};

const mockResources: ResourceUsage[] = [
  {
    resource: {
      id: 'res001aabbccdd112233445566778899',
      title: 'architecture-diagram.png',
      mime: 'image/png',
      filename: 'architecture-diagram.png',
      file_extension: 'png',
      size: 248320,
    },
    has_blob: true,
    referenced_by: [{ id: 'n1', title: '欢迎使用 JotLite（Joplin 经典布局）' }],
  },
  {
    resource: {
      id: 'res002aabbccdd112233445566778899',
      title: 'meeting-notes.pdf',
      mime: 'application/pdf',
      filename: 'meeting-notes.pdf',
      file_extension: 'pdf',
      size: 1048576,
    },
    has_blob: true,
    referenced_by: [{ id: 'n3', title: 'Rust + Tauri 内存占用优化记录' }],
  },
  {
    resource: {
      id: 'res003aabbccdd112233445566778899',
      title: 'unused-screenshot.jpg',
      mime: 'image/jpeg',
      filename: 'unused-screenshot.jpg',
      file_extension: 'jpg',
      size: 84210,
    },
    has_blob: true,
    referenced_by: [],
  },
];

const mockFolders: FolderSummary[] = [
  { id: 'f1', parent_id: null, title: '工作笔记', note_count: 3, updated_time: now - hour },
  { id: 'f1a', parent_id: 'f1', title: '架构设计', note_count: 1, updated_time: now - 2 * hour },
  { id: 'f1b', parent_id: 'f1', title: '周会纪要', note_count: 1, updated_time: now - 3 * hour },
  { id: 'f2', parent_id: null, title: '个人知识库', note_count: 2, updated_time: now - 5 * hour },
  { id: 'f3', parent_id: null, title: '网页剪藏', note_count: 1, updated_time: now - 8 * hour },
];

const mockNotes: Note[] = [
  {
    id: 'n1',
    parent_id: 'f1',
    title: '欢迎使用 JotLite（Joplin 经典布局）',
    body: `[toc]\n\n# 欢迎使用 JotLite\n\n这套 Windows 桌面端界面已对齐 **Joplin Desktop** 经典布局与交互习惯，支持 ==重点高亮==、++下划线++、H~2~O、x^2^ 与行内公式 $E = mc^2$：\n\n- **顶部菜单栏**：文件 / 编辑 / 视图 / 笔记 / 工具 / 帮助，支持快捷键 \`Ctrl+N\`、\`F10\`、\`F11\`、\`Ctrl+L\`、\`Ctrl+E\`\n- **深色侧边栏**：经典 Joplin 深蓝灰配色，左侧可折叠笔记本树与标签，底部固定同步按钮\n- **紧凑笔记列表**：顶部「新建笔记 / 新建待办」双按钮、搜索栏与排序双联按钮\n- **完整编辑器工具栏**：标题级别下拉（H1–H6）、高亮/上下标、数学公式、目录 \`[toc]\`、外部编辑器与右侧 Markdown / 富文本一键切换\n\n## 任务清单示例\n\n- [x] 拉取 Joplin Desktop 源码核对配色与布局\n- [x] 补齐编辑器工具栏、笔记属性、字数统计与外置编辑器\n- [ ] 在 Windows 客户端下载 v0.1.1 体验\n\n> 提示：可拖拽任意两栏之间的分隔线调整宽度，也可点击底部字数统计或右上角信息图标查看「笔记属性」。\n\n\`\`\`rust\nfn main() {\n    println!("JotLite — fast, native, Joplin-compatible!");\n}\n\`\`\`\n`,
    created_time: now - 24 * hour,
    updated_time: now - 15 * 60_000,
    user_created_time: now - 24 * hour,
    user_updated_time: now - 15 * 60_000,
    is_todo: false,
    todo_due: null,
    todo_completed: null,
    is_conflict: false,
    conflict_original_id: null,
    deleted_time: null,
  },
  {
    id: 'n2',
    parent_id: 'f1',
    title: '整理 v0.1.1 Windows 发布清单',
    body: `# 发布前核对\n\n1. 检查 Windows MSI / NSIS 安装包构建\n2. 验证 Web Clipper 本地 41184 端口连接\n3. 验证 Authentik OIDC 与公开分享页\n`,
    created_time: now - 12 * hour,
    updated_time: now - 2 * hour,
    user_created_time: now - 12 * hour,
    user_updated_time: now - 2 * hour,
    is_todo: true,
    todo_due: now + 48 * hour,
    todo_completed: null,
    is_conflict: false,
    conflict_original_id: null,
    deleted_time: null,
  },
  {
    id: 'n3',
    parent_id: 'f1a',
    title: 'Rust + Tauri 内存占用优化记录',
    body: `# 内存占用对比\n\n| 组件 | Joplin (Electron) | JotLite (Tauri) |\n| --- | --- | --- |\n| 冷启动内存 | ~320 MB | ~48 MB |\n| 安装包体积 | ~140 MB | ~8 MB |\n`,
    created_time: now - 48 * hour,
    updated_time: now - 6 * hour,
    user_created_time: now - 48 * hour,
    user_updated_time: now - 6 * hour,
    is_todo: false,
    todo_due: null,
    todo_completed: null,
    is_conflict: false,
    conflict_original_id: null,
    deleted_time: null,
  },
  {
    id: 'n4',
    parent_id: 'f1b',
    title: '已完成：迁移旧 Joplin 笔记本',
    body: `已完成 .jex 导入与本地 SQLite 索引重建。`,
    created_time: now - 72 * hour,
    updated_time: now - 20 * hour,
    user_created_time: now - 72 * hour,
    user_updated_time: now - 20 * hour,
    is_todo: true,
    todo_due: null,
    todo_completed: now - 18 * hour,
    is_conflict: false,
    conflict_original_id: null,
    deleted_time: null,
  },
  {
    id: 'n5',
    parent_id: 'f2',
    title: 'Docker + Traefik 部署备忘',
    body: `## 反向代理配置\n\n确保 \`/s\` 路由跳过 Authentik forward-auth，以允许访客打开公开分享笔记。`,
    created_time: now - 90 * hour,
    updated_time: now - 30 * hour,
    user_created_time: now - 90 * hour,
    user_updated_time: now - 30 * hour,
    is_todo: false,
    todo_due: null,
    todo_completed: null,
    is_conflict: false,
    conflict_original_id: null,
    deleted_time: null,
  },
];

const mockTags: TagSummary[] = [
  { id: 't1', title: 'joplin', note_count: 2, updated_time: now },
  { id: 't2', title: 'windows', note_count: 2, updated_time: now },
  { id: 't3', title: '架构', note_count: 1, updated_time: now },
];

const noteTagsMap = new Map<string, Tag[]>([
  [
    'n1',
    [
      { id: 't1', title: 'joplin', created_time: now, updated_time: now },
      { id: 't2', title: 'windows', created_time: now, updated_time: now },
    ],
  ],
  ['n3', [{ id: 't3', title: '架构', created_time: now, updated_time: now }]],
]);

function toSummary(n: Note): NoteSummary {
  return {
    id: n.id,
    parent_id: n.parent_id,
    title: n.title,
    excerpt: n.body.replace(/[#>*`\-\[\]]/g, '').trim().slice(0, 90),
    updated_time: n.updated_time,
    user_updated_time: n.user_updated_time,
    is_todo: n.is_todo,
    todo_due: n.todo_due,
    todo_completed: n.todo_completed,
    is_conflict: n.is_conflict,
  };
}

function simpleMarkdownToHtml(md: string): string {
  const esc = (s: string) =>
    s.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
  const lines = md.split('\n');
  let html = '';
  let inCode = false;
  let inUl = false;
  let inTable = false;
  let tableHeaderDone = false;

  const inline = (s: string) =>
    esc(s)
      .replace(/`([^`]+)`/g, '<code>$1</code>')
      .replace(/\$([^$\n]+)\$/g, '<span data-math-style="inline">$1</span>')
      .replace(/==([^=\n]+)==/g, '<mark>$1</mark>')
      .replace(/\+\+([^+\n]+)\+\+/g, '<ins>$1</ins>')
      .replace(/~~([^~\n]+)~~/g, '<del>$1</del>')
      .replace(/\*\*([^*]+)\*\*/g, '<strong>$1</strong>')
      .replace(/\*([^*]+)\*/g, '<em>$1</em>')
      .replace(/\^([^^\s]+)\^/g, '<sup>$1</sup>')
      .replace(/(?<!~)~([^~\s]+)~(?!~)/g, '<sub>$1</sub>');

  const headings: Array<{ level: number; id: string; text: string }> = [];
  for (const l of lines) {
    const hm = l.match(/^(#{1,6})\s+(.+)$/);
    if (hm) {
      const text = hm[2].trim();
      headings.push({
        level: hm[1].length,
        id: `heading-${text.toLowerCase().replace(/\s+/g, '-')}`,
        text,
      });
    }
  }

  for (const line of lines) {
    if (line.startsWith('```')) {
      if (inUl) {
        html += '</ul>';
        inUl = false;
      }
      if (!inCode) {
        html += '<pre><code>';
        inCode = true;
      } else {
        html += '</code></pre>';
        inCode = false;
      }
      continue;
    }
    if (inCode) {
      html += `${esc(line)}\n`;
      continue;
    }
    if (line.startsWith('|') && line.endsWith('|')) {
      if (/^\|[\s\-|]+\|$/.test(line)) {
        tableHeaderDone = true;
        continue;
      }
      const cells = line
        .slice(1, -1)
        .split('|')
        .map((c) => inline(c.trim()));
      if (!inTable) {
        html += '<table><thead><tr>';
        for (const c of cells) html += `<th>${c}</th>`;
        html += '</tr></thead><tbody>';
        inTable = true;
        tableHeaderDone = false;
      } else {
        html += '<tr>';
        for (const c of cells) html += `<td>${c}</td>`;
        html += '</tr>';
      }
      continue;
    } else if (inTable) {
      html += '</tbody></table>';
      inTable = false;
      tableHeaderDone = false;
    }

    if (/^-\s+\[( |x)\]\s+/.test(line)) {
      if (!inUl) {
        html += '<ul>';
        inUl = true;
      }
      const checked = line.includes('[x]');
      const content = line.replace(/^-\s+\[( |x)\]\s+/, '');
      html += `<li><input type="checkbox" disabled ${checked ? 'checked' : ''} /> ${inline(content)}</li>`;
      continue;
    }
    if (line.startsWith('- ')) {
      if (!inUl) {
        html += '<ul>';
        inUl = true;
      }
      html += `<li>${inline(line.slice(2))}</li>`;
      continue;
    }
    if (inUl) {
      html += '</ul>';
      inUl = false;
    }
    if (/^\[{1,2}toc\]{1,2}$/i.test(line.trim())) {
      const minLvl = headings.length ? Math.min(...headings.map((h) => h.level)) : 1;
      const items = headings
        .map(
          (h) =>
            `<li class="toc-item toc-level-${Math.max(0, h.level - minLvl)}"><a href="#${h.id}">${esc(h.text)}</a></li>`,
        )
        .join('');
      html += `<nav class="table-of-contents"><ul>${items || '<li class="toc-empty">[TOC]</li>'}</ul></nav>`;
    } else if (/^(#{1,6})\s+/.test(line)) {
      const hm = line.match(/^(#{1,6})\s+(.+)$/)!;
      const lvl = hm[1].length;
      const txt = hm[2].trim();
      const hid = `heading-${txt.toLowerCase().replace(/\s+/g, '-')}`;
      html += `<h${lvl} id="${hid}">${inline(txt)}</h${lvl}>`;
    } else if (line.startsWith('> ')) html += `<blockquote><p>${inline(line.slice(2))}</p></blockquote>`;
    else if (line.trim() === '---') html += '<hr />';
    else if (line.trim()) html += `<p>${inline(line)}</p>`;
  }
  if (inUl) html += '</ul>';
  if (inTable) html += '</tbody></table>';
  if (inCode) html += '</code></pre>';
  void tableHeaderDone;
  return html;
}

export async function devInvoke<T>(cmd: string, args: Record<string, unknown> = {}): Promise<T> {
  switch (cmd) {
    case 'list_folders':
      return mockFolders as T;
    case 'list_tags':
      return mockTags as T;
    case 'open_todo_count':
      return mockNotes.filter((n) => n.is_todo && !n.todo_completed && !n.deleted_time).length as T;
    case 'conflict_count':
      return 0 as T;
    case 'trash_count':
      return 0 as T;
    case 'list_trashed_notes':
      return [] as TrashedNoteSummary[] as T;
    case 'list_conflict_notes':
      return [] as NoteSummary[] as T;
    case 'list_notes': {
      const folderId = args.folderId as string | null;
      const sort = (args.sort as NoteSort) ?? 'updated_desc';
      let list = mockNotes.filter((n) => !n.deleted_time && (!folderId || n.parent_id === folderId));
      list = [...list].sort((a, b) => {
        if (sort === 'title_asc') return a.title.localeCompare(b.title);
        if (sort === 'title_desc') return b.title.localeCompare(a.title);
        if (sort === 'updated_asc') return a.user_updated_time - b.user_updated_time;
        return b.user_updated_time - a.user_updated_time;
      });
      return list.map(toSummary) as T;
    }
    case 'list_todos':
      return mockNotes.filter((n) => n.is_todo && !n.deleted_time).map(toSummary) as T;
    case 'list_notes_by_tag': {
      const tagId = args.tagId as string;
      return mockNotes
        .filter((n) => (noteTagsMap.get(n.id) ?? []).some((t) => t.id === tagId))
        .map(toSummary) as T;
    }
    case 'get_note':
      return (mockNotes.find((n) => n.id === args.id) ?? null) as T;
    case 'get_note_tags':
      return (noteTagsMap.get(args.noteId as string) ?? []) as T;
    case 'render_markdown_cmd': {
      const md = String(args.markdown ?? '');
      const html = simpleMarkdownToHtml(md);
      const res: RenderedMarkdown = {
        html,
        has_math: html.includes('data-math-style='),
        has_mermaid: md.includes('```mermaid'),
      };
      return res as T;
    }
    case 'get_settings':
      return { ...mockSettings } as T;
    case 'set_settings':
      mockSettings = { ...(args.settings as AppSettings) };
      return { ...mockSettings } as T;
    case 'e2ee_status':
      return {
        enabled: false,
        unlocked: false,
        active_master_key_id: null,
        active_key_checksum: null,
        master_key_count: 0,
      } satisfies E2eeStatus as T;
    case 'clipper_status':
      return {
        enabled: mockSettings.clipper_enabled,
        running: mockSettings.clipper_enabled,
        port: mockSettings.clipper_port,
        error: null,
      } satisfies ClipperStatus as T;
    case 'get_auth_providers':
      return { password: true, oidc: { enabled: true, display_name: 'Authentik SSO' } } satisfies AuthProvidersResponse as T;
    case 'save_note': {
      const payload = args.payload as Partial<Note> & { id: string };
      const target = mockNotes.find((n) => n.id === payload.id);
      if (target) {
        Object.assign(target, payload, { updated_time: Date.now(), user_updated_time: Date.now() });
        return { ...target } as T;
      }
      return null as T;
    }
    case 'toggle_todo_completed': {
      const target = mockNotes.find((n) => n.id === args.id);
      if (target) {
        target.todo_completed = target.todo_completed ? null : Date.now();
        return { ...target } as T;
      }
      return null as T;
    }
    case 'create_note':
    case 'create_todo': {
      const id = `n-${Date.now()}`;
      const created: Note = {
        id,
        parent_id: (args.parentId as string | null) ?? 'f1',
        title: String(args.title ?? ''),
        body: String(args.body ?? ''),
        created_time: Date.now(),
        updated_time: Date.now(),
        user_created_time: Date.now(),
        user_updated_time: Date.now(),
        is_todo: cmd === 'create_todo',
        todo_due: null,
        todo_completed: null,
        is_conflict: false,
        conflict_original_id: null,
        deleted_time: null,
      };
      mockNotes.unshift(created);
      return created as T;
    }
    case 'search': {
      const q = String(args.query ?? '').toLowerCase();
      const hits: SearchHit[] = mockNotes
        .filter((n) => n.title.toLowerCase().includes(q) || n.body.toLowerCase().includes(q))
        .map((n) => ({
          note_id: n.id,
          parent_id: n.parent_id,
          title: n.title,
          snippet: n.body.slice(0, 80).replace(new RegExp(q, 'gi'), (m) => `<mark>${m}</mark>`),
          updated_time: n.user_updated_time,
          rank: 1,
        }));
      return hits as T;
    }
    case 'sync_now':
      return { pushed: 0, pulled: 0, deleted: 0, conflicts: 0, cursor: 1 } satisfies SyncReport as T;
    case 'list_revisions':
      return [] as RevisionSummary[] as T;
    case 'get_revision':
      return null as Revision | null as T;
    case 'list_note_shares':
      return [] as ShareInfo[] as T;
    case 'open_in_external_editor':
      return `/tmp/jotlite-ext/${String(args.noteId ?? 'note')}.md` as T;
    case 'stop_external_editor':
      return undefined as T;
    case 'list_external_editing':
      return [] as string[] as T;
    case 'list_resources_with_usage':
      return mockResources.map((r) => ({ ...r })) as T;
    case 'delete_resource_cmd': {
      const idx = mockResources.findIndex((r) => r.resource.id === args.id);
      if (idx >= 0) mockResources.splice(idx, 1);
      return undefined as T;
    }
    case 'get_sync_diagnostics':
      return {
        sync_target: mockSettings.sync_target || 'none',
        folders: mockFolders.length,
        notes: mockNotes.length,
        todos: mockNotes.filter((n) => n.is_todo).length,
        tags: mockTags.length,
        resources: mockResources.length,
        revisions: 6,
        trashed_notes: 0,
        conflicts: 0,
        dirty_items: 0,
        sync_cursor: 42,
        e2ee_enabled: false,
        e2ee_unlocked: false,
        total_resource_bytes: mockResources.reduce((acc, r) => acc + r.resource.size, 0),
        data_dir: 'C:\\Users\\demo\\AppData\\Roaming\\io.github.feimao999.jotlite',
        db_size_bytes: 524288,
      } satisfies SyncDiagnostics as T;
    case 'get_app_data_dir':
      return 'C:\\Users\\demo\\AppData\\Roaming\\io.github.feimao999.jotlite' as T;
    case 'open_app_data_dir':
    case 'open_custom_css_external':
      return 'C:\\Users\\demo\\AppData\\Roaming\\io.github.feimao999.jotlite\\userstyle.css' as T;
    case 'get_custom_css':
      return { ...mockCustomCss } as T;
    case 'save_custom_css': {
      const kind = args.kind as 'userchrome' | 'userstyle';
      mockCustomCss[kind] = String(args.content ?? '');
      return undefined as T;
    }
    case 'logout': {
      mockSettings = { ...mockSettings, auth_token: '' };
      return undefined as T;
    }
    case 'check_sync_config': {
      const s = (args.settings as AppSettings) ?? mockSettings;
      if (s.sync_target === 'webdav') {
        if (!s.webdav_url?.trim()) throw new Error('WebDAV URL 不能为空');
        if (!/^https?:\/\//.test(s.webdav_url.trim())) {
          throw new Error('WebDAV 地址格式无效，请以 http:// 或 https:// 开头');
        }
        return `WebDAV connected: ${s.webdav_url}` as T;
      }
      if (s.sync_target === 'jot_server') {
        if (!s.server_url?.trim()) throw new Error('请先填写服务器地址');
        if (!/^https?:\/\//.test(s.server_url.trim())) {
          throw new Error('服务器地址格式无效，请以 http:// 或 https:// 开头');
        }
        if (s.server_auth_mode === 'oidc') {
          if (!s.auth_token?.trim()) throw new Error('请先点击“使用 OIDC / SSO 登录”完成认证');
          return `OIDC session valid: ${s.server_url}` as T;
        }
        if ((!s.email?.trim() || !s.server_password) && !s.auth_token?.trim()) {
          throw new Error('请填写邮箱和密码');
        }
        return `Connected to ${s.server_url}` as T;
      }
      throw new Error('当前同步目标已设为“无”');
    }
    case 'requeue_all_for_upload':
    case 'clear_local_data_for_resync':
      return { pushed: mockNotes.length, pulled: 0, deleted: 0, conflicts: 0, cursor: 43 } satisfies SyncReport as T;
    case 'prune_revisions_now':
    case 'prune_trash_now':
      return 0 as T;
    case 'import_jex_cmd':
    case 'import_joplin_db_cmd':
    case 'import_raw_dir_cmd':
    case 'import_markdown_cmd':
    case 'import_markdown_frontmatter_cmd':
    case 'import_obsidian_vault_cmd':
    case 'import_enex_cmd':
    case 'import_html_cmd':
    case 'import_txt_cmd':
      return {
        folders: 1,
        notes: 3,
        tags: 2,
        note_tags: 2,
        resources: 1,
        skipped_encrypted: 0,
      } satisfies ImportReport as T;
    case 'export_note_md_cmd':
    case 'export_all_md_cmd':
    case 'export_note_md_frontmatter_cmd':
    case 'export_all_md_frontmatter_cmd':
    case 'export_jex_cmd':
    case 'export_raw_dir_cmd':
    case 'export_html_file_cmd':
    case 'export_html_dir_cmd':
      return {
        notes: mockNotes.length,
        resources: mockResources.length,
        output_dir: String(args.outputDir ?? args.destFile ?? 'C:\\Exports'),
      } satisfies ExportReport as T;
    default:
      return undefined as T;
  }
}
