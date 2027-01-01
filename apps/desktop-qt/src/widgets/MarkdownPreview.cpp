#include "MarkdownPreview.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFileDialog>
#include <QFontMetricsF>
#include <QJsonObject>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextFrame>
#include <QTextImageFormat>
#include <QTextTable>
#include <QTextTableCell>
#include <QTextTableCellFormat>
#include <cmath>

#include "JotTextDocument.h"
#include "core/I18n.h"
#include "core/JotClient.h"

MarkdownPreview::MarkdownPreview(JotClient *client, QWidget *parent)
    : QTextBrowser(parent), m_client(client) {
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));
    m_doc = new JotTextDocument(client, this);
    m_doc->setDocumentMargin(15);
    connect(m_doc, &JotTextDocument::imagesUpdated, this, [this]() {
        if (viewport()) viewport()->update();
    });
    setDocument(m_doc);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setOpenLinks(false);
    setOpenExternalLinks(false);

    connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
        const QString scheme = url.scheme().toLower();
        if (scheme == QStringLiteral("jotcopy")) {
            bool ok = false;
            const int idx = url.host().toInt(&ok);
            if (ok && idx >= 0 && idx < m_codeBlocks.size()) {
                QApplication::clipboard()->setText(m_codeBlocks.at(idx));
                emit codeBlockCopied();
            }
            return;
        }
        if (scheme == QStringLiteral("jottask")) {
            bool ok = false;
            const int idx = url.host().toInt(&ok);
            if (ok) {
                emit taskCheckboxToggled(idx);
            }
            return;
        }
        if (scheme == QStringLiteral("jot")) {
            QString target = url.host();
            if (target.isEmpty()) {
                target = url.path();
                while (target.startsWith(QLatin1Char('/'))) target.remove(0, 1);
            }
            if (!target.isEmpty()) {
                emit internalLinkClicked(target);
            }
            return;
        }
        if (scheme == QStringLiteral("http") || scheme == QStringLiteral("https")) {
            emit externalUrlClicked(url.toString());
            return;
        }
        if (url.hasFragment()) {
            scrollToAnchor(url.fragment());
        }
    });
}

void MarkdownPreview::setThemeAndStyle(
    const ThemePalette &palette,
    int fontSizePx,
    const QString &customStyleCss,
    const QString &customFamily
) {
    m_palette = palette;
    m_fontSizePx = qBound(10, fontSizePx, 28);
    const QFont f = ThemeManager::editorFont(customFamily, m_fontSizePx);
    setFont(f);
    m_doc->setDefaultFont(f);
    m_documentCss = ThemeManager::buildDocumentCss(palette, m_fontSizePx, customStyleCss, customFamily);
    m_doc->setDefaultStyleSheet(m_documentCss);
    m_appliedRawHtml.clear(); // force re-apply on theme/font change
    if (!m_lastRawHtml.isEmpty()) {
        setRenderedHtml(m_lastRawHtml, false);
    }
}

void MarkdownPreview::setRenderedHtml(const QString &sanitizedHtml, bool resetScroll) {
    m_lastRawHtml = sanitizedHtml;
    const int targetImgW = qMax(240, viewport()->width() - 48);
    m_doc->setMaxImageWidth(targetImgW);

    // Fast path: if this exact HTML is already parsed & formatted at a compatible width,
    // skip wiping QTextDocument (makes clean WYSIWYG -> Markdown switching 0 ms!).
    if (!sanitizedHtml.isEmpty() &&
        sanitizedHtml == m_appliedRawHtml &&
        qAbs(targetImgW - m_appliedMaxImgWidth) <= 32) {
        if (resetScroll) {
            moveCursor(QTextCursor::Start);
            verticalScrollBar()->setValue(0);
        }
        return;
    }

    const int scrollVal = resetScroll ? 0 : verticalScrollBar()->value();
    m_doc->resetForNewDocument();
    m_doc->setDefaultStyleSheet(m_documentCss);
    const QString adapted = adaptHtmlForQtDocument(sanitizedHtml, false);
    m_doc->setHtml(QStringLiteral("<html><body>") + adapted + QStringLiteral("</body></html>"));
    m_appliedRawHtml = sanitizedHtml;
    m_appliedMaxImgWidth = targetImgW;
    m_lastTableViewportWidth = -1;
    applyJoplinTableFormatting();
    moveCursor(QTextCursor::Start);
    verticalScrollBar()->setValue(scrollVal);
    applySearchHighlights(resetScroll && !m_searchTerms.isEmpty());
}

void MarkdownPreview::setRenderedHtmlForPrint(const QString &sanitizedHtml) {
    m_doc->setSynchronousImageLoad(true);
    m_doc->setMaxImageWidth(640);
    m_doc->resetForNewDocument();
    m_doc->setDefaultStyleSheet(m_documentCss);
    const QString adapted = adaptHtmlForQtDocument(sanitizedHtml, true);
    m_doc->setHtml(QStringLiteral("<html><body>") + adapted + QStringLiteral("</body></html>"));
    m_lastTableViewportWidth = -1;
    applyJoplinTableFormatting();
    m_doc->setSynchronousImageLoad(false);
}

void MarkdownPreview::setSearchHighlightTerms(const QStringList &terms, bool scrollToFirst) {
    m_searchTerms = terms;
    applySearchHighlights(scrollToFirst);
}

