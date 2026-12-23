/** Customizable Joplin-compatible Keyboard Shortcuts registry & matcher. */

export interface KeymapActionDef {
  id: string;
  labelKey: string;
  category: 'file' | 'edit' | 'view' | 'note' | 'tools';
  defaultAccelerator: string;
}

export const KEYMAP_ACTIONS: KeymapActionDef[] = [
  { id: 'newNote', labelKey: 'list.newNote', category: 'file', defaultAccelerator: 'Ctrl+N' },
  { id: 'newTodo', labelKey: 'list.newTodoShort', category: 'file', defaultAccelerator: 'Ctrl+T' },
  { id: 'newNotebook', labelKey: 'sidebar.newNotebook', category: 'file', defaultAccelerator: 'Ctrl+Shift+N' },
  { id: 'syncNow', labelKey: 'sidebar.sync', category: 'file', defaultAccelerator: 'Ctrl+Shift+S' },
  { id: 'printPdf', labelKey: 'menu.printPdf', category: 'file', defaultAccelerator: 'Ctrl+P' },

  { id: 'findInNote', labelKey: 'editor.findInNote', category: 'edit', defaultAccelerator: 'Ctrl+F' },
  { id: 'replaceInNote', labelKey: 'editor.replaceInNote', category: 'edit', defaultAccelerator: 'Ctrl+H' },
  { id: 'searchAllNotes', labelKey: 'menu.searchAllNotes', category: 'edit', defaultAccelerator: 'F6' },
  { id: 'bold', labelKey: 'wysiwyg.bold', category: 'edit', defaultAccelerator: 'Ctrl+B' },
  { id: 'italic', labelKey: 'wysiwyg.italic', category: 'edit', defaultAccelerator: 'Ctrl+I' },
  { id: 'underline', labelKey: 'editor.underline', category: 'edit', defaultAccelerator: 'Ctrl+U' },
  { id: 'link', labelKey: 'wysiwyg.link', category: 'edit', defaultAccelerator: 'Ctrl+K' },

  { id: 'toggleSidebar', labelKey: 'menu.toggleSidebar', category: 'view', defaultAccelerator: 'F10' },
  { id: 'toggleNoteList', labelKey: 'menu.toggleNoteList', category: 'view', defaultAccelerator: 'F11' },
  { id: 'cycleLayout', labelKey: 'menu.toggleEditorLayout', category: 'view', defaultAccelerator: 'Ctrl+L' },

  { id: 'externalEditor', labelKey: 'editor.externalEditor', category: 'note', defaultAccelerator: 'Ctrl+E' },
  { id: 'noteProperties', labelKey: 'properties.title', category: 'note', defaultAccelerator: 'Ctrl+Shift+I' },
  { id: 'noteHistory', labelKey: 'editor.history', category: 'note', defaultAccelerator: '' },
  { id: 'shareNote', labelKey: 'editor.share', category: 'note', defaultAccelerator: '' },

  { id: 'openSettings', labelKey: 'menu.options', category: 'tools', defaultAccelerator: 'Ctrl+,' },
  { id: 'openAttachments', labelKey: 'menu.attachments', category: 'tools', defaultAccelerator: '' },
  { id: 'openSyncStatus', labelKey: 'menu.syncStatus', category: 'tools', defaultAccelerator: '' },
];

export function getEffectiveAccelerator(
  actionId: string,
  customKeymaps?: Record<string, string>,
): string {
  if (customKeymaps && Object.prototype.hasOwnProperty.call(customKeymaps, actionId)) {
    return customKeymaps[actionId] ?? '';
  }
  const def = KEYMAP_ACTIONS.find((a) => a.id === actionId);
  return def?.defaultAccelerator ?? '';
}

export function normalizeAccelerator(raw: string): string {
  const parts = raw
    .split('+')
    .map((p) => p.trim())
    .filter(Boolean);
  if (parts.length === 0) return '';
  let ctrl = false;
  let alt = false;
  let shift = false;
  let key = '';
  for (const part of parts) {
    const low = part.toLowerCase();
    if (low === 'ctrl' || low === 'control' || low === 'cmd' || low === 'meta' || low === 'mod') {
      ctrl = true;
    } else if (low === 'alt' || low === 'option') {
      alt = true;
    } else if (low === 'shift') {
      shift = true;
    } else {
      key = part.length === 1 ? part.toUpperCase() : part;
    }
  }
  if (!key) return '';
  const out: string[] = [];
  if (ctrl) out.push('Ctrl');
  if (alt) out.push('Alt');
  if (shift) out.push('Shift');
  out.push(key);
  return out.join('+');
}

export function keyboardEventToAccelerator(e: KeyboardEvent): string | null {
  const key = e.key;
  if (['Control', 'Shift', 'Alt', 'Meta', 'OS'].includes(key)) {
    return null;
  }
  const parts: string[] = [];
  if (e.ctrlKey || e.metaKey) parts.push('Ctrl');
  if (e.altKey) parts.push('Alt');
  if (e.shiftKey) parts.push('Shift');

  let normalizedKey = key;
  if (key === ' ') normalizedKey = 'Space';
  else if (key.length === 1) normalizedKey = key.toUpperCase();
  parts.push(normalizedKey);
  return parts.join('+');
}

export function matchesAccelerator(e: KeyboardEvent, accel: string): boolean {
  const norm = normalizeAccelerator(accel);
  if (!norm) return false;
  const parts = norm.split('+');
  const key = parts[parts.length - 1];
  const needCtrl = parts.includes('Ctrl');
  const needAlt = parts.includes('Alt');
  const needShift = parts.includes('Shift');

  if ((e.ctrlKey || e.metaKey) !== needCtrl) return false;
  if (e.altKey !== needAlt) return false;
  if (e.shiftKey !== needShift) return false;

  const evKey = e.key === ' ' ? 'Space' : e.key.length === 1 ? e.key.toUpperCase() : e.key;
  return evKey.toLowerCase() === key.toLowerCase();
}

export function findShortcutConflict(
  actionId: string,
  candidate: string,
  customKeymaps?: Record<string, string>,
): KeymapActionDef | null {
  const norm = normalizeAccelerator(candidate);
  if (!norm) return null;
  for (const def of KEYMAP_ACTIONS) {
    if (def.id === actionId) continue;
    const other = normalizeAccelerator(getEffectiveAccelerator(def.id, customKeymaps));
    if (other && other === norm) return def;
  }
  return null;
}
