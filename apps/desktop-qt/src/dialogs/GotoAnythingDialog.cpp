#include "GotoAnythingDialog.h"

#include <QEvent>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QPair>
#include <QVBoxLayout>

#include "core/I18n.h"
#include "core/IconProvider.h"
#include "core/JotClient.h"

namespace {
constexpr int kRoleKind = Qt::UserRole + 1;
constexpr int kRoleId = Qt::UserRole + 2;
constexpr int kRoleLabel = Qt::UserRole + 3;

QHash<QString, QString> buildFolderPathsMap(const QJsonArray &folders) {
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
}

GotoAnythingDialog::GotoAnythingDialog(
    JotClient *client,
    const QJsonArray &folders,
    const QJsonArray &tags,
    const ThemePalette &palette,
    QWidget *parent
)
    : QDialog(parent), m_client(client), m_folders(folders), m_tags(tags), m_palette(palette) {
    setWindowTitle(L("快速跳转 (Goto Anything)", "Goto Anything"));
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    setModal(true);
    resize(560, 400);

    // Pre-fetch recent 150 note titles for zero-latency empty-query display;
    // any typed query uses full SQLite FTS5 search with no 1500-note cap!
    if (m_client && m_client->isOpen()) {
        const JotResult r = m_client->call(QStringLiteral("list_notes"), {
            {QStringLiteral("sort"), QStringLiteral("updated_desc")},
            {QStringLiteral("limit"), 150},
        });
        if (r.ok) {
            m_allNotes = r.value.toArray();
        }
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 10);
    root->setSpacing(8);

    setStyleSheet(QStringLiteral(
        "QDialog { background: %1; border: 1px solid %2; border-radius: 6px; }"
        "QLineEdit { background: %3; color: %4; border: 1px solid %5; border-radius: 4px; padding: 7px 10px; font-size: 14px; }"
        "QListWidget { background: %1; color: %4; border: none; outline: none; font-size: 13px; }"
        "QListWidget::item { padding: 6px 10px; border-radius: 4px; }"
        "QListWidget::item:selected { background: %6; color: %4; }"
    ).arg(palette.bg, palette.border, palette.bgInput, palette.fg, palette.accent, palette.bgSelected));

    m_input = new QLineEdit(this);
    m_input->setPlaceholderText(L("输入关键词跳转笔记，# 笔记本，@ 标签…", "Search notes, #notebooks, @tags…"));
    m_input->installEventFilter(this);
    root->addWidget(m_input);

    m_list = new QListWidget(this);
    m_list->setIconSize(QSize(14, 14));
    m_list->setFocusPolicy(Qt::NoFocus);
    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem *) { acceptCurrent(); });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *) { acceptCurrent(); });
    root->addWidget(m_list, 1);

    auto *hint = new QLabel(
        L("↑↓ 选择  ·  Enter 跳转  ·  # 搜索笔记本  ·  @ 搜索标签  ·  Esc 关闭",
          "↑↓ Navigate  ·  Enter Open  ·  # Notebooks  ·  @ Tags  ·  Esc Close"),
        this
    );
    hint->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; padding: 0 2px;").arg(palette.fgMuted));
    root->addWidget(hint);

    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(80);
    connect(m_debounce, &QTimer::timeout, this, &GotoAnythingDialog::refreshResults);
    connect(m_input, &QLineEdit::textChanged, this, [this]() { m_debounce->start(); });

    refreshResults();
    m_input->setFocus();
}

bool GotoAnythingDialog::eventFilter(QObject *obj, QEvent *event) {
    if (obj == m_input && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (ke->key() == Qt::Key_Down) {
            const int cur = m_list->currentRow();
            if (cur + 1 < m_list->count()) m_list->setCurrentRow(cur + 1);
            return true;
        }
        if (ke->key() == Qt::Key_Up) {
            const int cur = m_list->currentRow();
            if (cur > 0) m_list->setCurrentRow(cur - 1);
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            acceptCurrent();
            return true;
        }
        if (ke->key() == Qt::Key_Escape) {
            reject();
            return true;
        }
    }
    return QDialog::eventFilter(obj, event);
}

