<script lang="ts">
  import { onDestroy, onMount } from 'svelte';
  import { open } from '@tauri-apps/plugin-dialog';
  import * as api from '../api';
  import type { AppSettings, AuthProvidersResponse, ClipperStatus, E2eeStatus } from '../types';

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

  let serverUrl = $state('');
  let email = $state('');
  let password = $state('');
  let syncInterval = $state(300);
  let theme = $state<'system' | 'light' | 'dark'>('system');
  let locale = $state<'zh-CN' | 'en-US'>('zh-CN');
  let clipperEnabled = $state(true);
  let clipperPort = $state(41184);
  let clipperToken = $state('');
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

<div class="modal-backdrop" role="dialog" aria-modal="true">
  <div class="modal-card">
    <div class="modal-header">
      <h2>{t('settings.title')}</h2>
      <button class="close-btn" onclick={onClose} aria-label="close">×</button>
    </div>

    <div class="modal-body">
      <section class="group">
        <h3>{t('settings.syncSection')}</h3>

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
            <button class="btn-outline danger" disabled={busy} onclick={handleLogout}>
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
                <button class="btn-outline" onclick={stopOidcPolling}>
                  {t('oidc.cancel')}
                </button>
              {:else}
                <button
                  class="btn-outline"
                  disabled={busy || !serverUrl.trim()}
                  onclick={() => void handleOidcLogin()}
                >
                  🔐 {t('oidc.loginBtn', { name: authProviders.oidc.display_name ?? 'OIDC' })}
                </button>
              {/if}
            {/if}
            <button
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

      <section class="group">
        <h3>🔐 {t('e2ee.section')}</h3>

        <div class="status-pill">
          {#if !e2eeStatus.enabled}
            {t('e2ee.statusDisabled')}
          {:else if e2eeStatus.unlocked}
            {t('e2ee.statusUnlocked', {
              checksum: e2eeStatus.active_key_checksum ?? '-',
            })}
          {:else}
            {t('e2ee.statusLocked')}
          {/if}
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
              class="btn-primary"
              disabled={busy || !e2eePass}
              onclick={handleUnlockE2ee}
            >
              {t('e2ee.unlock')}
            </button>
          </div>
        {:else}
          <div class="btn-row">
            <button class="btn-outline" disabled={busy} onclick={handleLockE2ee}>
              🔒 {t('e2ee.lock')}
            </button>
            <button
              class="btn-outline"
              disabled={busy}
              onclick={() => (showRotate = !showRotate)}
            >
              🔑 {t('e2ee.rotateToggle')}
            </button>
            <button class="btn-outline danger" disabled={busy} onclick={handleDisableE2ee}>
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

      <section class="group">
        <h3>{t('settings.dataSection')}</h3>
        <div class="data-actions">
          <button class="btn-outline" disabled={busy} onclick={handleImportJex}>
            📦 {t('settings.importJex')}
          </button>
          <button class="btn-outline" disabled={busy} onclick={handleImportJoplinDb}>
            🗄 {t('settings.importJoplinDb')}
          </button>
          <button class="btn-outline" disabled={busy} onclick={handleExportMarkdown}>
            📤 {t('settings.exportMarkdown')}
          </button>
        </div>
      </section>

      <section class="group">
        <h3>📎 {t('clipper.section')}</h3>

        {#if clipperStatus}
          <div class="status-pill">
            {#if clipperStatus.running}
              🟢 {t('clipper.statusRunning', { port: clipperStatus.port })}
            {:else if clipperStatus.error}
              ⚠ {clipperStatus.error}
            {:else}
              ⚪ {t('clipper.statusStopped')}
            {/if}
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

      <section class="group">
        <h3>{t('settings.appearanceSection')}</h3>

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

      {#if feedback}
        <div class={['feedback', { error: isError }]}>{feedback}</div>
      {/if}
    </div>

    <div class="modal-footer">
      <button class="btn-outline" onclick={onClose}>{t('settings.close')}</button>
      <button class="btn-primary" disabled={busy} onclick={handleSaveGeneral}>
        {t('settings.save')}
      </button>
    </div>
  </div>
</div>

<style>
  .modal-backdrop {
    position: fixed;
    inset: 0;
    background: rgba(0, 0, 0, 0.45);
    display: flex;
    align-items: center;
    justify-content: center;
    z-index: 100;
  }

  .modal-card {
    width: 520px;
    max-width: 92vw;
    max-height: 88vh;
    background: var(--bg-app);
    border: 1px solid var(--border);
    border-radius: 12px;
    box-shadow: var(--shadow-modal);
    display: flex;
    flex-direction: column;
    overflow: hidden;
  }

  .modal-header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 14px 18px;
    border-bottom: 1px solid var(--border);
  }

  .modal-header h2 {
    margin: 0;
    font-size: 16px;
  }

  .close-btn {
    font-size: 20px;
    color: var(--text-muted);
    width: 28px;
    height: 28px;
    border-radius: 6px;
  }

  .close-btn:hover {
    background: var(--bg-hover);
    color: var(--text-primary);
  }

  .modal-body {
    padding: 16px 18px;
    overflow-y: auto;
    display: flex;
    flex-direction: column;
    gap: 18px;
  }

  .group {
    display: flex;
    flex-direction: column;
    gap: 10px;
  }

  .group h3 {
    margin: 0;
    font-size: 12px;
    text-transform: uppercase;
    letter-spacing: 0.04em;
    color: var(--text-muted);
  }

  .status-pill {
    padding: 8px 10px;
    border-radius: 6px;
    background: var(--bg-sidebar);
    font-size: 12.5px;
    font-weight: 500;
  }

  .btn-row {
    display: flex;
    flex-wrap: wrap;
    gap: 8px;
  }

  .rotate-box {
    display: flex;
    flex-direction: column;
    gap: 8px;
    padding: 10px;
    border-radius: 8px;
    border: 1px solid var(--border);
    background: var(--bg-list);
  }

  .data-actions {
    display: flex;
    flex-direction: column;
    gap: 8px;
  }

  .data-actions button {
    text-align: left;
  }

  .field {
    display: flex;
    flex-direction: column;
    gap: 4px;
    font-size: 13px;
  }

  .field input,
  .field select {
    padding: 7px 10px;
  }

  .checkbox-field {
    display: flex;
    align-items: center;
    gap: 8px;
    font-size: 13px;
    cursor: pointer;
  }

  .token-row {
    display: flex;
    gap: 6px;
    flex-wrap: wrap;
  }

  .mono-input {
    flex: 1;
    min-width: 160px;
    font-family: var(--font-mono);
    font-size: 12px;
  }

  .copy-hint {
    min-height: 16px;
    font-size: 12px;
    color: var(--accent);
  }

  .logged-in-bar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 8px 10px;
    border-radius: 6px;
    background: var(--bg-sidebar);
    font-size: 13px;
  }

  .row-right {
    display: flex;
    justify-content: flex-end;
  }

  .feedback {
    padding: 8px 10px;
    border-radius: 6px;
    font-size: 12.5px;
    background: var(--bg-active);
  }

  .feedback.error {
    background: rgba(220, 38, 38, 0.12);
    color: var(--danger);
  }

  .modal-footer {
    display: flex;
    justify-content: flex-end;
    gap: 8px;
    padding: 12px 18px;
    border-top: 1px solid var(--border);
  }

  .btn-primary {
    padding: 7px 14px;
    border-radius: 6px;
    background: var(--accent);
    color: #fff;
    font-size: 13px;
    font-weight: 500;
  }

  .btn-primary:hover:not(:disabled) {
    background: var(--accent-hover);
  }

  .btn-primary:disabled {
    opacity: 0.55;
    cursor: default;
  }

  .btn-outline {
    padding: 7px 12px;
    border-radius: 6px;
    border: 1px solid var(--border);
    font-size: 13px;
  }

  .btn-outline:hover {
    background: var(--bg-hover);
  }

  .btn-outline.danger {
    color: var(--danger);
  }
</style>
