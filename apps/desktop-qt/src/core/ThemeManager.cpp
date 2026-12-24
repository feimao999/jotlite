#include "ThemeManager.h"

#include <QApplication>
#include <QStyleHints>

QString ThemeManager::resolveThemeId(const QString &configuredTheme, const QString &preferredDark) {
    const QString t = configuredTheme.trimmed().toLower();
    if (t.isEmpty() || t == QStringLiteral("system")) {
        bool systemDark = false;
        if (auto *hints = QGuiApplication::styleHints()) {
            systemDark = (hints->colorScheme() == Qt::ColorScheme::Dark);
        }
        if (systemDark) {
            return preferredDark.isEmpty() ? QStringLiteral("dark") : preferredDark;
        }
        return QStringLiteral("light");
    }
    return t;
}

QStringList ThemeManager::allThemeIds() {
    return {
        QStringLiteral("system"),
        QStringLiteral("light"),
        QStringLiteral("dark"),
        QStringLiteral("dracula"),
        QStringLiteral("solarized-light"),
        QStringLiteral("solarized-dark"),
        QStringLiteral("nord"),
        QStringLiteral("aritim-dark"),
        QStringLiteral("oled-dark"),
    };
}

QString ThemeManager::displayName(const QString &themeId) {
    if (themeId == QStringLiteral("system")) return QStringLiteral("跟随系统");
    if (themeId == QStringLiteral("light")) return QStringLiteral("浅色 (Light)");
    if (themeId == QStringLiteral("dark")) return QStringLiteral("深色 (Dark)");
    if (themeId == QStringLiteral("dracula")) return QStringLiteral("Dracula");
    if (themeId == QStringLiteral("solarized-light")) return QStringLiteral("Solarized Light");
    if (themeId == QStringLiteral("solarized-dark")) return QStringLiteral("Solarized Dark");
    if (themeId == QStringLiteral("nord")) return QStringLiteral("Nord");
    if (themeId == QStringLiteral("aritim-dark")) return QStringLiteral("Aritim Dark");
    if (themeId == QStringLiteral("oled-dark")) return QStringLiteral("OLED Dark");
    return themeId;
}

