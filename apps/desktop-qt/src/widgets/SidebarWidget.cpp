#include "SidebarWidget.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QMenu>
#include <QStyle>
#include <QVBoxLayout>

#include "core/I18n.h"

namespace {
constexpr int RoleKind = Qt::UserRole + 1;
constexpr int RoleId = Qt::UserRole + 2;
constexpr int RoleTitle = Qt::UserRole + 3;
} // namespace

SidebarWidget::SidebarWidget(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("SidebarWidget"));
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumWidth(180);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(6, 8, 6, 8);
    root->setSpacing(3);

    m_allBtn = new QPushButton(L("全部笔记", "All notes"), this);
    m_allBtn->setCursor(Qt::PointingHandCursor);
    connect(m_allBtn, &QPushButton::clicked, this, [this]() {
        emit filterSelected({SidebarFilter::All, {}, L("全部笔记", "All notes")});
    });
    root->addWidget(m_allBtn);

    m_todosBtn = new QPushButton(L("待办事项", "To-dos"), this);
    m_todosBtn->setCursor(Qt::PointingHandCursor);
    connect(m_todosBtn, &QPushButton::clicked, this, [this]() {
        emit filterSelected({SidebarFilter::Todos, {}, L("待办事项", "To-dos")});
    });
    root->addWidget(m_todosBtn);

    // Notebooks & Tags tree
    auto *nbHeaderRow = new QHBoxLayout();
    nbHeaderRow->setContentsMargins(6, 6, 4, 0);
    auto *nbLabel = new QLabel(L("笔记本", "Notebooks"), this);
    nbLabel->setStyleSheet(QStringLiteral("font-size: 11px; font-weight: 600; color: #959ca8; background: transparent;"));
    auto *addNbBtn = new QPushButton(QStringLiteral("+"), this);
    addNbBtn->setFixedSize(22, 22);
    addNbBtn->setToolTip(L("新建笔记本", "New notebook"));
    addNbBtn->setStyleSheet(QStringLiteral("text-align: center; padding: 0px; font-size: 15px;"));
    addNbBtn->setCursor(Qt::PointingHandCursor);
    connect(addNbBtn, &QPushButton::clicked, this, [this]() {
        emit createFolderRequested({});
    });
    nbHeaderRow->addWidget(nbLabel);
    nbHeaderRow->addStretch();
    nbHeaderRow->addWidget(addNbBtn);
    root->addLayout(nbHeaderRow);

    m_tree = new QTreeWidget(this);
    m_tree->setHeaderHidden(true);
    m_tree->setIndentation(14);
    m_tree->setAnimated(false);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tree, &QTreeWidget::itemClicked, this, &SidebarWidget::onTreeItemClicked);
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, &SidebarWidget::onTreeContextMenu);
    root->addWidget(m_tree, 1);

    m_notebooksRoot = new QTreeWidgetItem(m_tree, {L("笔记本", "Notebooks")});
    m_notebooksRoot->setExpanded(true);
    m_notebooksRoot->setFlags(Qt::ItemIsEnabled);
    m_notebooksRoot->setData(0, RoleKind, QStringLiteral("section"));

    m_tagsRoot = new QTreeWidgetItem(m_tree, {L("标签", "Tags")});
    m_tagsRoot->setExpanded(true);
    m_tagsRoot->setFlags(Qt::ItemIsEnabled);
    m_tagsRoot->setData(0, RoleKind, QStringLiteral("section"));

    m_conflictsBtn = new QPushButton(L("冲突", "Conflicts"), this);
    m_conflictsBtn->setCursor(Qt::PointingHandCursor);
    m_conflictsBtn->setVisible(false);
    connect(m_conflictsBtn, &QPushButton::clicked, this, [this]() {
        emit filterSelected({SidebarFilter::Conflicts, {}, L("冲突", "Conflicts")});
    });
    root->addWidget(m_conflictsBtn);

    m_trashBtn = new QPushButton(L("回收站", "Trash"), this);
    m_trashBtn->setCursor(Qt::PointingHandCursor);
    connect(m_trashBtn, &QPushButton::clicked, this, [this]() {
        emit filterSelected({SidebarFilter::Trash, {}, L("回收站", "Trash")});
    });
    root->addWidget(m_trashBtn);

    // Sync footer
    auto *sep = new QFrame(this);
    sep->setFrameShape(QFrame::HLine);
    sep->setStyleSheet(QStringLiteral("background: rgba(255,255,255,0.1); max-height: 1px; margin: 4px 0;"));
    root->addWidget(sep);

    m_syncStatusLabel = new QLabel(L("就绪", "Ready"), this);
    m_syncStatusLabel->setStyleSheet(QStringLiteral("font-size: 11px; padding: 2px 4px; opacity: 0.85;"));
    m_syncStatusLabel->setCursor(Qt::PointingHandCursor);
    m_syncStatusLabel->installEventFilter(this);
    root->addWidget(m_syncStatusLabel);

    m_syncDetailsLabel = new QLabel(this);
    m_syncDetailsLabel->setWordWrap(true);
    m_syncDetailsLabel->setVisible(false);
    m_syncDetailsLabel->setStyleSheet(QStringLiteral("font-size: 11px; padding: 2px 4px; opacity: 0.72;"));
    root->addWidget(m_syncDetailsLabel);

    auto *footerRow = new QHBoxLayout();
    footerRow->setContentsMargins(0, 2, 0, 0);
    footerRow->setSpacing(6);

    m_syncBtn = new QPushButton(L("↻ 立即同步", "↻ Synchronize"), this);
    m_syncBtn->setObjectName(QStringLiteral("SidebarSyncBtn"));
    m_syncBtn->setCursor(Qt::PointingHandCursor);
    connect(m_syncBtn, &QPushButton::clicked, this, &SidebarWidget::syncNowRequested);

    m_settingsBtn = new QPushButton(QStringLiteral("⚙"), this);
    m_settingsBtn->setObjectName(QStringLiteral("SidebarSyncBtn"));
    m_settingsBtn->setFixedWidth(30);
    m_settingsBtn->setToolTip(L("选项", "Options"));
    m_settingsBtn->setCursor(Qt::PointingHandCursor);
    connect(m_settingsBtn, &QPushButton::clicked, this, &SidebarWidget::openSettingsRequested);

    footerRow->addWidget(m_syncBtn, 1);
    footerRow->addWidget(m_settingsBtn);
    root->addLayout(footerRow);

    updateActiveStyles();
}

