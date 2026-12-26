#include "MarkdownPreview.h"

#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollBar>

#include "JotTextDocument.h"
#include "core/JotClient.h"

MarkdownPreview::MarkdownPreview(JotClient *client, QWidget *parent)
    : QTextBrowser(parent), m_client(client) {
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));
    m_doc = new JotTextDocument(client, this);
    m_doc->setDocumentMargin(14);
    setDocument(m_doc);
    setOpenLinks(false);
    setOpenExternalLinks(false);

    connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
        const QString scheme = url.scheme().toLower();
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
    const QFont f = ThemeManager::editorFont(customFamily, fontSizePx);
    setFont(f);
    m_doc->setDefaultFont(f);
    m_documentCss = ThemeManager::buildDocumentCss(palette, fontSizePx, customStyleCss, customFamily);
    m_doc->setDefaultStyleSheet(m_documentCss);
    if (!m_lastRawHtml.isEmpty()) {
        setRenderedHtml(m_lastRawHtml, false);
    }
}

void MarkdownPreview::setRenderedHtml(const QString &sanitizedHtml, bool resetScroll) {
    m_lastRawHtml = sanitizedHtml;
    const int scrollVal = resetScroll ? 0 : verticalScrollBar()->value();
    m_doc->setMaxImageWidth(qMax(240, viewport()->width() - 48));
    m_doc->setDefaultStyleSheet(m_documentCss);
    const QString adapted = adaptHtmlForQtDocument(sanitizedHtml);
    m_doc->setHtml(QStringLiteral("<html><body>") + adapted + QStringLiteral("</body></html>"));
    moveCursor(QTextCursor::Start);
    verticalScrollBar()->setValue(scrollVal);
}

void MarkdownPreview::clearCache() {
    m_doc->clearImageCache();
}

void MarkdownPreview::resizeEvent(QResizeEvent *event) {
    QTextBrowser::resizeEvent(event);
    m_doc->setMaxImageWidth(qMax(240, viewport()->width() - 48));
}

QString MarkdownPreview::adaptHtmlForQtDocument(const QString &html) const {
    QString out = html;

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

    // 4. Stretch GFM tables to full preview width (matching Joplin) and apply Joplin alternating zebra
    //    row background directly onto <td> cells (Qt QTextDocument ignores background-color on <tr>).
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
