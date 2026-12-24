#include "SidebarWidget.h"

#include <QHBoxLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include "core/I18n.h"
#include "core/IconProvider.h"

namespace {
constexpr int RoleKind = Qt::UserRole + 1;
constexpr int RoleId = Qt::UserRole + 2;
constexpr int RoleTitle = Qt::UserRole + 3;
constexpr int RoleCount = Qt::UserRole + 4;

// Custom Joplin-authentic delegate for sidebar folder/tag rows:
// draws main title in crisp white (0.85 opacity when idle, 1.0 when selected)
// and note count right beside it in muted colorFaded2 (`#9aa1ad`).
class SidebarRowDelegate : public QStyledItemDelegate {
public:
    explicit SidebarRowDelegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) {}
    ThemePalette palette = ThemeManager::paletteFor(QStringLiteral("light"));

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override {
        return QSize(160, 30);
    }

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const override {
        p->save();
        const QRect r = opt.rect;
        const bool selected = opt.state & QStyle::State_Selected;
        const bool hovered = opt.state & QStyle::State_MouseOver;

        if (selected) {
            p->fillRect(r, QColor(palette.bgSidebarActive));
        } else if (hovered) {
            p->fillRect(r, QColor(palette.bgSidebarHover));
        } else {
            p->fillRect(r, QColor(palette.bgSidebar));
        }

        const QString title = index.data(RoleTitle).toString();
        const int count = index.data(RoleCount).toInt();

        QFont f = opt.font;
        f.setPixelSize(13);
        f.setWeight(QFont::Normal);
        p->setFont(f);

        QColor titleCol(palette.fgSidebar);
        if (!selected) titleCol.setAlphaF(0.84);
        p->setPen(titleCol);

        const int leftPad = r.left() + 8;
        const QString countStr = QString::number(count);
        QFont cf = f;
        cf.setPixelSize(11);
        const QFontMetrics titleFm(f);
        const QFontMetrics countFm(cf);
        const int countW = countFm.horizontalAdvance(countStr) + 12;
        const int maxTitleW = qMax(20, r.right() - leftPad - countW - 8);
        const QString elided = titleFm.elidedText(title, Qt::ElideRight, maxTitleW);
        const int drawnTitleW = titleFm.horizontalAdvance(elided);

        p->drawText(QRect(leftPad, r.top(), maxTitleW, r.height()), Qt::AlignVCenter | Qt::AlignLeft, elided);

        p->setFont(cf);
        p->setPen(QColor(palette.fgSidebarMuted));
        p->drawText(QRect(leftPad + drawnTitleW + 8, r.top(), countW, r.height()),
                    Qt::AlignVCenter | Qt::AlignLeft, countStr);

        p->restore();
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

    m_allBtn = new QPushButton(L("全部笔记", "All notes"), this);
    m_allBtn->setIconSize(QSize(14, 14));
    m_allBtn->setCursor(Qt::PointingHandCursor);
    connect(m_allBtn, &QPushButton::clicked, this, [this]() {
        emit filterSelected({SidebarFilter::All, {}, L("全部笔记", "All notes")});
    });
    root->addWidget(m_allBtn);

    m_todosBtn = new QPushButton(L("待办事项", "To-dos"), this);
    m_todosBtn->setIconSize(QSize(14, 14));
    m_todosBtn->setCursor(Qt::PointingHandCursor);
    connect(m_todosBtn, &QPushButton::clicked, this, [this]() {
        emit filterSelected({SidebarFilter::Todos, {}, L("待办事项", "To-dos")});
    });
    root->addWidget(m_todosBtn);

    root->addSpacing(6);

    // Joplin single-header Notebooks section (no duplicate tree root!)
    auto *nbRow = new QHBoxLayout();
    nbRow->setContentsMargins(0, 0, 6, 0);
    nbRow->setSpacing(0);

    m_notebooksHeaderBtn = new QPushButton(L("笔记本", "Notebooks"), this);
    m_notebooksHeaderBtn->setObjectName(QStringLiteral("SidebarSectionHeader"));
    m_notebooksHeaderBtn->setIconSize(QSize(14, 14));
    m_notebooksHeaderBtn->setCursor(Qt::PointingHandCursor);
    connect(m_notebooksHeaderBtn, &QPushButton::clicked, this, [this]() {
        m_notebooksExpanded = !m_notebooksExpanded;
        m_folderTree->setVisible(m_notebooksExpanded);
    });

    m_addNbBtn = new QPushButton(this);
    m_addNbBtn->setObjectName(QStringLiteral("SidebarAddBtn"));
    m_addNbBtn->setFixedSize(24, 24);
    m_addNbBtn->setIconSize(QSize(14, 14));
    m_addNbBtn->setToolTip(L("新建笔记本", "New notebook"));
    m_addNbBtn->setCursor(Qt::PointingHandCursor);
    connect(m_addNbBtn, &QPushButton::clicked, this, [this]() {
        emit createFolderRequested({});
    });

    nbRow->addWidget(m_notebooksHeaderBtn, 1);
    nbRow->addWidget(m_addNbBtn);
    root->addLayout(nbRow);

    m_folderTree = new QTreeWidget(this);
    m_folderTree->setHeaderHidden(true);
    m_folderTree->setIndentation(16);
    m_folderTree->setRootIsDecorated(true);
    m_folderTree->setAnimated(false);
    m_folderTree->setUniformRowHeights(true);
    m_folderTree->setItemDelegate(new SidebarRowDelegate(m_folderTree));
    m_folderTree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_folderTree, &QTreeWidget::itemClicked, this, &SidebarWidget::onTreeItemClicked);
    connect(m_folderTree, &QTreeWidget::customContextMenuRequested, this, &SidebarWidget::onTreeContextMenu);
    root->addWidget(m_folderTree, 3);

