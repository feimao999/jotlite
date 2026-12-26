#include <QBuffer>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "MainWindow.h"
#include "core/DateFormatter.h"
#include "core/I18n.h"
#include "core/JoplinSort.h"
#include "core/JotClient.h"
#include "core/KeymapManager.h"
#include "core/ThemeManager.h"
#include "dialogs/SettingsDialog.h"
#include "platform/SingleInstanceGuard.h"
#include "widgets/JotTextDocument.h"
#include "widgets/MarkdownCodeEditor.h"
#include "widgets/MarkdownHighlighter.h"
#include "widgets/NoteListWidget.h"
#include "widgets/SidebarWidget.h"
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
            QVERIFY(docCss.contains(QStringLiteral("line-height: 24px;")));
            QVERIFY(docCss.contains(QStringLiteral("line-height: 20px;")));
        }
        QCOMPARE(ThemeManager::paletteFor(QStringLiteral("light")).bgSelectedFocused, QStringLiteral("#cbdaf1"));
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
                if (fr.format.fontPointSize() > 0.0 && fr.format.fontPointSize() < 0.5) return true;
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
        }
        win.close();
        client.close();
    }
};

QTEST_MAIN(NativeCoreTests)
#include "test_native_core.moc"