bool MarkdownPreview::findText(
    const QString &query,
    bool backward,
    bool caseSensitive,
    bool wholeWord,
    bool useRegex
) {
    if (query.isEmpty() || !m_doc) return false;
    QTextDocument::FindFlags flags;
    if (backward) flags |= QTextDocument::FindBackward;
    if (caseSensitive) flags |= QTextDocument::FindCaseSensitively;
    if (wholeWord) flags |= QTextDocument::FindWholeWords;

    if (useRegex) {
        QRegularExpression::PatternOptions opts = QRegularExpression::UseUnicodePropertiesOption;
        if (!caseSensitive) opts |= QRegularExpression::CaseInsensitiveOption;
        const QString pat = wholeWord ? (QStringLiteral("\\b(?:") + query + QStringLiteral(")\\b")) : query;
        const QRegularExpression re(pat, opts);
        if (!re.isValid()) return false;
        QTextCursor found = m_doc->find(re, textCursor(), flags);
        if (found.isNull()) {
            QTextCursor c = textCursor();
            c.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
            found = m_doc->find(re, c, flags);
        }
        if (!found.isNull()) {
            setTextCursor(found);
            ensureCursorVisible();
            return true;
        }
        return false;
    }

    if (find(query, flags)) return true;
    QTextCursor c = textCursor();
    c.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
    setTextCursor(c);
    return find(query, flags);
}

QPair<int, int> MarkdownPreview::matchCountInfo(
    const QString &query,
    bool caseSensitive,
    bool wholeWord,
    bool useRegex
) const {
    if (query.isEmpty() || !m_doc) return {0, 0};
    const QString raw = m_doc->toPlainText();
    const int selStart = textCursor().selectionStart();
    const int selEnd = textCursor().selectionEnd();
    QRegularExpression::PatternOptions opts = QRegularExpression::UseUnicodePropertiesOption;
    if (!caseSensitive) opts |= QRegularExpression::CaseInsensitiveOption;
    QString pat = useRegex ? query : QRegularExpression::escape(query);
    if (wholeWord) pat = QStringLiteral("\\b(?:") + pat + QStringLiteral(")\\b");
    const QRegularExpression re(pat, opts);
    if (!re.isValid()) return {0, 0};
    int total = 0;
    int curIdx = 0;
    auto it = re.globalMatch(raw);
    while (it.hasNext() && total < 5000) {
        const auto m = it.next();
        if (m.capturedLength() == 0) continue;
        ++total;
        if (curIdx == 0 && m.capturedStart() == selStart && m.capturedEnd() == selEnd) {
            curIdx = total;
        }
    }
    return {curIdx, total};
}

void MarkdownPreview::applySearchHighlights(bool scrollToFirst) {
    QList<QTextEdit::ExtraSelection> sels;
    if (!m_searchTerms.isEmpty() && m_doc) {
        const QColor hitBg = m_palette.isDark ? QColor(QStringLiteral("#854d0e"))
                                              : QColor(QStringLiteral("#fde047"));
        const QColor hitFg = m_palette.isDark ? QColor(QStringLiteral("#fef08a"))
                                              : QColor(QStringLiteral("#111827"));
        QTextCursor firstHit;
        int totalHits = 0;
        for (const QString &term : m_searchTerms) {
            if (term.trimmed().isEmpty()) continue;
            QTextCursor cur(m_doc);
            while (totalHits < 400 && !(cur = m_doc->find(term, cur)).isNull()) {
                if (firstHit.isNull()) firstHit = cur;
                QTextEdit::ExtraSelection hs;
                hs.cursor = cur;
                hs.format.setBackground(hitBg);
                hs.format.setForeground(hitFg);
                sels.append(hs);
                ++totalHits;
            }
        }
        setExtraSelections(sels);
        if (scrollToFirst && !firstHit.isNull()) {
            setTextCursor(firstHit);
            ensureCursorVisible();
        }
    } else {
        setExtraSelections({});
    }
}

void MarkdownPreview::releaseDocument() {
    m_doc->resetForNewDocument();
    m_doc->clear();
    m_appliedRawHtml.clear();
    m_lastRawHtml.clear();
    m_lastTableViewportWidth = -1;
}

void MarkdownPreview::clearCache() {
    m_doc->clearImageCache();
    m_appliedRawHtml.clear();
}

void MarkdownPreview::setContentMaxWidth(int maxWidthPx) {
    m_contentMaxWidth = qMax(0, maxWidthPx);
    if (m_contentMaxWidth <= 0) {
        setViewportMargins(0, 0, 0, 0);
    } else {
        const int avail = width() - (verticalScrollBar()->isVisible() ? verticalScrollBar()->width() : 0);
        const int pad = qMax(0, (avail - m_contentMaxWidth) / 2);
        setViewportMargins(pad, 0, pad, 0);
    }
    m_lastTableViewportWidth = -1;
    applyJoplinTableFormatting();
}

void MarkdownPreview::resizeEvent(QResizeEvent *event) {
    QTextBrowser::resizeEvent(event);
    if (m_contentMaxWidth > 0) {
        const int avail = width() - (verticalScrollBar()->isVisible() ? verticalScrollBar()->width() : 0);
        const int pad = qMax(0, (avail - m_contentMaxWidth) / 2);
        setViewportMargins(pad, 0, pad, 0);
    }
    const int targetImgW = qMax(240, viewport()->width() - 48);
    m_doc->setMaxImageWidth(targetImgW);
    if (!m_lastRawHtml.isEmpty() && m_appliedMaxImgWidth > 0 &&
        qAbs(targetImgW - m_appliedMaxImgWidth) > 24 &&
        (m_lastRawHtml.contains(QStringLiteral("mermaid"), Qt::CaseInsensitive) ||
         m_lastRawHtml.contains(QStringLiteral("data-math-style=")))) {
        setRenderedHtml(m_lastRawHtml, false);
        return;
    }
    if (!m_formattingTables && qAbs(viewport()->width() - m_lastTableViewportWidth) > 4) {
        applyJoplinTableFormatting();
    }
}

