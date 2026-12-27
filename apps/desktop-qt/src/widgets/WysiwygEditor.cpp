#include "WysiwygEditor.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QInputDialog>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextImageFormat>
#include <QTextList>
#include <QTextTable>
#include <QUrl>

#include "JotTextDocument.h"
#include "core/I18n.h"
#include "core/JotClient.h"

WysiwygEditor::WysiwygEditor(JotClient *client, QWidget *parent)
    : QTextEdit(parent), m_client(client) {
    m_doc = new JotTextDocument(client, this);
    m_doc->setDocumentMargin(22);
    connect(m_doc, &JotTextDocument::imagesUpdated, this, [this]() {
        if (viewport()) viewport()->update();
    });
    setDocument(m_doc);
    setAcceptRichText(true);
    setAcceptDrops(true);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));

    m_syncTimer = new QTimer(this);
    m_syncTimer->setSingleShot(true);
    m_syncTimer->setInterval(500);
    connect(m_syncTimer, &QTimer::timeout, this, [this]() {
        if (!m_loading) {
            emit markdownEdited(exportMarkdown());
        }
    });
    connect(this, &QTextEdit::textChanged, this, [this]() {
        if (!m_loading) {
            m_dirtySinceLoad = true;
            m_syncTimer->start();
        }
    });
}

void WysiwygEditor::setThemeAndStyle(
    const ThemePalette &palette,
    int fontSizePx,
    const QString &customStyleCss,
    const QString &customFamily
) {
    m_palette = palette;
    const QFont f = ThemeManager::editorFont(customFamily, fontSizePx);
    setFont(f);
    m_doc->setDefaultFont(f);
    m_documentCss = ThemeManager::buildDocumentCss(palette, fontSizePx, customStyleCss, customFamily);
    m_doc->setDefaultStyleSheet(m_documentCss);
}

void WysiwygEditor::loadFromMarkdown(const QString &markdown) {
    m_loading = true;
    m_dirtySinceLoad = false;
    m_syncTimer->stop();
    m_doc->resetForNewDocument();
    m_doc->setMaxImageWidth(qMax(240, viewport()->width() - 48));
    m_doc->setDefaultStyleSheet(m_documentCss);

    QString html;
    if (m_client && m_client->isOpen()) {
        const JotResult res = m_client->call(
            QStringLiteral("render_markdown_cmd"),
            QJsonObject{{QStringLiteral("markdown"), markdown}}
        );
        if (res.ok) {
            html = res.value.toObject().value(QStringLiteral("html")).toString();
        }
    }
    if (html.isEmpty() && !markdown.isEmpty()) {
        m_doc->setMarkdown(markdown);
    } else {
        m_doc->setHtml(QStringLiteral("<html><body>") + prepareHtmlForWysiwyg(html) + QStringLiteral("</body></html>"));
    }
    moveCursor(QTextCursor::Start);
    verticalScrollBar()->setValue(0);
    m_loading = false;
}

QString WysiwygEditor::exportMarkdown() const {
    if (!m_client || !m_client->isOpen()) {
        return m_doc->toMarkdown();
    }
    // Preserve Qt task list markers (QTextBlockFormat::MarkerType) as data-checked on <li>
    // so `jot_core::html_to_markdown` emits exact `- [x]` / `- [ ]` lines.
    QString html = m_doc->toHtml();

    // Normalize Qt task checkbox glyphs back to GFM checkboxes if inserted via toolbar
    html.replace(QStringLiteral("<li>☐ "), QStringLiteral("<li class=\"unchecked\">"));
    html.replace(QStringLiteral("<li>☑ "), QStringLiteral("<li class=\"checked\">"));

    const JotResult res = m_client->call(
        QStringLiteral("html_to_markdown"),
        QJsonObject{{QStringLiteral("html"), html}}
    );
    if (res.ok) {
        return res.value.toString();
    }
    return m_doc->toMarkdown();
}

