<script lang="ts">
  import Icon from './Icon.svelte';

  export type EditorFormatAction =
    | 'undo'
    | 'redo'
    | 'bold'
    | 'italic'
    | 'strike'
    | 'link'
    | 'inlineCode'
    | 'codeBlock'
    | 'bulletList'
    | 'orderedList'
    | 'taskList'
    | 'heading'
    | 'hr'
    | 'quote'
    | 'table'
    | 'dateTime';

  interface Props {
    isWysiwyg: boolean;
    canGoBack: boolean;
    canGoForward: boolean;
    disabled?: boolean;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onBack: () => void;
    onForward: () => void;
    onFormat: (action: EditorFormatAction) => void;
    onAttachFile: () => void;
    onToggleWysiwyg: () => void;
  }

  let {
    isWysiwyg,
    canGoBack,
    canGoForward,
    disabled = false,
    t,
    onBack,
    onForward,
    onFormat,
    onAttachFile,
    onToggleWysiwyg,
  }: Props = $props();

  let toolbarEl: HTMLDivElement | undefined = $state();

  function handleToolbarKeydown(e: KeyboardEvent) {
    if (!toolbarEl) return;
    if (!['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(e.key)) return;
    const buttons = Array.from(
      toolbarEl.querySelectorAll<HTMLButtonElement>('button:not(:disabled)'),
    );
    if (buttons.length === 0) return;
    const idx = buttons.indexOf(document.activeElement as HTMLButtonElement);
    if (idx === -1) return;
    e.preventDefault();
    let next = idx;
    if (e.key === 'ArrowRight') next = (idx + 1) % buttons.length;
    else if (e.key === 'ArrowLeft') next = (idx - 1 + buttons.length) % buttons.length;
    else if (e.key === 'Home') next = 0;
    else if (e.key === 'End') next = buttons.length - 1;
    buttons.forEach((b, i) => (b.tabIndex = i === next ? 0 : -1));
    buttons[next].focus();
  }
</script>

<div
  bind:this={toolbarEl}
  class="editor-toolbar"
  role="toolbar"
  aria-label={t('wysiwyg.toolbarLabel')}
  tabindex="-1"
  onkeydown={handleToolbarKeydown}
>
  <div class="tb-group">
    <button
      type="button"
      class="tb-btn"
      tabindex="0"
      disabled={!canGoBack}
      title={t('editor.back')}
      aria-label={t('editor.back')}
      onclick={onBack}
    >
      <Icon name="back" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      disabled={!canGoForward}
      title={t('editor.forward')}
      aria-label={t('editor.forward')}
      onclick={onForward}
    >
      <Icon name="forward" size={14} />
    </button>
  </div>

  <span class="tb-sep" role="separator" aria-orientation="vertical"></span>

  <div class="tb-group">
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.bold')}
      aria-label={t('wysiwyg.bold')}
      onclick={() => onFormat('bold')}
    >
      <Icon name="bold" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.italic')}
      aria-label={t('wysiwyg.italic')}
      onclick={() => onFormat('italic')}
    >
      <Icon name="italic" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.strike')}
      aria-label={t('wysiwyg.strike')}
      onclick={() => onFormat('strike')}
    >
      <Icon name="strike" size={14} />
    </button>
  </div>

  <span class="tb-sep" role="separator" aria-orientation="vertical"></span>

  <div class="tb-group">
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.link')}
      aria-label={t('wysiwyg.link')}
      onclick={() => onFormat('link')}
    >
      <Icon name="link" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.inlineCode')}
      aria-label={t('wysiwyg.inlineCode')}
      onclick={() => onFormat('inlineCode')}
    >
      <Icon name="code" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.codeBlock')}
      aria-label={t('wysiwyg.codeBlock')}
      onclick={() => onFormat('codeBlock')}
    >
      <Icon name="code-block" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('editor.attachFile')}
      aria-label={t('editor.attachFile')}
      onclick={onAttachFile}
    >
      <Icon name="attach" size={14} />
    </button>
  </div>

  <span class="tb-sep" role="separator" aria-orientation="vertical"></span>

  <div class="tb-group">
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.bulletList')}
      aria-label={t('wysiwyg.bulletList')}
      onclick={() => onFormat('bulletList')}
    >
      <Icon name="list-ul" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.orderedList')}
      aria-label={t('wysiwyg.orderedList')}
      onclick={() => onFormat('orderedList')}
    >
      <Icon name="list-ol" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.taskList')}
      aria-label={t('wysiwyg.taskList')}
      onclick={() => onFormat('taskList')}
    >
      <Icon name="checkbox" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.groupHeadings')}
      aria-label={t('wysiwyg.groupHeadings')}
      onclick={() => onFormat('heading')}
    >
      <Icon name="heading" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.hr')}
      aria-label={t('wysiwyg.hr')}
      onclick={() => onFormat('hr')}
    >
      <Icon name="hr" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.quote')}
      aria-label={t('wysiwyg.quote')}
      onclick={() => onFormat('quote')}
    >
      <Icon name="quote" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.table')}
      aria-label={t('wysiwyg.table')}
      onclick={() => onFormat('table')}
    >
      <Icon name="table" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('editor.insertDateTime')}
      aria-label={t('editor.insertDateTime')}
      onclick={() => onFormat('dateTime')}
    >
      <Icon name="calendar" size={14} />
    </button>
  </div>

  <span class="tb-sep" role="separator" aria-orientation="vertical"></span>

  <div class="tb-group">
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.undo')}
      aria-label={t('wysiwyg.undo')}
      onclick={() => onFormat('undo')}
    >
      <Icon name="undo" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={t('wysiwyg.redo')}
      aria-label={t('wysiwyg.redo')}
      onclick={() => onFormat('redo')}
    >
      <Icon name="redo" size={14} />
    </button>
  </div>

  <div class="tb-spacer"></div>

  <!-- Iconic Joplin Markdown / Rich Text segmented switch -->
  <button
    type="button"
    class="toggle-editors-btn"
    tabindex="-1"
    title={t('editor.toggleEditors')}
    aria-label={t('editor.toggleEditors')}
    aria-pressed={isWysiwyg}
    onclick={onToggleWysiwyg}
  >
    <span class={['seg', 'left', { active: !isWysiwyg }]}>
      <Icon name="markdown" size={15} />
    </span>
    <span class={['seg', 'right', { active: isWysiwyg }]}>
      <Icon name="wysiwyg" size={13} />
    </span>
  </button>
