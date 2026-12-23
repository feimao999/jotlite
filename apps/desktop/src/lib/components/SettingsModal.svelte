<script lang="ts">
  import { onDestroy, onMount } from 'svelte';
  import { open } from '@tauri-apps/plugin-dialog';
  import Icon from './Icon.svelte';
  import * as api from '../api';
  import type { AppSettings, AuthProvidersResponse, ClipperStatus, E2eeStatus } from '../types';

  type SettingsTab = 'general' | 'sync' | 'encryption' | 'clipper' | 'data';

  interface Props {
    settings: AppSettings;
    e2eeStatus: E2eeStatus;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onClose: () => void;
    onSettingsUpdated: (next: AppSettings) => void;
    onE2eeUpdated: (next: E2eeStatus, triggerSync: boolean) => void;
    onLoginCompleted: () => void;
    onDataChanged: () => void;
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
  }: Props = $props();

  let dialogEl: HTMLDialogElement | undefined = $state();
  let activeTab = $state<SettingsTab>('general');

  let serverUrl = $state('');
  let email = $state('');
  let password = $state('');
  let syncInterval = $state(300);
  let theme = $state<'system' | 'light' | 'dark'>('system');
  let locale = $state<'zh-CN' | 'en-US'>('zh-CN');
  let clipperEnabled = $state(true);
  let clipperPort = $state(41184);
  let clipperToken = $state('');
  let externalEditorPath = $state('');
  let clipperStatus = $state<ClipperStatus | null>(null);
  let clipperCopyMsg = $state('');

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

  $effect(() => {
    serverUrl = settings.server_url;
    email = settings.email;
    syncInterval = settings.sync_interval_secs;
    theme = settings.theme;
    locale = settings.locale;
    clipperEnabled = settings.clipper_enabled;
    clipperPort = settings.clipper_port;
    clipperToken = settings.clipper_token;
    externalEditorPath = settings.external_editor_path ?? '';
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
        clipperStatus = await api.getClipperStatus();
      } catch {
        clipperStatus = null;
      }
      if (settings.server_url) {
        await probeAuthProviders(settings.server_url);
      }
    })();
  });

  onDestroy(() => {
    stopOidcPolling();
    clearTimeout(providerCheckTimer);
  });

  async function handleOidcLogin() {
    const url = serverUrl.trim();
    if (!url) return;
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

  async function handleCopyClipperToken() {
    if (!clipperToken) return;
    try {
      await navigator.clipboard.writeText(clipperToken);
      clipperCopyMsg = t('clipper.tokenCopied');
      setTimeout(() => {
        clipperCopyMsg = '';
      }, 2000);
    } catch {
      clipperCopyMsg = t('share.copyFailed');
    }
  }

  async function handleRegenerateClipperToken() {
    busy = true;
    try {
      const fresh = await api.regenerateClipperToken();
      onSettingsUpdated(fresh);
      clipperToken = fresh.clipper_token;
      feedback = t('settings.saved');
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleLogin() {
    busy = true;
    feedback = '';
    isError = false;
    try {
      await api.login(serverUrl.trim(), email.trim(), password);
      password = '';
      const fresh = await api.getSettings();
      onSettingsUpdated(fresh);
      feedback = t('settings.loginSuccess');
      onLoginCompleted();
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
      onSettingsUpdated(fresh);
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleSaveGeneral() {
    busy = true;
    feedback = '';
    isError = false;
    try {
      const updated = await api.setSettings({
        ...settings,
        server_url: serverUrl.trim(),
        email: email.trim(),
        sync_interval_secs: Math.max(30, Number(syncInterval) || 300),
        theme,
        locale,
        clipper_enabled: clipperEnabled,
        clipper_port: Math.max(1024, Math.min(65535, Number(clipperPort) || 41184)),
        clipper_token: clipperToken,
        external_editor_path: externalEditorPath.trim(),
      });
      onSettingsUpdated(updated);
      try {
        clipperStatus = await api.getClipperStatus();
      } catch {
        // ignore
      }
      feedback = t('settings.saved');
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

  async function handleImportJex() {
    const selected = await open({
      multiple: false,
      filters: [{ name: 'Joplin Export (.jex)', extensions: ['jex'] }],
    });
    if (!selected || typeof selected !== 'string') return;
    busy = true;
    feedback = '';
    isError = false;
    try {
      const rep = await api.importJex(selected);
      feedback = t('settings.importResult', {
        folders: rep.folders,
        notes: rep.notes,
        tags: rep.tags,
        resources: rep.resources,
        skipped: rep.skipped_encrypted,
      });
      onDataChanged();
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleImportJoplinDb() {
    const selected = await open({
      multiple: false,
      filters: [{ name: 'Joplin SQLite (database.sqlite)', extensions: ['sqlite', 'db'] }],
    });
    if (!selected || typeof selected !== 'string') return;
    busy = true;
    feedback = '';
    isError = false;
    try {
      const rep = await api.importJoplinDb(selected);
      feedback = t('settings.importResult', {
        folders: rep.folders,
        notes: rep.notes,
        tags: rep.tags,
        resources: rep.resources,
        skipped: rep.skipped_encrypted,
      });
      onDataChanged();
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleExportMarkdown() {
    const selected = await open({
      directory: true,
      multiple: false,
    });
    if (!selected || typeof selected !== 'string') return;
    busy = true;
    feedback = '';
    isError = false;
    try {
      const rep = await api.exportAllMd(selected, null);
      feedback = t('settings.exportResult', {
        notes: rep.notes,
        resources: rep.resources,
        dir: rep.output_dir,
      });
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }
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
    <!-- Joplin-style left category sidebar -->
    <nav class="options-nav" aria-label={t('settings.title')}>
      <div class="options-nav-header">
        <button type="button" class="back-btn" onclick={() => dialogEl?.close()}>
          <Icon name="back" size={14} />
          <span id="options-dialog-title">{t('settings.title')}</span>
        </button>
      </div>

      <div class="nav-list">
        <button
          type="button"
          class={['nav-item', { active: activeTab === 'general' }]}
          onclick={() => (activeTab = 'general')}
        >
          <Icon name="palette" size={14} />
          <span>{t('settings.tab.general')}</span>
        </button>
        <button
          type="button"
          class={['nav-item', { active: activeTab === 'sync' }]}
          onclick={() => (activeTab = 'sync')}
        >
          <Icon name="sync" size={14} />
          <span>{t('settings.tab.sync')}</span>
        </button>
        <button
          type="button"
          class={['nav-item', { active: activeTab === 'encryption' }]}
          onclick={() => (activeTab = 'encryption')}
        >
          <Icon name="lock" size={14} />
          <span>{t('settings.tab.encryption')}</span>
        </button>
        <button
          type="button"
          class={['nav-item', { active: activeTab === 'clipper' }]}
          onclick={() => (activeTab = 'clipper')}
        >
          <Icon name="clipper" size={14} />
          <span>{t('settings.tab.clipper')}</span>
        </button>
        <button
          type="button"
          class={['nav-item', { active: activeTab === 'data' }]}
          onclick={() => (activeTab = 'data')}
        >
          <Icon name="database" size={14} />
          <span>{t('settings.tab.data')}</span>
        </button>
      </div>
    </nav>

    <!-- Right form panel -->
    <div class="options-content">
      <div class="options-scroll">
        {#if activeTab === 'general'}
          <section class="group">
            <h2>{t('settings.appearanceSection')}</h2>

            <label class="field">
              <span>{t('settings.theme')}</span>
              <select bind:value={theme}>
                <option value="system">{t('settings.theme.system')}</option>
                <option value="light">{t('settings.theme.light')}</option>
                <option value="dark">{t('settings.theme.dark')}</option>
              </select>
            </label>

            <label class="field">
              <span>{t('settings.locale')}</span>
              <select bind:value={locale}>
                <option value="zh-CN">简体中文</option>
                <option value="en-US">English</option>
              </select>
            </label>
          </section>

          <section class="group">
            <h2>{t('settings.editorSection')}</h2>
            <label class="field">
              <span>{t('settings.externalEditorPath')}</span>
              <div class="inline-row">
                <input
                  type="text"
                  bind:value={externalEditorPath}
                  placeholder={t('settings.externalEditorPlaceholder')}
                />
                <button
                  type="button"
                  class="btn-outline"
                  onclick={async () => {
                    const selected = await open({ multiple: false });
                    if (typeof selected === 'string') {
                      externalEditorPath = selected;
                    }
                  }}
                >
                  {t('settings.browse')}
                </button>
              </div>
              <small class="field-hint">{t('settings.externalEditorHint')}</small>
            </label>
          </section>
        {:else if activeTab === 'sync'}
          <section class="group">
            <h2>{t('settings.syncSection')}</h2>

            <label class="field">
              <span>{t('settings.serverUrl')}</span>
              <input
                type="url"
                bind:value={serverUrl}
                placeholder={t('settings.serverUrlPlaceholder')}
                oninput={() => {
                  clearTimeout(providerCheckTimer);
                  providerCheckTimer = setTimeout(() => {
                    void probeAuthProviders(serverUrl);
                  }, 450);
                }}
              />
            </label>

            <label class="field">
              <span>{t('settings.email')}</span>
              <input type="email" bind:value={email} placeholder={t('settings.emailPlaceholder')} />
            </label>

            {#if settings.auth_token}
              <div class="logged-in-bar">
                <span>{t('settings.loggedInAs', { email: settings.email })}</span>
                <button type="button" class="btn-outline danger" disabled={busy} onclick={handleLogout}>
                  {t('settings.logout')}
                </button>
              </div>
            {:else}
              <label class="field">
                <span>{t('settings.password')}</span>
                <input
                  type="password"
                  bind:value={password}
                  placeholder={t('settings.passwordPlaceholder')}
                />
              </label>
              <div class="row-right btn-row">
                {#if authProviders?.oidc.enabled}
                  {#if oidcPolling}
                    <button type="button" class="btn-outline" onclick={stopOidcPolling}>
                      {t('oidc.cancel')}
                    </button>
                  {:else}
                    <button
                      type="button"
                      class="btn-outline"
                      disabled={busy || !serverUrl.trim()}
                      onclick={() => void handleOidcLogin()}
                    >
                      <Icon name="key" size={13} />
                      <span>{t('oidc.loginBtn', { name: authProviders.oidc.display_name ?? 'OIDC' })}</span>
                    </button>
                  {/if}
                {/if}
                <button
                  type="button"
                  class="btn-primary"
                  disabled={busy || oidcPolling || !serverUrl.trim() || !email.trim() || !password}
                  onclick={handleLogin}
                >
                  {t('settings.login')}
                </button>
              </div>
            {/if}

            <label class="field">
              <span>{t('settings.syncInterval')}</span>
              <input type="number" min="30" max="3600" bind:value={syncInterval} />
            </label>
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
                  {t('e2ee.statusUnlocked', {
                    checksum: e2eeStatus.active_key_checksum ?? '-',
                  })}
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
              <input type="checkbox" bind:checked={clipperEnabled} />
              <span>{t('clipper.enable')}</span>
            </label>

            <label class="field">
              <span>{t('clipper.port')}</span>
              <input type="number" min="1024" max="65535" bind:value={clipperPort} />
            </label>

            <div class="field">
              <span>{t('clipper.token')}</span>
              <div class="token-row">
                <input type="text" readonly value={clipperToken} class="mono-input" />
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
        {:else if activeTab === 'data'}
          <section class="group">
            <h2>{t('settings.dataSection')}</h2>
            <div class="data-actions">
              <button type="button" class="btn-outline data-btn" disabled={busy} onclick={handleImportJex}>
                <Icon name="import" size={14} />
                <span>{t('settings.importJex')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" disabled={busy} onclick={handleImportJoplinDb}>
                <Icon name="database" size={14} />
                <span>{t('settings.importJoplinDb')}</span>
              </button>
              <button type="button" class="btn-outline data-btn" disabled={busy} onclick={handleExportMarkdown}>
                <Icon name="export" size={14} />
                <span>{t('settings.exportMarkdown')}</span>
              </button>
            </div>
          </section>
        {/if}

        {#if feedback}
          <div class={['feedback', { error: isError }]} role="status">{feedback}</div>
        {/if}
      </div>

      <div class="options-footer">
        <button type="button" class="btn-outline" onclick={() => dialogEl?.close()}>
          {t('settings.close')}
        </button>
        <button type="button" class="btn-primary" disabled={busy} onclick={handleSaveGeneral}>
          {t('settings.save')}
        </button>
      </div>
    </div>
  </div>
</dialog>

<style>
  dialog.options-dialog {
    padding: 0;
    width: 720px;
    max-width: 94vw;
    height: 540px;
    max-height: 88vh;
    border: 1px solid var(--j-divider);
    border-radius: 5px;
    background: var(--j-bg-1);
    color: var(--j-color-1);
    box-shadow: var(--shadow-modal);
    overflow: hidden;
  }

  dialog.options-dialog:modal {
    overscroll-behavior: contain;
  }

  dialog.options-dialog::backdrop {
    background: rgba(0, 0, 0, 0.45);
    overscroll-behavior: contain;
  }

  .options-layout {
    display: flex;
    width: 100%;
    height: 100%;
  }

  .options-nav {
    width: 196px;
    flex-shrink: 0;
    background: var(--j-bg-3);
    border-right: 1px solid var(--j-divider);
    display: flex;
    flex-direction: column;
    user-select: none;
  }

  .options-nav-header {
    padding: 12px 12px 10px;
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
    border-radius: 3px;
  }

  .back-btn:hover {
    background: var(--j-hover-3);
  }

  .nav-list {
    padding: 8px 0;
    display: flex;
    flex-direction: column;
  }

  .nav-item {
    display: flex;
    align-items: center;
    gap: 10px;
    height: 36px;
    padding: 0 14px;
    font-size: 13px;
    color: var(--j-color-3);
    text-align: left;
  }

  .nav-item:hover {
    background: var(--j-hover-3-dim);
    color: var(--j-color-1);
  }

  .nav-item.active {
    background: var(--j-selected-1);
    color: var(--j-color-1);
    font-weight: 600;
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
    display: flex;
    flex-direction: column;
    gap: 16px;
  }

  .group {
    display: flex;
    flex-direction: column;
    gap: 12px;
  }

  .group h2 {
    margin: 0 0 4px;
    font-size: 16px;
    font-weight: 600;
    color: var(--j-color-1);
    padding-bottom: 8px;
    border-bottom: 1px solid var(--j-divider);
  }

  .status-pill {
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 8px 10px;
    border-radius: 3px;
    background: var(--j-bg-3);
    border: 1px solid var(--j-divider);
    font-size: 12.5px;
    color: var(--j-color-1);
  }

  .status-dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--j-color-faded);
    flex-shrink: 0;
  }

  .status-dot.on {
    background: var(--j-success);
  }

  .field {
    display: flex;
    flex-direction: column;
    gap: 5px;
    font-size: 13px;
    color: var(--j-color-1);
  }

  .field input,
  .field select {
    height: 32px;
    padding: 0 9px;
  }

  .inline-row {
    display: flex;
    align-items: center;
    gap: 8px;
  }

  .inline-row input {
    flex: 1;
    min-width: 0;
  }

  .field-hint {
    font-size: 11.5px;
    color: var(--j-color-faded);
    line-height: 1.45;
  }

  .checkbox-field {
    display: flex;
    align-items: center;
    gap: 8px;
    font-size: 13px;
    cursor: pointer;
  }

  .checkbox-field input {
    width: 15px;
    height: 15px;
    margin: 0;
  }

  .token-row {
    display: flex;
    gap: 6px;
  }

  .mono-input {
    flex: 1;
    min-width: 0;
    font-family: var(--font-mono);
    font-size: 12px;
  }

  .copy-hint {
    min-height: 16px;
    font-size: 11.5px;
    color: var(--j-color-4);
  }

  .logged-in-bar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 8px 10px;
    border-radius: 3px;
    background: var(--j-bg-3);
    border: 1px solid var(--j-divider);
    font-size: 12.5px;
  }

  .btn-row {
    display: flex;
    flex-wrap: wrap;
    gap: 8px;
  }

  .row-right {
    display: flex;
    justify-content: flex-end;
    gap: 8px;
  }

  .rotate-box {
    display: flex;
    flex-direction: column;
    gap: 10px;
    padding: 12px;
    border-radius: 3px;
    border: 1px solid var(--j-divider);
    background: var(--j-bg-3);
  }

  .data-actions {
    display: flex;
    flex-direction: column;
    gap: 8px;
  }

  .btn-outline.data-btn {
    justify-content: flex-start;
  }

  .feedback {
    padding: 8px 10px;
    border-radius: 3px;
    font-size: 12.5px;
    background: var(--j-bg-4-dimmed);
    color: var(--j-color-1);
  }

  .feedback.error {
    background: var(--j-danger-bg);
    color: var(--j-danger);
  }

  .options-footer {
    display: flex;
    justify-content: flex-end;
    gap: 8px;
    padding: 10px 20px;
    border-top: 1px solid var(--j-divider);
    background: var(--j-bg-3);
  }

  .btn-primary,
  .btn-outline {
    height: 30px;
    padding: 0 14px;
    border-radius: 3px;
    font-size: 13px;
    font-weight: 500;
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 6px;
  }

  .btn-primary {
    background: var(--j-bg-5);
    color: var(--j-color-5);
  }

  .btn-primary:hover:not(:disabled) {
    background: var(--j-bg-5-hover);
  }

  .btn-primary:disabled {
    opacity: 0.55;
  }

  .btn-outline {
    background: var(--j-bg-4);
    color: var(--j-color-4);
    border: 1px solid var(--j-border-4);
  }

  .btn-outline:hover:not(:disabled) {
    background: var(--j-hover-3-dim);
  }

  .btn-outline.danger {
    color: var(--j-danger);
    border-color: var(--j-danger);
  }

  .btn-outline.data-btn {
    justify-content: flex-start;
  }

  @media (max-width: 640px) {
    .options-layout {
      flex-direction: column;
    }

    .options-nav {
      width: 100%;
      border-right: none;
      border-bottom: 1px solid var(--j-divider);
    }

    .nav-list {
      flex-direction: row;
      overflow-x: auto;
      padding: 4px 8px;
    }

    .nav-item {
      height: 30px;
      padding: 0 10px;
      white-space: nowrap;
      border-radius: 3px;
    }
  }
</style>
