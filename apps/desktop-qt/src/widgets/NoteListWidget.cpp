#include "NoteListWidget.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <algorithm>

#include "core/DateFormatter.h"
#include "core/I18n.h"
#include "core/IconProvider.h"
#include "core/JoplinSort.h"

// ---------------- NoteListModel ----------------

NoteListModel::NoteListModel(QObject *parent) : QAbstractListModel(parent) {}

int NoteListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_entries.size();
}

QVariant NoteListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size()) {
        return {};
    }
    const auto &e = m_entries.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case TitleRole: return e.title.isEmpty() ? L("无标题", "Untitled") : e.title;
    case IdRole: return e.id;
    case ExcerptRole: return e.excerpt;
    case UpdatedAtRole: return e.updatedAt;
    case DeletedAtRole: return e.deletedAt;
    case IsTodoRole: return e.isTodo;
    case TodoCompletedRole: return e.todoCompleted;
    case TodoDueRole: return e.todoDue;
    case IsConflictRole: return e.isConflict;
    case IsTrashRole: return e.isTrash;
    case IsSearchHitRole: return e.isSearchHit;
    default: return {};
    }
}

Qt::ItemFlags NoteListModel::flags(const QModelIndex &index) const {
    Qt::ItemFlags f = QAbstractListModel::flags(index);
    if (index.isValid()) {
        f |= Qt::ItemIsDragEnabled;
    }
    return f;
}

QStringList NoteListModel::mimeTypes() const {
    return {QStringLiteral("application/x-jotlite-note-ids")};
}

QMimeData *NoteListModel::mimeData(const QModelIndexList &indexes) const {
    auto *md = new QMimeData();
    QStringList ids;
    for (const QModelIndex &idx : indexes) {
        if (!idx.isValid() || idx.column() != 0) continue;
        const QString id = idx.data(IdRole).toString();
        if (!id.isEmpty() && !ids.contains(id)) {
            ids.append(id);
        }
    }
    md->setData(QStringLiteral("application/x-jotlite-note-ids"), ids.join(QLatin1Char('\n')).toUtf8());
    return md;
}

void NoteListModel::setEntries(QList<NoteListEntry> entries) {
    beginResetModel();
    m_entries = std::move(entries);
    endResetModel();
}

int NoteListModel::indexOfId(const QString &noteId) const {
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).id == noteId) return i;
    }
    return -1;
}

// ---------------- NoteItemDelegate (exact Joplin Desktop rendering) ----------------

