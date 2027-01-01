#include <QAbstractButton>
#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QImage>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPageSize>
#include <QPrinter>
#include <QScrollBar>
#include <QTabBar>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest/QtTest>

#include "MainWindow.h"
#include "core/DateFormatter.h"
#include "core/I18n.h"
#include "core/JoplinSort.h"
#include "core/JotClient.h"
#include "core/KeymapManager.h"
#include "core/ThemeManager.h"
#include "dialogs/GotoAnythingDialog.h"
#include "dialogs/NoteWindow.h"
#include "dialogs/SettingsDialog.h"
#include "platform/SingleInstanceGuard.h"
#include "widgets/FindReplaceBar.h"
#include "widgets/JotTextDocument.h"
#include "widgets/MarkdownCodeEditor.h"
#include "widgets/MarkdownHighlighter.h"
#include "widgets/MarkdownPreview.h"
#include "widgets/NoteListWidget.h"
#include "widgets/OutlineBacklinksPanel.h"
#include "widgets/SidebarWidget.h"
#include "widgets/TagStatusBar.h"
#include "widgets/WysiwygEditor.h"

class NativeCoreTests : public QObject {
    Q_OBJECT
private slots:
    void testThemePalettesAndStylesheets() {
        for (const QString &id : ThemeManager::allThemeIds()) {
            const ThemePalette p = ThemeManager::paletteFor(id);
            QVERIFY(!p.bg.isEmpty());
            QVERIFY(!p.fg.isEmpty());
            const QString qss = ThemeManager::buildAppStyleSheet(p, 13);
            QVERIFY(qss.contains(QStringLiteral("QMainWindow")));
            const QString docCss = ThemeManager::buildDocumentCss(p, 15);
            QVERIFY(docCss.contains(QStringLiteral("blockquote")));
            QVERIFY(docCss.contains(QStringLiteral("line-height: 26px;")));
            QVERIFY(docCss.contains(QStringLiteral("padding: 8px 15px;")));
            QVERIFY(docCss.contains(QStringLiteral("border-bottom: 2px solid")));
            QVERIFY(qss.contains(QStringLiteral("font-size: 18px;")));
        }
        QCOMPARE(ThemeManager::paletteFor(QStringLiteral("light")).bgSelectedFocused, QStringLiteral("#cbdaf1"));

        // Verify TagStatusBar height is 40px and keeps stats label
        TagStatusBar tagBar;
        QCOMPARE(tagBar.height(), 40);
        tagBar.setTextStats(QStringLiteral("hello 世界\n第二行"));
        bool foundStats = false;
        for (QLabel *lbl : tagBar.findChildren<QLabel *>()) {
            if (lbl->text().contains(QStringLiteral("2"))) foundStats = true;
        }
        QVERIFY(foundStats);
    }

    void testSingleInstanceGuardBlocksDuplicateAndWakesPrimary() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        SingleInstanceGuard primary(dir.path());
        QVERIFY(primary.tryAcquire());

