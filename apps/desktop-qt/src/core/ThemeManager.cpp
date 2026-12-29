#include "ThemeManager.h"

#include <QApplication>
#include <QFontDatabase>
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
    // Exact values verified against upstream Joplin `packages/lib/themes/*.ts`
    if (id == QStringLiteral("dark")) {
        return {
            id, true,
            "#1d2024", "#2e3138", "#2d3136", "#181a1d", "#26292f", "#013f74",
            "#1d2024", "#3b3f47", "#4e535c", "#223a5e", "#2f3031", "#464646",
            "#dddddd", "#999999", "#bbbbbb", "#ffffff", "#8f98a6",
            "#555555", "#3a3e46", "#5a606a", "#3b82f6", "#2563eb", "#26334a", "#ffffff",
            "#f07777", "#ffcb81", "#72b972", "#5c4d1a", "#fef08a"
        };
    }
    if (id == QStringLiteral("dracula")) {
        return {
            id, true,
            "#282a36", "#21222c", "#21222c", "#1e1f29", "#303344", "#44475a",
            "#21222c", "#343746", "#44475a", "#4e526b", "#343746", "#44475a",
            "#f8f8f2", "#9aa2c4", "#d6d8e4", "#f8f8f2", "#8e96b8",
            "#44475a", "#343746", "#565a72", "#bd93f9", "#a97af7", "#383b4d", "#1e1f29",
            "#ff5555", "#ffb86c", "#50fa7b", "#614d1d", "#f1fa8c"
        };
    }
    if (id == QStringLiteral("solarized-light")) {
        return {
            id, false,
            "#fdf6e3", "#f5eedc", "#eee8d5", "#002b36", "#093a47", "#6c71c4",
            "#fdf6e3", "#e7dfc9", "#eee8d5", "#d7e4ec", "#f3ecda", "#dfd8c4",
            "#586e75", "#839496", "#657b83", "#eee8d5", "#93a1a1",
            "#e0d9c5", "#e8e1ce", "#ccc4ae", "#268bd2", "#1d75b5", "#e5eef5", "#ffffff",
            "#dc322f", "#b58900", "#859900", "#f4e3a3", "#586e75"
        };
    }
    if (id == QStringLiteral("solarized-dark")) {
        return {
            id, true,
            "#002b36", "#073642", "#073642", "#00212b", "#093a47", "#0d4c5c",
            "#073642", "#0a4250", "#104c5b", "#14596b", "#073642", "#154653",
            "#93a1a1", "#657b83", "#93a1a1", "#eee8d5", "#839496",
            "#154653", "#0b3844", "#215564", "#268bd2", "#2aa198", "#0c4252", "#fdf6e3",
            "#dc322f", "#b58900", "#859900", "#4f4818", "#fdf6e3"
        };
    }
    if (id == QStringLiteral("nord")) {
        return {
            id, true,
            "#2e3440", "#3b4252", "#3b4252", "#272c36", "#353c4a", "#434c5e",
            "#343b49", "#3e4656", "#434c5e", "#3f4d63", "#3b4252", "#4c566a",
            "#eceff4", "#a5b1c5", "#d8dee9", "#eceff4", "#9aa5b8",
            "#4c566a", "#3b4252", "#5a657a", "#88c0d0", "#81a1c1", "#3b4657", "#2e3440",
            "#bf616a", "#ebcb8b", "#a3be8c", "#595035", "#ebcb8b"
        };
    }
    if (id == QStringLiteral("aritim-dark")) {
        return {
            id, true,
            "#10151a", "#161c23", "#161c23", "#0c1014", "#1b232b", "#1e2e3a",
            "#141a20", "#1d2630", "#1f3240", "#1c3547", "#19222b", "#25313d",
            "#d3dae3", "#8896a5", "#b2becb", "#d3dae3", "#7c8a99",
            "#25313d", "#1b242d", "#334353", "#26a69a", "#1f8f84", "#1b3337", "#ffffff",
            "#ef5350", "#ffca28", "#66bb6a", "#4f471c", "#ffe082"
        };
    }
    if (id == QStringLiteral("oled-dark")) {
        return {
            id, true,
            "#000000", "#0a0a0a", "#0d0d0d", "#000000", "#141414", "#1e2633",
            "#0d0d0d", "#161616", "#1c2536", "#1a2840", "#121212", "#262626",
            "#e5e7eb", "#8b949e", "#c9d1d9", "#e5e7eb", "#7d8590",
            "#262626", "#1a1a1a", "#363636", "#3b82f6", "#2563eb", "#142033", "#ffffff",
            "#f87171", "#fbbf24", "#4ade80", "#524414", "#fef08a"
        };
    }
    // Authentic Joplin Desktop Light (`packages/lib/themes/light.ts`)
    return {
        QStringLiteral("light"), false,
        "#ffffff", "#f4f5f6", "#ffffff", "#313640", "#272b33", "#131313",
        "#ffffff", "#e9eef6", "#e5e5e5", "#cbdaf1", "#f3f3f3", "#dcdcdc",
        "#32373f", "#627184", "#3c4149", "#ffffff", "#9aa1ad",
        "#dddddd", "#e6e7ea", "#c5c9d0", "#2d5be5", "#224bc6", "#e3eaff", "#ffffff",
        "#d00707", "#ffd08d", "#1b7f37", "#f7d26e", "#000000"
    };
}

