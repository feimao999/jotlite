#include "NotePropertiesDialog.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/DateFormatter.h"
#include "core/I18n.h"

NotePropertiesDialog::NotePropertiesDialog(
    const QJsonObject &note,
    const QJsonArray &folders,
    const QString &dateFmt,
    const QString &timeFmt,
    QWidget *parent
) : QDialog(parent) {
    setWindowTitle(L("笔记属性", "Note Properties"));
    resize(460, 320);

    auto *root = new QVBoxLayout(this);
    auto *form = new QFormLayout();

    auto *idEdit = new QLineEdit(note.value(QStringLiteral("id")).toString(), this);
    idEdit->setReadOnly(true);
    form->addRow(L("笔记 ID:", "ID:"), idEdit);

    form->addRow(L("创建时间:", "Created:"), new QLabel(
        DateFormatter::formatDateTime(note.value(QStringLiteral("created_time")).toInteger(), dateFmt, timeFmt), this));
    form->addRow(L("更新时间:", "Updated:"), new QLabel(
        DateFormatter::formatDateTime(note.value(QStringLiteral("updated_time")).toInteger(), dateFmt, timeFmt), this));

    const QString sourceUrl = note.value(QStringLiteral("source_url")).toString();
    if (!sourceUrl.isEmpty()) {
        auto *urlEdit = new QLineEdit(sourceUrl, this);
        urlEdit->setReadOnly(true);
        form->addRow(L("来源链接:", "Source URL:"), urlEdit);
    }

    m_folderCombo = new QComboBox(this);
    const QString currentFolder = note.value(QStringLiteral("parent_id")).toString();
    int selectedIdx = 0;
    for (int i = 0; i < folders.size(); ++i) {
        const QJsonObject f = folders.at(i).toObject();
        const QString fid = f.value(QStringLiteral("id")).toString();
        m_folderCombo->addItem(f.value(QStringLiteral("title")).toString(), fid);
        if (fid == currentFolder) selectedIdx = i;
    }
    m_folderCombo->setCurrentIndex(selectedIdx);
    form->addRow(L("所属笔记本:", "Notebook:"), m_folderCombo);

    m_todoCheck = new QCheckBox(L("作为待办事项", "To-do item"), this);
    m_todoCheck->setChecked(note.value(QStringLiteral("is_todo")).toBool());
    form->addRow(L("类型:", "Type:"), m_todoCheck);

    const QString body = note.value(QStringLiteral("body")).toString();
    form->addRow(L("字符数:", "Characters:"), new QLabel(QString::number(body.length()), this));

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
