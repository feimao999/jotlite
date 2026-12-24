#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QWidget>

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
    void updateActiveStyles();
    void onTreeItemClicked(QTreeWidgetItem *item, int column);
    void onTreeContextMenu(const QPoint &pos);

    QPushButton *m_allBtn = nullptr;
    QPushButton *m_todosBtn = nullptr;
    QTreeWidget *m_tree = nullptr;
    QTreeWidgetItem *m_notebooksRoot = nullptr;
    QTreeWidgetItem *m_tagsRoot = nullptr;
    QPushButton *m_conflictsBtn = nullptr;
    QPushButton *m_trashBtn = nullptr;

    QLabel *m_syncStatusLabel = nullptr;
    QLabel *m_syncDetailsLabel = nullptr;
    QPushButton *m_syncBtn = nullptr;
    QPushButton *m_settingsBtn = nullptr;

    SidebarFilter m_active;
    bool m_detailsExpanded = false;
    QString m_lastSyncDetails;
};
