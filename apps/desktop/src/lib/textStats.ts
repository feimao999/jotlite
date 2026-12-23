export interface TextStats {
  words: number;
  charsWithSpaces: number;
  charsNoSpaces: number;
  lines: number;
  readingMinutes: number;
}

/**
 * Computes CJK-aware word count, character counts, line count, and reading time.
 * CJK ideographs count as 1 word each; Latin/numeric sequences count as 1 word each.
 */
export function computeTextStats(text: string): TextStats {
  if (!text) {
    return {
      words: 0,
      charsWithSpaces: 0,
      charsNoSpaces: 0,
      lines: 0,
      readingMinutes: 0,
    };
  }

  const charsWithSpaces = text.length;
  const charsNoSpaces = text.replace(/\s+/g, '').length;
  const lines = text.split(/\r?\n/).length;

  // Strip common Markdown syntax tokens before counting words for better accuracy
  const cleaned = text
    .replace(/```[\s\S]*?```/g, (m) => m.replace(/```[a-zA-Z0-9_+-]*/g, ''))
    .replace(/!\[([^\]]*)\]\([^)]*\)/g, '$1')
    .replace(/\[([^\]]*)\]\([^)]*\)/g, '$1')
    .replace(/[#>*`~=_+-]/g, ' ');

  const cjkMatches = cleaned.match(/[\u4E00-\u9FFF\u3400-\u4DBF\u3040-\u30FF\uAC00-\uD7AF]/g);
  const cjkCount = cjkMatches ? cjkMatches.length : 0;

  const nonCjk = cleaned.replace(/[\u4E00-\u9FFF\u3400-\u4DBF\u3040-\u30FF\uAC00-\uD7AF]/g, ' ');
  const latinMatches = nonCjk.match(/[A-Za-z0-9_]+(?:['’-][A-Za-z0-9_]+)*/g);
  const latinCount = latinMatches ? latinMatches.length : 0;

  const words = cjkCount + latinCount;
  // ~300 CJK chars/min or ~220 English words/min
  const rawMinutes = cjkCount / 300 + latinCount / 220;
  const readingMinutes = words === 0 ? 0 : Math.max(1, Math.ceil(rawMinutes));

  return {
    words,
    charsWithSpaces,
    charsNoSpaces,
    lines,
    readingMinutes,
  };
}
