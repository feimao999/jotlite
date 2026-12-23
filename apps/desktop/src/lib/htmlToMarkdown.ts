/**
 * Lightweight, zero-dependency HTML DOM -> GFM Markdown serializer for JotLite's WYSIWYG editor.
 * Preserves Joplin-style `:/<resourceId>` attachment links, task lists, tables, code blocks,
 * math spans, and headings with clean round-trippable output.
 */

function normalizeResourceUrl(url: string): string {
  const trimmed = url.trim();
  if (trimmed.startsWith('jot://')) {
    return `:/${trimmed.slice('jot://'.length)}`;
  }
  return trimmed;
}

function escapeInlineText(text: string): string {
  return text.replace(/\u00A0/g, ' ');
}

function serializeChildren(node: Node, listDepth = 0): string {
  let out = '';
  for (const child of Array.from(node.childNodes)) {
    out += serializeNode(child, listDepth);
  }
  return out;
}

function serializeInline(node: Node): string {
  if (node.nodeType === Node.TEXT_NODE) {
    return escapeInlineText(node.textContent ?? '');
  }
  if (node.nodeType !== Node.ELEMENT_NODE) return '';

  const el = node as HTMLElement;
  const tag = el.tagName.toLowerCase();

  // Preserve math spans rendered by comrak
  const mathStyle = el.getAttribute('data-math-style');
  if (mathStyle) {
    const raw = (el.textContent ?? '').trim();
    return mathStyle === 'display' ? `\n$$\n${raw}\n$$\n` : `$${raw}$`;
  }

  switch (tag) {
    case 'br':
      return '  \n';
    case 'strong':
    case 'b': {
      const inner = Array.from(el.childNodes).map(serializeInline).join('');
      return inner.trim() ? `**${inner}**` : '';
    }
    case 'em':
    case 'i': {
      const inner = Array.from(el.childNodes).map(serializeInline).join('');
      return inner.trim() ? `*${inner}*` : '';
    }
    case 'del':
    case 's':
    case 'strike': {
      const inner = Array.from(el.childNodes).map(serializeInline).join('');
      return inner.trim() ? `~~${inner}~~` : '';
    }
    case 'mark': {
      const inner = Array.from(el.childNodes).map(serializeInline).join('');
      return inner.trim() ? `==${inner}==` : '';
    }
    case 'ins':
    case 'u': {
      const inner = Array.from(el.childNodes).map(serializeInline).join('');
      return inner.trim() ? `++${inner}++` : '';
    }
    case 'sub': {
      const inner = Array.from(el.childNodes).map(serializeInline).join('');
      return inner.trim() ? `~${inner}~` : '';
    }
    case 'sup': {
      if (el.querySelector('a[data-footnote-ref]')) {
        return Array.from(el.childNodes).map(serializeInline).join('');
      }
      const inner = Array.from(el.childNodes).map(serializeInline).join('');
      return inner.trim() ? `^${inner}^` : '';
    }
    case 'code': {
      const raw = el.textContent ?? '';
      if (raw.includes('`')) {
        return `\`\` ${raw} \`\``;
      }
      return `\`${raw}\``;
    }
    case 'a': {
      const href = normalizeResourceUrl(
        el.getAttribute('data-jot-href') ?? el.getAttribute('href') ?? '',
      );
      const label = Array.from(el.childNodes).map(serializeInline).join('').trim() || href;
      return href ? `[${label}](${href})` : label;
    }
    case 'img': {
      const src = normalizeResourceUrl(
        el.getAttribute('data-jot-src') ?? el.getAttribute('src') ?? '',
      );
      const alt = el.getAttribute('alt') ?? '';
      return src ? `![${alt}](${src})` : '';
    }
    case 'input':
      return '';
    default:
      return Array.from(el.childNodes).map(serializeInline).join('');
  }
}

function serializeTable(table: HTMLElement): string {
  const rows = Array.from(table.querySelectorAll('tr'));
  if (rows.length === 0) return '';

  const matrix = rows.map((tr) =>
    Array.from(tr.children)
      .filter((c) => c.tagName === 'TH' || c.tagName === 'TD')
      .map((cell) =>
        Array.from(cell.childNodes)
          .map(serializeInline)
          .join('')
          .replace(/\r?\n+/g, ' ')
          .replace(/\|/g, '\\|')
          .trim(),
      ),
  );

  const colCount = Math.max(...matrix.map((r) => r.length), 1);
  const padRow = (r: string[]) => {
    const padded = [...r];
    while (padded.length < colCount) padded.push('');
    return `| ${padded.join(' | ')} |`;
  };

  const header = padRow(matrix[0] ?? []);
  const sep = `| ${Array(colCount).fill('---').join(' | ')} |`;
  const body = matrix.slice(1).map(padRow);
  return `\n${[header, sep, ...body].join('\n')}\n\n`;
}

