#include "InfoDialog.h"

#include <QCoreApplication>
#include <QHBoxLayout>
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

void InfoDialog::showSearchHelp(QWidget *parent, std::function<void(const QString &)> onApplySyntax) {
    QDialog dlg(parent);
    dlg.setWindowTitle(L("搜索语法与快捷筛选说明", "Search Syntax & Quick Filters"));
    dlg.resize(660, 520);

    auto *root = new QVBoxLayout(&dlg);
    root->setSpacing(10);

    auto *intro = new QLabel(
        L("快捷用法：在左上角搜索框中输入 <b>/</b>（或按 <b>Ctrl+Space</b>、点击搜索框内漏斗图标）即可直接召唤快捷筛选菜单，点一下就能插入语法或直接选择笔记本/标签！"
          "<br>你也可以手动组合以下过滤指令（双击下方任意一行可直接填入搜索框）：",
          "Quick tip: Type <b>/</b> (or press <b>Ctrl+Space</b> / click the filter icon) in the search box to summon interactive filter templates and pick notebooks/tags with one click. Double-click any row below to insert it:"),
        &dlg
    );
    intro->setWordWrap(true);
    root->addWidget(intro);

    struct HelpRow {
        QString example;
        QString insertToken;
        QString desc;
    };
    const QList<HelpRow> rows = {
        {QStringLiteral("notebook:工作笔记"), QStringLiteral("notebook:"),
         L("只在指定笔记本及其子笔记本中搜索（支持层级如 notebook:工作/周报，有空格加引号如 notebook:\"项目 A\"）",
           "Search inside notebook and sub-notebooks (supports parent/child paths)")},
        {QStringLiteral("tag:重要"), QStringLiteral("tag:"),
         L("筛选带有指定标签的笔记；tag:* 匹配任意有标签的笔记，-tag:* 匹配无标签笔记",
           "Filter by tag (tag:* any tag, -tag:* untagged)")},
        {QStringLiteral("type:todo iscompleted:0"), QStringLiteral("type:todo iscompleted:0 "),
         L("只看所有未完成的待办事项（iscompleted:1 为已完成待办，type:note 为普通笔记）",
           "Filter uncompleted to-dos (iscompleted:1 completed, type:note plain notes)")},
        {QStringLiteral("title:会议纪要"), QStringLiteral("title:"),
         L("只在笔记标题中匹配关键词", "Match in note title only")},
        {QStringLiteral("body:项目计划"), QStringLiteral("body:"),
         L("只在笔记正文中匹配关键词", "Match in note body only")},
        {QStringLiteral("has:image"), QStringLiteral("has:image "),
         L("筛选包含图片附件的笔记（还支持 has:file / has:pdf / has:audio / has:video）",
           "Notes with image/file/pdf/audio/video attachments")},
        {QStringLiteral("-排除词"), QStringLiteral("-"),
         L("在任意关键词或指令前加减号即可排除，如：周报 -草稿、-notebook:归档",
           "Prefix with - to exclude words or filters")},
        {QStringLiteral("\"完整短语\""), QStringLiteral("\"\""),
         L("用双引号包裹包含空格的精确短语，如：\"project plan\"",
           "Exact phrase match with double quotes")},
        {QStringLiteral("updated:day-7"), QStringLiteral("updated:day-7 "),
         L("筛选最近 7 天修改过的笔记（支持 today / day-N / week-N / month-N / year-N 或 YYYYMMDD，也支持 created:）",
           "Updated since relative date or YYYYMMDD (also created:)")},
        {QStringLiteral("any:1 词A 词B"), QStringLiteral("any:1 "),
         L("默认多个条件为「并且 (AND)」，加上 any:1 后变为「或者 (OR)」",
           "Match ANY positive filter/keyword (OR logic)")},
    };

    auto *table = new QTableWidget(rows.size(), 2, &dlg);
    table->setHorizontalHeaderLabels({L("语法示例", "Syntax Example"), L("说明", "Description")});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setWordWrap(true);
    for (int i = 0; i < rows.size(); ++i) {
        auto *ex = new QTableWidgetItem(rows[i].example);
        ex->setFont(QFont(QStringLiteral("Consolas"), 10));
        ex->setData(Qt::UserRole, rows[i].insertToken);
        table->setItem(i, 0, ex);
        table->setItem(i, 1, new QTableWidgetItem(rows[i].desc));
    }
    table->resizeRowsToContents();
    if (rows.size() > 0) table->selectRow(0);
    root->addWidget(table, 1);

    auto applySelectedRow = [&]() {
        const int r = table->currentRow();
        if (r >= 0 && r < rows.size() && onApplySyntax) {
            onApplySyntax(rows[r].insertToken);
            dlg.accept();
        }
    };
    QObject::connect(table, &QTableWidget::cellDoubleClicked, &dlg, [&](int, int) {
        applySelectedRow();
    });

    auto *tip = new QLabel(
        L("组合示例：notebook:工作笔记 tag:重要 has:image   或   type:todo iscompleted:0 -草稿",
          "Examples: notebook:Work tag:important has:image   or   type:todo iscompleted:0"),
        &dlg
    );
    tip->setTextInteractionFlags(Qt::TextSelectableByMouse);
    tip->setStyleSheet(QStringLiteral("font-family: Consolas, monospace; font-size: 11.5px; padding: 4px;"));
    root->addWidget(tip);

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    if (onApplySyntax) {
        auto *insertBtn = new QPushButton(L("填入搜索框", "Insert into Search"), &dlg);
        insertBtn->setProperty("primary", true);
        QObject::connect(insertBtn, &QPushButton::clicked, &dlg, applySelectedRow);
        btnRow->addWidget(insertBtn);
    }
    auto *closeBtn = new QPushButton(L("关闭", "Close"), &dlg);
    QObject::connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);
    dlg.exec();
}

void InfoDialog::showAbout(QWidget *parent) {
    const QString ver = QCoreApplication::applicationVersion().isEmpty()
        ? QStringLiteral("0.3.13")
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
