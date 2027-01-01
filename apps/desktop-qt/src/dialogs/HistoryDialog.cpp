#include "HistoryDialog.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QMessageBox>
#include <QSplitter>
#include <QVBoxLayout>
#include <QVector>
#include <algorithm>

#include "core/I18n.h"
#include "core/JotClient.h"

HistoryDialog::HistoryDialog(JotClient *client, const QString &noteId, QWidget *parent)
    : QDialog(parent), m_client(client), m_noteId(noteId) {
    setWindowTitle(L("笔记历史版本", "Note History"));
    resize(840, 540);

    const JotResult curNote = m_client->call(QStringLiteral("get_note"), {{QStringLiteral("id"), m_noteId}});
    if (curNote.ok && curNote.value.isObject()) {
        const QJsonObject n = curNote.value.toObject();
        m_currentTitle = n.value(QStringLiteral("title")).toString();
        m_currentBody = n.value(QStringLiteral("body")).toString();
    }

    auto *root = new QVBoxLayout(this);
    auto *splitter = new QSplitter(Qt::Horizontal, this);

    m_list = new QListWidget(splitter);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int) { showSelectedRevision(); });

    auto *rightPane = new QWidget(splitter);
    auto *rightLay = new QVBoxLayout(rightPane);
    rightLay->setContentsMargins(0, 0, 0, 0);
    rightLay->setSpacing(6);

    auto *modeRow = new QHBoxLayout();
    m_diffBtn = new QPushButton(L("差异对比 (Diff)", "Compare Diff"), rightPane);
    m_diffBtn->setCheckable(true);
    m_diffBtn->setChecked(true);
    m_rawBtn = new QPushButton(L("该版本原文", "Revision Text"), rightPane);
    m_rawBtn->setCheckable(true);
    connect(m_diffBtn, &QPushButton::clicked, this, [this]() {
        m_diffMode = true;
        m_diffBtn->setChecked(true);
        m_rawBtn->setChecked(false);
        showSelectedRevision();
    });
    connect(m_rawBtn, &QPushButton::clicked, this, [this]() {
        m_diffMode = false;
        m_diffBtn->setChecked(false);
        m_rawBtn->setChecked(true);
        showSelectedRevision();
    });

    m_legendLabel = new QLabel(
        L("<span style='background:#fde8e8;color:#9b1c1c;padding:1px 5px;'>- 历史旧行</span> "
          "<span style='background:#def7ec;color:#03543f;padding:1px 5px;'>+ 当前新行</span>",
          "<span style='background:#fde8e8;color:#9b1c1c;padding:1px 5px;'>- Old revision</span> "
          "<span style='background:#def7ec;color:#03543f;padding:1px 5px;'>+ Current note</span>"),
        rightPane
    );
    modeRow->addWidget(m_diffBtn);
    modeRow->addWidget(m_rawBtn);
    modeRow->addSpacing(10);
    modeRow->addWidget(m_legendLabel);
    modeRow->addStretch();
    rightLay->addLayout(modeRow);

    m_preview = new QTextBrowser(rightPane);
    m_preview->setOpenExternalLinks(false);
    m_preview->setFont(QFont(QStringLiteral("Consolas"), 10));
    rightLay->addWidget(m_preview, 1);

    splitter->addWidget(m_list);
    splitter->addWidget(rightPane);
    splitter->setSizes({220, 600});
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
    m_legendLabel->setVisible(m_diffMode);
    auto *item = m_list->currentItem();
    if (!item) return;
    const QString revId = item->data(Qt::UserRole).toString();
    const JotResult res = m_client->call(QStringLiteral("get_revision"), {{QStringLiteral("revision_id"), revId}});
    if (!res.ok || res.value.isNull()) return;
    const QJsonObject o = res.value.toObject();
    const QString revTitle = o.value(QStringLiteral("title")).toString();
    const QString revBody = o.value(QStringLiteral("body")).toString();
    const QString revFull = revTitle + QStringLiteral("\n\n") + revBody;

    if (!m_diffMode) {
        m_preview->setPlainText(revFull);
        return;
    }

    const QString curFull = m_currentTitle + QStringLiteral("\n\n") + m_currentBody;
    m_preview->setHtml(buildDiffHtml(revFull, curFull));
}

QString HistoryDialog::buildDiffHtml(const QString &oldText, const QString &newText) const {
    return buildLineDiffHtml(
        oldText,
        newText,
        L("该历史版本与当前笔记内容完全一致。", "This revision is identical to the current note.")
    );
}

