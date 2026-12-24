#pragma once

#include <QColor>
#include <QString>
#include <QStringList>

struct ThemePalette {
    QString id;
    bool isDark = false;
    QString bg;
    QString bgPanel;
    QString bgSidebar;
    QString bgSidebarHover;
    QString bgSidebarActive;
    QString bgInput;
    QString bgHover;
    QString bgSelected;
    QString bgCode;
    QString fg;
    QString fgMuted;
    QString fgSidebar;
    QString fgSidebarMuted;
    QString border;
    QString borderSubtle;
    QString accent;
    QString accentHover;
    QString accentFg;
    QString danger;
    QString warning;
    QString success;
    QString markBg;
    QString markFg;
};

class ThemeManager {
public:
    static QString resolveThemeId(const QString &configuredTheme, const QString &preferredDark = QStringLiteral("dark"));
    static ThemePalette paletteFor(const QString &themeId);
    static QStringList allThemeIds();
    static QString displayName(const QString &themeId);

    // Builds the full Qt QSS stylesheet for the application (matching Joplin Desktop aesthetics).
    static QString buildAppStyleSheet(
        const ThemePalette &p,
        int baseFontPx = 13,
        const QString &customChromeCss = QString()
    );

    // Builds the HTML CSS embedded in QTextDocument for Markdown preview & WYSIWYG editing.
    static QString buildDocumentCss(
        const ThemePalette &p,
        int editorFontPx = 14,
        const QString &customStyleCss = QString()
    );
};
