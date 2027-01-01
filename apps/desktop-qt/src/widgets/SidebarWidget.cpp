#include "SidebarWidget.h"

#include <QApplication>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPolygonF>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <algorithm>

#include "core/I18n.h"
#include "core/IconProvider.h"
#include "core/JoplinSort.h"

namespace {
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
constexpr int RoleEmoji = Qt::UserRole + 12;
constexpr int RoleRawIcon = Qt::UserRole + 13;
constexpr int RoleParentId = Qt::UserRole + 14;

QString extractEmojiFromIcon(const QString &raw) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) return {};
    if (trimmed.startsWith(QLatin1Char('{'))) {
        const QJsonDocument doc = QJsonDocument::fromJson(trimmed.toUtf8());
        if (doc.isObject()) {
            const QString e = doc.object().value(QStringLiteral("emoji")).toString().trimmed();
            if (!e.isEmpty()) return e;
        }
        return {};
    }
    return trimmed;
}

// Unified Joplin FolderAndTagList delegate: exact Joplin Desktop order —
// Notebooks header ([collapse-all] [+]) → All Notes → To-dos → nested folders →
// collapsible Tags → tags → Conflicts → Trash in ONE continuous scroll list.
class UnifiedSidebarDelegate : public QStyledItemDelegate {
public:
    explicit UnifiedSidebarDelegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) {}
    ThemePalette palette = ThemeManager::paletteFor(QStringLiteral("light"));

    static QRect plusButtonRect(const QRect &rowRect) {
        return QRect(rowRect.right() - 28, rowRect.top() + (rowRect.height() - 24) / 2, 24, 24);
    }
    static QRect collapseAllButtonRect(const QRect &rowRect) {
        return QRect(rowRect.right() - 54, rowRect.top() + (rowRect.height() - 24) / 2, 24, 24);
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &index) const override {
        const QString kind = index.data(RoleKind).toString();
        if (kind == QStringLiteral("spacer")) {
            return QSize(160, 8);
        }
        if (kind == QStringLiteral("header_notebooks")) {
            return QSize(160, 36);
        }
        return QSize(160, 30);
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

        const bool isHeader = (kind == QStringLiteral("header_notebooks")
                               || kind == QStringLiteral("header_saved_searches")
                               || kind == QStringLiteral("header_tags"));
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

        int x = r.left() + 9 + depth * 15;

        // Crisp solid white Joplin expand/collapse caret (exact `fas fa-caret-down` / `right`)
        if (expandable) {
            const qreal cy = r.top() + r.height() * 0.5;
            const qreal cx = x + 4.5;
            QPolygonF tri;
            if (expanded) {
                tri << QPointF(cx - 3.8, cy - 2.1)
                    << QPointF(cx + 3.8, cy - 2.1)
                    << QPointF(cx, cy + 2.7);
            } else {
                tri << QPointF(cx - 2.0, cy - 3.8)
                    << QPointF(cx + 2.8, cy)
                    << QPointF(cx - 2.0, cy + 3.8);
            }
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(palette.fgSidebar));
            p->drawPolygon(tri);
            x += 15;
        } else if (kind == QStringLiteral("folder") || kind == QStringLiteral("tag") ||
                   kind == QStringLiteral("saved_search") || kind == QStringLiteral("pinned") ||
                   kind == QStringLiteral("all") || kind == QStringLiteral("todos")) {
            x += 15;
        }

        // Leading Joplin monochrome icon OR custom folder emoji
        const QString customEmoji = index.data(RoleEmoji).toString();
        if (!customEmoji.isEmpty()) {
            QFont ef = opt.font;
            ef.setPixelSize(13);
            p->setFont(ef);
            p->setPen(QColor(palette.fgSidebar));
            p->drawText(QRect(x, r.top(), 18, r.height()), Qt::AlignVCenter | Qt::AlignLeft, customEmoji);
            x += 20;
        } else if (!iconName.isEmpty()) {
            QColor iconCol = isHeader ? QColor(palette.fgSidebar)
                           : (kind == QStringLiteral("conflicts")) ? QColor(palette.warning)
                                                                   : QColor(palette.fgSidebarMuted);
            if (selected) iconCol = QColor(palette.fgSidebar);
            const int iconSz = (kind == QStringLiteral("header_notebooks")) ? 15 : 13;
            const QIcon ic = IconProvider::icon(iconName, iconCol, iconSz);
            ic.paint(p, QRect(x, r.top() + (r.height() - iconSz) / 2, iconSz, iconSz));
            x += (iconSz + 7);
        }

        // Title text
        QFont f = opt.font;
        f.setPixelSize((kind == QStringLiteral("header_notebooks")) ? 14 : 13);
        f.setWeight(isHeader ? QFont::Bold : QFont::Normal);
        p->setFont(f);

        QColor titleCol(palette.fgSidebar);
        if (!selected && !isHeader) {
            titleCol.setAlphaF(0.92);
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
            const QIcon colIc = IconProvider::icon(QStringLiteral("collapse-all"), QColor(palette.fgSidebar), 15);
            colIc.paint(p, QRect(cr.left() + (cr.width() - 15) / 2, cr.top() + (cr.height() - 15) / 2, 15, 15));
        }
        if (hasPlus) {
            const QRect pr = plusButtonRect(r);
            const QIcon plusIc = IconProvider::icon(QStringLiteral("plus-bold"), QColor(palette.fgSidebar), 14);
            plusIc.paint(p, QRect(pr.left() + (pr.width() - 14) / 2, pr.top() + (pr.height() - 14) / 2, 14, 14));
        }

        p->restore();
    }
};