void ThemeManager::registerBundledFonts() {
    static bool loaded = false;
    if (loaded) return;
    loaded = true;
    const QStringList paths = {
        QStringLiteral(":/fonts/Roboto-Regular.ttf"),
        QStringLiteral(":/fonts/Roboto-Medium.ttf"),
        QStringLiteral(":/fonts/Roboto-Bold.ttf"),
        QStringLiteral(":/fonts/Roboto-Italic.ttf"),
        QStringLiteral(":/fonts/Roboto-BoldItalic.ttf"),
    };
    for (const QString &p : paths) {
        QFontDatabase::addApplicationFont(p);
    }
}

QFont ThemeManager::editorFont(const QString &customFamily, int fontSizePx) {
    registerBundledFonts();
    QFont f;
    QStringList families;
    if (!customFamily.trimmed().isEmpty()) {
        families << customFamily.trimmed();
    }
    // Exact Joplin Desktop viewer/WYSIWYG font stack: bundled Roboto + Microsoft YaHei
    families << QStringLiteral("Roboto")
             << QStringLiteral("Microsoft YaHei")
             << QStringLiteral("PingFang SC")
             << QStringLiteral("Noto Sans CJK SC")
             << QStringLiteral("Segoe UI");
    f.setFamilies(families);
    f.setPixelSize(qBound(10, fontSizePx, 28));
    f.setWeight(QFont::Normal);
    f.setHintingPreference(QFont::PreferDefaultHinting);
    return f;
}

QFont ThemeManager::markdownCodeFont(const QString &customFamily, int fontSizePx) {
    QFont f;
    QStringList families;
    if (!customFamily.trimmed().isEmpty()) {
        families << customFamily.trimmed();
    }
    // Exact Joplin Windows CodeMirror `font-family: monospace`: Consolas for Latin + NSimSun/SimSun for crisp thin CJK
    families << QStringLiteral("Consolas")
             << QStringLiteral("NSimSun")
             << QStringLiteral("SimSun")
             << QStringLiteral("Noto Sans Mono CJK SC")
             << QStringLiteral("Courier New")
             << QStringLiteral("monospace");
    f.setFamilies(families);
    f.setPixelSize(qBound(10, fontSizePx, 28));
    f.setWeight(QFont::Normal);
    f.setHintingPreference(QFont::PreferDefaultHinting);
    return f;
}