QString WysiwygEditor::prepareHtmlForWysiwyg(const QString &renderedHtml) const {
    QString out = renderedHtml;
    // Convert GFM checkbox inputs into editable list items that round-trip cleanly.
    static const QRegularExpression checkedRe(
        QStringLiteral("<input\\b[^>]*checked[^>]*>"),
        QRegularExpression::CaseInsensitiveOption
    );
    static const QRegularExpression uncheckedRe(
        QStringLiteral("<input\\b[^>]*type=[\"']checkbox[\"'][^>]*>"),
        QRegularExpression::CaseInsensitiveOption
    );
    out.replace(checkedRe, QStringLiteral("☑ "));
    out.replace(uncheckedRe, QStringLiteral("☐ "));
    out.replace(QStringLiteral("<li>☑ "), QStringLiteral("<li style=\"list-style-type:none;\">☑ "));
    out.replace(QStringLiteral("<li>☐ "), QStringLiteral("<li style=\"list-style-type:none;\">☐ "));

    // Stretch GFM tables to full width and apply Joplin alternating zebra row background onto <td> cells
    // (neutral gray is safely ignored by html_to_markdown so round-tripping never turns row shading into ==highlight==).
    static const QRegularExpression tableOpenRe(
        QStringLiteral("<table(\\s[^>]*)?>"),
        QRegularExpression::CaseInsensitiveOption
    );
    {
        QString tblOut;
        int tPos = 0;
        auto tIt = tableOpenRe.globalMatch(out);
        while (tIt.hasNext()) {
            const auto tm = tIt.next();
            tblOut += out.mid(tPos, tm.capturedStart() - tPos);
            const QString tag = tm.captured(0);
            if (tag.contains(QStringLiteral("width="), Qt::CaseInsensitive)) {
                tblOut += tag;
            } else {
                tblOut += QStringLiteral("<table width=\"100%\"") + tm.captured(1) + QStringLiteral(">");
            }
            tPos = static_cast<int>(tm.capturedEnd());
        }
        tblOut += out.mid(tPos);
        out = tblOut;
    }

    const QString zebraBg = m_palette.isDark ? QStringLiteral("#262a31") : QStringLiteral("#f7f7f7");
    static const QRegularExpression tbodyRe(
        QStringLiteral("<tbody\\b[^>]*>([\\s\\S]*?)</tbody>"),
        QRegularExpression::CaseInsensitiveOption
    );
    static const QRegularExpression trBlockRe(
        QStringLiteral("<tr(\\s[^>]*)?>([\\s\\S]*?)</tr>"),
        QRegularExpression::CaseInsensitiveOption
    );
    static const QRegularExpression tdOpenRe(
        QStringLiteral("<td(\\s[^>]*)?>"),
        QRegularExpression::CaseInsensitiveOption
    );
    QString zebraOut;
    int pos = 0;
    auto tbIt = tbodyRe.globalMatch(out);
    while (tbIt.hasNext()) {
        const auto m = tbIt.next();
        zebraOut += out.mid(pos, m.capturedStart() - pos);
        const QString inner = m.captured(1);
        QString styledInner;
        int rPos = 0;
        int rowIdx = 0;
        auto rIt = trBlockRe.globalMatch(inner);
        while (rIt.hasNext()) {
            const auto rm = rIt.next();
            styledInner += inner.mid(rPos, rm.capturedStart() - rPos);
            ++rowIdx;
            if (rowIdx % 2 == 0) {
                QString rowCells = rm.captured(2);
                rowCells.replace(tdOpenRe, QStringLiteral("<td bgcolor=\"%1\"\\1>").arg(zebraBg));
                styledInner += QStringLiteral("<tr>") + rowCells + QStringLiteral("</tr>");
            } else {
                styledInner += rm.captured(0);
            }
            rPos = static_cast<int>(rm.capturedEnd());
        }
        styledInner += inner.mid(rPos);
        zebraOut += QStringLiteral("<tbody>") + styledInner + QStringLiteral("</tbody>");
        pos = static_cast<int>(m.capturedEnd());
    }
    zebraOut += out.mid(pos);
    out = zebraOut;

    return out;
}

