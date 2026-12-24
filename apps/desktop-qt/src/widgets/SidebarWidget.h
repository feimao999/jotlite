#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QWidget>

#include "core/ThemeManager.h"

struct SidebarFilter {
    enum Kind { All, Todos, Folder, Tag, Conflicts, Trash };
    Kind kind = All;
    QString id;
    QString label;
};

class SidebarWidget : public QWidget {
    Q_OBJECT
public:
    explicit SidebarWidget(QWidget *parent = nullptr);

    void setTheme(const ThemePalette &palette);
    void setCounts(int allNotes, int openTodos, int conflicts, int trash);
    void setFolders(const QJsonArray &folders);
    void setTags(const QJsonArray &tags);
    void setActiveFilter(const SidebarFilter &filter);
    void setSyncStatus(const QString &shortText, const QString &detailsText, bool syncing);

signals:
    void filterSelected(const SidebarFilter &filter);
    void createFolderRequested(const QString &parentId);
    void renameFolderRequested(const QString &folderId, const QString &currentTitle);
    void deleteFolderRequested(const QString &folderId, const QString &title);
    void exportFolderRequested(const QString &folderId, const QString &title);
    void renameTagRequested(const QString &tagId, const QString &currentTitle);
    void deleteTagRequested(const QString &tagId, const QString &title);
    void syncNowRequested();
    void openSettingsRequested();

private:
    void refreshIcons();
    void updateActiveStyles();
    void onTreeItemClicked(QTreeWidgetItem *item, int column);
    void onTreeContextMenu(const QPoint &pos);

    ThemePalette m_palette;

    QPushButton *m_allBtn = nullptr;
    QPushButton *m_todosBtn = nullptr;
    QPushButton *m_notebooksHeaderBtn = nullptr;
    QPushButton *m_addNbBtn = nullptr;
    QTreeWidget *m_folderTree = nullptr;
    QPushButton *m_tagsHeaderBtn = nullptr;
    QTreeWidget *m_tagTree = nullptr;
    QPushButton *m_conflictsBtn = nullptr;
    QPushButton *m_trashBtn = nullptr;

    QLabel *m_syncStatusLabel = nullptr;
    QLabel *m_syncDetailsLabel = nullptr;
    QPushButton *m_syncBtn = nullptr;
    QPushButton *m_settingsBtn = nullptr;

    SidebarFilter m_active;
    bool m_notebooksExpanded = true;
    bool m_tagsExpanded = true;
    bool m_detailsExpanded = false;
};