class NoteItemDelegate : public QStyledItemDelegate {
public:
    explicit NoteItemDelegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) {}

    ThemePalette palette = ThemeManager::paletteFor(QStringLiteral("light"));
    QString dateFormat = QStringLiteral("YYYY/MM/DD");
    QString timeFormat = QStringLiteral("HH:mm");
    bool compact = true;

    static QRect checkboxRectFor(const QRect &itemRect) {
        const int sz = 12;
        return QRect(itemRect.left() + 18, itemRect.top() + (itemRect.height() - sz) / 2, sz, sz);
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &index) const override {
        const bool isSearch = index.data(NoteListModel::IsSearchHitRole).toBool();
        if (compact && !isSearch) {
            return QSize(200, 34);
        }
        return QSize(200, 52);
    }

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);

        const QRect r = opt.rect;
        const bool selected = opt.state & QStyle::State_Selected;
        const bool hovered = opt.state & QStyle::State_MouseOver;

        if (selected) {
            const bool hasFocus = opt.widget && opt.widget->hasFocus() && (opt.state & QStyle::State_Active);
            p->fillRect(r, QColor(hasFocus ? palette.bgSelectedFocused : palette.bgSelected));
        } else if (hovered) {
            p->fillRect(r, QColor(palette.bgHover));
        } else {
            p->fillRect(r, QColor(palette.bgPanel));
        }

        // Joplin-style 5%-indented subtle bottom divider
        p->setPen(QColor(palette.borderSubtle));
        const int inset = qMax(8, r.width() / 20);
        p->drawLine(r.left() + inset, r.bottom(), r.right() - inset, r.bottom());

        const bool isTodo = index.data(NoteListModel::IsTodoRole).toBool();
        const bool completed = index.data(NoteListModel::TodoCompletedRole).toBool();
        const bool isSearch = index.data(NoteListModel::IsSearchHitRole).toBool();
        const bool isConflict = index.data(NoteListModel::IsConflictRole).toBool();
        const qint64 todoDue = index.data(NoteListModel::TodoDueRole).toLongLong();
        const QString title = index.data(NoteListModel::TitleRole).toString();
        const QString excerpt = index.data(NoteListModel::ExcerptRole).toString();
        const qint64 ts = index.data(NoteListModel::UpdatedAtRole).toLongLong();

        int textLeft = r.left() + 18;
        if (isTodo) {
            const QRect cb = checkboxRectFor(r);
            textLeft = cb.right() + 10;

            const QColor uncheckedBorder = palette.isDark ? QColor(QStringLiteral("#7d8590"))
                                                          : QColor(QStringLiteral("#767676"));
            const QColor checkedBlue = palette.isDark ? QColor(palette.accent)
                                                      : QColor(QStringLiteral("#0078d7"));
            p->setPen(QPen(completed ? checkedBlue : uncheckedBorder, 1.1));
            p->setBrush(completed ? checkedBlue : QColor(palette.bg));
            p->drawRoundedRect(QRectF(cb).adjusted(0.5, 0.5, -0.5, -0.5), 2.0, 2.0);

            if (completed) {
                QPen tickPen(QColor(palette.accentFg), 1.45, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
                p->setPen(tickPen);
                p->drawLine(QPointF(cb.left() + 2.8, cb.top() + 6.0), QPointF(cb.left() + 5.1, cb.top() + 8.5));
                p->drawLine(QPointF(cb.left() + 5.1, cb.top() + 8.5), QPointF(cb.left() + 9.4, cb.top() + 3.4));
            }
        }

        // Exact Joplin defaultListRenderer.ts: 12px title, NO strikethrough on completed todos,
        // completed items use `opacity: 0.5`, and clean right-edge overflow clip (no `...`)!
        QFont titleFont = opt.font;
        titleFont.setPixelSize(12);
        titleFont.setWeight(QFont::Normal);
        p->setFont(titleFont);
        QColor textCol(palette.fg);
        if (isTodo && completed) {
            textCol.setAlphaF(0.5);
        }
        p->setPen(textCol);

        int rightLimit = r.right() - 4;
        if (isConflict) {
            const QRect badge(rightLimit - 36, r.top() + 8, 36, 17);
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(palette.warning));
            p->drawRoundedRect(badge, 3, 3);
            p->setPen(QColor("#111111"));
            QFont bf = titleFont;
            bf.setPixelSize(10);
            p->setFont(bf);
            p->drawText(badge, Qt::AlignCenter, L("冲突", "Conf"));
            p->setFont(titleFont);
            p->setPen(completed ? QColor(palette.fgMuted) : QColor(palette.fg));
            rightLimit = badge.left() - 6;
        }
        if (isTodo && !completed && todoDue > 0) {
            const bool overdue = todoDue < QDateTime::currentMSecsSinceEpoch();
            const QColor alarmCol = overdue ? QColor(palette.danger) : QColor(palette.accent);
            const QString dueShort = QDateTime::fromMSecsSinceEpoch(todoDue).toString(QStringLiteral("MM/dd HH:mm"));
            QFont af = titleFont;
            af.setPixelSize(10);
            p->setFont(af);
            const int tw = p->fontMetrics().horizontalAdvance(dueShort);
            const int bw = tw + 16;
            const QRect alarmRect(rightLimit - bw - 2, r.top() + (r.height() - 16) / 2, bw, 16);
            IconProvider::icon(QStringLiteral("history"), alarmCol, 11).paint(
                p, QRect(alarmRect.left(), alarmRect.top() + 2, 11, 11)
            );
            p->setPen(alarmCol);
            p->drawText(QRect(alarmRect.left() + 13, alarmRect.top(), tw + 2, alarmRect.height()),
                        Qt::AlignVCenter | Qt::AlignLeft, dueShort);
            p->setFont(titleFont);
            p->setPen(textCol);
            rightLimit = alarmRect.left() - 6;
        }

        if (compact && !isSearch) {
            const QRect titleRect(textLeft, r.top(), qMax(10, rightLimit - textLeft), r.height());
            p->save();
            p->setClipRect(titleRect);
            p->drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, title);
            p->restore();
        } else {
            const QRect titleRect(textLeft, r.top() + 6, rightLimit - textLeft, 18);
            const QString elided = p->fontMetrics().elidedText(title, Qt::ElideRight, titleRect.width());
            p->drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft, elided);

            QFont subFont = titleFont;
            subFont.setPixelSize(11);
            p->setFont(subFont);
            p->setPen(QColor(palette.fgMuted));
            QString sub = excerpt.simplified();
            if (sub.isEmpty() && ts > 0) {
                sub = DateFormatter::formatDateTime(ts, dateFormat, timeFormat);
            }
            const QRect subRect(textLeft, r.top() + 28, r.right() - 10 - textLeft, 18);
            p->drawText(subRect, Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(sub, Qt::ElideRight, subRect.width()));
        }

        p->restore();
    }
};