void WysiwygEditor::setHeadingLevel(int level) {
    QTextCursor c = textCursor();
    c.beginEditBlock();
    QTextBlockFormat bf = c.blockFormat();
    bf.setHeadingLevel(qBound(0, level, 6));
    c.setBlockFormat(bf);

    QTextCharFormat cf;
    if (level == 0) {
        cf.setFontWeight(QFont::Normal);
        cf.setProperty(QTextFormat::FontSizeAdjustment, 0);
    } else {
        cf.setFontWeight(QFont::DemiBold);
        const int adj = qMax(0, 4 - level);
        cf.setProperty(QTextFormat::FontSizeAdjustment, adj);
    }
    c.select(QTextCursor::BlockUnderCursor);
    c.mergeCharFormat(cf);
    c.clearSelection();
    c.endEditBlock();
    setTextCursor(c);
    setFocus();
}

void WysiwygEditor::toggleList(QTextListFormat::Style style, bool taskList) {
    QTextCursor c = textCursor();
    c.beginEditBlock();
    if (c.currentList()) {
        QTextBlockFormat bf = c.blockFormat();
        bf.setObjectIndex(-1);
        c.setBlockFormat(bf);
    } else {
        QTextListFormat lf;
        lf.setStyle(style);
        c.createList(lf);
        if (taskList) {
            c.movePosition(QTextCursor::StartOfBlock);
            c.insertText(QStringLiteral("☐ "));
        }
    }
    c.endEditBlock();
    setTextCursor(c);
    setFocus();
}