    // Tags section header
    m_tagsHeaderBtn = new QPushButton(L("标签", "Tags"), this);
    m_tagsHeaderBtn->setObjectName(QStringLiteral("SidebarSectionHeader"));
    m_tagsHeaderBtn->setIconSize(QSize(14, 14));
    m_tagsHeaderBtn->setCursor(Qt::PointingHandCursor);
    connect(m_tagsHeaderBtn, &QPushButton::clicked, this, [this]() {
        m_tagsExpanded = !m_tagsExpanded;
        m_tagTree->setVisible(m_tagsExpanded);
    });
    root->addWidget(m_tagsHeaderBtn);

    m_tagTree = new QTreeWidget(this);
    m_tagTree->setHeaderHidden(true);
    m_tagTree->setIndentation(14);
    m_tagTree->setRootIsDecorated(false);
    m_tagTree->setUniformRowHeights(true);
    m_tagTree->setItemDelegate(new SidebarRowDelegate(m_tagTree));
    m_tagTree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tagTree, &QTreeWidget::itemClicked, this, &SidebarWidget::onTreeItemClicked);
    connect(m_tagTree, &QTreeWidget::customContextMenuRequested, this, &SidebarWidget::onTreeContextMenu);
    root->addWidget(m_tagTree, 1);

    // Conflicts & Trash
    m_conflictsBtn = new QPushButton(L("冲突", "Conflicts"), this);
    m_conflictsBtn->setIconSize(QSize(14, 14));
    m_conflictsBtn->setCursor(Qt::PointingHandCursor);
    m_conflictsBtn->setVisible(false);
    connect(m_conflictsBtn, &QPushButton::clicked, this, [this]() {
        emit filterSelected({SidebarFilter::Conflicts, {}, L("冲突", "Conflicts")});
    });
    root->addWidget(m_conflictsBtn);

    m_trashBtn = new QPushButton(L("回收站", "Trash"), this);
    m_trashBtn->setIconSize(QSize(14, 14));
    m_trashBtn->setCursor(Qt::PointingHandCursor);
    connect(m_trashBtn, &QPushButton::clicked, this, [this]() {
        emit filterSelected({SidebarFilter::Trash, {}, L("回收站", "Trash")});
    });
    root->addWidget(m_trashBtn);

    // Joplin Sync Footer
    auto *sep = new QFrame(this);
    sep->setFrameShape(QFrame::HLine);
    sep->setStyleSheet(QStringLiteral("background: rgba(255,255,255,0.12); max-height: 1px; margin: 6px 10px 4px 10px;"));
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
    updateActiveStyles();
}

