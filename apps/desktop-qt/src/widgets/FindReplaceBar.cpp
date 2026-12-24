#include "FindReplaceBar.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/I18n.h"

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
        emit findNextRequested(query(), caseSensitive());
    });

    auto *prevBtn = new QPushButton(QStringLiteral("↑"), this);
    prevBtn->setFixedWidth(28);
    connect(prevBtn, &QPushButton::clicked, this, [this]() {
        emit findPrevRequested(query(), caseSensitive());
    });

    auto *nextBtn = new QPushButton(QStringLiteral("↓"), this);
    nextBtn->setFixedWidth(28);
    connect(nextBtn, &QPushButton::clicked, this, [this]() {
        emit findNextRequested(query(), caseSensitive());
    });

    m_caseCheck = new QCheckBox(QStringLiteral("Aa"), this);
    m_caseCheck->setToolTip(L("区分大小写", "Case sensitive"));

    m_statusLabel = new QLabel(this);
    m_statusLabel->setStyleSheet(QStringLiteral("font-size: 11px;"));

    auto *closeBtn = new QPushButton(QStringLiteral("×"), this);
    closeBtn->setFixedWidth(26);
    connect(closeBtn, &QPushButton::clicked, this, [this]() {
        setVisible(false);
        emit closed();
    });

    findRow->addWidget(m_findInput, 1);
    findRow->addWidget(prevBtn);
    findRow->addWidget(nextBtn);
    findRow->addWidget(m_caseCheck);
    findRow->addWidget(m_statusLabel);
    findRow->addWidget(closeBtn);
    root->addLayout(findRow);

    m_replaceRow = new QWidget(this);
    auto *repLayout = new QHBoxLayout(m_replaceRow);
    repLayout->setContentsMargins(0, 0, 0, 0);
    repLayout->setSpacing(5);

    m_replaceInput = new QLineEdit(m_replaceRow);
    m_replaceInput->setPlaceholderText(L("替换为…", "Replace with…"));

    auto *repOneBtn = new QPushButton(L("替换", "Replace"), m_replaceRow);
    connect(repOneBtn, &QPushButton::clicked, this, [this]() {
        emit replaceOneRequested(query(), replacement(), caseSensitive());
    });

    auto *repAllBtn = new QPushButton(L("全部替换", "Replace all"), m_replaceRow);
    connect(repAllBtn, &QPushButton::clicked, this, [this]() {
        emit replaceAllRequested(query(), replacement(), caseSensitive());
    });

    repLayout->addWidget(m_replaceInput, 1);
    repLayout->addWidget(repOneBtn);
    repLayout->addWidget(repAllBtn);
    root->addWidget(m_replaceRow);
}

void FindReplaceBar::openFind(bool withReplace) {
    setVisible(true);
    m_replaceRow->setVisible(withReplace);
    m_statusLabel->clear();
    m_findInput->setFocus();
    m_findInput->selectAll();
}

void FindReplaceBar::setStatus(const QString &msg) {
    m_statusLabel->setText(msg);
}

void FindReplaceBar::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        setVisible(false);
        emit closed();
        return;
    }
    QWidget::keyPressEvent(event);
}