void WysiwygEditor::applyAction(const QString &action, const QString &dateTimeText) {
    if (action == QStringLiteral("undo")) { undo(); return; }
    if (action == QStringLiteral("redo")) { redo(); return; }
    if (action == QStringLiteral("pasteAsText")) { pasteAsText(); return; }

    QTextCursor c = textCursor();
    QTextCharFormat cf = c.charFormat();

    if (action == QStringLiteral("bold")) {
        QTextCharFormat f;
        f.setFontWeight(cf.fontWeight() >= QFont::Bold ? QFont::Normal : QFont::Bold);
        mergeCurrentCharFormat(f);
    } else if (action == QStringLiteral("italic")) {
        QTextCharFormat f;
        f.setFontItalic(!cf.fontItalic());
        mergeCurrentCharFormat(f);
    } else if (action == QStringLiteral("underline")) {
        QTextCharFormat f;
        f.setFontUnderline(!cf.fontUnderline());
        mergeCurrentCharFormat(f);
    } else if (action == QStringLiteral("strike")) {
        QTextCharFormat f;
        f.setFontStrikeOut(!cf.fontStrikeOut());
        mergeCurrentCharFormat(f);
    } else if (action == QStringLiteral("highlight")) {
        QTextCharFormat f;
        const bool hasBg = (cf.background().style() != Qt::NoBrush && cf.background().color().alpha() > 0);
        if (hasBg) {
            f.clearBackground();
            f.clearForeground();
        } else {
            f.setBackground(QColor(m_palette.markBg));
            f.setForeground(QColor(m_palette.markFg));
        }
        mergeCurrentCharFormat(f);
    } else if (action == QStringLiteral("superscript")) {
        QTextCharFormat f;
        f.setVerticalAlignment(
            cf.verticalAlignment() == QTextCharFormat::AlignSuperScript
                ? QTextCharFormat::AlignNormal
                : QTextCharFormat::AlignSuperScript
        );
        mergeCurrentCharFormat(f);
    } else if (action == QStringLiteral("subscript")) {
        QTextCharFormat f;
        f.setVerticalAlignment(
            cf.verticalAlignment() == QTextCharFormat::AlignSubScript
                ? QTextCharFormat::AlignNormal
                : QTextCharFormat::AlignSubScript
        );
        mergeCurrentCharFormat(f);
    } else if (action == QStringLiteral("clearFormat")) {
        QTextCharFormat plain;
        c.setCharFormat(plain);
        QTextBlockFormat bf;
        c.setBlockFormat(bf);
        setTextCursor(c);
    } else if (action == QStringLiteral("inlineCode")) {
        QTextCharFormat f;
        f.setFontFamilies({QStringLiteral("Consolas"), QStringLiteral("monospace")});
        f.setBackground(QColor(m_palette.bgCode));
        mergeCurrentCharFormat(f);
    } else if (action == QStringLiteral("codeBlock")) {
        c.insertHtml(QStringLiteral("<pre><code>code</code></pre><p></p>"));
    } else if (action == QStringLiteral("link")) {
        bool ok = false;
        const QString url = QInputDialog::getText(
            this, L("插入超链接", "Insert Link"), L("链接地址 (URL):", "URL:"),
            QLineEdit::Normal, QStringLiteral("https://"), &ok
        );
        if (ok && !url.trimmed().isEmpty()) {
            const QString label = c.hasSelection() ? c.selectedText() : url.trimmed();
            c.insertHtml(QStringLiteral("<a href=\"%1\">%2</a>").arg(url.trimmed().toHtmlEscaped(), label.toHtmlEscaped()));
        }
    } else if (action == QStringLiteral("bulletList")) {
        toggleList(QTextListFormat::ListDisc, false);
    } else if (action == QStringLiteral("orderedList")) {
        toggleList(QTextListFormat::ListDecimal, false);
    } else if (action == QStringLiteral("taskList")) {
        toggleList(QTextListFormat::ListDisc, true);
    } else if (action == QStringLiteral("quote")) {
        QTextBlockFormat bf = c.blockFormat();
        bf.setLeftMargin(bf.leftMargin() > 0 ? 0 : 20);
        c.setBlockFormat(bf);
    } else if (action == QStringLiteral("table")) {
        QTextTableFormat tf;
        tf.setBorder(1);
        tf.setCellPadding(6);
        tf.setCellSpacing(0);
        c.insertTable(3, 2, tf);
    } else if (action == QStringLiteral("tableAddRowAbove") ||
               action == QStringLiteral("tableAddRowBelow") ||
               action == QStringLiteral("tableAddColLeft") ||
               action == QStringLiteral("tableAddColRight") ||
               action == QStringLiteral("tableDelRow") ||
               action == QStringLiteral("tableDelCol")) {
        if (QTextTable *table = c.currentTable()) {
            const QTextTableCell cell = table->cellAt(c);
            if (action == QStringLiteral("tableAddRowAbove")) table->insertRows(cell.row(), 1);
            else if (action == QStringLiteral("tableAddRowBelow")) table->insertRows(cell.row() + 1, 1);
            else if (action == QStringLiteral("tableAddColLeft")) table->insertColumns(cell.column(), 1);
            else if (action == QStringLiteral("tableAddColRight")) table->insertColumns(cell.column() + 1, 1);
            else if (action == QStringLiteral("tableDelRow") && table->rows() > 1) table->removeRows(cell.row(), 1);
            else if (action == QStringLiteral("tableDelCol") && table->columns() > 1) table->removeColumns(cell.column(), 1);
        }
    } else if (action.startsWith(QStringLiteral("foreColor:"))) {
        const QString hex = action.mid(10);
        QTextCharFormat f;
        if (hex == QStringLiteral("clear") || hex.isEmpty()) {
            f.clearForeground();
        } else {
            f.setForeground(QColor(hex));
        }
        mergeCurrentCharFormat(f);
    } else if (action == QStringLiteral("hr")) {
        c.insertHtml(QStringLiteral("<hr /><p></p>"));
    } else if (action == QStringLiteral("dateTime")) {
        c.insertText(dateTimeText);
    } else if (action == QStringLiteral("mathInline")) {
        c.insertText(QStringLiteral("$E=mc^2$"));
    } else if (action == QStringLiteral("mathBlock")) {
        c.insertText(QStringLiteral("\n$$\n\\sum_{i=1}^{n} i\n$$\n"));
    } else if (action == QStringLiteral("toc")) {
        c.insertText(QStringLiteral("[toc]"));
    } else if (action.startsWith(QStringLiteral("heading"))) {
        bool ok = false;
        const int lvl = action.mid(7).toInt(&ok);
        setHeadingLevel(ok ? lvl : 2);
    }
    setFocus();
}

