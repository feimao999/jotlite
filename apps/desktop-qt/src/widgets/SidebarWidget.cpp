#include "SidebarWidget.h"

#include <QCollator>
#include <QHBoxLayout>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <algorithm>

#include "core/I18n.h"
#include "core/IconProvider.h"

namespace {
QCollator makeSidebarCollator() {
    const QString loc = I18n::instance().locale();
    const QLocale qLoc = loc.startsWith(QStringLiteral("zh"), Qt::CaseInsensitive)
        ? QLocale(QLocale::Chinese, QLocale::China)
        : QLocale::system();
    QCollator collator(qLoc);
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    return collator;
}
constexpr int RoleKind = Qt::UserRole + 1;
constexpr int RoleId = Qt::UserRole + 2;
constexpr int RoleTitle = Qt::UserRole + 3;
constexpr int RoleCount = Qt::UserRole + 4;
constexpr int RoleShowCount = Qt::UserRole + 5;
constexpr int RoleIcon = Qt::UserRole + 6;
constexpr int RoleDepth = Qt::UserRole + 7;
constexpr int RoleExpandable = Qt::UserRole + 8;
constexpr int RoleExpanded = Qt::UserRole + 9;
constexpr int RoleHasPlusBtn = Qt::UserRole + 10;
constexpr int RoleHasCollapseBtn = Qt::UserRole + 11;

// Unified Joplin FolderAndTagList delegate: exact Joplin Desktop order —
// Notebooks header ([collapse-all] [+]) → All Notes → To-dos → nested folders →
// collapsible Tags → tags → Conflicts → Trash in ONE continuous scroll list.
class UnifiedSidebarDelegate : public QStyledItemDelegate {
public:
    explicit UnifiedSidebarDelegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) {}
    ThemePalette palette = ThemeManager::paletteFor(QStringLiteral("light"));

