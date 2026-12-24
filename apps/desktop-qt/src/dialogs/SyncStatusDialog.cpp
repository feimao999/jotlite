#include "SyncStatusDialog.h"

#include <QHBoxLayout>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/I18n.h"
#include "core/JotClient.h"

SyncStatusDialog::SyncStatusDialog(JotClient *client, QWidget *parent)
    : QDialog(parent), m_client(client) {
    setWindowTitle(L("同步状态与诊断", "Synchronisation Status"));
    resize(560, 420);

    auto *root = new QVBoxLayout(this);
    m_summary = new QTextEdit(this);
    m_summary->setReadOnly(true);
    root->addWidget(m_summary, 1);

    m_statusLabel = new QLabel(this);
    root->addWidget(m_statusLabel);

    auto *actions = new QHBoxLayout();
    auto *openDirBtn = new QPushButton(L("打开数据目录", "Open data dir"), this);
    connect(openDirBtn, &QPushButton::clicked, this, [this]() {
        m_client->call(QStringLiteral("open_app_data_dir"));
    });

    auto *reuploadBtn = new QPushButton(L("重新上传全部本地数据", "Re-upload local data"), this);
    connect(reuploadBtn, &QPushButton::clicked, this, [this]() {
        m_statusLabel->setText(L("正在重新上传…", "Re-uploading…"));
        m_client->callAsync(QStringLiteral("requeue_all_for_upload"), {}, [this](const JotResult &r) {
            m_statusLabel->setText(r.ok ? L("重新上传完成", "Re-upload completed") : r.error);
            reload();
        });
    });

    auto *resyncBtn = new QPushButton(L("清空本地并重新拉取", "Delete local & re-download"), this);
    resyncBtn->setProperty("danger", true);
    connect(resyncBtn, &QPushButton::clicked, this, [this]() {
        if (QMessageBox::warning(this, L("危险操作", "Warning"),
                                 L("将清空本地数据并从同步目标完整重新下载，确定继续？",
                                   "Delete local data and re-download everything from sync target?"),
                                 QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
        m_statusLabel->setText(L("正在重新拉取…", "Re-downloading…"));
        m_client->callAsync(QStringLiteral("clear_local_data_for_resync"), {}, [this](const JotResult &r) {
            m_statusLabel->setText(r.ok ? L("重新拉取完成", "Re-download completed") : r.error);
            reload();
        });
    });

    auto *closeBtn = new QPushButton(L("关闭", "Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    actions->addWidget(openDirBtn);
    actions->addWidget(reuploadBtn);
    actions->addWidget(resyncBtn);
    actions->addStretch();
    actions->addWidget(closeBtn);
    root->addLayout(actions);

    reload();
}

void SyncStatusDialog::reload() {
    const JotResult res = m_client->call(QStringLiteral("get_sync_diagnostics"));
    if (!res.ok) {
        m_summary->setPlainText(res.error);
        return;
    }
    const QJsonObject d = res.value.toObject();
    const double dbMb = d.value(QStringLiteral("db_size_bytes")).toDouble() / (1024.0 * 1024.0);
    const QString text = QStringLiteral(
        "同步目标: %1\n"
        "数据目录: %2\n"
        "数据库大小: %3 MB\n\n"
        "笔记数: %4\n"
        "笔记本数: %5\n"
        "标签数: %6\n"
        "附件数: %7\n"
        "修订历史数: %8\n"
        "回收站数: %9\n"
        "冲突数: %10\n"
        "待同步变更: %11\n"
        "已同步项目: %12\n"
    )
        .arg(d.value(QStringLiteral("sync_target")).toString())
        .arg(d.value(QStringLiteral("data_dir")).toString())
        .arg(dbMb, 0, 'f', 2)
        .arg(d.value(QStringLiteral("notes")).toInt())
        .arg(d.value(QStringLiteral("folders")).toInt())
        .arg(d.value(QStringLiteral("tags")).toInt())
        .arg(d.value(QStringLiteral("resources")).toInt())
        .arg(d.value(QStringLiteral("revisions")).toInt())
        .arg(d.value(QStringLiteral("trashed_notes")).toInt())
        .arg(d.value(QStringLiteral("conflicts")).toInt())
        .arg(d.value(QStringLiteral("pending_changes")).toInt())
        .arg(d.value(QStringLiteral("synced_items")).toInt());
    m_summary->setPlainText(text);
}