void GotoAnythingDialog::refreshResults() {
    m_list->clear();
    const QString raw = m_input->text().trimmed();
    const QColor ic(m_palette.fgMuted);

    auto addItem = [this, ic](TargetKind kind, const QString &id, const QString &label,
                              const QString &display, const QString &iconName) {
        auto *item = new QListWidgetItem(IconProvider::icon(iconName, ic, 14), display, m_list);
        item->setData(kRoleKind, static_cast<int>(kind));
        item->setData(kRoleId, id);
        item->setData(kRoleLabel, label);
    };

    const auto folderPaths = buildFolderPathsMap(m_folders);

    // #notebook search
    if (raw.startsWith(QLatin1Char('#'))) {
        const QString q = raw.mid(1).trimmed().toLower();
        for (const QJsonValue &v : m_folders) {
            const QJsonObject f = v.toObject();
            const QString fid = f.value(QStringLiteral("id")).toString();
            const QString title = f.value(QStringLiteral("title")).toString();
            const QString fullPath = folderPaths.value(fid, title);
            if (!q.isEmpty() && !fullPath.toLower().contains(q)) continue;
            const int cnt = f.value(QStringLiteral("note_count")).toInt();
            addItem(Folder, fid, title,
                    QStringLiteral("%1  (%2)").arg(fullPath).arg(cnt), QStringLiteral("book"));
        }
    } else if (raw.startsWith(QLatin1Char('@'))) {
        // @tag search
        const QString q = raw.mid(1).trimmed().toLower();
        for (const QJsonValue &v : m_tags) {
            const QJsonObject t = v.toObject();
            const QString title = t.value(QStringLiteral("title")).toString();
            if (!q.isEmpty() && !title.toLower().contains(q)) continue;
            const int cnt = t.value(QStringLiteral("note_count")).toInt();
            addItem(Tag, t.value(QStringLiteral("id")).toString(), title,
                    QStringLiteral("@%1  (%2)").arg(title).arg(cnt), QStringLiteral("tag"));
        }
    } else {
        // Note search: prioritize title matches, then supplement with FTS body hits
        QSet<QString> seen;
        const QString q = raw.toLower();
        int added = 0;
        for (const QJsonValue &v : m_allNotes) {
            const QJsonObject n = v.toObject();
            const QString id = n.value(QStringLiteral("id")).toString();
            QString title = n.value(QStringLiteral("title")).toString().trimmed();
            if (title.isEmpty()) title = L("无标题", "Untitled");
            const QString nbPath = folderPaths.value(n.value(QStringLiteral("parent_id")).toString());
            if (!q.isEmpty() && !title.toLower().contains(q) && !nbPath.toLower().contains(q)) continue;
            seen.insert(id);
            const bool isTodo = n.value(QStringLiteral("is_todo")).toBool();
            const QString disp = nbPath.isEmpty() ? title : QStringLiteral("%1   [%2]").arg(title, nbPath);
            addItem(Note, id, title, disp, isTodo ? QStringLiteral("todo-list") : QStringLiteral("all-notes"));
            if (++added >= 50) break;
        }
        if (!q.isEmpty() && added < 80 && m_client && m_client->isOpen()) {
            const JotResult sr = m_client->call(QStringLiteral("search"), {
                {QStringLiteral("query"), raw},
                {QStringLiteral("limit"), 80},
            });
            if (sr.ok) {
                for (const QJsonValue &v : sr.value.toArray()) {
                    const QJsonObject o = v.toObject();
                    const QString id = o.value(QStringLiteral("note_id")).toString();
                    if (id.isEmpty() || seen.contains(id)) continue;
                    seen.insert(id);
                    QString title = o.value(QStringLiteral("title")).toString().trimmed();
                    if (title.isEmpty()) title = L("无标题", "Untitled");
                    const QString nbPath = folderPaths.value(o.value(QStringLiteral("parent_id")).toString());
                    const QString disp = nbPath.isEmpty() ? title : QStringLiteral("%1   [%2]").arg(title, nbPath);
                    addItem(Note, id, title, disp, QStringLiteral("all-notes"));
                    if (++added >= 80) break;
                }
            }
        }
    }

    if (m_list->count() > 0) {
        m_list->setCurrentRow(0);
    }
}

void GotoAnythingDialog::acceptCurrent() {
    QListWidgetItem *item = m_list->currentItem();
    if (!item) return;
    m_kind = static_cast<TargetKind>(item->data(kRoleKind).toInt());
    m_selectedId = item->data(kRoleId).toString();
    m_selectedLabel = item->data(kRoleLabel).toString();
    accept();
}
