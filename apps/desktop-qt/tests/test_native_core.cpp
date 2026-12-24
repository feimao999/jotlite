#include <QBuffer>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "MainWindow.h"
#include "core/DateFormatter.h"
#include "core/JotClient.h"
#include "core/KeymapManager.h"
#include "core/ThemeManager.h"
#include "dialogs/SettingsDialog.h"
#include "widgets/JotTextDocument.h"
#include "widgets/MarkdownHighlighter.h"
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
            const QString docCss = ThemeManager::buildDocumentCss(p, 14);
            QVERIFY(docCss.contains(QStringLiteral("blockquote")));
        }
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

        // 3. Seed sample todo & note, render real MainWindow + SettingsDialog
        const JotResult foldersRes = client.call(QStringLiteral("list_folders"));
        const QString folderId = foldersRes.value.toArray().first().toObject().value(QStringLiteral("id")).toString();
        client.call(QStringLiteral("create_todo"), {
            {QStringLiteral("parent_id"), folderId},
            {QStringLiteral("title"), QStringLiteral("测试待办事项")},
            {QStringLiteral("body"), srcMd},
        });

        qApp->setWindowIcon(QIcon(QStringLiteral(":/icon.png")));
        MainWindow win(&client);
        win.resize(1200, 760);
        win.show();
        QTest::qWait(150);

        const QString shotDir = qEnvironmentVariable("JOTLITE_SHOT_DIR").trimmed();
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            win.grab().save(QDir(shotDir).filePath(QStringLiteral("qt_light_split.png")));

            // Switch to WYSIWYG Rich Text mode via menu action and capture
            for (QAction *a : win.findChildren<QAction *>()) {
                if (a->text().contains(QStringLiteral("WYSIWYG"))) {
                    a->trigger();
                    break;
                }
            }
            QTest::qWait(150);
            win.grab().save(QDir(shotDir).filePath(QStringLiteral("qt_wysiwyg.png")));

            // Open SettingsDialog -> Sync tab screenshot
            const JotResult sRes = client.call(QStringLiteral("get_settings"));
            SettingsDialog dlg(&client, sRes.value.toObject(), &win);
            dlg.show();
            QTest::qWait(100);
            dlg.grab().save(QDir(shotDir).filePath(QStringLiteral("qt_settings_general.png")));
            dlg.close();
        }
        win.close();
        client.close();
    }
};

QTEST_MAIN(NativeCoreTests)
#include "test_native_core.moc"
