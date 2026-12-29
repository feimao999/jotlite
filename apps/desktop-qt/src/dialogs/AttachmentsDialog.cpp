#include "AttachmentsDialog.h"

#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QMessageBox>
#include <QVBoxLayout>

#include "core/I18n.h"
#include "core/JotClient.h"

namespace {
constexpr int kRoleId = Qt::UserRole + 1;
constexpr int kRoleUnused = Qt::UserRole + 2;

QString humanSize(qint64 bytes) {
    if (bytes < 1024) return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024) return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 2);
}
} // namespace

AttachmentsDialog::AttachmentsDialog(JotClient *client, QWidget *parent)
    : QDialog(parent), m_client(client) {
    setWindowTitle(L("笔记附件", "Note Attachments"));
    resize(840, 520);

    auto *root = new QVBoxLayout(this);
    root->setSpacing(8);

    m_summaryLabel = new QLabel(this);
    m_summaryLabel->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 600;"));
    root->addWidget(m_summaryLabel);

    auto *top = new QHBoxLayout();
    m_filterEdit = new QLineEdit(this);
    m_filterEdit->setPlaceholderText(L("按文件名、类型或 ID 筛选…", "Filter by filename, MIME, or ID…"));
    connect(m_filterEdit, &QLineEdit::textChanged, this, &AttachmentsDialog::applyFilter);

    m_onlyUnusedCheck = new QCheckBox(L("仅显示未引用", "Only unused"), this);
    connect(m_onlyUnusedCheck, &QCheckBox::toggled, this, &AttachmentsDialog::applyFilter);

    m_cleanUnusedBtn = new QPushButton(L("一键清理未引用附件", "Clean up unused"), this);
    m_cleanUnusedBtn->setProperty("danger", true);
    connect(m_cleanUnusedBtn, &QPushButton::clicked, this, &AttachmentsDialog::handleDeleteAllUnused);

    auto *refreshBtn = new QPushButton(L("刷新", "Refresh"), this);
    connect(refreshBtn, &QPushButton::clicked, this, &AttachmentsDialog::reload);

    top->addWidget(m_filterEdit, 1);
    top->addWidget(m_onlyUnusedCheck);
    top->addWidget(m_cleanUnusedBtn);
    top->addWidget(refreshBtn);
    root->addLayout(top);

    m_table = new QTableWidget(0, 5, this);
    m_table->setHorizontalHeaderLabels({
        L("文件名", "Filename"),
        L("类型", "MIME"),
        L("大小", "Size"),
        L("引用笔记", "Referenced by"),
        L("操作", "Actions"),
    });
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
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
    m_unusedCount = 0;
    m_unusedBytes = 0;
    qint64 totalBytes = 0;

    const JotResult res = m_client->call(QStringLiteral("list_resources_with_usage"));
    if (!res.ok) {
        m_summaryLabel->setText(L("加载附件列表失败：", "Failed to load attachments: ") + res.error);
        return;
    }

    const QJsonArray arr = res.value.toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        // Support canonical Rust ResourceUsage { resource: {...}, referenced_by: [...] } as well as flat DTOs
        const QJsonObject resObj = o.contains(QStringLiteral("resource"))
            ? o.value(QStringLiteral("resource")).toObject()
            : o;
        const QString id = resObj.value(QStringLiteral("id")).toString();
        QString filename = resObj.value(QStringLiteral("filename")).toString();
        if (filename.isEmpty()) filename = resObj.value(QStringLiteral("title")).toString();
        if (filename.isEmpty()) filename = id;
        const QString mime = resObj.value(QStringLiteral("mime")).toString();
        const qint64 size = resObj.contains(QStringLiteral("size"))
            ? resObj.value(QStringLiteral("size")).toInteger()
            : o.value(QStringLiteral("size_bytes")).toInteger();
        const QJsonArray notes = o.contains(QStringLiteral("referenced_by"))
            ? o.value(QStringLiteral("referenced_by")).toArray()
            : o.value(QStringLiteral("notes")).toArray();

        const bool isUnused = notes.isEmpty();
        totalBytes += qMax<qint64>(0, size);
        if (isUnused) {
            ++m_unusedCount;
            m_unusedBytes += qMax<qint64>(0, size);
        }

        const int row = m_table->rowCount();
        m_table->insertRow(row);
        auto *nameItem = new QTableWidgetItem(filename);
        nameItem->setData(kRoleId, id);
        nameItem->setData(kRoleUnused, isUnused);
        nameItem->setToolTip(id);
        m_table->setItem(row, 0, nameItem);
        m_table->setItem(row, 1, new QTableWidgetItem(mime));
        m_table->setItem(row, 2, new QTableWidgetItem(humanSize(size)));

        QStringList noteNames;
        for (const QJsonValue &nv : notes) {
            QString t = nv.toObject().value(QStringLiteral("title")).toString().trimmed();
            if (t.isEmpty()) t = L("无标题", "Untitled");
            noteNames.append(t);
        }
        auto *refItem = new QTableWidgetItem(isUnused ? L("未引用", "Unused") : noteNames.join(QStringLiteral(", ")));
        if (isUnused) {
            refItem->setForeground(QColor(QStringLiteral("#c97a16")));
        }
        m_table->setItem(row, 3, refItem);

        auto *actWidget = new QWidget(m_table);
        auto *actLayout = new QHBoxLayout(actWidget);
        actLayout->setContentsMargins(4, 2, 4, 2);
        actLayout->setSpacing(4);

        auto *openBtn = new QPushButton(L("打开", "Open"), actWidget);
        openBtn->setStyleSheet(QStringLiteral("padding: 2px 8px;"));
        connect(openBtn, &QPushButton::clicked, this, [this, id]() {
            const JotResult r = m_client->call(QStringLiteral("open_resource_external"), {{QStringLiteral("id"), id}});
            if (!r.ok) QMessageBox::warning(this, L("错误", "Error"), r.error);
        });

        auto *saveBtn = new QPushButton(L("另存", "Save"), actWidget);
        saveBtn->setStyleSheet(QStringLiteral("padding: 2px 8px;"));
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
        delBtn->setStyleSheet(QStringLiteral("padding: 2px 8px;"));
        connect(delBtn, &QPushButton::clicked, this, [this, id, filename]() {
            if (QMessageBox::question(this, L("删除附件", "Delete attachment"),
                                      L("确定删除附件「%1」？", "Delete attachment \"%1\"?").arg(filename)) == QMessageBox::Yes) {
                const JotResult r = m_client->call(QStringLiteral("delete_resource_cmd"), {{QStringLiteral("id"), id}});
                if (!r.ok) QMessageBox::warning(this, L("错误", "Error"), r.error);
                else reload();
            }
        });

        actLayout->addWidget(openBtn);
        actLayout->addWidget(saveBtn);
        actLayout->addWidget(delBtn);
        m_table->setCellWidget(row, 4, actWidget);
    }

    m_summaryLabel->setText(
        L("共 %1 个附件（总计 %2），其中未引用 %3 个（%4）",
          "%1 attachments (%2 total), %3 unused (%4)")
            .arg(arr.size())
            .arg(humanSize(totalBytes))
            .arg(m_unusedCount)
            .arg(humanSize(m_unusedBytes))
    );
    m_cleanUnusedBtn->setText(
        m_unusedCount > 0
            ? L("一键清理未引用 (%1)", "Clean up unused (%1)").arg(m_unusedCount)
            : L("一键清理未引用", "Clean up unused")
    );
    m_cleanUnusedBtn->setEnabled(m_unusedCount > 0);
    applyFilter();
}