// Custom QTreeWidget capturing clicks on inline [collapse-all]/[+]/chevron buttons,
// note drops, AND folder drag-and-drop reparenting / custom reordering.
class UnifiedSidebarTree : public QTreeWidget {
public:
    static constexpr const char *kNoteIdsMime = "application/x-jotlite-note-ids";
    static constexpr const char *kFolderIdMime = "application/x-jotlite-folder-id";

    enum DropZone { DropNone, DropAbove, DropInside, DropBelow };

    explicit UnifiedSidebarTree(QWidget *parent = nullptr) : QTreeWidget(parent) {
        setAcceptDrops(true);
    }
    QColor dropAccent = QColor(QStringLiteral("#3b82f6"));
    std::function<void()> onNewNotebookClick;
    std::function<void()> onCollapseAllClick;
    std::function<void(const QString &)> onFolderChevronClick;
    std::function<void(const QStringList &, const QString &)> onNotesDroppedOnFolder;
    std::function<void(const QStringList &, const QString &)> onNotesDroppedOnTag;
    std::function<void(const QStringList &)> onNotesDroppedOnTrash;
    std::function<void(const QString &, const QString &)> onFolderMoved;
    std::function<void(const QString &, const QString &, const QString &, bool)> onFolderReordered;
    std::function<void(const QString &, const QString &)> onFolderDroppedOnTrash;

protected:
    void dragEnterEvent(QDragEnterEvent *event) override {
        if (event->mimeData() &&
            (event->mimeData()->hasFormat(QString::fromLatin1(kNoteIdsMime)) ||
             event->mimeData()->hasFormat(QString::fromLatin1(kFolderIdMime)))) {
            event->acceptProposedAction();
            return;
        }
        QTreeWidget::dragEnterEvent(event);
    }

    void dragLeaveEvent(QDragLeaveEvent *event) override {
        m_dropTarget = nullptr;
        m_dropZone = DropNone;
        viewport()->update();
        QTreeWidget::dragLeaveEvent(event);
    }