void WysiwygEditor::insertAttachment(const QString &filename, const QString &resourceId, bool isImage) {
    QTextCursor c = textCursor();
    if (isImage) {
        c.insertHtml(QStringLiteral("<img src=\"jot://%1\" alt=\"%2\" />")
                         .arg(resourceId, filename.toHtmlEscaped()));
    } else {
        c.insertHtml(QStringLiteral("<a href=\"jot://%1\">%2</a>")
                         .arg(resourceId, filename.toHtmlEscaped()));
    }
    setFocus();
}

bool WysiwygEditor::findText(const QString &query, bool backward, bool caseSensitive) {
    if (query.isEmpty()) return false;
    QTextDocument::FindFlags flags;
    if (backward) flags |= QTextDocument::FindBackward;
    if (caseSensitive) flags |= QTextDocument::FindCaseSensitively;
    if (find(query, flags)) return true;

    QTextCursor c = textCursor();
    c.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
    setTextCursor(c);
    return find(query, flags);
}

int WysiwygEditor::replaceCurrent(const QString &query, const QString &replacement, bool caseSensitive) {
    if (query.isEmpty()) return 0;
    QTextCursor c = textCursor();
    const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    if (c.hasSelection() && c.selectedText().compare(query, cs) == 0) {
        c.insertText(replacement);
        findText(query, false, caseSensitive);
        return 1;
    }
    if (findText(query, false, caseSensitive)) {
        textCursor().insertText(replacement);
        return 1;
    }
    return 0;
}

int WysiwygEditor::replaceAll(const QString &query, const QString &replacement, bool caseSensitive) {
    if (query.isEmpty()) return 0;
    QTextDocument::FindFlags flags;
    if (caseSensitive) flags |= QTextDocument::FindCaseSensitively;

    int count = 0;
    QTextCursor c(document());
    c.beginEditBlock();
    while (!(c = document()->find(query, c, flags)).isNull()) {
        c.insertText(replacement);
        ++count;
    }
    c.endEditBlock();
    return count;
}