void SidebarWidget::setCounts(int allNotes, int openTodos, int conflicts, int trash) {
    m_allBtn->setText(QStringLiteral("%1  %2").arg(L("全部笔记", "All notes")).arg(allNotes));
    m_todosBtn->setText(QStringLiteral("%1  %2").arg(L("待办事项", "To-dos")).arg(openTodos));
    m_conflictsBtn->setVisible(conflicts > 0 || m_active.kind == SidebarFilter::Conflicts);
    m_conflictsBtn->setText(QStringLiteral("%1  %2").arg(L("冲突", "Conflicts")).arg(conflicts));
    m_trashBtn->setText(QStringLiteral("%1  %2").arg(L("回收站", "Trash")).arg(trash));
}

void SidebarWidget::setFolders(const QJsonArray &folders) {
    while (m_notebooksRoot->childCount() > 0) {
        delete m_notebooksRoot->takeChild(0);
    }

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
        item->setText(0, QStringLiteral("%1  %2").arg(title).arg(count));
        item->setData(0, RoleKind, QStringLiteral("folder"));
        item->setData(0, RoleId, id);
        item->setData(0, RoleTitle, title);
        byId.insert(id, item);
        pending.append({id, parentId, item});
    }

    for (const auto &pf : pending) {
        if (!pf.parentId.isEmpty() && byId.contains(pf.parentId)) {
            byId.value(pf.parentId)->addChild(pf.item);
        } else {
            m_notebooksRoot->addChild(pf.item);
        }
    }
    m_notebooksRoot->setExpanded(true);
    updateActiveStyles();
}

void SidebarWidget::setTags(const QJsonArray &tags) {
    while (m_tagsRoot->childCount() > 0) {
        delete m_tagsRoot->takeChild(0);
    }

    for (const QJsonValue &v : tags) {
        const QJsonObject t = v.toObject();
        const QString id = t.value(QStringLiteral("id")).toString();
        const QString title = t.value(QStringLiteral("title")).toString();
        const int count = t.value(QStringLiteral("note_count")).toInt();

        auto *item = new QTreeWidgetItem(m_tagsRoot);
        item->setText(0, QStringLiteral("# %1  %2").arg(title).arg(count));
        item->setData(0, RoleKind, QStringLiteral("tag"));
        item->setData(0, RoleId, id);
        item->setData(0, RoleTitle, title);
    }
    m_tagsRoot->setExpanded(true);
    updateActiveStyles();
}

void SidebarWidget::setActiveFilter(const SidebarFilter &filter) {
    m_active = filter;
    updateActiveStyles();
}

void SidebarWidget::setSyncStatus(const QString &shortText, const QString &detailsText, bool syncing) {
    m_syncStatusLabel->setText(shortText);
    m_lastSyncDetails = detailsText;
    if (!detailsText.isEmpty()) {
        m_syncDetailsLabel->setText(detailsText);
    }
    m_syncBtn->setEnabled(!syncing);
    m_syncBtn->setText(syncing ? L("同步中…", "Syncing…") : L("↻ 立即同步", "↻ Synchronize"));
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

    if (m_active.kind != SidebarFilter::Folder && m_active.kind != SidebarFilter::Tag) {
        m_tree->clearSelection();
    } else {
        QTreeWidgetItemIterator it(m_tree);
        while (*it) {
            const QString kind = (*it)->data(0, RoleKind).toString();
            const QString id = (*it)->data(0, RoleId).toString();
            const bool match =
                (m_active.kind == SidebarFilter::Folder && kind == QStringLiteral("folder") && id == m_active.id) ||
                (m_active.kind == SidebarFilter::Tag && kind == QStringLiteral("tag") && id == m_active.id);
            (*it)->setSelected(match);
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
    QTreeWidgetItem *item = m_tree->itemAt(pos);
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
        menu.exec(m_tree->viewport()->mapToGlobal(pos));
    } else if (kind == QStringLiteral("tag")) {
        menu.addAction(L("重命名标签", "Rename tag"), [this, id, title]() {
            emit renameTagRequested(id, title);
        });
        menu.addAction(L("删除标签", "Delete tag"), [this, id, title]() {
            emit deleteTagRequested(id, title);
        });
        menu.exec(m_tree->viewport()->mapToGlobal(pos));
    }
}