ThemePalette ThemeManager::paletteFor(const QString &themeId) {
    const QString id = themeId.trimmed().toLower();
    if (id == QStringLiteral("dark")) {
        return {
            id, true,
            "#1d2024", "#252930", "#181a1f", "#262b33", "#2c3442",
            "#22262c", "#2b3038", "#2d3748", "#272c34",
            "#dddddd", "#9aa3b2", "#d8dee9", "#8c96a8",
            "#343a44", "#2a2f38", "#3b82f6", "#2563eb", "#ffffff",
            "#f87171", "#fbbf24", "#4ade80", "#5c4d1a", "#fef08a"
        };
    }
    if (id == QStringLiteral("dracula")) {
        return {
            id, true,
            "#282a36", "#21222c", "#1e1f29", "#303344", "#44475a",
            "#21222c", "#343746", "#44475a", "#343746",
            "#f8f8f2", "#9aa2c4", "#f8f8f2", "#8e96b8",
            "#44475a", "#343746", "#bd93f9", "#a97af7", "#1e1f29",
            "#ff5555", "#ffb86c", "#50fa7b", "#614d1d", "#f1fa8c"
        };
    }
    if (id == QStringLiteral("solarized-light")) {
        return {
            id, false,
            "#fdf6e3", "#eee8d5", "#073642", "#0c4554", "#115669",
            "#fdf6e3", "#e6dfcc", "#dcd5c1", "#eee8d5",
            "#586e75", "#839496", "#eee8d5", "#93a1a1",
            "#d5ccb4", "#e3dcc6", "#268bd2", "#1e75b5", "#ffffff",
            "#dc322f", "#b58900", "#859900", "#f4e3a3", "#586e75"
        };
    }
    if (id == QStringLiteral("solarized-dark")) {
        return {
            id, true,
            "#002b36", "#073642", "#00212b", "#093a47", "#0d4c5c",
            "#073642", "#0a4250", "#104c5b", "#073642",
            "#93a1a1", "#657b83", "#eee8d5", "#839496",
            "#154653", "#0b3844", "#268bd2", "#2aa198", "#fdf6e3",
            "#dc322f", "#b58900", "#859900", "#4f4818", "#fdf6e3"
        };
    }
    if (id == QStringLiteral("nord")) {
        return {
            id, true,
            "#2e3440", "#3b4252", "#272c36", "#353c4a", "#434c5e",
            "#343b49", "#3e4656", "#434c5e", "#3b4252",
            "#eceff4", "#a5b1c5", "#eceff4", "#9aa5b8",
            "#4c566a", "#3b4252", "#88c0d0", "#81a1c1", "#2e3440",
            "#bf616a", "#ebcb8b", "#a3be8c", "#595035", "#ebcb8b"
        };
    }
    if (id == QStringLiteral("aritim-dark")) {
        return {
            id, true,
            "#10151a", "#161c23", "#0c1014", "#1b232b", "#1e2e3a",
            "#141a20", "#1d2630", "#1f3240", "#19222b",
            "#d3dae3", "#8896a5", "#d3dae3", "#7c8a99",
            "#25313d", "#1b242d", "#26a69a", "#1f8f84", "#ffffff",
            "#ef5350", "#ffca28", "#66bb6a", "#4f471c", "#ffe082"
        };
    }
    if (id == QStringLiteral("oled-dark")) {
        return {
            id, true,
            "#000000", "#0a0a0a", "#000000", "#141414", "#1e2633",
            "#0d0d0d", "#161616", "#1c2536", "#121212",
            "#e5e7eb", "#8b949e", "#e5e7eb", "#7d8590",
            "#262626", "#1a1a1a", "#3b82f6", "#2563eb", "#ffffff",
            "#f87171", "#fbbf24", "#4ade80", "#524414", "#fef08a"
        };
    }
    // Authentic Joplin Light default
    return {
        QStringLiteral("light"), false,
        "#ffffff", "#f4f5f6", "#313640", "#3d4350", "#131313",
        "#ffffff", "#edf0f3", "#e5e5e5", "#f3f4f6",
        "#32373f", "#737a86", "#d4d8e0", "#959ca8",
        "#dddddd", "#ececec", "#2d6bdf", "#2159c4", "#ffffff",
        "#cf3f3f", "#c97a16", "#2a8a4b", "#fff3a3", "#222222"
    };
}