    void dragMoveEvent(QDragMoveEvent *event) override {
        m_dropTarget = nullptr;
        m_dropZone = DropNone;
        if (event->mimeData() && event->mimeData()->hasFormat(QString::fromLatin1(kNoteIdsMime))) {
            QTreeWidgetItem *item = itemAt(event->position().toPoint());
            const QString kind = item ? item->data(0, RoleKind).toString() : QString();
            if (kind == QStringLiteral("folder") || kind == QStringLiteral("tag") || kind == QStringLiteral("trash")) {
                m_dropTarget = item;
                m_dropZone = DropInside;
                event->acceptProposedAction();
            } else {
                event->ignore();
            }
            viewport()->update();
            return;
        }
        if (event->mimeData() && event->mimeData()->hasFormat(QString::fromLatin1(kFolderIdMime))) {
            const QStringList payload = QString::fromUtf8(event->mimeData()->data(QString::fromLatin1(kFolderIdMime))).split(QLatin1Char('\n'));
            const QString draggedId = payload.isEmpty() ? QString() : payload.first();
            const QPoint pt = event->position().toPoint();
            QTreeWidgetItem *item = itemAt(pt);
            const QString kind = item ? item->data(0, RoleKind).toString() : QString();
            if (kind == QStringLiteral("folder")) {
                const QString targetId = item->data(0, RoleId).toString();
                if (!draggedId.isEmpty() && targetId != draggedId) {
                    const QRect r = visualItemRect(item);
                    const int relY = pt.y() - r.top();
                    const int edge = qMax(6, r.height() / 4);
                    m_dropTarget = item;
                    if (relY < edge) m_dropZone = DropAbove;
                    else if (relY > r.height() - edge) m_dropZone = DropBelow;
                    else m_dropZone = DropInside;
                    event->acceptProposedAction();
                    viewport()->update();
                    return;
                }
            } else if (kind == QStringLiteral("header_notebooks") || kind == QStringLiteral("all") || kind == QStringLiteral("trash")) {
                m_dropTarget = item;
                m_dropZone = DropInside;
                event->acceptProposedAction();
                viewport()->update();
                return;
            }
            event->ignore();
            viewport()->update();
            return;
        }
        QTreeWidget::dragMoveEvent(event);
    }

    void dropEvent(QDropEvent *event) override {
        QTreeWidgetItem *targetItem = m_dropTarget;
        const DropZone zone = m_dropZone;
        m_dropTarget = nullptr;
        m_dropZone = DropNone;
        viewport()->update();

        if (event->mimeData() && event->mimeData()->hasFormat(QString::fromLatin1(kNoteIdsMime))) {
            QTreeWidgetItem *item = targetItem ? targetItem : itemAt(event->position().toPoint());
            if (!item) return;
            const QString raw = QString::fromUtf8(event->mimeData()->data(QString::fromLatin1(kNoteIdsMime)));
            const QStringList ids = raw.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            if (ids.isEmpty()) return;
            const QString kind = item->data(0, RoleKind).toString();
            if (kind == QStringLiteral("folder") && onNotesDroppedOnFolder) {
                onNotesDroppedOnFolder(ids, item->data(0, RoleId).toString());
                event->acceptProposedAction();
            } else if (kind == QStringLiteral("tag") && onNotesDroppedOnTag) {
                const QString fullTag = item->data(0, RoleRawIcon).toString();
                onNotesDroppedOnTag(ids, fullTag.isEmpty() ? item->data(0, RoleTitle).toString() : fullTag);
                event->acceptProposedAction();
            } else if (kind == QStringLiteral("trash") && onNotesDroppedOnTrash) {
                onNotesDroppedOnTrash(ids);
                event->acceptProposedAction();
            }
            return;
        }

        if (event->mimeData() && event->mimeData()->hasFormat(QString::fromLatin1(kFolderIdMime))) {
            const QStringList payload = QString::fromUtf8(event->mimeData()->data(QString::fromLatin1(kFolderIdMime))).split(QLatin1Char('\n'));
            if (payload.isEmpty() || payload.first().isEmpty()) return;
            const QString draggedId = payload.first();
            const QString draggedTitle = payload.size() > 1 ? payload.at(1) : QString();
            QTreeWidgetItem *item = targetItem ? targetItem : itemAt(event->position().toPoint());
            if (!item) return;
            const QString kind = item->data(0, RoleKind).toString();
            if (kind == QStringLiteral("header_notebooks") || kind == QStringLiteral("all")) {
                if (onFolderMoved) onFolderMoved(draggedId, QString());
                event->acceptProposedAction();
            } else if (kind == QStringLiteral("trash")) {
                if (onFolderDroppedOnTrash) onFolderDroppedOnTrash(draggedId, draggedTitle);
                event->acceptProposedAction();
            } else if (kind == QStringLiteral("folder")) {
                const QString targetId = item->data(0, RoleId).toString();
                if (targetId == draggedId) return;
                if (zone == DropInside) {
                    if (onFolderMoved) onFolderMoved(draggedId, targetId);
                } else if (zone == DropAbove || zone == DropBelow) {
                    const QString targetParent = item->data(0, RoleParentId).toString();
                    if (onFolderReordered) onFolderReordered(draggedId, targetId, targetParent, zone == DropAbove);
                }
                event->acceptProposedAction();
            }
            return;
        }
        QTreeWidget::dropEvent(event);
    }

