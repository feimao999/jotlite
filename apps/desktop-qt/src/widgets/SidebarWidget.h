#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QWidget>

#include "core/ThemeManager.h"

struct SidebarFilter {
    enum Kind { All, Pinned, Todos, Folder, Tag, Conflicts, Trash };
    Kind kind = All;
    QString id;
    QString label;
};

class SidebarWidget : public QWidget {
    Q_OBJECT
public:
    explicit SidebarWidget(QWidget *parent = nullptr);

    void setTheme(const ThemePalette &palette);
    void setCounts(int allNotes, int openTodos, int conflicts, int trash, int pinned = 0);
    void setFolders(const QJsonArray &folders);
    void setTags(const QJsonArray &tags);
    void setSavedSearches(const QJsonArray &savedSearches);
    void setActiveFilter(const SidebarFilter &filter);
    void setSyncStatus(const QString &shortText, const QString &detailsText, bool syncing);
    void setFolderSort(const QString &field, bool reverse);
    void setShowNoteCounts(bool show);
    bool showNoteCounts() const { return m_showNoteCounts; }

signals:
    void filterSelected(const SidebarFilter &filter);
    void folderSortChanged(const QString &field, bool reverse);
    void createFolderRequested(const QString &parentId);
    void renameFolderRequested(const QString &folderId, const QString &currentTitle);
    void editFolderIconRequested(const QString &folderId, const QString &currentIcon);
    void deleteFolderRequested(const QString &folderId, const QString &title);
    void exportFolderRequested(const QString &folderId, const QString &title, const QString &format);
    void moveFolderRequested(const QString &folderId, const QString &newParentId);
    void foldersReordered(const QString &movedFolderId, const QString &newParentId, const QStringList &orderedSiblingIds);
    void renameTagRequested(const QString &tagId, const QString &currentTitle);
    void deleteTagRequested(const QString &tagId, const QString &title);
    void tagCtrlClicked(const QString &tagTitle);
    void savedSearchSelected(const QString &name, const QString &query);
    void deleteSavedSearchRequested(int index);
    void notesDroppedOnFolder(const QStringList &noteIds, const QString &folderId);
    void notesDroppedOnTag(const QStringList &noteIds, const QString &tagTitle);
    void notesDroppedOnTrash(const QStringList &noteIds);
    void syncNowRequested();
    void cancelSyncRequested();
    void openSettingsRequested();

private:
    void rebuildNavTree();
    void refreshIcons();
    void updateActiveSelection();
    void onTreeItemClicked(QTreeWidgetItem *item, int column);
    void onTreeContextMenu(const QPoint &pos);

    ThemePalette m_palette;
    QTreeWidget *m_navTree = nullptr;

    QLabel *m_syncStatusLabel = nullptr;
    QLabel *m_syncDetailsLabel = nullptr;
    QPushButton *m_syncBtn = nullptr;
    QPushButton *m_settingsBtn = nullptr;

    SidebarFilter m_active;
    QJsonArray m_folders;
    QJsonArray m_tags;
    QJsonArray m_savedSearches;
    int m_allCount = 0;
    int m_pinnedCount = 0;
    int m_todoCount = 0;
    int m_conflictCount = 0;
    int m_trashCount = 0;
    bool m_notebooksExpanded = true;
    bool m_savedSearchesExpanded = true;
    bool m_tagsExpanded = true;
    bool m_showNoteCounts = true;
    QString m_folderSortField = QStringLiteral("title");
    bool m_folderSortReverse = false;
    bool m_syncing = false;
    QSet<QString> m_collapsedFolders;
    QSet<QString> m_collapsedTagGroups;
};
