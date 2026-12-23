import zhCN from './zh-CN.json';
import enUS from './en-US.json';

export type LocaleCode = 'zh-CN' | 'en-US';

const dicts: Record<LocaleCode, Record<string, string>> = {
  'zh-CN': zhCN,
  'en-US': enUS,
};

export function translate(
  locale: string,
  key: string,
  vars?: Record<string, string | number>,
): string {
  const dict = dicts[(locale as LocaleCode) in dicts ? (locale as LocaleCode) : 'zh-CN'];
  let text = dict[key] ?? zhCN[key as keyof typeof zhCN] ?? key;
  if (vars) {
    for (const [k, v] of Object.entries(vars)) {
      text = text.replaceAll(`{${k}}`, String(v));
    }
  }
  return text;
}