void WysiwygEditor::contextMenuEvent(QContextMenuEvent *event) {
    // Exact upstream Joplin TinyMCE right-click menu (`utils/contextMenu.ts`):
    // - Resource / Image / Link actions when right-clicking an image or link
    // - Cut / Copy ONLY shown when text is selected (HIDDEN on blank/unselected click!)
    // - Two paste modes: Paste (rich/image) + Paste as text (plain text)
    // - Table operations submenu when cursor is inside a table
    QMenu menu(this);
    const QTextCursor clickCur = cursorForPosition(event->pos());
    const QTextCursor curSel = textCursor();
    const bool hasSelection = curSel.hasSelection();
    const bool ro = isReadOnly();

    // Detect image under cursor
    QString imgResId;
    auto checkImgAt = [](const QTextCursor &tc) -> QString {
        QTextCharFormat cf = tc.charFormat();
        if (!cf.isImageFormat()) {
            QTextCursor probe = tc;
            if (probe.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 1)) {
                cf = probe.charFormat();
            }
        }
        if (cf.isImageFormat()) {
            const QUrl u(cf.toImageFormat().name());
            if (u.scheme().toLower() == QStringLiteral("jot")) {
                QString id = u.host();
                if (id.isEmpty()) {
                    id = u.path();
                    while (id.startsWith(QLatin1Char('/'))) id.remove(0, 1);
                }
                return id;
            }
        }
        return {};
    };
    imgResId = checkImgAt(clickCur);
    const QString href = anchorAt(event->pos());

    bool addedTopSection = false;
    if (!imgResId.isEmpty() && m_client && m_client->isOpen()) {
        menu.addAction(L("打开…", "Open…"), [this, imgResId]() {
            m_client->call(QStringLiteral("open_resource_external"), {{QStringLiteral("id"), imgResId}});
        });
        menu.addAction(L("另存为…", "Save as…"), [this, imgResId]() {
            const JotResult meta = m_client->call(QStringLiteral("get_resource_meta"), {{QStringLiteral("id"), imgResId}});
            QString defName = meta.ok ? meta.value.toObject().value(QStringLiteral("filename")).toString() : imgResId;
            if (defName.isEmpty()) defName = imgResId;
            const QString outPath = QFileDialog::getSaveFileName(this, L("图片另存为", "Save Image As"), defName);
            if (!outPath.isEmpty()) {
                m_client->call(QStringLiteral("save_resource_as"), {
                    {QStringLiteral("id"), imgResId},
                    {QStringLiteral("output_path"), outPath},
                });
            }
        });
        menu.addAction(L("复制图片", "Copy image"), [this, imgResId]() {
            const ResourceBytes blob = m_client->readResourceBytes(imgResId);
            if (blob.found && !blob.data.isEmpty()) {
                QImage img;
                if (img.loadFromData(blob.data)) {
                    QApplication::clipboard()->setImage(img);
                }
            }
        });
        addedTopSection = true;
    } else if (!href.isEmpty()) {
        const QUrl u(href);
        const QString scheme = u.scheme().toLower();
        if (scheme == QStringLiteral("http") || scheme == QStringLiteral("https")) {
            menu.addAction(L("打开…", "Open…"), [this, href]() {
                if (m_client) m_client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), href}});
            });
            menu.addAction(L("复制链接地址", "Copy Link Address"), [href]() {
                QApplication::clipboard()->setText(href);
            });
            addedTopSection = true;
        } else if (scheme == QStringLiteral("jot") && m_client && m_client->isOpen()) {
            QString targetId = u.host();
            if (targetId.isEmpty()) {
                targetId = u.path();
                while (targetId.startsWith(QLatin1Char('/'))) targetId.remove(0, 1);
            }
            menu.addAction(L("打开…", "Open…"), [this, targetId]() {
                m_client->call(QStringLiteral("open_resource_external"), {{QStringLiteral("id"), targetId}});
            });
            menu.addAction(L("复制链接地址", "Copy Link Address"), [targetId]() {
                QApplication::clipboard()->setText(QStringLiteral(":/") + targetId);
            });
            addedTopSection = true;
        }
    }

    const QClipboard *cb = QApplication::clipboard();
    const QMimeData *md = cb ? cb->mimeData() : nullptr;
    const bool canPasteAny = !ro && md && (md->hasImage() || md->hasUrls() || md->hasHtml() || md->hasText());
    const bool canPastePlain = !ro && md && (md->hasText() || md->hasHtml());
    const bool showCutCopy = hasSelection && imgResId.isEmpty();

    if (addedTopSection && (showCutCopy || canPasteAny || canPastePlain)) {
        menu.addSeparator();
    }

    if (showCutCopy) {
        if (!ro) menu.addAction(L("剪切", "Cut"), this, &QTextEdit::cut);
        menu.addAction(L("复制", "Copy"), this, &QTextEdit::copy);
    }
    if (canPasteAny) {
        menu.addAction(L("粘贴", "Paste"), this, &QTextEdit::paste);
    }
    if (canPastePlain) {
        menu.addAction(L("粘贴为纯文本", "Paste as text"), this, &WysiwygEditor::pasteAsText);
    }

    if (QTextTable *table = clickCur.currentTable()) {
        const QTextTableCell cell = table->cellAt(clickCur);
        if (!menu.isEmpty()) menu.addSeparator();
        QMenu *tblMenu = menu.addMenu(L("表格操作", "Table"));
        tblMenu->addAction(L("在上方插入行", "Insert row above"), [table, cell]() {
            table->insertRows(cell.row(), 1);
        });
        tblMenu->addAction(L("在下方插入行", "Insert row below"), [table, cell]() {
            table->insertRows(cell.row() + 1, 1);
        });
        tblMenu->addAction(L("在左侧插入列", "Insert column left"), [table, cell]() {
            table->insertColumns(cell.column(), 1);
        });
        tblMenu->addAction(L("在右侧插入列", "Insert column right"), [table, cell]() {
            table->insertColumns(cell.column() + 1, 1);
        });
        tblMenu->addSeparator();
        tblMenu->addAction(L("删除当前行", "Delete row"), [table, cell]() {
            if (table->rows() > 1) table->removeRows(cell.row(), 1);
        });
        tblMenu->addAction(L("删除当前列", "Delete column"), [table, cell]() {
            if (table->columns() > 1) table->removeColumns(cell.column(), 1);
        });
    }

    if (!menu.isEmpty()) {
        menu.exec(event->globalPos());
    }
}

