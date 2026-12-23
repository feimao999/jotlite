<script lang="ts">
  import { onDestroy, onMount } from 'svelte';
  import { open } from '@tauri-apps/plugin-dialog';
  import Icon, { type IconName } from './Icon.svelte';
  import * as api from '../api';
  import { DATE_FORMATS, TIME_FORMATS, formatDate, formatTime } from '../dateFormat';
  import {
    KEYMAP_ACTIONS,
    findShortcutConflict,
    getEffectiveAccelerator,
    keyboardEventToAccelerator,
  } from '../keymap';
  import {
    defaultMarkdownOptions,
    type AppSettings,
    type AuthProvidersResponse,
    type ClipperStatus,
    type E2eeStatus,
    type ThemeId,
  } from '../types';

  type SettingsTab =
    | 'general'
    | 'application'
    | 'appearance'
    | 'sync'
    | 'encryption'
    | 'editor'
    | 'markdown'
    | 'note'
    | 'history'
    | 'clipper'
    | 'keymap'
    | 'data';

  interface Props {
    settings: AppSettings;
    e2eeStatus: E2eeStatus;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onClose: () => void;
    onSettingsUpdated: (next: AppSettings) => void;
    onE2eeUpdated: (next: E2eeStatus, triggerSync: boolean) => void;
    onLoginCompleted: () => void;
    onDataChanged: () => void;
    onCustomCssSaved: (kind: 'userchrome' | 'userstyle', css: string) => void;
    onImportFormat: (format: string) => void;
    onExportFormat: (format: string) => void;
  }

  let {
    settings,
    e2eeStatus,
    t,
    onClose,
    onSettingsUpdated,
    onE2eeUpdated,
    onLoginCompleted,
    onDataChanged,
    onCustomCssSaved,
    onImportFormat,
    onExportFormat,
  }: Props = $props();

  const THEMES: Array<{ id: ThemeId; labelKey: string; isDark: boolean }> = [
    { id: 'light', labelKey: 'settings.theme.light', isDark: false },
    { id: 'dark', labelKey: 'settings.theme.dark', isDark: true },
    { id: 'dracula', labelKey: 'settings.theme.dracula', isDark: true },
    { id: 'solarized-light', labelKey: 'settings.theme.solarizedLight', isDark: false },
    { id: 'solarized-dark', labelKey: 'settings.theme.solarizedDark', isDark: true },
    { id: 'nord', labelKey: 'settings.theme.nord', isDark: true },
    { id: 'aritim-dark', labelKey: 'settings.theme.aritimDark', isDark: true },
    { id: 'oled-dark', labelKey: 'settings.theme.oledDark', isDark: true },
  ];

  const SYNC_INTERVAL_PRESETS = [
    { secs: 0, labelKey: 'settings.syncInterval.disabled' },
    { secs: 300, labelKey: 'settings.syncInterval.5m' },
    { secs: 600, labelKey: 'settings.syncInterval.10m' },
    { secs: 1800, labelKey: 'settings.syncInterval.30m' },
    { secs: 3600, labelKey: 'settings.syncInterval.1h' },
    { secs: 43200, labelKey: 'settings.syncInterval.12h' },
    { secs: 86400, labelKey: 'settings.syncInterval.24h' },
  ];

  const NAV_ITEMS: Array<{ id: SettingsTab; icon: IconName; labelKey: string; sub?: boolean; keywords: string }> = [
    { id: 'general', icon: 'settings', labelKey: 'settings.tab.general', keywords: 'language date time external editor trash pdf page size orientation data dir 语言 日期 时间 外部编辑器 回收站' },
    { id: 'application', icon: 'external', labelKey: 'settings.tab.application', sub: true, keywords: 'tray icon minimized global hotkey shortcut 托盘 启动 最小化 全局快捷键' },
    { id: 'appearance', icon: 'palette', labelKey: 'settings.tab.appearance', sub: true, keywords: 'theme dark light dracula nord solarized oled font scrollbar userchrome userstyle css 主题 外观 字体 滚动条 自定义样式' },
    { id: 'sync', icon: 'sync', labelKey: 'settings.tab.sync', keywords: 'sync webdav server proxy tls certificates fail-safe concurrent attachments 同步 代理 证书 并发' },
    { id: 'encryption', icon: 'lock', labelKey: 'settings.tab.encryption', sub: true, keywords: 'e2ee encryption passphrase master key 加密 端到端 密钥' },
    { id: 'editor', icon: 'edit', labelKey: 'settings.tab.editor', keywords: 'editor font size monospace max width braces active line spellcheck wrap line numbers wysiwyg 编辑器 字号 等宽 宽度 括号 行号 拼写' },
    { id: 'markdown', icon: 'markdown', labelKey: 'settings.tab.markdown', keywords: 'markdown softbreaks typographer linkify katex math mermaid mark highlight insert sub sup footnote toc deflist emoji media player 公式 图表 高亮 下标 目录' },
    { id: 'note', icon: 'all-notes', labelKey: 'settings.tab.note', keywords: 'note todo focus image resize link icon 笔记 待办 焦点 图片压缩' },
    { id: 'history', icon: 'history', labelKey: 'settings.tab.history', keywords: 'revision history ttl prune 版本 历史 保留天数' },
    { id: 'clipper', icon: 'clipper', labelKey: 'settings.tab.clipper', keywords: 'web clipper port token chrome firefox 网页剪藏 端口' },
    { id: 'keymap', icon: 'keyboard', labelKey: 'settings.tab.keymap', keywords: 'keyboard shortcuts keymap hotkey 快捷键 按键' },
    { id: 'data', icon: 'database', labelKey: 'settings.tab.data', keywords: 'import export jex raw markdown frontmatter obsidian enex evernote html txt sqlite 导入 导出' },
  ];

  const MARKDOWN_TOGGLES: Array<{
    key: keyof AppSettings['markdown'];
    labelKey: string;
    wysiwygCompat: boolean;
  }> = [
    { key: 'softbreaks', labelKey: 'settings.md.softbreaks', wysiwygCompat: true },
    { key: 'typographer', labelKey: 'settings.md.typographer', wysiwygCompat: true },
    { key: 'linkify', labelKey: 'settings.md.linkify', wysiwygCompat: true },
    { key: 'katex', labelKey: 'settings.md.katex', wysiwygCompat: true },
    { key: 'mermaid', labelKey: 'settings.md.mermaid', wysiwygCompat: true },
    { key: 'media_player', labelKey: 'settings.md.mediaPlayer', wysiwygCompat: true },
    { key: 'mark', labelKey: 'settings.md.mark', wysiwygCompat: true },
    { key: 'insert', labelKey: 'settings.md.insert', wysiwygCompat: true },
    { key: 'sub', labelKey: 'settings.md.sub', wysiwygCompat: true },
    { key: 'sup', labelKey: 'settings.md.sup', wysiwygCompat: true },
    { key: 'footnote', labelKey: 'settings.md.footnote', wysiwygCompat: false },
    { key: 'toc', labelKey: 'settings.md.toc', wysiwygCompat: false },
    { key: 'deflist', labelKey: 'settings.md.deflist', wysiwygCompat: false },
    { key: 'emoji', labelKey: 'settings.md.emoji', wysiwygCompat: false },
  ];

  let dialogEl: HTMLDialogElement | undefined = $state();
  let activeTab = $state<SettingsTab>('general');
  let searchQuery = $state('');
  let keymapFilter = $state('');
  let recordingActionId = $state<string | null>(null);
  let recordingGlobalHotkey = $state(false);
  let keymapError = $state('');

  function cloneSettings(s: AppSettings): AppSettings {
    return JSON.parse(JSON.stringify($state.snapshot(s))) as AppSettings;
  }

  // Editable draft copy of AppSettings
  // svelte-ignore state_referenced_locally
  let draft = $state<AppSettings>(cloneSettings(settings));

  // Supporting live data
  let dataDir = $state('');
  let localFonts = $state<string[]>([]);
  let userchromeCss = $state('');
  let userstyleCss = $state('');
  let cssDirty = $state(false);
  let clipperStatus = $state<ClipperStatus | null>(null);
  let clipperCopyMsg = $state('');
  let syncCheckMsg = $state('');
  let syncCheckOk = $state<boolean | null>(null);

  // Authentik / OIDC state
  let authProviders = $state<AuthProvidersResponse | null>(null);
  let oidcPolling = $state(false);
  let oidcPollTimer: ReturnType<typeof setInterval> | undefined;
  let providerCheckTimer: ReturnType<typeof setTimeout> | undefined;

  // E2EE form fields
  let e2eePass = $state('');
  let e2eeConfirm = $state('');
  let showRotate = $state(false);
  let oldPass = $state('');
  let newPass = $state('');

  let busy = $state(false);
  let feedback = $state('');
  let isError = $state(false);

  function clearFeedback() {
    feedback = '';
    isError = false;
    syncCheckMsg = '';
    syncCheckOk = null;
    keymapError = '';
  }

  function selectTab(tab: SettingsTab) {
    if (activeTab !== tab) {
      activeTab = tab;
      clearFeedback();
    }
  }

  function isValidHttpUrl(raw: string): boolean {
    const trimmed = raw.trim();
    if (!(trimmed.startsWith('http://') || trimmed.startsWith('https://'))) return false;
    try {
      const parsed = new URL(trimmed);
      return Boolean(parsed.hostname);
    } catch {
      return false;
    }
  }

  $effect(() => {
    // Keep external token/auth changes in sync while preserving draft edits
    draft.auth_token = settings.auth_token;
    draft.clipper_token = settings.clipper_token;
    if (!draft.server_auth_mode) {
      draft.server_auth_mode = 'password';
    }
    if (draft.server_password === undefined || draft.server_password === null) {
      draft.server_password = '';
    }
    if (!draft.markdown) {
      draft.markdown = defaultMarkdownOptions();
    }
    if (!draft.custom_keymaps) {
      draft.custom_keymaps = {};
    }
  });

  let matchedTabs = $derived.by(() => {
    const q = searchQuery.trim().toLowerCase();
    if (!q) return new Set<SettingsTab>(NAV_ITEMS.map((n) => n.id));
    const set = new Set<SettingsTab>();
    for (const item of NAV_ITEMS) {
      const label = t(item.labelKey).toLowerCase();
      if (label.includes(q) || item.keywords.toLowerCase().includes(q)) {
        set.add(item.id);
      }
    }
    return set;
  });

  $effect(() => {
    if (searchQuery.trim() && matchedTabs.size > 0 && !matchedTabs.has(activeTab)) {
      const first = NAV_ITEMS.find((n) => matchedTabs.has(n.id));
      if (first) selectTab(first.id);
    }
  });

  function stopOidcPolling() {
    if (oidcPollTimer) {
      clearInterval(oidcPollTimer);
      oidcPollTimer = undefined;
    }
    oidcPolling = false;
  }

  async function probeAuthProviders(url: string) {
    const trimmed = url.trim();
    if (!trimmed.startsWith('http://') && !trimmed.startsWith('https://')) {
      authProviders = null;
      return;
    }
    try {
      authProviders = await api.getAuthProviders(trimmed);
    } catch {
      authProviders = null;
    }
  }

  onMount(() => {
    if (dialogEl && !dialogEl.open) {
      dialogEl.showModal();
    }
    void (async () => {
      try {
        const [dir, css, clip] = await Promise.all([
          api.getAppDataDir().catch(() => ''),
          api.getCustomCss().catch(() => ({ userchrome: '', userstyle: '' })),
          api.getClipperStatus().catch(() => null),
        ]);
        dataDir = dir;
        userchromeCss = css.userchrome;
        userstyleCss = css.userstyle;
        clipperStatus = clip;
      } catch {
        // ignore
      }
      if (draft.server_url) {
        await probeAuthProviders(draft.server_url);
      }
      // Best-effort local font enumeration (supported in Chromium / WebView2)
      try {
        const w = window as unknown as { queryLocalFonts?: () => Promise<Array<{ family: string }>> };
        if (typeof w.queryLocalFonts === 'function') {
          const fonts = await w.queryLocalFonts();
          localFonts = Array.from(new Set(fonts.map((f) => f.family))).sort();
        }
      } catch {
        // user declined or unsupported
      }
    })();
  });

  onDestroy(() => {
    stopOidcPolling();
    clearTimeout(providerCheckTimer);
  });

  async function persistSettings(closeAfter: boolean) {
    busy = true;
    feedback = '';
    isError = false;
    try {
      const snap = cloneSettings(draft);
      const payload: AppSettings = {
        ...snap,
        server_auth_mode: snap.server_auth_mode === 'oidc' ? 'oidc' : 'password',
        server_url: snap.server_url.trim(),
        email: snap.email.trim(),
        server_password: snap.server_password ?? '',
        webdav_url: snap.webdav_url.trim(),
        webdav_username: snap.webdav_username.trim(),
        sync_interval_secs: Math.max(0, Number(snap.sync_interval_secs) || 0),
        sync_max_concurrent_connections: Math.max(1, Math.min(20, Number(snap.sync_max_concurrent_connections) || 5)),
        net_proxy_timeout_secs: Math.max(5, Math.min(600, Number(snap.net_proxy_timeout_secs) || 60)),
        trash_ttl_days: Math.max(1, Math.min(3650, Number(snap.trash_ttl_days) || 90)),
        revision_ttl_days: Math.max(1, Math.min(3650, Number(snap.revision_ttl_days) || 90)),
        editor_font_size: Math.max(10, Math.min(28, Number(snap.editor_font_size) || 14)),
        editor_max_width: Math.max(0, Math.min(2400, Number(snap.editor_max_width) || 0)),
        image_max_dimension: Math.max(320, Math.min(4096, Number(snap.image_max_dimension) || 1920)),
        clipper_port: Math.max(1024, Math.min(65535, Number(snap.clipper_port) || 41184)),
        external_editor_path: snap.external_editor_path.trim(),
        external_editor_args: snap.external_editor_args.trim(),
        global_hotkey: snap.global_hotkey.trim(),
        markdown: { ...snap.markdown },
        custom_keymaps: { ...snap.custom_keymaps },
      };

      const updated = await api.setSettings(payload);
      draft = cloneSettings(updated);
      onSettingsUpdated(updated);

      if (cssDirty) {
        await api.saveCustomCss('userchrome', userchromeCss);
        await api.saveCustomCss('userstyle', userstyleCss);
        onCustomCssSaved('userchrome', userchromeCss);
        onCustomCssSaved('userstyle', userstyleCss);
        cssDirty = false;
      }

      try {
        clipperStatus = await api.getClipperStatus();
      } catch {
        // ignore
      }

      feedback = t('settings.saved');
      if (closeAfter) {
        dialogEl?.close();
      }
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleCheckSync() {
    if (draft.sync_target === 'jot_server' && !isValidHttpUrl(draft.server_url)) {
      syncCheckOk = false;
      syncCheckMsg = t('settings.invalidServerUrl');
      return;
    }
    if (draft.sync_target === 'webdav' && !isValidHttpUrl(draft.webdav_url)) {
      syncCheckOk = false;
      syncCheckMsg = t('settings.invalidServerUrl');
      return;
    }
    busy = true;
    syncCheckMsg = t('settings.checkingSync');
    syncCheckOk = null;
    try {
      const msg = await api.checkSyncConfig(cloneSettings(draft));
      syncCheckOk = true;
      syncCheckMsg = `${t('settings.checkSyncOk')} (${msg})`;
    } catch (err) {
      syncCheckOk = false;
      syncCheckMsg = `${t('settings.checkSyncFail')}: ${String(err)}`;
    } finally {
      busy = false;
    }
  }

  async function handleReuploadAll() {
    if (!window.confirm(t('settings.confirmReupload'))) return;
    busy = true;
    feedback = '';
    isError = false;
    try {
      await persistSettings(false);
      const rep = await api.requeueAllForUpload();
      feedback = t('settings.reuploadDone', { pushed: rep.pushed });
      onDataChanged();
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleClearAndRedownload() {
    if (!window.confirm(t('settings.confirmClearRedownload'))) return;
    busy = true;
    feedback = '';
    isError = false;
    try {
      await persistSettings(false);
      const rep = await api.clearLocalDataForResync();
      feedback = t('settings.redownloadDone', { pulled: rep.pulled });
      onDataChanged();
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleOidcLogin() {
    const url = draft.server_url.trim();
    if (!url) return;
    if (!isValidHttpUrl(url)) {
      isError = true;
      feedback = t('settings.invalidServerUrl');
      return;
    }
    busy = true;
    feedback = '';
    isError = false;
    try {
      const started = await api.oidcStartLogin(url);
      await api.openExternalUrl(started.auth_url);
      oidcPolling = true;
      feedback = t('oidc.waiting');
      oidcPollTimer = setInterval(async () => {
        try {
          const res = await api.oidcPollLogin(url, started.flow_id);
          if (res.status === 'completed') {
            stopOidcPolling();
            const fresh = await api.getSettings();
            draft = cloneSettings(fresh);
            onSettingsUpdated(fresh);
            feedback = t('settings.loginSuccess');
            onLoginCompleted();
          } else if (res.status === 'expired') {
            stopOidcPolling();
            isError = true;
            feedback = t('oidc.expired');
          } else if (res.status === 'error') {
            stopOidcPolling();
            isError = true;
            feedback = res.message;
          }
        } catch (err) {
          stopOidcPolling();
          isError = true;
          feedback = String(err);
        }
      }, 1500);
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleLogout() {
    busy = true;
    feedback = '';
    isError = false;
    try {
      await api.logout();
      const fresh = await api.getSettings();
      // Preserve unsaved draft edits (e.g. staying on the OIDC tab and keeping edited server_url)
      draft.auth_token = fresh.auth_token;
      onSettingsUpdated(fresh);
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleEnableE2ee() {
    if (e2eePass !== e2eeConfirm) {
      isError = true;
      feedback = t('e2ee.mismatch');
      return;
    }
    busy = true;
    feedback = '';
    isError = false;
    try {
      const st = await api.enableE2ee(e2eePass);
      e2eePass = '';
      e2eeConfirm = '';
      onE2eeUpdated(st, true);
      feedback = t('e2ee.enabledMsg');
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleUnlockE2ee() {
    busy = true;
    feedback = '';
    isError = false;
    try {
      const st = await api.unlockE2ee(e2eePass);
      e2eePass = '';
      onE2eeUpdated(st, true);
      feedback = t('e2ee.unlockedMsg');
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleLockE2ee() {
    busy = true;
    feedback = '';
    isError = false;
    try {
      const st = await api.lockE2ee();
      onE2eeUpdated(st, false);
      feedback = t('e2ee.lockedMsg');
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleRotatePassphrase() {
    busy = true;
    feedback = '';
    isError = false;
    try {
      const st = await api.changeE2eePassphrase(oldPass, newPass);
      oldPass = '';
      newPass = '';
      showRotate = false;
      onE2eeUpdated(st, true);
      feedback = t('e2ee.rotatedMsg');
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleDisableE2ee() {
    if (!window.confirm(t('e2ee.confirmDisable'))) return;
    busy = true;
    feedback = '';
    isError = false;
    try {
      const st = await api.disableE2ee();
      onE2eeUpdated(st, true);
      feedback = t('e2ee.disabledMsg');
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleCopyClipperToken() {
    if (!draft.clipper_token) return;
    try {
      await navigator.clipboard.writeText(draft.clipper_token);
      clipperCopyMsg = t('clipper.tokenCopied');
      setTimeout(() => (clipperCopyMsg = ''), 2000);
    } catch {
      clipperCopyMsg = t('share.copyFailed');
    }
  }

  async function handleRegenerateClipperToken() {
    busy = true;
    try {
      const fresh = await api.regenerateClipperToken();
      draft.clipper_token = fresh.clipper_token;
      onSettingsUpdated(fresh);
      feedback = t('settings.saved');
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handlePruneRevisionsNow() {
    busy = true;
    try {
      const count = await api.pruneRevisionsNow(Math.max(1, Number(draft.revision_ttl_days) || 90));
      feedback = t('settings.prunedRevisions', { count });
      isError = false;
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handlePruneTrashNow() {
    busy = true;
    try {
      const count = await api.pruneTrashNow(Math.max(1, Number(draft.trash_ttl_days) || 90));
      feedback = t('settings.prunedTrash', { count });
      isError = false;
      onDataChanged();
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  function handleRecordShortcutKeydown(e: KeyboardEvent, actionId: string) {
    e.preventDefault();
    e.stopPropagation();
    if (e.key === 'Escape') {
      recordingActionId = null;
      keymapError = '';
      return;
    }
    if (e.key === 'Backspace' || e.key === 'Delete') {
      draft.custom_keymaps = { ...draft.custom_keymaps, [actionId]: '' };
      recordingActionId = null;
      keymapError = '';
      return;
    }
    const accel = keyboardEventToAccelerator(e);
    if (!accel) return;
    const conflict = findShortcutConflict(actionId, accel, draft.custom_keymaps);
    if (conflict) {
      keymapError = t('settings.keymapConflict', {
        accel,
        other: t(conflict.labelKey),
      });
      return;
    }
    keymapError = '';
    draft.custom_keymaps = { ...draft.custom_keymaps, [actionId]: accel };
    recordingActionId = null;
  }

  function resetSingleShortcut(actionId: string) {
    const next = { ...draft.custom_keymaps };
    delete next[actionId];
    draft.custom_keymaps = next;
    keymapError = '';
  }

  function resetAllShortcuts() {
    draft.custom_keymaps = {};
    keymapError = '';
  }

  function exportKeymapJson() {
    const blob = new Blob([JSON.stringify(draft.custom_keymaps, null, 2)], {
      type: 'application/json',
    });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = 'jotlite-keymap.json';
    a.click();
    URL.revokeObjectURL(url);
  }

  function importKeymapJson(e: Event) {
    const input = e.currentTarget as HTMLInputElement;
    const file = input.files?.[0];
    if (!file) return;
    const reader = new FileReader();
    reader.onload = () => {
      try {
        const parsed = JSON.parse(String(reader.result ?? '{}'));
        if (parsed && typeof parsed === 'object') {
          draft.custom_keymaps = { ...draft.custom_keymaps, ...parsed };
          keymapError = '';
          feedback = t('settings.keymapImported');
          isError = false;
        }
      } catch (err) {
        isError = true;
        feedback = String(err);
      }
    };
    reader.readAsText(file);
    input.value = '';
  }

  let filteredKeymaps = $derived.by(() => {
    const q = keymapFilter.trim().toLowerCase();
    if (!q) return KEYMAP_ACTIONS;
    return KEYMAP_ACTIONS.filter((a) => {
      const lbl = t(a.labelKey).toLowerCase();
      const acc = getEffectiveAccelerator(a.id, draft.custom_keymaps).toLowerCase();
      return lbl.includes(q) || acc.includes(q) || a.id.toLowerCase().includes(q);
    });
  });

  const sampleDateMs = Date.now();
  let searchActive = $derived(searchQuery.trim().length > 0);
</script>

<dialog
  bind:this={dialogEl}
  class="options-dialog"
  aria-labelledby="options-dialog-title"
  onclose={() => {
    if (dialogEl) dialogEl.returnValue = '';
    onClose();
  }}
>
  <div class="options-layout">
    <!-- Joplin-style left category sidebar with search -->
    <nav class="options-nav" aria-label={t('settings.title')}>
      <div class="options-nav-header">
        <button type="button" class="back-btn" onclick={() => dialogEl?.close()}>
          <Icon name="back" size={14} />
          <span id="options-dialog-title">{t('settings.title')}</span>
        </button>
      </div>

      <div class="nav-search-wrap">
        <Icon name="search" size={13} />
        <input
          type="search"
          bind:value={searchQuery}
          placeholder={t('settings.searchPlaceholder')}
          aria-label={t('settings.searchPlaceholder')}
        />
      </div>

      <div class="nav-list" role="tablist" aria-orientation="vertical">
        {#each NAV_ITEMS as nav (nav.id)}
          <button
            type="button"
            role="tab"
            aria-selected={activeTab === nav.id}
            disabled={searchActive && !matchedTabs.has(nav.id)}
            class={['nav-item', { active: activeTab === nav.id, sub: nav.sub, muted: searchActive && !matchedTabs.has(nav.id) }]}
            onclick={() => selectTab(nav.id)}
          >
            <Icon name={nav.icon} size={14} />
            <span>{t(nav.labelKey)}</span>
          </button>
        {/each}
      </div>
    </nav>

    <!-- Right form panel -->
    <div class="options-content">
      <div class="options-scroll">
        {#if activeTab === 'general'}
          <section class="group">
            <h2>{t('settings.tab.general')}</h2>
            {#if dataDir}
              <div class="profile-banner">
                <div class="profile-text">
                  <span>{t('settings.dataDirLabel')}</span>
                  <code>{dataDir}</code>
                </div>
                <button type="button" class="btn-outline" onclick={() => void api.openAppDataDir()}>
                  <Icon name="folder" size={13} />
                  <span>{t('settings.openDataDir')}</span>
                </button>
              </div>
            {/if}

            <label class="field">
              <span>{t('settings.locale')}</span>
              <select bind:value={draft.locale}>
                <option value="zh-CN">简体中文</option>
                <option value="en-US">English</option>
              </select>
            </label>

            <div class="two-col">
              <label class="field">
                <span>{t('settings.dateFormat')}</span>
                <select bind:value={draft.date_format}>
                  {#each DATE_FORMATS as fmt (fmt)}
                    <option value={fmt}>{formatDate(sampleDateMs, fmt)} ({fmt})</option>
                  {/each}
                </select>
              </label>
              <label class="field">
                <span>{t('settings.timeFormat')}</span>
                <select bind:value={draft.time_format}>
                  {#each TIME_FORMATS as fmt (fmt)}
                    <option value={fmt}>{formatTime(sampleDateMs, fmt)} ({fmt})</option>
                  {/each}
                </select>
              </label>
            </div>

            <label class="field">
              <span>{t('settings.externalEditorPath')}</span>
              <div class="inline-row">
                <input
                  type="text"
                  bind:value={draft.external_editor_path}
                  placeholder={t('settings.externalEditorPlaceholder')}
                />
                <button
                  type="button"
                  class="btn-outline"
                  onclick={async () => {
                    const selected = await open({ multiple: false });
                    if (typeof selected === 'string') {
                      draft.external_editor_path = selected;
                    }
                  }}
                >
                  {t('settings.browse')}
                </button>
              </div>
              <small class="field-hint">{t('settings.externalEditorHint')}</small>
            </label>

            <label class="field">
              <span>{t('settings.externalEditorArgs')}</span>
              <input
                type="text"
                bind:value={draft.external_editor_args}
                placeholder={t('settings.externalEditorArgsPlaceholder')}
              />
            </label>

            <div class="divider"></div>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.trash_auto_delete} />
              <span>{t('settings.trashAutoDelete')}</span>
            </label>

            {#if draft.trash_auto_delete}
              <label class="field">
                <span>{t('settings.trashTtlDays')}</span>
                <div class="inline-row">
                  <input type="number" min="1" max="3650" bind:value={draft.trash_ttl_days} />
                  <button type="button" class="btn-outline" disabled={busy} onclick={handlePruneTrashNow}>
                    {t('settings.pruneNow')}
                  </button>
                </div>
              </label>
            {/if}

            <details class="adv-details" open={searchActive}>
              <summary>{t('settings.advancedSettings')}</summary>
              <div class="adv-body">
                <div class="two-col">
                  <label class="field">
                    <span>{t('settings.pdfPageSize')}</span>
                    <select bind:value={draft.export_pdf_page_size}>
                      <option value="A4">A4</option>
                      <option value="Letter">Letter</option>
                      <option value="Legal">Legal</option>
                      <option value="Tabloid">Tabloid</option>
                      <option value="A3">A3</option>
                      <option value="A5">A5</option>
                    </select>
                  </label>
                  <label class="field">
                    <span>{t('settings.pdfOrientation')}</span>
                    <select bind:value={draft.export_pdf_page_orientation}>
                      <option value="portrait">{t('settings.pdfPortrait')}</option>
                      <option value="landscape">{t('settings.pdfLandscape')}</option>
                    </select>
                  </label>
                </div>
              </div>
            </details>
          </section>

        {:else if activeTab === 'application'}
          <section class="group">
            <h2>{t('settings.tab.application')}</h2>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.show_tray_icon} />
              <span>{t('settings.showTrayIcon')}</span>
            </label>
            <small class="field-hint">{t('settings.showTrayIconHint')}</small>

            <label class="checkbox-field">
              <input
                type="checkbox"
                bind:checked={draft.start_minimized}
                disabled={!draft.show_tray_icon}
              />
              <span>{t('settings.startMinimized')}</span>
            </label>

            <label class="field">
              <span>{t('settings.globalHotkey')}</span>
              <div class="inline-row">
                <input
                  type="text"
                  readonly={recordingGlobalHotkey}
                  bind:value={draft.global_hotkey}
                  placeholder={recordingGlobalHotkey ? t('settings.pressShortcut') : 'Ctrl+Alt+J'}
                  onkeydown={(e) => {
                    if (!recordingGlobalHotkey) return;
                    e.preventDefault();
                    if (e.key === 'Escape') {
                      recordingGlobalHotkey = false;
                      return;
                    }
                    const acc = keyboardEventToAccelerator(e);
                    if (acc) {
                      draft.global_hotkey = acc;
                      recordingGlobalHotkey = false;
                    }
                  }}
                />
                <button
                  type="button"
                  class="btn-outline"
                  onclick={() => (recordingGlobalHotkey = !recordingGlobalHotkey)}
                >
                  {recordingGlobalHotkey ? t('settings.cancelRecord') : t('settings.recordShortcut')}
                </button>
                {#if draft.global_hotkey}
                  <button
                    type="button"
                    class="btn-outline"
                    onclick={() => (draft.global_hotkey = '')}
                  >
                    {t('settings.clear')}
                  </button>
                {/if}
              </div>
              <small class="field-hint">{t('settings.globalHotkeyHint')}</small>
            </label>
          </section>

        {:else if activeTab === 'appearance'}
          <section class="group">
            <h2>{t('settings.tab.appearance')}</h2>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.theme_auto_detect} />
              <span>{t('settings.themeAutoDetect')}</span>
            </label>

            {#if draft.theme_auto_detect}
              <div class="two-col">
                <label class="field">
                  <span>{t('settings.preferredLightTheme')}</span>
                  <select bind:value={draft.preferred_light_theme}>
                    {#each THEMES.filter((x) => !x.isDark) as th (th.id)}
                      <option value={th.id}>{t(th.labelKey)}</option>
                    {/each}
                  </select>
                </label>
                <label class="field">
                  <span>{t('settings.preferredDarkTheme')}</span>
                  <select bind:value={draft.preferred_dark_theme}>
                    {#each THEMES.filter((x) => x.isDark) as th (th.id)}
                      <option value={th.id}>{t(th.labelKey)}</option>
                    {/each}
                  </select>
                </label>
              </div>
            {:else}
              <label class="field">
                <span>{t('settings.theme')}</span>
                <select bind:value={draft.theme}>
                  {#each THEMES as th (th.id)}
                    <option value={th.id}>{t(th.labelKey)}</option>
                  {/each}
                </select>
              </label>
            {/if}

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.show_sort_order_buttons} />
              <span>{t('settings.showSortButtons')}</span>
            </label>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.show_checkbox_completion_chart} />
              <span>{t('settings.showCheckboxChart')}</span>
            </label>

            <label class="field">
              <span>{t('settings.viewerFontFamily')}</span>
              <input
                type="text"
                list="jotlite-local-fonts"
                bind:value={draft.viewer_font_family}
                placeholder={t('settings.fontDefaultPlaceholder')}
              />
              <datalist id="jotlite-local-fonts">
                {#each localFonts as font (font)}
                  <option value={font}></option>
                {/each}
              </datalist>
            </label>

            <label class="field">
              <span>{t('settings.scrollbarSize')}</span>
              <select bind:value={draft.scrollbar_size}>
                <option value="compact">{t('settings.scrollbar.compact')}</option>
                <option value="default">{t('settings.scrollbar.default')}</option>
                <option value="wide">{t('settings.scrollbar.wide')}</option>
              </select>
            </label>

            <details class="adv-details" open={searchActive}>
              <summary>{t('settings.advancedSettings')}</summary>
              <div class="adv-body">
                <div class="field">
                  <div class="field-top">
                    <span>{t('settings.customUserstyle')}</span>
                    <button
                      type="button"
                      class="btn-link"
                      onclick={() => void api.openCustomCssExternal('userstyle')}
                    >
                      {t('settings.editInExternal')}
                    </button>
                  </div>
                  <textarea
                    rows="5"
                    class="css-editor"
                    bind:value={userstyleCss}
                    oninput={() => (cssDirty = true)}
                    placeholder="/* userstyle.css */"
                  ></textarea>
                </div>

                <div class="field">
                  <div class="field-top">
                    <span>{t('settings.customUserchrome')}</span>
                    <button
                      type="button"
                      class="btn-link"
                      onclick={() => void api.openCustomCssExternal('userchrome')}
                    >
                      {t('settings.editInExternal')}
                    </button>
                  </div>
                  <textarea
                    rows="5"
                    class="css-editor"
                    bind:value={userchromeCss}
                    oninput={() => (cssDirty = true)}
                    placeholder="/* userchrome.css */"
                  ></textarea>
                </div>
              </div>
            </details>
          </section>

        {:else if activeTab === 'sync'}
          <section class="group">
            <h2>{t('settings.syncSection')}</h2>

            <label class="field">
              <span>{t('settings.syncTarget')}</span>
              <select bind:value={draft.sync_target} onchange={clearFeedback}>
                <option value="none">{t('settings.syncTarget.none')}</option>
                <option value="jot_server">{t('settings.syncTarget.jotServer')}</option>
                <option value="webdav">{t('settings.syncTarget.webdav')}</option>
              </select>
            </label>

            {#if draft.sync_target === 'jot_server'}
              <label class="field">
                <span>{t('settings.serverUrl')}</span>
                <input
                  type="url"
                  bind:value={draft.server_url}
                  placeholder={t('settings.serverUrlPlaceholder')}
                  oninput={() => {
                    clearFeedback();
                    clearTimeout(providerCheckTimer);
                    providerCheckTimer = setTimeout(() => {
                      void probeAuthProviders(draft.server_url);
                    }, 450);
                  }}
                />
              </label>

              <div class="field">
                <span>{t('settings.authMode')}</span>
                <div class="auth-mode-tabs" role="tablist" aria-label={t('settings.authMode')}>
                  <button
                    type="button"
                    role="tab"
                    aria-selected={draft.server_auth_mode !== 'oidc'}
                    class={['auth-tab', { active: draft.server_auth_mode !== 'oidc' }]}
                    onclick={() => {
                      draft.server_auth_mode = 'password';
                      clearFeedback();
                    }}
                  >
                    {t('settings.authMode.password')}
                  </button>
                  <button
                    type="button"
                    role="tab"
                    aria-selected={draft.server_auth_mode === 'oidc'}
                    class={['auth-tab', { active: draft.server_auth_mode === 'oidc' }]}
                    onclick={() => {
                      draft.server_auth_mode = 'oidc';
                      clearFeedback();
                      if (draft.server_url.trim()) {
                        void probeAuthProviders(draft.server_url);
                      }
                    }}
                  >
                    {t('settings.authMode.oidc')}
                  </button>
                </div>
              </div>

              {#if draft.server_auth_mode === 'oidc'}
                <div class="oidc-card">
                  <small class="field-hint">{t('settings.oidcSyncHint')}</small>
                  {#if draft.auth_token}
                    <div class="logged-in-bar">
                      <span>{t('settings.loggedInAs', { email: draft.email || 'OIDC' })}</span>
                      <button type="button" class="btn-outline danger" disabled={busy} onclick={handleLogout}>
                        {t('settings.logout')}
                      </button>
                    </div>
                  {:else}
                    <div class="btn-row">
                      {#if oidcPolling}
                        <button type="button" class="btn-outline" onclick={stopOidcPolling}>
                          {t('oidc.cancel')}
                        </button>
                      {:else}
                        <button
                          type="button"
                          class="btn-primary"
                          disabled={busy || !draft.server_url.trim()}
                          onclick={() => void handleOidcLogin()}
                        >
                          <Icon name="key" size={13} />
                          <span>{t('oidc.loginBtn', { name: authProviders?.oidc.display_name ?? 'OIDC / SSO' })}</span>
                        </button>
                      {/if}
                    </div>
                    {#if authProviders && !authProviders.oidc.enabled}
                      <small class="field-hint warn-text">{t('settings.oidcNotEnabledHint')}</small>
                    {/if}
                  {/if}
                </div>
              {:else}
                <label class="field">
                  <span>{t('settings.email')}</span>
                  <input
                    type="email"
                    bind:value={draft.email}
                    autocomplete="username"
                    placeholder={t('settings.emailPlaceholder')}
                    oninput={clearFeedback}
                  />
                </label>
                <label class="field">
                  <span>{t('settings.password')}</span>
                  <input
                    type="password"
                    bind:value={draft.server_password}
                    autocomplete="current-password"
                    placeholder={t('settings.passwordPlaceholder')}
                    oninput={clearFeedback}
                  />
                  <small class="field-hint">{t('settings.passwordSyncHint')}</small>
                </label>
              {/if}
            {:else if draft.sync_target === 'webdav'}
              <label class="field">
                <span>{t('settings.webdavUrl')}</span>
                <input
                  type="url"
                  bind:value={draft.webdav_url}
                  placeholder="https://dav.jianguoyun.com/dav/jotlite"
                  oninput={clearFeedback}
                />
                <small class="field-hint">{t('settings.webdavHint')}</small>
              </label>
              <label class="field">
                <span>{t('settings.webdavUsername')}</span>
                <input type="text" bind:value={draft.webdav_username} autocomplete="username" />
              </label>
              <label class="field">
                <span>{t('settings.webdavPassword')}</span>
                <input type="password" bind:value={draft.webdav_password} autocomplete="current-password" />
              </label>
            {/if}

            {#if draft.sync_target !== 'none'}
              <div class="check-sync-row">
                <button type="button" class="btn-outline" disabled={busy} onclick={handleCheckSync}>
                  <Icon name="sync" size={13} />
                  <span>{t('settings.checkSyncConfig')}</span>
                </button>
                {#if syncCheckMsg}
                  <span class={['check-msg', { ok: syncCheckOk === true, err: syncCheckOk === false }]}>
                    {syncCheckMsg}
                  </span>
                {/if}
              </div>
            {/if}

            <label class="field">
              <span>{t('settings.syncInterval')}</span>
              <select bind:value={draft.sync_interval_secs}>
                {#each SYNC_INTERVAL_PRESETS as p (p.secs)}
                  <option value={p.secs}>{t(p.labelKey)}</option>
                {/each}
              </select>
            </label>

            <details class="adv-details" open={searchActive}>
              <summary>{t('settings.advancedSettings')}</summary>
              <div class="adv-body">
                <label class="field">
                  <span>{t('settings.resourceDownloadMode')}</span>
                  <select bind:value={draft.sync_resource_download_mode}>
                    <option value="always">{t('settings.downloadMode.always')}</option>
                    <option value="auto">{t('settings.downloadMode.auto')}</option>
                    <option value="manual">{t('settings.downloadMode.manual')}</option>
                  </select>
                </label>

                <label class="field">
                  <span>{t('settings.maxConcurrentConnections')}</span>
                  <input type="number" min="1" max="20" bind:value={draft.sync_max_concurrent_connections} />
                </label>

                <label class="checkbox-field">
                  <input type="checkbox" bind:checked={draft.sync_wipe_out_fail_safe} />
                  <span>{t('settings.wipeOutFailSafe')}</span>
                </label>

                <label class="checkbox-field">
                  <input type="checkbox" bind:checked={draft.net_ignore_tls_errors} />
                  <span>{t('settings.ignoreTlsErrors')}</span>
                </label>

                <label class="checkbox-field">
                  <input type="checkbox" bind:checked={draft.net_proxy_enabled} />
                  <span>{t('settings.proxyEnabled')}</span>
                </label>

                {#if draft.net_proxy_enabled}
                  <div class="two-col">
                    <label class="field">
                      <span>{t('settings.proxyUrl')}</span>
                      <input type="text" bind:value={draft.net_proxy_url} placeholder="http://127.0.0.1:7890" />
                    </label>
                    <label class="field">
                      <span>{t('settings.proxyTimeout')}</span>
                      <input type="number" min="5" max="600" bind:value={draft.net_proxy_timeout_secs} />
                    </label>
                  </div>
                {/if}

                <div class="danger-zone">
                  <button type="button" class="btn-outline" disabled={busy} onclick={handleReuploadAll}>
                    {t('settings.reuploadLocalData')}
                  </button>
                  <button type="button" class="btn-outline danger" disabled={busy} onclick={handleClearAndRedownload}>
                    {t('settings.clearAndRedownload')}
                  </button>
                </div>
              </div>
            </details>
          </section>

        {:else if activeTab === 'encryption'}
          <section class="group">
            <h2>{t('e2ee.section')}</h2>

            <div class="status-pill">
              <Icon name="lock" size={14} />
              <span>
                {#if !e2eeStatus.enabled}
                  {t('e2ee.statusDisabled')}
                {:else if e2eeStatus.unlocked}
                  {t('e2ee.statusUnlocked', { checksum: e2eeStatus.active_key_checksum ?? '-' })}
                {:else}
                  {t('e2ee.statusLocked')}
                {/if}
              </span>
            </div>

            {#if !e2eeStatus.enabled}
              <label class="field">
                <span>{t('e2ee.passphrase')}</span>
                <input type="password" bind:value={e2eePass} />
              </label>
              <label class="field">
                <span>{t('e2ee.confirmPassphrase')}</span>
                <input type="password" bind:value={e2eeConfirm} />
              </label>
              <div class="row-right">
                <button
                  type="button"
                  class="btn-primary"
                  disabled={busy || e2eePass.length < 4 || !e2eeConfirm}
                  onclick={handleEnableE2ee}
                >
                  {t('e2ee.enable')}
                </button>
              </div>
            {:else if !e2eeStatus.unlocked}
              <label class="field">
                <span>{t('e2ee.passphrase')}</span>
                <input type="password" bind:value={e2eePass} />
              </label>
              <div class="row-right">
                <button
                  type="button"
                  class="btn-primary"
                  disabled={busy || !e2eePass}
                  onclick={handleUnlockE2ee}
                >
                  {t('e2ee.unlock')}
                </button>
              </div>
            {:else}
              <div class="btn-row">
                <button type="button" class="btn-outline" disabled={busy} onclick={handleLockE2ee}>
                  <Icon name="lock" size={13} />
                  <span>{t('e2ee.lock')}</span>
                </button>
                <button
                  type="button"
                  class="btn-outline"
                  disabled={busy}
                  onclick={() => (showRotate = !showRotate)}
                >
                  <Icon name="key" size={13} />
                  <span>{t('e2ee.rotateToggle')}</span>
                </button>
                <button type="button" class="btn-outline danger" disabled={busy} onclick={handleDisableE2ee}>
                  {t('e2ee.disable')}
                </button>
              </div>

              {#if showRotate}
                <div class="rotate-box">
                  <label class="field">
                    <span>{t('e2ee.oldPassphrase')}</span>
                    <input type="password" bind:value={oldPass} />
                  </label>
                  <label class="field">
                    <span>{t('e2ee.newPassphrase')}</span>
                    <input type="password" bind:value={newPass} />
                  </label>
                  <div class="row-right">
                    <button
                      type="button"
                      class="btn-primary"
                      disabled={busy || !oldPass || newPass.length < 4}
                      onclick={handleRotatePassphrase}
                    >
                      {t('e2ee.rotateSubmit')}
                    </button>
                  </div>
                </div>
              {/if}
            {/if}

            <div class="divider"></div>
            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.encryption_allow_unencrypted_uploads} />
              <span>{t('settings.allowUnencryptedUploads')}</span>
            </label>
          </section>

        {:else if activeTab === 'editor'}
          <section class="group">
            <h2>{t('settings.tab.editor')}</h2>

            <div class="two-col">
              <label class="field">
                <span>{t('settings.editorFontSize')}</span>
                <input type="number" min="10" max="28" bind:value={draft.editor_font_size} />
              </label>
              <label class="field">
                <span>{t('settings.editorMaxWidth')}</span>
                <input type="number" min="0" max="2400" step="20" bind:value={draft.editor_max_width} />
                <small class="field-hint">{t('settings.editorMaxWidthHint')}</small>
              </label>
            </div>

            <label class="field">
              <span>{t('settings.editorMonospaceFont')}</span>
              <input
                type="text"
                list="jotlite-local-fonts"
                bind:value={draft.editor_monospace_font}
                placeholder={t('settings.fontDefaultPlaceholder')}
              />
            </label>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.editor_auto_matching_braces} />
              <span>{t('settings.editorAutoBraces')}</span>
            </label>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.editor_highlight_active_line} />
              <span>{t('settings.editorHighlightLine')}</span>
            </label>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.editor_word_wrap} />
              <span>{t('settings.editorWordWrap')}</span>
            </label>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.editor_line_numbers} />
              <span>{t('settings.editorLineNumbers')}</span>
            </label>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.editor_spellcheck} />
              <span>{t('settings.editorSpellcheck')}</span>
            </label>

            <div class="divider"></div>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.editor_enable_text_patterns} />
              <span>{t('settings.editorTextPatterns')}</span>
            </label>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.editor_paste_preserve_colors} />
              <span>{t('settings.editorPasteColors')}</span>
            </label>
          </section>

        {:else if activeTab === 'markdown'}
          <section class="group">
            <h2>{t('settings.tab.markdown')}</h2>
            <p class="section-desc">{t('settings.md.description')}</p>

            <div class="md-toggle-list">
              {#each MARKDOWN_TOGGLES as item (item.key)}
                <label class="checkbox-field md-item">
                  <input type="checkbox" bind:checked={draft.markdown[item.key]} />
                  <span class="md-label">{t(item.labelKey)}</span>
                  <span class={['compat-badge', { warn: !item.wysiwygCompat }]}>
                    {item.wysiwygCompat ? t('settings.md.wysiwygYes') : t('settings.md.wysiwygNo')}
                  </span>
                </label>
              {/each}
            </div>
          </section>

        {:else if activeTab === 'note'}
          <section class="group">
            <h2>{t('settings.tab.note')}</h2>

            <div class="two-col">
              <label class="field">
                <span>{t('settings.newNoteFocus')}</span>
                <select bind:value={draft.new_note_focus}>
                  <option value="title">{t('settings.focus.title')}</option>
                  <option value="body">{t('settings.focus.body')}</option>
                </select>
              </label>

              <label class="field">
                <span>{t('settings.newTodoFocus')}</span>
                <select bind:value={draft.new_todo_focus}>
                  <option value="title">{t('settings.focus.title')}</option>
                  <option value="body">{t('settings.focus.body')}</option>
                </select>
              </label>
            </div>

            <div class="two-col">
              <label class="field">
                <span>{t('settings.imageResizing')}</span>
                <select bind:value={draft.image_resizing}>
                  <option value="never">{t('settings.imageResizing.never')}</option>
                  <option value="always">{t('settings.imageResizing.always')}</option>
                  <option value="ask">{t('settings.imageResizing.ask')}</option>
                </select>
              </label>

              {#if draft.image_resizing !== 'never'}
                <label class="field">
                  <span>{t('settings.imageMaxDimension')}</span>
                  <input type="number" min="320" max="4096" step="160" bind:value={draft.image_max_dimension} />
                </label>
              {/if}
            </div>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.notes_show_note_link_icon} />
              <span>{t('settings.showNoteLinkIcon')}</span>
            </label>
          </section>

        {:else if activeTab === 'history'}
          <section class="group">
            <h2>{t('settings.tab.history')}</h2>

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.revision_enabled} />
              <span>{t('settings.revisionEnabled')}</span>
            </label>

            <label class="field">
              <span>{t('settings.revisionTtlDays')}</span>
              <div class="inline-row">
                <input
                  type="number"
                  min="1"
                  max="3650"
                  disabled={!draft.revision_enabled}
                  bind:value={draft.revision_ttl_days}
                />
                <button type="button" class="btn-outline" disabled={busy} onclick={handlePruneRevisionsNow}>
                  {t('settings.pruneNow')}
                </button>
              </div>
              <small class="field-hint">{t('settings.revisionHint')}</small>
            </label>
          </section>

        {:else if activeTab === 'clipper'}
          <section class="group">
            <h2>{t('clipper.section')}</h2>

            {#if clipperStatus}
              <div class="status-pill">
                <span class={['status-dot', { on: clipperStatus.running }]}></span>
                <span>
                  {#if clipperStatus.running}
                    {t('clipper.statusRunning', { port: clipperStatus.port })}
                  {:else if clipperStatus.error}
                    {clipperStatus.error}
                  {:else}
                    {t('clipper.statusStopped')}
                  {/if}
                </span>
              </div>
            {/if}

            <label class="checkbox-field">
              <input type="checkbox" bind:checked={draft.clipper_enabled} />
              <span>{t('clipper.enable')}</span>
            </label>

            <label class="field">
              <span>{t('clipper.port')}</span>
              <input type="number" min="1024" max="65535" bind:value={draft.clipper_port} />
            </label>

            <div class="field">
              <span>{t('clipper.token')}</span>
              <div class="token-row">
                <input type="text" readonly value={draft.clipper_token} class="mono-input" />
                <button type="button" class="btn-outline" onclick={() => void handleCopyClipperToken()}>
                  {t('clipper.copyToken')}
                </button>
                <button
                  type="button"
                  class="btn-outline"
                  disabled={busy}
                  onclick={() => void handleRegenerateClipperToken()}
                >
                  {t('clipper.regenerate')}
                </button>
              </div>
              <span class="copy-hint" role="status">{clipperCopyMsg}</span>
            </div>
          </section>

        {:else if activeTab === 'keymap'}
          <section class="group keymap-group">
            <h2>{t('settings.tab.keymap')}</h2>

            <div class="keymap-toolbar">
              <input
                type="search"
                bind:value={keymapFilter}
                placeholder={t('settings.keymapSearch')}
                class="keymap-search"
              />
              <button type="button" class="btn-outline" onclick={exportKeymapJson}>
                {t('settings.keymapExport')}
              </button>
              <label class="btn-outline file-btn">
                <span>{t('settings.keymapImport')}</span>
                <input type="file" accept=".json" onchange={importKeymapJson} hidden />
              </label>
              <button type="button" class="btn-outline danger" onclick={resetAllShortcuts}>
                {t('settings.keymapResetAll')}
              </button>
            </div>

            {#if keymapError}
              <div class="feedback error" role="alert">{keymapError}</div>
            {/if}

            <div class="keymap-table-wrap">
              <table class="keymap-table">
                <thead>
                  <tr>
                    <th>{t('settings.keymapCommand')}</th>
                    <th>{t('settings.keymapShortcut')}</th>
                    <th class="km-act">{t('attachments.colActions')}</th>
                  </tr>
                </thead>
                <tbody>
                  {#each filteredKeymaps as action (action.id)}
                    <tr>
                      <td>{t(action.labelKey)}</td>
                      <td>
                        {#if recordingActionId === action.id}
                          <!-- svelte-ignore a11y_autofocus -->
                          <input
                            type="text"
                            readonly
                            autofocus
                            class="record-input"
                            value={t('settings.pressShortcut')}
                            onkeydown={(e) => handleRecordShortcutKeydown(e, action.id)}
                            onblur={() => (recordingActionId = null)}
                          />
                        {:else}
                          <button
                            type="button"
                            class={['kbd-btn', { custom: Object.prototype.hasOwnProperty.call(draft.custom_keymaps, action.id) }]}
                            onclick={() => {
                              keymapError = '';
                              recordingActionId = action.id;
                            }}
                          >
                            {getEffectiveAccelerator(action.id, draft.custom_keymaps) || t('settings.keymapUnset')}
                          </button>
                        {/if}
                      </td>
                      <td class="km-act">
                        {#if Object.prototype.hasOwnProperty.call(draft.custom_keymaps, action.id)}
                          <button
                            type="button"
                            class="btn-link"
                            onclick={() => resetSingleShortcut(action.id)}
                          >
                            {t('settings.keymapReset')}
                          </button>
                        {/if}
                      </td>
                    </tr>
                  {/each}
                </tbody>
              </table>
            </div>
          </section>

        {:else if activeTab === 'data'}
          <section class="group">
            <h2>{t('settings.importSection')}</h2>
            <div class="data-grid">
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onImportFormat('jex'); }}>
                <Icon name="import" size={14} /><span>{t('import.jex')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onImportFormat('raw'); }}>
                <Icon name="folder" size={14} /><span>{t('import.raw')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onImportFormat('md_file'); }}>
                <Icon name="markdown" size={14} /><span>{t('import.mdFile')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onImportFormat('md_dir'); }}>
                <Icon name="folder" size={14} /><span>{t('import.mdDir')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onImportFormat('md_fm_dir'); }}>
                <Icon name="markdown" size={14} /><span>{t('import.mdFmDir')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onImportFormat('obsidian'); }}>
                <Icon name="book" size={14} /><span>{t('import.obsidian')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onImportFormat('enex_md'); }}>
                <Icon name="import" size={14} /><span>{t('import.enexMd')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onImportFormat('enex_html'); }}>
                <Icon name="import" size={14} /><span>{t('import.enexHtml')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onImportFormat('html_file'); }}>
                <Icon name="import" size={14} /><span>{t('import.htmlFile')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onImportFormat('txt_file'); }}>
                <Icon name="import" size={14} /><span>{t('import.txtFile')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onImportFormat('joplin_db'); }}>
                <Icon name="database" size={14} /><span>{t('settings.importJoplinDb')}</span>
              </button>
            </div>

            <div class="divider"></div>
            <h2>{t('settings.exportSection')}</h2>
            <div class="data-grid">
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onExportFormat('jex'); }}>
                <Icon name="export" size={14} /><span>{t('export.jex')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onExportFormat('raw'); }}>
                <Icon name="folder" size={14} /><span>{t('export.raw')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onExportFormat('md'); }}>
                <Icon name="markdown" size={14} /><span>{t('export.md')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onExportFormat('md_fm'); }}>
                <Icon name="markdown" size={14} /><span>{t('export.mdFm')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" onclick={() => { dialogEl?.close(); onExportFormat('html_dir'); }}>
                <Icon name="export" size={14} /><span>{t('export.htmlDir')}</span>
              </button>
            </div>
          </section>
        {/if}

        {#if feedback}
          <div class={['feedback', { error: isError }]} role="status">
            <span class="feedback-text">{feedback}</span>
            <button
              type="button"
              class="feedback-close"
              aria-label={t('settings.cancel')}
              onclick={() => {
                feedback = '';
                isError = false;
              }}
            >
              <Icon name="close" size={12} />
            </button>
          </div>
        {/if}
      </div>

      <div class="options-footer">
        <button type="button" class="btn-outline" onclick={() => dialogEl?.close()}>
          {t('settings.cancel')}
        </button>
        <button type="button" class="btn-outline" disabled={busy} onclick={() => void persistSettings(false)}>
          {t('settings.apply')}
        </button>
        <button type="button" class="btn-primary" disabled={busy} onclick={() => void persistSettings(true)}>
          {t('settings.ok')}
        </button>
      </div>
    </div>
  </div>
</dialog>

<style>
  dialog.options-dialog {
    margin: auto;
    padding: 0;
    border: 1px solid var(--j-divider);
    border-radius: 6px;
    background: var(--j-bg-1);
    color: var(--j-color-1);
    width: min(920px, 94vw);
    height: min(670px, 88vh);
    max-width: 94vw;
    max-height: 88vh;
    box-shadow: var(--shadow-modal);
    overflow: hidden;
    overscroll-behavior: contain;
  }

  dialog.options-dialog::backdrop {
    background: rgba(0, 0, 0, 0.48);
  }

  .options-layout {
    display: flex;
    width: 100%;
    height: 100%;
  }

  .options-nav {
    width: 224px;
    flex-shrink: 0;
    background: var(--j-bg-3);
    border-right: 1px solid var(--j-divider);
    display: flex;
    flex-direction: column;
  }

  .options-nav-header {
    padding: 10px 10px 6px;
    border-bottom: 1px solid var(--j-divider);
  }

  .back-btn {
    display: inline-flex;
    align-items: center;
    gap: 8px;
    font-size: 14px;
    font-weight: 600;
    color: var(--j-color-1);
    padding: 4px 6px;
    border-radius: 4px;
    width: 100%;
  }

  .back-btn:hover {
    background: var(--j-hover-3-dim);
  }

  .nav-search-wrap {
    margin: 8px 10px 6px;
    display: flex;
    align-items: center;
    gap: 6px;
    background: var(--j-bg-1);
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    padding: 0 8px;
    height: 28px;
    color: var(--j-color-faded);
  }

  .nav-search-wrap input {
    border: none;
    background: transparent;
    width: 100%;
    height: 100%;
    padding: 0;
    font-size: 12px;
  }

  .nav-list {
    flex: 1;
    overflow-y: auto;
    padding: 4px 8px 12px;
    display: flex;
    flex-direction: column;
    gap: 2px;
  }

  .nav-item {
    display: flex;
    align-items: center;
    gap: 9px;
    width: 100%;
    height: 31px;
    padding: 0 10px;
    border-radius: 4px;
    font-size: 12.5px;
    color: var(--j-color-1);
    text-align: left;
  }

  .nav-item.sub {
    padding-left: 26px;
    font-size: 12px;
  }

  .nav-item:hover:not(:disabled) {
    background: var(--j-hover-3-dim);
  }

  .nav-item.active {
    background: var(--j-selected-1);
    font-weight: 600;
    color: var(--j-color-4);
  }

  .nav-item.muted {
    opacity: 0.35;
  }

  .options-content {
    flex: 1;
    min-width: 0;
    display: flex;
    flex-direction: column;
    background: var(--j-bg-1);
  }

  .options-scroll {
    flex: 1;
    overflow-y: auto;
    padding: 20px 24px;
  }

  .group {
    max-width: 620px;
    display: flex;
    flex-direction: column;
    gap: 12px;
  }

  .group.keymap-group {
    max-width: none;
  }

  .group h2 {
    margin: 0 0 2px;
    font-size: 16px;
    font-weight: 600;
    color: var(--j-color-1);
  }

  .section-desc {
    margin: 0;
    font-size: 12px;
    color: var(--j-color-faded);
    line-height: 1.5;
  }

  .profile-banner {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
    padding: 10px 12px;
    border-radius: 4px;
    background: var(--j-bg-3);
    border: 1px solid var(--j-divider);
  }

  .profile-text {
    display: flex;
    flex-direction: column;
    gap: 2px;
    min-width: 0;
    font-size: 12px;
    color: var(--j-color-faded);
  }

  .profile-text code {
    font-family: var(--font-mono);
    font-size: 11.5px;
    color: var(--j-color-1);
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .field {
    display: flex;
    flex-direction: column;
    gap: 5px;
    font-size: 12.5px;
  }

  .field > span,
  .field-top > span {
    font-weight: 500;
    color: var(--j-color-1);
  }

  .field-top {
    display: flex;
    align-items: center;
    justify-content: space-between;
  }

  .field input[type='text'],
  .field input[type='url'],
  .field input[type='email'],
  .field input[type='password'],
  .field input[type='number'],
  .field select {
    height: 32px;
    padding: 0 10px;
    border-radius: 4px;
    border: 1px solid var(--j-divider);
    background: var(--j-bg-1);
    color: var(--j-color-1);
    font-size: 12.5px;
    width: 100%;
  }

  .field-hint {
    font-size: 11.5px;
    color: var(--j-color-faded);
    line-height: 1.45;
  }

  .two-col {
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 12px;
  }

  .inline-row,
  .token-row {
    display: flex;
    gap: 8px;
    align-items: center;
  }

  .inline-row > input,
  .token-row > input {
    flex: 1;
  }

  .checkbox-field {
    display: flex;
    align-items: center;
    gap: 8px;
    font-size: 12.5px;
    cursor: pointer;
    user-select: none;
  }

  .divider {
    height: 1px;
    background: var(--j-divider);
    margin: 4px 0;
  }

  /* MWG native <details> disclosure for Advanced Settings */
  .adv-details {
    margin-top: 6px;
    border: 1px solid var(--j-divider);
    border-radius: 5px;
    background: var(--j-bg-3);
  }

  .adv-details > summary {
    list-style: none;
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 9px 12px;
    font-size: 12.5px;
    font-weight: 600;
    cursor: pointer;
    user-select: none;
  }

  .adv-details > summary::-webkit-details-marker {
    display: none;
  }

  .adv-details > summary::before {
    content: '▸';
    display: inline-block;
    transition: rotate 0.16s ease;
  }

  .adv-details[open] > summary::before {
    rotate: 90deg;
  }

  @media (prefers-reduced-motion: reduce) {
    .adv-details > summary::before {
      transition: none;
    }
  }

  .adv-body {
    padding: 12px;
    border-top: 1px solid var(--j-divider);
    background: var(--j-bg-1);
    display: flex;
    flex-direction: column;
    gap: 12px;
    border-radius: 0 0 5px 5px;
  }

  .css-editor {
    width: 100%;
    padding: 8px 10px;
    font-family: var(--font-mono);
    font-size: 12px;
    line-height: 1.5;
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    background: var(--j-code-bg);
    color: var(--j-color-1);
    resize: vertical;
  }

  .md-toggle-list {
    display: flex;
    flex-direction: column;
    gap: 9px;
  }

  .md-item {
    justify-content: space-between;
    padding: 6px 10px;
    border-radius: 4px;
    background: var(--j-bg-3);
    border: 1px solid var(--j-divider);
  }

  .md-label {
    flex: 1;
  }

  .compat-badge {
    font-size: 11px;
    padding: 1px 7px;
    border-radius: 10px;
    background: var(--j-bg-4-dimmed);
    color: var(--j-color-4);
    white-space: nowrap;
  }

  .compat-badge.warn {
    background: var(--j-warn-bg);
    color: var(--j-warn-text);
  }

  .check-sync-row {
    display: flex;
    align-items: center;
    gap: 10px;
    flex-wrap: wrap;
  }

  .check-msg {
    font-size: 12px;
    color: var(--j-color-faded);
  }

  .check-msg.ok {
    color: var(--j-success);
  }

  .check-msg.err {
    color: var(--j-danger);
  }

  .danger-zone {
    display: flex;
    gap: 8px;
    flex-wrap: wrap;
    padding-top: 4px;
  }

  .logged-in-bar,
  .status-pill {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
    padding: 9px 12px;
    border-radius: 4px;
    background: var(--j-bg-3);
    border: 1px solid var(--j-divider);
    font-size: 12.5px;
  }

  .auth-mode-tabs {
    display: inline-flex;
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    overflow: hidden;
    width: fit-content;
    background: var(--j-bg-3);
  }

  .auth-tab {
    height: 30px;
    padding: 0 12px;
    font-size: 12.5px;
    color: var(--j-color-3);
    background: transparent;
    border-right: 1px solid var(--j-divider);
    transition: background-color 0.12s ease, color 0.12s ease;
  }

  .auth-tab:last-child {
    border-right: none;
  }

  .auth-tab:hover:not(.active) {
    background: var(--j-hover-3-dim);
    color: var(--j-color-1);
  }

  .auth-tab.active {
    background: var(--j-bg-5);
    color: var(--j-color-5);
    font-weight: 500;
  }

  .oidc-card {
    display: flex;
    flex-direction: column;
    gap: 10px;
    padding: 12px;
    border-radius: 4px;
    background: var(--j-bg-3);
    border: 1px solid var(--j-divider);
  }

  .warn-text {
    color: var(--j-warn-text);
  }

  .status-pill {
    justify-content: flex-start;
  }

  .status-dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--j-color-faded);
  }

  .status-dot.on {
    background: var(--j-success);
  }

  .rotate-box {
    display: flex;
    flex-direction: column;
    gap: 10px;
    padding: 12px;
    border-radius: 4px;
    background: var(--j-bg-3);
    border: 1px solid var(--j-divider);
  }

  .mono-input {
    font-family: var(--font-mono);
    font-size: 12px;
  }

  .copy-hint {
    font-size: 11.5px;
    color: var(--j-success);
    min-height: 16px;
  }

  .keymap-toolbar {
    display: flex;
    gap: 8px;
    align-items: center;
    flex-wrap: wrap;
  }

  .keymap-search {
    flex: 1;
    min-width: 160px;
    height: 30px;
    padding: 0 10px;
    border-radius: 4px;
    border: 1px solid var(--j-divider);
    background: var(--j-bg-1);
    color: var(--j-color-1);
    font-size: 12.5px;
  }

  .file-btn {
    cursor: pointer;
  }

  .keymap-table-wrap {
    border: 1px solid var(--j-divider);
    border-radius: 4px;
    overflow: hidden;
  }

  .keymap-table {
    width: 100%;
    border-collapse: collapse;
    font-size: 12.5px;
  }

  .keymap-table th {
    background: var(--j-bg-3);
    padding: 8px 12px;
    text-align: left;
    font-weight: 600;
    color: var(--j-color-3);
    border-bottom: 1px solid var(--j-divider);
  }

  .keymap-table td {
    padding: 6px 12px;
    border-bottom: 1px solid var(--j-divider);
  }

  .keymap-table tr:last-child td {
    border-bottom: none;
  }

  .km-act {
    width: 72px;
    text-align: right;
  }

  .kbd-btn {
    padding: 3px 9px;
    border-radius: 4px;
    border: 1px solid var(--j-divider);
    background: var(--j-bg-3);
    font-family: var(--font-mono);
    font-size: 11.5px;
    min-width: 96px;
    text-align: center;
  }

  .kbd-btn:hover {
    border-color: var(--j-color-4);
  }

  .kbd-btn.custom {
    border-color: var(--j-color-4);
    background: var(--j-bg-4-dimmed);
    color: var(--j-color-4);
  }

  .record-input {
    height: 26px;
    padding: 0 8px;
    border-radius: 4px;
    border: 1.5px solid var(--j-color-4);
    background: var(--j-bg-4-dimmed);
    color: var(--j-color-4);
    font-size: 12px;
    width: 150px;
  }

  .data-grid {
    display: grid;
    grid-template-columns: repeat(2, 1fr);
    gap: 8px;
  }

  .data-btn {
    justify-content: flex-start;
    height: 36px;
    padding: 0 12px;
  }

  .row-right {
    display: flex;
    justify-content: flex-end;
  }

  .btn-row {
    display: flex;
    gap: 8px;
    flex-wrap: wrap;
  }

  .btn-outline,
  .btn-primary {
    height: 31px;
    padding: 0 13px;
    border-radius: 4px;
    font-size: 12.5px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 6px;
    white-space: nowrap;
  }

  .btn-outline {
    border: 1px solid var(--j-border-4);
    background: var(--j-bg-4);
    color: var(--j-color-1);
  }

  .btn-outline:hover:not(:disabled) {
    background: var(--j-hover-3-dim);
  }

  .btn-outline.danger {
    color: var(--j-danger);
    border-color: var(--j-danger);
  }

  .btn-primary {
    background: var(--j-bg-5);
    color: var(--j-color-5);
  }

  .btn-primary:hover:not(:disabled) {
    background: var(--j-bg-5-hover);
  }

  .btn-link {
    font-size: 12px;
    color: var(--j-color-4);
    padding: 2px 4px;
  }

  .btn-link:hover {
    text-decoration: underline;
  }

  .feedback {
    margin-top: 12px;
    padding: 8px 10px 8px 12px;
    border-radius: 4px;
    font-size: 12.5px;
    background: var(--j-bg-3);
    border: 1px solid var(--j-divider);
    color: var(--j-success);
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 8px;
  }

  .feedback-text {
    flex: 1;
    word-break: break-word;
  }

  .feedback-close {
    width: 20px;
    height: 20px;
    border-radius: 3px;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    color: inherit;
    opacity: 0.7;
    flex-shrink: 0;
  }

  .feedback-close:hover {
    opacity: 1;
    background: var(--j-hover-3-dim);
  }

  .feedback.error {
    color: var(--j-danger);
    border-color: var(--j-danger);
    background: var(--j-danger-bg);
  }

  .options-footer {
    display: flex;
    justify-content: flex-end;
    gap: 8px;
    padding: 12px 20px;
    border-top: 1px solid var(--j-divider);
    background: var(--j-bg-3);
  }

  @media (max-width: 720px) {
    .options-layout {
      flex-direction: column;
    }
    .options-nav {
      width: 100%;
      max-height: 160px;
      border-right: none;
      border-bottom: 1px solid var(--j-divider);
    }
    .two-col,
    .data-grid {
      grid-template-columns: 1fr;
    }
  }
</style>
