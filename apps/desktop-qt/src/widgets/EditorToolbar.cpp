#include "EditorToolbar.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QResizeEvent>

#include "core/I18n.h"
#include "core/IconProvider.h"

EditorToolbar::EditorToolbar(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("EditorToolbar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(32);
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(8, 2, 8, 2);
    root->setSpacing(4);

    // Left pinned navigation group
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

    auto makeSep = [](QWidget *parent) {
        auto *sep = new QFrame(parent);
        sep->setFrameShape(QFrame::VLine);
        sep->setFixedSize(1, 15);
        sep->setStyleSheet(QStringLiteral("background: rgba(128,136,148,0.28); border: none; margin: 0px 2px;"));
        return sep;
    };

    root->addWidget(makeSep(this));

    // Middle dynamic formatting container
    m_middleContainer = new QWidget(this);
    m_middleLayout = new QHBoxLayout(m_middleContainer);
    m_middleLayout->setContentsMargins(0, 0, 0, 0);
    m_middleLayout->setSpacing(2);
    root->addWidget(m_middleContainer, 1);

    auto addSimple = [this, &makeSep](const QString &id, const QString &iconName, const QString &tip, bool sepBefore = false) {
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
        m_middleItems.append({id, iconName, tip, btn, nullptr, sepBefore, sep});
    };

    auto addMenuBtn = [this, &makeSep](const QString &id, const QString &iconName, const QString &tip, QMenu *menu, bool sepBefore = false) {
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
        m_middleItems.append({id, iconName, tip, btn, menu, sepBefore, sep});
    };

    // Text formatting group
    auto *headingMenu = new QMenu(this);
    headingMenu->addAction(L("正文 (P)", "Paragraph"), [this]() { emit formatAction(QStringLiteral("heading0")); });
    for (int i = 1; i <= 6; ++i) {
        headingMenu->addAction(QStringLiteral("H%1").arg(i), [this, i]() {
            emit formatAction(QStringLiteral("heading%1").arg(i));
        });
    }
    addMenuBtn("heading", "heading", L("标题级别", "Heading"), headingMenu);
    addSimple("bold", "bold", L("粗体 (Ctrl+B)", "Bold (Ctrl+B)"));
    addSimple("italic", "italic", L("斜体 (Ctrl+I)", "Italic (Ctrl+I)"));
    addSimple("underline", "underline", L("下划线 (Ctrl+U)", "Underline (Ctrl+U)"));
    addSimple("strike", "strike", L("删除线", "Strikethrough"));
    addSimple("highlight", "highlight", L("高亮", "Highlight"));

    auto *moreMenu = new QMenu(this);
    moreMenu->addAction(L("上标 (x²)", "Superscript"), [this]() { emit formatAction(QStringLiteral("superscript")); });
    moreMenu->addAction(L("下标 (x₂)", "Subscript"), [this]() { emit formatAction(QStringLiteral("subscript")); });
    moreMenu->addSeparator();
    moreMenu->addAction(L("清除格式", "Clear formatting"), [this]() { emit formatAction(QStringLiteral("clearFormat")); });
    addMenuBtn("moreFormat", "superscript", L("上标 / 下标 / 清除格式", "More formatting"), moreMenu);

    // Link / code / attachment group
    addSimple("link", "link", L("插入链接 (Ctrl+K)", "Insert link (Ctrl+K)"), true);
    addSimple("inlineCode", "code", L("行内代码", "Inline code"));
    addSimple("codeBlock", "code-block", L("代码块", "Code block"));
    addSimple("attachFile", "attach", L("插入附件", "Attach file"));

    // Lists / block group
    addSimple("bulletList", "list-ul", L("无序列表", "Bulleted list"), true);
    addSimple("orderedList", "list-ol", L("有序列表", "Numbered list"));
    addSimple("taskList", "checkbox", L("任务列表", "Checklist"));
    addSimple("quote", "quote", L("引用", "Blockquote"));
    addSimple("table", "table", L("插入表格", "Insert table"));
    addSimple("hr", "hr", L("分隔线", "Horizontal rule"));

    // Math / TOC / DateTime group
    auto *mathMenu = new QMenu(this);
    mathMenu->addAction(L("行内公式 ($x$)", "Inline math"), [this]() { emit formatAction(QStringLiteral("mathInline")); });
    mathMenu->addAction(L("块级公式 ($$)", "Block math"), [this]() { emit formatAction(QStringLiteral("mathBlock")); });
    mathMenu->addAction(L("Mermaid 代码块", "Mermaid block"), [this]() { emit formatAction(QStringLiteral("mermaid")); });
    addMenuBtn("math", "math", L("公式 / 图表", "Math / Diagram"), mathMenu, true);

    addSimple("toc", "toc", L("插入目录 [toc]", "Insert TOC"));
    addSimple("dateTime", "calendar", L("插入日期时间", "Insert date & time"));

    // Undo / Redo / Find group
    addSimple("undo", "undo", L("撤销 (Ctrl+Z)", "Undo (Ctrl+Z)"), true);
    addSimple("redo", "redo", L("重做 (Ctrl+Y)", "Redo (Ctrl+Y)"));
    addSimple("find", "search", L("笔记内查找 (Ctrl+F)", "Find in note (Ctrl+F)"));

    m_overflowBtn = new QToolButton(m_middleContainer);
    m_overflowBtn->setToolTip(L("更多工具", "More tools"));
    m_overflowBtn->setFixedSize(26, 24);
    m_overflowBtn->setIconSize(QSize(14, 14));
    m_overflowBtn->setVisible(false);
    m_overflowBtn->setCursor(Qt::PointingHandCursor);
    connect(m_overflowBtn, &QToolButton::clicked, this, &EditorToolbar::showOverflowMenu);
    m_middleLayout->addWidget(m_overflowBtn);
    m_middleLayout->addStretch(1);

    // Right pinned controls: Browser preview icon + authentic Joplin MD/Rich segmented icon pill
    m_rightPinned = new QWidget(this);
    auto *rightLayout = new QHBoxLayout(m_rightPinned);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(6);

    m_browserPreviewBtn = new QToolButton(m_rightPinned);
    m_browserPreviewBtn->setToolTip(L("在系统浏览器中预览（复杂 HTML 笔记兜底）", "Open preview in system browser"));
    m_browserPreviewBtn->setFixedSize(26, 24);
    m_browserPreviewBtn->setIconSize(QSize(14, 14));
    m_browserPreviewBtn->setCursor(Qt::PointingHandCursor);
    connect(m_browserPreviewBtn, &QToolButton::clicked, this, &EditorToolbar::browserPreviewRequested);

    auto *pill = new QWidget(m_rightPinned);
    pill->setObjectName(QStringLiteral("ModeSwitchPill"));
    pill->setAttribute(Qt::WA_StyledBackground, true);
    pill->setFixedHeight(24);
    auto *pillLayout = new QHBoxLayout(pill);
    pillLayout->setContentsMargins(2, 2, 2, 2);
    pillLayout->setSpacing(2);

    m_mdModeBtn = new QToolButton(pill);
    m_mdModeBtn->setToolTip(L("Markdown 编辑器", "Markdown editor"));
    m_mdModeBtn->setCheckable(true);
    m_mdModeBtn->setChecked(true);
    m_mdModeBtn->setFixedSize(28, 20);
    m_mdModeBtn->setIconSize(QSize(15, 15));
    m_mdModeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_mdModeBtn, &QToolButton::clicked, this, [this]() {
        setWysiwygMode(false);
        emit editorModeToggled(false);
    });

    m_rtModeBtn = new QToolButton(pill);
    m_rtModeBtn->setToolTip(L("所见即所得富文本编辑器 (WYSIWYG)", "WYSIWYG Rich Text editor"));
    m_rtModeBtn->setCheckable(true);
    m_rtModeBtn->setFixedSize(28, 20);
    m_rtModeBtn->setIconSize(QSize(14, 14));
    m_rtModeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_rtModeBtn, &QToolButton::clicked, this, [this]() {
        setWysiwygMode(true);
        emit editorModeToggled(true);
    });

    pillLayout->addWidget(m_mdModeBtn);
    pillLayout->addWidget(m_rtModeBtn);

    rightLayout->addWidget(m_browserPreviewBtn);
    rightLayout->addWidget(pill);
    root->addWidget(m_rightPinned);

    m_visibleCount = m_middleItems.size();
    refreshIcons();
}