QString MarkdownPreview::imageResourceIdAt(const QPoint &pos) const {
    const QTextCursor clickCur = cursorForPosition(pos);
    QTextCharFormat cf = clickCur.charFormat();
    if (!cf.isImageFormat()) {
        QTextCursor probe = clickCur;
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
}

void MarkdownPreview::mouseMoveEvent(QMouseEvent *event) {
    if (anchorAt(event->pos()).isEmpty() && !imageResourceIdAt(event->pos()).isEmpty()) {
        viewport()->setCursor(Qt::PointingHandCursor);
    } else if (anchorAt(event->pos()).isEmpty() && viewport()->cursor().shape() == Qt::PointingHandCursor) {
        viewport()->setCursor(Qt::IBeamCursor);
    }
    QTextBrowser::mouseMoveEvent(event);
}

void MarkdownPreview::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && event->modifiers() == Qt::NoModifier) {
        if (anchorAt(event->pos()).isEmpty()) {
            const QString imgId = imageResourceIdAt(event->pos());
            if (!imgId.isEmpty()) {
                emit imageClicked(imgId);
                event->accept();
                return;
            }
        }
    }
    QTextBrowser::mousePressEvent(event);
}

QVector<double> MarkdownPreview::headingBlockYPositions() const {
    QVector<double> ys;
    if (!m_doc || !m_doc->documentLayout()) return ys;
    auto *layout = m_doc->documentLayout();
    for (QTextBlock blk = m_doc->begin(); blk.isValid(); blk = blk.next()) {
        if (blk.blockFormat().headingLevel() > 0) {
            ys.append(layout->blockBoundingRect(blk).top());
        }
    }
    return ys;
}

void MarkdownPreview::jumpToHeadingIndex(int headingIndex) {
    const QVector<double> ys = headingBlockYPositions();
    if (headingIndex < 0 || headingIndex >= ys.size()) return;
    verticalScrollBar()->setValue(qBound(0, qRound(ys.at(headingIndex) - 10.0), verticalScrollBar()->maximum()));
}

void MarkdownPreview::currentAnchorPosition(int *headingIndex, double *fraction) const {
    if (headingIndex) *headingIndex = -1;
    if (fraction) *fraction = 0.0;
    const QScrollBar *sb = verticalScrollBar();
    if (!sb || sb->maximum() <= 0) return;
    const double scrollY = static_cast<double>(sb->value());
    const double maxY = static_cast<double>(sb->maximum());

    const QVector<double> ys = headingBlockYPositions();
    if (ys.isEmpty()) {
        if (fraction) *fraction = qBound(0.0, scrollY / maxY, 1.0);
        return;
    }
    const double docBottom = qMax(maxY + viewport()->height(), ys.last() + 1.0);
    if (scrollY < ys.first()) {
        if (headingIndex) *headingIndex = -1;
        if (fraction) *fraction = ys.first() > 1.0 ? qBound(0.0, scrollY / ys.first(), 1.0) : 0.0;
        return;
    }
    for (int i = 0; i < ys.size(); ++i) {
        const double nextY = (i + 1 < ys.size()) ? ys[i + 1] : docBottom;
        if (scrollY < nextY || i + 1 == ys.size()) {
            if (headingIndex) *headingIndex = i;
            const double span = qMax(1.0, nextY - ys[i]);
            if (fraction) *fraction = qBound(0.0, (scrollY - ys[i]) / span, 1.0);
            return;
        }
    }
}

void MarkdownPreview::scrollToAnchorPosition(int headingIndex, double fraction) {
    QScrollBar *sb = verticalScrollBar();
    if (!sb || sb->maximum() <= 0) return;
    const double maxY = static_cast<double>(sb->maximum());
    const QVector<double> ys = headingBlockYPositions();
    if (ys.isEmpty()) {
        sb->setValue(qRound(qBound(0.0, fraction, 1.0) * maxY));
        return;
    }
    const double docBottom = qMax(maxY + viewport()->height(), ys.last() + 1.0);
    double targetY = 0.0;
    if (headingIndex < 0) {
        targetY = qBound(0.0, fraction, 1.0) * ys.first();
    } else {
        const int idx = qBound(0, headingIndex, static_cast<int>(ys.size()) - 1);
        const double nextY = (idx + 1 < ys.size()) ? ys[idx + 1] : docBottom;
        targetY = ys[idx] + qBound(0.0, fraction, 1.0) * qMax(1.0, nextY - ys[idx]);
    }
    sb->setValue(qBound(0, qRound(targetY), sb->maximum()));
}