    void paintEvent(QPaintEvent *event) override {
        QTreeWidget::paintEvent(event);
        if (!m_dropTarget || m_dropZone == DropNone) return;
        const QRect r = visualItemRect(m_dropTarget);
        if (!r.isValid()) return;
        QPainter p(viewport());
        p.setRenderHint(QPainter::Antialiasing, true);
        if (m_dropZone == DropInside) {
            QColor fill = dropAccent;
            fill.setAlpha(42);
            p.fillRect(r.adjusted(2, 1, -2, -1), fill);
            p.setPen(QPen(dropAccent, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(2, 1, -2, -1), 3, 3);
        } else {
            const int y = (m_dropZone == DropAbove) ? (r.top() + 1) : (r.bottom() - 1);
            p.setPen(QPen(dropAccent, 2.2));
            p.drawLine(r.left() + 8, y, r.right() - 8, y);
        }
    }

    void mousePressEvent(QMouseEvent *event) override {
        m_dragFolderId.clear();
        m_dragFolderTitle.clear();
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
                    const QRect chevRect(rowRect.left() + 5 + depth * 15, rowRect.top(), 19, rowRect.height());
                    if (chevRect.contains(event->pos())) {
                        if (onFolderChevronClick) onFolderChevronClick(item->data(0, RoleId).toString());
                        event->accept();
                        return;
                    }
                }
                if (item->data(0, RoleKind).toString() == QStringLiteral("folder")) {
                    m_dragStartPos = event->pos();
                    m_dragFolderId = item->data(0, RoleId).toString();
                    m_dragFolderTitle = item->data(0, RoleTitle).toString();
                }
            }
        }
        QTreeWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        if ((event->buttons() & Qt::LeftButton) && !m_dragFolderId.isEmpty()) {
            if ((event->pos() - m_dragStartPos).manhattanLength() >= QApplication::startDragDistance()) {
                auto *drag = new QDrag(this);
                auto *md = new QMimeData();
                md->setData(QString::fromLatin1(kFolderIdMime),
                            (m_dragFolderId + QLatin1Char('\n') + m_dragFolderTitle).toUtf8());
                drag->setMimeData(md);
                m_dragFolderId.clear();
                drag->exec(Qt::MoveAction);
                return;
            }
        }
        QTreeWidget::mouseMoveEvent(event);
    }

private:
    QPoint m_dragStartPos;
    QString m_dragFolderId;
    QString m_dragFolderTitle;
    QTreeWidgetItem *m_dropTarget = nullptr;
    DropZone m_dropZone = DropNone;
};

} // namespace

