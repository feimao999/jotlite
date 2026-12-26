#include "EditorToolbar.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QPainter>
#include <QPixmap>
#include <QResizeEvent>

#include "core/I18n.h"
#include "core/IconProvider.h"

namespace {
QIcon makeColorSwatchIcon(const QColor &color) {
    QPixmap pm(14, 14);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(0, 0, 0, 50), 1.0));
    p.setBrush(color);
    p.drawRoundedRect(QRectF(1.5, 1.5, 11.0, 11.0), 2.5, 2.5);
    return QIcon(pm);
}
} // namespace

EditorToolbar::EditorToolbar(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("EditorToolbar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(36);
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(8, 2, 10, 2);
    root->setSpacing(6);

    // Left pinned navigation group (shared by Markdown & WYSIWYG — matches Joplin)
    m_leftPinned = new QWidget(this);
    auto *leftLayout = new QHBoxLayout(m_leftPinned);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(2);

    auto makeNavBtn = [this](const QString &tip) {
        auto *b = new QToolButton(m_leftPinned);
        b->setToolTip(tip);
        b->setFixedSize(26, 24);
        b->setIconSize(QSize(14, 14));
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };

    m_backBtn = makeNavBtn(L("后退 (Alt+Left)", "Back (Alt+Left)"));
    connect(m_backBtn, &QToolButton::clicked, this, &EditorToolbar::backRequested);

    m_fwdBtn = makeNavBtn(L("前进 (Alt+Right)", "Forward (Alt+Right)"));
    connect(m_fwdBtn, &QToolButton::clicked, this, &EditorToolbar::forwardRequested);

    m_extEditBtn = makeNavBtn(L("在外部编辑器中打开 (Ctrl+E)", "Open in external editor (Ctrl+E)"));
    m_extEditBtn->setCheckable(true);
    connect(m_extEditBtn, &QToolButton::clicked, this, &EditorToolbar::externalEditorRequested);

    leftLayout->addWidget(m_backBtn);
    leftLayout->addWidget(m_fwdBtn);
    leftLayout->addWidget(m_extEditBtn);
    root->addWidget(m_leftPinned);

    auto makeSep = [](QWidget *p) {
        // Subtle Joplin group gap (no heavy dark vertical bars)
        auto *sep = new QWidget(p);
        sep->setFixedSize(10, 16);
        return sep;
    };

    root->addWidget(makeSep(this));

    // Middle dynamic formatting container holding both Markdown & WYSIWYG sets
    m_middleContainer = new QWidget(this);
    m_middleLayout = new QHBoxLayout(m_middleContainer);
    m_middleLayout->setContentsMargins(0, 0, 0, 0);
    m_middleLayout->setSpacing(2);
    root->addWidget(m_middleContainer, 1);

    auto addSimpleTo = [this, &makeSep](
        QList<ToolbarItem> &list,
        const QString &id,
        const QString &iconName,
        const QString &tip,
        bool sepBefore = false
    ) {
        QWidget *sep = nullptr;
        if (sepBefore) {
            sep = makeSep(m_middleContainer);
            m_middleLayout->addWidget(sep);
        }
        auto *btn = new QToolButton(m_middleContainer);
        btn->setToolTip(tip);
        btn->setFixedSize(26, 24);
        btn->setIconSize(QSize(14, 14));
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QToolButton::clicked, this, [this, id]() {
            if (id == QStringLiteral("attachFile")) {
                emit attachFileRequested();
            } else if (id == QStringLiteral("find")) {
                emit findRequested();
            } else {
                emit formatAction(id);
            }
        });
        m_middleLayout->addWidget(btn);
        list.append({id, iconName, tip, btn, nullptr, sepBefore, sep});
    };

    auto addMenuTo = [this, &makeSep](
        QList<ToolbarItem> &list,
        const QString &id,
        const QString &iconName,
        const QString &tip,
        QMenu *menu,
        bool sepBefore = false
    ) {
        QWidget *sep = nullptr;
        if (sepBefore) {
            sep = makeSep(m_middleContainer);
            m_middleLayout->addWidget(sep);
        }
        auto *btn = new QToolButton(m_middleContainer);
        btn->setToolTip(tip);
        btn->setFixedSize(32, 24);
        btn->setIconSize(QSize(14, 14));
        btn->setPopupMode(QToolButton::InstantPopup);
        btn->setMenu(menu);
        btn->setCursor(Qt::PointingHandCursor);
        m_middleLayout->addWidget(btn);
        list.append({id, iconName, tip, btn, menu, sepBefore, sep});
    };

    // =========================================================================
    // Mode 1: Authentic Joplin Markdown Toolbar (CodeMirror/Toolbar.tsx)
    // B I | Link InlineCode CodeBlock Attach | UL OL Checklist H HR Quote Table DateTime
    // =========================================================================
    addSimpleTo(m_mdItems, "bold", "bold", L("粗体 (Ctrl+B)", "Bold (Ctrl+B)"));
    addSimpleTo(m_mdItems, "italic", "italic", L("斜体 (Ctrl+I)", "Italic (Ctrl+I)"));

    addSimpleTo(m_mdItems, "link", "link", L("超链接 (Ctrl+K)", "Hyperlink (Ctrl+K)"), true);
    addSimpleTo(m_mdItems, "inlineCode", "code", L("行内代码", "Code"));
    addSimpleTo(m_mdItems, "codeBlock", "code-braces", L("代码块", "Code block"));
    addSimpleTo(m_mdItems, "attachFile", "attach", L("附加文件", "Attach file"));

    addSimpleTo(m_mdItems, "bulletList", "list-ul", L("无序列表", "Bulleted list"), true);
    addSimpleTo(m_mdItems, "orderedList", "list-ol", L("有序列表", "Numbered list"));
    addSimpleTo(m_mdItems, "taskList", "checkbox", L("复选框列表", "Checkbox list"));

    auto *mdHeadingMenu = new QMenu(this);
    mdHeadingMenu->addAction(L("正文", "Paragraph"), [this]() { emit formatAction(QStringLiteral("heading0")); });
    for (int i = 1; i <= 6; ++i) {
        mdHeadingMenu->addAction(QStringLiteral("H%1").arg(i), [this, i]() {
            emit formatAction(QStringLiteral("heading%1").arg(i));
        });
    }
    addMenuTo(m_mdItems, "heading", "heading", L("标题", "Heading"), mdHeadingMenu);
    addSimpleTo(m_mdItems, "hr", "hr", L("水平分隔线", "Horizontal line"));
    addSimpleTo(m_mdItems, "quote", "quote", L("引用", "Blockquote"));
    addSimpleTo(m_mdItems, "table", "table", L("表格", "Table"));
    addSimpleTo(m_mdItems, "dateTime", "calendar", L("插入日期时间", "Insert date & time"));
    addSimpleTo(m_mdItems, "highlight", "highlight", L("高亮 (==文本==)", "Highlight"));

    // =========================================================================
    // Mode 2: Authentic Joplin WYSIWYG Rich Text Toolbar (TinyMCE.tsx)
    // B I Highlight Strike | U Sup Sub ForeColor | Link Code CodeBlock Attach |
    // UL OL Checklist | H1 H2 H3 | HR Quote TableMenu DateTime ClearFormat
    // =========================================================================
    addSimpleTo(m_rtItems, "bold", "bold", L("粗体 (Ctrl+B)", "Bold (Ctrl+B)"));
    addSimpleTo(m_rtItems, "italic", "italic", L("斜体 (Ctrl+I)", "Italic (Ctrl+I)"));
    addSimpleTo(m_rtItems, "highlight", "highlight", L("高亮", "Highlight"));
    addSimpleTo(m_rtItems, "strike", "strike", L("删除线", "Strikethrough"));

    addSimpleTo(m_rtItems, "underline", "underline", L("下划线 (Ctrl+U)", "Underline (Ctrl+U)"), true);
    addSimpleTo(m_rtItems, "superscript", "superscript", L("上标", "Superscript"));
    addSimpleTo(m_rtItems, "subscript", "subscript", L("下标", "Subscript"));

    auto *colorMenu = new QMenu(this);
    colorMenu->addAction(L("默认文字颜色", "Default color"), [this]() {
        emit formatAction(QStringLiteral("foreColor:clear"));
    });
    colorMenu->addSeparator();
    const QList<QPair<QString, QString>> swatches = {
        {L("红色", "Red"), QStringLiteral("#dc2626")},
        {L("橙色", "Orange"), QStringLiteral("#ea580c")},
        {L("琥珀黄", "Amber"), QStringLiteral("#ca8a04")},
        {L("绿色", "Green"), QStringLiteral("#16a34a")},
        {L("蓝色", "Blue"), QStringLiteral("#2563eb")},
        {L("紫色", "Purple"), QStringLiteral("#7c3aed")},
        {L("灰色", "Gray"), QStringLiteral("#64748b")},
    };
    for (const auto &sw : swatches) {
        colorMenu->addAction(makeColorSwatchIcon(QColor(sw.second)), sw.first, [this, hex = sw.second]() {
            emit formatAction(QStringLiteral("foreColor:") + hex);
        });
    }
    addMenuTo(m_rtItems, "foreColor", "forecolor", L("文字颜色", "Text color"), colorMenu);

    addSimpleTo(m_rtItems, "link", "link", L("超链接 (Ctrl+K)", "Insert/edit link (Ctrl+K)"), true);
    addSimpleTo(m_rtItems, "inlineCode", "code", L("行内代码", "Inline code"));
    addSimpleTo(m_rtItems, "codeBlock", "code-braces", L("代码块", "Code block"));
    addSimpleTo(m_rtItems, "attachFile", "attach", L("附加文件", "Attach file"));

    addSimpleTo(m_rtItems, "bulletList", "list-ul", L("无序列表", "Bulleted list"), true);
    addSimpleTo(m_rtItems, "orderedList", "list-ol", L("有序列表", "Numbered list"));
    addSimpleTo(m_rtItems, "taskList", "checkbox", L("复选框列表", "Checklist"));

    addSimpleTo(m_rtItems, "heading1", "h1", L("一级标题 (H1)", "Heading 1"), true);
    addSimpleTo(m_rtItems, "heading2", "h2", L("二级标题 (H2)", "Heading 2"));
    addSimpleTo(m_rtItems, "heading3", "h3", L("三级标题 (H3)", "Heading 3"));

    addSimpleTo(m_rtItems, "hr", "hr", L("水平分隔线", "Horizontal line"), true);
    addSimpleTo(m_rtItems, "quote", "quote", L("引用块", "Blockquote"));

    auto *tableMenu = new QMenu(this);
    tableMenu->addAction(L("插入表格 (3×2)", "Insert table (3×2)"), [this]() { emit formatAction(QStringLiteral("table")); });
    tableMenu->addSeparator();
    tableMenu->addAction(L("在上方插入行", "Insert row above"), [this]() { emit formatAction(QStringLiteral("tableAddRowAbove")); });
    tableMenu->addAction(L("在下方插入行", "Insert row below"), [this]() { emit formatAction(QStringLiteral("tableAddRowBelow")); });
    tableMenu->addAction(L("在左侧插入列", "Insert column left"), [this]() { emit formatAction(QStringLiteral("tableAddColLeft")); });
    tableMenu->addAction(L("在右侧插入列", "Insert column right"), [this]() { emit formatAction(QStringLiteral("tableAddColRight")); });
    tableMenu->addSeparator();
    tableMenu->addAction(L("删除当前行", "Delete row"), [this]() { emit formatAction(QStringLiteral("tableDelRow")); });
    tableMenu->addAction(L("删除当前列", "Delete column"), [this]() { emit formatAction(QStringLiteral("tableDelCol")); });
    addMenuTo(m_rtItems, "tableMenu", "table", L("表格", "Table"), tableMenu);

    addSimpleTo(m_rtItems, "dateTime", "history", L("插入日期时间", "Insert date & time"));
    addSimpleTo(m_rtItems, "clearFormat", "clear-format", L("清除格式", "Clear formatting"));

    m_overflowBtn = new QToolButton(m_middleContainer);
    m_overflowBtn->setToolTip(L("更多工具", "More…"));
    m_overflowBtn->setFixedSize(26, 24);
    m_overflowBtn->setIconSize(QSize(14, 14));
    m_overflowBtn->setVisible(false);
    m_overflowBtn->setCursor(Qt::PointingHandCursor);
    connect(m_overflowBtn, &QToolButton::clicked, this, &EditorToolbar::showOverflowMenu);
    m_middleLayout->addWidget(m_overflowBtn);
    m_middleLayout->addStretch(1);

    // Right pinned controls: Authentic Joplin MD / Rich Text toggle pill ONLY
    m_rightPinned = new QWidget(this);
    auto *rightLayout = new QHBoxLayout(m_rightPinned);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(4);

    auto *pill = new QWidget(m_rightPinned);
    pill->setObjectName(QStringLiteral("ModeSwitchPill"));
    pill->setAttribute(Qt::WA_StyledBackground, true);
    pill->setFixedHeight(26);
    auto *pillLayout = new QHBoxLayout(pill);
    pillLayout->setContentsMargins(2, 2, 2, 2);
    pillLayout->setSpacing(2);

    m_mdModeBtn = new QToolButton(pill);
    m_mdModeBtn->setToolTip(L("Markdown 编辑器", "Markdown editor"));
    m_mdModeBtn->setCheckable(true);
    m_mdModeBtn->setChecked(true);
    m_mdModeBtn->setFixedSize(28, 22);
    m_mdModeBtn->setIconSize(QSize(15, 15));
    m_mdModeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_mdModeBtn, &QToolButton::clicked, this, [this]() {
        setWysiwygMode(false);
        emit editorModeToggled(false);
    });

    m_rtModeBtn = new QToolButton(pill);
    m_rtModeBtn->setToolTip(L("所见即所得富文本编辑器 (WYSIWYG)", "WYSIWYG Rich Text editor"));
    m_rtModeBtn->setCheckable(true);
    m_rtModeBtn->setFixedSize(28, 22);
    m_rtModeBtn->setIconSize(QSize(14, 14));
    m_rtModeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_rtModeBtn, &QToolButton::clicked, this, [this]() {
        setWysiwygMode(true);
        emit editorModeToggled(true);
    });

    pillLayout->addWidget(m_mdModeBtn);
    pillLayout->addWidget(m_rtModeBtn);

    rightLayout->addWidget(pill);
    root->addWidget(m_rightPinned);

    refreshIcons();
    updateOverflow();
}