void MarkdownPreview::contextMenuEvent(QContextMenuEvent *event) {
    QMenu menu(this);
    const QTextCursor clickCur = cursorForPosition(event->pos());

    QString imgResId;
    QTextCharFormat cf = clickCur.charFormat();
    if (!cf.isImageFormat()) {
        QTextCursor probe = clickCur;
        if (probe.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 1)) {
            cf = probe.charFormat();
        }
    }
    if (cf.isImageFormat()) {
        const QUrl u(cf.toImageFormat().name());
        if (u.scheme().toLower() == QStringLiteral("jot")) {
            imgResId = u.host();
            if (imgResId.isEmpty()) {
                imgResId = u.path();
                while (imgResId.startsWith(QLatin1Char('/'))) imgResId.remove(0, 1);
            }
        }
    }
    const QString href = anchorAt(event->pos());

    bool addedTop = false;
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
                const JotResult sr = m_client->call(QStringLiteral("save_resource_as"), {
                    {QStringLiteral("id"), imgResId},
                    {QStringLiteral("dest_path"), outPath},
                });
                if (!sr.ok) {
                    QMessageBox::warning(this, L("保存失败", "Save failed"), sr.error);
                }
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
        addedTop = true;
    } else if (!href.isEmpty()) {
        const QUrl u(href);
        const QString scheme = u.scheme().toLower();
        if (scheme == QStringLiteral("http") || scheme == QStringLiteral("https")) {
            menu.addAction(L("打开…", "Open…"), [this, href]() { emit externalUrlClicked(href); });
            menu.addAction(L("复制链接地址", "Copy Link Address"), [href]() {
                QApplication::clipboard()->setText(href);
            });
            addedTop = true;
        } else if (scheme == QStringLiteral("jot")) {
            QString targetId = u.host();
            if (targetId.isEmpty()) {
                targetId = u.path();
                while (targetId.startsWith(QLatin1Char('/'))) targetId.remove(0, 1);
            }
            menu.addAction(L("打开…", "Open…"), [this, targetId]() { emit internalLinkClicked(targetId); });
            menu.addAction(L("复制链接地址", "Copy Link Address"), [targetId]() {
                QApplication::clipboard()->setText(QStringLiteral(":/") + targetId);
            });
            addedTop = true;
        }
    }

    if (textCursor().hasSelection()) {
        if (addedTop) menu.addSeparator();
        menu.addAction(L("复制", "Copy"), this, &QTextEdit::copy);
    }

    if (!menu.isEmpty()) {
        menu.exec(event->globalPos());
    }
}