SidebarWidget::SidebarWidget(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("SidebarWidget"));
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumWidth(185);
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 4, 0, 8);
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
    tree->onNotesDroppedOnFolder = [this](const QStringList &ids, const QString &fid) {
        emit notesDroppedOnFolder(ids, fid);
    };
    tree->onNotesDroppedOnTag = [this](const QStringList &ids, const QString &tagTitle) {
        emit notesDroppedOnTag(ids, tagTitle);
    };
    tree->onNotesDroppedOnTrash = [this](const QStringList &ids) {
        emit notesDroppedOnTrash(ids);
    };
    tree->onFolderMoved = [this](const QString &draggedId, const QString &newParentId) {
        emit moveFolderRequested(draggedId, newParentId);
    };
    tree->onFolderDroppedOnTrash = [this](const QString &draggedId, const QString &draggedTitle) {
        emit deleteFolderRequested(draggedId, draggedTitle);
    };
    tree->onFolderReordered = [this](const QString &draggedId, const QString &targetId, const QString &targetParentId, bool placeAbove) {
        // Collect siblings currently under `targetParentId` in displayed order
        QStringList siblings;
        for (int i = 0; i < m_navTree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *it = m_navTree->topLevelItem(i);
            if (it->data(0, RoleKind).toString() != QStringLiteral("folder")) continue;
            if (it->data(0, RoleParentId).toString() != targetParentId) continue;
            const QString fid = it->data(0, RoleId).toString();
            if (fid != draggedId) siblings.append(fid);
        }
        int insertIdx = siblings.indexOf(targetId);
        if (insertIdx < 0) insertIdx = siblings.size();
        else if (!placeAbove) ++insertIdx;
        siblings.insert(insertIdx, draggedId);

        m_folderSortField = QStringLiteral("order");
        m_folderSortReverse = false;
        emit folderSortChanged(m_folderSortField, m_folderSortReverse);
        emit foldersReordered(draggedId, targetParentId, siblings);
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
    connect(m_syncBtn, &QPushButton::clicked, this, [this]() {
        if (m_syncing) {
            emit cancelSyncRequested();
        } else {
            emit syncNowRequested();
        }
    });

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
    static_cast<UnifiedSidebarTree *>(m_navTree)->dropAccent = QColor(palette.accent);
    refreshIcons();
    m_navTree->viewport()->update();
}

void SidebarWidget::refreshIcons() {
    const QColor iconCol(m_palette.fgSidebar);
    m_syncBtn->setIcon(IconProvider::icon(QStringLiteral("sync"), iconCol, 13));
    m_settingsBtn->setIcon(IconProvider::icon(QStringLiteral("settings"), iconCol, 14));
}

