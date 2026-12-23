<script lang="ts">
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';
  import * as api from '../api';
  import type { E2eeStatus, ShareInfo } from '../types';

  interface Props {
    noteId: string;
    noteTitle: string;
    serverUrl: string;
    loggedIn: boolean;
    e2eeStatus: E2eeStatus;
    t: (key: string, vars?: Record<string, string | number>) => string;
    onClose: () => void;
  }

  let { noteId, noteTitle, serverUrl, loggedIn, e2eeStatus, t, onClose }: Props = $props();

  let dialogEl: HTMLDialogElement | undefined = $state();
  let loading = $state(true);
  let busy = $state(false);
  let share = $state<ShareInfo | null>(null);
  let expiryChoice = $state<'never' | '1d' | '7d' | '30d'>('never');
  let feedback = $state('');
  let isError = $state(false);
  let copyStatus = $state('');
  let lastCopyAnnouncement = '';
  let copyTimer: ReturnType<typeof setTimeout> | undefined;

  let publicUrl = $derived(
    share && serverUrl
      ? `${serverUrl.replace(/\/+$/, '')}${share.url_path}`
      : (share?.url_path ?? ''),
  );

  function expirySeconds(): number | null {
    switch (expiryChoice) {
      case '1d':
        return 86400;
      case '7d':
        return 7 * 86400;
      case '30d':
        return 30 * 86400;
      default:
        return null;
    }
  }

  async function loadShare() {
    if (!loggedIn) {
      loading = false;
      return;
    }
    loading = true;
    try {
      const list = await api.listNoteShares(noteId);
      share = list[0] ?? null;
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      loading = false;
    }
  }

  async function handlePublish() {
    busy = true;
    feedback = '';
    isError = false;
    try {
      share = await api.shareNote(noteId, expirySeconds());
      feedback = t('share.published');
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleUnshare() {
    if (!share) return;
    if (!window.confirm(t('share.confirmRevoke'))) return;
    busy = true;
    feedback = '';
    isError = false;
    try {
      await api.unshareNote(share.share_id);
      share = null;
      feedback = t('share.revoked');
    } catch (err) {
      isError = true;
      feedback = String(err);
    } finally {
      busy = false;
    }
  }

  async function handleCopyUrl() {
    if (!publicUrl) return;
    clearTimeout(copyTimer);
    let msg = t('share.copied');
    try {
      await navigator.clipboard.writeText(publicUrl);
    } catch {
      msg = t('share.copyFailed');
    }
    if (msg === lastCopyAnnouncement) msg += '\u00A0';
    lastCopyAnnouncement = msg;
    copyStatus = msg;
    copyTimer = setTimeout(() => {
      copyStatus = '';
    }, 2200);
  }

  function formatDate(ts: number): string {
    return new Date(ts).toLocaleString();
  }

  onMount(() => {
    if (dialogEl && !dialogEl.open) {
      dialogEl.showModal();
    }
    void loadShare();
    return () => {
      clearTimeout(copyTimer);
    };
  });
</script>

<dialog
  bind:this={dialogEl}
  class="share-dialog"
  aria-labelledby="share-dialog-title"
  onclose={() => {
    if (dialogEl) dialogEl.returnValue = '';
    onClose();
  }}
>
  <div class="dialog-header">
    <h1 id="share-dialog-title"><Icon name="share" size={16} /> <span>{t('share.title')}</span></h1>
    <button
      type="button"
      class="close-btn"
      aria-label={t('settings.close')}
      onclick={() => dialogEl?.close()}
    >
      ×
    </button>
  </div>

  <div class="dialog-body">
    <p class="note-label">{noteTitle || t('list.untitled')}</p>

    {#if !loggedIn}
      <div class="notice warn">{t('share.loginRequired')}</div>
    {:else}
      {#if e2eeStatus.enabled}
        <div class="notice warn"><Icon name="alert" size={14} /> <span>{t('share.e2eeWarning')}</span></div>
      {/if}

      {#if loading}
        <p class="muted">{t('share.loading')}</p>
      {:else if share}
        <div class="share-url-box">
          <input
            id="share-public-url"
            type="text"
            readonly
            value={publicUrl}
            aria-label={t('share.publicLink')}
          />
          <button
            type="button"
            class="btn-primary"
            onclick={() => void handleCopyUrl()}
          >
            {t('share.copyLink')}
          </button>
          <button
            type="button"
            class="btn-outline"
            onclick={() => void api.openExternalUrl(publicUrl)}
          >
            {t('share.openInBrowser')}
          </button>
        </div>
        <span class="copy-live" role="status">{copyStatus}</span>

        <div class="meta-line">
          <span>{t('share.updatedAt', { time: formatDate(share.updated) })}</span>
          {#if share.expires_at}
            <span>· {t('share.expiresAt', { time: formatDate(share.expires_at) })}</span>
          {:else}
            <span>· {t('share.expiryNever')}</span>
          {/if}
        </div>
      {/if}

      <label class="field">
        <span>{t('share.expiryLabel')}</span>
        <select bind:value={expiryChoice}>
          <option value="never">{t('share.expiryNever')}</option>
          <option value="1d">{t('share.expiry1d')}</option>
          <option value="7d">{t('share.expiry7d')}</option>
          <option value="30d">{t('share.expiry30d')}</option>
        </select>
      </label>

      {#if feedback}
        <div class={['feedback', { error: isError }]}>{feedback}</div>
      {/if}
    {/if}
  </div>

  <div class="dialog-footer">
    {#if loggedIn && share}
      <button
        type="button"
        class="btn-outline danger"
        disabled={busy}
        onclick={() => void handleUnshare()}
      >
        {t('share.revoke')}
      </button>
    {/if}
    <div class="footer-right">
      <button type="button" class="btn-outline" onclick={() => dialogEl?.close()}>
        {t('settings.close')}
      </button>
      {#if loggedIn}
        <button
          type="button"
          class="btn-primary"
          disabled={busy || loading}
          onclick={() => void handlePublish()}
        >
          {share ? t('share.refresh') : t('share.publish')}
        </button>
      {/if}
    </div>
  </div>
</dialog>

<style>
  dialog.share-dialog {
    padding: 0;
    width: 520px;
    max-width: 92vw;
    border: 1px solid var(--border);
    border-radius: 5px;
    background: var(--bg-app);
    color: var(--text-primary);
    box-shadow: var(--shadow-modal);
    overflow: hidden;
  }

  dialog.share-dialog:modal {
    overscroll-behavior: contain;
  }

  dialog.share-dialog::backdrop {
    background: rgba(0, 0, 0, 0.48);
    overflow: hidden;
    overscroll-behavior: contain;
  }

  .dialog-header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 14px 18px;
    border-bottom: 1px solid var(--border);
  }

  .dialog-header h1 {
    margin: 0;
    font-size: 15px;
    display: inline-flex;
    align-items: center;
    gap: 7px;
  }

  .close-btn {
    min-inline-size: 28px;
    min-block-size: 28px;
    font-size: 20px;
    color: var(--text-muted);
    border-radius: 6px;
  }

  .close-btn:hover {
    background: var(--bg-hover);
    color: var(--text-primary);
  }

  .dialog-body {
    padding: 16px 18px;
    display: flex;
    flex-direction: column;
    gap: 12px;
  }

  .note-label {
    margin: 0;
    font-weight: 600;
    font-size: 14px;
  }

  .notice {
    padding: 9px 11px;
    border-radius: 8px;
    font-size: 12.5px;
    line-height: 1.5;
  }

  .notice.warn {
    display: flex;
    align-items: flex-start;
    gap: 7px;
    background: var(--j-warn-bg);
    color: var(--j-warn-text);
  }

  .share-url-box {
    display: flex;
    gap: 6px;
    flex-wrap: wrap;
  }

  .share-url-box input {
    flex: 1;
    min-width: 180px;
    padding: 7px 10px;
    font-family: var(--font-mono);
    font-size: 12.5px;
  }

  .copy-live {
    min-height: 18px;
    font-size: 12px;
    color: var(--accent);
  }

  .meta-line {
    font-size: 12px;
    color: var(--text-muted);
    display: flex;
    gap: 6px;
    flex-wrap: wrap;
  }

  .field {
    display: flex;
    flex-direction: column;
    gap: 4px;
    font-size: 13px;
  }

  .field select {
    padding: 7px 10px;
  }

  .muted {
    margin: 0;
    font-size: 13px;
    color: var(--text-muted);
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

  .dialog-footer {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 8px;
    padding: 12px 18px;
    border-top: 1px solid var(--border);
  }

  .footer-right {
    display: flex;
    gap: 8px;
    margin-left: auto;
  }

  .btn-primary {
    padding: 6px 14px;
    border-radius: 3px;
    background: var(--j-bg-5);
    color: var(--j-color-5);
    font-size: 13px;
    font-weight: 500;
  }

  .btn-primary:hover:not(:disabled) {
    background: var(--j-bg-5-hover);
  }

  .btn-outline {
    padding: 6px 12px;
    border-radius: 3px;
    border: 1px solid var(--j-border-4);
    background: var(--j-bg-4);
    color: var(--j-color-4);
    font-size: 13px;
  }

  .btn-outline:hover {
    background: var(--j-hover-3-dim);
  }

  .btn-outline.danger {
    color: var(--j-danger);
    border-color: var(--j-danger);
  }
</style>