QString ThemeManager::buildAppStyleSheet(
    const ThemePalette &p,
    int baseFontPx,
    const QString &customChromeCss,
    int editorFontPx
) {
    QString qss = QStringLiteral(R"(
* {
    font-family: "Roboto", "Microsoft YaHei", "PingFang SC", "Noto Sans CJK SC", "Segoe UI", sans-serif;
    font-size: %1px;
}
QMainWindow, QDialog {
    background-color: %2;
    color: %3;
}
/* Authentic compact Joplin Windows MenuBar (borderless bottom, ~33px physical @ 125% DPI) */
QMenuBar {
    background-color: %4;
    color: %3;
    border-bottom: none;
    padding: 0px 2px;
    font-family: "Segoe UI", "Microsoft YaHei UI", "Roboto", sans-serif;
    font-size: 12px;
}
QMenuBar::item {
    padding: 4px 7px;
    background: transparent;
    border-radius: 2px;
}
QMenuBar::item:selected {
    background-color: %6;
}
QMenu {
    background-color: %2;
    color: %3;
    border: 1px solid %5;
    padding: 4px 0px;
    font-size: 12px;
}
QMenu::item {
    padding: 5px 24px 5px 14px;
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
/* Authentic Joplin `note-editor-viewer-row.scss`: 1px solid dividerColor (#dddddd) between editor & viewer */
#MdSplit::handle {
    background-color: %5;
    width: 1px;
}
#MdSplit::handle:hover {
    background-color: %7;
}
/* Iconic Joplin Dark-Slate Sidebar (Scheme 2) */
#SidebarWidget {
    background-color: %10;
    color: %11;
}
#SidebarWidget QLabel {
    color: %12;
    background: transparent;
}
#SidebarWidget QPushButton {
    background: transparent;
    color: %11;
    border: none;
    text-align: left;
    padding: 0px 10px 0px 12px;
    height: 30px;
    border-radius: 0px;
    font-size: 13px;
}
#SidebarWidget QPushButton:hover {
    background-color: %13;
}
#SidebarWidget QPushButton[active="true"] {
    background-color: %14;
    color: #ffffff;
}
#SidebarSectionHeader {
    background: transparent;
    color: %11;
    border: none;
    text-align: left;
    padding: 0px 8px 0px 10px;
    height: 30px;
    font-size: 13px;
    font-weight: 700;
}
#SidebarSectionHeader:hover {
    background-color: %13;
}
#SidebarAddBtn {
    background: transparent;
    border: none;
    padding: 0px;
    border-radius: 3px;
}
#SidebarAddBtn:hover {
    background-color: %13;
}
#SidebarWidget QTreeWidget {
    background-color: %10;
    color: %11;
    border: none;
    outline: none;
    font-size: 13px;
}
#SidebarWidget QTreeWidget::item {
    height: 30px;
    padding: 0px 6px;
    border: none;
}
#SidebarWidget QTreeWidget::item:hover {
    background-color: %13;
}
#SidebarWidget QTreeWidget::item:selected {
    background-color: %14;
    color: #ffffff;
}
#SidebarWidget QTreeWidget::branch {
    background: transparent;
}
#SidebarWidget QPushButton#SidebarSyncBtn {
    background-color: transparent;
    border: 1px solid rgba(255, 255, 255, 0.36);
    color: %11;
    border-radius: 3px;
    height: 31px;
    padding: 0px 10px;
    text-align: center;
    font-size: 13px;
}
#SidebarWidget QPushButton#SidebarSyncBtn:hover {
    background-color: %13;
    border-color: rgba(255, 255, 255, 0.55);
}
#SidebarWidget QPushButton#SidebarSettingsBtn {
    background-color: transparent;
    border: 1px solid rgba(255, 255, 255, 0.36);
    border-radius: 3px;
    height: 31px;
    width: 31px;
    padding: 0px;
    text-align: center;
}
#SidebarWidget QPushButton#SidebarSettingsBtn:hover {
    background-color: %13;
}
/* NoteList Panel (Scheme 3) */
#NoteListWidget {
    background-color: %15;
    border-right: 1px solid %5;
}
#NoteListWidget QListView {
    background-color: %15;
    border: none;
    outline: none;
}
#NewNoteBtn {
    background-color: %7;
    color: %8;
    border: none;
    border-radius: 3px;
    min-height: 27px;
    max-height: 27px;
    padding: 0px 6px;
    font-size: 12px;
    font-weight: 500;
}
#NewNoteBtn:hover {
    background-color: %16;
}
#NewTodoBtn {
    background-color: %2;
    color: %7;
    border: 1px solid %17;
    border-radius: 3px;
    min-height: 27px;
    max-height: 27px;
    padding: 0px 6px;
    font-size: 12px;
    font-weight: 500;
}
#NewTodoBtn:hover {
    background-color: %18;
}
#SearchInput {
    background-color: %19;
    color: %3;
    border: 1px solid %17;
    border-radius: 3px;
    min-height: 26px;
    max-height: 26px;
    padding: 0px 6px 0px 8px;
    font-size: 12px;
}
#SearchInput:focus {
    border-color: %7;
}
#SortFieldBtn {
    background-color: %2;
    border: 1px solid %17;
    border-top-left-radius: 3px;
    border-bottom-left-radius: 3px;
    border-top-right-radius: 0px;
    border-bottom-right-radius: 0px;
    padding: 0px;
}
#SortFieldBtn:hover {
    background-color: %6;
}
#SortOrderBtn {
    background-color: %2;
    border: 1px solid %17;
    border-left: none;
    border-top-left-radius: 0px;
    border-bottom-left-radius: 0px;
    border-top-right-radius: 3px;
    border-bottom-right-radius: 3px;
    padding: 0px;
}
#SortOrderBtn:hover {
    background-color: %6;
}
/* Editor Header Bar & Toolbar (Joplin Scheme 1 clean white) */
#EditorHeaderBar {
    background-color: %2;
    border-bottom: none;
}
#NoteTitleEdit {
    background: transparent;
    color: %3;
    border: none;
    font-size: 18px;
    font-weight: 700;
    padding: 1px 0px;
}
#HeaderTodoCheck::indicator {
    width: 14px;
    height: 14px;
    border-radius: 2.5px;
    border: 1.3px solid %20;
    background-color: %2;
}
#HeaderTodoCheck::indicator:checked {
    border-color: %7;
    background-color: %7;
}
#EditorToolbar {
    background-color: %15;
    border-top: none;
    border-bottom: none;
}
#EditorHeaderBar QToolButton, #EditorToolbar QToolButton {
    background: transparent;
    color: %3;
    border: 1px solid transparent;
    border-radius: 3px;
    padding: 0px;
}
#EditorHeaderBar QToolButton:hover, #EditorToolbar QToolButton:hover {
    background-color: %6;
}
#EditorHeaderBar QToolButton:checked, #EditorToolbar QToolButton:checked {
    background-color: %18;
    border-color: %7;
}
#HeaderNotebookBtn {
    background-color: %15;
    color: %20;
    border: 1px solid %5;
    border-radius: 11px;
    padding: 2px 9px;
    font-size: 11.5px;
    max-height: 22px;
}
#HeaderNotebookBtn:hover {
    background-color: %6;
    color: %3;
    border-color: %17;
}
#BatchPaneCard {
    background-color: %2;
    border: 1px solid %5;
    border-radius: 8px;
}
#EditorToolbar QToolButton::menu-indicator {
    width: 8px;
    subcontrol-position: right center;
    subcontrol-origin: padding;
}
/* Authentic Joplin slate-filled MD / RichText mode toggle pill */
#ModeSwitchPill {
    background-color: %2;
    border: 1px solid %17;
    border-radius: 4px;
}
#ModeSwitchPill QToolButton {
    background: transparent;
    border: none;
    border-radius: 3px;
    padding: 0px;
}
#ModeSwitchPill QToolButton:checked {
    background-color: #656d78;
    border: none;
}
#TagStatusBar {
    background-color: %2;
    border-top: none;
    color: %20;
    font-size: 12px;
}
#TagStatusBar QLabel {
    color: %20;
    background: transparent;
}
#TagStatusBar QLineEdit {
    color: %3;
    background: transparent;
    border: none;
}
#TagPillBtn {
    background-color: %15;
    color: %20;
    border: none;
    border-radius: 10px;
    padding: 2px 9px;
    font-size: 11.5px;
}
#TagPillBtn:hover {
    background-color: %6;
    color: %3;
}
QPlainTextEdit, QTextEdit, QTextBrowser {
    background-color: %2;
    color: %3;
    border: none;
    selection-background-color: %7;
    selection-color: %8;
    font-size: %22px;
}
/* Dialog inputs & controls + Joplin ConfigScreen styling */
#SettingsSidebar {
    background-color: %15;
    border-right: 1px solid %5;
}
#SettingsSidebar QListWidget {
    background: transparent;
    border: none;
    outline: none;
    padding: 4px 8px;
}
#SettingsSidebar QListWidget::item {
    padding: 7px 10px;
    margin: 1px 0px;
    border-radius: 5px;
    color: %3;
    font-size: 12.5px;
}
#SettingsSidebar QListWidget::item:hover {
    background-color: %6;
}
#SettingsSidebar QListWidget::item:selected {
    background-color: %18;
    color: %7;
    font-weight: 600;
}
#SettingsContentArea {
    background-color: %2;
}
#SettingsCard {
    background-color: %2;
    border: 1px solid %5;
    border-radius: 6px;
}
#SettingsFooter {
    background-color: %15;
    border-top: 1px solid %5;
}
#SettingsPageTitle {
    font-size: 18px;
    font-weight: 700;
    color: %3;
}
#SettingsPageDesc {
    font-size: 12px;
    color: %20;
}
#SettingsCardTitle {
    font-size: 13px;
    font-weight: 600;
    color: %3;
}
#SettingsFieldLabel {
    font-size: 12px;
    font-weight: 600;
    color: %3;
}
#SettingsFieldHint {
    font-size: 11.5px;
    color: %20;
}
QLineEdit, QComboBox, QSpinBox {
    background-color: %19;
    color: %3;
    border: 1px solid %5;
    border-radius: 4px;
    padding: 5px 8px;
    min-height: 22px;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus {
    border-color: %7;
}
QPushButton {
    background-color: %2;
    color: %3;
    border: 1px solid %17;
    border-radius: 4px;
    padding: 6px 14px;
    font-size: 12px;
}
QPushButton:hover {
    background-color: %6;
}
QPushButton[primary="true"] {
    background-color: %7;
    color: %8;
    border: none;
}
QPushButton[primary="true"]:hover {
    background-color: %16;
}
QPushButton[danger="true"] {
    color: %21;
    border-color: %21;
}
QGroupBox {
    border: 1px solid %5;
    border-radius: 4px;
    margin-top: 10px;
    padding-top: 8px;
    font-weight: 600;
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 10px;
    padding: 0 4px;
}
QTabWidget::pane {
    border: 1px solid %5;
    background: %2;
    border-radius: 3px;
}
QTabBar::tab {
    background: %15;
    color: %20;
    border: 1px solid %5;
    border-bottom: none;
    padding: 6px 12px;
    border-top-left-radius: 3px;
    border-top-right-radius: 3px;
    margin-right: 2px;
}
QTabBar::tab:selected {
    background: %2;
    color: %3;
    font-weight: 600;
}
QListWidget {
    background-color: %15;
    color: %3;
    border: 1px solid %5;
    border-radius: 3px;
    outline: none;
}
QListWidget::item {
    padding: 7px 10px;
    border-radius: 2px;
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
    background-color: %15;
    color: %3;
    border: none;
    border-right: 1px solid %5;
    border-bottom: 1px solid %5;
    padding: 5px 8px;
    font-weight: 600;
}
QScrollBar:vertical {
    background: transparent;
    width: 7px;
    margin: 0px;
}
QScrollBar::handle:vertical {
    background: rgba(100, 106, 115, 0.56);
    border-radius: 3.5px;
    min-height: 24px;
}
QScrollBar::handle:vertical:hover {
    background: rgba(88, 94, 104, 0.76);
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
    height: 0px;
    width: 0px;
}
QScrollBar:horizontal {
    background: transparent;
    height: 7px;
    margin: 0px;
}
QScrollBar::handle:horizontal {
    background: rgba(100, 106, 115, 0.56);
    border-radius: 3.5px;
    min-width: 24px;
}
)")
        .arg(baseFontPx)                         // %1
        .arg(p.bg, p.fg, p.bgHeader, p.border)   // %2 %3 %4 %5
        .arg(p.bgHover, p.accent, p.accentFg, p.borderSubtle) // %6 %7 %8 %9
        .arg(p.bgSidebar, p.fgSidebar, p.fgSidebarMuted, p.bgSidebarHover, p.bgSidebarActive) // %10..%14
        .arg(p.bgPanel, p.accentHover, p.borderBtn, p.accentDim, p.bgInput) // %15..%19
        .arg(p.fgMuted, p.danger)                // %20 %21
        .arg(qBound(10, editorFontPx, 28));      // %22

    if (!customChromeCss.trimmed().isEmpty()) {
        qss += QStringLiteral("\n/* userchrome.css */\n") + customChromeCss;
    }
    return qss;
}

