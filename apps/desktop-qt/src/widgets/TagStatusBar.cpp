#include "TagStatusBar.h"

#include <QCompleter>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QPushButton>
#include <QRegularExpression>

#include "core/I18n.h"

TagStatusBar::TagStatusBar(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("TagStatusBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(30);

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(8, 2, 10, 2);
    root->setSpacing(6);

    auto *icon = new QLabel(QStringLiteral("🏷"), this);
    root->addWidget(icon);

    m_pillsContainer = new QWidget(this);
    m_pillsLayout = new QHBoxLayout(m_pillsContainer);
    m_pillsLayout->setContentsMargins(0, 0, 0, 0);
    m_pillsLayout->setSpacing(4);
    root->addWidget(m_pillsContainer);

    m_tagInput = new QLineEdit(this);
    m_tagInput->setPlaceholderText(L("点击添加标签…", "Add tag…"));
    m_tagInput->setMaximumWidth(160);
    m_tagInput->setFrame(false);
    m_tagInput->setStyleSheet(QStringLiteral("background: transparent; border: none; font-size: 12px; padding: 1px 4px;"));
    connect(m_tagInput, &QLineEdit::returnPressed, this, [this]() {
        const QString title = m_tagInput->text().trimmed();
        if (!title.isEmpty()) {
            m_tagInput->clear();
            emit addTagRequested(title);
        }
    });
    root->addWidget(m_tagInput);

    root->addStretch(1);

    m_extBadge = new QLabel(L("外部编辑中", "External editing"), this);
    m_extBadge->setVisible(false);
    m_extBadge->setStyleSheet(QStringLiteral("color: #c97a16; font-size: 11px; font-weight: 600;"));
    root->addWidget(m_extBadge);

    m_statsLabel = new QLabel(this);
    m_statsLabel->setStyleSheet(QStringLiteral("font-size: 11px;"));
    root->addWidget(m_statsLabel);

    m_saveLabel = new QLabel(L("已保存", "Saved"), this);
    m_saveLabel->setStyleSheet(QStringLiteral("font-size: 11px;"));
    root->addWidget(m_saveLabel);
}

void TagStatusBar::setNoteTags(const QJsonArray &tags) {
    while (QLayoutItem *item = m_pillsLayout->takeAt(0)) {
        if (QWidget *w = item->widget()) w->deleteLater();
        delete item;
    }
    for (const QJsonValue &v : tags) {
        const QJsonObject t = v.toObject();
        const QString id = t.value(QStringLiteral("id")).toString();
        const QString title = t.value(QStringLiteral("title")).toString();
        auto *btn = new QPushButton(QStringLiteral("%1 ×").arg(title), m_pillsContainer);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(QStringLiteral("font-size: 11px; padding: 1px 6px; border-radius: 9px;"));
        connect(btn, &QPushButton::clicked, this, [this, id]() {
            emit removeTagRequested(id);
        });
        m_pillsLayout->addWidget(btn);
    }
}

void TagStatusBar::setAllTagSuggestions(const QStringList &allTags) {
    auto *completer = new QCompleter(allTags, m_tagInput);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    m_tagInput->setCompleter(completer);
}

void TagStatusBar::setTextStats(const QString &markdown) {
    const int chars = static_cast<int>(markdown.length());
    const int lines = markdown.isEmpty() ? 0 : static_cast<int>(markdown.count(QLatin1Char('\n'))) + 1;
    // Count CJK characters + Latin word tokens
    static const QRegularExpression wordRe(QStringLiteral("[\\x{4e00}-\\x{9fff}]|[A-Za-z0-9_]+"));
    int words = 0;
    auto it = wordRe.globalMatch(markdown);
    while (it.hasNext()) {
        it.next();
        ++words;
    }
    m_statsLabel->setText(QStringLiteral("%1 %2 · %3 %4 · %5 %6")
                              .arg(words).arg(L("词", "words"))
                              .arg(chars).arg(L("字符", "chars"))
                              .arg(lines).arg(L("行", "lines")));
}

void TagStatusBar::setSaveState(const QString &stateText) {
    m_saveLabel->setText(stateText);
}

void TagStatusBar::setExternalEditing(bool active) {
    m_extBadge->setVisible(active);
}