void WysiwygEditor::insertFromMimeData(const QMimeData *source) {
    if (source && source->hasImage()) {
        const QImage img = qvariant_cast<QImage>(source->imageData());
        if (!img.isNull()) {
            emit imagePasted(img);
            return;
        }
    }
    if (source && source->hasUrls()) {
        QStringList localFiles;
        for (const QUrl &u : source->urls()) {
            if (u.isLocalFile()) localFiles.append(u.toLocalFile());
        }
        if (!localFiles.isEmpty()) {
            emit filesDropped(localFiles);
            return;
        }
    }
    QTextEdit::insertFromMimeData(source);
}

void WysiwygEditor::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        return;
    }
    QTextEdit::dragEnterEvent(event);
}

void WysiwygEditor::dropEvent(QDropEvent *event) {
    if (event->mimeData()->hasUrls()) {
        QStringList localFiles;
        for (const QUrl &u : event->mimeData()->urls()) {
            if (u.isLocalFile()) localFiles.append(u.toLocalFile());
        }
        if (!localFiles.isEmpty()) {
            emit filesDropped(localFiles);
            event->acceptProposedAction();
            return;
        }
    }
    QTextEdit::dropEvent(event);
}

void WysiwygEditor::setContentMaxWidth(int maxWidthPx) {
    m_contentMaxWidth = qMax(0, maxWidthPx);
    if (m_contentMaxWidth <= 0) {
        setViewportMargins(0, 0, 0, 0);
    } else {
        const int avail = width() - (verticalScrollBar()->isVisible() ? verticalScrollBar()->width() : 0);
        const int pad = qMax(0, (avail - m_contentMaxWidth) / 2);
        setViewportMargins(pad, 0, pad, 0);
    }
    m_doc->setMaxImageWidth(qMax(240, viewport()->width() - 48));
}

void WysiwygEditor::pasteAsText() {
    const QClipboard *cb = QApplication::clipboard();
    if (!cb) return;
    const QString plain = cb->text();
    if (!plain.isEmpty()) {
        textCursor().insertText(plain);
    }
}

void WysiwygEditor::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_V && event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)) {
        pasteAsText();
        return;
    }
    QTextEdit::keyPressEvent(event);
}

void WysiwygEditor::resizeEvent(QResizeEvent *event) {
    QTextEdit::resizeEvent(event);
    if (m_contentMaxWidth > 0) {
        const int avail = width() - (verticalScrollBar()->isVisible() ? verticalScrollBar()->width() : 0);
        const int pad = qMax(0, (avail - m_contentMaxWidth) / 2);
        setViewportMargins(pad, 0, pad, 0);
    }
    m_doc->setMaxImageWidth(qMax(240, viewport()->width() - 48));
}