void SidebarWidget::setTheme(const ThemePalette &palette) {
    m_palette = palette;
    static_cast<SidebarRowDelegate *>(m_folderTree->itemDelegate())->palette = palette;
    static_cast<SidebarRowDelegate *>(m_tagTree->itemDelegate())->palette = palette;
    refreshIcons();
    m_folderTree->viewport()->update();
    m_tagTree->viewport()->update();
}

void SidebarWidget::refreshIcons() {
    const QColor iconCol(m_palette.fgSidebar);
    const QColor mutedCol(m_palette.fgSidebarMuted);
    m_allBtn->setIcon(IconProvider::icon(QStringLiteral("all-notes"), mutedCol, 14));
    m_todosBtn->setIcon(IconProvider::icon(QStringLiteral("todo"), mutedCol, 14));
    m_notebooksHeaderBtn->setIcon(IconProvider::icon(QStringLiteral("book"), iconCol, 14));
    m_addNbBtn->setIcon(IconProvider::icon(QStringLiteral("plus"), iconCol, 14));
    m_tagsHeaderBtn->setIcon(IconProvider::icon(QStringLiteral("tag"), iconCol, 14));
    m_conflictsBtn->setIcon(IconProvider::icon(QStringLiteral("conflict"), QColor(m_palette.warning), 14));
    m_trashBtn->setIcon(IconProvider::icon(QStringLiteral("trash"), mutedCol, 14));
    m_syncBtn->setIcon(IconProvider::icon(QStringLiteral("sync"), iconCol, 13));
    m_settingsBtn->setIcon(IconProvider::icon(QStringLiteral("settings"), iconCol, 14));
}

void SidebarWidget::setCounts(int allNotes, int openTodos, int conflicts, int trash) {
    m_allBtn->setText(QStringLiteral("  %1  %2").arg(L("全部笔记", "All notes")).arg(allNotes));
    m_todosBtn->setText(QStringLiteral("  %1  %2").arg(L("待办事项", "To-dos")).arg(openTodos));
    m_conflictsBtn->setVisible(conflicts > 0 || m_active.kind == SidebarFilter::Conflicts);
    m_conflictsBtn->setText(QStringLiteral("  %1  %2").arg(L("冲突", "Conflicts")).arg(conflicts));
    m_trashBtn->setText(QStringLiteral("  %1  %2").arg(L("回收站", "Trash")).arg(trash));
}

void SidebarWidget::setFolders(const QJsonArray &folders) {
    m_folderTree->clear();

    QHash<QString, QTreeWidgetItem *> byId;
    struct PendingFolder {
        QString id;
        QString parentId;
        QTreeWidgetItem *item;
    };
    QList<PendingFolder> pending;

    for (const QJsonValue &v : folders) {
        const QJsonObject f = v.toObject();
        const QString id = f.value(QStringLiteral("id")).toString();
        const QString title = f.value(QStringLiteral("title")).toString();
        const QString parentId = f.value(QStringLiteral("parent_id")).toString();
        const int count = f.value(QStringLiteral("note_count")).toInt();

        auto *item = new QTreeWidgetItem();
        item->setData(0, RoleKind, QStringLiteral("folder"));
        item->setData(0, RoleId, id);
        item->setData(0, RoleTitle, title);
        item->setData(0, RoleCount, count);
        byId.insert(id, item);
        pending.append({id, parentId, item});
    }

    for (const auto &pf : pending) {
        if (!pf.parentId.isEmpty() && byId.contains(pf.parentId)) {
            byId.value(pf.parentId)->addChild(pf.item);
        } else {
            m_folderTree->addTopLevelItem(pf.item);
        }
    }
    m_folderTree->expandAll();
    updateActiveStyles();
}

