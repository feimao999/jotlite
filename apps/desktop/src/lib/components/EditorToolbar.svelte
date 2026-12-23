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

  type IconName =
    | 'bold'
    | 'italic'
    | 'underline'
    | 'strike'
    | 'highlight'
    | 'link'
    | 'code'
    | 'code-block'
    | 'attach'
    | 'list-ul'
    | 'list-ol'
    | 'checkbox'
    | 'quote'
    | 'table'
    | 'hr'
    | 'toc'
    | 'calendar'
    | 'undo'
    | 'redo'
    | 'search';

  type ToolbarEntry =
    | { kind: 'sep'; id: string; width: number }
    | { kind: 'heading'; id: 'heading'; width: number }
    | { kind: 'moreFormat'; id: 'moreFormat'; width: number }
    | { kind: 'math'; id: 'math'; width: number }
    | {
        kind: 'action';
        id: string;
        icon: IconName;
        labelKey: string;
        shortcut?: string;
        action?: EditorFormatAction;
        special?: 'attach' | 'find';
        width: number;
      };

  const MIDDLE_ITEMS: ToolbarEntry[] = [
    { kind: 'heading', id: 'heading', width: 34 },
    { kind: 'action', id: 'bold', icon: 'bold', labelKey: 'wysiwyg.bold', shortcut: 'Ctrl+B', action: 'bold', width: 25 },
    { kind: 'action', id: 'italic', icon: 'italic', labelKey: 'wysiwyg.italic', shortcut: 'Ctrl+I', action: 'italic', width: 25 },
    { kind: 'action', id: 'underline', icon: 'underline', labelKey: 'editor.underline', shortcut: 'Ctrl+U', action: 'underline', width: 25 },
    { kind: 'action', id: 'strike', icon: 'strike', labelKey: 'wysiwyg.strike', action: 'strike', width: 25 },
    { kind: 'action', id: 'highlight', icon: 'highlight', labelKey: 'editor.highlight', shortcut: '==', action: 'highlight', width: 25 },
    { kind: 'moreFormat', id: 'moreFormat', width: 25 },
    { kind: 'sep', id: 'sep-1', width: 8 },
    { kind: 'action', id: 'link', icon: 'link', labelKey: 'wysiwyg.link', shortcut: 'Ctrl+K', action: 'link', width: 25 },
    { kind: 'action', id: 'inlineCode', icon: 'code', labelKey: 'wysiwyg.inlineCode', action: 'inlineCode', width: 25 },
    { kind: 'action', id: 'codeBlock', icon: 'code-block', labelKey: 'wysiwyg.codeBlock', action: 'codeBlock', width: 25 },
    { kind: 'action', id: 'attach', icon: 'attach', labelKey: 'editor.attachFile', special: 'attach', width: 25 },
    { kind: 'sep', id: 'sep-2', width: 8 },
    { kind: 'action', id: 'bulletList', icon: 'list-ul', labelKey: 'wysiwyg.bulletList', action: 'bulletList', width: 25 },
    { kind: 'action', id: 'orderedList', icon: 'list-ol', labelKey: 'wysiwyg.orderedList', action: 'orderedList', width: 25 },
    { kind: 'action', id: 'taskList', icon: 'checkbox', labelKey: 'wysiwyg.taskList', action: 'taskList', width: 25 },
    { kind: 'action', id: 'quote', icon: 'quote', labelKey: 'wysiwyg.quote', action: 'quote', width: 25 },
    { kind: 'action', id: 'table', icon: 'table', labelKey: 'wysiwyg.table', action: 'table', width: 25 },
    { kind: 'action', id: 'hr', icon: 'hr', labelKey: 'wysiwyg.hr', action: 'hr', width: 25 },
    { kind: 'sep', id: 'sep-3', width: 8 },
    { kind: 'math', id: 'math', width: 34 },
    { kind: 'action', id: 'toc', icon: 'toc', labelKey: 'editor.insertToc', shortcut: '[toc]', action: 'toc', width: 25 },
    { kind: 'action', id: 'dateTime', icon: 'calendar', labelKey: 'editor.insertDateTime', action: 'dateTime', width: 25 },
    { kind: 'sep', id: 'sep-4', width: 8 },
    { kind: 'action', id: 'undo', icon: 'undo', labelKey: 'wysiwyg.undo', shortcut: 'Ctrl+Z', action: 'undo', width: 25 },
    { kind: 'action', id: 'redo', icon: 'redo', labelKey: 'wysiwyg.redo', shortcut: 'Ctrl+Y', action: 'redo', width: 25 },
    { kind: 'action', id: 'find', icon: 'search', labelKey: 'editor.findInNote', shortcut: 'Ctrl+F', special: 'find', width: 25 },
  ];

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
  let leftGroupEl: HTMLDivElement | undefined = $state();
  let rightToggleEl: HTMLButtonElement | undefined = $state();

  let headingBtnEl: HTMLButtonElement | undefined = $state();
  let headingPopoverEl: HTMLDivElement | undefined = $state();
  let headingOpen = $state(false);

  let mathBtnEl: HTMLButtonElement | undefined = $state();
  let mathPopoverEl: HTMLDivElement | undefined = $state();
  let mathOpen = $state(false);

  let moreFormatBtnEl: HTMLButtonElement | undefined = $state();
  let moreFormatPopoverEl: HTMLDivElement | undefined = $state();
  let moreFormatOpen = $state(false);

  let overflowBtnEl: HTMLButtonElement | undefined = $state();
  let overflowPopoverEl: HTMLDivElement | undefined = $state();
  let overflowOpen = $state(false);

  let toolbarWidth = $state(1200);

  let visibleCount = $derived.by(() => {
    const leftW = showExternalEditor ? 88 : 62;
    const rightW = 74;
    const avail = Math.max(0, toolbarWidth - leftW - rightW - 22);
    const totalW = MIDDLE_ITEMS.reduce((acc, it) => acc + it.width, 0);
    if (totalW <= avail) return MIDDLE_ITEMS.length;

    // Reserve space for the overflow "..." button
    const budget = Math.max(0, avail - 30);
    let used = 0;
    let count = 0;
    for (let i = 0; i < MIDDLE_ITEMS.length; i++) {
      if (used + MIDDLE_ITEMS[i].width > budget) break;
      used += MIDDLE_ITEMS[i].width;
      count = i + 1;
    }
    // Avoid leaving a trailing separator right before the overflow button
    while (count > 0 && MIDDLE_ITEMS[count - 1].kind === 'sep') {
      count--;
    }
    return count;
  });

  let visibleItems = $derived(MIDDLE_ITEMS.slice(0, visibleCount));
  let overflowItems = $derived.by(() => {
    const rest = MIDDLE_ITEMS.slice(visibleCount);
    // Strip leading separator inside overflow drawer
    let start = 0;
    while (start < rest.length && rest[start].kind === 'sep') start++;
    return rest.slice(start);
  });

  function positionPopoverFallback(
    trigger: HTMLButtonElement | undefined,
    pop: HTMLDivElement | undefined,
  ) {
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
        if (pop.matches(':popover-open')) {
          pop.hidePopover();
        } else {
          (
            pop as unknown as { showPopover: (opts?: { source?: HTMLElement }) => void }
          ).showPopover(trigger ? { source: trigger } : undefined);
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

  function triggerEntry(entry: Extract<ToolbarEntry, { kind: 'action' }>, closePop?: HTMLDivElement) {
    if (closePop) closePopover(closePop);
    if (entry.special === 'attach') {
      onAttachFile();
    } else if (entry.special === 'find') {
      onOpenFind();
    } else if (entry.action) {
      onFormat(entry.action);
    }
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
      toolbarEl.querySelectorAll<HTMLButtonElement>(
        ':scope > .tb-group > button:not(:disabled), :scope > .tb-flow > button:not(:disabled), :scope > .toggle-editors-btn',
      ),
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
    const updateWidth = () => {
      if (toolbarEl) {
        toolbarWidth = toolbarEl.clientWidth;
      }
    };
    updateWidth();

    let ro: ResizeObserver | undefined;
    if (typeof ResizeObserver !== 'undefined' && toolbarEl) {
      ro = new ResizeObserver((entries) => {
        for (const entry of entries) {
          toolbarWidth = Math.floor(entry.contentRect.width);
        }
      });
      ro.observe(toolbarEl);
    }

    const onHeadingToggle = (ev: Event) => {
      const te = ev as ToggleEvent;
      headingOpen = te.newState === 'open';
      if (headingOpen) positionPopoverFallback(headingBtnEl, headingPopoverEl);
    };
    const onMathToggle = (ev: Event) => {
      const te = ev as ToggleEvent;
      mathOpen = te.newState === 'open';
      if (mathOpen) positionPopoverFallback(mathBtnEl, mathPopoverEl);
    };
    const onMoreFormatToggle = (ev: Event) => {
      const te = ev as ToggleEvent;
      moreFormatOpen = te.newState === 'open';
      if (moreFormatOpen) positionPopoverFallback(moreFormatBtnEl, moreFormatPopoverEl);
    };
    const onOverflowToggle = (ev: Event) => {
      const te = ev as ToggleEvent;
      overflowOpen = te.newState === 'open';
      if (overflowOpen) positionPopoverFallback(overflowBtnEl, overflowPopoverEl);
    };

    headingPopoverEl?.addEventListener('toggle', onHeadingToggle);
    mathPopoverEl?.addEventListener('toggle', onMathToggle);
    moreFormatPopoverEl?.addEventListener('toggle', onMoreFormatToggle);
    overflowPopoverEl?.addEventListener('toggle', onOverflowToggle);

    return () => {
      ro?.disconnect();
      headingPopoverEl?.removeEventListener('toggle', onHeadingToggle);
      mathPopoverEl?.removeEventListener('toggle', onMathToggle);
      moreFormatPopoverEl?.removeEventListener('toggle', onMoreFormatToggle);
      overflowPopoverEl?.removeEventListener('toggle', onOverflowToggle);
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
  <!-- Pinned Left Group: Navigation + External Editor (Joplin order) -->
  <div bind:this={leftGroupEl} class="tb-group" role="group" aria-label={t('editor.groupNav')}>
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

  <!-- Responsive Middle Formatting Flow -->
  <div class="tb-flow" role="group" aria-label={t('wysiwyg.groupStyle')}>
    {#each visibleItems as item (item.id)}
      {#if item.kind === 'sep'}
        <span class="tb-sep" role="separator" aria-orientation="vertical"></span>
      {:else if item.kind === 'heading'}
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
      {:else if item.kind === 'moreFormat'}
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
        >
          <Icon name="superscript" size={13} />
        </button>
      {:else if item.kind === 'math'}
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
        >
          <Icon name="math" size={13} />
          <Icon name="chevron-down" size={10} />
        </button>
      {:else}
        <button
          type="button"
          class="tb-btn"
          tabindex="-1"
          {disabled}
          title={item.shortcut ? `${t(item.labelKey)} (${item.shortcut})` : t(item.labelKey)}
          aria-label={t(item.labelKey)}
          onclick={() => triggerEntry(item)}
        >
          <Icon name={item.icon} size={14} />
        </button>
      {/if}
    {/each}

    <!-- Single Joplin-style Overflow Button when window shrinks -->
    {#if overflowItems.length > 0}
      <button
        bind:this={overflowBtnEl}
        type="button"
        class={['tb-btn', 'tb-overflow-btn', { active: overflowOpen }]}
        tabindex="-1"
        {disabled}
        aria-haspopup="menu"
        aria-expanded={overflowOpen}
        title={t('editor.moreTools')}
        aria-label={t('editor.moreTools')}
        onclick={() => togglePopoverMenu(overflowBtnEl, overflowPopoverEl)}
      >
        <Icon name="more" size={14} />
      </button>
    {/if}
  </div>

  <div class="tb-spacer"></div>

  <!-- Iconic Joplin Markdown / Rich Text segmented switch (always pinned on right) -->
  <button
    bind:this={rightToggleEl}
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

  <!-- Popover: Heading levels -->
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
    {#each [1, 2, 3, 4, 5, 6] as lvl (lvl)}
      <button
        type="button"
        class="tb-pop-item"
        role="menuitem"
        onclick={() => runMenuFormat(`heading${lvl}` as EditorFormatAction, headingPopoverEl)}
      >
        <span class={`pop-preview p-h${lvl}`}>{t('editor.headingLevel', { level: lvl })}</span>
        <span class="pop-hint">{'#'.repeat(lvl)}</span>
      </button>
    {/each}
  </div>

  <!-- Popover: Superscript / Subscript / Clear Formatting -->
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

  <!-- Popover: Math & Mermaid -->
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

  <!-- Popover: Overflowing Formatting Buttons (Joplin-style floating drawer) -->
  <div
    bind:this={overflowPopoverEl}
    popover="auto"
    class="tb-popover-menu tb-overflow-drawer"
    role="menu"
    aria-label={t('editor.moreTools')}
    tabindex="-1"
    onkeydown={(e) => handleMenuKeydown(e, overflowPopoverEl)}
  >
    {#each overflowItems as item (item.id)}
      {#if item.kind === 'sep'}
        <hr class="pop-sep" aria-hidden="true" />
      {:else if item.kind === 'heading'}
        <div class="overflow-heading-row">
          {#each [1, 2, 3] as lvl (lvl)}
            <button
              type="button"
              class="tb-pop-chip"
              role="menuitem"
              onclick={() => runMenuFormat(`heading${lvl}` as EditorFormatAction, overflowPopoverEl)}
            >
              H{lvl}
            </button>
          {/each}
          <button
            type="button"
            class="tb-pop-chip"
            role="menuitem"
            onclick={() => runMenuFormat('heading0', overflowPopoverEl)}
          >
            P
          </button>
        </div>
      {:else if item.kind === 'moreFormat'}
        <button
          type="button"
          class="tb-pop-item"
          role="menuitem"
          onclick={() => runMenuFormat('superscript', overflowPopoverEl)}
        >
          <Icon name="superscript" size={13} />
          <span class="pop-label">{t('editor.superscript')}</span>
          <span class="pop-hint">^sup^</span>
        </button>
        <button
          type="button"
          class="tb-pop-item"
          role="menuitem"
          onclick={() => runMenuFormat('subscript', overflowPopoverEl)}
        >
          <Icon name="subscript" size={13} />
          <span class="pop-label">{t('editor.subscript')}</span>
          <span class="pop-hint">~sub~</span>
        </button>
        <button
          type="button"
          class="tb-pop-item"
          role="menuitem"
          onclick={() => runMenuFormat('clearFormat', overflowPopoverEl)}
        >
          <Icon name="clear-format" size={13} />
          <span class="pop-label">{t('editor.clearFormat')}</span>
        </button>
      {:else if item.kind === 'math'}
        <button
          type="button"
          class="tb-pop-item"
          role="menuitem"
          onclick={() => runMenuFormat('mathInline', overflowPopoverEl)}
        >
          <Icon name="math" size={13} />
          <span class="pop-label">{t('editor.mathInline')}</span>
          <span class="pop-hint">$x$</span>
        </button>
        <button
          type="button"
          class="tb-pop-item"
          role="menuitem"
          onclick={() => runMenuFormat('mathBlock', overflowPopoverEl)}
        >
          <Icon name="math" size={13} />
          <span class="pop-label">{t('editor.mathBlock')}</span>
          <span class="pop-hint">$$</span>
        </button>
        <button
          type="button"
          class="tb-pop-item"
          role="menuitem"
          onclick={() => runMenuFormat('mermaid', overflowPopoverEl)}
        >
          <Icon name="mermaid" size={13} />
          <span class="pop-label">{t('editor.mermaidDiagram')}</span>
          <span class="pop-hint">mermaid</span>
        </button>
      {:else}
        <button
          type="button"
          class="tb-pop-item"
          role="menuitem"
          onclick={() => triggerEntry(item, overflowPopoverEl)}
        >
          <Icon name={item.icon} size={13} />
          <span class="pop-label">{t(item.labelKey)}</span>
          {#if item.shortcut}
            <span class="pop-hint">{item.shortcut}</span>
          {/if}
        </button>
      {/if}
    {/each}
  </div>
</div>

<style>
  .editor-toolbar {
    display: flex;
    align-items: center;
    height: 34px;
    padding: 0 6px;
    background: var(--j-bg-3);
    border-top: 1px solid var(--j-divider);
    border-bottom: 1px solid var(--j-divider);
    flex-shrink: 0;
    overflow: hidden;
    gap: 1px;
  }

  .tb-group,
  .tb-flow {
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
    width: 24px;
    height: 24px;
    padding: 0;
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
    width: 33px;
    padding: 0 2px;
  }

  .tb-overflow-btn {
    width: 26px;
    margin-left: 2px;
    border: 1px solid transparent;
  }

  .tb-overflow-btn:hover:not(:disabled),
  .tb-overflow-btn.active {
    border-color: var(--j-divider);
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
    min-width: 4px;
  }

  /* Top-layer native popover dropdown menu */
  .tb-popover-menu {
    margin: 0;
    padding: 4px 0;
    min-width: 190px;
    max-height: 70vh;
    overflow-y: auto;
    background: var(--j-bg-1);
    color: var(--j-color-1);
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    box-shadow: var(--shadow-popover);
    inset: auto;
    position-area: block-end span-inline-end;
    position-try-fallbacks: flip-block, flip-inline, flip-block flip-inline;
  }

  .tb-overflow-drawer {
    min-width: 210px;
    position-area: block-end span-inline-start;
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

  .overflow-heading-row {
    display: flex;
    gap: 4px;
    padding: 4px 8px;
  }

  .tb-pop-chip {
    flex: 1;
    height: 24px;
    border-radius: 3px;
    border: 1px solid var(--j-divider);
    background: var(--j-bg-3);
    color: var(--j-color-1);
    font-size: 11.5px;
    font-weight: 600;
  }

  .tb-pop-chip:hover {
    background: var(--j-hover-3);
  }

  .tb-pop-item {
    display: flex;
    align-items: center;
    gap: 8px;
    width: 100%;
    min-height: 26px;
    padding: 3px 10px;
    text-align: left;
    font-size: 12px;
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
    font-size: 10.5px;
    color: var(--j-color-faded);
    margin-left: 12px;
  }

  .pop-sep {
    border: none;
    border-top: 1px solid var(--j-divider);
    margin: 4px 0;
  }

  /* Authentic Joplin ToggleEditorsButton — always pinned on right */
  .toggle-editors-btn {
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
