#include "HistoryDialog.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>

#include "core/I18n.h"
#include "core/JotClient.h"

HistoryDialog::HistoryDialog(JotClient *client, const QString &noteId, QWidget *parent)
    : QDialog(parent), m_client(client), m_noteId(noteId) {
    setWindowTitle(L("笔记历史版本", "Note History"));
    resize(740, 480);

    auto *root = new QVBoxLayout(this);
    auto *splitter = new QSplitter(Qt::Horizontal, this);

    m_list = new QListWidget(splitter);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int) { showSelectedRevision(); });

    m_preview = new QPlainTextEdit(splitter);
    m_preview->setReadOnly(true);

    splitter->addWidget(m_list);
    splitter->addWidget(m_preview);
    splitter->setSizes({230, 500});
    root->addWidget(splitter, 1);

    auto *btns = new QHBoxLayout();
    auto *snapBtn = new QPushButton(L("保存当前快照", "Create snapshot"), this);
    connect(snapBtn, &QPushButton::clicked, this, [this]() {
        const JotResult r = m_client->call(QStringLiteral("create_revision_snapshot"), {{QStringLiteral("note_id"), m_noteId}});
        if (!r.ok) QMessageBox::warning(this, L("错误", "Error"), r.error);
        else reload();
    });

    auto *restoreBtn = new QPushButton(L("恢复此版本", "Restore selected"), this);
    restoreBtn->setProperty("primary", true);
    connect(restoreBtn, &QPushButton::clicked, this, [this]() {
        auto *item = m_list->currentItem();
        if (!item) return;
        const QString revId = item->data(Qt::UserRole).toString();
        const JotResult r = m_client->call(QStringLiteral("restore_revision"), {{QStringLiteral("revision_id"), revId}});
        if (!r.ok) {
            QMessageBox::warning(this, L("错误", "Error"), r.error);
        } else {
            emit revisionRestored();
            accept();
        }
    });

    auto *closeBtn = new QPushButton(L("关闭", "Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);

    btns->addWidget(snapBtn);
    btns->addStretch();
    btns->addWidget(restoreBtn);
    btns->addWidget(closeBtn);
    root->addLayout(btns);

    reload();
}

void HistoryDialog::reload() {
    m_list->clear();
    m_preview->clear();
    const JotResult res = m_client->call(QStringLiteral("list_revisions"), {{QStringLiteral("note_id"), m_noteId}});
    if (!res.ok) return;
    for (const QJsonValue &v : res.value.toArray()) {
        const QJsonObject o = v.toObject();
        const QString id = o.value(QStringLiteral("id")).toString();
        const qint64 ts = o.value(QStringLiteral("created_time")).toInteger();
        const QString label = QDateTime::fromMSecsSinceEpoch(ts).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        auto *item = new QListWidgetItem(label, m_list);
        item->setData(Qt::UserRole, id);
    }
    if (m_list->count() > 0) {
        m_list->setCurrentRow(0);
    }
}

void HistoryDialog::showSelectedRevision() {
    auto *item = m_list->currentItem();
    if (!item) return;
    const QString revId = item->data(Qt::UserRole).toString();
    const JotResult res = m_client->call(QStringLiteral("get_revision"), {{QStringLiteral("revision_id"), revId}});
    if (!res.ok || res.value.isNull()) return;
    const QJsonObject o = res.value.toObject();
    m_preview->setPlainText(o.value(QStringLiteral("title")).toString() + QStringLiteral("\n\n") +
                            o.value(QStringLiteral("body")).toString());
}
