#pragma once

#include <QAction>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>

#include "core/KeymapManager.h"
#include "core/ThemeManager.h"
#include "widgets/SidebarWidget.h"

class JotClient;
class NoteListWidget;
class EditorToolbar;
class FindReplaceBar;
class MarkdownCodeEditor;
class MarkdownPreview;
class WysiwygEditor;
class TagStatusBar;
class TrayAndHotkey;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(JotClient *client, QWidget *parent = nullptr);
    ~MainWindow() override;

    bool shouldStartMinimized() const;

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    enum EditorLayout { LayoutSplit, LayoutEditOnly, LayoutPreviewOnly, LayoutWysiwyg };

    void buildMenus();
    void buildUi();
    void applySettings(const QJsonObject &settings);
    void refreshHeaderIcons();
    void applyShortcuts();
    void restoreWindowLayout();
    void saveWindowLayout();

    // Data refresh & selection
    void refreshAll(bool keepSelection = true);
    void loadCurrentNoteList();
    void selectNote(const QString &noteId, bool recordHistory = true);
    void goHistory(int delta);
    void clearEditor();

    // Editing & saving
    void scheduleSave();
    void flushPendingSave();
    void updatePreviewNow(bool resetScroll = false);
    void setEditorLayout(EditorLayout layout);
    void cycleEditorLayout();
    void toggleWysiwyg(bool enable);
    void handleFormatAction(const QString &action);
    void handlePreviewCheckboxToggle(int checkboxIndex);
    void handleInternalLink(const QString &targetId);
    void handleAttachImage(const QImage &img);
    void handleAttachFiles(const QStringList &paths);
    void handlePickAttachment();

    // Note / Folder / Tag operations
    QString targetFolderForNewItem() const;
    void handleNewNote();
    void handleNewTodo();
    void handleNewFolder(const QString &parentId = QString());
    void handleRenameFolder(const QString &folderId, const QString &currentTitle);
    void handleDeleteFolder(const QString &folderId, const QString &title);
    void handleRenameTag(const QString &tagId, const QString &currentTitle);
    void handleDeleteTag(const QString &tagId, const QString &title);
    void handleToggleTodo(const QString &noteId);
    void handleTrashNote(const QString &noteId);
    void handleRestoreNote(const QString &noteId);
    void handlePurgeNote(const QString &noteId);
    void handleEmptyTrash();
    void handleResolveActiveConflict();
    void handleNoteContextMenu(const QString &noteId, const QPoint &globalPos);
    void handleCopyMarkdownLink(const QString &noteId, const QString &title);
    void handleToggleExternalEditor();

    // Import / Export / Print
    void handleImport(const QString &format);
    void handleExportAll(const QString &format, const QString &folderId = QString());
    void handleExportNote(const QString &format, const QString &noteId = QString());
    void handlePrintPdf(bool toPdfFile = false);

    // Sync & E2EE & Dialogs
    void handleSyncNow();
    void refreshE2eeBanner();
    void handleOpenSettings();
    void handleOpenAttachments();
    void handleOpenSyncStatus();
    void handleOpenHistory();
    void handleOpenShare();
    void handleOpenProperties();

    JotClient *m_client = nullptr;
    TrayAndHotkey *m_tray = nullptr;
    KeymapManager m_keymap;
    ThemePalette m_palette;
    QJsonObject m_settings;
    QJsonArray m_folders;
    QJsonArray m_tags;

    // UI widgets
    QSplitter *m_mainSplitter = nullptr;
    SidebarWidget *m_sidebar = nullptr;
    NoteListWidget *m_noteList = nullptr;

    QWidget *m_e2eeBanner = nullptr;
    QLineEdit *m_e2eeQuickPass = nullptr;
    QWidget *m_conflictBanner = nullptr;

    QLineEdit *m_titleEdit = nullptr;
    QLabel *m_updatedLabel = nullptr;
    QToolButton *m_hdrLayoutBtn = nullptr;
    QToolButton *m_hdrHistoryBtn = nullptr;
    QToolButton *m_hdrShareBtn = nullptr;
    QToolButton *m_hdrInfoBtn = nullptr;
    QToolButton *m_hdrDeleteBtn = nullptr;
    EditorToolbar *m_toolbar = nullptr;
    FindReplaceBar *m_findBar = nullptr;
    QStackedWidget *m_editorStack = nullptr;
    QSplitter *m_mdSplit = nullptr;
    MarkdownCodeEditor *m_codeEditor = nullptr;
    MarkdownPreview *m_preview = nullptr;
    WysiwygEditor *m_wysiwyg = nullptr;
    TagStatusBar *m_tagStatusBar = nullptr;

    // Actions bound to KeymapManager
    QHash<QString, QAction *> m_actions;
    QAction *m_layoutSplitAct = nullptr;
    QAction *m_layoutEditAct = nullptr;
    QAction *m_layoutPreviewAct = nullptr;
    QAction *m_layoutWysiwygAct = nullptr;
    QAction *m_densityCompactAct = nullptr;
    QAction *m_densityDetailedAct = nullptr;
    QAction *m_noteSortUpdatedAct = nullptr;
    QAction *m_noteSortCreatedAct = nullptr;
    QAction *m_noteSortTitleAct = nullptr;
    QAction *m_noteSortReverseAct = nullptr;
    QAction *m_uncompletedTodosOnTopAct = nullptr;
    QAction *m_folderSortTitleAct = nullptr;
    QAction *m_folderSortModAct = nullptr;
    QAction *m_folderSortReverseAct = nullptr;

    // Active state
    SidebarFilter m_filter{SidebarFilter::All, {}, {}};
    QString m_sortField = QStringLiteral("updated_at");
    bool m_sortAsc = false;
    bool m_uncompletedTodosOnTop = true;
    QString m_folderSortField = QStringLiteral("title");
    bool m_folderSortReverse = false;
    QString m_searchQuery;

    QJsonObject m_activeNote;
    QString m_activeNoteId;
    QString m_currentMarkdown;
    bool m_dirty = false;
    bool m_loadingNote = false;
    bool m_forceQuit = false;
    EditorLayout m_layout = LayoutSplit;

    QStringList m_navHistory;
    int m_navIndex = -1;
    QStringList m_externalEditingIds;

    QTimer *m_saveTimer = nullptr;
    QTimer *m_previewTimer = nullptr;
    QTimer *m_searchTimer = nullptr;
};