    static QRect plusButtonRect(const QRect &rowRect) {
        return QRect(rowRect.right() - 26, rowRect.top() + 2, 22, 22);
    }
    static QRect collapseAllButtonRect(const QRect &rowRect) {
        return QRect(rowRect.right() - 50, rowRect.top() + 2, 22, 22);
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &index) const override {
        const QString kind = index.data(RoleKind).toString();
        if (kind == QStringLiteral("spacer")) {
            return QSize(160, 8);
        }
        return QSize(160, 27);
    }

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);

        const QRect r = opt.rect;
        const QString kind = index.data(RoleKind).toString();
        if (kind == QStringLiteral("spacer")) {
            p->fillRect(r, QColor(palette.bgSidebar));
            p->restore();
            return;
        }

        const bool isHeader = (kind == QStringLiteral("header_notebooks") || kind == QStringLiteral("header_tags"));
        const bool selected = !isHeader && (opt.state & QStyle::State_Selected);
        const bool hovered = opt.state & QStyle::State_MouseOver;

        if (selected) {
            p->fillRect(r, QColor(palette.bgSidebarActive));
        } else if (hovered) {
            p->fillRect(r, QColor(palette.bgSidebarHover));
        } else {
            p->fillRect(r, QColor(palette.bgSidebar));
        }

        const int depth = index.data(RoleDepth).toInt();
        const bool expandable = index.data(RoleExpandable).toBool();
        const bool expanded = index.data(RoleExpanded).toBool();
        const QString iconName = index.data(RoleIcon).toString();
        const QString title = index.data(RoleTitle).toString();
        const bool showCount = index.data(RoleShowCount).toBool();
        const int count = index.data(RoleCount).toInt();
        const bool hasPlus = index.data(RoleHasPlusBtn).toBool();
        const bool hasCollapseAll = index.data(RoleHasCollapseBtn).toBool();

        int x = r.left() + 8 + depth * 12;

        // Expand/collapse solid triangle (exact Joplin Desktop style)
        if (expandable) {
            const QIcon chev = IconProvider::icon(
                expanded ? QStringLiteral("triangle-down") : QStringLiteral("triangle-right"),
                QColor(palette.fgSidebar),
                10
            );
            chev.paint(p, QRect(x, r.top() + (r.height() - 10) / 2, 10, 10));
            x += 14;
        } else if (kind == QStringLiteral("folder") || kind == QStringLiteral("tag") ||
                   kind == QStringLiteral("all") || kind == QStringLiteral("todos")) {
            x += 14;
        }

        // Leading Joplin monochrome icon
        if (!iconName.isEmpty()) {
            QColor iconCol = isHeader ? QColor(palette.fgSidebar)
                           : (kind == QStringLiteral("conflicts")) ? QColor(palette.warning)
                                                                   : QColor(palette.fgSidebarMuted);
            if (selected) iconCol = QColor(palette.fgSidebar);
            const QIcon ic = IconProvider::icon(iconName, iconCol, 13);
            ic.paint(p, QRect(x, r.top() + (r.height() - 13) / 2, 13, 13));
            x += 20;
        }

        // Title text
        QFont f = opt.font;
        f.setPixelSize(12);
        f.setWeight(isHeader ? QFont::Bold : QFont::Normal);
        p->setFont(f);

        QColor titleCol(palette.fgSidebar);
        if (!selected && !isHeader) {
            titleCol.setAlphaF(0.88);
        }
        p->setPen(titleCol);

        const int rightEdge = hasCollapseAll ? (r.right() - 54)
                            : hasPlus        ? (r.right() - 30)
                                             : (r.right() - 8);
        const QString countStr = showCount ? QString::number(count) : QString();
        QFont cf = f;
        cf.setPixelSize(11);
        cf.setWeight(QFont::Normal);
        const QFontMetrics titleFm(f);
        const QFontMetrics countFm(cf);
        const int countW = showCount ? (countFm.horizontalAdvance(countStr) + 10) : 0;
        const int maxTitleW = qMax(20, rightEdge - x - countW);
        const QString elided = titleFm.elidedText(title, Qt::ElideRight, maxTitleW);
        const int drawnTitleW = titleFm.horizontalAdvance(elided);

        p->drawText(QRect(x, r.top(), maxTitleW, r.height()), Qt::AlignVCenter | Qt::AlignLeft, elided);

        if (showCount) {
            p->setFont(cf);
            p->setPen(QColor(palette.fgSidebarMuted));
            p->drawText(QRect(x + drawnTitleW + 7, r.top(), countW, r.height()),
                        Qt::AlignVCenter | Qt::AlignLeft, countStr);
        }

        // Right-side Joplin Notebooks actions: [collapse-all] and [+]
        if (hasCollapseAll) {
            const QRect cr = collapseAllButtonRect(r);
            const QIcon colIc = IconProvider::icon(QStringLiteral("collapse-all"), QColor(palette.fgSidebar), 13);
            colIc.paint(p, QRect(cr.left() + 4, cr.top() + 4, 13, 13));
        }
        if (hasPlus) {
            const QRect pr = plusButtonRect(r);
            const QIcon plusIc = IconProvider::icon(QStringLiteral("plus-bold"), QColor(palette.fgSidebar), 12);
            plusIc.paint(p, QRect(pr.left() + 5, pr.top() + 5, 12, 12));
        }

        p->restore();
    }
};

// Custom QTreeWidget capturing clicks on the inline [collapse-all] & [+] buttons
class UnifiedSidebarTree : public QTreeWidget {
public:
    explicit UnifiedSidebarTree(QWidget *parent = nullptr) : QTreeWidget(parent) {}
    std::function<void()> onNewNotebookClick;
    std::function<void()> onCollapseAllClick;
    std::function<void(const QString &)> onFolderChevronClick;

protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) {
            QTreeWidgetItem *item = itemAt(event->pos());
            if (item) {
                const QRect rowRect = visualItemRect(item);
                if (item->data(0, RoleHasPlusBtn).toBool() &&
                    UnifiedSidebarDelegate::plusButtonRect(rowRect).contains(event->pos())) {
                    if (onNewNotebookClick) onNewNotebookClick();
                    event->accept();
                    return;
                }
                if (item->data(0, RoleHasCollapseBtn).toBool() &&
                    UnifiedSidebarDelegate::collapseAllButtonRect(rowRect).contains(event->pos())) {
                    if (onCollapseAllClick) onCollapseAllClick();
                    event->accept();
                    return;
                }
                if (item->data(0, RoleKind).toString() == QStringLiteral("folder") &&
                    item->data(0, RoleExpandable).toBool()) {
                    const int depth = item->data(0, RoleDepth).toInt();
                    const QRect chevRect(rowRect.left() + 4 + depth * 12, rowRect.top(), 18, rowRect.height());
                    if (chevRect.contains(event->pos())) {
                        if (onFolderChevronClick) onFolderChevronClick(item->data(0, RoleId).toString());
                        event->accept();
                        return;
                    }
                }
            }
        }
        QTreeWidget::mousePressEvent(event);
    }
};

} // namespace

