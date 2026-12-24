#include "MarkdownPreview.h"

#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollBar>

#include "JotTextDocument.h"
#include "core/JotClient.h"

MarkdownPreview::MarkdownPreview(JotClient *client, QWidget *parent)
    : QTextBrowser(parent), m_client(client) {
    m_doc = new JotTextDocument(client, this);
    m_doc->setDocumentMargin(20);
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
    const QFont f = ThemeManager::editorFont(customFamily, fontSizePx);
    setFont(f);
    m_doc->setDefaultFont(f);
    m_documentCss = ThemeManager::buildDocumentCss(palette, fontSizePx, customStyleCss, customFamily);
    m_doc->setDefaultStyleSheet(m_documentCss);
    if (!m_lastRawHtml.isEmpty()) {
        setRenderedHtml(m_lastRawHtml);
    }
}

void MarkdownPreview::setRenderedHtml(const QString &sanitizedHtml) {
    m_lastRawHtml = sanitizedHtml;
    const int scrollVal = verticalScrollBar()->value();
    m_doc->setMaxImageWidth(qMax(240, viewport()->width() - 48));
    m_doc->setDefaultStyleSheet(m_documentCss);
    const QString adapted = adaptHtmlForQtDocument(sanitizedHtml);
    m_doc->setHtml(QStringLiteral("<html><body>") + adapted + QStringLiteral("</body></html>"));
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

    return out;
}