</div>

<style>
  .editor-toolbar {
    display: flex;
    align-items: center;
    height: 36px;
    padding: 0 10px 0 8px;
    background: var(--j-bg-3);
    border-top: 1px solid var(--j-divider);
    border-bottom: 1px solid var(--j-divider);
    flex-shrink: 0;
    overflow-x: auto;
    overflow-y: hidden;
    gap: 2px;
  }

  .tb-group {
    display: inline-flex;
    align-items: center;
    gap: 1px;
    flex-shrink: 0;
  }

  .tb-sep {
    width: 1px;
    height: 16px;
    background: var(--j-divider);
    margin: 0 5px;
    flex-shrink: 0;
  }

  .tb-btn {
    width: 26px;
    height: 26px;
    border-radius: 3px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-3);
    flex-shrink: 0;
    transition: background-color 0.1s ease;
  }

  .tb-btn:hover:not(:disabled) {
    background: var(--j-hover-3);
    color: var(--j-color-1);
  }

  .tb-btn:active:not(:disabled) {
    background: var(--j-active-3);
  }

  .tb-btn:disabled {
    opacity: 0.32;
  }

  .tb-spacer {
    flex: 1;
    min-width: 8px;
  }

  /* Authentic Joplin ToggleEditorsButton — pinned on right even on narrow windows */
  .toggle-editors-btn {
    position: sticky;
    right: 0;
    display: inline-flex;
    align-items: center;
    padding: 0 0 0 6px;
    background: var(--j-bg-3);
    flex-shrink: 0;
    border-radius: 4px;
  }

  .toggle-editors-btn .seg {
    width: 28px;
    height: 20px;
    border: 1px solid var(--j-color-3);
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: var(--j-color-3);
    opacity: 0.5;
    transition:
      background-color 0.12s ease,
      color 0.12s ease,
      opacity 0.12s ease;
  }

  .toggle-editors-btn .seg.left {
    border-radius: 4px 0 0 4px;
  }

  .toggle-editors-btn .seg.right {
    border-radius: 0 4px 4px 0;
    border-left: none;
  }

  .toggle-editors-btn .seg.active {
    background: var(--j-color-3);
    color: var(--j-bg-3);
    opacity: 1;
  }

  .toggle-editors-btn:hover .seg:not(.active) {
    opacity: 0.85;
  }
</style>