QString ThemeManager::buildAppStyleSheet(
    const ThemePalette &p,
    int baseFontPx,
    const QString &customChromeCss
) {
    QString qss = QStringLiteral(R"(
* {
    font-family: "Roboto", "Microsoft YaHei UI", "Segoe UI", "Noto Sans CJK SC", sans-serif;
    font-size: %1px;
}
QMainWindow, QDialog {
    background-color: %2;
    color: %3;
}
QMenuBar {
    background-color: %4;
    color: %3;
    border-bottom: 1px solid %5;
    padding: 0px 4px;
    font-size: 12px;
}
QMenuBar::item {
    padding: 3px 7px;
    background: transparent;
    border-radius: 3px;
}
QMenuBar::item:selected {
    background-color: %6;
}
QMenu {
    background-color: %2;
    color: %3;
    border: 1px solid %5;
    padding: 4px 0px;
}
QMenu::item {
    padding: 5px 22px 5px 14px;
}
QMenu::item:selected {
    background-color: %7;
    color: %8;
}
QMenu::separator {
    height: 1px;
    background: %9;
    margin: 4px 8px;
}
QSplitter::handle {
    background-color: %5;
    width: 1px;
    height: 1px;
}
QSplitter::handle:hover {
    background-color: %7;
}
/* Sidebar */
#SidebarWidget {
    background-color: %10;
    color: %11;
}
#SidebarWidget QLabel {
    color: %11;
    background: transparent;
}
#SidebarWidget QPushButton {
    background: transparent;
    color: %11;
    border: none;
    text-align: left;
    padding: 5px 10px;
    border-radius: 3px;
    font-size: 12px;
}
#SidebarWidget QPushButton:hover {
    background-color: %12;
}
#SidebarWidget QPushButton[active="true"] {
    background-color: %13;
    color: #ffffff;
}
#SidebarWidget QTreeWidget {
    background-color: %10;
    color: %11;
    border: none;
    outline: none;
    font-size: 12px;
}
#SidebarWidget QTreeWidget::item {
    height: 26px;
    padding: 0px 6px;
    border-radius: 3px;
}
#SidebarWidget QTreeWidget::item:hover {
    background-color: %12;
}
#SidebarWidget QTreeWidget::item:selected {
    background-color: %13;
    color: #ffffff;
}
#SidebarSyncBtn {
    background-color: transparent;
    border: 1px solid %14;
    color: %11;
    border-radius: 3px;
    padding: 5px 10px;
    text-align: center;
}
#SidebarSyncBtn:hover {
    background-color: %12;
}
/* NoteList */
#NoteListWidget {
    background-color: %4;
    border-right: 1px solid %5;
}
#NoteListWidget QListView {
    background-color: %4;
    border: none;
    outline: none;
}
#NewNoteBtn {
    background-color: %7;
    color: %8;
    border: 1px solid %7;
    border-radius: 3px;
    height: 25px;
    padding: 0px 8px;
    font-size: 12px;
}
#NewNoteBtn:hover {
    background-color: %15;
}
#NewTodoBtn {
    background-color: %2;
    color: %7;
    border: 1px solid %5;
    border-radius: 3px;
    height: 25px;
    padding: 0px 8px;
    font-size: 12px;
}
#NewTodoBtn:hover {
    background-color: %6;
}
#SearchInput {
    background-color: %16;
    color: %3;
    border: 1px solid %5;
    border-radius: 3px;
    height: 25px;
    padding: 0px 8px;
    font-size: 12px;
}
#SearchInput:focus {
    border-color: %7;
}
QToolButton, QPushButton.iconBtn {
    background: transparent;
    color: %3;
    border: 1px solid transparent;
    border-radius: 3px;
    padding: 3px 6px;
}
QToolButton:hover, QPushButton.iconBtn:hover {
    background-color: %6;
}
QToolButton:checked, QPushButton.iconBtn:checked {
    background-color: %17;
    border-color: %5;
}
/* Editor */
#NoteTitleEdit {
    background: transparent;
    color: %3;
    border: none;
    font-size: 16px;
    font-weight: 600;
    padding: 2px 4px;
}
#EditorHeaderBar {
    background-color: %2;
    border-bottom: 1px solid %9;
}
#EditorToolbar {
    background-color: %4;
    border-bottom: 1px solid %5;
}
#TagStatusBar {
    background-color: %4;
    border-top: 1px solid %5;
    color: %14;
    font-size: 12px;
}
QPlainTextEdit, QTextEdit, QTextBrowser {
    background-color: %2;
    color: %3;
    border: none;
    selection-background-color: %7;
    selection-color: %8;
}
QLineEdit, QComboBox, QSpinBox {
    background-color: %16;
    color: %3;
    border: 1px solid %5;
    border-radius: 3px;
    padding: 4px 7px;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus {
    border-color: %7;
}
QPushButton {
    background-color: %4;
    color: %3;
    border: 1px solid %5;
    border-radius: 3px;
    padding: 5px 12px;
}
QPushButton:hover {
    background-color: %6;
}
QPushButton[primary="true"] {
    background-color: %7;
    color: %8;
    border-color: %7;
}
QPushButton[primary="true"]:hover {
    background-color: %15;
}
QPushButton[danger="true"] {
    color: %18;
    border-color: %18;
}
QTabWidget::pane {
    border: 1px solid %5;
    background: %2;
}
QListWidget {
    background-color: %4;
    color: %3;
    border: 1px solid %5;
    outline: none;
}
QListWidget::item {
    padding: 6px 10px;
}
QListWidget::item:selected {
    background-color: %7;
    color: %8;
}
QTableWidget {
    background-color: %2;
    color: %3;
    gridline-color: %9;
    border: 1px solid %5;
}
QHeaderView::section {
    background-color: %4;
    color: %3;
    border: none;
    border-right: 1px solid %5;
    border-bottom: 1px solid %5;
    padding: 4px 8px;
}
QScrollBar:vertical {
    background: transparent;
    width: 8px;
    margin: 0px;
}
QScrollBar::handle:vertical {
    background: %5;
    border-radius: 4px;
    min-height: 24px;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
    height: 0px;
    width: 0px;
}
QScrollBar:horizontal {
    background: transparent;
    height: 8px;
    margin: 0px;
}
QScrollBar::handle:horizontal {
    background: %5;
    border-radius: 4px;
    min-width: 24px;
}
)")
        .arg(baseFontPx)
        .arg(p.bg, p.fg, p.bgPanel, p.border, p.bgHover, p.accent, p.accentFg, p.borderSubtle)
        .arg(p.bgSidebar, p.fgSidebar, p.bgSidebarHover, p.bgSidebarActive, p.fgMuted, p.accentHover, p.bgInput, p.bgSelected, p.danger);

    if (!customChromeCss.trimmed().isEmpty()) {
        qss += QStringLiteral("\n/* userchrome.css */\n") + customChromeCss;
    }
    return qss;
}