void EditorToolbar::setTheme(const ThemePalette &palette) {
    m_palette = palette;
    refreshIcons();
}

void EditorToolbar::refreshIcons() {
    const QColor ic(m_palette.fgIcon);
    const QColor accent(m_palette.accent);

    m_backBtn->setIcon(IconProvider::icon(QStringLiteral("back"), ic, 14));
    m_fwdBtn->setIcon(IconProvider::icon(QStringLiteral("forward"), ic, 14));
    m_extEditBtn->setIcon(IconProvider::icon(QStringLiteral("external"), ic, 14));
    m_overflowBtn->setIcon(IconProvider::icon(QStringLiteral("more-h"), ic, 14));
    m_browserPreviewBtn->setIcon(IconProvider::icon(QStringLiteral("globe"), ic, 14));

    m_mdModeBtn->setIcon(IconProvider::icon(QStringLiteral("markdown"), m_isWysiwyg ? ic : accent, 15));
    m_rtModeBtn->setIcon(IconProvider::icon(QStringLiteral("wysiwyg"), m_isWysiwyg ? accent : ic, 14));

    for (const auto &item : m_middleItems) {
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
}

void EditorToolbar::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    updateOverflow();
}

void EditorToolbar::updateOverflow() {
    const int avail = width() - m_leftPinned->sizeHint().width() - m_rightPinned->sizeHint().width() - 36;
    int used = 0;
    int fitCount = 0;

    // First check if all items fit without overflow button
    int totalWidth = 0;
    for (const auto &it : m_middleItems) {
        totalWidth += it.button->width() + 2 + (it.hasLeadingSep ? 6 : 0);
    }

    const bool needOverflow = (totalWidth > avail);
    const int limit = needOverflow ? qMax(0, avail - 30) : avail;

    for (int i = 0; i < m_middleItems.size(); ++i) {
        const auto &it = m_middleItems[i];
        const int w = it.button->width() + 2 + (it.hasLeadingSep ? 6 : 0);
        if (used + w <= limit) {
            used += w;
            fitCount = i + 1;
        } else {
            break;
        }
    }

    m_visibleCount = fitCount;
    for (int i = 0; i < m_middleItems.size(); ++i) {
        const bool vis = (i < fitCount);
        m_middleItems[i].button->setVisible(vis);
        if (m_middleItems[i].sepWidget) {
            m_middleItems[i].sepWidget->setVisible(vis && i > 0);
        }
    }
    m_overflowBtn->setVisible(needOverflow);
}

void EditorToolbar::showOverflowMenu() {
    QMenu menu(this);
    const QColor ic(m_palette.fgIcon);
    for (int i = m_visibleCount; i < m_middleItems.size(); ++i) {
        const auto &item = m_middleItems[i];
        if (item.submenu) {
            QMenu *sub = menu.addMenu(IconProvider::icon(item.iconName, ic, 14), item.tooltip);
            for (QAction *a : item.submenu->actions()) {
                sub->addAction(a);
            }
        } else {
            menu.addAction(IconProvider::icon(item.iconName, ic, 14), item.tooltip, [this, id = item.id]() {
                if (id == QStringLiteral("attachFile")) {
                    emit attachFileRequested();
                } else if (id == QStringLiteral("find")) {
                    emit findRequested();
                } else {
                    emit formatAction(id);
                }
            });
        }
    }
    menu.exec(m_overflowBtn->mapToGlobal(QPoint(0, m_overflowBtn->height())));
}
