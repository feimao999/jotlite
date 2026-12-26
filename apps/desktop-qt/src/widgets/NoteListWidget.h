#pragma once

#include <QAbstractListModel>
#include <QAction>
#include <QJsonArray>
#include <QJsonObject>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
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
    };

    explicit NoteListModel(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;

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

    void setPaletteColors(const ThemePalette &p);
    void setDateFormat(const QString &dateFmt, const QString &timeFmt);
    void setCompactDensity(bool compact);
    void setTrashMode(bool isTrash);
    void setNotes(const QJsonArray &notes, bool isTrash = false, bool isSearch = false);
    QString firstNoteId() const { return m_model->entries().isEmpty() ? QString() : m_model->entries().first().id; }
    void setSelectedNoteId(const QString &noteId);
    void setSortState(const QString &field, bool ascending);
    void setUncompletedTodosOnTop(bool onTop);
    bool uncompletedTodosOnTop() const { return m_uncompletedTodosOnTop; }
    void focusSearch();
    void clearSearch();
    QString searchText() const;

signals:
    void newNoteRequested();
    void newTodoRequested();
    void noteSelected(const QString &noteId);
    void todoToggled(const QString &noteId);
    void searchChanged(const QString &query);
    void sortChanged(const QString &field, bool ascending);
    void emptyTrashRequested();
    void restoreNoteRequested(const QString &noteId);
    void purgeNoteRequested(const QString &noteId);
    void noteContextMenuRequested(const QString &noteId, const QPoint &globalPos);

private:
    void updateSortButtons();
    void refreshIcons();

    ThemePalette m_palette;
    QPushButton *m_newNoteBtn = nullptr;
    QPushButton *m_newTodoBtn = nullptr;
    QLineEdit *m_searchInput = nullptr;
    QAction *m_searchIconAct = nullptr;
    QToolButton *m_sortFieldBtn = nullptr;
    QToolButton *m_sortOrderBtn = nullptr;
    QWidget *m_trashBar = nullptr;
    QListView *m_listView = nullptr;
    NoteListModel *m_model = nullptr;
    NoteItemDelegate *m_delegate = nullptr;

    QString m_sortField = QStringLiteral("updated_at");
    bool m_sortAsc = false;
    bool m_uncompletedTodosOnTop = true;
    bool m_isTrash = false;
};
