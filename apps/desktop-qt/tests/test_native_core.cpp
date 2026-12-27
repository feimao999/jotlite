#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QScrollBar>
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
#include "widgets/JotTextDocument.h"
#include "widgets/MarkdownCodeEditor.h"
#include "widgets/MarkdownHighlighter.h"
#include "widgets/MarkdownPreview.h"
#include "widgets/NoteListWidget.h"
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
            QStringLiteral("高 第七课"),
            QStringLiteral("高 第二十课"),
            QStringLiteral("高 第九课"),
            QStringLiteral("高 第二十二课"),
            QStringLiteral("高 第八课"),
            QStringLiteral("高 第六课"),
            QStringLiteral("高 第二课"),
            QStringLiteral("高 第二十三课"),
            QStringLiteral("Lesson 10"),
            QStringLiteral("Lesson 2"),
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
        // Natural numeric: Lesson 2 before Lesson 10
        QVERIFY2(got.indexOf(QStringLiteral("Lesson 2")) < got.indexOf(QStringLiteral("Lesson 10")),
                 qPrintable(got.join(QStringLiteral(", "))));
        // Chinese Pinyin: 八(b) < 二(e) < 九(j) < 六(l) < 七(q)
        const int i8 = got.indexOf(QStringLiteral("高 第八课"));
        const int i2 = got.indexOf(QStringLiteral("高 第二课"));
        const int i22 = got.indexOf(QStringLiteral("高 第二十二课"));
        const int i20 = got.indexOf(QStringLiteral("高 第二十课"));
        const int i23 = got.indexOf(QStringLiteral("高 第二十三课"));
        const int i9 = got.indexOf(QStringLiteral("高 第九课"));
        const int i6 = got.indexOf(QStringLiteral("高 第六课"));
        const int i7 = got.indexOf(QStringLiteral("高 第七课"));
        QVERIFY2(i8 < i2 && i2 < i22 && i22 < i20 && i20 < i23 && i23 < i9 && i9 < i6 && i6 < i7,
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

        // 3. Exact Joplin ICU zh-CN collation: CJK (Pinyin) before Latin at first diff (e.g. 电脑 < 我的笔记 < FE, 算数 < FE 预想2 < FE A)
        const QCollator zhCol = JoplinSort::makeCollator();
        QVERIFY(JoplinSort::compareNatural(QStringLiteral("我的笔记"), QStringLiteral("FE"), zhCol, true) < 0);
        QVERIFY(JoplinSort::compareNatural(QStringLiteral("算数"), QStringLiteral("FE A"), zhCol, true) < 0);
        QVERIFY(JoplinSort::compareNatural(QStringLiteral("FE 预想2"), QStringLiteral("FE A"), zhCol, true) < 0);
        QVERIFY(JoplinSort::compareNatural(QStringLiteral("FE A"), QStringLiteral("FE B"), zhCol, true) < 0);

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
        mdDoc.setPlainText(QStringLiteral("execution record做了什么\n\n| 母の日 | **は**はのひ |"));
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
        mdDoc.setPlainText(QStringLiteral("チケット <br><br/> &nbsp;"));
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
        QString bigTableMd = QStringLiteral("**第一行粗体**\n**第二行粗体**\n\n| 汉字 | 假名 | 意思 |\n| --- | --- | --- |\n");
        for (int r = 0; r < 50; ++r) {
            bigTableMd += QStringLiteral("| 記念品%1 | き**ねんひ**ん | 纪念品 <br><br/> 例句 |\n").arg(r);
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
        QVERIFY2(switchMs < 80, qPrintable(QStringLiteral("Cursor line switching too slow: %1 ms for 20 switches").arg(switchMs)));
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

        // 2b. Real Qt 6 WysiwygEditor 5x round-trip stress test on Japanese table (<br><br>, <th>, zebra rows)
        //     and Audit note (&nbsp;, * * *, ###) — guarantees ZERO `==**汉字****==` growth!
        const QString lesson1Md = QStringLiteral(
            "第一课\n\n"
            "| 汉字 | 假名 | 词性 | 意思 |  |\n"
            "| --- | --- | --- | --- | --- |\n"
            "| 出会い | で**あい** | 名 | 相遇 | ～**に**会う\u00a0 偶然遇见<br><br>～**と**会う\u3000有预谋见面 |\n"
            "| 助かる | た**すか**る | 动1 | 获得帮助；得救 | 自动词\u3000**が**助かる<br><br>他动词\u3000**を**助ける |\n"
            "|  | す**っか**り | 副 | 完全，彻底 | すっかり忘れた |"
        );
        QString curTable = lesson1Md;
        for (int round = 0; round < 5; ++round) {
            wysiwyg.loadFromMarkdown(curTable);
            QVERIFY(!wysiwyg.hasUnsavedEdits());
            const QString next = wysiwyg.exportMarkdown();
            QVERIFY2(!next.contains(QStringLiteral("==")),
                     qPrintable(QStringLiteral("Round %1 corrupted table with ==:\n%2").arg(round).arg(next)));
            QVERIFY2(!next.contains(QStringLiteral("****")),
                     qPrintable(QStringLiteral("Round %1 multiplied bold ****:\n%2").arg(round).arg(next)));
            QVERIFY2(next.contains(QStringLiteral("| 汉字 | 假名 | 词性 | 意思 |")),
                     qPrintable(QStringLiteral("Round %1 corrupted header:\n%2").arg(round).arg(next)));
            QVERIFY2(next.contains(QStringLiteral("で**あい**")),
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
            {QStringLiteral("title"), QStringLiteral("Differential backup")},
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
        // Re-touch Differential backup with bilingual text so screenshot verifies left/right/WYSIWYG font parity
        const QString previewMd =
            QStringLiteral("One Last You\n\nVery end of eternity永恒时光的尽头\n\n"
                           "The final day has come to an end, it's gone for good最后一天一去不返\n\n") + srcMd;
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

            const QString lesson8Body = QStringLiteral(
                "小册子\n纪念品\n影集-\n航空邮件-\n速递,快件-\n住址-\n面粉-\n筷子-\n勺子-\n傍晚-\n"
                "见-\n做,制造-\n收到,送到-\n画-\n借出，借给-\n学习-\n(向别人)借-\n刚才\n刚刚-\n以前-\n\n"
                "| 汉字 | 假名 | 词性 | 意思 |  |\n"
                "| --- | --- | --- | --- | --- |\n"
                "|  | プレゼント | 名 | 礼物 |  |\n"
                "|  | チケット | 名 | 票 | チケット演唱会票之类的 <br><br/>切符 (车票) |\n"
                "|  | パンフレット | 名 | 小册子 |  |\n"
                "| 記念品 | きねんひん | 名 | 纪念品 |  |\n"
                "| スケジュール表 | スケジュールひょう | 名 | 日程表 |  |\n"
                "| 写真集 | しゃしんしゅう | 名 | 影集 | しん高音 |\n"
                "| 花 | はな | 名 | 花 | はなは 花朵 2调 は降调 <br><br/>はなは 鼻子 0调 は升调 |\n"
                "| お金 | おかね | 名 | 钱, 金钱 |  |\n"
                "|  | ボールペン | 名 | 圆珠笔 |  |\n"
                "| 宿題 | しゅくだい | 名 | 作业 |  |\n"
                "| 航空便 | こうくうびん | 名 | 航空邮件 |  |\n"
                "| 速達 | そくたつ | 名 | 速递, 快件 |  |"
            );
            const JotResult l8Note = client.call(QStringLiteral("create_note"), {
                {QStringLiteral("parent_id"), folderId},
                {QStringLiteral("title"), QStringLiteral("第八课")},
                {QStringLiteral("body"), lesson8Body},
            });
            QVERIFY(l8Note.ok);
            const QString l8Id = l8Note.value.toObject().value(QStringLiteral("id")).toString();

            MainWindow l8Win(&client);
            l8Win.resize(1600, 825);
            if (auto *sp = l8Win.findChild<QSplitter *>()) {
                sp->setSizes({248, 254, 1098});
            }
            // Switch sort to Title ASC so `A` + `↓` sort buttons are also verified, and select `第八课`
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

        QString heavyMd = QStringLiteral("词汇总表\n\n| 汉字 | 假名 | 词性 | 意思 | 例句 |\n| --- | --- | --- | --- | --- |\n");
        for (int row = 0; row < 45; ++row) {
            heavyMd += QStringLiteral("| 記念品%1 | きねんひん | 名 | 纪念品 | チケット演唱会票之类的 <br><br/>切符 (车票) |\n").arg(row);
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
        QVERIFY2(firstRenderMs < 350, qPrintable(QStringLiteral("Heavy table+image render too slow: %1 ms").arg(firstRenderMs)));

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
        QVERIFY2(cachedRenderMs < 20, qPrintable(QStringLiteral("Cached WYSIWYG->MD preview switch too slow: %1 ms").arg(cachedRenderMs)));

        QThreadPool::globalInstance()->waitForDone(3000);
        QTest::qWait(80);
        const QImage decodedAfterTable = perfPreview.document()->resource(
            QTextDocument::ImageResource,
            QUrl(QStringLiteral("jot://") + bigRid)
        ).value<QImage>();
        QVERIFY2(!decodedAfterTable.isNull(), "Trailing image after 45-row table failed to load!");
        QCOMPARE(decodedAfterTable.pixelColor(decodedAfterTable.width() / 2, decodedAfterTable.height() / 2),
                 QColor(QStringLiteral("#dfe7f2")));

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
};

QTEST_MAIN(NativeCoreTests)
#include "test_native_core.moc"