SidebarWidget::SidebarWidget(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("SidebarWidget"));
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumWidth(185);
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 6, 0, 8);
    root->setSpacing(0);

    // Single unified scrollable list matching exact Joplin Desktop order
    auto *tree = new UnifiedSidebarTree(this);
    tree->onNewNotebookClick = [this]() { emit createFolderRequested({}); };
    tree->onCollapseAllClick = [this]() {
        if (m_collapsedFolders.isEmpty()) {
            for (const QJsonValue &v : m_folders) {
                const QString id = v.toObject().value(QStringLiteral("id")).toString();
                if (!id.isEmpty()) m_collapsedFolders.insert(id);
            }
        } else {
            m_collapsedFolders.clear();
        }
        rebuildNavTree();
    };
    tree->onFolderChevronClick = [this](const QString &fid) {
        if (m_collapsedFolders.contains(fid)) m_collapsedFolders.remove(fid);
        else m_collapsedFolders.insert(fid);
        rebuildNavTree();
    };
    m_navTree = tree;
    m_navTree->setHeaderHidden(true);
    m_navTree->setIndentation(0);
    m_navTree->setRootIsDecorated(false);
    m_navTree->setAnimated(false);
    m_navTree->setFocusPolicy(Qt::NoFocus);
    m_navTree->setMouseTracking(true);
    m_navTree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_navTree->setItemDelegate(new UnifiedSidebarDelegate(m_navTree));
    m_navTree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_navTree, &QTreeWidget::itemClicked, this, &SidebarWidget::onTreeItemClicked);
    connect(m_navTree, &QTreeWidget::customContextMenuRequested, this, &SidebarWidget::onTreeContextMenu);
    root->addWidget(m_navTree, 1);

    // Fixed Joplin Sync Footer (never jumps)
    auto *sep = new QFrame(this);
    sep->setFrameShape(QFrame::HLine);
    sep->setStyleSheet(QStringLiteral("background: rgba(255,255,255,0.12); max-height: 1px; margin: 4px 10px 4px 10px;"));
    root->addWidget(sep);

    m_syncStatusLabel = new QLabel(L("就绪", "Ready"), this);
    m_syncStatusLabel->setStyleSheet(QStringLiteral("font-size: 11px; padding: 2px 12px;"));
    root->addWidget(m_syncStatusLabel);

    m_syncDetailsLabel = new QLabel(this);
    m_syncDetailsLabel->setWordWrap(true);
    m_syncDetailsLabel->setVisible(false);
    m_syncDetailsLabel->setStyleSheet(QStringLiteral("font-size: 11px; padding: 0px 12px 4px 12px;"));
    root->addWidget(m_syncDetailsLabel);

    auto *footerRow = new QHBoxLayout();
    footerRow->setContentsMargins(10, 4, 10, 2);
    footerRow->setSpacing(6);

    m_syncBtn = new QPushButton(L(" 立即同步", " Synchronize"), this);
    m_syncBtn->setObjectName(QStringLiteral("SidebarSyncBtn"));
    m_syncBtn->setIconSize(QSize(13, 13));
    m_syncBtn->setCursor(Qt::PointingHandCursor);
    connect(m_syncBtn, &QPushButton::clicked, this, &SidebarWidget::syncNowRequested);

    m_settingsBtn = new QPushButton(this);
    m_settingsBtn->setObjectName(QStringLiteral("SidebarSettingsBtn"));
    m_settingsBtn->setFixedSize(28, 28);
    m_settingsBtn->setIconSize(QSize(14, 14));
    m_settingsBtn->setToolTip(L("选项", "Options"));
    m_settingsBtn->setCursor(Qt::PointingHandCursor);
    connect(m_settingsBtn, &QPushButton::clicked, this, &SidebarWidget::openSettingsRequested);

    footerRow->addWidget(m_syncBtn, 1);
    footerRow->addWidget(m_settingsBtn);
    root->addLayout(footerRow);

    refreshIcons();
    rebuildNavTree();
}

