<script lang="ts">
  export type IconName =
    | 'all-notes'
    | 'book'
    | 'folder'
    | 'tag'
    | 'trash'
    | 'todo'
    | 'conflict'
    | 'sync'
    | 'check'
    | 'alert'
    | 'settings'
    | 'plus'
    | 'search'
    | 'close'
    | 'chevron-down'
    | 'chevron-right'
    | 'chevron-up'
    | 'sort-updated'
    | 'sort-created'
    | 'sort-title'
    | 'arrow-up'
    | 'arrow-down'
    | 'sidebar'
    | 'list'
    | 'layout-split'
    | 'layout-edit'
    | 'layout-preview'
    | 'bold'
    | 'italic'
    | 'underline'
    | 'strike'
    | 'highlight'
    | 'superscript'
    | 'subscript'
    | 'clear-format'
    | 'link'
    | 'code'
    | 'code-block'
    | 'attach'
    | 'list-ul'
    | 'list-ol'
    | 'checkbox'
    | 'heading'
    | 'hr'
    | 'quote'
    | 'table'
    | 'math'
    | 'toc'
    | 'mermaid'
    | 'calendar'
    | 'history'
    | 'share'
    | 'export'
    | 'import'
    | 'markdown'
    | 'wysiwyg'
    | 'back'
    | 'forward'
    | 'undo'
    | 'redo'
    | 'lock'
    | 'key'
    | 'edit'
    | 'external'
    | 'info'
    | 'clipper'
    | 'database'
    | 'palette'
    | 'copy'
    | 'more'
    | 'keyboard'
    | 'printer';

  interface Props {
    name: IconName;
    size?: number;
    class?: string;
  }

  let { name, size = 15, class: className = '' }: Props = $props();
</script>

<svg
  class={['j-icon', className]}
  width={size}
  height={size}
  viewBox="0 0 24 24"
  fill="none"
  stroke="currentColor"
  stroke-width="1.9"
  stroke-linecap="round"
  stroke-linejoin="round"
  aria-hidden="true"
