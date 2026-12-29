#include "NoteListWidget.h"

#include <QApplication>
#include <QDateTime>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

#include "core/DateFormatter.h"
#include "core/I18n.h"
#include "core/IconProvider.h"
#include "core/JoplinSort.h"

namespace {
constexpr int RoleFilterInsert = Qt::UserRole + 1;
constexpr int RoleFilterCursorBack = Qt::UserRole + 2;
constexpr int RoleFilterKeepOpen = Qt::UserRole + 3;

QString quoteSearchValue(const QString &val) {
    QString clean = val.trimmed();
    clean.replace(QLatin1Char('"'), QLatin1Char('\''));
    if (clean.isEmpty()) return {};
    for (const QChar ch : clean) {
        if (ch.isSpace()) {
            return QLatin1Char('"') + clean + QLatin1Char('"');
        }
    }
    return clean;
}
} // namespace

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
    case OrderRole: return e.order;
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

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override {
        return compact ? QSize(200, 34) : QSize(200, 52);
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

        if (compact) {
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

// ---------------- NoteListView with checkbox click & internal drag reorder ----------------

class NoteListViewImpl : public QListView {
public:
    static constexpr const char *kNoteIdsMime = "application/x-jotlite-note-ids";

    explicit NoteListViewImpl(QWidget *parent = nullptr) : QListView(parent) {
        setAcceptDrops(true);
    }
    bool allowInternalReorder = true;
    QColor dropAccent = QColor(QStringLiteral("#3b82f6"));
    std::function<void(const QString &)> onCheckboxClick;
    std::function<void(const QStringList &, int)> onInternalReorderDrop;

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

    int dropRowForPoint(const QPoint &pt) const {
        if (!model() || model()->rowCount() == 0) return 0;
        const QModelIndex idx = indexAt(pt);
        if (!idx.isValid()) return model()->rowCount();
        const QRect r = visualRect(idx);
        return (pt.y() > r.center().y()) ? (idx.row() + 1) : idx.row();
    }

    void dragEnterEvent(QDragEnterEvent *event) override {
        if (allowInternalReorder && event->source() == this &&
            event->mimeData() && event->mimeData()->hasFormat(QString::fromLatin1(kNoteIdsMime))) {
            event->acceptProposedAction();
            return;
        }
        QListView::dragEnterEvent(event);
    }

    void dragLeaveEvent(QDragLeaveEvent *event) override {
        m_dropRow = -1;
        viewport()->update();
        QListView::dragLeaveEvent(event);
    }

    void dragMoveEvent(QDragMoveEvent *event) override {
        if (allowInternalReorder && event->source() == this &&
            event->mimeData() && event->mimeData()->hasFormat(QString::fromLatin1(kNoteIdsMime))) {
            m_dropRow = dropRowForPoint(event->position().toPoint());
            event->acceptProposedAction();
            viewport()->update();
            return;
        }
        m_dropRow = -1;
        viewport()->update();
        QListView::dragMoveEvent(event);
    }

    void dropEvent(QDropEvent *event) override {
        const int targetRow = m_dropRow;
        m_dropRow = -1;
        viewport()->update();
        if (allowInternalReorder && event->source() == this &&
            event->mimeData() && event->mimeData()->hasFormat(QString::fromLatin1(kNoteIdsMime))) {
            const QString raw = QString::fromUtf8(event->mimeData()->data(QString::fromLatin1(kNoteIdsMime)));
            const QStringList draggedIds = raw.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            if (!draggedIds.isEmpty() && targetRow >= 0 && onInternalReorderDrop) {
                onInternalReorderDrop(draggedIds, targetRow);
                event->acceptProposedAction();
                return;
            }
        }
        QListView::dropEvent(event);
    }

    void paintEvent(QPaintEvent *event) override {
        QListView::paintEvent(event);
        if (m_dropRow < 0 || !model() || model()->rowCount() == 0) return;
        int y = 2;
        if (m_dropRow < model()->rowCount()) {
            y = visualRect(model()->index(m_dropRow, 0)).top();
        } else {
            y = visualRect(model()->index(model()->rowCount() - 1, 0)).bottom();
        }
        QPainter p(viewport());
        p.setPen(QPen(dropAccent, 2.2));
        p.drawLine(8, y, viewport()->width() - 8, y);
    }

private:
    int m_dropRow = -1;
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
    m_searchInput->setPlaceholderText(L("搜索…… (输入 / 召唤筛选)", "Search… (type / for filters)"));
    m_searchInput->setClearButtonEnabled(true);
    m_searchHelpAct = m_searchInput->addAction(QIcon(), QLineEdit::TrailingPosition);
    m_searchHelpAct->setToolTip(L("快捷筛选模板 (输入 / 或按 Ctrl+Space 召唤)", "Quick search filters (type / or Ctrl+Space)"));
    connect(m_searchHelpAct, &QAction::triggered, this, [this]() {
        if (isFilterPopupVisible()) {
            hideFilterPopup();
        } else {
            m_searchInput->setFocus();
            updateFilterPopup(true);
        }
    });
    m_searchIconAct = m_searchInput->addAction(QIcon(), QLineEdit::TrailingPosition);
    m_searchInput->installEventFilter(this);
    qApp->installEventFilter(this);
    buildFilterPopup();
    connect(m_searchInput, &QLineEdit::textChanged, this, [this](const QString &) {
        if (m_applyingPopup) return;
        updateFilterPopup(false);
        emitEffectiveSearch();
    });
    connect(m_searchInput, &QLineEdit::cursorPositionChanged, this, [this](int, int) {
        if (!m_applyingPopup && isFilterPopupVisible()) {
            updateFilterPopup(false);
        }
    });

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
        } else if (m_sortField == QStringLiteral("title")) {
            m_sortField = QStringLiteral("order");
            m_sortAsc = true;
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
    lv->onInternalReorderDrop = [this](const QStringList &draggedIds, int targetRow) {
        const auto curEntries = m_model->entries();
        if (curEntries.isEmpty()) return;
        QList<NoteListEntry> remaining;
        QList<NoteListEntry> moved;
        int adjustedTarget = targetRow;
        for (int i = 0; i < curEntries.size(); ++i) {
            if (draggedIds.contains(curEntries[i].id)) {
                moved.append(curEntries[i]);
                if (i < targetRow) --adjustedTarget;
            } else {
                remaining.append(curEntries[i]);
            }
        }
        if (moved.isEmpty()) return;
        adjustedTarget = qBound(0, adjustedTarget, remaining.size());
        for (int i = 0; i < moved.size(); ++i) {
            remaining.insert(adjustedTarget + i, moved[i]);
        }
        QStringList orderedIds;
        orderedIds.reserve(remaining.size());
        for (int i = 0; i < remaining.size(); ++i) {
            remaining[i].order = static_cast<double>((i + 1) * 1000);
            orderedIds.append(remaining[i].id);
        }
        m_model->setEntries(std::move(remaining));
        m_sortField = QStringLiteral("order");
        m_sortAsc = true;
        updateSortButtons();
        emit notesReordered(orderedIds);
    };
    m_listView = lv;
    m_listView->setModel(m_model);
    m_listView->setItemDelegate(m_delegate);
    m_listView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_listView->setDragEnabled(true);
    m_listView->setDragDropMode(QAbstractItemView::DragDrop);
    m_listView->setDefaultDropAction(Qt::MoveAction);
    m_listView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_listView->setMouseTracking(true);
    m_listView->setContextMenuPolicy(Qt::CustomContextMenu);

    connect(m_listView->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex &current, const QModelIndex &) {
                if (current.isValid()) {
                    emit noteSelected(current.data(NoteListModel::IdRole).toString());
                }
            });
    connect(m_listView->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this](const QItemSelection &, const QItemSelection &) {
                emit selectionIdsChanged(selectedNoteIds());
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

NoteListWidget::~NoteListWidget() {
    if (qApp) {
        qApp->removeEventFilter(this);
    }
}

void NoteListWidget::setPaletteColors(const ThemePalette &p) {
    m_palette = p;
    m_delegate->palette = p;
    static_cast<NoteListViewImpl *>(m_listView)->dropAccent = QColor(p.accent);
    applyFilterPopupTheme();
    refreshIcons();
    updateSortButtons();
    m_listView->viewport()->update();
}

void NoteListWidget::refreshIcons() {
    m_newNoteBtn->setIcon(IconProvider::icon(QStringLiteral("plus-bold"), m_palette.accentFg, 11));
    m_newTodoBtn->setIcon(IconProvider::icon(QStringLiteral("plus-bold"), m_palette.accent, 11));
    m_searchIconAct->setIcon(IconProvider::icon(QStringLiteral("search"), m_palette.accent, 14));
    if (m_searchHelpAct) {
        m_searchHelpAct->setIcon(IconProvider::icon(QStringLiteral("filter"), m_palette.fgMuted, 12));
    }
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
    static_cast<NoteListViewImpl *>(m_listView)->allowInternalReorder = (!isTrash && !isSearch);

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
            e.isTodo = o.value(QStringLiteral("is_todo")).toBool();
            e.todoCompleted = o.value(QStringLiteral("todo_completed")).toInteger() > 0;
            e.todoDue = o.value(QStringLiteral("todo_due")).toInteger();
            e.isConflict = o.value(QStringLiteral("is_conflict")).toBool();
            e.isSearchHit = true;
        } else {
            e.id = o.value(QStringLiteral("id")).toString();
            e.title = o.value(QStringLiteral("title")).toString();
            e.excerpt = o.value(QStringLiteral("excerpt")).toString();
            e.updatedAt = o.value(QStringLiteral("user_updated_time")).toInteger(
                o.value(QStringLiteral("updated_time")).toInteger()
            );
            e.deletedAt = o.value(QStringLiteral("deleted_time")).toInteger();
            e.isTodo = o.value(QStringLiteral("is_todo")).toBool();
            e.todoCompleted = o.value(QStringLiteral("todo_completed")).toInteger() > 0;
            e.todoDue = o.value(QStringLiteral("todo_due")).toInteger();
            e.isConflict = o.value(QStringLiteral("is_conflict")).toBool();
            e.isTrash = isTrash;
            e.order = o.value(QStringLiteral("order")).toDouble(0.0);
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
    hideFilterPopup();
    m_searchInput->clear();
}

QString NoteListWidget::searchText() const {
    return m_searchInput->text();
}

void NoteListWidget::setSearchContext(const QList<QPair<QString, QString>> &notebooks, const QStringList &tags) {
    m_searchNotebooks = notebooks;
    m_searchTags = tags;
}

void NoteListWidget::insertSearchTemplate(const QString &syntax) {
    if (syntax.isEmpty()) return;
    QString cur = m_searchInput->text();
    if (!cur.isEmpty() && !cur.endsWith(QLatin1Char(' '))) {
        cur += QLatin1Char(' ');
    }
    const int baseLen = cur.length();
    cur += syntax;
    m_applyingPopup = true;
    m_searchInput->setText(cur);
    if (syntax == QStringLiteral("\"\"")) {
        m_searchInput->setCursorPosition(baseLen + 1);
    } else {
        m_searchInput->setCursorPosition(cur.length());
    }
    m_applyingPopup = false;
    m_searchInput->setFocus();
    updateFilterPopup(false);
    emitEffectiveSearch();
}

bool NoteListWidget::isFilterPopupVisible() const {
    return m_filterPopup && m_filterPopup->isVisible();
}

void NoteListWidget::buildFilterPopup() {
    m_filterPopup = new QFrame(this, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    m_filterPopup->setAttribute(Qt::WA_ShowWithoutActivating, true);
    m_filterPopup->setObjectName(QStringLiteral("SearchFilterPopup"));

    auto *lay = new QVBoxLayout(m_filterPopup);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->setSpacing(4);

    m_filterHeader = new QLabel(m_filterPopup);
    m_filterHeader->setStyleSheet(QStringLiteral("font-size: 11px; padding: 2px 6px;"));
    lay->addWidget(m_filterHeader);

    m_filterList = new QListWidget(m_filterPopup);
    m_filterList->setFocusPolicy(Qt::NoFocus);
    m_filterList->setMouseTracking(true);
    m_filterList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_filterList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_filterList->setIconSize(QSize(13, 13));
    connect(m_filterList, &QListWidget::itemClicked, this, &NoteListWidget::applyFilterPopupItem);
    lay->addWidget(m_filterList, 1);

    applyFilterPopupTheme();
}

void NoteListWidget::applyFilterPopupTheme() {
    if (!m_filterPopup) return;
    m_filterPopup->setStyleSheet(QStringLiteral(
        "QFrame#SearchFilterPopup { background: %1; border: 1px solid %2; border-radius: 6px; }"
        "QListWidget { background: transparent; color: %3; border: none; outline: none; font-size: 12px; }"
        "QListWidget::item { padding: 5px 8px; border-radius: 4px; }"
        "QListWidget::item:hover { background: %4; }"
        "QListWidget::item:selected { background: %5; color: %3; }"
    ).arg(m_palette.bg, m_palette.border, m_palette.fg, m_palette.bgHover, m_palette.bgSelected));
    if (m_filterHeader) {
        m_filterHeader->setStyleSheet(QStringLiteral("font-size: 11px; color: %1; padding: 2px 6px;").arg(m_palette.fgMuted));
    }
}

void NoteListWidget::hideFilterPopup() {
    if (m_filterPopup && m_filterPopup->isVisible()) {
        m_filterPopup->hide();
    }
}

void NoteListWidget::emitEffectiveSearch() {
    QString raw = m_searchInput->text();
    if (isFilterPopupVisible()) {
        // While picking a `/` command or a bare `operator:` value in the popup, omit the incomplete trailing token
        if (m_replaceStart >= 0 && m_replaceEnd <= raw.length() && m_replaceStart < m_replaceEnd) {
            const QString tok = raw.mid(m_replaceStart, m_replaceEnd - m_replaceStart);
            if (tok.startsWith(QLatin1Char('/')) || tok.endsWith(QLatin1Char(':')) || tok == QStringLiteral("-")) {
                raw = (raw.left(m_replaceStart) + raw.mid(m_replaceEnd)).trimmed();
            }
        }
    }
    emit searchChanged(raw.trimmed());
}

void NoteListWidget::updateFilterPopup(bool forceAll) {
    if (!m_filterPopup || !m_searchInput) return;

    const QString text = m_searchInput->text();
    const int curPos = qBound(0, m_searchInput->cursorPosition(), text.length());

    // Locate whitespace-delimited token around cursor (respecting quotes)
    int tokStart = 0;
    int tokEnd = text.length();
    bool inQuote = false;
    for (int i = 0; i < text.length(); ++i) {
        const QChar c = text.at(i);
        if (c == QLatin1Char('"')) {
            inQuote = !inQuote;
        } else if (c.isSpace() && !inQuote) {
            if (i < curPos) {
                tokStart = i + 1;
            } else {
                tokEnd = i;
                break;
            }
        }
    }

    const QString typedPrefix = text.mid(tokStart, curPos - tokStart);
    const QColor icCol(m_palette.fgMuted);
    const QColor accentCol(m_palette.accent);

    m_filterList->clear();
    auto addCandidate = [this](const QIcon &ic, const QString &label, const QString &insertText,
                               int cursorBack = 0, bool keepOpen = false) {
        auto *it = new QListWidgetItem(ic, label, m_filterList);
        it->setData(RoleFilterInsert, insertText);
        it->setData(RoleFilterCursorBack, cursorBack);
        it->setData(RoleFilterKeepOpen, keepOpen);
    };

    // 1. Dynamic Notebook completion (`notebook:` / `-notebook:`)
    static const QRegularExpression nbRe(QStringLiteral("^(-?)(?:notebook|folder):(.*)$"), QRegularExpression::CaseInsensitiveOption);
    if (const auto m = nbRe.match(typedPrefix); m.hasMatch()) {
        const QString neg = m.captured(1);
        QString sub = m.captured(2).trimmed();
        sub.remove(QLatin1Char('"'));
        const QString subLow = sub.toLower();

        m_replaceStart = tokStart;
        m_replaceEnd = tokEnd;
        m_filterHeader->setText(L("选择笔记本（点击直接筛选，支持父级/子级）：", "Select a notebook to filter:"));
        const QIcon nbIc = IconProvider::icon(QStringLiteral("folder"), accentCol, 13);
        for (const auto &nb : m_searchNotebooks) {
            if (!subLow.isEmpty() && !nb.first.toLower().contains(subLow) && !nb.second.toLower().contains(subLow)) {
                continue;
            }
            const QString ins = neg + QStringLiteral("notebook:") + quoteSearchValue(nb.second) + QLatin1Char(' ');
            addCandidate(nbIc, nb.first, ins, 0, false);
        }
        if (m_filterList->count() == 0) {
            hideFilterPopup();
            return;
        }
    }
    // 2. Dynamic Tag completion (`tag:` / `-tag:`)
    else if (static const QRegularExpression tagRe(QStringLiteral("^(-?)tag:(.*)$"), QRegularExpression::CaseInsensitiveOption);
             tagRe.match(typedPrefix).hasMatch()) {
        const auto m = tagRe.match(typedPrefix);
        const QString neg = m.captured(1);
        QString sub = m.captured(2).trimmed();
        sub.remove(QLatin1Char('"'));
        const QString subLow = sub.toLower();

        m_replaceStart = tokStart;
        m_replaceEnd = tokEnd;
        m_filterHeader->setText(L("选择标签（点击直接筛选）：", "Select a tag to filter:"));
        const QIcon tagIc = IconProvider::icon(QStringLiteral("tag"), accentCol, 13);
        if (neg.isEmpty() && (subLow.isEmpty() || QStringLiteral("*").contains(subLow))) {
            addCandidate(tagIc, L("任意已打标签的笔记   (tag:*)", "Any tagged note   (tag:*)"), QStringLiteral("tag:* "), 0, false);
            addCandidate(tagIc, L("未打任何标签的笔记   (-tag:*)", "Untagged notes   (-tag:*)"), QStringLiteral("-tag:* "), 0, false);
        }
        for (const QString &t : m_searchTags) {
            if (!subLow.isEmpty() && !t.toLower().contains(subLow)) continue;
            const QString ins = neg + QStringLiteral("tag:") + quoteSearchValue(t) + QLatin1Char(' ');
            addCandidate(tagIc, QStringLiteral("#%1").arg(t), ins, 0, false);
        }
        if (m_filterList->count() == 0) {
            hideFilterPopup();
            return;
        }
    }
    // 3. Dynamic Attachment Type completion (`has:` / `-has:`)
    else if (static const QRegularExpression hasRe(QStringLiteral("^(-?)has:(.*)$"), QRegularExpression::CaseInsensitiveOption);
             hasRe.match(typedPrefix).hasMatch()) {
        const auto m = hasRe.match(typedPrefix);
        const QString neg = m.captured(1);
        const QString subLow = m.captured(2).trimmed().toLower();
        m_replaceStart = tokStart;
        m_replaceEnd = tokEnd;
        m_filterHeader->setText(L("选择附件类型：", "Select attachment type:"));
        const QIcon attIc = IconProvider::icon(QStringLiteral("attach"), accentCol, 13);
        const QList<QPair<QString, QString>> kinds = {
            {QStringLiteral("image"), L("包含图片的笔记   (has:image)", "Images   (has:image)")},
            {QStringLiteral("file"), L("包含任意附件的笔记   (has:file)", "Any attachment   (has:file)")},
            {QStringLiteral("pdf"), L("包含 PDF 的笔记   (has:pdf)", "PDF files   (has:pdf)")},
            {QStringLiteral("audio"), L("包含音频的笔记   (has:audio)", "Audio files   (has:audio)")},
            {QStringLiteral("video"), L("包含视频的笔记   (has:video)", "Video files   (has:video)")},
        };
        for (const auto &k : kinds) {
            if (!subLow.isEmpty() && !k.first.contains(subLow) && !k.second.toLower().contains(subLow)) continue;
            addCandidate(attIc, k.second, neg + QStringLiteral("has:") + k.first + QLatin1Char(' '), 0, false);
        }
        if (m_filterList->count() == 0) {
            hideFilterPopup();
            return;
        }
    }
    // 4. Dynamic Date Range completion (`updated:` / `created:` / `due:`)
    else if (static const QRegularExpression dtRe(QStringLiteral("^(-?)(updated|created|due):(.*)$"), QRegularExpression::CaseInsensitiveOption);
             dtRe.match(typedPrefix).hasMatch()) {
        const auto m = dtRe.match(typedPrefix);
        const QString neg = m.captured(1);
        const QString op = m.captured(2).toLower();
        const QString subLow = m.captured(3).trimmed().toLower();
        m_replaceStart = tokStart;
        m_replaceEnd = tokEnd;
        m_filterHeader->setText(L("选择时间范围（也可直接输入 YYYYMMDD）：", "Select date range (or type YYYYMMDD):"));
        const QIcon calIc = IconProvider::icon(QStringLiteral("calendar"), accentCol, 13);
        const QList<QPair<QString, QString>> ranges = {
            {QStringLiteral("today"), L("今天之内   (%1:today)", "Today   (%1:today)").arg(op)},
            {QStringLiteral("day-7"), L("最近 7 天   (%1:day-7)", "Last 7 days   (%1:day-7)").arg(op)},
            {QStringLiteral("month-1"), L("最近 30 天   (%1:month-1)", "Last 30 days   (%1:month-1)").arg(op)},
            {QStringLiteral("year-1"), L("最近 1 年   (%1:year-1)", "Last year   (%1:year-1)").arg(op)},
        };
        for (const auto &rg : ranges) {
            if (!subLow.isEmpty() && !rg.first.contains(subLow) && !rg.second.toLower().contains(subLow)) continue;
            addCandidate(calIc, rg.second, neg + op + QLatin1Char(':') + rg.first + QLatin1Char(' '), 0, false);
        }
        if (m_filterList->count() == 0) {
            hideFilterPopup();
            return;
        }
    }
    // 5. `/` Special Trigger Key OR Explicit Button / Ctrl+Space Summon
    else if (typedPrefix.startsWith(QLatin1Char('/')) || forceAll) {
        const bool isSlash = typedPrefix.startsWith(QLatin1Char('/'));
        const QString subLow = isSlash ? typedPrefix.mid(1).trimmed().toLower() : QString();
        m_replaceStart = isSlash ? tokStart : curPos;
        m_replaceEnd = isSlash ? tokEnd : curPos;

        m_filterHeader->setText(L("快捷筛选模板（点击即用 · ↑↓ 回车选择）：", "Quick filter templates (click or press Enter):"));
        struct TplDef {
            QString icon;
            QString label;
            QString insert;
            QString keywords;
            int cursorBack;
            bool keepOpen;
        };
        const QList<TplDef> templates = {
            {QStringLiteral("folder"),
             L("限定笔记本…   (notebook:)", "Filter by notebook…   (notebook:)"),
             QStringLiteral("notebook:"), QStringLiteral("notebook folder 笔记本 目录 nb"), 0, true},
            {QStringLiteral("tag"),
             L("按标签筛选…   (tag:)", "Filter by tag…   (tag:)"),
             QStringLiteral("tag:"), QStringLiteral("tag 标签 分类"), 0, true},
            {QStringLiteral("todo"),
             L("未完成的待办事项   (type:todo iscompleted:0)", "Uncompleted to-dos   (type:todo iscompleted:0)"),
             QStringLiteral("type:todo iscompleted:0 "), QStringLiteral("todo uncompleted 未完成 待办 任务"), 0, false},
            {QStringLiteral("todo"),
             L("已完成的待办事项   (type:todo iscompleted:1)", "Completed to-dos   (type:todo iscompleted:1)"),
             QStringLiteral("type:todo iscompleted:1 "), QStringLiteral("todo completed done 已完成 待办"), 0, false},
            {QStringLiteral("attach"),
             L("按附件 / 图片筛选…   (has:)", "Has image / attachment…   (has:)"),
             QStringLiteral("has:"), QStringLiteral("has image file pdf 图片 附件"), 0, true},
            {QStringLiteral("calendar"),
             L("按修改时间筛选…   (updated:)", "Updated date range…   (updated:)"),
             QStringLiteral("updated:"), QStringLiteral("updated date day 最近 更新 修改 时间"), 0, true},
            {QStringLiteral("sort-created"),
             L("按创建时间筛选…   (created:)", "Created date range…   (created:)"),
             QStringLiteral("created:"), QStringLiteral("created 创建 时间 日期"), 0, true},
            {QStringLiteral("all-notes"),
             L("仅在标题中搜索…   (title:)", "Match in title only…   (title:)"),
             QStringLiteral("title:"), QStringLiteral("title 标题"), 0, false},
            {QStringLiteral("layout-edit"),
             L("仅在正文中搜索…   (body:)", "Match in body only…   (body:)"),
             QStringLiteral("body:"), QStringLiteral("body 正文 内容"), 0, false},
            {QStringLiteral("clear-format"),
             L("排除特定词或条件…   (-词)", "Exclude word or filter…   (-)"),
             QStringLiteral("-"), QStringLiteral("exclude not 排除 减去"), 0, false},
            {QStringLiteral("quote"),
             L("精确短语匹配…   (\"完整短语\")", "Exact phrase…   (\"phrase\")"),
             QStringLiteral("\"\""), QStringLiteral("quote phrase 短语 精确 引号"), 1, false},
            {QStringLiteral("tag"),
             L("未打任何标签的笔记   (-tag:*)", "Untagged notes   (-tag:*)"),
             QStringLiteral("-tag:* "), QStringLiteral("untagged 无标签 未分类"), 0, false},
            {QStringLiteral("sync"),
             L("满足任意条件即可 (OR)   (any:1)", "Match ANY condition (OR)   (any:1)"),
             QStringLiteral("any:1 "), QStringLiteral("any or 或者 任一"), 0, false},
        };
        for (const auto &t : templates) {
            if (!subLow.isEmpty() &&
                !t.label.toLower().contains(subLow) &&
                !t.insert.toLower().contains(subLow) &&
                !t.keywords.toLower().contains(subLow)) {
                continue;
            }
            addCandidate(IconProvider::icon(t.icon, icCol, 13), t.label, t.insert, t.cursorBack, t.keepOpen);
        }
        if (subLow.isEmpty()) {
            addCandidate(
                IconProvider::icon(QStringLiteral("help-circle"), accentCol, 13),
                L("查看完整搜索语法说明…", "Open full search syntax guide…"),
                QStringLiteral("__HELP__"), 0, false
            );
        }
        if (m_filterList->count() == 0) {
            hideFilterPopup();
            return;
        }
    } else {
        hideFilterPopup();
        return;
    }

    m_filterList->setCurrentRow(0);
    const int visibleRows = qMin(10, m_filterList->count());
    const int popupW = qMax(310, m_searchInput->width() + 64);
    const int popupH = visibleRows * 28 + 38;
    m_filterPopup->resize(popupW, popupH);

    QPoint globalPos = m_searchInput->mapToGlobal(QPoint(0, m_searchInput->height() + 3));
    if (QScreen *scr = QGuiApplication::screenAt(globalPos)) {
        const QRect avail = scr->availableGeometry();
        if (globalPos.x() + popupW > avail.right() - 4) {
            globalPos.setX(qMax(avail.left() + 4, avail.right() - popupW - 4));
        }
        if (globalPos.y() + popupH > avail.bottom() - 4) {
            globalPos.setY(m_searchInput->mapToGlobal(QPoint(0, -popupH - 3)).y());
        }
    }
    m_filterPopup->move(globalPos);
    if (!m_filterPopup->isVisible()) {
        m_filterPopup->show();
    }
    m_filterPopup->raise();
}

void NoteListWidget::applyFilterPopupItem(QListWidgetItem *item) {
    if (!item) return;
    const QString insertText = item->data(RoleFilterInsert).toString();
    const int cursorBack = item->data(RoleFilterCursorBack).toInt();
    const bool keepOpen = item->data(RoleFilterKeepOpen).toBool();
    // Defer out of QListWidget::mouseReleaseEvent before mutating/clearing m_filterList
    QTimer::singleShot(0, this, [this, insertText, cursorBack, keepOpen]() {
        applyFilterChoice(insertText, cursorBack, keepOpen);
    });
}

void NoteListWidget::applyFilterChoice(const QString &insertText, int cursorBack, bool keepOpen) {
    if (!m_searchInput) return;
    const QString curText = m_searchInput->text();
    const int start = qBound(0, m_replaceStart, curText.length());
    const int end = qBound(start, m_replaceEnd, curText.length());

    if (insertText == QStringLiteral("__HELP__")) {
        if (start < end && curText.mid(start, end - start).startsWith(QLatin1Char('/'))) {
            m_applyingPopup = true;
            m_searchInput->setText((curText.left(start) + curText.mid(end)).trimmed());
            m_applyingPopup = false;
        }
        hideFilterPopup();
        emit searchHelpRequested();
        return;
    }

    QString before = curText.left(start);
    QString after = curText.mid(end);
    if (!before.isEmpty() && !before.endsWith(QLatin1Char(' '))) {
        before += QLatin1Char(' ');
    }
    if (insertText.endsWith(QLatin1Char(' ')) && after.startsWith(QLatin1Char(' '))) {
        after.remove(0, 1);
    }

    const QString nextText = before + insertText + after;
    const int nextCursor = qBound(0, static_cast<int>(before.length() + insertText.length()) - cursorBack, static_cast<int>(nextText.length()));

    m_applyingPopup = true;
    m_searchInput->setText(nextText);
    m_searchInput->setCursorPosition(nextCursor);
    m_applyingPopup = false;
    if (QWidget *win = window()) {
        if (win->isVisible() && !win->isActiveWindow()) {
            win->activateWindow();
        }
    }
    m_searchInput->setFocus();

    if (keepOpen) {
        updateFilterPopup(false);
        emitEffectiveSearch();
    } else {
        hideFilterPopup();
        emit searchChanged(m_searchInput->text().trimmed());
    }
}

bool NoteListWidget::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_searchInput && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (ke->key() == Qt::Key_Space && (ke->modifiers() & Qt::ControlModifier)) {
            updateFilterPopup(true);
            return true;
        }
        if (isFilterPopupVisible()) {
            const int cnt = m_filterList->count();
            if (ke->key() == Qt::Key_Down && cnt > 0) {
                m_filterList->setCurrentRow((m_filterList->currentRow() + 1) % cnt);
                return true;
            }
            if (ke->key() == Qt::Key_Up && cnt > 0) {
                m_filterList->setCurrentRow((m_filterList->currentRow() - 1 + cnt) % cnt);
                return true;
            }
            if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter || ke->key() == Qt::Key_Tab) {
                if (auto *it = m_filterList->currentItem()) {
                    applyFilterChoice(
                        it->data(RoleFilterInsert).toString(),
                        it->data(RoleFilterCursorBack).toInt(),
                        it->data(RoleFilterKeepOpen).toBool()
                    );
                }
                return true;
            }
            if (ke->key() == Qt::Key_Escape) {
                hideFilterPopup();
                emit searchChanged(m_searchInput->text().trimmed());
                return true;
            }
        } else {
            if (ke->key() == Qt::Key_Down && m_searchInput->text().trimmed().isEmpty()) {
                updateFilterPopup(true);
                return true;
            }
            if (ke->key() == Qt::Key_Escape && !m_searchInput->text().isEmpty()) {
                clearSearch();
                return true;
            }
        }
    } else if (watched == m_searchInput && event->type() == QEvent::FocusOut) {
        QTimer::singleShot(120, this, [this]() {
            if (!isFilterPopupVisible() || !m_searchInput) return;
            QWidget *fw = QApplication::focusWidget();
            // Only hide if focus genuinely moved to another widget inside our app (e.g. editor/title),
            // never when clicking an item inside m_filterPopup!
            if (fw && fw != m_searchInput && !m_searchInput->isAncestorOf(fw) && !m_filterPopup->isAncestorOf(fw)) {
                hideFilterPopup();
            }
        });
    } else if (isFilterPopupVisible()) {
        if (event->type() == QEvent::ApplicationDeactivate) {
            hideFilterPopup();
        } else if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(event);
            const QPoint gp = me->globalPosition().toPoint();
            const QRect inputRect(m_searchInput->mapToGlobal(QPoint(0, 0)), m_searchInput->size());
            const QRect popupRect(m_filterPopup->mapToGlobal(QPoint(0, 0)), m_filterPopup->size());
            if (!popupRect.contains(gp) && !inputRect.contains(gp)) {
                hideFilterPopup();
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void NoteListWidget::updateSortButtons() {
    if (m_sortField == QStringLiteral("created_at")) {
        m_sortFieldBtn->setIcon(IconProvider::icon(QStringLiteral("sort-created"), m_palette.accent, 13));
        m_sortFieldBtn->setToolTip(L("排序：创建时间", "Sort: Created"));
    } else if (m_sortField == QStringLiteral("title")) {
        m_sortFieldBtn->setIcon(IconProvider::icon(QStringLiteral("sort-title"), m_palette.accent, 15));
        m_sortFieldBtn->setToolTip(L("排序：标题", "Sort: Title"));
    } else if (m_sortField == QStringLiteral("order")) {
        m_sortFieldBtn->setIcon(IconProvider::icon(QStringLiteral("sort-custom"), m_palette.accent, 14));
        m_sortFieldBtn->setToolTip(L("排序：自定义顺序（可拖拽列表排序）", "Sort: Custom order (drag to reorder)"));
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
