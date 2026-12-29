#include "TagStatusBar.h"

#include <QCompleter>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QPushButton>
#include <QRegularExpression>
#include <QStringListModel>
#include <QTimer>

#include "core/I18n.h"
#include "core/IconProvider.h"

TagStatusBar::TagStatusBar(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("TagStatusBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(40);

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(14, 2, 12, 2);
    root->setSpacing(6);

    m_tagIconLabel = new QLabel(this);
    m_tagIconLabel->setFixedSize(16, 16);
    root->addWidget(m_tagIconLabel);

    m_pillsContainer = new QWidget(this);
    m_pillsLayout = new QHBoxLayout(m_pillsContainer);
    m_pillsLayout->setContentsMargins(0, 0, 0, 0);
    m_pillsLayout->setSpacing(6);
    root->addWidget(m_pillsContainer);

    m_tagInput = new QLineEdit(this);
    m_tagInput->setPlaceholderText(L("单击以添加标签……", "Click to add tags…"));
    m_tagInput->setMaximumWidth(170);
    m_tagInput->setFrame(false);
    m_tagInput->setStyleSheet(QStringLiteral("background: transparent; border: none; font-size: 12px; padding: 1px 4px; min-height: 0px;"));
    m_tagModel = new QStringListModel(this);
    m_tagCompleter = new QCompleter(m_tagModel, m_tagInput);
    m_tagCompleter->setCaseSensitivity(Qt::CaseInsensitive);
    m_tagCompleter->setFilterMode(Qt::MatchContains);
    m_tagInput->setCompleter(m_tagCompleter);
    connect(m_tagCompleter, QOverload<const QString &>::of(&QCompleter::activated), this, [this](const QString &chosen) {
        const QString title = chosen.trimmed();
        if (!title.isEmpty()) {
            QTimer::singleShot(0, this, [this, title]() {
                if (m_tagInput) m_tagInput->clear();
                emit addTagRequested(title);
            });
        }
    });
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
    m_statsLabel->setStyleSheet(QStringLiteral("font-size: 11.5px;"));
    root->addWidget(m_statsLabel);

    m_saveDot = new QLabel(QStringLiteral("·"), this);
    m_saveDot->setStyleSheet(QStringLiteral("font-size: 11.5px;"));
    m_saveDot->setVisible(false);
    root->addWidget(m_saveDot);

    m_saveLabel = new QLabel(this);
    m_saveLabel->setStyleSheet(QStringLiteral("font-size: 11.5px;"));
    m_saveLabel->setVisible(false);
    root->addWidget(m_saveLabel);

    setTheme(ThemeManager::paletteFor(QStringLiteral("light")));
}

void TagStatusBar::setTheme(const ThemePalette &palette) {
    m_tagIconLabel->setPixmap(IconProvider::icon(QStringLiteral("tag"), palette.fgMuted, 13).pixmap(13, 13));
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
        btn->setObjectName(QStringLiteral("TagPillBtn"));
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, this, [this, id]() {
            emit removeTagRequested(id);
        });
        m_pillsLayout->addWidget(btn);
    }
}

void TagStatusBar::setAllTagSuggestions(const QStringList &allTags) {
    if (m_tagModel) {
        m_tagModel->setStringList(allTags);
    }
}

void TagStatusBar::setTextStats(const QString &markdown) {
    const int chars = static_cast<int>(markdown.length());
    const int lines = markdown.isEmpty() ? 0 : static_cast<int>(markdown.count(QLatin1Char('\n'))) + 1;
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

void TagStatusBar::setSaveState(const QString &stateText, bool isError) {
    const QString trimmed = stateText.trimmed();
    const bool show = !trimmed.isEmpty();
    m_saveDot->setVisible(show);
    m_saveLabel->setVisible(show);
    m_saveLabel->setText(trimmed);
    if (isError) {
        m_saveLabel->setStyleSheet(QStringLiteral("font-size: 11.5px; color: #d00707; font-weight: 600;"));
    } else {
        m_saveLabel->setStyleSheet(QStringLiteral("font-size: 11.5px;"));
    }
}

void TagStatusBar::setExternalEditing(bool active) {
    m_extBadge->setVisible(active);
}
