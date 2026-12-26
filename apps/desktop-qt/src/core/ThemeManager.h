#pragma once

#include <QColor>
#include <QFont>
#include <QString>
#include <QStringList>

struct ThemePalette {
    QString id;
    bool isDark = false;
    QString bg;               // Joplin Scheme 1: backgroundColor
    QString bgPanel;          // Joplin Scheme 3: backgroundColor3 (NoteList / secondary)
    QString bgHeader;         // Joplin headerBackgroundColor (MenuBar)
    QString bgSidebar;        // Joplin Scheme 2: backgroundColor2
    QString bgSidebarHover;   // Joplin backgroundColorHover2
    QString bgSidebarActive;  // Joplin selectedColor2
    QString bgInput;          // Input fill
    QString bgHover;          // Hover surface (Scheme 3 hover dim)
    QString bgSelected;       // Joplin selectedColor (NoteList active row unfocused)
    QString bgSelectedFocused;// Joplin backgroundColorHover3 (NoteList active row focused, #cbdaf1 in Light)
    QString bgCode;           // Joplin codeBackgroundColor
    QString borderCode;       // Joplin codeBorderColor
    QString fg;               // Joplin Scheme 1: color
    QString fgMuted;          // Joplin colorFaded / color3
    QString fgIcon;           // Joplin iconColor (~80% alpha of fg)
    QString fgSidebar;        // Joplin color2
    QString fgSidebarMuted;   // Joplin colorFaded2
    QString border;           // Joplin dividerColor
    QString borderSubtle;     // Subtle list divider
    QString borderBtn;        // Secondary button border (borderColor4)
    QString accent;           // Joplin color4 / backgroundColor5 (#2d5be5)
    QString accentHover;      // Joplin backgroundColorHover5
    QString accentDim;        // Joplin backgroundColor4Dimmed (#e3eaff)
    QString accentFg;         // Joplin color5 (#ffffff)
    QString danger;           // Joplin destructiveColor
    QString warning;          // Warning badge
    QString success;          // Success indicator
    QString markBg;           // Joplin searchMarkerBackgroundColor / highlight
    QString markFg;           // Highlight text color
};

class ThemeManager {
public:
    static QString resolveThemeId(const QString &configuredTheme, const QString &preferredDark = QStringLiteral("dark"));
    static ThemePalette paletteFor(const QString &themeId);
    static QStringList allThemeIds();
    static QString displayName(const QString &themeId);

    static void registerBundledFonts();
    static QFont editorFont(const QString &customFamily = QString(), int fontSizePx = 15);
    static QFont markdownCodeFont(const QString &customFamily = QString(), int fontSizePx = 15);

    static QString buildAppStyleSheet(
        const ThemePalette &p,
        int baseFontPx = 12,
        const QString &customChromeCss = QString(),
        int editorFontPx = 14
    );

    static QString buildDocumentCss(
        const ThemePalette &p,
        int editorFontPx = 14,
        const QString &customStyleCss = QString(),
        const QString &customFamily = QString()
    );
};
