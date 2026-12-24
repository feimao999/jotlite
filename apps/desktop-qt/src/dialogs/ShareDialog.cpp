#include "ShareDialog.h"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/I18n.h"
#include "core/JotClient.h"

ShareDialog::ShareDialog(JotClient *client, const QString &noteId, const QString &noteTitle, QWidget *parent)
    : QDialog(parent), m_client(client), m_noteId(noteId) {
    setWindowTitle(L("公开分享笔记", "Publish / Share Note"));
    resize(560, 360);

    auto *root = new QVBoxLayout(this);
    root->addWidget(new QLabel(L("当前笔记：", "Note: ") + noteTitle, this));

    auto *createRow = new QHBoxLayout();
    m_expiryCombo = new QComboBox(this);
    m_expiryCombo->addItem(L("永久有效", "Never expires"), 0);
    m_expiryCombo->addItem(L("24 小时", "24 hours"), 86400);
    m_expiryCombo->addItem(L("7 天", "7 days"), 86400 * 7);
    m_expiryCombo->addItem(L("30 天", "30 days"), 86400 * 30);

    auto *publishBtn = new QPushButton(L("生成公开链接", "Create share link"), this);
    publishBtn->setProperty("primary", true);
    connect(publishBtn, &QPushButton::clicked, this, [this]() {
        QJsonObject params{{QStringLiteral("note_id"), m_noteId}};
        const qint64 secs = m_expiryCombo->currentData().toLongLong();
        if (secs > 0) params.insert(QStringLiteral("expires_in_secs"), secs);
        m_statusLabel->setText(L("正在发布…", "Publishing…"));
        m_client->callAsync(QStringLiteral("share_note"), params, [this](const JotResult &r) {
            if (!r.ok) {
                m_statusLabel->setText(r.error);
            } else {
                const QString url = r.value.toObject().value(QStringLiteral("url")).toString();
                if (!url.isEmpty()) QApplication::clipboard()->setText(url);
                m_statusLabel->setText(L("已发布并复制链接：", "Published & copied: ") + url);
                reload();
            }
        });
    });

    createRow->addWidget(m_expiryCombo);
    createRow->addWidget(publishBtn);
    createRow->addStretch();
    root->addLayout(createRow);

    m_list = new QListWidget(this);
    root->addWidget(m_list, 1);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setWordWrap(true);
    root->addWidget(m_statusLabel);

    auto *btns = new QHBoxLayout();
    auto *copyBtn = new QPushButton(L("复制链接", "Copy link"), this);
    connect(copyBtn, &QPushButton::clicked, this, [this]() {
        if (auto *item = m_list->currentItem()) {
            QApplication::clipboard()->setText(item->data(Qt::UserRole + 1).toString());
            m_statusLabel->setText(L("已复制到剪贴板", "Copied to clipboard"));
        }
    });
    auto *revokeBtn = new QPushButton(L("撤销分享", "Revoke"), this);
    revokeBtn->setProperty("danger", true);
    connect(revokeBtn, &QPushButton::clicked, this, [this]() {
        auto *item = m_list->currentItem();
        if (!item) return;
        const QString shareId = item->data(Qt::UserRole).toString();
        m_client->callAsync(QStringLiteral("unshare_note"), {{QStringLiteral("share_id"), shareId}}, [this](const JotResult &r) {
            if (!r.ok) m_statusLabel->setText(r.error);
            else reload();
        });
    });
    auto *closeBtn = new QPushButton(L("关闭", "Close"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    btns->addWidget(copyBtn);
    btns->addWidget(revokeBtn);
    btns->addStretch();
    btns->addWidget(closeBtn);
    root->addLayout(btns);

    reload();
}

void ShareDialog::reload() {
    m_list->clear();
    m_client->callAsync(QStringLiteral("list_note_shares"), {{QStringLiteral("note_id"), m_noteId}}, [this](const JotResult &r) {
        if (!r.ok) {
            m_statusLabel->setText(r.error);
            return;
        }
        m_list->clear();
        for (const QJsonValue &v : r.value.toArray()) {
            const QJsonObject o = v.toObject();
            const QString id = o.value(QStringLiteral("id")).toString();
            const QString url = o.value(QStringLiteral("url")).toString();
            auto *item = new QListWidgetItem(url.isEmpty() ? id : url, m_list);
            item->setData(Qt::UserRole, id);
            item->setData(Qt::UserRole + 1, url);
        }
    });
}