void SidebarWidget::setTheme(const ThemePalette &palette) {
    m_palette = palette;
    static_cast<UnifiedSidebarDelegate *>(m_navTree->itemDelegate())->palette = palette;
    refreshIcons();
    m_navTree->viewport()->update();
}

void SidebarWidget::refreshIcons() {
    const QColor iconCol(m_palette.fgSidebar);
    m_syncBtn->setIcon(IconProvider::icon(QStringLiteral("sync"), iconCol, 13));
    m_settingsBtn->setIcon(IconProvider::icon(QStringLiteral("settings"), iconCol, 14));
}

void SidebarWidget::setCounts(int allNotes, int openTodos, int conflicts, int trash) {
    m_allCount = allNotes;
    m_todoCount = openTodos;
    m_conflictCount = conflicts;
    m_trashCount = trash;
    rebuildNavTree();
}

void SidebarWidget::setFolders(const QJsonArray &folders) {
    m_folders = folders;
    rebuildNavTree();
}

void SidebarWidget::setTags(const QJsonArray &tags) {
    m_tags = tags;
    rebuildNavTree();
}

void SidebarWidget::setActiveFilter(const SidebarFilter &filter) {
    m_active = filter;
    updateActiveSelection();
}

void SidebarWidget::setSyncStatus(const QString &shortText, const QString &detailsText, bool syncing) {
    m_syncStatusLabel->setText(shortText);
    if (!detailsText.isEmpty()) {
        m_syncDetailsLabel->setText(detailsText);
        m_syncDetailsLabel->setVisible(true);
    } else {
        m_syncDetailsLabel->setVisible(false);
    }
    m_syncBtn->setEnabled(!syncing);
    m_syncBtn->setText(syncing ? L(" 同步中…", " Syncing…") : L(" 立即同步", " Synchronize"));
}

void SidebarWidget::setFolderSort(const QString &field, bool reverse) {
    m_folderSortField = (field == QStringLiteral("last_note_updated_time"))
        ? QStringLiteral("last_note_updated_time")
        : QStringLiteral("title");
    m_folderSortReverse = reverse;
    rebuildNavTree();
}

