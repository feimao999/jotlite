#pragma once

#include <QAction>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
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
class NoteWindow;
class OutlineBacklinksPanel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(JotClient *client, QWidget *parent = nullptr);
    ~MainWindow() override;

    bool shouldStartMinimized() const;

signals:
    void mainWindowClosed();

protected:
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum EditorLayout { LayoutSplit, LayoutEditOnly, LayoutPreviewOnly, LayoutWysiwyg };

    void trimMemory(bool aggressive);

    void buildMenus();
    void buildUi();
    QWidget *buildBatchActionPane(QWidget *parent);
    void updateBatchPaneState(const QStringList &selectedIds);
    QString buildFolderDisplayPath(const QString &folderId) const;
    void syncSearchContext();
    void updateHeaderNotebookButton();
    void applySearchHighlightToEditors(bool scrollToFirst);
    void applySettings(const QJsonObject &settings);
    void refreshHeaderIcons();
    void applyShortcuts();
    void restoreWindowLayout();
    void saveWindowLayout();
    void restoreLastSession();

    // Data refresh & selection
    void refreshAll(bool keepSelection = true);
    void loadCurrentNoteList(bool selectFirstOnSwitch = false);
    void selectNote(const QString &noteId, bool recordHistory = true);
    void goHistory(int delta);
    void clearEditor();

    // Editing & saving
    void scheduleSave();
    void flushPendingSave();
    void updatePreviewNow(bool resetScroll = false);
    void syncMarkdownScroll(bool fromEditor);
    void setEditorLayout(EditorLayout layout);
    void cycleEditorLayout();
    void toggleWysiwyg(bool enable);
    void handleFormatAction(const QString &action);
    void handlePreviewCheckboxToggle(int checkboxIndex);
    void handleInternalLink(const QString &targetId);
    void handleOpenImageExternal(const QString &resourceId);
    void handleTogglePinNote(const QString &noteId);
    void refreshOutlinePanel();
    void refreshBacklinksPanel();
    void toggleOutlinePanel();
    void handleAttachImage(const QImage &img);
    void handleAttachFiles(const QStringList &paths);
    void handlePickAttachment();
    bool promptAndResizeImage(QImage &img, const QString &label = QString());

    // Note / Folder / Tag operations
    QString targetFolderForNewItem() const;
    void focusNewNoteTarget(bool isTodo);
    void handleNewNote();
    void handleNewTodo();
    void handleNewFromTemplate(bool isTodo);
    void handleSaveNoteAsTemplate();
    void handleManageTemplates();
    QString expandTemplateVariables(QString text) const;
    void handleNewFolder(const QString &parentId = QString());
    void handleRenameFolder(const QString &folderId, const QString &currentTitle);
    void handleEditFolderIcon(const QString &folderId, const QString &currentIcon);
    void handleMoveFolder(const QString &folderId, const QString &newParentId);
    void handleReorderFolders(const QString &movedFolderId, const QString &newParentId, const QStringList &orderedSiblingIds);
    void handleReorderNotes(const QStringList &orderedIds);
    void handleDeleteFolder(const QString &folderId, const QString &title);
    void handleRenameTag(const QString &tagId, const QString &currentTitle);
    void handleDeleteTag(const QString &tagId, const QString &title);
    void handleToggleTodo(const QString &noteId);
    void handleSetTodoAlarm(const QString &noteId);
    void checkDueTodoAlarms();
    void handleDuplicateNote(const QString &noteId);
    void handleRevealInNotebook(const QString &noteId);
    void handleMoveNotesToFolder(const QStringList &noteIds, const QString &folderId);
    void promptMoveNotesToFolder(const QStringList &noteIds);
    void handleAddTagToNotes(const QStringList &noteIds, const QString &tagTitle);
    void promptAddTagToNotes(const QStringList &noteIds);
    void promptRemoveTagFromNotes(const QStringList &noteIds);
    void handleMergeNotes(const QStringList &noteIds);
    void handleSaveSearch(const QString &query);
    void handleDeleteSavedSearch(int index);
    void handleExportDiagnosticReport();
    void ensureNoteTab(const QString &noteId, const QString &title);
    void closeNoteTab(int index);
    void removeNoteTabById(const QString &noteId);
    void updateEditorTabTitle(const QString &noteId, const QString &title);
    void updateWysiwygNotice();
    void handleExportNotesBatch(const QStringList &noteIds);
    void handleTrashNotes(const QStringList &noteIds);
    void handleTrashNote(const QString &noteId);
    void handleRestoreNote(const QString &noteId);
    void handlePurgeNote(const QString &noteId);
    void handleRestoreFolder(const QString &folderId);
    void handlePurgeFolder(const QString &folderId);
    void handleEmptyTrash();
    void handleResolveActiveConflict();
    void handleCompareActiveConflict();
    void handleNoteContextMenu(const QString &noteId, const QPoint &globalPos);
    void handleCopyMarkdownLink(const QString &noteId, const QString &title);
    void handleLinkToNote();
    void handleGotoAnything();
    void handleOpenInNewWindow(const QString &noteId);
    void handleToggleExternalEditor();

    // Import / Export / Print
    void handleImport(const QString &format);
    void handleExportAll(const QString &format, const QString &folderId = QString());
    void handleExportNote(const QString &format, const QString &noteId = QString());
    void handlePrintPdf(bool toPdfFile = false);
    void handleExportPdfBatch(const QStringList &noteIds, const QString &defaultBaseName = QString());
    void syncPinnedNoteIdsFromStore();

    // Sync & E2EE & Dialogs
    void handleSyncNow();
    void handleCancelSync();
    void refreshE2eeBanner();
    void handleOpenSettings();
    void handleOpenAttachments();
    void handleOpenSyncStatus();
    void handleOpenHistory();
    void handleOpenShare();
    void handleOpenProperties();
    void handleCheckForUpdates();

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
    QStackedWidget *m_rightPaneStack = nullptr;
    QWidget *m_batchPane = nullptr;
    QLabel *m_batchTitleLabel = nullptr;
    QWidget *m_batchNormalBox = nullptr;
    QWidget *m_batchTrashBox = nullptr;
    QStringList m_batchSelectedIds;

    QWidget *m_e2eeBanner = nullptr;
    QLineEdit *m_e2eeQuickPass = nullptr;
    QWidget *m_conflictBanner = nullptr;
    QWidget *m_wysiwygNoticeBanner = nullptr;
    bool m_wysiwygNoticeDismissed = false;
    QTabBar *m_editorTabs = nullptr;
    bool m_updatingTabs = false;
    QSet<QString> m_pinnedTabIds;

    QLineEdit *m_titleEdit = nullptr;
    QPushButton *m_hdrNotebookBtn = nullptr;
    QLabel *m_updatedLabel = nullptr;
    QToolButton *m_hdrAlarmBtn = nullptr;
    QToolButton *m_hdrLayoutBtn = nullptr;
    QToolButton *m_hdrOutlineBtn = nullptr;
    QToolButton *m_hdrHistoryBtn = nullptr;
    QToolButton *m_hdrShareBtn = nullptr;
    QToolButton *m_hdrInfoBtn = nullptr;
    QToolButton *m_hdrDeleteBtn = nullptr;
    EditorToolbar *m_toolbar = nullptr;
    FindReplaceBar *m_findBar = nullptr;
    QSplitter *m_editorOutlineSplit = nullptr;
    QStackedWidget *m_editorStack = nullptr;
    OutlineBacklinksPanel *m_outlinePanel = nullptr;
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
    QAction *m_outlinePanelAct = nullptr;
    QAction *m_lineNumbersAct = nullptr;
    QAction *m_densityCompactAct = nullptr;
    QAction *m_densityDetailedAct = nullptr;
    QAction *m_noteSortUpdatedAct = nullptr;
    QAction *m_noteSortCreatedAct = nullptr;
    QAction *m_noteSortTitleAct = nullptr;
    QAction *m_noteSortOrderAct = nullptr;
    QAction *m_noteSortReverseAct = nullptr;
    QAction *m_uncompletedTodosOnTopAct = nullptr;
    QAction *m_showCompletedTodosAct = nullptr;
    QAction *m_showNoteCountsAct = nullptr;
    QAction *m_folderSortTitleAct = nullptr;
    QAction *m_folderSortModAct = nullptr;
    QAction *m_folderSortOrderAct = nullptr;
    QAction *m_folderSortReverseAct = nullptr;

    // Active state
    SidebarFilter m_filter{SidebarFilter::All, {}, {}};
    QString m_sortField = QStringLiteral("updated_at");
    bool m_sortAsc = false;
    bool m_uncompletedTodosOnTop = true;
    bool m_showCompletedTodos = true;
    bool m_showNoteCounts = true;
    QString m_folderSortField = QStringLiteral("title");
    bool m_folderSortReverse = false;
    QString m_searchQuery;
    QStringList m_searchHighlightTerms;

    QJsonObject m_activeNote;
    QString m_activeNoteId;
    QString m_pendingRestoreNoteId;
    SidebarFilter m_pendingRestoreFilter{SidebarFilter::All, {}, {}};
    bool m_hasPendingRestore = false;
    QString m_currentMarkdown;
    bool m_dirty = false;
    bool m_loadingNote = false;
    bool m_syncingScroll = false;
    bool m_forceQuit = false;
    EditorLayout m_layout = LayoutSplit;

    QStringList m_navHistory;
    int m_navIndex = -1;
    QStringList m_externalEditingIds;
    QSet<QString> m_pinnedNoteIds;
    QHash<QString, QPointer<NoteWindow>> m_noteWindows;
    QSet<QString> m_notifiedAlarmKeys;
    QString m_lastNotifiedAlarmNoteId;

    QTimer *m_saveTimer = nullptr;
    QTimer *m_previewTimer = nullptr;
    QTimer *m_searchTimer = nullptr;
    QTimer *m_alarmTimer = nullptr;
    QTimer *m_memTrimTimer = nullptr;
};
