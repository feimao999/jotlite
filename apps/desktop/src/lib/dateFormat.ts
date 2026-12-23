/** Joplin-compatible 9 date formats + 3 time formats */

export const DATE_FORMATS = [
  'YYYY-MM-DD',
  'DD/MM/YYYY',
  'MM/DD/YYYY',
  'YYYY/MM/DD',
  'YYYY.MM.DD',
  'DD.MM.YYYY',
  'DD/MM/YY',
  'MM/DD/YY',
  'YYMMDD',
] as const;

export const TIME_FORMATS = ['HH:mm', 'h:mm A', 'HH.mm'] as const;

function pad2(n: number): string {
  return String(n).padStart(2, '0');
}

export function formatDate(ms: number, pattern = 'YYYY-MM-DD'): string {
  const d = new Date(ms);
  const yyyy = String(d.getFullYear());
  const yy = yyyy.slice(-2);
  const mm = pad2(d.getMonth() + 1);
  const dd = pad2(d.getDate());

  switch (pattern) {
    case 'DD/MM/YYYY':
      return `${dd}/${mm}/${yyyy}`;
    case 'DD/MM/YY':
      return `${dd}/${mm}/${yy}`;
    case 'MM/DD/YYYY':
      return `${mm}/${dd}/${yyyy}`;
    case 'MM/DD/YY':
      return `${mm}/${dd}/${yy}`;
    case 'DD.MM.YYYY':
      return `${dd}.${mm}.${yyyy}`;
    case 'YYYY.MM.DD':
      return `${yyyy}.${mm}.${dd}`;
    case 'YYMMDD':
      return `${yy}${mm}${dd}`;
    case 'YYYY/MM/DD':
      return `${yyyy}/${mm}/${dd}`;
    case 'YYYY-MM-DD':
    default:
      return `${yyyy}-${mm}-${dd}`;
  }
}

export function formatTime(ms: number, pattern = 'HH:mm'): string {
  const d = new Date(ms);
  const h24 = d.getHours();
  const min = pad2(d.getMinutes());

  switch (pattern) {
    case 'h:mm A': {
      const ampm = h24 >= 12 ? 'PM' : 'AM';
      const h12 = h24 % 12 === 0 ? 12 : h24 % 12;
      return `${h12}:${min} ${ampm}`;
    }
    case 'HH.mm':
      return `${pad2(h24)}.${min}`;
    case 'HH:mm':
    default:
      return `${pad2(h24)}:${min}`;
  }
}

export function formatDateTime(
  ms: number,
  datePattern = 'YYYY-MM-DD',
  timePattern = 'HH:mm',
): string {
  return `${formatDate(ms, datePattern)} ${formatTime(ms, timePattern)}`;
}

export function formatBytes(bytes: number): string {
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`;
  if (bytes < 1024 * 1024 * 1024) return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
  return `${(bytes / (1024 * 1024 * 1024)).toFixed(2)} GB`;
}