void SidebarWidget::setTags(const QJsonArray &tags) {
    m_tagTree->clear();
    for (const QJsonValue &v : tags) {
        const QJsonObject t = v.toObject();
        const QString id = t.value(QStringLiteral("id")).toString();
        const QString title = t.value(QStringLiteral("title")).toString();
        const int count = t.value(QStringLiteral("note_count")).toInt();

        auto *item = new QTreeWidgetItem(m_tagTree);
        item->setData(0, RoleKind, QStringLiteral("tag"));
        item->setData(0, RoleId, id);
        item->setData(0, RoleTitle, title);
        item->setData(0, RoleCount, count);
    }
    updateActiveStyles();
}

void SidebarWidget::setActiveFilter(const SidebarFilter &filter) {
    m_active = filter;
    updateActiveStyles();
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

void SidebarWidget::updateActiveStyles() {
    auto applyProp = [](QPushButton *btn, bool active) {
        btn->setProperty("active", active);
        btn->style()->unpolish(btn);
        btn->style()->polish(btn);
    };
    applyProp(m_allBtn, m_active.kind == SidebarFilter::All);
    applyProp(m_todosBtn, m_active.kind == SidebarFilter::Todos);
    applyProp(m_conflictsBtn, m_active.kind == SidebarFilter::Conflicts);
    applyProp(m_trashBtn, m_active.kind == SidebarFilter::Trash);

    if (m_active.kind != SidebarFilter::Folder) {
        m_folderTree->clearSelection();
    } else {
        QTreeWidgetItemIterator it(m_folderTree);
        while (*it) {
            (*it)->setSelected((*it)->data(0, RoleId).toString() == m_active.id);
            ++it;
        }
    }
    if (m_active.kind != SidebarFilter::Tag) {
        m_tagTree->clearSelection();
    } else {
        QTreeWidgetItemIterator it(m_tagTree);
        while (*it) {
            (*it)->setSelected((*it)->data(0, RoleId).toString() == m_active.id);
            ++it;
        }
    }
}

void SidebarWidget::onTreeItemClicked(QTreeWidgetItem *item, int) {
    if (!item) return;
    const QString kind = item->data(0, RoleKind).toString();
    const QString id = item->data(0, RoleId).toString();
    const QString title = item->data(0, RoleTitle).toString();
    if (kind == QStringLiteral("folder")) {
        emit filterSelected({SidebarFilter::Folder, id, title});
    } else if (kind == QStringLiteral("tag")) {
        emit filterSelected({SidebarFilter::Tag, id, title});
    }
}

void SidebarWidget::onTreeContextMenu(const QPoint &pos) {
    auto *tree = qobject_cast<QTreeWidget *>(sender());
    if (!tree) return;
    QTreeWidgetItem *item = tree->itemAt(pos);
    if (!item) return;
    const QString kind = item->data(0, RoleKind).toString();
    const QString id = item->data(0, RoleId).toString();
    const QString title = item->data(0, RoleTitle).toString();

    QMenu menu(this);
    if (kind == QStringLiteral("folder")) {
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
        menu.exec(tree->viewport()->mapToGlobal(pos));
    } else if (kind == QStringLiteral("tag")) {
        menu.addAction(L("重命名标签", "Rename tag"), [this, id, title]() {
            emit renameTagRequested(id, title);
        });
        menu.addAction(L("删除标签", "Delete tag"), [this, id, title]() {
            emit deleteTagRequested(id, title);
        });
        menu.exec(tree->viewport()->mapToGlobal(pos));
    }
}