QList<EditorToolbar::ToolbarItem> &EditorToolbar::activeItems() {
    return m_isWysiwyg ? m_rtItems : m_mdItems;
}

const QList<EditorToolbar::ToolbarItem> &EditorToolbar::activeItems() const {
    return m_isWysiwyg ? m_rtItems : m_mdItems;
}

void EditorToolbar::setTheme(const ThemePalette &palette) {
    m_palette = palette;
    refreshIcons();
}

void EditorToolbar::refreshIcons() {
    const QColor ic(m_palette.fgIcon);
    const QColor activePillFg(QStringLiteral("#ffffff"));

    m_backBtn->setIcon(IconProvider::icon(QStringLiteral("back"), ic, 14));
    m_fwdBtn->setIcon(IconProvider::icon(QStringLiteral("forward"), ic, 14));
    m_extEditBtn->setIcon(IconProvider::icon(QStringLiteral("external"), ic, 14));
    m_overflowBtn->setIcon(IconProvider::icon(QStringLiteral("more-h"), ic, 14));

    m_mdModeBtn->setIcon(IconProvider::icon(QStringLiteral("markdown"), m_isWysiwyg ? ic : activePillFg, 15));
    m_rtModeBtn->setIcon(IconProvider::icon(QStringLiteral("wysiwyg"), m_isWysiwyg ? activePillFg : ic, 14));

    for (const auto &item : m_mdItems) {
        item.button->setIcon(IconProvider::icon(item.iconName, ic, 14));
    }
    for (const auto &item : m_rtItems) {
        item.button->setIcon(IconProvider::icon(item.iconName, ic, 14));
    }
}

