#include "EditorToolbar.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QResizeEvent>

#include "core/I18n.h"

EditorToolbar::EditorToolbar(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("EditorToolbar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(34);

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(6, 2, 6, 2);
    root->setSpacing(4);

    // Left pinned navigation group
    m_leftPinned = new QWidget(this);
    auto *leftLayout = new QHBoxLayout(m_leftPinned);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(2);

    m_backBtn = new QToolButton(m_leftPinned);
    m_backBtn->setText(QStringLiteral("←"));
    m_backBtn->setToolTip(L("后退 (Alt+Left)", "Back (Alt+Left)"));
    m_backBtn->setFixedSize(26, 26);
    connect(m_backBtn, &QToolButton::clicked, this, &EditorToolbar::backRequested);

    m_fwdBtn = new QToolButton(m_leftPinned);
    m_fwdBtn->setText(QStringLiteral("→"));
    m_fwdBtn->setToolTip(L("前进 (Alt+Right)", "Forward (Alt+Right)"));
    m_fwdBtn->setFixedSize(26, 26);
    connect(m_fwdBtn, &QToolButton::clicked, this, &EditorToolbar::forwardRequested);

    m_extEditBtn = new QToolButton(m_leftPinned);
    m_extEditBtn->setText(QStringLiteral("↗"));
    m_extEditBtn->setCheckable(true);
    m_extEditBtn->setToolTip(L("在外部编辑器中打开 (Ctrl+E)", "Open in external editor (Ctrl+E)"));
    m_extEditBtn->setFixedSize(26, 26);
    connect(m_extEditBtn, &QToolButton::clicked, this, &EditorToolbar::externalEditorRequested);

    leftLayout->addWidget(m_backBtn);
    leftLayout->addWidget(m_fwdBtn);
    leftLayout->addWidget(m_extEditBtn);
    root->addWidget(m_leftPinned);

    auto *sep1 = new QFrame(this);
    sep1->setFrameShape(QFrame::VLine);
    sep1->setFixedHeight(16);
    root->addWidget(sep1);

    // Middle dynamic formatting container
    m_middleContainer = new QWidget(this);
    m_middleLayout = new QHBoxLayout(m_middleContainer);
    m_middleLayout->setContentsMargins(0, 0, 0, 0);
    m_middleLayout->setSpacing(2);
    root->addWidget(m_middleContainer, 1);

    auto addSimple = [this](const QString &id, const QString &text, const QString &tip, bool bold = false) {
        auto *btn = new QToolButton(m_middleContainer);
        btn->setText(text);
        btn->setToolTip(tip);
        btn->setFixedHeight(26);
        btn->setMinimumWidth(26);
        btn->setCursor(Qt::PointingHandCursor);
        if (bold) {
            QFont f = btn->font();
            f.setBold(true);
            btn->setFont(f);
        }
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
        m_middleItems.append({id, text, tip, btn, nullptr});
    };

    auto addMenuBtn = [this](const QString &id, const QString &text, const QString &tip, QMenu *menu) {
        auto *btn = new QToolButton(m_middleContainer);
        btn->setText(text);
        btn->setToolTip(tip);
        btn->setFixedHeight(26);
        btn->setMinimumWidth(30);
        btn->setPopupMode(QToolButton::InstantPopup);
        btn->setMenu(menu);
        btn->setCursor(Qt::PointingHandCursor);
        m_middleLayout->addWidget(btn);
        m_middleItems.append({id, text, tip, btn, menu});
    };

    // Heading dropdown
    auto *headingMenu = new QMenu(this);
    headingMenu->addAction(L("正文 (P)", "Paragraph"), [this]() { emit formatAction(QStringLiteral("heading0")); });
    for (int i = 1; i <= 6; ++i) {
        headingMenu->addAction(QStringLiteral("H%1").arg(i), [this, i]() {
            emit formatAction(QStringLiteral("heading%1").arg(i));
        });
    }
    addMenuBtn("heading", "H", L("标题级别", "Heading"), headingMenu);

    addSimple("bold", "B", L("粗体 (Ctrl+B)", "Bold (Ctrl+B)"), true);
    addSimple("italic", "I", L("斜体 (Ctrl+I)", "Italic (Ctrl+I)"));
    addSimple("underline", "U", L("下划线 (Ctrl+U)", "Underline (Ctrl+U)"));
    addSimple("strike", "S", L("删除线", "Strikethrough"));
    addSimple("highlight", "==", L("高亮", "Highlight"));

    auto *moreMenu = new QMenu(this);
    moreMenu->addAction(L("上标 (x²)", "Superscript"), [this]() { emit formatAction(QStringLiteral("superscript")); });
    moreMenu->addAction(L("下标 (x₂)", "Subscript"), [this]() { emit formatAction(QStringLiteral("subscript")); });
    moreMenu->addSeparator();
    moreMenu->addAction(L("清除格式", "Clear formatting"), [this]() { emit formatAction(QStringLiteral("clearFormat")); });
    addMenuBtn("moreFormat", "x²", L("更多格式", "More formatting"), moreMenu);

    addSimple("link", "🔗", L("插入链接 (Ctrl+K)", "Insert link (Ctrl+K)"));
    addSimple("inlineCode", "</>", L("行内代码", "Inline code"));
    addSimple("codeBlock", "{}", L("代码块", "Code block"));
    addSimple("attachFile", "📎", L("插入附件", "Attach file"));
    addSimple("bulletList", "•", L("无序列表", "Bulleted list"));
    addSimple("orderedList", "1.", L("有序列表", "Numbered list"));
    addSimple("taskList", "☑", L("任务列表", "Checklist"));
    addSimple("quote", "❝", L("引用", "Blockquote"));
    addSimple("table", "⊞", L("插入表格", "Insert table"));
    addSimple("hr", "―", L("分隔线", "Horizontal rule"));

    auto *mathMenu = new QMenu(this);
    mathMenu->addAction(L("行内公式 ($x$)", "Inline math"), [this]() { emit formatAction(QStringLiteral("mathInline")); });
    mathMenu->addAction(L("块级公式 ($$)", "Block math"), [this]() { emit formatAction(QStringLiteral("mathBlock")); });
    mathMenu->addAction(L("Mermaid 代码块", "Mermaid block"), [this]() { emit formatAction(QStringLiteral("mermaid")); });
    addMenuBtn("math", "Σ", L("公式 / 图表", "Math / Diagram"), mathMenu);

    addSimple("toc", "☰", L("插入目录 [toc]", "Insert TOC"));
    addSimple("dateTime", "📅", L("插入日期时间", "Insert date & time"));
    addSimple("undo", "↶", L("撤销 (Ctrl+Z)", "Undo (Ctrl+Z)"));
    addSimple("redo", "↷", L("重做 (Ctrl+Y)", "Redo (Ctrl+Y)"));
    addSimple("find", "🔍", L("笔记内查找 (Ctrl+F)", "Find in note (Ctrl+F)"));

    m_overflowBtn = new QToolButton(m_middleContainer);
    m_overflowBtn->setText(QStringLiteral("⋯"));
    m_overflowBtn->setToolTip(L("更多工具", "More tools"));
    m_overflowBtn->setFixedSize(26, 26);
    m_overflowBtn->setVisible(false);
    m_overflowBtn->setCursor(Qt::PointingHandCursor);
    connect(m_overflowBtn, &QToolButton::clicked, this, &EditorToolbar::showOverflowMenu);
    m_middleLayout->addWidget(m_overflowBtn);
    m_middleLayout->addStretch(1);

    // Right pinned controls (Browser Preview + Markdown / Rich Text switch)
    m_rightPinned = new QWidget(this);
    auto *rightLayout = new QHBoxLayout(m_rightPinned);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(3);

    m_browserPreviewBtn = new QToolButton(m_rightPinned);
    m_browserPreviewBtn->setText(L("网页", "Web"));
    m_browserPreviewBtn->setToolTip(L("在系统浏览器中预览（复杂 HTML 笔记兜底）", "Open preview in system browser"));
    m_browserPreviewBtn->setFixedHeight(24);
    m_browserPreviewBtn->setCursor(Qt::PointingHandCursor);
    connect(m_browserPreviewBtn, &QToolButton::clicked, this, &EditorToolbar::browserPreviewRequested);

    m_mdModeBtn = new QToolButton(m_rightPinned);
    m_mdModeBtn->setText(QStringLiteral("MD"));
    m_mdModeBtn->setToolTip(L("Markdown 编辑器", "Markdown editor"));
    m_mdModeBtn->setCheckable(true);
    m_mdModeBtn->setChecked(true);
    m_mdModeBtn->setFixedHeight(24);
    m_mdModeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_mdModeBtn, &QToolButton::clicked, this, [this]() {
        setWysiwygMode(false);
        emit editorModeToggled(false);
    });

    m_rtModeBtn = new QToolButton(m_rightPinned);
    m_rtModeBtn->setText(L("富文本", "Rich"));
    m_rtModeBtn->setToolTip(L("所见即所得富文本编辑器 (WYSIWYG)", "WYSIWYG Rich Text editor"));
    m_rtModeBtn->setCheckable(true);
    m_rtModeBtn->setFixedHeight(24);
    m_rtModeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_rtModeBtn, &QToolButton::clicked, this, [this]() {
        setWysiwygMode(true);
        emit editorModeToggled(true);
    });

    rightLayout->addWidget(m_browserPreviewBtn);
    rightLayout->addWidget(m_mdModeBtn);
    rightLayout->addWidget(m_rtModeBtn);
    root->addWidget(m_rightPinned);

    m_visibleCount = m_middleItems.size();
}

