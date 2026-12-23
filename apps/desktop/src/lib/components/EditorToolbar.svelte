<script lang="ts">
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';

  export type EditorFormatAction =
    | 'undo'
    | 'redo'
    | 'bold'
    | 'italic'
    | 'underline'
    | 'strike'
    | 'highlight'
    | 'superscript'
    | 'subscript'
    | 'clearFormat'
    | 'link'
    | 'inlineCode'
    | 'codeBlock'
    | 'bulletList'
    | 'orderedList'
    | 'taskList'
    | 'heading'
    | 'heading0'
    | 'heading1'
    | 'heading2'
    | 'heading3'
    | 'heading4'
    | 'heading5'
    | 'heading6'
    | 'hr'
    | 'quote'
    | 'table'
    | 'mathInline'
    | 'mathBlock'
    | 'mermaid'
    | 'toc'
    | 'dateTime';

  interface Props {
    isWysiwyg: boolean;
    canGoBack: boolean;
    canGoForward: boolean;
    isExternalEditing?: boolean;
    showExternalEditor?: boolean;
    disabled?: boolean;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onBack: () => void;
    onForward: () => void;
    onToggleExternalEditor: () => void;
    onFormat: (action: EditorFormatAction) => void;
    onAttachFile: () => void;
    onOpenFind: () => void;
    onToggleWysiwyg: () => void;
  }

  let {
    isWysiwyg,
    canGoBack,
    canGoForward,
    isExternalEditing = false,
    showExternalEditor = true,
    disabled = false,
    t,
    onBack,
    onForward,
    onToggleExternalEditor,
    onFormat,
    onAttachFile,
    onOpenFind,
    onToggleWysiwyg,
  }: Props = $props();

  let toolbarEl: HTMLDivElement | undefined = $state();
  let headingBtnEl: HTMLButtonElement | undefined = $state();
  let headingPopoverEl: HTMLDivElement | undefined = $state();
  let headingOpen = $state(false);

  let mathBtnEl: HTMLButtonElement | undefined = $state();
  let mathPopoverEl: HTMLDivElement | undefined = $state();
  let mathOpen = $state(false);

  let moreFormatBtnEl: HTMLButtonElement | undefined = $state();
  let moreFormatPopoverEl: HTMLDivElement | undefined = $state();
  let moreFormatOpen = $state(false);

  function positionPopoverFallback(trigger: HTMLButtonElement | undefined, pop: HTMLDivElement | undefined) {
    if (!trigger || !pop) return;
    if (typeof CSS !== 'undefined' && CSS.supports('position-area', 'block-end')) return;
    const rect = trigger.getBoundingClientRect();
    const popRect = pop.getBoundingClientRect();
    const below = rect.bottom + popRect.height + 6 <= window.innerHeight;
    pop.style.top = `${below ? rect.bottom + 3 : Math.max(4, rect.top - popRect.height - 3)}px`;
    const left = Math.max(6, Math.min(rect.left, window.innerWidth - popRect.width - 6));
    pop.style.left = `${left}px`;
  }

  function togglePopoverMenu(
    trigger: HTMLButtonElement | undefined,
    pop: HTMLDivElement | undefined,
  ) {
    if (!pop) return;
    if (typeof pop.togglePopover === 'function') {
      try {
        // Pass source element when supported so implicit anchor positioning works
        if (pop.matches(':popover-open')) {
          pop.hidePopover();
        } else {
          (pop as unknown as { showPopover: (opts?: { source?: HTMLElement }) => void }).showPopover(
            trigger ? { source: trigger } : undefined,
          );
        }
      } catch {
        pop.togglePopover();
      }
    } else {
      const isOpen = pop.dataset.fallbackOpen === 'true';
      pop.dataset.fallbackOpen = isOpen ? 'false' : 'true';
      if (!isOpen) {
        positionPopoverFallback(trigger, pop);
      }
    }
  }

  function closePopover(pop: HTMLDivElement | undefined) {
    if (!pop) return;
    if (typeof pop.hidePopover === 'function') {
      try {
        if (pop.matches(':popover-open')) pop.hidePopover();
      } catch {
        // ignore
      }
    } else {
      pop.dataset.fallbackOpen = 'false';
    }
  }

  function runMenuFormat(action: EditorFormatAction, pop: HTMLDivElement | undefined) {
    closePopover(pop);
    onFormat(action);
  }

  function handleMenuKeydown(e: KeyboardEvent, pop: HTMLDivElement | undefined) {
    if (!pop) return;
    const items = Array.from(pop.querySelectorAll<HTMLButtonElement>('button:not(:disabled)'));
    if (items.length === 0) return;
    const current = items.indexOf(document.activeElement as HTMLButtonElement);
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      e.preventDefault();
      e.stopPropagation();
      const next =
        e.key === 'ArrowDown'
          ? (current + 1) % items.length
          : (current - 1 + items.length) % items.length;
      items[next].focus();
    } else if (e.key === 'Home') {
      e.preventDefault();
      e.stopPropagation();
      items[0].focus();
    } else if (e.key === 'End') {
      e.preventDefault();
      e.stopPropagation();
      items[items.length - 1].focus();
    } else if (e.key === 'Escape' || e.key === 'Tab') {
      closePopover(pop);
    }
  }

  function handleToolbarKeydown(e: KeyboardEvent) {
    if (!toolbarEl) return;
    if (!['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(e.key)) return;
    const active = document.activeElement as HTMLElement | null;
    if (active && active.closest('[popover]')) return;
    const buttons = Array.from(
      toolbarEl.querySelectorAll<HTMLButtonElement>(':scope > .tb-group > button:not(:disabled), :scope > .toggle-editors-btn'),
    );
    if (buttons.length === 0) return;
    const idx = buttons.indexOf(active as HTMLButtonElement);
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

  onMount(() => {
    const onHeadingToggle = (ev: Event) => {
      const te = ev as ToggleEvent;
      headingOpen = te.newState === 'open';
      if (headingOpen) {
        positionPopoverFallback(headingBtnEl, headingPopoverEl);
      }
    };
    const onMathToggle = (ev: Event) => {
      const te = ev as ToggleEvent;
      mathOpen = te.newState === 'open';
      if (mathOpen) {
        positionPopoverFallback(mathBtnEl, mathPopoverEl);
      }
    };
    const onMoreFormatToggle = (ev: Event) => {
      const te = ev as ToggleEvent;
      moreFormatOpen = te.newState === 'open';
      if (moreFormatOpen) {
        positionPopoverFallback(moreFormatBtnEl, moreFormatPopoverEl);
      }
    };
    headingPopoverEl?.addEventListener('toggle', onHeadingToggle);
    mathPopoverEl?.addEventListener('toggle', onMathToggle);
    moreFormatPopoverEl?.addEventListener('toggle', onMoreFormatToggle);
    return () => {
      headingPopoverEl?.removeEventListener('toggle', onHeadingToggle);
      mathPopoverEl?.removeEventListener('toggle', onMathToggle);
      moreFormatPopoverEl?.removeEventListener('toggle', onMoreFormatToggle);
    };
  });
</script>

<div
  bind:this={toolbarEl}
  class="editor-toolbar"
  role="toolbar"
  aria-label={t('wysiwyg.toolbarLabel')}
  tabindex="-1"
  onkeydown={handleToolbarKeydown}
>
  <!-- Group 1: Navigation + External Editor (Joplin order) -->
  <div class="tb-group" role="group" aria-label={t('editor.groupNav')}>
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
    {#if showExternalEditor}
      <button
        type="button"
        class={['tb-btn', { active: isExternalEditing }]}
        tabindex="-1"
        aria-pressed={isExternalEditing}
        title={isExternalEditing ? t('editor.stopExternalEditor') : t('editor.externalEditor')}
        aria-label={t('editor.externalEditor')}
        onclick={onToggleExternalEditor}
      >
        <Icon name="external" size={14} />
      </button>
    {/if}
  </div>

  <span class="tb-sep" role="separator" aria-orientation="vertical"></span>

  <!-- Group 2: Heading Dropdown + Inline Text Style -->
  <div class="tb-group" role="group" aria-label={t('wysiwyg.groupStyle')}>
    <button
      bind:this={headingBtnEl}
      type="button"
      class={['tb-btn', 'tb-dropdown-btn', { active: headingOpen }]}
      tabindex="-1"
      {disabled}
      aria-haspopup="menu"
      aria-expanded={headingOpen}
      title={t('editor.headingMenu')}
      aria-label={t('editor.headingMenu')}
      onclick={() => togglePopoverMenu(headingBtnEl, headingPopoverEl)}
      onkeydown={(e) => {
        if (e.key === 'ArrowDown') {
          e.preventDefault();
          togglePopoverMenu(headingBtnEl, headingPopoverEl);
          queueMicrotask(() => headingPopoverEl?.querySelector<HTMLButtonElement>('button')?.focus());
        }
      }}
    >
      <Icon name="heading" size={13} />
      <Icon name="chevron-down" size={10} />
    </button>
    <div
      bind:this={headingPopoverEl}
      popover="auto"
      class="tb-popover-menu"
      role="menu"
      aria-label={t('editor.headingMenu')}
      tabindex="-1"
      onkeydown={(e) => handleMenuKeydown(e, headingPopoverEl)}
    >
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('heading0', headingPopoverEl)}
      >
        <span class="pop-preview p-body">{t('editor.paragraph')}</span>
        <span class="pop-hint">P</span>
      </button>
      <hr class="pop-sep" aria-hidden="true" />
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('heading1', headingPopoverEl)}
      >
        <span class="pop-preview p-h1">{t('editor.headingLevel', { level: 1 })}</span>
        <span class="pop-hint">#</span>
      </button>
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('heading2', headingPopoverEl)}
      >
        <span class="pop-preview p-h2">{t('editor.headingLevel', { level: 2 })}</span>
        <span class="pop-hint">##</span>
      </button>
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('heading3', headingPopoverEl)}
      >
        <span class="pop-preview p-h3">{t('editor.headingLevel', { level: 3 })}</span>
        <span class="pop-hint">###</span>
      </button>
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('heading4', headingPopoverEl)}
      >
        <span class="pop-preview p-h4">{t('editor.headingLevel', { level: 4 })}</span>
        <span class="pop-hint">####</span>
      </button>
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('heading5', headingPopoverEl)}
      >
        <span class="pop-preview p-h5">{t('editor.headingLevel', { level: 5 })}</span>
        <span class="pop-hint">#####</span>
      </button>
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('heading6', headingPopoverEl)}
      >
        <span class="pop-preview p-h6">{t('editor.headingLevel', { level: 6 })}</span>
        <span class="pop-hint">######</span>
      </button>
    </div>

    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={`${t('wysiwyg.bold')} (Ctrl+B)`}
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
      title={`${t('wysiwyg.italic')} (Ctrl+I)`}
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
      title={`${t('editor.underline')} (Ctrl+U)`}
      aria-label={t('editor.underline')}
      onclick={() => onFormat('underline')}
    >
      <Icon name="underline" size={14} />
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
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={`${t('editor.highlight')} (==text==)`}
      aria-label={t('editor.highlight')}
      onclick={() => onFormat('highlight')}
    >
      <Icon name="highlight" size={14} />
    </button>
    <button
      bind:this={moreFormatBtnEl}
      type="button"
      class={['tb-btn', { active: moreFormatOpen }]}
      tabindex="-1"
      {disabled}
      aria-haspopup="menu"
      aria-expanded={moreFormatOpen}
      title={t('editor.moreFormat')}
      aria-label={t('editor.moreFormat')}
      onclick={() => togglePopoverMenu(moreFormatBtnEl, moreFormatPopoverEl)}
      onkeydown={(e) => {
        if (e.key === 'ArrowDown') {
          e.preventDefault();
          togglePopoverMenu(moreFormatBtnEl, moreFormatPopoverEl);
          queueMicrotask(() =>
            moreFormatPopoverEl?.querySelector<HTMLButtonElement>('button')?.focus(),
          );
        }
      }}
    >
      <Icon name="more" size={14} />
    </button>
    <div
      bind:this={moreFormatPopoverEl}
      popover="auto"
      class="tb-popover-menu"
      role="menu"
      aria-label={t('editor.moreFormat')}
      tabindex="-1"
      onkeydown={(e) => handleMenuKeydown(e, moreFormatPopoverEl)}
    >
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('superscript', moreFormatPopoverEl)}
      >
        <Icon name="superscript" size={13} />
        <span class="pop-label">{t('editor.superscript')}</span>
        <span class="pop-hint">^sup^</span>
      </button>
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('subscript', moreFormatPopoverEl)}
      >
        <Icon name="subscript" size={13} />
        <span class="pop-label">{t('editor.subscript')}</span>
        <span class="pop-hint">~sub~</span>
      </button>
      <hr class="pop-sep" aria-hidden="true" />
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('clearFormat', moreFormatPopoverEl)}
      >
        <Icon name="clear-format" size={13} />
        <span class="pop-label">{t('editor.clearFormat')}</span>
      </button>
    </div>
  </div>

  <span class="tb-sep" role="separator" aria-orientation="vertical"></span>

  <!-- Group 3: Links, Code & Attachments -->
  <div class="tb-group" role="group" aria-label={t('wysiwyg.groupInsert')}>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={`${t('wysiwyg.link')} (Ctrl+K)`}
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

  <!-- Group 4: Lists, Quote, Table, HR -->
  <div class="tb-group" role="group" aria-label={t('wysiwyg.groupLists')}>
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
      title={t('wysiwyg.hr')}
      aria-label={t('wysiwyg.hr')}
      onclick={() => onFormat('hr')}
    >
      <Icon name="hr" size={14} />
    </button>
  </div>

  <span class="tb-sep" role="separator" aria-orientation="vertical"></span>

  <!-- Group 5: Math / Mermaid, TOC, DateTime -->
  <div class="tb-group" role="group" aria-label={t('editor.groupRichInsert')}>
    <button
      bind:this={mathBtnEl}
      type="button"
      class={['tb-btn', 'tb-dropdown-btn', { active: mathOpen }]}
      tabindex="-1"
      {disabled}
      aria-haspopup="menu"
      aria-expanded={mathOpen}
      title={t('editor.mathMenu')}
      aria-label={t('editor.mathMenu')}
      onclick={() => togglePopoverMenu(mathBtnEl, mathPopoverEl)}
      onkeydown={(e) => {
        if (e.key === 'ArrowDown') {
          e.preventDefault();
          togglePopoverMenu(mathBtnEl, mathPopoverEl);
          queueMicrotask(() => mathPopoverEl?.querySelector<HTMLButtonElement>('button')?.focus());
        }
      }}
    >
      <Icon name="math" size={13} />
      <Icon name="chevron-down" size={10} />
    </button>
    <div
      bind:this={mathPopoverEl}
      popover="auto"
      class="tb-popover-menu"
      role="menu"
      aria-label={t('editor.mathMenu')}
      tabindex="-1"
      onkeydown={(e) => handleMenuKeydown(e, mathPopoverEl)}
    >
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('mathInline', mathPopoverEl)}
      >
        <Icon name="math" size={13} />
        <span class="pop-label">{t('editor.mathInline')}</span>
        <span class="pop-hint">$x$</span>
      </button>
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('mathBlock', mathPopoverEl)}
      >
        <Icon name="math" size={13} />
        <span class="pop-label">{t('editor.mathBlock')}</span>
        <span class="pop-hint">$$</span>
      </button>
      <hr class="pop-sep" aria-hidden="true" />
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat('mermaid', mathPopoverEl)}
      >
        <Icon name="mermaid" size={13} />
        <span class="pop-label">{t('editor.mermaidDiagram')}</span>
        <span class="pop-hint">mermaid</span>
      </button>
    </div>

    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={`${t('editor.insertToc')} ([toc])`}
      aria-label={t('editor.insertToc')}
      onclick={() => onFormat('toc')}
    >
      <Icon name="toc" size={14} />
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

  <!-- Group 6: History & Find in Note -->
  <div class="tb-group" role="group" aria-label={t('wysiwyg.groupHistory')}>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={`${t('wysiwyg.undo')} (Ctrl+Z)`}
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
      title={`${t('wysiwyg.redo')} (Ctrl+Y)`}
      aria-label={t('wysiwyg.redo')}
      onclick={() => onFormat('redo')}
    >
      <Icon name="redo" size={14} />
    </button>
    <button
      type="button"
      class="tb-btn"
      tabindex="-1"
      {disabled}
      title={`${t('editor.findInNote')} (Ctrl+F)`}
      aria-label={t('editor.findInNote')}
      onclick={onOpenFind}
    >
      <Icon name="search" size={14} />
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
    padding: 0 6px;
    background: var(--j-bg-3);
    border-top: 1px solid var(--j-divider);
    border-bottom: 1px solid var(--j-divider);
    flex-shrink: 0;
    overflow-x: auto;
    overflow-y: hidden;
    gap: 1px;
  }

  .tb-group {
    display: inline-flex;
    align-items: center;
    gap: 1px;
    flex-shrink: 0;
  }

  .tb-sep {
    width: 1px;
    height: 15px;
    background: var(--j-divider);
    margin: 0 3px;
    flex-shrink: 0;
  }

  .tb-btn {
    min-width: 24px;
    height: 24px;
    padding: 0 2px;
    border-radius: 3px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 1px;
    color: var(--j-color-3);
    flex-shrink: 0;
    transition: background-color 0.1s ease, color 0.1s ease;
  }

  .tb-dropdown-btn {
    padding: 0 3px;
    min-width: 32px;
  }

  .tb-btn:hover:not(:disabled) {
    background: var(--j-hover-3);
    color: var(--j-color-1);
  }

  .tb-btn:active:not(:disabled) {
    background: var(--j-active-3);
  }

  .tb-btn.active {
    background: var(--j-hover-3);
    color: var(--j-color-4);
  }

  .tb-btn:disabled {
    opacity: 0.32;
  }

  .tb-spacer {
    flex: 1;
    min-width: 6px;
  }

  /* Top-layer native popover dropdown menu (never clipped by toolbar horizontal scroll) */
  .tb-popover-menu {
    margin: 0;
    padding: 4px 0;
    min-width: 184px;
    background: var(--j-bg-1);
    color: var(--j-color-1);
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    box-shadow: var(--shadow-popover);
    inset: auto;
    position-area: block-end span-inline-end;
    position-try-fallbacks: flip-block, flip-inline, flip-block flip-inline;
  }

  .tb-popover-menu:popover-open {
    display: flex;
    flex-direction: column;
  }

  @supports not (position-area: block-end) {
    .tb-popover-menu {
      position: fixed;
      inset: auto;
      margin: 0;
    }
  }

  .tb-pop-item {
    display: flex;
    align-items: center;
    gap: 8px;
    width: 100%;
    min-height: 28px;
    padding: 3px 10px;
    text-align: left;
    font-size: 12.5px;
    color: var(--j-color-1);
  }

  .tb-pop-item:hover,
  .tb-pop-item:focus-visible {
    background: var(--j-hover-3);
    outline: none;
  }

  .pop-label,
  .pop-preview {
    flex: 1;
    white-space: nowrap;
  }

  .pop-preview.p-h1 {
    font-size: 15px;
    font-weight: 700;
  }
  .pop-preview.p-h2 {
    font-size: 14px;
    font-weight: 700;
  }
  .pop-preview.p-h3 {
    font-size: 13px;
    font-weight: 600;
  }
  .pop-preview.p-h4 {
    font-size: 12.5px;
    font-weight: 600;
  }
  .pop-preview.p-h5,
  .pop-preview.p-h6 {
    font-size: 12px;
    font-weight: 600;
    color: var(--j-color-faded);
  }

  .pop-hint {
    font-family: var(--font-mono);
    font-size: 11px;
    color: var(--j-color-faded);
    margin-left: 12px;
  }

  .pop-sep {
    border: none;
    border-top: 1px solid var(--j-divider);
    margin: 4px 0;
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