void EditorToolbar::setHistoryEnabled(bool canBack, bool canForward) {
    m_backBtn->setEnabled(canBack);
    m_fwdBtn->setEnabled(canForward);
}

void EditorToolbar::setExternalEditingActive(bool active) {
    m_extEditBtn->setChecked(active);
}

void EditorToolbar::setWysiwygMode(bool wysiwyg) {
    m_isWysiwyg = wysiwyg;
    m_mdModeBtn->setChecked(!wysiwyg);
    m_rtModeBtn->setChecked(wysiwyg);
    refreshIcons();
    updateOverflow();
}

void EditorToolbar::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    updateOverflow();
}

void EditorToolbar::updateOverflow() {
    // Hide the inactive mode's buttons & separators completely
    auto &inactive = m_isWysiwyg ? m_mdItems : m_rtItems;
    for (const auto &it : inactive) {
        it.button->setVisible(false);
        if (it.sepWidget) it.sepWidget->setVisible(false);
    }

    auto &items = activeItems();
    const int avail = width() - m_leftPinned->sizeHint().width() - m_rightPinned->sizeHint().width() - 36;
    int totalWidth = 0;
    for (const auto &it : items) {
        totalWidth += it.button->width() + 2 + (it.hasLeadingSep ? 6 : 0);
    }

    const bool needOverflow = (totalWidth > avail);
    const int limit = needOverflow ? qMax(0, avail - 30) : avail;

    int used = 0;
    int fitCount = 0;
    for (int i = 0; i < items.size(); ++i) {
        const auto &it = items[i];
        const int w = it.button->width() + 2 + (it.hasLeadingSep ? 6 : 0);
        if (used + w <= limit) {
            used += w;
            fitCount = i + 1;
        } else {
            break;
        }
    }

    m_visibleCount = fitCount;
    for (int i = 0; i < items.size(); ++i) {
        const bool vis = (i < fitCount);
        items[i].button->setVisible(vis);
        if (items[i].sepWidget) {
            items[i].sepWidget->setVisible(vis && i > 0);
        }
    }
    m_overflowBtn->setVisible(fitCount < items.size());
}

void EditorToolbar::showOverflowMenu() {
    QMenu menu(this);
    const auto &items = activeItems();
    for (int i = m_visibleCount; i < items.size(); ++i) {
        const auto &it = items[i];
        if (it.hasLeadingSep && i > m_visibleCount) {
            menu.addSeparator();
        }
        const QIcon ic = IconProvider::icon(it.iconName, m_palette.fgIcon, 14);
        if (it.submenu) {
            QMenu *sub = menu.addMenu(ic, it.tooltip);
            for (QAction *a : it.submenu->actions()) {
                sub->addAction(a);
            }
        } else {
            menu.addAction(ic, it.tooltip, [this, id = it.id]() {
                if (id == QStringLiteral("attachFile")) emit attachFileRequested();
                else if (id == QStringLiteral("find")) emit findRequested();
                else emit formatAction(id);
            });
        }
    }
    menu.exec(m_overflowBtn->mapToGlobal(QPoint(0, m_overflowBtn->height())));
}