// ---------------- NoteListView with checkbox click handling ----------------

class NoteListViewImpl : public QListView {
public:
    explicit NoteListViewImpl(QWidget *parent = nullptr) : QListView(parent) {}
    std::function<void(const QString &)> onCheckboxClick;

protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) {
            const QModelIndex idx = indexAt(event->pos());
            if (idx.isValid() && idx.data(NoteListModel::IsTodoRole).toBool()) {
                const QRect cb = NoteItemDelegate::checkboxRectFor(visualRect(idx)).adjusted(-4, -4, 4, 4);
                if (cb.contains(event->pos())) {
                    if (onCheckboxClick) {
                        onCheckboxClick(idx.data(NoteListModel::IdRole).toString());
                    }
                    event->accept();
                    return;
                }
            }
        }
        QListView::mousePressEvent(event);
    }
};

// ---------------- NoteListWidget ----------------

NoteListWidget::NoteListWidget(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("NoteListWidget"));
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumWidth(210);
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Exact Joplin NoteListControls (measured: 11px top / 10px bottom pad, 7px gap, 27px buttons, 26px search)
    auto *header = new QWidget(this);
    auto *headerLayout = new QVBoxLayout(header);
    headerLayout->setContentsMargins(10, 11, 10, 10);
    headerLayout->setSpacing(7);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);
    m_newNoteBtn = new QPushButton(L(" 新建笔记", " New note"), this);
    m_newNoteBtn->setObjectName(QStringLiteral("NewNoteBtn"));
    m_newNoteBtn->setIconSize(QSize(10, 10));
    m_newNoteBtn->setCursor(Qt::PointingHandCursor);
    connect(m_newNoteBtn, &QPushButton::clicked, this, &NoteListWidget::newNoteRequested);

    m_newTodoBtn = new QPushButton(L(" 新建待办", " New to-do"), this);
    m_newTodoBtn->setObjectName(QStringLiteral("NewTodoBtn"));
    m_newTodoBtn->setIconSize(QSize(10, 10));
    m_newTodoBtn->setCursor(Qt::PointingHandCursor);
    connect(m_newTodoBtn, &QPushButton::clicked, this, &NoteListWidget::newTodoRequested);

    btnRow->addWidget(m_newNoteBtn, 1);
    btnRow->addWidget(m_newTodoBtn, 1);
    headerLayout->addLayout(btnRow);

    auto *searchRow = new QHBoxLayout();
    searchRow->setSpacing(6);

    m_searchInput = new QLineEdit(this);
    m_searchInput->setObjectName(QStringLiteral("SearchInput"));
    m_searchInput->setPlaceholderText(L("搜索……", "Search…"));
    m_searchInput->setClearButtonEnabled(true);
    m_searchIconAct = m_searchInput->addAction(QIcon(), QLineEdit::TrailingPosition);
    connect(m_searchInput, &QLineEdit::textChanged, this, &NoteListWidget::searchChanged);

    // Joined flush Joplin sort pair (0px spacing between left and right!)
    auto *sortPair = new QHBoxLayout();
    sortPair->setContentsMargins(0, 0, 0, 0);
    sortPair->setSpacing(0);

    m_sortFieldBtn = new QToolButton(this);
    m_sortFieldBtn->setObjectName(QStringLiteral("SortFieldBtn"));
    m_sortFieldBtn->setFixedSize(28, 26);
    m_sortFieldBtn->setIconSize(QSize(15, 15));
    m_sortFieldBtn->setCursor(Qt::PointingHandCursor);
    connect(m_sortFieldBtn, &QToolButton::clicked, this, [this]() {
        if (m_sortField == QStringLiteral("updated_at")) {
            m_sortField = QStringLiteral("created_at");
        } else if (m_sortField == QStringLiteral("created_at")) {
            m_sortField = QStringLiteral("title");
        } else {
            m_sortField = QStringLiteral("updated_at");
        }
        updateSortButtons();
        emit sortChanged(m_sortField, m_sortAsc);
    });

    m_sortOrderBtn = new QToolButton(this);
    m_sortOrderBtn->setObjectName(QStringLiteral("SortOrderBtn"));
    m_sortOrderBtn->setFixedSize(22, 26);
    m_sortOrderBtn->setIconSize(QSize(15, 15));
    m_sortOrderBtn->setCursor(Qt::PointingHandCursor);
    connect(m_sortOrderBtn, &QToolButton::clicked, this, [this]() {
        m_sortAsc = !m_sortAsc;
        updateSortButtons();
        emit sortChanged(m_sortField, m_sortAsc);
    });

    sortPair->addWidget(m_sortFieldBtn);
    sortPair->addWidget(m_sortOrderBtn);

    searchRow->addWidget(m_searchInput, 1);
    searchRow->addLayout(sortPair);
    headerLayout->addLayout(searchRow);
    root->addWidget(header);

    // Trash bar
    m_trashBar = new QWidget(this);
    m_trashBar->setVisible(false);
    auto *trashLayout = new QHBoxLayout(m_trashBar);
    trashLayout->setContentsMargins(8, 4, 8, 6);
    auto *trashLabel = new QLabel(L("回收站中的笔记", "Notes in trash"), m_trashBar);
    trashLabel->setStyleSheet(QStringLiteral("font-size: 11px;"));
    auto *emptyBtn = new QPushButton(L("清空回收站", "Empty trash"), m_trashBar);
    emptyBtn->setProperty("danger", true);
    emptyBtn->setCursor(Qt::PointingHandCursor);
    connect(emptyBtn, &QPushButton::clicked, this, &NoteListWidget::emptyTrashRequested);
    trashLayout->addWidget(trashLabel);
    trashLayout->addStretch();
    trashLayout->addWidget(emptyBtn);
    root->addWidget(m_trashBar);

    // List view
    m_model = new NoteListModel(this);
    m_delegate = new NoteItemDelegate(this);

    auto *lv = new NoteListViewImpl(this);
    lv->onCheckboxClick = [this](const QString &noteId) {
        emit todoToggled(noteId);
    };
    m_listView = lv;
    m_listView->setModel(m_model);
    m_listView->setItemDelegate(m_delegate);
    m_listView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_listView->setDragEnabled(true);
    m_listView->setDragDropMode(QAbstractItemView::DragOnly);
    m_listView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_listView->setMouseTracking(true);
    m_listView->setContextMenuPolicy(Qt::CustomContextMenu);

    connect(m_listView->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex &current, const QModelIndex &) {
                if (current.isValid()) {
                    emit noteSelected(current.data(NoteListModel::IdRole).toString());
                }
            });
    connect(m_listView, &QListView::customContextMenuRequested, this, [this](const QPoint &pos) {
        const QModelIndex idx = m_listView->indexAt(pos);
        if (idx.isValid()) {
            if (!m_listView->selectionModel()->isSelected(idx)) {
                m_listView->setCurrentIndex(idx);
            }
            emit noteContextMenuRequested(
                idx.data(NoteListModel::IdRole).toString(),
                m_listView->viewport()->mapToGlobal(pos)
            );
        }
    });

    root->addWidget(m_listView, 1);
    refreshIcons();
    updateSortButtons();
}

