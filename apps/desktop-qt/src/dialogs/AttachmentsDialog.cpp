#include "AttachmentsDialog.h"

#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/I18n.h"
#include "core/JotClient.h"

static QString humanSize(qint64 bytes) {
    if (bytes < 1024) return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024) return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 2);
}

AttachmentsDialog::AttachmentsDialog(JotClient *client, QWidget *parent)
    : QDialog(parent), m_client(client) {
    setWindowTitle(L("笔记附件", "Note Attachments"));
    resize(780, 480);

    auto *root = new QVBoxLayout(this);
    auto *top = new QHBoxLayout();
    m_filterEdit = new QLineEdit(this);
    m_filterEdit->setPlaceholderText(L("按文件名或 ID 筛选…", "Filter by filename or ID…"));
    connect(m_filterEdit, &QLineEdit::textChanged, this, &AttachmentsDialog::applyFilter);
    auto *refreshBtn = new QPushButton(L("刷新", "Refresh"), this);
    connect(refreshBtn, &QPushButton::clicked, this, &AttachmentsDialog::reload);
    top->addWidget(m_filterEdit, 1);
    top->addWidget(refreshBtn);
    root->addLayout(top);

    m_table = new QTableWidget(0, 5, this);
    m_table->setHorizontalHeaderLabels({
        L("文件名", "Filename"),
        L("类型", "MIME"),
        L("大小", "Size"),
        L("引用笔记", "Notes"),
        L("操作", "Actions"),
    });
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    root->addWidget(m_table, 1);

    auto *closeRow = new QHBoxLayout();
    closeRow->addStretch();
    auto *closeBtn = new QPushButton(L("关闭", "Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    closeRow->addWidget(closeBtn);
    root->addLayout(closeRow);

    reload();
}

void AttachmentsDialog::reload() {
    m_table->setRowCount(0);
    const JotResult res = m_client->call(QStringLiteral("list_resources_with_usage"));
    if (!res.ok) return;
    const QJsonArray arr = res.value.toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        const QString id = o.value(QStringLiteral("id")).toString();
        const QString filename = o.value(QStringLiteral("filename")).toString();
        const QString mime = o.value(QStringLiteral("mime")).toString();
        const qint64 size = o.value(QStringLiteral("size_bytes")).toInteger();
        const QJsonArray notes = o.value(QStringLiteral("notes")).toArray();

        const int row = m_table->rowCount();
        m_table->insertRow(row);
        auto *nameItem = new QTableWidgetItem(filename);
        nameItem->setData(Qt::UserRole, id);
        m_table->setItem(row, 0, nameItem);
        m_table->setItem(row, 1, new QTableWidgetItem(mime));
        m_table->setItem(row, 2, new QTableWidgetItem(humanSize(size)));

        QStringList noteNames;
        for (const QJsonValue &nv : notes) {
            noteNames.append(nv.toObject().value(QStringLiteral("title")).toString());
        }
        m_table->setItem(row, 3, new QTableWidgetItem(noteNames.isEmpty() ? L("未引用", "Unused") : noteNames.join(", ")));

        auto *actWidget = new QWidget(m_table);
        auto *actLayout = new QHBoxLayout(actWidget);
        actLayout->setContentsMargins(4, 2, 4, 2);
        actLayout->setSpacing(4);

        auto *saveBtn = new QPushButton(L("另存", "Save"), actWidget);
        connect(saveBtn, &QPushButton::clicked, this, [this, id, filename]() {
            const QString dest = QFileDialog::getSaveFileName(this, L("保存附件", "Save attachment"), filename);
            if (!dest.isEmpty()) {
                const JotResult r = m_client->call(QStringLiteral("save_resource_as"), {
                    {QStringLiteral("id"), id},
                    {QStringLiteral("dest_path"), dest},
                });
                if (!r.ok) QMessageBox::warning(this, L("错误", "Error"), r.error);
            }
        });

        auto *delBtn = new QPushButton(L("删除", "Delete"), actWidget);
        delBtn->setProperty("danger", true);
        connect(delBtn, &QPushButton::clicked, this, [this, id, filename]() {
            if (QMessageBox::question(this, L("删除附件", "Delete attachment"),
                                      L("确定删除附件 ", "Delete ") + filename + QStringLiteral("?")) == QMessageBox::Yes) {
                const JotResult r = m_client->call(QStringLiteral("delete_resource_cmd"), {{QStringLiteral("id"), id}});
                if (!r.ok) QMessageBox::warning(this, L("错误", "Error"), r.error);
                else reload();
            }
        });

        actLayout->addWidget(saveBtn);
        actLayout->addWidget(delBtn);
        m_table->setCellWidget(row, 4, actWidget);
    }
    applyFilter();
}

void AttachmentsDialog::applyFilter() {
    const QString q = m_filterEdit->text().trimmed().toLower();
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const QString name = m_table->item(r, 0)->text().toLower();
        const QString id = m_table->item(r, 0)->data(Qt::UserRole).toString().toLower();
        m_table->setRowHidden(r, !q.isEmpty() && !name.contains(q) && !id.contains(q));
    }
}