QString ThemeManager::buildDocumentCss(
    const ThemePalette &p,
    int editorFontPx,
    const QString &customStyleCss,
    const QString &customFamily
) {
    QString famCss = QStringLiteral("\"Roboto\", \"Microsoft YaHei\", \"PingFang SC\", \"Noto Sans CJK SC\", sans-serif");
    if (!customFamily.trimmed().isEmpty()) {
        famCss = QStringLiteral("\"%1\", ").arg(customFamily.trimmed()) + famCss;
    }
    const int px = qBound(10, editorFontPx, 28);
    // Explicit pixel line-height calibrated so Qt QTextDocument renders at Joplin's exact 31.1px physical
    // line step (@ 125% DPI for 15px font) across both prose and table cells (`noteStyle.ts`).
    const int bodyLinePx = qRound(px * 1.72);
    const int cellLinePx = bodyLinePx;
    const int paraMarginPx = qRound(px * 1.35);
    const QString tableBg = p.isDark ? QStringLiteral("#262a31") : QStringLiteral("#f7f7f7");
    const QString tableBorder = p.isDark ? QStringLiteral("#3e434c") : p.borderCode;
    QString css = QStringLiteral(R"(
body, p, li, div, blockquote {
    font-family: %11;
    font-size: %1px;
    line-height: %14px;
    color: %2;
}
td, th {
    font-family: %11;
    font-size: %1px;
    line-height: %15px;
    color: %2;
}
body {
    background-color: %3;
}
strong, b {
    font-weight: 700;
}
h1 { font-size: 1.5em; font-weight: 700; margin: 16px 0 10px 0; border-bottom: 1px solid %4; padding-bottom: 5px; }
h2 { font-size: 1.3em; font-weight: 700; margin: 14px 0 8px 0; padding-bottom: 3px; }
h3 { font-size: 1.1em; font-weight: 700; margin: 12px 0 6px 0; }
h4, h5, h6 { font-size: 1.0em; font-weight: 700; margin: 10px 0 5px 0; }
p { margin-top: 0px; margin-bottom: %16px; }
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
    margin: 10px 0;
    border: 1px solid %7;
    white-space: pre-wrap;
}
blockquote {
    margin: 10px 0;
    padding: 4px 12px;
    border-left: 3px solid %4;
    color: %8;
}
table {
    border-collapse: collapse;
    margin: 10px 0;
}
th, td {
    border: 1px solid %13;
    padding: 8px 15px;
    vertical-align: middle;
    white-space: pre-wrap;
}
th {
    background-color: %12;
    border-bottom: 2px solid %13;
    font-weight: 700;
    text-align: left;
}
mark {
    background-color: %9;
    color: %10;
    padding: 0px;
}
hr {
    border: none;
    background-color: %4;
    color: %4;
    height: 2px;
    margin: 12px 0;
}
ul, ol {
    margin: 4px 0 12px 0;
}
.hl-kw { color: %17; font-weight: 600; }
.hl-str { color: %18; }
.hl-com { color: %19; font-style: italic; }
.hl-num { color: %20; }
.hl-typ { color: %21; }
.hl-fn { color: %22; }
.jot-math-inline {
    font-family: "Cambria Math", "Times New Roman", serif;
    font-style: italic;
    background-color: %6;
    padding: 1px 4px;
}
.jot-math-block {
    font-family: "Cambria Math", "Times New Roman", serif;
    font-size: 1.12em;
    background-color: %6;
    border: 1px solid %7;
    padding: 8px 14px;
    margin: 10px 0;
    text-align: center;
}
)")
        .arg(px)
        .arg(p.fg, p.bg, p.border, p.accent, p.bgCode, p.borderCode, p.fgMuted, p.markBg, p.markFg)
        .arg(famCss, tableBg, tableBorder)
        .arg(bodyLinePx)
        .arg(cellLinePx)
        .arg(paraMarginPx)
        .arg(p.isDark ? QStringLiteral("#ff7b72") : QStringLiteral("#cf222e"))
        .arg(p.isDark ? QStringLiteral("#a5d6ff") : QStringLiteral("#0a3069"))
        .arg(p.isDark ? QStringLiteral("#8b949e") : QStringLiteral("#6e7781"))
        .arg(p.isDark ? QStringLiteral("#79c0ff") : QStringLiteral("#0550ae"))
        .arg(p.isDark ? QStringLiteral("#ffa657") : QStringLiteral("#953800"))
        .arg(p.isDark ? QStringLiteral("#d2a8ff") : QStringLiteral("#8250df"));

    if (!customStyleCss.trimmed().isEmpty()) {
        css += QStringLiteral("\n") + customStyleCss;
    }
    return css;
}