void NoteListWidget::setPaletteColors(const ThemePalette &p) {
    m_palette = p;
    m_delegate->palette = p;
    refreshIcons();
    updateSortButtons();
    m_listView->viewport()->update();
}

void NoteListWidget::refreshIcons() {
    m_newNoteBtn->setIcon(IconProvider::icon(QStringLiteral("plus-bold"), m_palette.accentFg, 11));
    m_newTodoBtn->setIcon(IconProvider::icon(QStringLiteral("plus-bold"), m_palette.accent, 11));
    m_searchIconAct->setIcon(IconProvider::icon(QStringLiteral("search"), m_palette.accent, 14));
}

void NoteListWidget::setDateFormat(const QString &dateFmt, const QString &timeFmt) {
    m_delegate->dateFormat = dateFmt;
    m_delegate->timeFormat = timeFmt;
    m_listView->viewport()->update();
}

void NoteListWidget::setCompactDensity(bool compact) {
    m_delegate->compact = compact;
    m_listView->doItemsLayout();
}

void NoteListWidget::setTrashMode(bool isTrash) {
    m_isTrash = isTrash;
    m_trashBar->setVisible(isTrash);
}

void NoteListWidget::setNotes(const QJsonArray &notes, bool isTrash, bool isSearch) {
    m_isTrash = isTrash;
    m_trashBar->setVisible(isTrash);

    QList<NoteListEntry> entries;
    entries.reserve(notes.size());
    for (const QJsonValue &v : notes) {
        const QJsonObject o = v.toObject();
        NoteListEntry e;
        if (isSearch) {
            e.id = o.value(QStringLiteral("note_id")).toString();
            e.title = o.value(QStringLiteral("title")).toString();
            QString snip = o.value(QStringLiteral("snippet")).toString();
            snip.remove(QStringLiteral("<mark>")).remove(QStringLiteral("</mark>"));
            e.excerpt = snip;
            e.updatedAt = o.value(QStringLiteral("updated_time")).toInteger();
            e.isSearchHit = true;
        } else {
            e.id = o.value(QStringLiteral("id")).toString();
            e.title = o.value(QStringLiteral("title")).toString();
            e.excerpt = o.value(QStringLiteral("excerpt")).toString();
            e.updatedAt = o.value(QStringLiteral("updated_time")).toInteger();
            e.deletedAt = o.value(QStringLiteral("deleted_time")).toInteger();
            e.isTodo = o.value(QStringLiteral("is_todo")).toBool();
            e.todoCompleted = o.value(QStringLiteral("todo_completed")).toInteger() > 0;
            e.todoDue = o.value(QStringLiteral("todo_due")).toInteger();
            e.isConflict = o.value(QStringLiteral("is_conflict")).toBool();
            e.isTrash = isTrash;
        }
        if (!isTrash && !isSearch && !m_showCompletedTodos && e.isTodo && e.todoCompleted) {
            continue;
        }
        entries.append(std::move(e));
    }
    // Exact Joplin `Note.sortNotes(notes, orders, uncompletedTodosOnTop)` (packages/lib/models/Note.ts:334)
    if (!isSearch && !isTrash) {
        const bool todosTop = m_uncompletedTodosOnTop;
        auto noteOnTop = [todosTop](const NoteListEntry &e) {
            return todosTop && e.isTodo && !e.todoCompleted;
        };
        if (m_sortField == QStringLiteral("title")) {
            const QCollator collator = JoplinSort::makeCollator();
            const bool asc = m_sortAsc;
            std::stable_sort(entries.begin(), entries.end(), [&](const NoteListEntry &a, const NoteListEntry &b) {
                const bool aTop = noteOnTop(a);
                const bool bTop = noteOnTop(b);
                if (aTop != bTop) return aTop;
                const int cmp = JoplinSort::compareNatural(a.title, b.title, collator);
                if (cmp != 0) {
                    return asc ? (cmp < 0) : (cmp > 0);
                }
                if (a.updatedAt != b.updatedAt) {
                    return a.updatedAt < b.updatedAt;
                }
                return a.id < b.id;
            });
        } else if (todosTop) {
            std::stable_partition(entries.begin(), entries.end(), noteOnTop);
        }
    }
    m_model->setEntries(std::move(entries));
}

