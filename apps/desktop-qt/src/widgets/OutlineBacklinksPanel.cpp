#include "OutlineBacklinksPanel.h"

#include <QHBoxLayout>
#include <QJsonObject>
#include <QSplitter>
#include <QVBoxLayout>

#include "core/I18n.h"
#include "core/IconProvider.h"

OutlineBacklinksPanel::OutlineBacklinksPanel(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("OutlineBacklinksPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumWidth(180);
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Header
    auto *hdr = new QWidget(this);
    hdr->setFixedHeight(34);
    auto *hl = new QHBoxLayout(hdr);
    hl->setContentsMargins(10, 4, 6, 4);
    m_outlineTitle = new QLabel(L("文档大纲", "Outline"), hdr);
    m_outlineTitle->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 600;"));
    m_closeBtn = new QToolButton(hdr);
    m_closeBtn->setAutoRaise(true);
    m_closeBtn->setFixedSize(22, 22);
    m_closeBtn->setCursor(Qt::PointingHandCursor);
    m_closeBtn->setToolTip(L("关闭大纲与反向链接面板", "Close Outline & Backlinks"));
    connect(m_closeBtn, &QToolButton::clicked, this, &OutlineBacklinksPanel::closeRequested);
    hl->addWidget(m_outlineTitle, 1);
    hl->addWidget(m_closeBtn);
    root->addWidget(hdr);

    auto *split = new QSplitter(Qt::Vertical, this);
    split->setHandleWidth(1);

    // Outline list
    m_outlineList = new QListWidget(split);
    m_outlineList->setFrameShape(QFrame::NoFrame);
    m_outlineList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_outlineList->setTextElideMode(Qt::ElideRight);
    m_outlineList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    connect(m_outlineList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!item) return;
        const int hIdx = item->data(Qt::UserRole).toInt();
        const int blk = item->data(Qt::UserRole + 1).toInt();
        if (hIdx >= 0) {
            emit headingClicked(hIdx, blk);
        }
    });

    // Backlinks container
    auto *blBox = new QWidget(split);
    auto *blLay = new QVBoxLayout(blBox);
    blLay->setContentsMargins(0, 0, 0, 0);
    blLay->setSpacing(0);

    m_backlinksTitle = new QLabel(L("反向链接 (0)", "Backlinks (0)"), blBox);
    m_backlinksTitle->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 600; padding: 6px 10px;"));
    blLay->addWidget(m_backlinksTitle);

    m_backlinksList = new QListWidget(blBox);
    m_backlinksList->setFrameShape(QFrame::NoFrame);
    m_backlinksList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_backlinksList->setTextElideMode(Qt::ElideRight);
    m_backlinksList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    connect(m_backlinksList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!item) return;
        const QString nid = item->data(Qt::UserRole).toString();
        if (!nid.isEmpty()) {
            emit backlinkClicked(nid);
        }
    });
    blLay->addWidget(m_backlinksList, 1);

    // Outgoing links container (notes, attachments, and broken link warnings)
    auto *outBox = new QWidget(split);
    auto *outLay = new QVBoxLayout(outBox);
    outLay->setContentsMargins(0, 0, 0, 0);
    outLay->setSpacing(0);

    m_outgoingTitle = new QLabel(L("出链 (0)", "Outgoing Links (0)"), outBox);
    m_outgoingTitle->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 600; padding: 6px 10px;"));
    outLay->addWidget(m_outgoingTitle);

    m_outgoingList = new QListWidget(outBox);
    m_outgoingList->setFrameShape(QFrame::NoFrame);
    m_outgoingList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_outgoingList->setTextElideMode(Qt::ElideRight);
    m_outgoingList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    connect(m_outgoingList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!item) return;
        const QString tid = item->data(Qt::UserRole).toString();
        const QString kind = item->data(Qt::UserRole + 1).toString();
        if (!tid.isEmpty() && kind != QStringLiteral("broken")) {
            emit outgoingLinkClicked(tid, kind);
        }
    });
    outLay->addWidget(m_outgoingList, 1);

    split->addWidget(m_outlineList);
    split->addWidget(blBox);
    split->addWidget(outBox);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    split->setStretchFactor(2, 2);
    root->addWidget(split, 1);

    setTheme(m_palette);
}

void OutlineBacklinksPanel::setTheme(const ThemePalette &palette) {
    m_palette = palette;
    setStyleSheet(QStringLiteral(
        "#OutlineBacklinksPanel { background-color: %1; border-left: 1px solid %2; }"
        "QListWidget { background: transparent; color: %3; font-size: 12px; padding: 2px 4px; outline: none; }"
        "QListWidget::item { padding: 4px 6px; border-radius: 4px; }"
        "QListWidget::item:hover { background-color: %4; }"
        "QListWidget::item:selected { background-color: %5; color: %3; }"
    ).arg(palette.bgPanel, palette.border, palette.fg, palette.bgHover, palette.bgSelected));

    m_outlineTitle->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 600; color: %1;").arg(palette.fg));
    m_backlinksTitle->setStyleSheet(QStringLiteral(
        "font-size: 12px; font-weight: 600; color: %1; padding: 6px 10px; border-top: 1px solid %2;"
    ).arg(palette.fg, palette.borderSubtle));
    if (m_outgoingTitle) {
        m_outgoingTitle->setStyleSheet(QStringLiteral(
            "font-size: 12px; font-weight: 600; color: %1; padding: 6px 10px; border-top: 1px solid %2;"
        ).arg(palette.fg, palette.borderSubtle));
    }
    m_closeBtn->setIcon(IconProvider::icon(QStringLiteral("close"), palette.fgMuted, 13));
}