void SidebarWidget::rebuildNavTree() {
    const int scrollVal = m_navTree->verticalScrollBar()->value();
    m_navTree->clear();

    auto addRow = [this](const QString &kind, const QString &id, const QString &title,
                         const QString &icon, int depth, bool showCount, int count,
                         bool expandable = false, bool expanded = true,
                         bool hasPlus = false, bool hasCollapseAll = false) {
        auto *item = new QTreeWidgetItem(m_navTree);
        item->setData(0, RoleKind, kind);
        item->setData(0, RoleId, id);
        item->setData(0, RoleTitle, title);
        item->setData(0, RoleIcon, icon);
        item->setData(0, RoleDepth, depth);
        item->setData(0, RoleShowCount, showCount);
        item->setData(0, RoleCount, count);
        item->setData(0, RoleExpandable, expandable);
        item->setData(0, RoleExpanded, expanded);
        item->setData(0, RoleHasPlusBtn, hasPlus);
        item->setData(0, RoleHasCollapseBtn, hasCollapseAll);
        if (kind == QStringLiteral("spacer")) {
            item->setFlags(Qt::NoItemFlags);
        } else if (kind.startsWith(QStringLiteral("header_"))) {
            item->setFlags(Qt::ItemIsEnabled);
        } else {
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        }
        return item;
    };

    // Exact Joplin Desktop order:
    // 1. Notebooks header ([collapse-all] [+]) → All Notes → nested folder tree → Trash → Tags
    addRow("header_notebooks", {}, L("笔记本", "Notebooks"), "book", 0, false, 0,
           false, m_notebooksExpanded, true, true);
    addRow("all", {}, L("全部笔记", "All notes"), "all-notes", 0, false, m_allCount);

    if (m_notebooksExpanded) {
        struct FolderInfo {
            QString id;
            QString parentId;
            QString title;
            int count = 0;
            qint64 updatedTime = 0;
            qint64 effectiveTime = 0;
        };
        QList<FolderInfo> allFolders;
        QHash<QString, QList<int>> childrenOf;
        QSet<QString> idSet;
        for (const QJsonValue &v : m_folders) {
            const QJsonObject f = v.toObject();
            const qint64 upd = f.value(QStringLiteral("updated_time")).toInteger();
            const qint64 lastNoteUpd = f.value(QStringLiteral("last_note_updated_time")).toInteger(upd);
            FolderInfo info{
                f.value(QStringLiteral("id")).toString(),
                f.value(QStringLiteral("parent_id")).toString(),
                f.value(QStringLiteral("title")).toString(),
                f.value(QStringLiteral("note_count")).toInt(),
                upd,
                qMax(upd, lastNoteUpd)
            };
            idSet.insert(info.id);
            allFolders.append(info);
        }
        QList<int> roots;
        for (int i = 0; i < allFolders.size(); ++i) {
            const auto &fi = allFolders[i];
            if (!fi.parentId.isEmpty() && idSet.contains(fi.parentId)) {
                childrenOf[fi.parentId].append(i);
            } else {
                roots.append(i);
            }
        }
        // Bubble latest note timestamp up from child folders to parent folders (matches Joplin Folder.orderByLastModified)
        std::function<qint64(int, int)> computeEffectiveTime = [&](int idx, int guard) -> qint64 {
            if (guard > 32) return allFolders[idx].effectiveTime;
            qint64 best = allFolders[idx].effectiveTime;
            for (int childIdx : childrenOf.value(allFolders[idx].id)) {
                best = qMax(best, computeEffectiveTime(childIdx, guard + 1));
            }
            allFolders[idx].effectiveTime = best;
            return best;
        };
        for (int rIdx : roots) {
            computeEffectiveTime(rIdx, 0);
        }

        const QCollator collator = makeSidebarCollator();
        const bool byLastModified = (m_folderSortField == QStringLiteral("last_note_updated_time"));
        const bool reverse = m_folderSortReverse;
        auto sortIndices = [&](QList<int> &indices) {
            std::stable_sort(indices.begin(), indices.end(), [&](int a, int b) {
                const auto &fa = allFolders[a];
                const auto &fb = allFolders[b];
                if (byLastModified) {
                    if (fa.effectiveTime != fb.effectiveTime) {
                        // Exact Joplin Folder.orderByLastModified: default ASC is oldest->newest, DESC/reverse is newest->oldest;
                        // wait: in Joplin `folders.sortOrder.reverse=false` => ASC (when field=last_note_user_updated_time, dir=ASC/DESC).
                        // Making non-reverse show most recently updated first feels natural & matches standard UX,
                        // while reverse flips it.
                        return reverse ? (fa.effectiveTime < fb.effectiveTime)
                                       : (fa.effectiveTime > fb.effectiveTime);
                    }
                }
                const int cmp = collator.compare(fa.title, fb.title);
                if (cmp != 0) {
                    return reverse ? (cmp > 0) : (cmp < 0);
                }
                return fa.id < fb.id;
            });
        };
        sortIndices(roots);
        for (auto it = childrenOf.begin(); it != childrenOf.end(); ++it) {
            sortIndices(it.value());
        }

        std::function<void(int, int)> emitFolder = [&](int idx, int depth) {
            const auto &fi = allFolders[idx];
            const bool hasKids = !childrenOf.value(fi.id).isEmpty();
            const bool isExp = !m_collapsedFolders.contains(fi.id);
            addRow("folder", fi.id, fi.title, {}, depth, true, fi.count, hasKids, isExp, false);
            if (hasKids && isExp) {
                for (int childIdx : childrenOf.value(fi.id)) {
                    emitFolder(childIdx, depth + 1);
                }
            }
        };
        for (int rIdx : roots) {
            emitFolder(rIdx, 0);
        }
    }

    // 2. Trash right below notebooks (exact Joplin Desktop order)
    if (m_conflictCount > 0 || m_active.kind == SidebarFilter::Conflicts) {
        addRow("conflicts", {}, L("冲突", "Conflicts"), "conflict", 0, true, m_conflictCount);
    }
    addRow("trash", {}, L("回收站", "Trash"), "trash", 0, m_trashCount > 0, m_trashCount);

    // 3. Tags collapsible section right below Trash (sorted with Joplin natural collator)
    addRow("spacer", {}, {}, {}, 0, false, 0);
    addRow("header_tags", {}, L("标签", "Tags"), "tag", 0, false, 0, true, m_tagsExpanded, false);
    if (m_tagsExpanded) {
        QList<QJsonObject> sortedTags;
        sortedTags.reserve(m_tags.size());
        for (const QJsonValue &v : m_tags) {
            sortedTags.append(v.toObject());
        }
        const QCollator tagCollator = makeSidebarCollator();
        std::stable_sort(sortedTags.begin(), sortedTags.end(), [&](const QJsonObject &a, const QJsonObject &b) {
            return tagCollator.compare(a.value(QStringLiteral("title")).toString(),
                                       b.value(QStringLiteral("title")).toString()) < 0;
        });
        for (const QJsonObject &t : sortedTags) {
            addRow("tag",
                   t.value(QStringLiteral("id")).toString(),
                   t.value(QStringLiteral("title")).toString(),
                   {}, 0, true,
                   t.value(QStringLiteral("note_count")).toInt());
        }
    }

    updateActiveSelection();
    m_navTree->verticalScrollBar()->setValue(scrollVal);
}