function serializeList(listEl: HTMLElement, ordered: boolean, depth: number): string {
  const indent = '  '.repeat(depth);
  let index = Number(listEl.getAttribute('start')) || 1;
  const lines: string[] = [];

  for (const child of Array.from(listEl.children)) {
    if (child.tagName !== 'LI') continue;
    const li = child as HTMLElement;

    const checkbox = li.querySelector(':scope > input[type="checkbox"]') as HTMLInputElement | null;
    const prefix = ordered
      ? `${index++}. `
      : checkbox
        ? checkbox.checked
          ? '- [x] '
          : '- [ ] '
        : '- ';

    let itemText = '';
    const nestedLists: string[] = [];

    for (const node of Array.from(li.childNodes)) {
      if (node.nodeType === Node.ELEMENT_NODE) {
        const el = node as HTMLElement;
        const tag = el.tagName.toLowerCase();
        if (tag === 'input' && (el as HTMLInputElement).type === 'checkbox') {
          continue;
        }
        if (tag === 'ul') {
          nestedLists.push(serializeList(el, false, depth + 1));
          continue;
        }
        if (tag === 'ol') {
          nestedLists.push(serializeList(el, true, depth + 1));
          continue;
        }
        if (tag === 'p') {
          const text = Array.from(el.childNodes).map(serializeInline).join('').trim();
          if (text) itemText += (itemText ? '\n' + indent + '  ' : '') + text;
          continue;
        }
      }
      itemText += serializeInline(node);
    }

    lines.push(`${indent}${prefix}${itemText.trim()}`);
    for (const sub of nestedLists) {
      if (sub.trim()) lines.push(sub.replace(/\n+$/, ''));
    }
  }

  return (depth === 0 ? '\n' : '') + lines.join('\n') + (depth === 0 ? '\n\n' : '\n');
}

function serializeNode(node: Node, listDepth = 0): string {
  if (node.nodeType === Node.TEXT_NODE) {
    const txt = escapeInlineText(node.textContent ?? '');
    return txt;
  }
  if (node.nodeType !== Node.ELEMENT_NODE) return '';

  const el = node as HTMLElement;
  const tag = el.tagName.toLowerCase();

  switch (tag) {
    case 'h1':
    case 'h2':
    case 'h3':
    case 'h4':
    case 'h5':
    case 'h6': {
      const level = Number(tag[1]);
      const text = Array.from(el.childNodes).map(serializeInline).join('').trim();
      return text ? `${'#'.repeat(level)} ${text}\n\n` : '';
    }
    case 'p': {
      const inner = Array.from(el.childNodes).map(serializeInline).join('').trim();
      return inner ? `${inner}\n\n` : '';
    }
    case 'div': {
      // Browsers often insert <div> on Enter in contenteditable
      const hasBlockChild = Array.from(el.children).some((c) =>
        ['P', 'DIV', 'H1', 'H2', 'H3', 'H4', 'H5', 'H6', 'UL', 'OL', 'PRE', 'BLOCKQUOTE', 'TABLE', 'HR'].includes(
          c.tagName,
        ),
      );
      if (hasBlockChild) {
        return serializeChildren(el, listDepth);
      }
      const inner = Array.from(el.childNodes).map(serializeInline).join('').trim();
      return inner ? `${inner}\n\n` : '';
    }
    case 'pre': {
      const codeEl = el.querySelector('code');
      const classAttr = codeEl?.getAttribute('class') ?? el.getAttribute('class') ?? '';
      const langMatch = classAttr.match(/language-([a-zA-Z0-9_+-]+)/);
      const lang = langMatch ? langMatch[1] : (el.getAttribute('lang') ?? '');
      const raw = (codeEl ? codeEl.textContent : el.textContent) ?? '';
      const clean = raw.replace(/\n$/, '');
      return `\`\`\`${lang}\n${clean}\n\`\`\`\n\n`;
    }
    case 'blockquote': {
      const inner = serializeChildren(el, listDepth).trim();
      if (!inner) return '';
      const quoted = inner
        .split('\n')
        .map((line) => (line.trim() ? `> ${line}` : '>'))
        .join('\n');
      return `${quoted}\n\n`;
    }
    case 'ul':
      return serializeList(el, false, listDepth);
    case 'ol':
      return serializeList(el, true, listDepth);
    case 'nav':
      if (el.classList.contains('table-of-contents')) {
        return `[toc]\n\n`;
      }
      return serializeChildren(el, listDepth);
    case 'hr':
      return `---\n\n`;
    case 'table':
      return serializeTable(el);
    case 'br':
      return '\n';
    default:
      return serializeInline(el);
  }
}

export function domToMarkdown(root: HTMLElement): string {
  const raw = serializeChildren(root, 0);
  return raw
    .replace(/\r\n/g, '\n')
    .replace(/\n{3,}/g, '\n\n')
    .trimEnd();
}