void OutlineBacklinksPanel::setHeadings(const QList<MarkdownHeadingAnchor> &headings) {
    m_outlineList->clear();
    if (headings.isEmpty()) {
        auto *empty = new QListWidgetItem(L("（暂无标题）", "(No headings)"), m_outlineList);
        empty->setData(Qt::UserRole, -1);
        empty->setForeground(QColor(m_palette.fgMuted));
        empty->setFlags(Qt::NoItemFlags);
        return;
    }
    int minLvl = 6;
    for (const auto &h : headings) {
        minLvl = qMin(minLvl, h.level);
    }
    for (int i = 0; i < headings.size(); ++i) {
        const auto &h = headings.at(i);
        const int indent = qMax(0, h.level - minLvl);
        const QString prefix(indent * 2, QLatin1Char(' '));
        auto *item = new QListWidgetItem(prefix + h.title, m_outlineList);
        item->setData(Qt::UserRole, i);
        item->setData(Qt::UserRole + 1, h.blockNumber);
        item->setToolTip(QStringLiteral("H%1 · %2").arg(h.level).arg(h.title));
        if (h.level == minLvl) {
            QFont f = item->font();
            f.setWeight(QFont::DemiBold);
            item->setFont(f);
        }
    }
}

void OutlineBacklinksPanel::setBacklinks(const QJsonArray &backlinks) {
    m_backlinksList->clear();
    const int n = static_cast<int>(backlinks.size());
    m_backlinksTitle->setText(L("反向链接 (%1)", "Backlinks (%1)").arg(n));
    if (n == 0) {
        auto *empty = new QListWidgetItem(L("（暂无其他笔记引用此篇）", "(No incoming links)"), m_backlinksList);
        empty->setForeground(QColor(m_palette.fgMuted));
        empty->setFlags(Qt::NoItemFlags);
        return;
    }
    const QIcon ic = IconProvider::icon(QStringLiteral("link-note"), m_palette.accent, 13);
    for (const QJsonValue &v : backlinks) {
        const QJsonObject o = v.toObject();
        const QString id = o.value(QStringLiteral("id")).toString();
        QString title = o.value(QStringLiteral("title")).toString().trimmed();
        if (title.isEmpty()) title = L("无标题", "Untitled");
        const QString excerpt = o.value(QStringLiteral("excerpt")).toString().trimmed();
        const QString label = excerpt.isEmpty() ? title : QStringLiteral("%1\n  %2").arg(title, excerpt);
        auto *item = new QListWidgetItem(ic, label, m_backlinksList);
        item->setData(Qt::UserRole, id);
        item->setToolTip(excerpt.isEmpty() ? title : QStringLiteral("%1\n%2").arg(title, excerpt));
    }
}

void OutlineBacklinksPanel::setOutgoingLinks(const QJsonArray &outgoingLinks) {
    if (!m_outgoingList || !m_outgoingTitle) return;
    m_outgoingList->clear();
    const int n = static_cast<int>(outgoingLinks.size());
    m_outgoingTitle->setText(L("出链 (%1)", "Outgoing Links (%1)").arg(n));
    if (n == 0) {
        auto *empty = new QListWidgetItem(L("（当前笔记暂无内部引用）", "(No outgoing links)"), m_outgoingList);
        empty->setForeground(QColor(m_palette.fgMuted));
        empty->setFlags(Qt::NoItemFlags);
        return;
    }
    const QIcon noteIc = IconProvider::icon(QStringLiteral("all-notes"), m_palette.accent, 13);
    const QIcon resIc = IconProvider::icon(QStringLiteral("attach"), m_palette.fgMuted, 13);
    const QIcon brkIc = IconProvider::icon(QStringLiteral("conflict"), m_palette.danger, 13);
    for (const QJsonValue &v : outgoingLinks) {
        const QJsonObject o = v.toObject();
        const QString id = o.value(QStringLiteral("id")).toString();
        const QString kind = o.value(QStringLiteral("kind")).toString();
        const bool broken = o.value(QStringLiteral("broken")).toBool();
        QString title = o.value(QStringLiteral("title")).toString().trimmed();
        if (title.isEmpty()) title = L("无标题", "Untitled");
        const QIcon &ic = broken ? brkIc : (kind == QStringLiteral("resource") ? resIc : noteIc);
        auto *item = new QListWidgetItem(ic, title, m_outgoingList);
        item->setData(Qt::UserRole, id);
        item->setData(Qt::UserRole + 1, kind);
        if (broken) {
            item->setForeground(QColor(m_palette.danger));
            item->setToolTip(L("目标笔记或附件不存在（断链）", "Broken link: target not found"));
        } else {
            item->setToolTip(title);
        }
    }
}

void OutlineBacklinksPanel::clearContent() {
    m_outlineList->clear();
    m_backlinksList->clear();
    m_backlinksTitle->setText(L("反向链接 (0)", "Backlinks (0)"));
    if (m_outgoingList) m_outgoingList->clear();
    if (m_outgoingTitle) m_outgoingTitle->setText(L("出链 (0)", "Outgoing Links (0)"));
}