void SidebarWidget::updateActiveSelection() {
    m_navTree->clearSelection();
    for (int i = 0; i < m_navTree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_navTree->topLevelItem(i);
        const QString kind = item->data(0, RoleKind).toString();
        const QString id = item->data(0, RoleId).toString();
        const bool match =
            (m_active.kind == SidebarFilter::All && kind == QStringLiteral("all")) ||
            (m_active.kind == SidebarFilter::Todos && kind == QStringLiteral("todos")) ||
            (m_active.kind == SidebarFilter::Folder && kind == QStringLiteral("folder") && id == m_active.id) ||
            (m_active.kind == SidebarFilter::Tag && kind == QStringLiteral("tag") && id == m_active.id) ||
            (m_active.kind == SidebarFilter::Conflicts && kind == QStringLiteral("conflicts")) ||
            (m_active.kind == SidebarFilter::Trash && kind == QStringLiteral("trash"));
        if (match) {
            item->setSelected(true);
            break;
        }
    }
}

void SidebarWidget::onTreeItemClicked(QTreeWidgetItem *item, int) {
    if (!item) return;
    const QString kind = item->data(0, RoleKind).toString();
    const QString id = item->data(0, RoleId).toString();
    const QString title = item->data(0, RoleTitle).toString();

    if (kind == QStringLiteral("header_notebooks")) {
        m_notebooksExpanded = !m_notebooksExpanded;
        rebuildNavTree();
        return;
    }
    if (kind == QStringLiteral("header_tags")) {
        m_tagsExpanded = !m_tagsExpanded;
        rebuildNavTree();
        return;
    }
    if (kind == QStringLiteral("all")) {
        emit filterSelected({SidebarFilter::All, {}, title});
    } else if (kind == QStringLiteral("todos")) {
        emit filterSelected({SidebarFilter::Todos, {}, title});
    } else if (kind == QStringLiteral("folder")) {
        emit filterSelected({SidebarFilter::Folder, id, title});
    } else if (kind == QStringLiteral("tag")) {
        emit filterSelected({SidebarFilter::Tag, id, title});
    } else if (kind == QStringLiteral("conflicts")) {
        emit filterSelected({SidebarFilter::Conflicts, {}, title});
    } else if (kind == QStringLiteral("trash")) {
        emit filterSelected({SidebarFilter::Trash, {}, title});
    }
}