void NoteListWidget::setUncompletedTodosOnTop(bool onTop) {
    m_uncompletedTodosOnTop = onTop;
}

void NoteListWidget::setShowCompletedTodos(bool show) {
    m_showCompletedTodos = show;
}

QStringList NoteListWidget::selectedNoteIds() const {
    QStringList ids;
    if (!m_listView || !m_listView->selectionModel()) return ids;
    for (const QModelIndex &idx : m_listView->selectionModel()->selectedRows()) {
        const QString id = idx.data(NoteListModel::IdRole).toString();
        if (!id.isEmpty() && !ids.contains(id)) {
            ids.append(id);
        }
    }
    return ids;
}

void NoteListWidget::setSelectedNoteId(const QString &noteId) {
    const int row = m_model->indexOfId(noteId);
    if (row >= 0) {
        const QModelIndex idx = m_model->index(row);
        m_listView->selectionModel()->blockSignals(true);
        m_listView->setCurrentIndex(idx);
        m_listView->selectionModel()->blockSignals(false);
    } else {
        m_listView->clearSelection();
    }
}

void NoteListWidget::setSortState(const QString &field, bool ascending) {
    m_sortField = field;
    m_sortAsc = ascending;
    updateSortButtons();
}

void NoteListWidget::focusSearch() {
    m_searchInput->setFocus();
    m_searchInput->selectAll();
}

