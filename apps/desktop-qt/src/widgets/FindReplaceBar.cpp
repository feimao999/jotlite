#include "FindReplaceBar.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/I18n.h"
#include "core/IconProvider.h"

FindReplaceBar::FindReplaceBar(QWidget *parent) : QWidget(parent) {
    setVisible(false);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 5, 8, 5);
    root->setSpacing(4);

    auto *findRow = new QHBoxLayout();
    findRow->setSpacing(5);

    m_findInput = new QLineEdit(this);
    m_findInput->setPlaceholderText(L("在笔记中查找…", "Find in note…"));
    connect(m_findInput, &QLineEdit::returnPressed, this, [this]() {
        if (QApplication::keyboardModifiers() & Qt::ShiftModifier) {
            emit findPrevRequested(query(), caseSensitive(), wholeWord(), useRegex());
        } else {
            emit findNextRequested(query(), caseSensitive(), wholeWord(), useRegex());
        }
    });
    connect(m_findInput, &QLineEdit::textChanged, this, [this]() {
        emit queryOptionsChanged(query(), caseSensitive(), wholeWord(), useRegex());
    });

    auto makeIconBtn = [this](const QString &objName, const QString &iconName, const QString &tip) {
        auto *btn = new QToolButton(this);
        btn->setObjectName(objName);
        btn->setFixedSize(28, 26);
        btn->setIconSize(QSize(13, 13));
        btn->setIcon(IconProvider::icon(iconName, QColor(QStringLiteral("#4b5563")), 14));
        btn->setToolTip(tip);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(QStringLiteral("QToolButton { padding: 0px; }"));
        return btn;
    };

    m_prevBtn = makeIconBtn(
        QStringLiteral("FindPrevBtn"),
        QStringLiteral("arrow-up"),
        L("上一个匹配项 (Shift+Enter)", "Previous match (Shift+Enter)")
    );
    connect(m_prevBtn, &QToolButton::clicked, this, [this]() {
        emit findPrevRequested(query(), caseSensitive(), wholeWord(), useRegex());
    });

    m_nextBtn = makeIconBtn(
        QStringLiteral("FindNextBtn"),
        QStringLiteral("arrow-down"),
        L("下一个匹配项 (Enter)", "Next match (Enter)")
    );
    connect(m_nextBtn, &QToolButton::clicked, this, [this]() {
        emit findNextRequested(query(), caseSensitive(), wholeWord(), useRegex());
    });

    m_caseCheck = new QCheckBox(QStringLiteral("Aa"), this);
    m_caseCheck->setToolTip(L("区分大小写", "Case sensitive"));
    connect(m_caseCheck, &QCheckBox::toggled, this, [this]() {
        emit queryOptionsChanged(query(), caseSensitive(), wholeWord(), useRegex());
    });

    m_wholeWordCheck = new QCheckBox(QStringLiteral("Ab"), this);
    m_wholeWordCheck->setToolTip(L("全词匹配", "Match whole word"));
    connect(m_wholeWordCheck, &QCheckBox::toggled, this, [this]() {
        emit queryOptionsChanged(query(), caseSensitive(), wholeWord(), useRegex());
    });

    m_regexCheck = new QCheckBox(QStringLiteral(".*"), this);
    m_regexCheck->setToolTip(L("使用正则表达式", "Use regular expression"));
    connect(m_regexCheck, &QCheckBox::toggled, this, [this]() {
        emit queryOptionsChanged(query(), caseSensitive(), wholeWord(), useRegex());
    });

    m_statusLabel = new QLabel(this);
    m_statusLabel->setStyleSheet(QStringLiteral("font-size: 11px; min-width: 44px;"));

    m_closeBtn = makeIconBtn(
        QStringLiteral("FindCloseBtn"),
        QStringLiteral("close"),
        L("关闭查找栏 (Esc)", "Close (Esc)")
    );
    connect(m_closeBtn, &QToolButton::clicked, this, [this]() {
        setVisible(false);
        emit closed();
    });

    findRow->addWidget(m_findInput, 1);
    findRow->addWidget(m_prevBtn);
    findRow->addWidget(m_nextBtn);
    findRow->addWidget(m_caseCheck);
    findRow->addWidget(m_wholeWordCheck);
    findRow->addWidget(m_regexCheck);
    findRow->addWidget(m_statusLabel);
    findRow->addWidget(m_closeBtn);
    root->addLayout(findRow);

    m_replaceRow = new QWidget(this);
    auto *repLayout = new QHBoxLayout(m_replaceRow);
    repLayout->setContentsMargins(0, 0, 0, 0);
    repLayout->setSpacing(5);

    m_replaceInput = new QLineEdit(m_replaceRow);
    m_replaceInput->setPlaceholderText(L("替换为…", "Replace with…"));

    auto *repOneBtn = new QPushButton(L("替换", "Replace"), m_replaceRow);
    connect(repOneBtn, &QPushButton::clicked, this, [this]() {
        emit replaceOneRequested(query(), replacement(), caseSensitive(), wholeWord(), useRegex());
    });

    auto *repAllBtn = new QPushButton(L("全部替换", "Replace all"), m_replaceRow);
    connect(repAllBtn, &QPushButton::clicked, this, [this]() {
        emit replaceAllRequested(query(), replacement(), caseSensitive(), wholeWord(), useRegex());
    });

    repLayout->addWidget(m_replaceInput, 1);
    repLayout->addWidget(repOneBtn);
    repLayout->addWidget(repAllBtn);
    root->addWidget(m_replaceRow);
}