QString HistoryDialog::buildLineDiffHtml(
    const QString &oldText,
    const QString &newText,
    const QString &identicalMsg
) {
    const QStringList a = oldText.split(QLatin1Char('\n'));
    const QStringList b = newText.split(QLatin1Char('\n'));

    // Trim common prefix & suffix for O(D^2) speed even on long notes
    int prefix = 0;
    const int minLen = qMin(a.size(), b.size());
    while (prefix < minLen && a[prefix] == b[prefix]) {
        ++prefix;
    }
    int suffix = 0;
    while (suffix < (minLen - prefix) && a[a.size() - 1 - suffix] == b[b.size() - 1 - suffix]) {
        ++suffix;
    }

    const int n = a.size() - prefix - suffix;
    const int m = b.size() - prefix - suffix;

    struct DiffLine {
        char kind; // ' ', '-', '+'
        QString text;
    };
    QVector<DiffLine> out;
    out.reserve(a.size() + b.size());

    for (int i = 0; i < prefix; ++i) {
        out.append({' ', a[i]});
    }

    if (n == 0) {
        for (int j = 0; j < m; ++j) out.append({'+', b[prefix + j]});
    } else if (m == 0) {
        for (int i = 0; i < n; ++i) out.append({'-', a[prefix + i]});
    } else if (n * m <= 250000) {
        // Exact LCS DP on the changed middle region
        QVector<int> dp((n + 1) * (m + 1), 0);
        auto at = [&](int i, int j) -> int & { return dp[i * (m + 1) + j]; };
        for (int i = n - 1; i >= 0; --i) {
            for (int j = m - 1; j >= 0; --j) {
                if (a[prefix + i] == b[prefix + j]) {
                    at(i, j) = at(i + 1, j + 1) + 1;
                } else {
                    at(i, j) = qMax(at(i + 1, j), at(i, j + 1));
                }
            }
        }
        int i = 0, j = 0;
        while (i < n && j < m) {
            if (a[prefix + i] == b[prefix + j]) {
                out.append({' ', a[prefix + i]});
                ++i;
                ++j;
            } else if (at(i + 1, j) >= at(i, j + 1)) {
                out.append({'-', a[prefix + i]});
                ++i;
            } else {
                out.append({'+', b[prefix + j]});
                ++j;
            }
        }
        while (i < n) out.append({'-', a[prefix + i++]});
        while (j < m) out.append({'+', b[prefix + j++]});
    } else {
        // Fallback for giant diffs (>500x500 changed lines)
        for (int i = 0; i < n; ++i) out.append({'-', a[prefix + i]});
        for (int j = 0; j < m; ++j) out.append({'+', b[prefix + j]});
    }

    for (int i = a.size() - suffix; i < a.size(); ++i) {
        out.append({' ', a[i]});
    }

    int addedCnt = 0, removedCnt = 0;
    for (const auto &dl : out) {
        if (dl.kind == '+') ++addedCnt;
        else if (dl.kind == '-') ++removedCnt;
    }

    QString html;
    html.reserve(out.size() * 64 + 256);
    html += QStringLiteral("<html><body style=\"font-family:'Cascadia Mono','Consolas',monospace;font-size:12.5px;margin:6px;\">");
    if (addedCnt == 0 && removedCnt == 0) {
        const QString msg = identicalMsg.isEmpty()
            ? L("两份内容完全一致。", "Both versions are identical.")
            : identicalMsg;
        html += QStringLiteral("<div style=\"color:#6b7280;margin-bottom:8px;font-family:'Microsoft YaHei',sans-serif;\">%1</div>")
                    .arg(msg.toHtmlEscaped());
    } else {
        html += QStringLiteral("<div style=\"color:#4b5563;margin-bottom:8px;font-family:'Microsoft YaHei',sans-serif;\">%1</div>")
                    .arg(L("共 %1 行变动：新增 %2 行，删除 %3 行", "%1 changed lines: +%2 / -%3")
                             .arg(addedCnt + removedCnt)
                             .arg(addedCnt)
                             .arg(removedCnt));
    }

    html += QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"2\" style=\"border-collapse:collapse;\">");
    for (const auto &dl : out) {
        QString bg = QStringLiteral("transparent");
        QString fg = QStringLiteral("#374151");
        QString prefixCh = QStringLiteral("&nbsp;");
        if (dl.kind == '-') {
            bg = QStringLiteral("#fde8e8");
            fg = QStringLiteral("#9b1c1c");
            prefixCh = QStringLiteral("-");
        } else if (dl.kind == '+') {
            bg = QStringLiteral("#def7ec");
            fg = QStringLiteral("#03543f");
            prefixCh = QStringLiteral("+");
        }
        const QString esc = dl.text.isEmpty() ? QStringLiteral("&nbsp;") : dl.text.toHtmlEscaped();
        html += QStringLiteral("<tr><td width=\"18\" bgcolor=\"%1\" style=\"color:%2;font-weight:700;padding:1px 4px;\">%3</td>"
                               "<td bgcolor=\"%1\" style=\"color:%2;white-space:pre-wrap;padding:1px 6px;\">%4</td></tr>")
                    .arg(bg, fg, prefixCh, esc);
    }
    html += QStringLiteral("</table></body></html>");
    return html;
}