void EditorToolbar::setHistoryEnabled(bool canBack, bool canForward) {
    m_backBtn->setEnabled(canBack);
    m_fwdBtn->setEnabled(canForward);
}

void EditorToolbar::setExternalEditingActive(bool active) {
    m_extEditBtn->setChecked(active);
}

void EditorToolbar::setWysiwygMode(bool wysiwyg) {
    m_mdModeBtn->setChecked(!wysiwyg);
    m_rtModeBtn->setChecked(wysiwyg);
}

void EditorToolbar::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    updateOverflow();
}

void EditorToolbar::updateOverflow() {
    const int avail = width() - m_leftPinned->sizeHint().width() - m_rightPinned->sizeHint().width() - 36;
    const int itemStep = 30;
    const int totalNeeded = m_middleItems.size() * itemStep;

    int count = m_middleItems.size();
    bool needOverflow = false;
    if (totalNeeded > avail) {
        needOverflow = true;
        count = qMax(0, (avail - 32) / itemStep);
    }
    m_visibleCount = count;
    for (int i = 0; i < m_middleItems.size(); ++i) {
        m_middleItems[i].button->setVisible(i < count);
    }
    m_overflowBtn->setVisible(needOverflow);
}

void EditorToolbar::showOverflowMenu() {
    QMenu menu(this);
    for (int i = m_visibleCount; i < m_middleItems.size(); ++i) {
        const auto &item = m_middleItems[i];
        if (item.submenu) {
            QMenu *sub = menu.addMenu(item.tooltip);
            for (QAction *a : item.submenu->actions()) {
                sub->addAction(a);
            }
        } else {
            menu.addAction(QStringLiteral("%1  %2").arg(item.label, item.tooltip), [this, id = item.id]() {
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