void FindReplaceBar::setTheme(const ThemePalette &palette) {
    const QColor iconColor(palette.fgIcon);
    if (m_prevBtn) m_prevBtn->setIcon(IconProvider::icon(QStringLiteral("arrow-up"), iconColor, 14));
    if (m_nextBtn) m_nextBtn->setIcon(IconProvider::icon(QStringLiteral("arrow-down"), iconColor, 14));
    if (m_closeBtn) m_closeBtn->setIcon(IconProvider::icon(QStringLiteral("close"), iconColor, 14));
    const QString btnCss = QStringLiteral(
        "QToolButton { padding: 0px; border: 1px solid %1; border-radius: 4px; background: %2; }"
        "QToolButton:hover { background: %3; }"
    ).arg(palette.borderBtn, palette.bg, palette.bgHover);
    if (m_prevBtn) m_prevBtn->setStyleSheet(btnCss);
    if (m_nextBtn) m_nextBtn->setStyleSheet(btnCss);
    if (m_closeBtn) m_closeBtn->setStyleSheet(btnCss);
}

void FindReplaceBar::openFind(bool withReplace) {
    setVisible(true);
    m_replaceRow->setVisible(withReplace);
    m_findInput->setFocus();
    m_findInput->selectAll();
    if (!m_findInput->text().isEmpty()) {
        emit queryOptionsChanged(query(), caseSensitive(), wholeWord(), useRegex());
    } else {
        m_statusLabel->clear();
    }
}

void FindReplaceBar::setStatus(const QString &msg) {
    m_statusLabel->setText(msg);
}

void FindReplaceBar::setMatchCount(int currentOneBased, int total) {
    if (query().isEmpty()) {
        m_statusLabel->clear();
    } else if (total <= 0) {
        m_statusLabel->setText(L("0 / 0", "0 / 0"));
    } else if (currentOneBased > 0) {
        m_statusLabel->setText(QStringLiteral("%1 / %2").arg(currentOneBased).arg(total));
    } else {
        m_statusLabel->setText(QStringLiteral("0 / %1").arg(total));
    }
}

void FindReplaceBar::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        setVisible(false);
        emit closed();
        return;
    }
    QWidget::keyPressEvent(event);
}