QString ThemeManager::buildDocumentCss(
    const ThemePalette &p,
    int editorFontPx,
    const QString &customStyleCss
) {
    QString css = QStringLiteral(R"(
body {
    font-family: "Roboto", "Microsoft YaHei UI", "Segoe UI", "Noto Sans CJK SC", sans-serif;
    font-size: %1px;
    line-height: 1.6;
    color: %2;
    background-color: %3;
}
h1 { font-size: 1.65em; font-weight: 600; margin: 14px 0 8px 0; border-bottom: 1px solid %4; padding-bottom: 4px; }
h2 { font-size: 1.38em; font-weight: 600; margin: 12px 0 6px 0; }
h3 { font-size: 1.18em; font-weight: 600; margin: 10px 0 5px 0; }
h4, h5, h6 { font-size: 1.05em; font-weight: 600; margin: 8px 0 4px 0; }
p { margin: 0 0 10px 0; }
a { color: %5; text-decoration: none; }
code {
    font-family: "Cascadia Mono", "Consolas", "JetBrains Mono", "Courier New", monospace;
    background-color: %6;
    padding: 1px 4px;
    font-size: 0.92em;
}
pre {
    font-family: "Cascadia Mono", "Consolas", "JetBrains Mono", "Courier New", monospace;
    background-color: %6;
    padding: 10px 12px;
    margin: 8px 0;
    border: 1px solid %4;
    white-space: pre-wrap;
}
blockquote {
    margin: 8px 0 8px 0;
    padding: 4px 12px;
    border-left: 3px solid %5;
    color: %7;
}
table {
    border-collapse: collapse;
    margin: 10px 0;
    width: 100%;
}
th, td {
    border: 1px solid %4;
    padding: 6px 10px;
}
th {
    background-color: %6;
    font-weight: 600;
}
mark {
    background-color: %8;
    color: %9;
    padding: 0 2px;
}
hr {
    border: none;
    border-top: 1px solid %4;
    margin: 12px 0;
}
ul, ol {
    margin: 4px 0 10px 0;
}
)")
        .arg(editorFontPx)
        .arg(p.fg, p.bg, p.border, p.accent, p.bgCode, p.fgMuted, p.markBg, p.markFg);

    if (!customStyleCss.trimmed().isEmpty()) {
        css += QStringLiteral("\n") + customStyleCss;
    }
    return css;
}