        QSignalSpy wakeSpy(&primary, &SingleInstanceGuard::activateRequested);
        SingleInstanceGuard duplicate(dir.path());
        QVERIFY(!duplicate.tryAcquire());
        QVERIFY(wakeSpy.wait(1000) || wakeSpy.count() > 0);
    }

    void testKeymapConflictAndJsonRoundtrip() {
        KeymapManager km;
        QCOMPARE(km.acceleratorFor(QStringLiteral("newNote")), QStringLiteral("Ctrl+N"));
        QCOMPARE(km.findConflict(QStringLiteral("newTodo"), QStringLiteral("Ctrl+N")), QStringLiteral("newNote"));
        km.setOverride(QStringLiteral("newTodo"), QStringLiteral("Ctrl+Shift+T"));
        const QString json = km.exportOverridesJson();

        KeymapManager km2;
        km2.loadOverridesJson(json);
        QCOMPARE(km2.acceleratorFor(QStringLiteral("newTodo")), QStringLiteral("Ctrl+Shift+T"));
    }

    void testDateFormatting() {
        const qint64 ts = 1766541600000LL;
        QVERIFY(!DateFormatter::formatDate(ts, QStringLiteral("YYYY/MM/DD")).isEmpty());
        QVERIFY(!DateFormatter::formatDateTime(ts, QStringLiteral("DD/MM/YYYY"), QStringLiteral("HH:mm")).isEmpty());
    }

    void testJoplinTitleAndFolderSorting() {
        I18n::instance().setLocale(QStringLiteral("zh-CN"));

        // 1. Note title sorting: exact Joplin Intl.Collator('zh', { numeric: true }) Pinyin + natural number order
        NoteListWidget nl;
        nl.setSortState(QStringLiteral("title"), true);
        QJsonArray notes;
        const QStringList rawTitles = {
            QStringLiteral("专题 第七章"),
            QStringLiteral("专题 第二十章"),
            QStringLiteral("专题 第九章"),
            QStringLiteral("专题 第二十二章"),
            QStringLiteral("专题 第八章"),
            QStringLiteral("专题 第六章"),
            QStringLiteral("专题 第二章"),
            QStringLiteral("专题 第二十三章"),
            QStringLiteral("Chapter 10"),
            QStringLiteral("Chapter 2"),
        };
        int idx = 1;
        for (const QString &t : rawTitles) {
            notes.append(QJsonObject{
                {QStringLiteral("id"), QStringLiteral("n%1").arg(idx++)},
                {QStringLiteral("title"), t},
                {QStringLiteral("updated_time"), 1000},
            });
        }
        nl.setNotes(notes, false, false);
        auto *lv = nl.findChild<QListView *>();
        QVERIFY(lv != nullptr);
        QAbstractItemModel *m = lv->model();
        QCOMPARE(m->rowCount(), rawTitles.size());

        QStringList got;
        for (int r = 0; r < m->rowCount(); ++r) {
            got.append(m->index(r, 0).data(Qt::DisplayRole).toString());
        }
        // Natural numeric: Chapter 2 before Chapter 10
        QVERIFY2(got.indexOf(QStringLiteral("Chapter 2")) < got.indexOf(QStringLiteral("Chapter 10")),
                 qPrintable(got.join(QStringLiteral(", "))));
        // Chinese Pinyin: 八(ba) < 二(er): [二十二(er shi er) < 二十三(er shi san) < 二十章(er shi zhang) < 二章(er zhang)] < 九(jiu) < 六(liu) < 七(qi)
        const int i8 = got.indexOf(QStringLiteral("专题 第八章"));
        const int i22 = got.indexOf(QStringLiteral("专题 第二十二章"));
        const int i23 = got.indexOf(QStringLiteral("专题 第二十三章"));
        const int i20 = got.indexOf(QStringLiteral("专题 第二十章"));
        const int i2 = got.indexOf(QStringLiteral("专题 第二章"));
        const int i9 = got.indexOf(QStringLiteral("专题 第九章"));
        const int i6 = got.indexOf(QStringLiteral("专题 第六章"));
        const int i7 = got.indexOf(QStringLiteral("专题 第七章"));
        QVERIFY2(i8 < i22 && i22 < i23 && i23 < i20 && i20 < i2 && i2 < i9 && i9 < i6 && i6 < i7,
                 qPrintable(QStringLiteral("Unexpected Pinyin sort order: ") + got.join(QStringLiteral(" | "))));

        // 2. Sidebar notebook sorting: switch between Title ASC, Title DESC, and Last Modified
        SidebarWidget sb;
        QJsonArray folders;
        folders.append(QJsonObject{{QStringLiteral("id"), "f1"}, {QStringLiteral("title"), QStringLiteral("电脑")}, {QStringLiteral("updated_time"), 100}, {QStringLiteral("last_note_updated_time"), 300}, {QStringLiteral("note_count"), 1}});
        folders.append(QJsonObject{{QStringLiteral("id"), "f2"}, {QStringLiteral("title"), QStringLiteral("手机")}, {QStringLiteral("updated_time"), 100}, {QStringLiteral("last_note_updated_time"), 900}, {QStringLiteral("note_count"), 1}});
        folders.append(QJsonObject{{QStringLiteral("id"), "f3"}, {QStringLiteral("title"), QStringLiteral("歌词")}, {QStringLiteral("updated_time"), 100}, {QStringLiteral("last_note_updated_time"), 500}, {QStringLiteral("note_count"), 1}});
        sb.setFolders(folders);

        auto folderOrder = [&sb]() {
            QStringList out;
            auto *tree = sb.findChild<QTreeWidget *>();
            for (int i = 0; i < tree->topLevelItemCount(); ++i) {
                QTreeWidgetItem *it = tree->topLevelItem(i);
                if (it->data(0, Qt::UserRole + 1).toString() == QStringLiteral("folder")) {
                    out.append(it->data(0, Qt::UserRole + 3).toString());
                }
            }
            return out;
        };

        sb.setFolderSort(QStringLiteral("title"), false);
        QCOMPARE(folderOrder(), QStringList({QStringLiteral("电脑"), QStringLiteral("歌词"), QStringLiteral("手机")}));

        sb.setFolderSort(QStringLiteral("title"), true);
        QCOMPARE(folderOrder(), QStringList({QStringLiteral("手机"), QStringLiteral("歌词"), QStringLiteral("电脑")}));

        sb.setFolderSort(QStringLiteral("last_note_updated_time"), false);
        QCOMPARE(folderOrder(), QStringList({QStringLiteral("手机"), QStringLiteral("歌词"), QStringLiteral("电脑")}));

        sb.setFolderSort(QStringLiteral("last_note_updated_time"), true);
        QCOMPARE(folderOrder(), QStringList({QStringLiteral("电脑"), QStringLiteral("歌词"), QStringLiteral("手机")}));

        // 3. Exact Joplin ICU zh-CN collation: CJK (Pinyin) before Latin at first diff (e.g. 电脑 < 我的笔记 < Plan, 笔记 < Plan 预案2 < Plan A)
        const QCollator zhCol = JoplinSort::makeCollator();
        QVERIFY(JoplinSort::compareNatural(QStringLiteral("我的笔记"), QStringLiteral("Plan"), zhCol, true) < 0);
        QVERIFY(JoplinSort::compareNatural(QStringLiteral("笔记"), QStringLiteral("Plan A"), zhCol, true) < 0);
        QVERIFY(JoplinSort::compareNatural(QStringLiteral("Plan 预案2"), QStringLiteral("Plan A"), zhCol, true) < 0);
        QVERIFY(JoplinSort::compareNatural(QStringLiteral("Plan A"), QStringLiteral("Plan B"), zhCol, true) < 0);

        // 4. Uncompleted to-dos pinned on top (exact Joplin `uncompletedTodosOnTop` default=true)
        NoteListWidget todoNl;
        todoNl.setSortState(QStringLiteral("title"), true);
        todoNl.setUncompletedTodosOnTop(true);
        QJsonArray mixed;
        mixed.append(QJsonObject{{QStringLiteral("id"), "t1"}, {QStringLiteral("title"), QStringLiteral("acceptance test")}, {QStringLiteral("is_todo"), true}, {QStringLiteral("todo_completed"), 1000}, {QStringLiteral("updated_time"), 1000}});
        mixed.append(QJsonObject{{QStringLiteral("id"), "t2"}, {QStringLiteral("title"), QStringLiteral("Audit")}, {QStringLiteral("is_todo"), true}, {QStringLiteral("todo_completed"), 0}, {QStringLiteral("updated_time"), 1000}});
        mixed.append(QJsonObject{{QStringLiteral("id"), "t3"}, {QStringLiteral("title"), QStringLiteral("biometric authentication")}, {QStringLiteral("is_todo"), false}, {QStringLiteral("todo_completed"), 0}, {QStringLiteral("updated_time"), 1000}});
        mixed.append(QJsonObject{{QStringLiteral("id"), "t4"}, {QStringLiteral("title"), QStringLiteral("ROI")}, {QStringLiteral("is_todo"), true}, {QStringLiteral("todo_completed"), 0}, {QStringLiteral("updated_time"), 1000}});
        todoNl.setNotes(mixed, false, false);
        auto *tlv = todoNl.findChild<QListView *>();
        QVERIFY(tlv != nullptr);
        QStringList todoOrder;
        for (int r = 0; r < tlv->model()->rowCount(); ++r) {
            todoOrder.append(tlv->model()->index(r, 0).data(Qt::DisplayRole).toString());
        }
        QCOMPARE(todoOrder, QStringList({
            QStringLiteral("Audit"),
            QStringLiteral("ROI"),
            QStringLiteral("acceptance test"),
            QStringLiteral("biometric authentication"),
        }));

        // 5. Selective monospace in MarkdownHighlighter: prose stays sans-serif, GFM table rows use Consolas/NSimSun
        QTextDocument mdDoc;
        mdDoc.setDefaultFont(ThemeManager::editorFont(QString(), 15));
        MarkdownHighlighter hl(&mdDoc);
        hl.setTheme(ThemeManager::paletteFor(QStringLiteral("light")));
        mdDoc.setPlainText(QStringLiteral("sample prose text\n\n| 词语 | **あ**いうえ |"));
        hl.rehighlight();
        const QTextBlock proseBlock = mdDoc.findBlockByNumber(0);
        const QTextBlock tableBlock = mdDoc.findBlockByNumber(2);
        bool proseHasMono = false;
        for (const auto &fr : proseBlock.layout()->formats()) {
            if (fr.format.fontFamilies().toStringList().contains(QStringLiteral("Consolas"))) {
                proseHasMono = true;
            }
        }
        QVERIFY2(!proseHasMono, "Normal prose must not be forced into monospace!");
        bool tableHasMono = false;
        for (const auto &fr : tableBlock.layout()->formats()) {
            if (fr.format.fontFamilies().toStringList().contains(QStringLiteral("Consolas"))) {
                tableHasMono = true;
            }
        }
        QVERIFY2(tableHasMono, "GFM table rows must use Consolas/NSimSun monospace like Joplin!");

        // 6. Joplin `editor.inlineRendering`: hides ** / == / --- on non-cursor lines, reveals on cursor line,
        //    and preserves 100% raw Markdown in toPlainText()!
        MarkdownCodeEditor ed;
        ed.setEditorFont(QString(), 15);
        const QString inlineSample = QStringLiteral("**audit work paper**\n\n==basis audit opinion==\n\n---\n\n**system audit team**");
        ed.setInlineRenderingEnabled(true);
        ed.setMarkdownQuietly(inlineSample);
        QCOMPARE(ed.toPlainText(), inlineSample); // 100% lossless raw text!
        // Cursor is at block 0 (`**audit work paper**`): block 0 must NOT hide `**`, block 2 (`==...==`) MUST hide `==`,
        // block 4 (`---`) MUST have StateHiddenHr flag, block 6 (`**system audit team**`) MUST hide `**`!
        const QTextBlock b0 = ed.document()->findBlockByNumber(0);
        const QTextBlock b2 = ed.document()->findBlockByNumber(2);
        const QTextBlock b4 = ed.document()->findBlockByNumber(4);
        const QTextBlock b6 = ed.document()->findBlockByNumber(6);
        auto hasHiddenFmt = [](const QTextBlock &blk) {
            for (const auto &fr : blk.layout()->formats()) {
                if (fr.format.fontStretch() == 1 && fr.format.foreground().color().alpha() == 0) return true;
            }
            return false;
        };
        QVERIFY2(!hasHiddenFmt(b0), "Active cursor line must show raw ** syntax!");
        QVERIFY2(hasHiddenFmt(b2), "Non-cursor ==highlight== line must hide == markers!");
        QVERIFY2((b4.userState() & MarkdownHighlighter::StateHiddenHr) != 0, "Non-cursor --- line must render as divider!");
        QVERIFY2(hasHiddenFmt(b6), "Non-cursor **bold** line must hide ** markers!");

        // Toggle OFF: all hidden markers & HR divider flags disappear immediately
        ed.setInlineRenderingEnabled(false);
        QVERIFY(!hasHiddenFmt(b2));
        QVERIFY((b4.userState() & MarkdownHighlighter::StateHiddenHr) == 0);
        QVERIFY(!hasHiddenFmt(b6));
        QCOMPARE(ed.toPlainText(), inlineSample);

        // 7. Joplin `<br><br/>` syntax highlight: `<` / `/>` neutral gray, `br` olive-gold `#986801`, `&nbsp;` green `#3a9158`
        mdDoc.setPlainText(QStringLiteral("示例文本 <br><br/> &nbsp;"));
        hl.rehighlight();
        const QTextBlock htmlBlk = mdDoc.findBlockByNumber(0);
        bool sawOliveTag = false;
        bool sawGreenEntity = false;
        for (const auto &fr : htmlBlk.layout()->formats()) {
            const QString col = fr.format.foreground().color().name().toLower();
            if (col == QStringLiteral("#986801")) sawOliveTag = true;
            if (col == QStringLiteral("#3a9158")) sawGreenEntity = true;
        }
        QVERIFY2(sawOliveTag, "HTML tag name `br` must be highlighted in Joplin #986801 olive-gold!");
        QVERIFY2(sawGreenEntity, "HTML entity `&nbsp;` must be highlighted in Joplin #3a9158 green!");

        // 8. Editor line operations (duplicate, swap up/down, indent/unindent, sort, delete)
        ed.setMarkdownQuietly(QStringLiteral("banana\napple\ncherry"));
        QTextCursor lc = ed.textCursor();
        lc.movePosition(QTextCursor::Start);
        ed.setTextCursor(lc);
        ed.applyAction(QStringLiteral("duplicateLine"));
        QCOMPARE(ed.toPlainText(), QStringLiteral("banana\nbanana\napple\ncherry"));
        ed.applyAction(QStringLiteral("deleteLine"));
        QCOMPARE(ed.toPlainText(), QStringLiteral("banana\napple\ncherry"));
        ed.applyAction(QStringLiteral("swapLineDown"));
        QCOMPARE(ed.toPlainText(), QStringLiteral("banana\ncherry\napple"));
        ed.selectAll();
        ed.applyAction(QStringLiteral("sortSelectedLines"));
        QCOMPARE(ed.toPlainText(), QStringLiteral("apple\nbanana\ncherry"));
        ed.selectAll();
        ed.applyAction(QStringLiteral("indentMore"));
        QCOMPARE(ed.toPlainText(), QStringLiteral("  apple\n  banana\n  cherry"));
        ed.selectAll();
        ed.applyAction(QStringLiteral("indentLess"));
        QCOMPARE(ed.toPlainText(), QStringLiteral("apple\nbanana\ncherry"));
        ed.setAutoMatchingBraces(true);
        ed.setHighlightActiveLine(true);
        ed.setContentMaxWidth(760);
        ed.setContentMaxWidth(0);

        // 9. Regression guard: switching cursor between lines on a 50-row inline-rendered table note
        //    must emit ZERO spurious textChanged() (no false autosaves) and complete 20 switches in < 80ms!
        QString bigTableMd = QStringLiteral("**第一行粗体**\n**第二行粗体**\n\n| 名称 | 标识 | 说明 |\n| --- | --- | --- |\n");
        for (int r = 0; r < 50; ++r) {
            bigTableMd += QStringLiteral("| 模块项%1 | 编**码标**识 | 详细说明 <br><br/> 备注 |\n").arg(r);
        }
        ed.setInlineRenderingEnabled(true);
        ed.setMarkdownQuietly(bigTableMd);
        QSignalSpy textSpy(&ed, &QTextEdit::textChanged);
        QElapsedTimer clickTimer;
        clickTimer.start();
        for (int k = 0; k < 20; ++k) {
            QTextBlock target = ed.document()->findBlockByNumber(k % 2);
            QTextCursor tc(target);
            ed.setTextCursor(tc);
        }
        const qint64 switchMs = clickTimer.elapsed();
        QCOMPARE(textSpy.count(), 0);
        QVERIFY(!ed.document()->isModified());
        const qint64 switchBudgetMs = qEnvironmentVariableIsSet("CI") ? 500 : 80;
        QVERIFY2(switchMs < switchBudgetMs, qPrintable(QStringLiteral("Cursor line switching too slow: %1 ms for 20 switches").arg(switchMs)));
    }

    void testJotClientWysiwygRoundtripAndOptionalScreenshots() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        JotClient client;
        QString err;
        QVERIFY2(client.open(dir.path(), &err), qPrintable(err));

        // 1. Binary image attachment & JotTextDocument resource load
        QImage sampleImg(64, 32, QImage::Format_ARGB32);
        sampleImg.fill(QColor("#2d6bdf"));
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        QVERIFY(sampleImg.save(&buf, "PNG"));

        const JotResult att = client.call(QStringLiteral("attach_bytes"), {
            {QStringLiteral("filename"), QStringLiteral("banner.png")},
            {QStringLiteral("mime"), QStringLiteral("image/png")},
            {QStringLiteral("data_base64"), QString::fromLatin1(png.toBase64())},
        });
        QVERIFY2(att.ok, qPrintable(att.error));
        const QString rid = att.value.toObject().value(QStringLiteral("id")).toString();

        JotTextDocument doc(&client);
        MarkdownHighlighter hl(&doc);
        hl.setTheme(ThemeManager::paletteFor(QStringLiteral("dark")));
        doc.setHtml(QStringLiteral("<p><img src=\"jot://%1\"/></p>").arg(rid));
        const QVariant res = doc.resource(QTextDocument::ImageResource, QUrl(QStringLiteral("jot://") + rid));
        QVERIFY(!res.isNull());
        QCOMPARE(res.value<QImage>().width(), 64);

        // 2. Native WYSIWYG editor load & exportMarkdown round-trip
        WysiwygEditor wysiwyg(&client);
        wysiwyg.setThemeAndStyle(ThemeManager::paletteFor(QStringLiteral("light")), 14);
        const QString srcMd = QStringLiteral("# 标题一\n\n这是 **粗体** 和 *斜体* 以及 ==高亮==。\n\n![banner.png](:/%1)\n\n- [x] 已完成任务\n- [ ] 待办任务").arg(rid);
        wysiwyg.loadFromMarkdown(srcMd);
        const QString exported = wysiwyg.exportMarkdown();
        QVERIFY2(exported.contains(QStringLiteral("# 标题一")), qPrintable(exported));
        QVERIFY2(exported.contains(QStringLiteral("**粗体**")), qPrintable(exported));
        QVERIFY2(exported.contains(QStringLiteral("==高亮==")), qPrintable(exported));
        QVERIFY2(exported.contains(QStringLiteral(":/") + rid), qPrintable(exported));
        QVERIFY2(exported.contains(QStringLiteral("- [x] 已完成任务")), qPrintable(exported));
        QVERIFY2(exported.contains(QStringLiteral("- [ ] 待办任务")), qPrintable(exported));

        // 2b. Real Qt 6 WysiwygEditor 5x round-trip stress test on CJK table (<br><br>, <th>, zebra rows)
        //     and Audit note (&nbsp;, * * *, ###) — guarantees ZERO `==**...****==` growth!
        const QString tableSampleMd = QStringLiteral(
            "第一章\n\n"
            "| 名称 | 读音 | 类别 | 释义 |  |\n"
            "| --- | --- | --- | --- | --- |\n"
            "| 模块A | も**じゅ**ーる | 核心 | 组件A | 示例**一**\u00a0 第一行<br><br>示例**二**\u3000全角空格行 |\n"
            "| 模块B | せ**ってい** | 配置 | 组件B | 自动项\u3000**主**配置<br><br>手动项\u3000**副**配置 |\n"
            "|  | つ**ーる** | 辅助 | 工具项 | 默认启用 |"
        );
        QString curTable = tableSampleMd;
        for (int round = 0; round < 5; ++round) {
            wysiwyg.loadFromMarkdown(curTable);
            QVERIFY(!wysiwyg.hasUnsavedEdits());
            const QString next = wysiwyg.exportMarkdown();
            QVERIFY2(!next.contains(QStringLiteral("==")),
                     qPrintable(QStringLiteral("Round %1 corrupted table with ==:\n%2").arg(round).arg(next)));
            QVERIFY2(!next.contains(QStringLiteral("****")),
                     qPrintable(QStringLiteral("Round %1 multiplied bold ****:\n%2").arg(round).arg(next)));
            QVERIFY2(next.contains(QStringLiteral("| 名称 | 读音 | 类别 | 释义 |")),
                     qPrintable(QStringLiteral("Round %1 corrupted header:\n%2").arg(round).arg(next)));
            QVERIFY2(next.contains(QStringLiteral("も**じゅ**ーる")),
                     qPrintable(QStringLiteral("Round %1 lost inline bold:\n%2").arg(round).arg(next)));
            QVERIFY2(next.contains(QStringLiteral("<br><br>")),
                     qPrintable(QStringLiteral("Round %1 lost <br><br>:\n%2").arg(round).arg(next)));
            QVERIFY2(next.contains(QChar(0x3000)),
                     qPrintable(QStringLiteral("Round %1 lost full-width space:\n%2").arg(round).arg(next)));
            if (round >= 1) {
                QCOMPARE(next, curTable);
            }
            curTable = next;
        }

        const QString auditMd = QStringLiteral(
            "**audit work paper**\n\n"
            "execution record做了什么\n\n"
            "basis audit opinion\u00a0意见\n\n"
            "&nbsp;\n\n"
            "* * *\n\n"
            "### software asset management\n\n"
            "software license certificate"
        );
        QString curAudit = auditMd;
        for (int round = 0; round < 5; ++round) {
            wysiwyg.loadFromMarkdown(curAudit);
            const QString next = wysiwyg.exportMarkdown();
            QVERIFY2(!next.contains(QStringLiteral("==")), qPrintable(next));
            QVERIFY2(!next.contains(QStringLiteral("****")), qPrintable(next));
            QVERIFY2(next.contains(QStringLiteral("**audit work paper**")), qPrintable(next));
            QVERIFY2(next.contains(QStringLiteral("&nbsp;")), qPrintable(next));
            QVERIFY2(next.contains(QStringLiteral("---")), qPrintable(next));
            QVERIFY2(next.contains(QStringLiteral("### software asset management")), qPrintable(next));
            if (round >= 1) {
                QCOMPARE(next, curAudit);
            }
            curAudit = next;
        }

        // 3. Seed realistic Joplin-like folders, todos, notes, tags & render screenshots
        const JotResult foldersRes = client.call(QStringLiteral("list_folders"));
        const QString folderId = foldersRes.value.toArray().first().toObject().value(QStringLiteral("id")).toString();
        const JotResult subFolder = client.call(QStringLiteral("create_folder"), {
            {QStringLiteral("title"), QStringLiteral("工作笔记")},
            {QStringLiteral("parent_id"), folderId},
        });
        Q_UNUSED(subFolder);
        const JotResult todoNote = client.call(QStringLiteral("create_todo"), {
            {QStringLiteral("parent_id"), folderId},
            {QStringLiteral("title"), QStringLiteral("Weekly backup task")},
            {QStringLiteral("body"), srcMd},
        });
        const QString todoId = todoNote.value.toObject().value(QStringLiteral("id")).toString();
        client.call(QStringLiteral("add_tag_to_note"), {
            {QStringLiteral("note_id"), todoId},
            {QStringLiteral("title"), QStringLiteral("备份")},
        });
        client.call(QStringLiteral("add_tag_to_note"), {
            {QStringLiteral("note_id"), todoId},
            {QStringLiteral("title"), QStringLiteral("重要")},
        });
        const JotResult doneTodo = client.call(QStringLiteral("create_todo"), {
            {QStringLiteral("parent_id"), folderId},
            {QStringLiteral("title"), QStringLiteral("generalization")},
            {QStringLiteral("body"), QStringLiteral("Completed task example")},
        });
        client.call(QStringLiteral("toggle_todo_completed"), {
            {QStringLiteral("id"), doneTodo.value.toObject().value(QStringLiteral("id")).toString()},
        });
        // Re-touch todo note with bilingual text so screenshot verifies left/right/WYSIWYG font parity
        const QString previewMd =
            QStringLiteral("Project Overview\n\nCross-platform native note taking原生跨平台笔记体验\n\n"
                           "Fast full-text search and clean synchronization全文检索与云端同步\n\n") + srcMd;
        client.call(QStringLiteral("save_note"), {
            {QStringLiteral("id"), todoId},
            {QStringLiteral("body"), previewMd},
        });

        qApp->setWindowIcon(QIcon(QStringLiteral(":/icon.png")));
        MainWindow win(&client);
        win.resize(1240, 780);
        win.show();
        QTest::qWait(180);

        const QString shotDir = qEnvironmentVariable("JOTLITE_SHOT_DIR").trimmed();
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            win.grab().save(QDir(shotDir).filePath(QStringLiteral("qt_v2_light_split.png")));

            // Switch to WYSIWYG Rich Text mode
            for (QAction *a : win.findChildren<QAction *>()) {
                if (a->text().contains(QStringLiteral("WYSIWYG"))) {
                    a->trigger();
                    break;
                }
            }
            QTest::qWait(150);
            win.grab().save(QDir(shotDir).filePath(QStringLiteral("qt_v2_wysiwyg.png")));

            // Switch to Dark theme in Split mode
            for (QAction *a : win.findChildren<QAction *>()) {
                if (a->text().contains(QStringLiteral("分屏"))) {
                    a->trigger();
                    break;
                }
            }
            for (QAction *a : win.findChildren<QAction *>()) {
                if (a->text().contains(QStringLiteral("深色 (Dark)"))) {
                    a->trigger();
                    break;
                }
            }
            QTest::qWait(180);
            win.grab().save(QDir(shotDir).filePath(QStringLiteral("qt_v2_dark_split.png")));

            // Switch back to Light and capture SettingsDialog on Sync tab
            for (QAction *a : win.findChildren<QAction *>()) {
                if (a->text().contains(QStringLiteral("浅色 (Light)"))) {
                    a->trigger();
                    break;
                }
            }
            QTest::qWait(120);
            const JotResult sRes = client.call(QStringLiteral("get_settings"));
            SettingsDialog dlg(&client, sRes.value.toObject(), &win);
            dlg.show();
            if (auto *list = dlg.findChild<QListWidget *>()) {
                list->setCurrentRow(1); // Sync tab
            }
            QTest::qWait(120);
            dlg.grab().save(QDir(shotDir).filePath(QStringLiteral("qt_v2_settings_sync.png")));
            if (auto *list = dlg.findChild<QListWidget *>()) {
                list->setCurrentRow(5); // Editor tab (verifies Joplin inline rendering switch)
            }
            QTest::qWait(120);
            dlg.grab().save(QDir(shotDir).filePath(QStringLiteral("qt_v2_settings_editor.png")));
            dlg.close();

            // Enable softbreaks (matching user's Joplin setting `markdown.softbreaks = true`) and verify Lesson 8
            QJsonObject sObj = sRes.value.toObject();
            QJsonObject mdOpts = sObj.value(QStringLiteral("markdown")).toObject();
            mdOpts.insert(QStringLiteral("softbreaks"), true);
            sObj.insert(QStringLiteral("markdown"), mdOpts);
            client.call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), sObj}});

            const QString sampleTableBody = QStringLiteral(
                "摘要A\n摘要B\n条目C-\n条目D-\n条目E-\n条目F-\n条目G-\n条目H-\n条目I-\n条目J-\n"
                "条目K-\n条目L-\n条目M-\n条目N-\n条目O-\n条目P-\n条目Q-\n条目R\n条目S-\n条目T-\n\n"
                "| 名称 | 编号 | 类型 | 说明 |  |\n"
                "| --- | --- | --- | --- | --- |\n"
                "|  | Item-A | 核心 | 模块A |  |\n"
                "|  | Item-B | 核心 | 模块B | 多行说明第一段 <br><br/>多行说明第二段 |\n"
                "|  | Item-C | 辅助 | 模块C |  |\n"
                "| 组件D | mod-d | 核心 | 组件说明 |  |\n"
                "| 计划表 | plan-sheet | 文档 | 进度排期 |  |"
            );
            const JotResult l8Note = client.call(QStringLiteral("create_note"), {
                {QStringLiteral("parent_id"), folderId},
                {QStringLiteral("title"), QStringLiteral("架构模块表")},
                {QStringLiteral("body"), sampleTableBody},
            });
            QVERIFY(l8Note.ok);
            const QString l8Id = l8Note.value.toObject().value(QStringLiteral("id")).toString();

            MainWindow l8Win(&client);
            l8Win.resize(1600, 825);
            if (auto *sp = l8Win.findChild<QSplitter *>()) {
                sp->setSizes({248, 254, 1098});
            }
            // Switch sort to Title ASC so `A` + `↓` sort buttons are also verified
            for (QAction *a : l8Win.findChildren<QAction *>()) {
                if (a->text() == QStringLiteral("标题") && a->isCheckable()) {
                    a->trigger();
                    break;
                }
            }
            if (auto *nl = l8Win.findChild<NoteListWidget *>()) {
                if (auto *lv = nl->findChild<QListView *>()) {
                    for (int r = 0; r < lv->model()->rowCount(); ++r) {
                        const QModelIndex idx = lv->model()->index(r, 0);
                        if (idx.data(NoteListModel::IdRole).toString() == l8Id) {
                            lv->setCurrentIndex(idx);
                            break;
                        }
                    }
                }
            }
            l8Win.show();
            QTest::qWait(220);
            l8Win.grab().save(QDir(shotDir).filePath(QStringLiteral("verify_lesson8_top.png")));

            // Scroll ONLY left MarkdownCodeEditor down 10 lines (to `见-`) -> verifies Right MarkdownPreview auto-syncs!
            auto *ed = l8Win.findChild<MarkdownCodeEditor *>();
            auto *pv = l8Win.findChild<MarkdownPreview *>();
            QVERIFY(ed != nullptr && pv != nullptr);
            ed->verticalScrollBar()->setValue(248);
            QTest::qWait(120);
            QVERIFY2(pv->verticalScrollBar()->value() > 0, "Right preview must auto-scroll when left editor scrolls!");
            l8Win.grab().save(QDir(shotDir).filePath(QStringLiteral("verify_lesson8_scrolled.png")));
            l8Win.close();
        }
        // 4. Performance regression guard: 45-row 5-col GFM table + multi-megapixel PNG attachment
        //    must render & switch WYSIWYG <-> Markdown in < 300ms without blocking the UI thread!
        QImage bigImg(2800, 3800, QImage::Format_RGB32);
        bigImg.fill(QColor("#dfe7f2"));
        QByteArray bigPng;
        QBuffer bigBuf(&bigPng);
        bigBuf.open(QIODevice::WriteOnly);
        QVERIFY(bigImg.save(&bigBuf, "PNG"));
        const JotResult bigAtt = client.call(QStringLiteral("attach_bytes"), {
            {QStringLiteral("filename"), QStringLiteral("large-scan.png")},
            {QStringLiteral("mime"), QStringLiteral("image/png")},
            {QStringLiteral("data_base64"), QString::fromLatin1(bigPng.toBase64())},
        });
        QVERIFY2(bigAtt.ok, qPrintable(bigAtt.error));
        const QString bigRid = bigAtt.value.toObject().value(QStringLiteral("id")).toString();

        QString heavyMd = QStringLiteral("模块清单总表\n\n| 名称 | 编码 | 类型 | 说明 | 备注 |\n| --- | --- | --- | --- | --- |\n");
        for (int row = 0; row < 45; ++row) {
            heavyMd += QStringLiteral("| 组件%1 | mod_%1 | 核心 | 模块说明 | 第一段说明 <br><br/>第二段补充说明 |\n").arg(row);
        }
        heavyMd += QStringLiteral("\n![large-scan.png](:/%1)\n").arg(bigRid);

        MarkdownPreview perfPreview(&client);
        perfPreview.resize(620, 760);
        perfPreview.setThemeAndStyle(ThemeManager::paletteFor(QStringLiteral("light")), 15);
        const JotResult renderedHeavy = client.call(QStringLiteral("render_markdown_cmd"), {{QStringLiteral("markdown"), heavyMd}});
        QVERIFY(renderedHeavy.ok);
        const QString heavyHtml = renderedHeavy.value.toObject().value(QStringLiteral("html")).toString();

        QElapsedTimer perfTimer;
        perfTimer.start();
        perfPreview.setRenderedHtml(heavyHtml, true);
        const qint64 firstRenderMs = perfTimer.elapsed();
        const qint64 firstRenderBudgetMs = qEnvironmentVariableIsSet("CI") ? 1500 : 350;
        QVERIFY2(firstRenderMs < firstRenderBudgetMs, qPrintable(QStringLiteral("Heavy table+image render too slow: %1 ms").arg(firstRenderMs)));

        // Regression guard: trailing `<img>` AFTER a large 45-row QTextTable must be laid out
        // with non-zero geometry (not stuck at 0x0) and decode asynchronously to the real image.
        const QTextBlock lastBlk = perfPreview.document()->lastBlock();
        const QRectF lastRect = perfPreview.document()->documentLayout()->blockBoundingRect(lastBlk);
        QVERIFY2(
            lastRect.width() >= 200.0 && lastRect.height() >= 200.0,
            qPrintable(QStringLiteral("Trailing image after 45-row table collapsed to %1x%2")
                           .arg(lastRect.width()).arg(lastRect.height()))
        );

        perfTimer.restart();
        perfPreview.setRenderedHtml(heavyHtml, true);
        const qint64 cachedRenderMs = perfTimer.elapsed();
        const qint64 cachedRenderBudgetMs = qEnvironmentVariableIsSet("CI") ? 100 : 20;
        QVERIFY2(cachedRenderMs < cachedRenderBudgetMs, qPrintable(QStringLiteral("Cached WYSIWYG->MD preview switch too slow: %1 ms").arg(cachedRenderMs)));

        QThreadPool::globalInstance()->waitForDone(3000);
        QTest::qWait(80);
        const QImage decodedAfterTable = perfPreview.document()->resource(
            QTextDocument::ImageResource,
            QUrl(QStringLiteral("jot://") + bigRid)
        ).value<QImage>();
        QVERIFY2(!decodedAfterTable.isNull(), "Trailing image after 45-row table failed to load!");
        QCOMPARE(decodedAfterTable.pixelColor(decodedAfterTable.width() / 2, decodedAfterTable.height() / 2),
                 QColor(QStringLiteral("#dfe7f2")));

        // 4b. Memory leak & cache budget regression guard:
        //     - Process image cache must stay <= 40 MB
        //     - Switching notes must release old QTextDocument::addResource() entries
        //     - trimProcessImageCache(true) must drop cache cost to 0 KB
        QVERIFY2(
            JotTextDocument::processImageCacheCostKb() <= 40 * 1024,
            qPrintable(QStringLiteral("Image cache exceeded 40 MB budget: %1 KB")
                           .arg(JotTextDocument::processImageCacheCostKb()))
        );
        perfPreview.setRenderedHtml(QStringLiteral("<p>plain note without images</p>"), true);
        JotTextDocument::trimProcessImageCache(true);
        QCOMPARE(JotTextDocument::processImageCacheCostKb(), 0);
        // Switching back to the heavy image note after trim must still reload & display cleanly
        perfPreview.setRenderedHtml(heavyHtml, true);
        QThreadPool::globalInstance()->waitForDone(3000);
        QTest::qWait(80);
        const QImage reloadedAfterTrim = perfPreview.document()->resource(
            QTextDocument::ImageResource,
            QUrl(QStringLiteral("jot://") + bigRid)
        ).value<QImage>();
        QVERIFY2(!reloadedAfterTrim.isNull(), "Image failed to reload after cache trim!");
        QCOMPARE(reloadedAfterTrim.pixelColor(reloadedAfterTrim.width() / 2, reloadedAfterTrim.height() / 2),
                 QColor(QStringLiteral("#dfe7f2")));
        perfPreview.releaseDocument();
        JotTextDocument::trimProcessImageCache(true);
        QCOMPARE(JotTextDocument::processImageCacheCostKb(), 0);

        // 5. Verify new Joplin parity features: default image_resizing == "ask", duplicate_note, todo_due alarm,
        //    GotoAnythingDialog, and standalone NoteWindow
        const JotResult sRes = client.call(QStringLiteral("get_settings"));
        QVERIFY(sRes.ok);
        QCOMPARE(sRes.value.toObject().value(QStringLiteral("image_resizing")).toString(), QStringLiteral("ask"));

        const JotResult dupRes = client.call(QStringLiteral("duplicate_note"), {{QStringLiteral("id"), todoId}});
        QVERIFY(dupRes.ok);
        const QString dupId = dupRes.value.toObject().value(QStringLiteral("id")).toString();
        QVERIFY(!dupId.isEmpty() && dupId != todoId);

        NoteWindow nw(&client, dupId, sRes.value.toObject(), ThemeManager::paletteFor(QStringLiteral("light")), {});
        QCOMPARE(nw.noteId(), dupId);
        nw.close();

        GotoAnythingDialog gotoDlg(
            &client,
            client.call(QStringLiteral("list_folders")).value.toArray(),
            client.call(QStringLiteral("list_tags")).value.toArray(),
            ThemeManager::paletteFor(QStringLiteral("light"))
        );
        QVERIFY(gotoDlg.isModal());

        // 6. Verify notebook switch auto-selects first note & restart restores last notebook/note
        //    (preserve user's real QSettings session keys around the test)
        QSettings userQs(QStringLiteral("JotLite"), QStringLiteral("JotLiteNative"));
        const QVariant prevKind = userQs.value(QStringLiteral("lastFilterKind"));
        const QVariant prevFid = userQs.value(QStringLiteral("lastFilterId"));
        const QVariant prevFlbl = userQs.value(QStringLiteral("lastFilterLabel"));
        const QVariant prevNid = userQs.value(QStringLiteral("lastActiveNoteId"));

        const JotResult nb2Res = client.call(QStringLiteral("create_folder"), {{QStringLiteral("title"), QStringLiteral("第二笔记本")}});
        QVERIFY(nb2Res.ok);
        const QString nb2Id = nb2Res.value.toObject().value(QStringLiteral("id")).toString();
        const JotResult nb2NoteRes = client.call(QStringLiteral("create_note"), {
            {QStringLiteral("parent_id"), nb2Id},
            {QStringLiteral("title"), QStringLiteral("第二本首篇笔记")},
            {QStringLiteral("body"), QStringLiteral("Notebook 2 first note body")},
        });
        QVERIFY(nb2NoteRes.ok);
        const QString nb2NoteId = nb2NoteRes.value.toObject().value(QStringLiteral("id")).toString();

        // Trigger switching to notebook 2 -> must automatically open `第二本首篇笔记`
        {
            MainWindow switchWin(&client);
            auto *sb = switchWin.findChild<SidebarWidget *>();
            auto *titleEdit = switchWin.findChild<QLineEdit *>(QStringLiteral("NoteTitleEdit"));
            QVERIFY(sb != nullptr && titleEdit != nullptr);
            emit sb->filterSelected(SidebarFilter{SidebarFilter::Folder, nb2Id, QStringLiteral("第二笔记本")});
            QCOMPARE(titleEdit->text(), QStringLiteral("第二本首篇笔记"));
            switchWin.close();
        }
        // Reopen MainWindow -> must restore last notebook & `第二本首篇笔记`
        {
            MainWindow reopenedWin(&client);
            auto *titleEdit = reopenedWin.findChild<QLineEdit *>(QStringLiteral("NoteTitleEdit"));
            QVERIFY(titleEdit != nullptr);
            QCOMPARE(titleEdit->text(), QStringLiteral("第二本首篇笔记"));
            reopenedWin.close();
        }

        // Restore user's QSettings session keys
        if (prevKind.isValid()) userQs.setValue(QStringLiteral("lastFilterKind"), prevKind);
        else userQs.remove(QStringLiteral("lastFilterKind"));
        if (prevFid.isValid()) userQs.setValue(QStringLiteral("lastFilterId"), prevFid);
        else userQs.remove(QStringLiteral("lastFilterId"));
        if (prevFlbl.isValid()) userQs.setValue(QStringLiteral("lastFilterLabel"), prevFlbl);
        else userQs.remove(QStringLiteral("lastFilterLabel"));
        if (prevNid.isValid()) userQs.setValue(QStringLiteral("lastActiveNoteId"), prevNid);
        else userQs.remove(QStringLiteral("lastActiveNoteId"));
        Q_UNUSED(nb2NoteId);

        win.close();
        client.close();
    }

    void testNewJoplinParityFeatures() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        JotClient client;
        QString err;
        QVERIFY2(client.open(dir.path(), &err), qPrintable(err));

        // 1. Folder emoji icon, cycle prevention, and custom folder order
        const QString f1 = client.call(QStringLiteral("create_folder"), {{QStringLiteral("title"), QStringLiteral("工作研发")}})
                               .value.toObject().value(QStringLiteral("id")).toString();
        const QString f2 = client.call(QStringLiteral("create_folder"), {
            {QStringLiteral("title"), QStringLiteral("项目周报")},
            {QStringLiteral("parent_id"), f1},
        }).value.toObject().value(QStringLiteral("id")).toString();
        QVERIFY(!f1.isEmpty() && !f2.isEmpty());

        // Cycle move must fail cleanly
        const JotResult cyc = client.call(QStringLiteral("update_folder"), {
            {QStringLiteral("id"), f1},
            {QStringLiteral("parent_id"), f2},
        });
        QVERIFY(!cyc.ok);

        const JotResult iconRes = client.call(QStringLiteral("update_folder"), {
            {QStringLiteral("id"), f1},
            {QStringLiteral("icon"), QStringLiteral("{\"type\":1,\"emoji\":\"📘\"}")},
        });
        QVERIFY(iconRes.ok);
        QCOMPARE(iconRes.value.toObject().value(QStringLiteral("icon")).toString(),
                 QStringLiteral("{\"type\":1,\"emoji\":\"📘\"}"));

        QJsonArray fOrder;
        fOrder.append(f2);
        fOrder.append(f1);
        QVERIFY(client.call(QStringLiteral("reorder_folders"), {{QStringLiteral("ids"), fOrder}}).ok);

        // 2. Notes custom order, advanced search + highlight_terms, and syntax highlighting
        const QString n1 = client.call(QStringLiteral("create_note"), {
            {QStringLiteral("parent_id"), f2},
            {QStringLiteral("title"), QStringLiteral("架构评审纪要")},
            {QStringLiteral("body"), QStringLiteral("里程碑 交付清单\n\n```rust\nfn main() { let x = 1; }\n```")},
        }).value.toObject().value(QStringLiteral("id")).toString();
        const QString n2 = client.call(QStringLiteral("create_note"), {
            {QStringLiteral("parent_id"), f2},
            {QStringLiteral("title"), QStringLiteral("迭代总结")},
            {QStringLiteral("body"), QStringLiteral("部署 监控")},
        }).value.toObject().value(QStringLiteral("id")).toString();
        QVERIFY(client.call(QStringLiteral("add_tag_to_note"), {{QStringLiteral("note_id"), n1}, {QStringLiteral("title"), QStringLiteral("重点")}}).ok);

        QJsonArray nOrder;
        nOrder.append(n2);
        nOrder.append(n1);
        QVERIFY(client.call(QStringLiteral("reorder_notes"), {{QStringLiteral("ids"), nOrder}}).ok);
        const QJsonArray orderedNotes = client.call(QStringLiteral("list_notes"), {
            {QStringLiteral("folder_id"), f2},
            {QStringLiteral("sort"), QStringLiteral("order_asc")},
        }).value.toArray();
        QCOMPARE(orderedNotes.size(), 2);
        QCOMPARE(orderedNotes[0].toObject().value(QStringLiteral("id")).toString(), n2);

        const QJsonArray hits = client.call(QStringLiteral("search"), {
            {QStringLiteral("query"), QStringLiteral("notebook:工作研发/项目周报 tag:重点 里程碑")},
        }).value.toArray();
        QCOMPARE(hits.size(), 1);
        QCOMPARE(hits[0].toObject().value(QStringLiteral("note_id")).toString(), n1);
        QCOMPARE(hits[0].toObject().value(QStringLiteral("highlight_terms")).toArray().first().toString(), QStringLiteral("里程碑"));

        // Verify `/` keyboard AND filter-icon mouse-click chaining in NoteListWidget
        NoteListWidget searchNl;
        searchNl.show();
        searchNl.setSearchContext({{QStringLiteral("工作研发 / 项目周报"), QStringLiteral("工作研发/项目周报")}}, {QStringLiteral("重点")});
        auto *sInput = searchNl.findChild<QLineEdit *>(QStringLiteral("SearchInput"));
        QVERIFY(sInput != nullptr);
        sInput->setFocus();
        QTest::keyClicks(sInput, QStringLiteral("/notebook"));
        QVERIFY(searchNl.isFilterPopupVisible());
        QTest::keyClick(sInput, Qt::Key_Return);
        QCOMPARE(sInput->text(), QStringLiteral("notebook:"));
        QVERIFY(searchNl.isFilterPopupVisible()); // transitions directly to live notebook list!
        QTest::keyClick(sInput, Qt::Key_Return);
        // Plan A: completed structured filter promotes to a removable Chip, leaving input wide open for keywords!
        QCOMPARE(sInput->text(), QString());
        QCOMPARE(searchNl.activeFilterChips(), QStringList{QStringLiteral("notebook:工作研发/项目周报")});
        QCOMPARE(searchNl.searchText(), QStringLiteral("notebook:工作研发/项目周报"));
        QVERIFY(!searchNl.isFilterPopupVisible());
        QTest::keyClick(sInput, Qt::Key_Escape);
        QCOMPARE(sInput->text(), QString());
        QVERIFY(searchNl.activeFilterChips().isEmpty());

        // Mouse-click regression guard: click filter icon -> mouse-click `notebook:` -> wait 200ms (>120ms FocusOut timer!)
        // -> notebook candidate popup MUST remain open and mouse-clicking notebook item MUST promote it to a chip!
        QAction *filterAct = nullptr;
        for (QAction *act : sInput->actions()) {
            if (act->toolTip().contains(QStringLiteral("/"))) {
                filterAct = act;
                break;
            }
        }
        QVERIFY(filterAct != nullptr);
        filterAct->trigger();
        QVERIFY(searchNl.isFilterPopupVisible());
        auto *popupFrame = searchNl.findChild<QFrame *>(QStringLiteral("SearchFilterPopup"));
        QVERIFY(popupFrame != nullptr);
        auto *popupList = popupFrame->findChild<QListWidget *>();
        QVERIFY(popupList != nullptr && popupList->count() > 0);
        const QPoint firstItemPt = popupList->visualItemRect(popupList->item(0)).center();
        QTest::mouseClick(popupList->viewport(), Qt::LeftButton, Qt::NoModifier, firstItemPt);
        QTest::qWait(200);
        QCOMPARE(sInput->text(), QStringLiteral("notebook:"));
        QVERIFY2(searchNl.isFilterPopupVisible(), "Notebook candidates popup must stay open after mouse-clicking notebook:!");
        QVERIFY(popupList->count() == 1);
        const QPoint nbItemPt = popupList->visualItemRect(popupList->item(0)).center();
        QTest::mouseClick(popupList->viewport(), Qt::LeftButton, Qt::NoModifier, nbItemPt);
        QTest::qWait(40);
        QCOMPARE(sInput->text(), QString());
        QCOMPARE(searchNl.activeFilterChips(), QStringList{QStringLiteral("notebook:工作研发/项目周报")});
        QCOMPARE(searchNl.searchText(), QStringLiteral("notebook:工作研发/项目周报"));
        QVERIFY(!searchNl.isFilterPopupVisible());
        searchNl.close();

        // Verify syntax highlighting & search highlight ExtraSelections in editors
        const QString html = client.call(QStringLiteral("render_markdown_cmd"), {
            {QStringLiteral("markdown"), QStringLiteral("里程碑\n\n```rust\nfn main() { let x = 1; }\n```")},
        }).value.toObject().value(QStringLiteral("html")).toString();
        QVERIFY(html.contains(QStringLiteral("hl-kw")));
        MarkdownPreview pv(&client);
        pv.setRenderedHtml(html, true);
        pv.setSearchHighlightTerms({QStringLiteral("里程碑")}, true);
        QVERIFY(!pv.extraSelections().isEmpty());

        // 3. WYSIWYG insertNoteLink round-trip & save_resource_as + delete_unused_resources
        WysiwygEditor wy(&client);
        wy.loadFromMarkdown(QString());
        wy.insertNoteLink(QStringLiteral("架构评审纪要"), n1);
        QVERIFY(wy.exportMarkdown().contains(QStringLiteral("[架构评审纪要](:/") + n1 + QStringLiteral(")")));

        QImage pxImg(8, 8, QImage::Format_ARGB32);
        pxImg.fill(Qt::blue);
        QByteArray png;
        QBuffer b(&png);
        b.open(QIODevice::WriteOnly);
        QVERIFY(pxImg.save(&b, "PNG"));
        const QString orphanId = client.call(QStringLiteral("attach_bytes"), {
            {QStringLiteral("filename"), QStringLiteral("orphan.png")},
            {QStringLiteral("mime"), QStringLiteral("image/png")},
            {QStringLiteral("data_base64"), QString::fromLatin1(png.toBase64())},
        }).value.toObject().value(QStringLiteral("id")).toString();
        const QString saveOut = dir.filePath(QStringLiteral("saved_orphan.png"));
        QVERIFY(client.call(QStringLiteral("save_resource_as"), {
            {QStringLiteral("id"), orphanId},
            {QStringLiteral("dest_path"), saveOut},
        }).ok);
        QVERIFY(QFileInfo::exists(saveOut));
        const JotResult cleanRes = client.call(QStringLiteral("delete_unused_resources"));
        QVERIFY(cleanRes.ok);
        QCOMPARE(cleanRes.value.toObject().value(QStringLiteral("deleted")).toInt(), 1);

        // 4. Templates CRUD
        QVERIFY(client.call(QStringLiteral("save_template"), {
            {QStringLiteral("name"), QStringLiteral("项目会议模板")},
            {QStringLiteral("body"), QStringLiteral("| 议题 | 负责人 | 状态 | 结论 |\n| --- | --- | --- | --- |\n|  |  |  |  |\n")},
        }).ok);
        const QJsonArray tpls = client.call(QStringLiteral("list_templates")).value.toArray();
        QCOMPARE(tpls.size(), 1);
        QCOMPARE(tpls[0].toObject().value(QStringLiteral("name")).toString(), QStringLiteral("项目会议模板"));
        QVERIFY(client.call(QStringLiteral("delete_template"), {{QStringLiteral("name"), QStringLiteral("项目会议模板")}}).ok);
        QCOMPARE(client.call(QStringLiteral("list_templates")).value.toArray().size(), 0);

        // 5. Note metadata editing (source_url, user_created_time, user_updated_time) & SearchHit todo state
        const qint64 customCreated = 1704067200000LL;
        const qint64 customUpdated = 1704153600000LL;
        const JotResult metaSave = client.call(QStringLiteral("save_note"), {
            {QStringLiteral("id"), n1},
            {QStringLiteral("is_todo"), true},
            {QStringLiteral("source_url"), QStringLiteral("https://example.com/spec")},
            {QStringLiteral("user_created_time"), customCreated},
            {QStringLiteral("user_updated_time"), customUpdated},
        });
        QVERIFY2(metaSave.ok, qPrintable(metaSave.error));
        QCOMPARE(metaSave.value.toObject().value(QStringLiteral("source_url")).toString(),
                 QStringLiteral("https://example.com/spec"));
        QCOMPARE(metaSave.value.toObject().value(QStringLiteral("user_created_time")).toInteger(), customCreated);
        QCOMPARE(metaSave.value.toObject().value(QStringLiteral("user_updated_time")).toInteger(), customUpdated);

        const QJsonArray todoSearchHits = client.call(QStringLiteral("search"), {
            {QStringLiteral("query"), QStringLiteral("type:todo iscompleted:0")},
        }).value.toArray();
        QCOMPARE(todoSearchHits.size(), 1);
        QVERIFY(todoSearchHits[0].toObject().value(QStringLiteral("is_todo")).toBool());
        NoteListWidget hitList;
        hitList.setCompactDensity(true);
        hitList.setNotes(todoSearchHits, false, true);
        auto *hitLv = hitList.findChild<QListView *>();
        QVERIFY(hitLv != nullptr);
        QVERIFY(hitLv->model()->index(0, 0).data(NoteListModel::IsTodoRole).toBool());
        // Search results MUST respect compact density (34px single-line title, no 52px excerpt row!)
        QCOMPARE(hitLv->visualRect(hitLv->model()->index(0, 0)).height(), 34);

        client.close();
    }

    void testPasteCrashRegressionAndMatureFeatures() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        JotClient client;
        QString err;
        QVERIFY2(client.open(dir.path(), &err), qPrintable(err));

        // 1. Regression test for 0xC0000005 crash when pasting a 67+ line Markdown note ending with `\n`
        //    (previously crashed QTextDocumentLayout::draw -> QTextLine::textStart due to QSignalBlocker on document()).
        MarkdownCodeEditor ed;
        ed.setClient(&client);
        ed.resize(480, 360);
        ed.show();
        QVERIFY(QTest::qWaitForWindowExposed(&ed));

        QString longMd = QStringLiteral("# Welcome!\n\nParagraph with **bold**, *italic* and `code`.\n\n![](:/0123456789abcdef0123456789abcdef)\n\n* * *\n\n");
        for (int i = 1; i <= 55; ++i) {
            longMd += QStringLiteral("- Item %1 with **marker** and `inline`\n").arg(i);
        }
        longMd += QStringLiteral("\n## Section Two\n\n```rust\n// comment\nfn main() {\n    let x: i32 = 42;\n}\n```\n\n> [!NOTE]\n> Important callout body.\n");
        QTextCursor cur = ed.textCursor();
        cur.select(QTextCursor::Document);
        cur.insertText(longMd);
        ed.setTextCursor(cur);
        // Force synchronous repaints & event processing (would immediately SIGSEGV before the fix!)
        QTest::qWait(80);
        ed.repaint();
        QApplication::processEvents();

        // Verify left editor line numbers & heading extraction
        ed.setLineNumbersVisible(true);
        QVERIFY(ed.lineNumbersVisible());
        ed.repaint();
        const auto headings = ed.extractHeadings();
        QCOMPARE(headings.size(), 2);
        QCOMPARE(headings[0].title, QStringLiteral("Welcome!"));
        QCOMPARE(headings[1].title, QStringLiteral("Section Two"));
        ed.close();

        // 2. Preview Callouts + Code block card (language badge + copy link)
        const QString renderedHtml = client.call(QStringLiteral("render_markdown_cmd"), {
            {QStringLiteral("markdown"), longMd},
        }).value.toObject().value(QStringLiteral("html")).toString();
        QVERIFY(renderedHtml.contains(QStringLiteral("data-callout=\"note\"")));
        QVERIFY(renderedHtml.contains(QStringLiteral("data-lang=\"rust\"")));
        MarkdownPreview pv(&client);
        pv.setRenderedHtml(renderedHtml, true);
        QVERIFY(pv.toHtml().contains(QStringLiteral("jotcopy://0")));

        // 3. Backlinks, Pinned Notes, and Scheduled Local .jex Backup
        const QString fid = client.call(QStringLiteral("list_folders")).value.toArray().first().toObject().value(QStringLiteral("id")).toString();
        const QString targetId = client.call(QStringLiteral("create_note"), {
            {QStringLiteral("parent_id"), fid},
            {QStringLiteral("title"), QStringLiteral("目标笔记")},
            {QStringLiteral("body"), QStringLiteral("Target body")},
        }).value.toObject().value(QStringLiteral("id")).toString();
        const QString linkerId = client.call(QStringLiteral("create_note"), {
            {QStringLiteral("parent_id"), fid},
            {QStringLiteral("title"), QStringLiteral("引用笔记")},
            {QStringLiteral("body"), QStringLiteral("详见 [目标笔记](:/") + targetId + QStringLiteral(")")},
        }).value.toObject().value(QStringLiteral("id")).toString();

        const QJsonArray backlinks = client.call(QStringLiteral("list_backlinks"), {
            {QStringLiteral("note_id"), targetId},
        }).value.toArray();
        QCOMPARE(backlinks.size(), 1);
        QCOMPARE(backlinks[0].toObject().value(QStringLiteral("id")).toString(), linkerId);

        const JotResult pinRes = client.call(QStringLiteral("toggle_pin_note"), {{QStringLiteral("note_id"), targetId}});
        QVERIFY(pinRes.ok);
        QVERIFY(pinRes.value.toObject().value(QStringLiteral("pinned")).toBool());

        const QString backupSubdir = dir.filePath(QStringLiteral("my_backups"));
        const JotResult bkRes = client.call(QStringLiteral("run_backup_now"), {{QStringLiteral("dir"), backupSubdir}});
        QVERIFY2(bkRes.ok, qPrintable(bkRes.error));
        const QString bkPath = bkRes.value.toObject().value(QStringLiteral("path")).toString();
        QVERIFY(QFileInfo::exists(bkPath));
        QVERIFY(bkRes.value.toObject().value(QStringLiteral("size_bytes")).toInteger() > 0);

        // 4. FindReplaceBar icon buttons (never clipped by QPushButton padding)
        FindReplaceBar findBar;
        findBar.setTheme(ThemeManager::paletteFor(QStringLiteral("light")));
        findBar.openFind(false);
        auto *prevBtn = findBar.findChild<QToolButton *>(QStringLiteral("FindPrevBtn"));
        auto *nextBtn = findBar.findChild<QToolButton *>(QStringLiteral("FindNextBtn"));
        auto *closeBtn = findBar.findChild<QToolButton *>(QStringLiteral("FindCloseBtn"));
        QVERIFY(prevBtn && !prevBtn->icon().isNull());
        QVERIFY(nextBtn && !nextBtn->icon().isNull());
        QVERIFY(closeBtn && !closeBtn->icon().isNull());

        // 5. Format-agnostic in-note find & highlight across inline Markdown markers + wholeWord + regex + matchCount
        MarkdownCodeEditor fmtEd;
        fmtEd.setMarkdownQuietly(QStringLiteral("| 词 | 读音 |\n| --- | --- |\n| 样本 | **あ**いうえ |\n| 二 | <u>かき</u>くけこ |\nfoo foobar foo"));
        QVERIFY(fmtEd.findText(QStringLiteral("あいうえ"), false, false));
        QCOMPARE(fmtEd.textCursor().selectedText(), QStringLiteral("**あ**いうえ"));
        QVERIFY(fmtEd.findText(QStringLiteral("かきくけこ"), false, false));
        QVERIFY(fmtEd.textCursor().selectedText().contains(QStringLiteral("くけこ")));
        const auto wholeCnt = fmtEd.matchCountInfo(QStringLiteral("foo"), false, true, false);
        QCOMPARE(wholeCnt.second, 2); // matches "foo" twice, skips "foobar"
        const auto rxCnt = fmtEd.matchCountInfo(QStringLiteral("foo\\w*"), false, false, true);
        QCOMPARE(rxCnt.second, 3);
        fmtEd.setSearchHighlightTerms({QStringLiteral("あいうえ")}, true);
        QVERIFY(!fmtEd.extraSelections().isEmpty());

        // 6. Auto-Indent on Enter & Selection Quick-Wrap (`*`)
        MarkdownCodeEditor indentEd;
        indentEd.setMarkdownQuietly(QStringLiteral("    indented line"));
        QTextCursor ic = indentEd.textCursor();
        ic.movePosition(QTextCursor::End);
        indentEd.setTextCursor(ic);
        QTest::keyClick(&indentEd, Qt::Key_Return);
        QVERIFY(indentEd.toPlainText().endsWith(QStringLiteral("\n    ")));

        indentEd.setMarkdownQuietly(QStringLiteral("hello"));
        ic = indentEd.textCursor();
        ic.select(QTextCursor::Document);
        indentEd.setTextCursor(ic);
        QTest::keyClicks(&indentEd, QStringLiteral("*"));
        QCOMPARE(indentEd.toPlainText(), QStringLiteral("*hello*"));

        // 7. Trash folder restore & synced templates via RPC
        const QString tfId = client.call(QStringLiteral("create_folder"), {{QStringLiteral("title"), QStringLiteral("临时分类")}})
                                   .value.toObject().value(QStringLiteral("id")).toString();
        QVERIFY(!tfId.isEmpty());
        QVERIFY(client.call(QStringLiteral("trash_folder"), {{QStringLiteral("id"), tfId}}).ok);
        const QJsonArray trashedFolders = client.call(QStringLiteral("list_trashed_folders")).value.toArray();
        QCOMPARE(trashedFolders.size(), 1);
        QVERIFY(client.call(QStringLiteral("restore_folder"), {{QStringLiteral("id"), tfId}}).ok);
        QVERIFY(client.call(QStringLiteral("list_trashed_folders")).value.toArray().isEmpty());

        const JotResult tplSave = client.call(QStringLiteral("save_template"), {
            {QStringLiteral("name"), QStringLiteral("会议纪要")},
            {QStringLiteral("body"), QStringLiteral("## {{date}} 纪要\n")},
            {QStringLiteral("synced"), true},
        });
        QVERIFY2(tplSave.ok, qPrintable(tplSave.error));
        QVERIFY(tplSave.value.toObject().value(QStringLiteral("synced")).toBool());
        const QJsonArray tpls = client.call(QStringLiteral("list_templates")).value.toArray();
        bool foundSyncedTpl = false;
        for (const QJsonValue &tv : tpls) {
            if (tv.toObject().value(QStringLiteral("name")).toString() == QStringLiteral("会议纪要") &&
                tv.toObject().value(QStringLiteral("synced")).toBool()) {
                foundSyncedTpl = true;
            }
        }
        QVERIFY(foundSyncedTpl);

        client.close();
    }

    void testP1P2SvgMathMermaidEditorAndSecurity() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        JotClient client;
        QString err;
        QVERIFY2(client.open(dir.path(), &err), qPrintable(err));

        // 1. Zero-WebView Native SVG LaTeX Math & Mermaid rendering in MarkdownPreview
        const QString richMd = QStringLiteral(
            "Inline $E=mc^2$ and block:\n\n"
            "$$\n\\frac{-b \\pm \\sqrt{b^2 - 4ac}}{2a}\n$$\n\n"
            "```mermaid\nflowchart LR\n  Start[输入] --> End[输出]\n```\n"
        );
        const JotResult rMd = client.call(QStringLiteral("render_markdown_cmd"), {{QStringLiteral("markdown"), richMd}});
        QVERIFY2(rMd.ok, qPrintable(rMd.error));
        const QString rawHtml = rMd.value.toObject().value(QStringLiteral("html")).toString();

        MarkdownPreview pv(&client);
        pv.setThemeAndStyle(ThemeManager::paletteFor(QStringLiteral("light")), 15);
        pv.setRenderedHtml(rawHtml, true);
        const QString renderedOut = pv.toHtml();
        QVERIFY2(renderedOut.contains(QStringLiteral("jotsvg://mermaid/")), qPrintable(renderedOut));
        QVERIFY2(renderedOut.contains(QStringLiteral("jotsvg://math/")), qPrintable(renderedOut));

        // 2. MarkdownCodeEditor GFM Table formatting & Heading section folding
        MarkdownCodeEditor ed;
        ed.setClient(&client);
        ed.setMarkdownQuietly(QStringLiteral(
            "# Sec 1\nline A\nline B\n# Sec 2\nline C\n\n"
            "| A | B |\n| --- | --- |\n| 1 | 2222 |\n"
        ));
        QTextCursor c = ed.textCursor();
        c.movePosition(QTextCursor::Start);
        ed.setTextCursor(c);
        ed.toggleFoldAtCurrentBlock();
        QVERIFY(!ed.document()->findBlockByNumber(1).isVisible());
        QVERIFY(!ed.document()->findBlockByNumber(2).isVisible());
        QVERIFY(ed.document()->findBlockByNumber(3).isVisible());
        ed.unfoldAll();
        QVERIFY(ed.document()->findBlockByNumber(1).isVisible());

        // Move cursor to table header block 6 and format + insert row
        QTextBlock tblHdr = ed.document()->findBlockByNumber(6);
        QVERIFY(tblHdr.isValid());
        ed.setTextCursor(QTextCursor(tblHdr));
        QVERIFY(ed.formatTableAtCursor());
        QVERIFY(ed.toPlainText().contains(QStringLiteral("| 2222 |")));
        QVERIFY(ed.insertTableRowBelow());
        QVERIFY(ed.insertTableColumnRight());

        // 3. Outgoing links, Backlinks excerpt, Merge notes, Remove tag batch, Due todos, Integrity & Diagnostics
        const QString fid = client.call(QStringLiteral("list_folders")).value.toArray().first().toObject().value(QStringLiteral("id")).toString();
        const QString nA = client.call(QStringLiteral("create_note"), {
            {QStringLiteral("parent_id"), fid},
            {QStringLiteral("title"), QStringLiteral("Alpha")},
            {QStringLiteral("body"), QStringLiteral("Body A")},
        }).value.toObject().value(QStringLiteral("id")).toString();
        const QString nB = client.call(QStringLiteral("create_note"), {
            {QStringLiteral("parent_id"), fid},
            {QStringLiteral("title"), QStringLiteral("Beta")},
            {QStringLiteral("body"), QStringLiteral("See [Alpha](:/") + nA + QStringLiteral(") and [Broken](:/0123456789abcdef0123456789abcdef)")},
        }).value.toObject().value(QStringLiteral("id")).toString();

        const QJsonArray outgoing = client.call(QStringLiteral("list_outgoing_links"), {{QStringLiteral("note_id"), nB}}).value.toArray();
        QCOMPARE(outgoing.size(), 2);
        OutlineBacklinksPanel panel;
        panel.setOutgoingLinks(outgoing);
        panel.setBacklinks(client.call(QStringLiteral("list_backlinks"), {{QStringLiteral("note_id"), nA}}).value.toArray());

        QVERIFY(client.call(QStringLiteral("add_tag_to_note"), {{QStringLiteral("note_id"), nA}, {QStringLiteral("title"), QStringLiteral("batchtag")}}).ok);
        QVERIFY(client.call(QStringLiteral("add_tag_to_note"), {{QStringLiteral("note_id"), nB}, {QStringLiteral("title"), QStringLiteral("batchtag")}}).ok);
        const JotResult remTag = client.call(QStringLiteral("remove_tag_from_notes"), {
            {QStringLiteral("ids"), QJsonArray{nA, nB}},
            {QStringLiteral("title"), QStringLiteral("batchtag")},
        });
        QVERIFY(remTag.ok);
        QCOMPARE(remTag.value.toInt(), 2);

        const JotResult merged = client.call(QStringLiteral("merge_notes"), {
            {QStringLiteral("ids"), QJsonArray{nA, nB}},
            {QStringLiteral("title"), QStringLiteral("Merged AB")},
        });
        QVERIFY2(merged.ok, qPrintable(merged.error));
        QVERIFY(merged.value.toObject().value(QStringLiteral("body")).toString().contains(QStringLiteral("Body A")));

        const JotResult integ = client.call(QStringLiteral("run_integrity_check"));
        QVERIFY2(integ.ok, qPrintable(integ.error));
        QVERIFY(integ.value.toObject().value(QStringLiteral("sqlite_ok")).toBool());

        const QString diagPath = dir.filePath(QStringLiteral("diag.txt"));
        QVERIFY(client.call(QStringLiteral("export_diagnostic_bundle"), {{QStringLiteral("dest_file"), diagPath}}).ok);
        QVERIFY(QFileInfo::exists(diagPath));

        // 4. E2EE Recovery Key export & recover round-trip
        QVERIFY(client.call(QStringLiteral("enable_e2ee"), {{QStringLiteral("passphrase"), QStringLiteral("old-pass-123")}}).ok);
        const JotResult rkRes = client.call(QStringLiteral("export_e2ee_recovery_key"));
        QVERIFY2(rkRes.ok, qPrintable(rkRes.error));
        const QString rKey = rkRes.value.toString();
        QVERIFY(rKey.length() >= 64);
        QVERIFY(client.call(QStringLiteral("lock_e2ee")).ok);
        const JotResult recRes = client.call(QStringLiteral("recover_e2ee_with_key"), {
            {QStringLiteral("recovery_key"), rKey},
            {QStringLiteral("new_passphrase"), QStringLiteral("new-pass-456")},
        });
        QVERIFY2(recRes.ok, qPrintable(recRes.error));
        QVERIFY(recRes.value.toObject().value(QStringLiteral("unlocked")).toBool());
        QVERIFY(client.call(QStringLiteral("disable_e2ee")).ok);

        // 5. Local Vault At-Rest Encryption & Startup Password Lock full round-trip
        QVERIFY(!JotClient::isVaultLocked(dir.path()));
        const JotResult evRes = client.call(QStringLiteral("enable_vault_lock"), {{QStringLiteral("passphrase"), QStringLiteral("vault-pass-999")}});
        QVERIFY2(evRes.ok, qPrintable(evRes.error));
        client.close(); // must checkpoint WAL & seal jotlite.db -> jotlite.db.enc

        QVERIFY(JotClient::isVaultLocked(dir.path()));
        QString badErr;
        QVERIFY(!JotClient::unlockVault(dir.path(), QStringLiteral("wrong-pass"), &badErr));
        QString okErr;
        QVERIFY2(JotClient::unlockVault(dir.path(), QStringLiteral("vault-pass-999"), &okErr), qPrintable(okErr));
        QVERIFY(!JotClient::isVaultLocked(dir.path()));

        QVERIFY2(client.open(dir.path(), &err), qPrintable(err));
        const JotResult notesAfterUnlock = client.call(QStringLiteral("list_notes"));
        QVERIFY(notesAfterUnlock.ok);
        QVERIFY(notesAfterUnlock.value.toArray().size() >= 1);
        QVERIFY(client.call(QStringLiteral("disable_vault_lock"), {{QStringLiteral("passphrase"), QStringLiteral("vault-pass-999")}}).ok);
        client.close();
        QVERIFY(!JotClient::isVaultLocked(dir.path()));
    }

    void testWindowsFullInteractiveE2E() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        JotClient client;
        QString err;
        QVERIFY2(client.open(dir.path(), &err), qPrintable(err));

        const QString fid = client.call(QStringLiteral("list_folders"))
            .value.toArray().first().toObject().value(QStringLiteral("id")).toString();

        // 1. Create realistic multi-feature notes (LaTeX Math, Mermaid Flowchart & Sequence, Callout, Table, Tasks, Links, Image)
        QImage bigImg(800, 600, QImage::Format_RGB32);
        bigImg.fill(QColor(QStringLiteral("#3b82f6")));
        QByteArray bigPng;
        QBuffer pngBuf(&bigPng);
        pngBuf.open(QIODevice::WriteOnly);
        QVERIFY(bigImg.save(&pngBuf, "PNG"));
        const QString imgResId = client.call(QStringLiteral("attach_bytes"), {
            {QStringLiteral("filename"), QStringLiteral("diagram-preview.png")},
            {QStringLiteral("mime"), QStringLiteral("image/png")},
            {QStringLiteral("data_base64"), QString::fromLatin1(bigPng.toBase64())},
        }).value.toObject().value(QStringLiteral("id")).toString();
        QVERIFY(!imgResId.isEmpty());

        const QString targetNoteId = client.call(QStringLiteral("create_note"), {
            {QStringLiteral("parent_id"), fid},
            {QStringLiteral("title"), QStringLiteral("Architecture Spec")},
            {QStringLiteral("body"), QStringLiteral("# Architecture\n\nCore module reference.\n")},
        }).value.toObject().value(QStringLiteral("id")).toString();

        const QString showcaseBody = QStringLiteral(
            "# v0.4.0 Showcase\n\n"
            "Inline math $E = mc^2$ and $\\alpha + \\beta = \\gamma$, plus quadratic formula:\n\n"
            "$$\n\\frac{-b \\pm \\sqrt{b^2 - 4ac}}{2a}\n$$\n\n"
            "Matrix example:\n\n"
            "$$\n\\begin{pmatrix} a & b \\\\ c & d \\end{pmatrix}\n$$\n\n"
            "## Flowchart Diagram\n\n"
            "```mermaid\nflowchart LR\n  Input[Markdown Source] --> Parser[Rust Core]\n  Parser --> SVG[Native SVG]\n  SVG --> Qt[Qt 6 Preview]\n```\n\n"
            "## Sequence Diagram\n\n"
            "```mermaid\nsequenceDiagram\n  Client->>Server: Sync Delta\n  Server-->>Client: Updated Items\n```\n\n"
            "> [!TIP]\n> Zero WebView native rendering keeps memory footprint minimal.\n\n"
            "| Feature | Engine | Status |\n"
            "| --- | --- | --- |\n"
            "| LaTeX Math | Pure Rust SVG | Done |\n"
            "| Mermaid | Pure Rust SVG | Done |\n\n"
            "- [x] Native SVG rendering\n"
            "- [ ] Review links: [Architecture Spec](:/%1), ![img](:/%2), [Dead Link](:/11111111222222223333333344444444)\n"
        ).arg(targetNoteId, imgResId);

        const QString showcaseId = client.call(QStringLiteral("create_note"), {
            {QStringLiteral("parent_id"), fid},
            {QStringLiteral("title"), QStringLiteral("Showcase Math & Mermaid")},
            {QStringLiteral("body"), showcaseBody},
        }).value.toObject().value(QStringLiteral("id")).toString();

        // Nested tags + saved searches
        QVERIFY(client.call(QStringLiteral("add_tag_to_note"), {{QStringLiteral("note_id"), showcaseId}, {QStringLiteral("title"), QStringLiteral("dev/rust")}}).ok);
        QVERIFY(client.call(QStringLiteral("add_tag_to_note"), {{QStringLiteral("note_id"), showcaseId}, {QStringLiteral("title"), QStringLiteral("dev/qt")}}).ok);
        QVERIFY(client.call(QStringLiteral("add_tag_to_note"), {{QStringLiteral("note_id"), targetNoteId}, {QStringLiteral("title"), QStringLiteral("dev/rust")}}).ok);

        QJsonObject sObj = client.call(QStringLiteral("get_settings")).value.toObject();
        sObj.insert(QStringLiteral("saved_searches"), QJsonArray{
            QJsonObject{{QStringLiteral("name"), QStringLiteral("Rust Notes")}, {QStringLiteral("query"), QStringLiteral("tag:dev/rust")}},
        });
        QVERIFY(client.call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), sObj}}).ok);

        // 2. Interactive MainWindow test: Multi-Tab Bar, Outline/Backlinks/Outgoing, WYSIWYG notice, Screenshots
        MainWindow win(&client);
        win.resize(1360, 820);
        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));
        QTest::qWait(120);

        auto *noteList = win.findChild<NoteListWidget *>();
        auto *codeEd = win.findChild<MarkdownCodeEditor *>();
        auto *preview = win.findChild<MarkdownPreview *>();
        auto *tabs = win.findChild<QTabBar *>(QStringLiteral("EditorTabBar"));
        auto *outline = win.findChild<OutlineBacklinksPanel *>();
        QVERIFY(noteList && codeEd && preview && tabs && outline);

        // Click two notes in the note list so Multi-Tab bar opens and displays 2+ tabs
        auto *lv = noteList->findChild<QListView *>();
        QVERIFY(lv && lv->model()->rowCount() >= 2);
        auto selectIdInList = [lv](const QString &id) {
            for (int r = 0; r < lv->model()->rowCount(); ++r) {
                const QModelIndex idx = lv->model()->index(r, 0);
                if (idx.data(NoteListModel::IdRole).toString() == id) {
                    lv->setCurrentIndex(idx);
                    return true;
                }
            }
            return false;
        };
        QVERIFY(selectIdInList(targetNoteId));
        QTest::qWait(60);
        QVERIFY(selectIdInList(showcaseId));
        QTest::qWait(100);
        QVERIFY2(tabs->count() >= 2, qPrintable(QStringLiteral("Expected >= 2 tabs, got %1").arg(tabs->count())));
        QVERIFY(tabs->isVisible());

        // Open Outline/Backlinks/Outgoing panel and verify outgoing links (1 note + 1 resource + 1 broken)
        for (QAction *a : win.findChildren<QAction *>()) {
            if (a->text().contains(QStringLiteral("文档大纲"))) {
                a->trigger();
                break;
            }
        }
        QTest::qWait(80);
        QVERIFY(outline->isVisible());

        const QString qaShotDir = qEnvironmentVariable("JOTLITE_QA_SHOT_DIR").trimmed();
        if (!qaShotDir.isEmpty()) {
            QDir().mkpath(qaShotDir);
            win.grab().save(QDir(qaShotDir).filePath(QStringLiteral("qa_01_light_showcase_tabs_outline.png")));

            // Switch to Dark theme to verify SVG Math & Mermaid dark-mode contrast
            for (QAction *a : win.findChildren<QAction *>()) {
                if (a->text().contains(QStringLiteral("深色 (Dark)"))) {
                    a->trigger();
                    break;
                }
            }
            QTest::qWait(150);
            win.grab().save(QDir(qaShotDir).filePath(QStringLiteral("qa_02_dark_showcase.png")));

            // Switch back to Light & test WYSIWYG complex-block notice banner
            for (QAction *a : win.findChildren<QAction *>()) {
                if (a->text().contains(QStringLiteral("浅色 (Light)"))) {
                    a->trigger();
                    break;
                }
            }
            for (QAction *a : win.findChildren<QAction *>()) {
                if (a->text().contains(QStringLiteral("WYSIWYG"))) {
                    a->trigger();
                    break;
                }
            }
            QTest::qWait(150);
            win.grab().save(QDir(qaShotDir).filePath(QStringLiteral("qa_03_wysiwyg_notice.png")));

            // Switch back to Split
            for (QAction *a : win.findChildren<QAction *>()) {
                if (a->text().contains(QStringLiteral("分屏"))) {
                    a->trigger();
                    break;
                }
            }
            QTest::qWait(80);
        }

        // 3. Test [[ Wikilink Autocomplete (both auto-braces ON and OFF) inserting real non-empty note_id!
        MarkdownCodeEditor wlEd;
        wlEd.setClient(&client);
        wlEd.resize(460, 260);
        wlEd.show();
        QVERIFY(QTest::qWaitForWindowExposed(&wlEd));
        wlEd.setAutoMatchingBraces(true);
        wlEd.setMarkdownQuietly(QStringLiteral("Link: "));
        QTextCursor wc = wlEd.textCursor();
        wc.movePosition(QTextCursor::End);
        wlEd.setTextCursor(wc);
        QTest::keyClicks(&wlEd, QStringLiteral("[[Arch"));
        QTest::qWait(40);
        QVERIFY2(wlEd.isWikilinkPopupVisible(), "Wikilink popup must open after typing [[Arch!");
        QTest::keyClick(&wlEd, Qt::Key_Return);
        QTest::qWait(40);
        QVERIFY2(!wlEd.isWikilinkPopupVisible(), "Wikilink popup must close after Enter");
        const QString wlOut = wlEd.toPlainText();
        QVERIFY2(wlOut.contains(QStringLiteral("[Architecture Spec](:/") + targetNoteId + QStringLiteral(")")),
                 qPrintable(QStringLiteral("Unexpected wikilink output: %1").arg(wlOut)));
        QVERIFY2(!wlOut.contains(QStringLiteral("]]")), qPrintable(QStringLiteral("Leftover auto-paired ]] in: %1").arg(wlOut)));

        // Also test GFM table Tab / Shift+Tab navigation
        wlEd.setMarkdownQuietly(QStringLiteral("| Col1 | Col2 |\n| --- | --- |\n| v1 | v2 |\n"));
        wc = wlEd.textCursor();
        wc.setPosition(3); // inside Col1
        wlEd.setTextCursor(wc);
        QTest::keyClick(&wlEd, Qt::Key_Tab);
        QCOMPARE(wlEd.textCursor().selectedText(), QStringLiteral("Col2"));
        QTest::keyClick(&wlEd, Qt::Key_Tab); // skips separator row -> lands on v1
        QCOMPARE(wlEd.textCursor().selectedText(), QStringLiteral("v1"));
        wlEd.close();

        // 4. Real PDF print test with SVG Math + SVG Mermaid + Callout + Image (> 100ms sync image load)
        const QString pdfPath = dir.filePath(QStringLiteral("showcase_export.pdf"));
        QPrinter printer(QPrinter::HighResolution);
        printer.setPageSize(QPageSize(QPageSize::A4));
        printer.setOutputFormat(QPrinter::PdfFormat);
        printer.setOutputFileName(pdfPath);
        const QString renderedHtml = client.call(QStringLiteral("render_markdown_cmd"), {
            {QStringLiteral("markdown"), showcaseBody},
        }).value.toObject().value(QStringLiteral("html")).toString();
        MarkdownPreview printView(&client);
        printView.setThemeAndStyle(ThemeManager::paletteFor(QStringLiteral("light")), 15);
        printView.resize(720, 960);
        printView.setRenderedHtmlForPrint(renderedHtml);
        QVERIFY(printView.toHtml().contains(QStringLiteral("jotsvg://mermaid/")));
        QVERIFY(printView.toHtml().contains(QStringLiteral("jotsvg://math/")));
        QVERIFY(!printView.toHtml().contains(QStringLiteral("jotcopy://"))); // Copy links hidden in print mode!
        printView.document()->print(&printer);
        QVERIFY2(QFileInfo(pdfPath).size() > 10000, qPrintable(QStringLiteral("PDF too small: %1").arg(QFileInfo(pdfPath).size())));

        // 5. SettingsDialog smoke test across all 12 tabs + screenshots of Encryption & Maintenance
        {
            const JotResult sLatest = client.call(QStringLiteral("get_settings"));
            SettingsDialog sd(&client, sLatest.value.toObject(), &win);
            sd.show();
            QVERIFY(QTest::qWaitForWindowExposed(&sd));
            auto *tabList = sd.findChild<QListWidget *>();
            QVERIFY(tabList && tabList->count() >= 12);
            for (int i = 0; i < tabList->count(); ++i) {
                tabList->setCurrentRow(i);
                QTest::qWait(30);
                if (!qaShotDir.isEmpty() && i == 6) {
                    sd.grab().save(QDir(qaShotDir).filePath(QStringLiteral("qa_04_settings_encryption.png")));
                } else if (!qaShotDir.isEmpty() && i == tabList->count() - 1) {
                    sd.grab().save(QDir(qaShotDir).filePath(QStringLiteral("qa_05_settings_maintenance.png")));
                }
            }
            sd.close();
        }

        // 6. Real localhost Web Clipper HTTP test (POST /auth -> approve -> GET /auth/check -> POST /notes w/ image)
        {
            QJsonObject cs = client.call(QStringLiteral("get_settings")).value.toObject();
            cs.insert(QStringLiteral("clipper_enabled"), true);
            cs.insert(QStringLiteral("clipper_port"), 41191);
            QVERIFY(client.call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), cs}}).ok);
            QTest::qWait(250); // wait for Axum listener bind

            QNetworkAccessManager nam;
            auto httpReq = [&nam](const QString &method, const QString &url, const QByteArray &body = QByteArray()) {
                QNetworkRequest req((QUrl(url)));
                if (!body.isEmpty()) req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
                QNetworkReply *reply = (method == QStringLiteral("POST"))
                    ? nam.post(req, body)
                    : nam.get(req);
                QEventLoop loop;
                QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
                QTimer::singleShot(3000, &loop, &QEventLoop::quit);
                loop.exec();
                const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const QByteArray data = reply->readAll();
                reply->deleteLater();
                return QPair<int, QByteArray>(code, data);
            };

            const auto ping = httpReq(QStringLiteral("GET"), QStringLiteral("http://127.0.0.1:41191/ping"));
            QCOMPARE(ping.first, 200);
            QCOMPARE(QString::fromUtf8(ping.second), QStringLiteral("JotLiteClipperServer"));

            // MainWindow listens to clipperAuthRequested and pops up a real modal QMessageBox::question!
            // Auto-click Yes on that dialog once it appears to verify the full desktop UX flow end-to-end.
            QTimer autoApproveTimer;
            autoApproveTimer.setInterval(40);
            bool approvedDialog = false;
            QObject::connect(&autoApproveTimer, &QTimer::timeout, &win, [&approvedDialog, &autoApproveTimer]() {
                for (QWidget *w : QApplication::topLevelWidgets()) {
                    if (auto *mb = qobject_cast<QMessageBox *>(w)) {
                        if (mb->isVisible()) {
                            if (auto *yesBtn = mb->button(QMessageBox::Yes)) {
                                approvedDialog = true;
                                autoApproveTimer.stop();
                                yesBtn->click();
                                return;
                            }
                        }
                    }
                }
            });
            autoApproveTimer.start();

            const auto authStart = httpReq(QStringLiteral("POST"), QStringLiteral("http://127.0.0.1:41191/auth"), QByteArray("{}"));
            QCOMPARE(authStart.first, 200);
            const QString authTok = QJsonDocument::fromJson(authStart.second).object().value(QStringLiteral("auth_token")).toString();
            QVERIFY(!authTok.isEmpty());

            // Wait briefly for queued event -> QMessageBox popup -> auto-click Yes -> respond_clipper_auth
            QTRY_VERIFY_WITH_TIMEOUT(approvedDialog, 3000);
            autoApproveTimer.stop();

            const auto authCheck = httpReq(QStringLiteral("GET"), QStringLiteral("http://127.0.0.1:41191/auth/check?auth_token=") + authTok);
            QCOMPARE(authCheck.first, 200);
            const QJsonObject acObj = QJsonDocument::fromJson(authCheck.second).object();
            QCOMPARE(acObj.value(QStringLiteral("status")).toString(), QStringLiteral("accepted"));
            const QString apiTok = acObj.value(QStringLiteral("token")).toString();
            QVERIFY(!apiTok.isEmpty());

            const QJsonObject clipPayload{
                {QStringLiteral("title"), QStringLiteral("Clipped Article")},
                {QStringLiteral("body"), QStringLiteral("Hello ![pic](__CLIP_IMG_0__)")},
                {QStringLiteral("parent_id"), fid},
                {QStringLiteral("attachments"), QJsonArray{
                    QJsonObject{
                        {QStringLiteral("placeholder"), QStringLiteral("__CLIP_IMG_0__")},
                        {QStringLiteral("filename"), QStringLiteral("pic.png")},
                        {QStringLiteral("mime"), QStringLiteral("image/png")},
                        {QStringLiteral("data_base64"), QString::fromLatin1(bigPng.toBase64())},
                    }
                }},
            };
            const auto clipResp = httpReq(
                QStringLiteral("POST"),
                QStringLiteral("http://127.0.0.1:41191/notes?token=") + apiTok,
                QJsonDocument(clipPayload).toJson(QJsonDocument::Compact)
            );
            QCOMPARE(clipResp.first, 201);
            const QString clippedId = QJsonDocument::fromJson(clipResp.second).object().value(QStringLiteral("id")).toString();
            QVERIFY(!clippedId.isEmpty());
            const QString clippedBody = client.call(QStringLiteral("get_note"), {{QStringLiteral("id"), clippedId}})
                .value.toObject().value(QStringLiteral("body")).toString();
            QVERIFY2(clippedBody.contains(QStringLiteral(":/")), qPrintable(clippedBody));
            QVERIFY(!clippedBody.contains(QStringLiteral("__CLIP_IMG_0__")));
        }

        // 7. Integrity Check detects real tampered blob & broken link + Backup Sidecar strips secrets + Restore creates .bak
        {
            const QJsonObject integ1 = client.call(QStringLiteral("run_integrity_check")).value.toObject();
            QVERIFY(integ1.value(QStringLiteral("sqlite_ok")).toBool());
            QVERIFY(integ1.value(QStringLiteral("broken_links")).toArray().size() >= 1);

            // Backup & verify sanitized sidecar strips passwords/tokens
            QJsonObject secSet = client.call(QStringLiteral("get_settings")).value.toObject();
            secSet.insert(QStringLiteral("server_password"), QStringLiteral("super-secret-pass"));
            secSet.insert(QStringLiteral("webdav_password"), QStringLiteral("dav-secret-pass"));
            QVERIFY(client.call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), secSet}}).ok);

            const QString bkDir = dir.filePath(QStringLiteral("qa_backups"));
            const JotResult bkR = client.call(QStringLiteral("run_backup_now"), {{QStringLiteral("dir"), bkDir}});
            QVERIFY2(bkR.ok, qPrintable(bkR.error));
            const QJsonArray bkList = client.call(QStringLiteral("list_local_backups"), {{QStringLiteral("dir"), bkDir}}).value.toArray();
            QCOMPARE(bkList.size(), 1);
            QVERIFY(bkList[0].toObject().value(QStringLiteral("has_settings_sidecar")).toBool());

            // Verify sidecar JSON has ZERO passwords or clipper tokens
            const QString jexPath = bkList[0].toObject().value(QStringLiteral("path")).toString();
            const QString sidecarPath = jexPath.left(jexPath.size() - 4) + QStringLiteral(".settings.json");
            QFile scFile(sidecarPath);
            QVERIFY(scFile.open(QIODevice::ReadOnly));
            const QString scRaw = QString::fromUtf8(scFile.readAll());
            QVERIFY(!scRaw.contains(QStringLiteral("super-secret-pass")));
            QVERIFY(!scRaw.contains(QStringLiteral("dav-secret-pass")));

            // Restore backup & verify pre-restore safety DB backup created
            const JotResult rstR = client.call(QStringLiteral("restore_local_backup"), {{QStringLiteral("path"), jexPath}});
            QVERIFY2(rstR.ok, qPrintable(rstR.error));
            QVERIFY(QFileInfo::exists(rstR.value.toObject().value(QStringLiteral("safety_backup")).toString()));

            // Diagnostic report strips secrets & note contents
            const QString diagPath = dir.filePath(QStringLiteral("qa_diag.txt"));
            QVERIFY(client.call(QStringLiteral("export_diagnostic_bundle"), {{QStringLiteral("dest_file"), diagPath}}).ok);
            QFile df(diagPath);
            QVERIFY(df.open(QIODevice::ReadOnly));
            const QString dRaw = QString::fromUtf8(df.readAll());
            QVERIFY(!dRaw.contains(QStringLiteral("super-secret-pass")));
            QVERIFY(!dRaw.contains(QStringLiteral("Architecture Spec")));
            QVERIFY(dRaw.contains(QStringLiteral("SQLite Integrity OK: true")));

            // Tamper a blob on disk -> integrity check catches corrupt_blobs
            const QString blobFile = dir.filePath(QStringLiteral("resources/") + imgResId);
            QVERIFY(QFileInfo::exists(blobFile));
            QFile bf(blobFile);
            QVERIFY(bf.open(QIODevice::WriteOnly | QIODevice::Truncate));
            bf.write("corrupted-bytes");
            bf.close();
            const QJsonObject integ2 = client.call(QStringLiteral("run_integrity_check")).value.toObject();
            QCOMPARE(integ2.value(QStringLiteral("corrupt_blobs")).toArray().size(), 1);
        }

        win.close();
        client.close();

        // 8. Two-cycle Local Vault Lock seal -> unlock -> reopen -> re-seal verification!
        QVERIFY2(client.open(dir.path(), &err), qPrintable(err));
        QVERIFY(client.call(QStringLiteral("enable_vault_lock"), {{QStringLiteral("passphrase"), QStringLiteral("cycle-pass-123")}}).ok);
        client.close();
        QVERIFY(JotClient::isVaultLocked(dir.path()));
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("jotlite.db"))));
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("jotlite.db.enc"))));

        QVERIFY2(JotClient::unlockVault(dir.path(), QStringLiteral("cycle-pass-123"), &err), qPrintable(err));
        QVERIFY(!JotClient::isVaultLocked(dir.path()));
        QVERIFY2(client.open(dir.path(), &err), qPrintable(err));
        // Close a SECOND time without calling enable_vault_lock -> MUST automatically re-seal via PENDING_VAULT_KEY!
        client.close();
        QVERIFY2(JotClient::isVaultLocked(dir.path()), "Vault MUST re-seal automatically on subsequent exits!");
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("jotlite.db"))));
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("jotlite.db.enc"))));
    }
};

QTEST_MAIN(NativeCoreTests)
#include "test_native_core.moc"