QString MarkdownPreview::adaptHtmlForQtDocument(const QString &html, bool forPrint) {
    QString out = html;
    m_codeBlocks.clear();

    // 1. Replace `<input ... type="checkbox" ...>` with clickable Unicode checkboxes (`jottask://N`)
    //    because QTextDocument does not render HTML form <input> controls.
    static const QRegularExpression cbRe(
        QStringLiteral("<input\\b[^>]*type=[\"']checkbox[\"'][^>]*>"),
        QRegularExpression::CaseInsensitiveOption
    );
    int cbIdx = 0;
    QString replaced;
    int lastPos = 0;
    auto it = cbRe.globalMatch(out);
    while (it.hasNext()) {
        const auto m = it.next();
        replaced += out.mid(lastPos, m.capturedStart() - lastPos);
        const QString tag = m.captured(0).toLower();
        const bool checked = tag.contains(QStringLiteral("checked"));
        replaced += QStringLiteral("<a href=\"jottask://%1\" style=\"text-decoration:none;\">%2</a> ")
                        .arg(cbIdx++)
                        .arg(checked ? QStringLiteral("☑") : QStringLiteral("☐"));
        lastPos = static_cast<int>(m.capturedEnd());
    }
    replaced += out.mid(lastPos);
    out = replaced;
    out.replace(QStringLiteral("<li><a href=\"jottask://"), QStringLiteral("<li style=\"list-style-type:none;\"><a href=\"jottask://"));

    // 2. Decorate non-image `jot://` attachment links with a subtle clip badge.
    static const QRegularExpression jotLinkRe(
        QStringLiteral("<a\\s+href=\"jot://([0-9a-fA-F-]{16,})\">([^<]*)</a>")
    );
    out.replace(jotLinkRe, QStringLiteral("<a href=\"jot://\\1\">📎 \\2</a>"));

    // 3. Render <hr> as an exact Joplin 2px solid divider (`noteStyle.ts: border-bottom: 2px solid dividerColor`).
    //    Using an empty `<td>` with explicit `height="2"` + `bgcolor` avoids Qt's phantom line-height gap from `&nbsp;`.
    const QString hrColor = m_palette.border;
    const QString hrHtml = QStringLiteral(
        "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" style=\"border:none; margin-top:4px; margin-bottom:16px;\">"
        "<tr><td height=\"2\" bgcolor=\"%1\" style=\"border:none; padding:0px; font-size:1px; line-height:1px;\"></td></tr>"
        "</table>"
    ).arg(hrColor);
    static const QRegularExpression hrRe(QStringLiteral("<hr\\s*/?>"), QRegularExpression::CaseInsensitiveOption);
    out.replace(hrRe, hrHtml);

    // 3b. Render GitHub/Obsidian Callout blockquotes as themed cards with a crisp 4px left accent bar
    //     (Qt QTextDocument does not render CSS border-left on <blockquote>).
    if (out.contains(QStringLiteral("data-callout="))) {
        static const QRegularExpression calloutRe(
            QStringLiteral("<blockquote\\b[^>]*data-callout=[\"']([a-z]+)[\"'][^>]*>([\\s\\S]*?)</blockquote>"),
            QRegularExpression::CaseInsensitiveOption
        );
        QString callOut;
        int cPos = 0;
        auto cIt = calloutRe.globalMatch(out);
        while (cIt.hasNext()) {
            const auto cm = cIt.next();
            callOut += out.mid(cPos, cm.capturedStart() - cPos);
            const QString kind = cm.captured(1).toLower();
            QString inner = cm.captured(2);

            QString accentCol = QStringLiteral("#2563eb");
            QString bgCol = m_palette.isDark ? QStringLiteral("#1c2738") : QStringLiteral("#eff6ff");
            if (kind == QStringLiteral("tip")) {
                accentCol = QStringLiteral("#16a34a");
                bgCol = m_palette.isDark ? QStringLiteral("#172b22") : QStringLiteral("#f0fdf4");
            } else if (kind == QStringLiteral("important")) {
                accentCol = QStringLiteral("#7c3aed");
                bgCol = m_palette.isDark ? QStringLiteral("#271e38") : QStringLiteral("#f5f3ff");
            } else if (kind == QStringLiteral("warning")) {
                accentCol = QStringLiteral("#d97706");
                bgCol = m_palette.isDark ? QStringLiteral("#302514") : QStringLiteral("#fffbeb");
            } else if (kind == QStringLiteral("caution")) {
                accentCol = QStringLiteral("#dc2626");
                bgCol = m_palette.isDark ? QStringLiteral("#331b1d") : QStringLiteral("#fef2f2");
            }

            inner.replace(
                QStringLiteral("<p class=\"callout-title\">"),
                QStringLiteral("<p style=\"font-weight:700; color:%1; margin-bottom:6px;\">").arg(accentCol)
            );
            callOut += QStringLiteral(
                "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" style=\"border:none; margin-top:8px; margin-bottom:14px;\">"
                "<tr>"
                "<td width=\"4\" bgcolor=\"%1\" style=\"border:none; padding:0px;\"></td>"
                "<td bgcolor=\"%2\" style=\"border:none; padding:10px 14px;\">%3</td>"
                "</tr></table>"
            ).arg(accentCol, bgCol, inner);
            cPos = static_cast<int>(cm.capturedEnd());
        }
        callOut += out.mid(cPos);
        out = callOut;
    }

    // 3c. Wrap fenced `<pre><code ...>...</code></pre>` blocks in a compact card with language badge + Copy link
    if (out.contains(QStringLiteral("<pre"))) {
        static const QRegularExpression preRe(
            QStringLiteral("<pre([^>]*)>\\s*<code([^>]*)>([\\s\\S]*?)</code>\\s*</pre>"),
            QRegularExpression::CaseInsensitiveOption
        );
        static const QRegularExpression langAttrRe(
            QStringLiteral("(?:data-lang|lang)=[\"']([^\"']+)[\"']|class=[\"'][^\"']*language-([A-Za-z0-9_+\\-#]+)[^\"']*[\"']"),
            QRegularExpression::CaseInsensitiveOption
        );
        static const QRegularExpression stripTagRe(QStringLiteral("<[^>]+>"));

        const QString hdrBg = m_palette.isDark ? QStringLiteral("#252a33") : QStringLiteral("#ebedf0");
        const QString bodyBg = m_palette.bgCode;
        const QString copyLabel = L("复制", "Copy");

        QString codeOut;
        int pPos = 0;
        auto pIt = preRe.globalMatch(out);
        while (pIt.hasNext()) {
            const auto pm = pIt.next();
            codeOut += out.mid(pPos, pm.capturedStart() - pPos);

            QString lang;
            const QString attrs = pm.captured(1) + QLatin1Char(' ') + pm.captured(2);
            if (const auto lm = langAttrRe.match(attrs); lm.hasMatch()) {
                lang = !lm.captured(1).isEmpty() ? lm.captured(1) : lm.captured(2);
            }
            const QString innerHtml = pm.captured(3);
            QString plainCode = innerHtml;
            plainCode.remove(stripTagRe);
            plainCode.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
            plainCode.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
            plainCode.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
            plainCode.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
            plainCode.replace(QStringLiteral("&#x27;"), QStringLiteral("'"));
            plainCode.replace(QStringLiteral("&amp;"), QStringLiteral("&"));

            const int blockIdx = static_cast<int>(m_codeBlocks.size());
            m_codeBlocks.append(plainCode);

            // Native zero-WebView Mermaid SVG rendering (flowchart / graph / sequenceDiagram)
            if (lang.compare(QStringLiteral("mermaid"), Qt::CaseInsensitive) == 0 && m_client && m_client->isOpen()) {
                const JotResult mr = m_client->call(QStringLiteral("render_mermaid_svg"), {
                    {QStringLiteral("source"), plainCode},
                    {QStringLiteral("dark"), m_palette.isDark},
                });
                if (mr.ok && mr.value.isString() && !mr.value.toString().isEmpty()) {
                    const QUrl svgUrl(QStringLiteral("jotsvg://mermaid/%1").arg(blockIdx));
                    const QSize sz = m_doc->registerSvgResource(svgUrl, mr.value.toString().toUtf8());
                    if (sz.isValid()) {
                        codeOut += QStringLiteral(
                            "<div style=\"margin-top:8px; margin-bottom:14px; text-align:center;\">"
                            "<img src=\"%1\" width=\"%2\" height=\"%3\"/>"
                            "</div>"
                        ).arg(svgUrl.toString()).arg(sz.width()).arg(sz.height());
                        pPos = static_cast<int>(pm.capturedEnd());
                        continue;
                    }
                }
            }

            const QString langBadge = lang.isEmpty() ? QStringLiteral("CODE") : lang.toUpper();
            const QString copyFragment = forPrint
                ? QString()
                : QStringLiteral("&nbsp;&nbsp;&nbsp;&nbsp;<a href=\"jotcopy://%1\" style=\"color:%2; font-size:11px; text-decoration:none;\">📋 %3</a>")
                      .arg(blockIdx)
                      .arg(m_palette.accent, copyLabel);
            codeOut += QStringLiteral(
                "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" style=\"border:none; margin-top:8px; margin-bottom:14px;\">"
                "<tr>"
                "<td bgcolor=\"%1\" style=\"border:none; padding:4px 10px; font-size:11px; color:%2;\">"
                "<b>%3</b>%4"
                "</td>"
                "</tr>"
                "<tr>"
                "<td bgcolor=\"%5\" style=\"border:none; padding:10px 12px;\">"
                "<pre style=\"margin:0px; padding:0px; border:none; background-color:%5;\"><code style=\"background-color:%5; padding:0px;\">%6</code></pre>"
                "</td>"
                "</tr></table>"
            ).arg(hdrBg, m_palette.fgMuted, langBadge.toHtmlEscaped(), copyFragment, bodyBg, innerHtml);

            pPos = static_cast<int>(pm.capturedEnd());
        }
        codeOut += out.mid(pPos);
        out = codeOut;
    }

    // 4. Apply alternating zebra row background onto <td> cells (applyJoplinTableFormatting() handles
    //    exact Joplin `padding: 0.5em 1em`, 2px header border, and Chromium-like column width distribution).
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

    // 5. Lightweight native LaTeX math typography for `data-math-style="inline|display"` (zero WebView)
    if (out.contains(QStringLiteral("data-math-style="))) {
        auto formatLatexToHtml = [](QString expr) -> QString {
            expr.replace(QStringLiteral("\\alpha"), QStringLiteral("α"));
            expr.replace(QStringLiteral("\\beta"), QStringLiteral("β"));
            expr.replace(QStringLiteral("\\gamma"), QStringLiteral("γ"));
            expr.replace(QStringLiteral("\\delta"), QStringLiteral("δ"));
            expr.replace(QStringLiteral("\\epsilon"), QStringLiteral("ε"));
            expr.replace(QStringLiteral("\\theta"), QStringLiteral("θ"));
            expr.replace(QStringLiteral("\\lambda"), QStringLiteral("λ"));
            expr.replace(QStringLiteral("\\mu"), QStringLiteral("μ"));
            expr.replace(QStringLiteral("\\pi"), QStringLiteral("π"));
            expr.replace(QStringLiteral("\\sigma"), QStringLiteral("σ"));
            expr.replace(QStringLiteral("\\omega"), QStringLiteral("ω"));
            expr.replace(QStringLiteral("\\Delta"), QStringLiteral("Δ"));
            expr.replace(QStringLiteral("\\Sigma"), QStringLiteral("Σ"));
            expr.replace(QStringLiteral("\\Omega"), QStringLiteral("Ω"));
            expr.replace(QStringLiteral("\\sum"), QStringLiteral("∑"));
            expr.replace(QStringLiteral("\\prod"), QStringLiteral("∏"));
            expr.replace(QStringLiteral("\\int"), QStringLiteral("∫"));
            expr.replace(QStringLiteral("\\infty"), QStringLiteral("∞"));
            expr.replace(QStringLiteral("\\pm"), QStringLiteral("±"));
            expr.replace(QStringLiteral("\\times"), QStringLiteral("×"));
            expr.replace(QStringLiteral("\\div"), QStringLiteral("÷"));
            expr.replace(QStringLiteral("\\cdot"), QStringLiteral("·"));
            expr.replace(QStringLiteral("\\leq"), QStringLiteral("≤"));
            expr.replace(QStringLiteral("\\le"), QStringLiteral("≤"));
            expr.replace(QStringLiteral("\\geq"), QStringLiteral("≥"));
            expr.replace(QStringLiteral("\\ge"), QStringLiteral("≥"));
            expr.replace(QStringLiteral("\\neq"), QStringLiteral("≠"));
            expr.replace(QStringLiteral("\\approx"), QStringLiteral("≈"));
            expr.replace(QStringLiteral("\\equiv"), QStringLiteral("≡"));
            expr.replace(QStringLiteral("\\rightarrow"), QStringLiteral("→"));
            expr.replace(QStringLiteral("\\to"), QStringLiteral("→"));
            expr.replace(QStringLiteral("\\Rightarrow"), QStringLiteral("⇒"));
            expr.replace(QStringLiteral("\\leftrightarrow"), QStringLiteral("↔"));
            expr.replace(QStringLiteral("\\in"), QStringLiteral("∈"));
            expr.replace(QStringLiteral("\\forall"), QStringLiteral("∀"));
            expr.replace(QStringLiteral("\\exists"), QStringLiteral("∃"));
            expr.replace(QStringLiteral("\\partial"), QStringLiteral("∂"));
            expr.replace(QStringLiteral("\\nabla"), QStringLiteral("∇"));
            static const QRegularExpression fracRe(QStringLiteral("\\\\frac\\{([^{}]+)\\}\\{([^{}]+)\\}"));
            expr.replace(fracRe, QStringLiteral("(\\1)/(\\2)"));
            static const QRegularExpression sqrtRe(QStringLiteral("\\\\sqrt\\{([^{}]+)\\}"));
            expr.replace(sqrtRe, QStringLiteral("√(\\1)"));
            static const QRegularExpression supBraceRe(QStringLiteral("\\^\\{([^{}]+)\\}"));
            expr.replace(supBraceRe, QStringLiteral("<sup>\\1</sup>"));
            static const QRegularExpression subBraceRe(QStringLiteral("_\\{([^{}]+)\\}"));
            expr.replace(subBraceRe, QStringLiteral("<sub>\\1</sub>"));
            static const QRegularExpression supCharRe(QStringLiteral("\\^([A-Za-z0-9])"));
            expr.replace(supCharRe, QStringLiteral("<sup>\\1</sup>"));
            static const QRegularExpression subCharRe(QStringLiteral("_([A-Za-z0-9])"));
            expr.replace(subCharRe, QStringLiteral("<sub>\\1</sub>"));
            return expr;
        };

        static const QRegularExpression mathRe(
            QStringLiteral("<(span|code)\\b[^>]*data-math-style=[\"'](inline|display)[\"'][^>]*>([\\s\\S]*?)</\\1>"),
            QRegularExpression::CaseInsensitiveOption
        );
        QString mathOut;
        int mPos = 0;
        int mathIdx = 0;
        auto mIt = mathRe.globalMatch(out);
        while (mIt.hasNext()) {
            const auto mm = mIt.next();
            mathOut += out.mid(mPos, mm.capturedStart() - mPos);
            const bool isDisplay = (mm.captured(2).toLower() == QStringLiteral("display"));
            QString rawLatex = mm.captured(3);
            rawLatex.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
            rawLatex.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
            rawLatex.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
            rawLatex.replace(QStringLiteral("&quot;"), QStringLiteral("\""));

            bool renderedSvg = false;
            if (m_client && m_client->isOpen()) {
                const JotResult sr = m_client->call(QStringLiteral("render_math_svg"), {
                    {QStringLiteral("expr"), rawLatex},
                    {QStringLiteral("display"), isDisplay},
                    {QStringLiteral("fg"), m_palette.fg},
                    {QStringLiteral("font_size"), static_cast<double>(m_fontSizePx)},
                });
                if (sr.ok && sr.value.isString() && !sr.value.toString().isEmpty()) {
                    const QUrl svgUrl(QStringLiteral("jotsvg://math/%1").arg(mathIdx++));
                    const QSize sz = m_doc->registerSvgResource(svgUrl, sr.value.toString().toUtf8());
                    if (sz.isValid()) {
                        if (isDisplay) {
                            mathOut += QStringLiteral(
                                "<div style=\"text-align:center; margin:10px 0;\">"
                                "<img src=\"%1\" width=\"%2\" height=\"%3\"/>"
                                "</div>"
                            ).arg(svgUrl.toString()).arg(sz.width()).arg(sz.height());
                        } else {
                            mathOut += QStringLiteral(
                                "<img src=\"%1\" width=\"%2\" height=\"%3\" style=\"vertical-align:middle;\"/>"
                            ).arg(svgUrl.toString()).arg(sz.width()).arg(sz.height());
                        }
                        renderedSvg = true;
                    }
                }
            }
            if (!renderedSvg) {
                const QString formatted = formatLatexToHtml(mm.captured(3));
                if (isDisplay) {
                    mathOut += QStringLiteral("<div class=\"jot-math-block\">") + formatted + QStringLiteral("</div>");
                } else {
                    mathOut += QStringLiteral("<span class=\"jot-math-inline\">") + formatted + QStringLiteral("</span>");
                }
            }
            mPos = static_cast<int>(mm.capturedEnd());
        }
        mathOut += out.mid(mPos);
        out = mathOut;
    }

    return out;
}