void NoteListWidget::clearSearch() {
    m_searchInput->clear();
}

QString NoteListWidget::searchText() const {
    return m_searchInput->text();
}

void NoteListWidget::updateSortButtons() {
    if (m_sortField == QStringLiteral("created_at")) {
        m_sortFieldBtn->setIcon(IconProvider::icon(QStringLiteral("sort-created"), m_palette.accent, 13));
        m_sortFieldBtn->setToolTip(L("排序：创建时间", "Sort: Created"));
    } else if (m_sortField == QStringLiteral("title")) {
        m_sortFieldBtn->setIcon(IconProvider::icon(QStringLiteral("sort-title"), m_palette.accent, 15));
        m_sortFieldBtn->setToolTip(L("排序：标题", "Sort: Title"));
    } else {
        m_sortFieldBtn->setIcon(IconProvider::icon(QStringLiteral("sort-updated"), m_palette.accent, 13));
        m_sortFieldBtn->setToolTip(L("排序：更新时间", "Sort: Updated"));
    }
    // Match Joplin NoteListControls.tsx:210 — ASC (A->Z / natural top-to-bottom) shows ↓, DESC (reverse) shows ↑
    m_sortOrderBtn->setIcon(IconProvider::icon(
        m_sortAsc ? QStringLiteral("arrow-down") : QStringLiteral("arrow-up"),
        m_palette.accent,
        13
    ));
    m_sortOrderBtn->setToolTip(m_sortAsc ? L("升序 (↓)", "Ascending (↓)") : L("降序 (↑)", "Descending (↑)"));
}
