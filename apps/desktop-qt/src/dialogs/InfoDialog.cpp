#include "InfoDialog.h"

#include <QCoreApplication>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include "core/I18n.h"
#include "core/KeymapManager.h"

void InfoDialog::showShortcuts(const KeymapManager &keymap, QWidget *parent) {
    QDialog dlg(parent);
    dlg.setWindowTitle(L("键盘快捷键", "Keyboard Shortcuts"));
    dlg.resize(480, 440);

    auto *root = new QVBoxLayout(&dlg);
    const auto entries = KeymapManager::defaults();
    auto *table = new QTableWidget(entries.size(), 2, &dlg);
    table->setHorizontalHeaderLabels({L("功能", "Action"), L("快捷键", "Shortcut")});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);

    for (int i = 0; i < entries.size(); ++i) {
        const auto &e = entries[i];
        table->setItem(i, 0, new QTableWidgetItem(I18n::instance().isEnglish() ? e.labelEn : e.labelZh));
        table->setItem(i, 1, new QTableWidgetItem(keymap.acceleratorFor(e.id)));
    }
    root->addWidget(table, 1);

    auto *closeBtn = new QPushButton(L("关闭", "Close"), &dlg);
    QObject::connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    root->addWidget(closeBtn, 0, Qt::AlignRight);
    dlg.exec();
}

void InfoDialog::showAbout(QWidget *parent) {
    const QString ver = QCoreApplication::applicationVersion().isEmpty()
        ? QStringLiteral("0.3.10")
        : QCoreApplication::applicationVersion();
    QMessageBox::about(
        parent,
        L("关于 JotLite", "About JotLite"),
        L("<h3>JotLite Native v%1</h3>"
          "<p>极低内存原生跨平台 Markdown 笔记软件（Qt 6 Widgets + Rust 核心，零 WebView）。</p>"
          "<p>SQLite FTS5 全文搜索 · 端到端加密 · JotLite Server &amp; WebDAV 同步 · "
          "Markdown &amp; 富文本双编辑模式 · 10 种导入 / 7 种导出。</p>",
          "<h3>JotLite Native v%1</h3>"
          "<p>Ultra-lightweight native cross-platform Markdown note app (Qt 6 Widgets + Rust core, zero WebView).</p>")
            .arg(ver)
    );
}
