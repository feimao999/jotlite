#pragma once

#include <QCollator>
#include <QLocale>
#include <QString>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "core/I18n.h"

namespace JoplinSort {

inline bool isChineseLocale() {
    return I18n::instance().locale().startsWith(QStringLiteral("zh"), Qt::CaseInsensitive);
}

inline QCollator makeCollator() {
    const QLocale qLoc = isChineseLocale()
        ? QLocale(QLocale::Chinese, QLocale::China)
        : QLocale::system();
    QCollator collator(qLoc);
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    return collator;
}

inline bool isCjkIdeograph(QChar ch) {
    const ushort u = ch.unicode();
    return (u >= 0x4E00 && u <= 0x9FFF) ||
           (u >= 0x3400 && u <= 0x4DBF) ||
           (u >= 0xF900 && u <= 0xFAFF);
}

inline bool isAsciiLatin(QChar ch) {
    const ushort u = ch.unicode();
    return (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z');
}

// Exact Chromium/Electron ICU `Intl.Collator('zh-CN', { numeric: true, sensitivity: 'accent' })`:
// On Windows, Qt's Win32 QCollator puts Latin before CJK, whereas Electron/ICU zh-CN puts CJK
// (sorted by Pinyin) BEFORE Latin letters at any first differing non-numeric character
// (e.g. `电脑 < 我的笔记 < Project`, `笔记 < Plan 预案2 < Plan A`).
inline int compareNatural(const QString &a, const QString &b, const QCollator &collator, bool cjkBeforeLatin = isChineseLocale()) {
    if (cjkBeforeLatin) {
        const qsizetype n = qMin(a.size(), b.size());
        qsizetype i = 0;
        while (i < n && a[i].toLower() == b[i].toLower()) {
            ++i;
        }
        if (i < n) {
            const bool inDigitRun = (i > 0 && a[i - 1].isDigit()) || a[i].isDigit() || b[i].isDigit();
            if (!inDigitRun) {
                const bool aCjk = isCjkIdeograph(a[i]);
                const bool bCjk = isCjkIdeograph(b[i]);
                const bool aLat = isAsciiLatin(a[i]);
                const bool bLat = isAsciiLatin(b[i]);
                if (aCjk && bLat) return -1;
                if (aLat && bCjk) return 1;
            }
        }
    }
#ifdef Q_OS_WIN
    // Qt 6 on Windows (built without ICU) ignores non-system locales in QCollator and falls
    // back to the OS default locale, breaking Chinese Pinyin order on en-US Windows machines.
    // Call Win32 CompareStringEx("zh-CN") directly so Pinyin + natural numeric order works
    // identically regardless of the host Windows UI language.
    if (cjkBeforeLatin) {
        const int r = ::CompareStringEx(
            L"zh-CN",
            NORM_IGNORECASE | SORT_DIGITSASNUMBERS,
            reinterpret_cast<LPCWCH>(a.utf16()),
            static_cast<int>(a.size()),
            reinterpret_cast<LPCWCH>(b.utf16()),
            static_cast<int>(b.size()),
            nullptr,
            nullptr,
            0);
        if (r != 0) {
            return r - CSTR_EQUAL;
        }
    }
#endif
    return collator.compare(a, b);
}

} // namespace JoplinSort