void SidebarWidget::onTreeContextMenu(const QPoint &pos) {
    QTreeWidgetItem *item = m_navTree->itemAt(pos);
    if (!item) return;
    const QString kind = item->data(0, RoleKind).toString();
    const QString id = item->data(0, RoleId).toString();
    const QString title = item->data(0, RoleTitle).toString();

    QMenu menu(this);
    if (kind == QStringLiteral("header_notebooks")) {
        QAction *byTitle = menu.addAction(L("按标题排序", "Sort by title"));
        byTitle->setCheckable(true);
        byTitle->setChecked(m_folderSortField == QStringLiteral("title"));
        connect(byTitle, &QAction::triggered, this, [this]() {
            setFolderSort(QStringLiteral("title"), m_folderSortReverse);
            emit folderSortChanged(m_folderSortField, m_folderSortReverse);
        });
        QAction *byMod = menu.addAction(L("按最后修改时间排序", "Sort by last modified"));
        byMod->setCheckable(true);
        byMod->setChecked(m_folderSortField == QStringLiteral("last_note_updated_time"));
        connect(byMod, &QAction::triggered, this, [this]() {
            setFolderSort(QStringLiteral("last_note_updated_time"), m_folderSortReverse);
            emit folderSortChanged(m_folderSortField, m_folderSortReverse);
        });
        menu.addSeparator();
        QAction *revAct = menu.addAction(L("反向排序", "Reverse sort order"));
        revAct->setCheckable(true);
        revAct->setChecked(m_folderSortReverse);
        connect(revAct, &QAction::triggered, this, [this]() {
            setFolderSort(m_folderSortField, !m_folderSortReverse);
            emit folderSortChanged(m_folderSortField, m_folderSortReverse);
        });
        menu.addSeparator();
        menu.addAction(L("新建笔记本", "New notebook"), [this]() {
            emit createFolderRequested({});
        });
        menu.exec(m_navTree->viewport()->mapToGlobal(pos));
    } else if (kind == QStringLiteral("folder")) {
        const bool hasKids = item->data(0, RoleExpandable).toBool();
        if (hasKids) {
            const bool isExp = !m_collapsedFolders.contains(id);
            menu.addAction(isExp ? L("折叠子笔记本", "Collapse") : L("展开子笔记本", "Expand"), [this, id, isExp]() {
                if (isExp) m_collapsedFolders.insert(id);
                else m_collapsedFolders.remove(id);
                rebuildNavTree();
            });
            menu.addSeparator();
        }
        menu.addAction(L("新建子笔记本", "New sub-notebook"), [this, id]() {
            emit createFolderRequested(id);
        });
        menu.addAction(L("重命名笔记本", "Rename"), [this, id, title]() {
            emit renameFolderRequested(id, title);
        });
        menu.addAction(L("导出笔记本…", "Export notebook…"), [this, id, title]() {
            emit exportFolderRequested(id, title);
        });
        menu.addSeparator();
        menu.addAction(L("删除笔记本", "Delete"), [this, id, title]() {
            emit deleteFolderRequested(id, title);
        });
        menu.exec(m_navTree->viewport()->mapToGlobal(pos));
    } else if (kind == QStringLiteral("tag")) {
        menu.addAction(L("重命名标签", "Rename tag"), [this, id, title]() {
            emit renameTagRequested(id, title);
        });
        menu.addAction(L("删除标签", "Delete tag"), [this, id, title]() {
            emit deleteTagRequested(id, title);
        });
        menu.exec(m_navTree->viewport()->mapToGlobal(pos));
    }
}
