#include "NotePropertiesDialog.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QFormLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QPair>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>
#include <algorithm>

#include "core/I18n.h"
#include "core/JoplinSort.h"
#include "core/JotClient.h"

namespace {
QHash<QString, QString> buildFolderPaths(const QJsonArray &folders) {
    QHash<QString, QPair<QString, QString>> raw;
    for (const QJsonValue &v : folders) {
        const QJsonObject f = v.toObject();
        raw.insert(
            f.value(QStringLiteral("id")).toString(),
            {f.value(QStringLiteral("title")).toString(), f.value(QStringLiteral("parent_id")).toString()}
        );
    }
    QHash<QString, QString> out;
    for (auto it = raw.constBegin(); it != raw.constEnd(); ++it) {
        QStringList parts;
        QString cur = it.key();
        int guard = 0;
        while (!cur.isEmpty() && raw.contains(cur) && guard++ < 16) {
            const auto &info = raw.value(cur);
            parts.prepend(info.first);
            cur = info.second;
        }
        out.insert(it.key(), parts.join(QStringLiteral(" / ")));
    }
    return out;
}
} // namespace

NotePropertiesDialog::NotePropertiesDialog(
    const QJsonObject &note,
    const QJsonArray &folders,
    const QString & /*dateFmt*/,
    const QString & /*timeFmt*/,
    JotClient *client,
    QWidget *parent
) : QDialog(parent) {
    setWindowTitle(L("笔记属性", "Note Properties"));
    resize(500, 380);

    auto *root = new QVBoxLayout(this);
    auto *form = new QFormLayout();
    form->setSpacing(10);

    // 1. Note ID + Copy button
    const QString noteId = note.value(QStringLiteral("id")).toString();
    auto *idRow = new QHBoxLayout();
    auto *idEdit = new QLineEdit(noteId, this);
    idEdit->setReadOnly(true);
    auto *copyIdBtn = new QPushButton(L("复制 ID", "Copy ID"), this);
    connect(copyIdBtn, &QPushButton::clicked, this, [noteId, copyIdBtn]() {
        QApplication::clipboard()->setText(noteId);
        copyIdBtn->setText(L("已复制", "Copied"));
    });
    idRow->addWidget(idEdit, 1);
    idRow->addWidget(copyIdBtn);
    form->addRow(L("笔记 ID:", "ID:"), idRow);

    // 2. Editable Created & Updated timestamps (matches upstream Joplin NotePropertiesDialog)
    const qint64 createdMs = note.value(QStringLiteral("user_created_time")).toInteger(
        note.value(QStringLiteral("created_time")).toInteger()
    );
    const qint64 updatedMs = note.value(QStringLiteral("user_updated_time")).toInteger(
        note.value(QStringLiteral("updated_time")).toInteger()
    );

    m_createdEdit = new QDateTimeEdit(this);
    m_createdEdit->setCalendarPopup(true);
    m_createdEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    m_createdEdit->setDateTime(createdMs > 0 ? QDateTime::fromMSecsSinceEpoch(createdMs) : QDateTime::currentDateTime());
    connect(m_createdEdit, &QDateTimeEdit::dateTimeChanged, this, [this](const QDateTime &) {
        m_createdChanged = true;
    });
    form->addRow(L("创建时间:", "Created:"), m_createdEdit);

    m_updatedEdit = new QDateTimeEdit(this);
    m_updatedEdit->setCalendarPopup(true);
    m_updatedEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    m_updatedEdit->setDateTime(updatedMs > 0 ? QDateTime::fromMSecsSinceEpoch(updatedMs) : QDateTime::currentDateTime());
    connect(m_updatedEdit, &QDateTimeEdit::dateTimeChanged, this, [this](const QDateTime &) {
        m_updatedChanged = true;
    });
    form->addRow(L("更新时间:", "Updated:"), m_updatedEdit);

    // 3. Editable Source URL + Open button
    auto *urlRow = new QHBoxLayout();
    m_sourceUrlEdit = new QLineEdit(note.value(QStringLiteral("source_url")).toString(), this);
    m_sourceUrlEdit->setPlaceholderText(L("可选：网页剪藏或参考资料链接 (https://…)", "Optional source URL (https://…)"));
    auto *openUrlBtn = new QPushButton(L("打开", "Open"), this);
    openUrlBtn->setEnabled(!m_sourceUrlEdit->text().trimmed().isEmpty());
    connect(m_sourceUrlEdit, &QLineEdit::textChanged, this, [openUrlBtn](const QString &t) {
        openUrlBtn->setEnabled(!t.trimmed().isEmpty());
    });
    connect(openUrlBtn, &QPushButton::clicked, this, [this, client]() {
        const QString u = m_sourceUrlEdit->text().trimmed();
        if (!u.isEmpty() && client && client->isOpen()) {
            client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), u}});
        }
    });
    urlRow->addWidget(m_sourceUrlEdit, 1);
    urlRow->addWidget(openUrlBtn);
    form->addRow(L("来源链接:", "Source URL:"), urlRow);

    // 4. Hierarchical Notebook Path Combo (sorted naturally so duplicate sub-notebooks are clear!)
    const auto pathMap = buildFolderPaths(folders);
    QList<QPair<QString, QString>> sortedFolders;
    sortedFolders.reserve(folders.size());
    for (const QJsonValue &v : folders) {
        const QJsonObject f = v.toObject();
        const QString fid = f.value(QStringLiteral("id")).toString();
        sortedFolders.append({fid, pathMap.value(fid, f.value(QStringLiteral("title")).toString())});
    }
    const QCollator col = JoplinSort::makeCollator();
    std::stable_sort(sortedFolders.begin(), sortedFolders.end(), [&](const auto &a, const auto &b) {
        return JoplinSort::compareNatural(a.second, b.second, col) < 0;
    });

    m_folderCombo = new QComboBox(this);
    const QString currentFolder = note.value(QStringLiteral("parent_id")).toString();
    int selectedIdx = 0;
    for (int i = 0; i < sortedFolders.size(); ++i) {
        m_folderCombo->addItem(sortedFolders[i].second, sortedFolders[i].first);
        if (sortedFolders[i].first == currentFolder) selectedIdx = i;
    }
    m_folderCombo->setCurrentIndex(selectedIdx);
    form->addRow(L("所属笔记本:", "Notebook:"), m_folderCombo);

    m_todoCheck = new QCheckBox(L("作为待办事项", "To-do item"), this);
    m_todoCheck->setChecked(note.value(QStringLiteral("is_todo")).toBool());
    form->addRow(L("类型:", "Type:"), m_todoCheck);

    const QString body = note.value(QStringLiteral("body")).toString();
    const int chars = static_cast<int>(body.length());
    const int lines = body.isEmpty() ? 0 : static_cast<int>(body.count(QLatin1Char('\n'))) + 1;
    static const QRegularExpression wordRe(QStringLiteral("[\\x{4e00}-\\x{9fff}]|[A-Za-z0-9_]+"));
    int words = 0;
    auto wit = wordRe.globalMatch(body);
    while (wit.hasNext()) { wit.next(); ++words; }
    form->addRow(
        L("字数统计:", "Statistics:"),
        new QLabel(
            L("%1 词 · %2 字符 · %3 行", "%1 words · %2 chars · %3 lines").arg(words).arg(chars).arg(lines),
            this
        )
    );

    root->addLayout(form);
    root->addStretch();

    auto *btns = new QHBoxLayout();
    btns->addStretch();
    auto *cancelBtn = new QPushButton(L("取消", "Cancel"), this);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    auto *saveBtn = new QPushButton(L("保存", "Save"), this);
    saveBtn->setProperty("primary", true);
    connect(saveBtn, &QPushButton::clicked, this, &QDialog::accept);
    btns->addWidget(cancelBtn);
    btns->addWidget(saveBtn);
    root->addLayout(btns);
}

QString NotePropertiesDialog::selectedFolderId() const {
    return m_folderCombo->currentData().toString();
}

bool NotePropertiesDialog::isTodoChecked() const {
    return m_todoCheck->isChecked();
}

QString NotePropertiesDialog::sourceUrl() const {
    return m_sourceUrlEdit ? m_sourceUrlEdit->text().trimmed() : QString();
}

qint64 NotePropertiesDialog::userCreatedTimeMs() const {
    return m_createdEdit ? m_createdEdit->dateTime().toMSecsSinceEpoch() : 0;
}

qint64 NotePropertiesDialog::userUpdatedTimeMs() const {
    return m_updatedEdit ? m_updatedEdit->dateTime().toMSecsSinceEpoch() : 0;
}