void AttachmentsDialog::applyFilter() {
    const QString q = m_filterEdit->text().trimmed().toLower();
    const bool onlyUnused = m_onlyUnusedCheck->isChecked();
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const QString name = m_table->item(r, 0)->text().toLower();
        const QString id = m_table->item(r, 0)->data(kRoleId).toString().toLower();
        const QString mime = m_table->item(r, 1)->text().toLower();
        const bool isUnused = m_table->item(r, 0)->data(kRoleUnused).toBool();
        const bool textMatch = q.isEmpty() || name.contains(q) || id.contains(q) || mime.contains(q);
        const bool unusedMatch = !onlyUnused || isUnused;
        m_table->setRowHidden(r, !(textMatch && unusedMatch));
    }
}

void AttachmentsDialog::handleDeleteAllUnused() {
    if (m_unusedCount <= 0) return;
    const QString msg = L(
        "确定永久清理所有未被任何笔记（含回收站）引用的孤立附件？\n\n"
        "预计清理最多 %1 个未引用附件（约 %2）。此操作无法撤销。",
        "Permanently delete all orphaned attachments not referenced by any active or trashed note?\n\n"
        "Up to %1 unused attachments (%2). This action cannot be undone."
    ).arg(m_unusedCount).arg(humanSize(m_unusedBytes));

    if (QMessageBox::warning(this, L("清理未引用附件", "Clean Up Unused Attachments"),
                             msg, QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
        return;
    }

    const JotResult r = m_client->call(QStringLiteral("delete_unused_resources"));
    if (!r.ok) {
        QMessageBox::warning(this, L("清理失败", "Cleanup Failed"), r.error);
        return;
    }
    const QJsonObject obj = r.value.toObject();
    const int deleted = obj.value(QStringLiteral("deleted")).toInt();
    const qint64 freed = obj.value(QStringLiteral("freed_bytes")).toInteger();
    QMessageBox::information(
        this,
        L("清理完成", "Cleanup Completed"),
        L("已清理 %1 个孤立附件，释放空间 %2。", "Deleted %1 orphaned attachments, freed %2.")
            .arg(deleted)
            .arg(humanSize(freed))
    );
    reload();
}