>
  {#if name === 'all-notes'}
    <path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z" />
    <polyline points="14 2 14 8 20 8" />
    <line x1="8" y1="13" x2="16" y2="13" />
    <line x1="8" y1="17" x2="13" y2="17" />
  {:else if name === 'book'}
    <path d="M4 19.5A2.5 2.5 0 0 1 6.5 17H20" />
    <path d="M6.5 2H20v20H6.5A2.5 2.5 0 0 1 4 19.5v-15A2.5 2.5 0 0 1 6.5 2z" />
  {:else if name === 'folder'}
    <path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z" />
  {:else if name === 'tag'}
    <path d="M20.59 13.41l-7.17 7.17a2 2 0 0 1-2.83 0L2 12V2h10l8.59 8.59a2 2 0 0 1 0 2.82z" />
    <circle cx="7" cy="7" r="1.4" fill="currentColor" stroke="none" />
  {:else if name === 'trash'}
    <polyline points="3 6 5 6 21 6" />
    <path d="M19 6l-1 14a2 2 0 0 1-2 2H8a2 2 0 0 1-2-2L5 6" />
    <path d="M10 11v6" />
    <path d="M14 11v6" />
    <path d="M9 6V4a1 1 0 0 1 1-1h4a1 1 0 0 1 1 1v2" />
  {:else if name === 'todo' || name === 'checkbox'}
    <rect x="3" y="3" width="18" height="18" rx="2.5" />
    <polyline points="8.5 12.2 11 14.8 16 9.2" />
  {:else if name === 'conflict' || name === 'alert'}
    <path d="M10.29 3.86L1.82 18a2 2 0 0 0 1.71 3h16.94a2 2 0 0 0 1.71-3L13.71 3.86a2 2 0 0 0-3.42 0z" />
    <line x1="12" y1="9" x2="12" y2="13" />
    <circle cx="12" cy="17" r="0.9" fill="currentColor" stroke="none" />
  {:else if name === 'sync'}
    <path d="M21 12a9 9 0 0 0-15.5-6.36L3 8" />
    <polyline points="3 3 3 8 8 8" />
    <path d="M3 12a9 9 0 0 0 15.5 6.36L21 16" />
    <polyline points="21 21 21 16 16 16" />
  {:else if name === 'check'}
    <polyline points="20 6 9 17 4 12" />
  {:else if name === 'settings'}
    <circle cx="12" cy="12" r="3" />
    <path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09a1.65 1.65 0 0 0-1-1.51 1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09a1.65 1.65 0 0 0 1.51-1 1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33h.08a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82v.08a1.65 1.65 0 0 0 1.51 1H21a2 2 0 1 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z" />
  {:else if name === 'plus'}
    <line x1="12" y1="5" x2="12" y2="19" />
    <line x1="5" y1="12" x2="19" y2="12" />
  {:else if name === 'search'}
    <circle cx="11" cy="11" r="7" />
    <line x1="21" y1="21" x2="16.65" y2="16.65" />
  {:else if name === 'close'}
    <line x1="18" y1="6" x2="6" y2="18" />
    <line x1="6" y1="6" x2="18" y2="18" />
  {:else if name === 'chevron-down'}
    <polyline points="6 9 12 15 18 9" />
  {:else if name === 'chevron-right'}
    <polyline points="9 6 15 12 9 18" />
  {:else if name === 'chevron-up'}
    <polyline points="18 15 12 9 6 15" />
  {:else if name === 'sort-updated' || name === 'calendar'}
    <rect x="3" y="4" width="18" height="17" rx="2" />
    <line x1="16" y1="2" x2="16" y2="6" />
    <line x1="8" y1="2" x2="8" y2="6" />
    <line x1="3" y1="10" x2="21" y2="10" />
  {:else if name === 'sort-created'}
    <rect x="3" y="4" width="18" height="17" rx="2" />
    <line x1="16" y1="2" x2="16" y2="6" />
    <line x1="8" y1="2" x2="8" y2="6" />
    <line x1="3" y1="10" x2="21" y2="10" />
    <line x1="12" y1="13" x2="12" y2="18" />
    <line x1="9.5" y1="15.5" x2="14.5" y2="15.5" />
  {:else if name === 'sort-title'}
    <path d="M5 19L11.5 5h1L19 19" />
    <line x1="7.5" y1="14" x2="16.5" y2="14" />
  {:else if name === 'arrow-up'}
    <line x1="12" y1="19" x2="12" y2="5" />
    <polyline points="6 11 12 5 18 11" />
  {:else if name === 'arrow-down'}
    <line x1="12" y1="5" x2="12" y2="19" />
    <polyline points="18 13 12 19 6 13" />
  {:else if name === 'sidebar'}
    <rect x="3" y="3" width="18" height="18" rx="2" />
    <line x1="9" y1="3" x2="9" y2="21" />
  {:else if name === 'list'}
    <rect x="3" y="3" width="18" height="18" rx="2" />
    <line x1="8" y1="8" x2="16" y2="8" />
    <line x1="8" y1="12" x2="16" y2="12" />
    <line x1="8" y1="16" x2="13" y2="16" />
  {:else if name === 'layout-split'}
    <rect x="3" y="3" width="18" height="18" rx="2" />
    <line x1="12" y1="3" x2="12" y2="21" />
  {:else if name === 'layout-edit'}
    <rect x="3" y="3" width="18" height="18" rx="2" />
    <line x1="7" y1="9" x2="15" y2="9" />
    <line x1="7" y1="13" x2="17" y2="13" />
    <line x1="7" y1="17" x2="12" y2="17" />
  {:else if name === 'layout-preview'}
    <path d="M1 12s4-7 11-7 11 7 11 7-4 7-11 7-11-7-11-7z" />
    <circle cx="12" cy="12" r="3" />
  {:else if name === 'bold'}
    <path d="M6 4h8a4 4 0 0 1 4 4 4 4 0 0 1-4 4H6z" />
    <path d="M6 12h9a4 4 0 0 1 4 4 4 4 0 0 1-4 4H6z" />
  {:else if name === 'italic'}
    <line x1="19" y1="4" x2="10" y2="4" />
    <line x1="14" y1="20" x2="5" y2="20" />
    <line x1="15" y1="4" x2="9" y2="20" />
  {:else if name === 'strike'}
    <line x1="4" y1="12" x2="20" y2="12" />
    <path d="M17.5 7.5C17.5 5.2 15.2 4 12 4S6.5 5.2 6.5 7.5c0 2 1.8 3 4.5 3.6" />
    <path d="M6.5 16.5C6.5 18.8 8.8 20 12 20s5.5-1.2 5.5-3.5c0-1.2-.6-2.1-1.7-2.7" />
  {:else if name === 'underline'}
    <path d="M6 4v6a6 6 0 0 0 12 0V4" />
    <line x1="4" y1="20" x2="20" y2="20" />
  {:else if name === 'highlight'}
    <path d="M9 11l-6 6v3h9l3-3" />
    <path d="M22 12l-4.6 4.6a2 2 0 0 1-2.8 0l-5.2-5.2a2 2 0 0 1 0-2.8L14 4" />
  {:else if name === 'superscript'}
    <path d="M4 19l8-8" />
    <path d="M12 19l-8-8" />
    <path d="M20 9h-4c0-1.5.44-2 1.5-2.5S20 5.33 20 4a2 2 0 0 0-3.5-1.3" />
  {:else if name === 'subscript'}
    <path d="M4 5l8 8" />
    <path d="M12 5l-8 8" />
    <path d="M20 19h-4c0-1.5.44-2 1.5-2.5S20 15.33 20 14a2 2 0 0 0-3.5-1.3" />
  {:else if name === 'clear-format'}
    <path d="M4 7V4h16v3" />
    <path d="M12 4l-3 16" />
    <line x1="15" y1="15" x2="21" y2="21" />
    <line x1="21" y1="15" x2="15" y2="21" />
  {:else if name === 'math'}
    <path d="M18 5H6l6 7-6 7h12" />
  {:else if name === 'toc'}
    <line x1="4" y1="6" x2="15" y2="6" />
    <line x1="8" y1="12" x2="20" y2="12" />
    <line x1="8" y1="18" x2="18" y2="18" />
    <line x1="4" y1="12" x2="4.01" y2="12" />
    <line x1="4" y1="18" x2="4.01" y2="18" />
  {:else if name === 'mermaid'}
    <rect x="3" y="4" width="6" height="5" rx="1" />
    <rect x="15" y="4" width="6" height="5" rx="1" />
    <rect x="9" y="15" width="6" height="5" rx="1" />
    <path d="M6 9v2a1 1 0 0 0 1 1h10a1 1 0 0 0 1-1V9" />
    <line x1="12" y1="12" x2="12" y2="15" />
  {:else if name === 'copy'}
    <rect x="9" y="9" width="13" height="13" rx="2" />
    <path d="M5 15H4a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2v1" />
  {:else if name === 'more'}
    <circle cx="12" cy="5" r="1.4" fill="currentColor" stroke="none" />
    <circle cx="12" cy="12" r="1.4" fill="currentColor" stroke="none" />
    <circle cx="12" cy="19" r="1.4" fill="currentColor" stroke="none" />
  {:else if name === 'link'}
    <path d="M10 13a5 5 0 0 0 7.54.54l3-3a5 5 0 0 0-7.07-7.07l-1.72 1.71" />
    <path d="M14 11a5 5 0 0 0-7.54-.54l-3 3a5 5 0 0 0 7.07 7.07l1.71-1.71" />
  {:else if name === 'code'}
    <polyline points="16 18 22 12 16 6" />
    <polyline points="8 6 2 12 8 18" />
  {:else if name === 'code-block'}
    <rect x="3" y="4" width="18" height="16" rx="2" />
    <polyline points="9 10 7 12 9 14" />
    <polyline points="15 10 17 12 15 14" />
    <line x1="13" y1="9" x2="11" y2="15" />
  {:else if name === 'attach'}
    <path d="M21.44 11.05l-9.19 9.19a6 6 0 0 1-8.49-8.49l9.19-9.19a4 4 0 0 1 5.66 5.66l-9.2 9.19a2 2 0 0 1-2.83-2.83l8.49-8.48" />
  {:else if name === 'list-ul'}
    <line x1="9" y1="6" x2="20" y2="6" />
    <line x1="9" y1="12" x2="20" y2="12" />
    <line x1="9" y1="18" x2="20" y2="18" />
    <circle cx="4.5" cy="6" r="1.2" fill="currentColor" stroke="none" />
    <circle cx="4.5" cy="12" r="1.2" fill="currentColor" stroke="none" />
    <circle cx="4.5" cy="18" r="1.2" fill="currentColor" stroke="none" />
  {:else if name === 'list-ol'}
    <line x1="10" y1="6" x2="20" y2="6" />
    <line x1="10" y1="12" x2="20" y2="12" />
    <line x1="10" y1="18" x2="20" y2="18" />
    <path d="M4 6h1.5v4" />
    <path d="M4 10h3" />
    <path d="M6 18H4c0-1 2-2 2-3s-1-1.5-2-1" />
  {:else if name === 'heading'}
    <path d="M6 4v16" />
    <path d="M18 4v16" />
    <path d="M6 12h12" />
  {:else if name === 'hr'}
    <line x1="3" y1="12" x2="21" y2="12" />
  {:else if name === 'quote'}
    <path d="M3 21c3 0 7-1 7-8V5H4v6h3c0 4-1 6-4 7" />
    <path d="M14 21c3 0 7-1 7-8V5h-6v6h3c0 4-1 6-4 7" />
  {:else if name === 'table'}
    <rect x="3" y="4" width="18" height="16" rx="2" />
    <line x1="3" y1="10" x2="21" y2="10" />
    <line x1="3" y1="15" x2="21" y2="15" />
    <line x1="10" y1="4" x2="10" y2="20" />
  {:else if name === 'history'}
    <circle cx="12" cy="12" r="9" />
    <polyline points="12 7 12 12 15.5 14" />
  {:else if name === 'share'}
    <circle cx="18" cy="5" r="3" />
    <circle cx="6" cy="12" r="3" />
    <circle cx="18" cy="19" r="3" />
    <line x1="8.59" y1="13.51" x2="15.42" y2="17.49" />
    <line x1="15.41" y1="6.51" x2="8.59" y2="10.49" />
  {:else if name === 'export'}
    <path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4" />
    <polyline points="17 8 12 3 7 8" />
    <line x1="12" y1="3" x2="12" y2="15" />
  {:else if name === 'import'}
    <path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4" />
    <polyline points="7 10 12 15 17 10" />
    <line x1="12" y1="15" x2="12" y2="3" />
  {:else if name === 'markdown'}
    <rect x="2" y="5" width="20" height="14" rx="2" />
    <path d="M5.5 15V9l2.7 3.2L10.9 9v6" />
    <path d="M16.5 9v6" />
    <polyline points="14.2 12.8 16.5 15.2 18.8 12.8" />
  {:else if name === 'wysiwyg' || name === 'edit'}
    <path d="M11 4H4a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h14a2 2 0 0 0 2-2v-7" />
    <path d="M18.5 2.5a2.121 2.121 0 0 1 3 3L12 15l-4 1 1-4 9.5-9.5z" />
  {:else if name === 'back'}
    <line x1="19" y1="12" x2="5" y2="12" />
    <polyline points="11 18 5 12 11 6" />
  {:else if name === 'forward'}
    <line x1="5" y1="12" x2="19" y2="12" />
    <polyline points="13 6 19 12 13 18" />
  {:else if name === 'undo'}
    <polyline points="9 14 4 9 9 4" />
    <path d="M20 20v-7a4 4 0 0 0-4-4H4" />
  {:else if name === 'redo'}
    <polyline points="15 14 20 9 15 4" />
    <path d="M4 20v-7a4 4 0 0 1 4-4h12" />
  {:else if name === 'lock'}
    <rect x="3" y="11" width="18" height="11" rx="2" />
    <path d="M7 11V7a5 5 0 0 1 10 0v4" />
  {:else if name === 'key'}
    <circle cx="7.5" cy="15.5" r="4.5" />
    <path d="M21 2l-9.6 9.6" />
    <path d="M15.5 7.5l3 3" />
    <path d="M18.5 4.5l3 3" />
  {:else if name === 'external'}
    <path d="M18 13v6a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V8a2 2 0 0 1 2-2h6" />
    <polyline points="15 3 21 3 21 9" />
    <line x1="10" y1="14" x2="21" y2="3" />
  {:else if name === 'info'}
    <circle cx="12" cy="12" r="9" />
    <line x1="12" y1="16" x2="12" y2="12" />
    <circle cx="12" cy="8" r="0.9" fill="currentColor" stroke="none" />
  {:else if name === 'clipper'}
    <path d="M16 4h2a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2h2" />
    <rect x="8" y="2" width="8" height="4" rx="1" />
  {:else if name === 'database'}
    <ellipse cx="12" cy="5" rx="9" ry="3" />
    <path d="M21 12c0 1.66-4 3-9 3s-9-1.34-9-3" />
    <path d="M3 5v14c0 1.66 4 3 9 3s9-1.34 9-3V5" />
  {:else if name === 'palette'}
    <circle cx="12" cy="12" r="9" />
    <circle cx="9" cy="10" r="1.2" fill="currentColor" stroke="none" />
    <circle cx="14" cy="9" r="1.2" fill="currentColor" stroke="none" />
    <circle cx="15.5" cy="13.5" r="1.2" fill="currentColor" stroke="none" />
    <circle cx="10" cy="15" r="1.2" fill="currentColor" stroke="none" />
  {:else if name === 'keyboard'}
    <rect x="2" y="5" width="20" height="14" rx="2" />
    <line x1="6" y1="9" x2="6.01" y2="9" />
    <line x1="10" y1="9" x2="10.01" y2="9" />
    <line x1="14" y1="9" x2="14.01" y2="9" />
    <line x1="18" y1="9" x2="18.01" y2="9" />
    <line x1="7" y1="15" x2="17" y2="15" />
  {:else if name === 'printer'}
    <polyline points="6 9 6 2 18 2 18 9" />
    <path d="M6 18H4a2 2 0 0 1-2-2v-5a2 2 0 0 1 2-2h16a2 2 0 0 1 2 2v5a2 2 0 0 1-2 2h-2" />
    <rect x="6" y="14" width="12" height="8" />
  {/if}
</svg>

<style>
  .j-icon {
    display: inline-block;
    flex-shrink: 0;
    vertical-align: middle;
  }
</style>
