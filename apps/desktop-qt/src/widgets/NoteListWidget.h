#pragma once

#include <QAbstractListModel>
#include <QAction>
#include <QFrame>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QPair>
#include <QPushButton>
#include <QSet>
#include <QToolButton>
#include <QWidget>

#include "core/ThemeManager.h"

struct NoteListEntry {
    QString id;
    QString title;
    QString excerpt;
    qint64 updatedAt = 0;
    qint64 deletedAt = 0;
    bool isTodo = false;
    bool todoCompleted = false;
    qint64 todoDue = 0;
    bool isConflict = false;
    bool isTrash = false;
    bool isSearchHit = false;
    bool isPinned = false;
    bool isFolder = false;
    int folderNoteCount = 0;
    double order = 0.0;
};

class NoteListModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        TitleRole,
        ExcerptRole,
        UpdatedAtRole,
        DeletedAtRole,
        IsTodoRole,
        TodoCompletedRole,
        TodoDueRole,
        IsConflictRole,
        IsTrashRole,
        IsSearchHitRole,
        IsPinnedRole,
        IsFolderRole,
        FolderNoteCountRole,
        OrderRole,
    };

    explicit NoteListModel(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    QStringList mimeTypes() const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;

    void setEntries(QList<NoteListEntry> entries);
    const QList<NoteListEntry> &entries() const { return m_entries; }
    int indexOfId(const QString &noteId) const;

private:
    QList<NoteListEntry> m_entries;
};

class NoteItemDelegate;

class NoteListWidget : public QWidget {
    Q_OBJECT
public:
    explicit NoteListWidget(QWidget *parent = nullptr);
    ~NoteListWidget() override;

    void setPaletteColors(const ThemePalette &p);
    void setDateFormat(const QString &dateFmt, const QString &timeFmt);
    void setCompactDensity(bool compact);
    void setTrashMode(bool isTrash);
    void setNotes(const QJsonArray &notes, bool isTrash = false, bool isSearch = false);
    void setPinnedNoteIds(const QSet<QString> &pinnedIds);
    void setSearchContext(const QList<QPair<QString, QString>> &notebooks, const QStringList &tags);
    void insertSearchTemplate(const QString &syntax);
    bool isFilterPopupVisible() const;
    QStringList activeFilterChips() const { return m_activeChips; }
    QString firstNoteId() const;
    bool containsNoteId(const QString &noteId) const { return !noteId.isEmpty() && m_model->indexOfId(noteId) >= 0; }
    bool isFolderItem(const QString &itemId) const;
    void setSelectedNoteId(const QString &noteId);
    QStringList selectedNoteIds() const;
    void setSortState(const QString &field, bool ascending);
    void setUncompletedTodosOnTop(bool onTop);
    bool uncompletedTodosOnTop() const { return m_uncompletedTodosOnTop; }
    void setShowCompletedTodos(bool show);
    bool showCompletedTodos() const { return m_showCompletedTodos; }
    void focusSearch();
    void clearSearch();
    QString searchText() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void newNoteRequested();
    void newTodoRequested();
    void noteSelected(const QString &noteId);
    void selectionIdsChanged(const QStringList &noteIds);
    void todoToggled(const QString &noteId);
    void searchChanged(const QString &query);
    void saveSearchRequested(const QString &query);
    void searchHelpRequested();
    void sortChanged(const QString &field, bool ascending);
    void notesReordered(const QStringList &orderedIds);
    void emptyTrashRequested();
    void restoreNoteRequested(const QString &noteId);
    void purgeNoteRequested(const QString &noteId);
    void noteContextMenuRequested(const QString &noteId, const QPoint &globalPos);

private:
    void updateSortButtons();
    void refreshIcons();
    void updateSearchTrailingIcon();
    void rebuildFilterChipsUi();
    void promoteCompleteTokensToChips();
    void addFilterChip(const QString &token);
    void removeFilterChip(int index);
    QString combinedSearchQuery(const QString &rawInput) const;
    void buildFilterPopup();
    void applyFilterPopupTheme();
    void updateFilterPopup(bool forceAll);
    void hideFilterPopup();
    void applyFilterPopupItem(QListWidgetItem *item);
    void applyFilterChoice(const QString &insertText, int cursorBack, bool keepOpen);
    void emitEffectiveSearch();

    ThemePalette m_palette;
    QPushButton *m_newNoteBtn = nullptr;
    QPushButton *m_newTodoBtn = nullptr;
    QLineEdit *m_searchInput = nullptr;
    QAction *m_searchIconAct = nullptr;
    QAction *m_searchHelpAct = nullptr;
    QAction *m_saveSearchAct = nullptr;
    QWidget *m_chipsBar = nullptr;
    QLayout *m_chipsLayout = nullptr;
    QStringList m_activeChips;
    QFrame *m_filterPopup = nullptr;
    QLabel *m_filterHeader = nullptr;
    QListWidget *m_filterList = nullptr;
    int m_replaceStart = 0;
    int m_replaceEnd = 0;
    bool m_applyingPopup = false;
    QList<QPair<QString, QString>> m_searchNotebooks;
    QStringList m_searchTags;
    QSet<QString> m_pinnedNoteIds;

    QToolButton *m_sortFieldBtn = nullptr;
    QToolButton *m_sortOrderBtn = nullptr;
    QWidget *m_trashBar = nullptr;
    QListView *m_listView = nullptr;
    NoteListModel *m_model = nullptr;
    NoteItemDelegate *m_delegate = nullptr;

    QString m_sortField = QStringLiteral("updated_at");
    bool m_sortAsc = false;
    bool m_uncompletedTodosOnTop = true;
    bool m_showCompletedTodos = true;
    bool m_isTrash = false;
};