void MarkdownPreview::applyJoplinTableFormatting() {
    if (!m_doc || !m_doc->rootFrame() || m_formattingTables) return;
    m_formattingTables = true;
    m_lastTableViewportWidth = viewport()->width();

    const QColor tableBg(m_palette.isDark ? QStringLiteral("#262a31") : QStringLiteral("#f7f7f7"));
    const QColor tableBorder(m_palette.isDark ? QStringLiteral("#3e434c") : m_palette.borderCode);
    // Exact Joplin `noteStyle.ts`: `table td, th { padding: .5em 1em .5em 1em; }` (8px V, 15px H at 15px font)
    const qreal padV = qRound(m_fontSizePx * 0.53);
    const qreal padH = qRound(m_fontSizePx * 1.0);

    // CRITICAL: Wrap all QTextTable & QTextTableCell format mutations inside a SINGLE edit block!
    // Without beginEditBlock()/endEditBlock(), Qt triggers a full O(R*C) table relayout on every single
    // cell.setFormat(), causing O((R*C)^2) = 4+ second UI freezes on 40-row vocabulary tables!
    QTextCursor batchCursor(m_doc);
    batchCursor.beginEditBlock();
    bool formattedAnyTable = false;

    const auto childFrames = m_doc->rootFrame()->childFrames();
    for (QTextFrame *frame : childFrames) {
        auto *table = qobject_cast<QTextTable *>(frame);
        if (!table) continue;

        // Skip synthetic borderless layout tables (`<hr>`, Callout cards, Code-block cards)
        if (table->format().border() == 0.0) {
            continue;
        }
        formattedAnyTable = true;

        const bool isFirstBlock = (table->firstCursorPosition().position() <= 1);
        const bool hasHeader = (table->format().headerRowCount() > 0) || (table->rows() >= 2);
        const int rows = table->rows();
        const int cols = table->columns();

        // Measure per-column natural text widths to replicate Chromium `table-layout: auto` column proportions
        // (prevents Qt QTextTable from squeezing 5-char Kana like `プレゼント` while over-expanding 1-char `名`).
        const QFontMetricsF fm(m_doc->defaultFont());
        QVector<qreal> maxColPx(cols, 0.0);
        QVector<qreal> maxBodyPx(cols, 0.0);
        QVector<qreal> sumBodyPx(cols, 0.0);
        const int bodyRows = qMax(1, hasHeader ? (rows - 1) : rows);

        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                const QTextTableCell cell = table->cellAt(r, c);
                if (!cell.isValid()) continue;
                qreal cellMaxLine = 0.0;
                QTextCursor cur = cell.firstCursorPosition();
                const int endPos = cell.lastCursorPosition().position();
                while (cur.position() <= endPos) {
                    const QString blkText = cur.block().text();
                    const QStringList subLines = blkText.split(QChar(0x2028));
                    for (const QString &sl : subLines) {
                        cellMaxLine = qMax(cellMaxLine, fm.horizontalAdvance(sl));
                    }
                    if (!cur.movePosition(QTextCursor::NextBlock) || cur.position() > endPos) break;
                }
                maxColPx[c] = qMax(maxColPx[c], cellMaxLine);
                if (!hasHeader || r >= 1) {
                    maxBodyPx[c] = qMax(maxBodyPx[c], cellMaxLine);
                    sumBodyPx[c] += cellMaxLine;
                }
            }
        }

        qreal totalNaturalPx = 2.0;
        for (int c = 0; c < cols; ++c) {
            totalNaturalPx += maxColPx[c] + 2.0 * padH + 4.0;
        }
        const qreal availPx = qMax<qreal>(260.0, viewport()->width() - 2.0 * m_doc->documentMargin() - 4.0);

        QTextTableFormat tf = table->format();
        tf.clearColumnWidthConstraints();
        if (cols >= 2 && totalNaturalPx > availPx) {
            QVector<qreal> weights(cols, 0.0);
            qreal weightSum = 0.0;
            for (int c = 0; c < cols; ++c) {
                const qreal avgBody = sumBodyPx[c] / static_cast<qreal>(bodyRows);
                const qreal refMax = (hasHeader && rows >= 2 && maxBodyPx[c] > 0.0) ? maxBodyPx[c] : maxColPx[c];
                // Damped Chromium-style column weight: preserves short Kana/vocab columns (`プレゼント`) on 1 line,
                // keeps 1-char `名` (`词性`) compact, and wraps long example sentences smoothly.
                const qreal damped = qMin<qreal>(refMax, m_fontSizePx * 6.5)
                                   + 0.48 * qMax<qreal>(0.0, refMax - m_fontSizePx * 6.5);
                const qreal eff = 2.0 * padH + 4.0 + 0.72 * damped + 0.28 * avgBody;
                weights[c] = qMax<qreal>(2.0 * padH + m_fontSizePx * 1.2, eff);
                weightSum += weights[c];
            }
            QVector<QTextLength> constraints;
            constraints.reserve(cols);
            for (int c = 0; c < cols; ++c) {
                const qreal pct = (weights[c] / qMax<qreal>(1.0, weightSum)) * 99.6;
                constraints.append(QTextLength(QTextLength::PercentageLength, pct));
            }
            tf.setWidth(QTextLength(QTextLength::PercentageLength, 99.6));
            tf.setColumnWidthConstraints(constraints);
        } else {
            tf.setWidth(QTextLength(QTextLength::VariableLength, 0));
        }

        tf.setBorderCollapse(true);
        tf.setBorder(1.0);
        tf.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
        tf.setBorderBrush(tableBorder);
        tf.setCellSpacing(0);
        tf.setCellPadding(0);
        tf.setTopMargin(isFirstBlock ? 0.0 : qRound(m_fontSizePx * 1.45));
        tf.setBottomMargin(qRound(m_fontSizePx * 1.2));
        table->setFormat(tf);

        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                QTextTableCell cell = table->cellAt(r, c);
                if (!cell.isValid()) continue;
                QTextTableCellFormat cf = cell.format().toTableCellFormat();
                cf.setTopPadding(padV);
                cf.setBottomPadding(padV);
                cf.setLeftPadding(padH);
                cf.setRightPadding(padH);
                cf.setBorder(1.0);
                cf.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
                cf.setBorderBrush(tableBorder);

                if (hasHeader && r == 0) {
                    cf.setBackground(tableBg);
                    // Joplin `table th { border-bottom: 2px solid ${theme.codeBorderColor}; }`
                    cf.setBottomBorder(2.0);
                    cf.setBottomBorderStyle(QTextFrameFormat::BorderStyle_Solid);
                    cf.setBottomBorderBrush(tableBorder);
                } else if (hasHeader && (r % 2 == 0)) {
                    cf.setBackground(tableBg);
                }
                cell.setFormat(cf);
            }
        }
    }

    batchCursor.endEditBlock();
    if (formattedAnyTable) {
        // Qt 6 QTextDocumentLayout quirk: formatting a large QTextTable (>= ~200 cell blocks)
        // right after setHtml() can leave trailing blocks AFTER the table (such as `<img>`
        // attachments at the bottom of a vocabulary table) unlaid-out at rect 0x0 so
        // loadResource() is never invoked. Marking the document dirty once after endEditBlock()
        // forces QTextDocumentLayout to lay out every trailing block reliably.
        m_doc->markContentsDirty(0, qMax(1, m_doc->characterCount()));
    }
    m_formattingTables = false;
}