void SidebarWidget::setCounts(int allNotes, int openTodos, int conflicts, int trash, int pinned) {
    m_allCount = allNotes;
    m_pinnedCount = pinned;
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

void SidebarWidget::setSavedSearches(const QJsonArray &savedSearches) {
    m_savedSearches = savedSearches;
    rebuildNavTree();
}

void SidebarWidget::setActiveFilter(const SidebarFilter &filter) {
    m_active = filter;
    updateActiveSelection();
}

void SidebarWidget::setSyncStatus(const QString &shortText, const QString &detailsText, bool syncing) {
    m_syncing = syncing;
    m_syncStatusLabel->setText(shortText);
    if (!detailsText.isEmpty()) {
        m_syncDetailsLabel->setText(detailsText);
        m_syncDetailsLabel->setVisible(true);
    } else {
        m_syncDetailsLabel->setVisible(false);
    }
    m_syncBtn->setEnabled(true);
    m_syncBtn->setText(syncing ? L(" 取消同步", " Cancel sync") : L(" 立即同步", " Synchronize"));
    const QColor iconCol(m_palette.fgSidebar);
    m_syncBtn->setIcon(IconProvider::icon(syncing ? QStringLiteral("close") : QStringLiteral("sync"), iconCol, 13));
}

void SidebarWidget::setFolderSort(const QString &field, bool reverse) {
    if (field == QStringLiteral("last_note_updated_time")) {
        m_folderSortField = QStringLiteral("last_note_updated_time");
    } else if (field == QStringLiteral("order")) {
        m_folderSortField = QStringLiteral("order");
    } else {
        m_folderSortField = QStringLiteral("title");
    }
    m_folderSortReverse = reverse;
    rebuildNavTree();
}

void SidebarWidget::setShowNoteCounts(bool show) {
    if (m_showNoteCounts == show) return;
    m_showNoteCounts = show;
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
    if (m_pinnedCount > 0 || m_active.kind == SidebarFilter::Pinned) {
        addRow("pinned", {}, L("已置顶", "Pinned"), "pin", 0, m_showNoteCounts && m_pinnedCount > 0, m_pinnedCount);
    }

    if (m_notebooksExpanded) {
        struct FolderInfo {
            QString id;
            QString parentId;
            QString title;
            QString rawIcon;
            QString emoji;
            int count = 0;
            qint64 updatedTime = 0;
            qint64 effectiveTime = 0;
            double order = 0.0;
        };
        QList<FolderInfo> allFolders;
        QHash<QString, QList<int>> childrenOf;
        QSet<QString> idSet;
        for (const QJsonValue &v : m_folders) {
            const QJsonObject f = v.toObject();
            const qint64 upd = f.value(QStringLiteral("updated_time")).toInteger();
            const qint64 lastNoteUpd = f.value(QStringLiteral("last_note_updated_time")).toInteger(upd);
            const QString rawIcon = f.value(QStringLiteral("icon")).toString();
            FolderInfo info{
                f.value(QStringLiteral("id")).toString(),
                f.value(QStringLiteral("parent_id")).toString(),
                f.value(QStringLiteral("title")).toString(),
                rawIcon,
                extractEmojiFromIcon(rawIcon),
                f.value(QStringLiteral("note_count")).toInt(),
                upd,
                qMax(upd, lastNoteUpd),
                f.value(QStringLiteral("order")).toDouble(0.0)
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

        const QCollator collator = JoplinSort::makeCollator();
        const bool byLastModified = (m_folderSortField == QStringLiteral("last_note_updated_time"));
        const bool byCustomOrder = (m_folderSortField == QStringLiteral("order"));
        const bool reverse = m_folderSortReverse;
        auto sortIndices = [&](QList<int> &indices) {
            std::stable_sort(indices.begin(), indices.end(), [&](int a, int b) {
                const auto &fa = allFolders[a];
                const auto &fb = allFolders[b];
                if (byCustomOrder) {
                    const bool aHas = fa.order > 0.0;
                    const bool bHas = fb.order > 0.0;
                    if (aHas != bHas) return aHas;
                    if (aHas && qAbs(fa.order - fb.order) > 0.0001) {
                        return reverse ? (fa.order > fb.order) : (fa.order < fb.order);
                    }
                } else if (byLastModified) {
                    if (fa.effectiveTime != fb.effectiveTime) {
                        return reverse ? (fa.effectiveTime < fb.effectiveTime)
                                       : (fa.effectiveTime > fb.effectiveTime);
                    }
                }
                const int cmp = JoplinSort::compareNatural(fa.title, fb.title, collator);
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
            auto *row = addRow("folder", fi.id, fi.title, {}, depth, m_showNoteCounts && fi.count > 0, fi.count, hasKids, isExp, false);
            row->setData(0, RoleEmoji, fi.emoji);
            row->setData(0, RoleRawIcon, fi.rawIcon);
            row->setData(0, RoleParentId, idSet.contains(fi.parentId) ? fi.parentId : QString());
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

    // 2.5 Saved Searches (Smart Views) right above Tags when user has saved any
    if (!m_savedSearches.isEmpty()) {
        addRow("spacer", {}, {}, {}, 0, false, 0);
        addRow("header_saved_searches", {}, L("常用筛选", "Saved Searches"), "search", 0, false, 0, true, m_savedSearchesExpanded, false);
        if (m_savedSearchesExpanded) {
            for (int i = 0; i < m_savedSearches.size(); ++i) {
                const QJsonObject ss = m_savedSearches.at(i).toObject();
                const QString name = ss.value(QStringLiteral("name")).toString();
                const QString query = ss.value(QStringLiteral("query")).toString();
                auto *row = addRow("saved_search", QString::number(i), name, "search", 0, false, 0);
                row->setData(0, RoleRawIcon, query);
                row->setToolTip(0, query);
            }
        }
    }

    // 3. Tags collapsible section right below Trash (supports nested `parent/child` tags & Ctrl multi-tag)
    addRow("spacer", {}, {}, {}, 0, false, 0);
    addRow("header_tags", {}, L("标签", "Tags"), "tag", 0, false, 0, true, m_tagsExpanded, false);
    if (m_tagsExpanded) {
        QList<QJsonObject> sortedTags;
        sortedTags.reserve(m_tags.size());
        for (const QJsonValue &v : m_tags) {
            sortedTags.append(v.toObject());
        }
        const QCollator tagCollator = JoplinSort::makeCollator();
        std::stable_sort(sortedTags.begin(), sortedTags.end(), [&](const QJsonObject &a, const QJsonObject &b) {
            return JoplinSort::compareNatural(
                a.value(QStringLiteral("title")).toString(),
                b.value(QStringLiteral("title")).toString(),
                tagCollator
            ) < 0;
        });

        QSet<QString> emittedGroups;
        for (const QJsonObject &t : sortedTags) {
            const QString tid = t.value(QStringLiteral("id")).toString();
            const QString fullTitle = t.value(QStringLiteral("title")).toString();
            const int cnt = t.value(QStringLiteral("note_count")).toInt();
            const int slash = fullTitle.indexOf(QLatin1Char('/'));
            if (slash > 0 && slash + 1 < fullTitle.size()) {
                const QString group = fullTitle.left(slash);
                const QString sub = fullTitle.mid(slash + 1);
                if (!emittedGroups.contains(group)) {
                    emittedGroups.insert(group);
                    const bool gExp = !m_collapsedTagGroups.contains(group);
                    addRow("tag_group", group, group, "tag", 0, false, 0, true, gExp, false);
                }
                if (!m_collapsedTagGroups.contains(group)) {
                    auto *row = addRow("tag", tid, sub, {}, 1, m_showNoteCounts, cnt);
                    row->setData(0, RoleRawIcon, fullTitle);
                    row->setToolTip(0, fullTitle + L("（按住 Ctrl 点击可组合多标签筛选）", " (Ctrl+Click to intersect multiple tags)"));
                }
            } else {
                auto *row = addRow("tag", tid, fullTitle, {}, 0, m_showNoteCounts, cnt);
                row->setData(0, RoleRawIcon, fullTitle);
                row->setToolTip(0, fullTitle + L("（按住 Ctrl 点击可组合多标签筛选）", " (Ctrl+Click to intersect multiple tags)"));
            }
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
            (m_active.kind == SidebarFilter::Pinned && kind == QStringLiteral("pinned")) ||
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
    if (kind == QStringLiteral("header_saved_searches")) {
        m_savedSearchesExpanded = !m_savedSearchesExpanded;
        rebuildNavTree();
        return;
    }
    if (kind == QStringLiteral("tag_group")) {
        if (m_collapsedTagGroups.contains(id)) m_collapsedTagGroups.remove(id);
        else m_collapsedTagGroups.insert(id);
        rebuildNavTree();
        return;
    }
    if (kind == QStringLiteral("saved_search")) {
        const QString query = item->data(0, RoleRawIcon).toString();
        if (!query.isEmpty()) emit savedSearchSelected(title, query);
        return;
    }
    if (kind == QStringLiteral("all")) {
        emit filterSelected({SidebarFilter::All, {}, title});
    } else if (kind == QStringLiteral("pinned")) {
        emit filterSelected({SidebarFilter::Pinned, {}, title});
    } else if (kind == QStringLiteral("todos")) {
        emit filterSelected({SidebarFilter::Todos, {}, title});
    } else if (kind == QStringLiteral("folder")) {
        emit filterSelected({SidebarFilter::Folder, id, title});
    } else if (kind == QStringLiteral("tag")) {
        const QString fullTag = item->data(0, RoleRawIcon).toString();
        const QString tagName = fullTag.isEmpty() ? title : fullTag;
        if (QApplication::keyboardModifiers() & Qt::ControlModifier) {
            emit tagCtrlClicked(tagName);
            return;
        }
        emit filterSelected({SidebarFilter::Tag, id, tagName});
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
        QAction *byCustom = menu.addAction(L("自定义顺序（可拖拽排序）", "Custom order (drag to reorder)"));
        byCustom->setCheckable(true);
        byCustom->setChecked(m_folderSortField == QStringLiteral("order"));
        connect(byCustom, &QAction::triggered, this, [this]() {
            setFolderSort(QStringLiteral("order"), m_folderSortReverse);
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
        const QString rawIcon = item->data(0, RoleRawIcon).toString();
        menu.addAction(L("设置图标…", "Edit icon…"), [this, id, rawIcon]() {
            emit editFolderIconRequested(id, rawIcon);
        });
        if (!item->data(0, RoleParentId).toString().isEmpty()) {
            menu.addAction(L("移至顶层", "Move to top level"), [this, id]() {
                emit moveFolderRequested(id, QString());
            });
        }
        QMenu *expMenu = menu.addMenu(L("导出笔记本", "Export notebook"));
        expMenu->addAction(L("JEX - Joplin 导出归档 (.jex)", "JEX - Joplin Export File"), [this, id, title]() {
            emit exportFolderRequested(id, title, QStringLiteral("jex"));
        });
        expMenu->addAction(L("MD - Markdown 目录", "MD - Markdown Directory"), [this, id, title]() {
            emit exportFolderRequested(id, title, QStringLiteral("md"));
        });
        expMenu->addAction(L("MD - Markdown + Front Matter", "MD - Markdown + Front Matter"), [this, id, title]() {
            emit exportFolderRequested(id, title, QStringLiteral("md_fm"));
        });
        expMenu->addAction(L("HTML - 网页目录", "HTML - HTML Directory"), [this, id, title]() {
            emit exportFolderRequested(id, title, QStringLiteral("html_dir"));
        });
        expMenu->addAction(L("RAW - Joplin 原始目录", "RAW - Joplin Export Directory"), [this, id, title]() {
            emit exportFolderRequested(id, title, QStringLiteral("raw"));
        });
        expMenu->addSeparator();
        expMenu->addAction(L("PDF - 合并导出为 PDF 文件…", "PDF - Export Notebook to PDF…"), [this, id, title]() {
            emit exportFolderRequested(id, title, QStringLiteral("pdf"));
        });
        menu.addSeparator();
        menu.addAction(L("删除笔记本", "Delete"), [this, id, title]() {
            emit deleteFolderRequested(id, title);
        });
        menu.exec(m_navTree->viewport()->mapToGlobal(pos));
    } else if (kind == QStringLiteral("tag")) {
        const QString fullTag = item->data(0, RoleRawIcon).toString();
        const QString tagName = fullTag.isEmpty() ? title : fullTag;
        menu.addAction(L("重命名标签", "Rename tag"), [this, id, tagName]() {
            emit renameTagRequested(id, tagName);
        });
        menu.addAction(L("删除标签", "Delete tag"), [this, id, tagName]() {
            emit deleteTagRequested(id, tagName);
        });
        menu.exec(m_navTree->viewport()->mapToGlobal(pos));
    } else if (kind == QStringLiteral("saved_search")) {
        const int idx = id.toInt();
        menu.addAction(L("删除此常用筛选", "Remove saved search"), [this, idx]() {
            emit deleteSavedSearchRequested(idx);
        });
        menu.exec(m_navTree->viewport()->mapToGlobal(pos));
    }
}
