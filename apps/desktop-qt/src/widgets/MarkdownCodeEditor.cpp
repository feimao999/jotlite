#include "MarkdownCodeEditor.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollBar>
#include <QTextBlock>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

#include "MarkdownHighlighter.h"
#include "core/I18n.h"
#include "core/JoplinSort.h"
#include "core/JotClient.h"

class LineNumberGutterWidget : public QWidget {
public:
    explicit LineNumberGutterWidget(MarkdownCodeEditor *editor)
        : QWidget(editor), m_editor(editor) {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }

protected:
    void paintEvent(QPaintEvent *event) override {
        if (m_editor) m_editor->paintLineNumberGutter(event);
    }

private:
    MarkdownCodeEditor *m_editor = nullptr;
};

MarkdownCodeEditor::MarkdownCodeEditor(QWidget *parent) : QTextEdit(parent) {
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));
    setAcceptRichText(false);
    setAcceptDrops(true);
    setMouseTracking(true);
    if (viewport()) viewport()->setMouseTracking(true);
    setTabStopDistance(28.0);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    document()->setDocumentMargin(15);
    m_highlighter = new MarkdownHighlighter(document());
    m_lineGutter = new LineNumberGutterWidget(this);
    m_lineGutter->setVisible(false);
    setEditorFont(QString(), 15);

    connect(this, &QTextEdit::cursorPositionChanged, this, &MarkdownCodeEditor::updateActiveCursorBlocks);
    connect(this, &QTextEdit::selectionChanged, this, &MarkdownCodeEditor::updateActiveCursorBlocks);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int) {
        if (m_lineGutter && m_lineGutter->isVisible()) m_lineGutter->update();
    });
    connect(document(), &QTextDocument::blockCountChanged, this, [this](int) {
        if (m_showLineNumbers) {
            updateContentWidthMargins();
            updateLineNumberGutterGeometry();
            if (m_lineGutter) m_lineGutter->update();
        }
    });
    connect(document(), &QTextDocument::contentsChange, this, [this](int pos, int removed, int added) {
        if (!m_applyingFormat && (removed > 0 || added > 0)) {
            scheduleLineSpacingForRange(pos, added);
        }
    });
}

void MarkdownCodeEditor::setTheme(const ThemePalette &palette) {
    m_palette = palette;
    m_highlighter->setTheme(palette);
    updateActiveLineHighlight();
    viewport()->update();
    if (m_lineGutter && m_lineGutter->isVisible()) m_lineGutter->update();
    if (m_wikilinkPopup) {
        m_wikilinkPopup->setStyleSheet(
            QStringLiteral("QFrame { background: %1; border: 1px solid %2; border-radius: 6px; }"
                           "QListWidget { background: transparent; border: none; color: %3; font-size: 13px; }"
                           "QListWidget::item { padding: 5px 8px; border-radius: 4px; }"
                           "QListWidget::item:selected { background: %4; color: %5; }")
                .arg(m_palette.bgPanel, m_palette.border, m_palette.fg,
                     m_palette.accentDim, m_palette.fg)
        );
    }
}

void MarkdownCodeEditor::setEditorFont(const QString &fontFamily, int fontSizePx) {
    m_fontSizePx = qBound(10, fontSizePx, 28);
    // Exact Joplin CodeMirror: prose uses Roboto + Microsoft YaHei sans-serif;
    // MarkdownHighlighter selectively applies Consolas + NSimSun monospace to tables & code only.
    const QFont f = ThemeManager::editorFont(QString(), m_fontSizePx);
    setFont(f);
    document()->setDefaultFont(f);
    m_highlighter->setMonospaceFont(fontFamily);
    applyLineSpacing();
    if (m_showLineNumbers) {
        updateContentWidthMargins();
        updateLineNumberGutterGeometry();
        if (m_lineGutter) m_lineGutter->update();
    }
}

void MarkdownCodeEditor::setInlineRenderingEnabled(bool enabled) {
    m_highlighter->setInlineRendering(enabled);
    viewport()->update();
}

bool MarkdownCodeEditor::isInlineRenderingEnabled() const {
    return m_highlighter->inlineRendering();
}

void MarkdownCodeEditor::setAutoMatchingBraces(bool enabled) {
    m_autoMatchingBraces = enabled;
}

void MarkdownCodeEditor::setHighlightActiveLine(bool enabled) {
    m_highlightActiveLine = enabled;
    updateActiveLineHighlight();
}

void MarkdownCodeEditor::setLineNumbersVisible(bool visible) {
    if (m_showLineNumbers == visible) return;
    m_showLineNumbers = visible;
    if (m_lineGutter) {
        m_lineGutter->setVisible(visible);
    }
    updateContentWidthMargins();
    updateLineNumberGutterGeometry();
    if (m_lineGutter && visible) m_lineGutter->update();
}

int MarkdownCodeEditor::lineNumberGutterWidth() const {
    if (!m_showLineNumbers) return 0;
    int digits = 2;
    int maxLines = qMax(1, document()->blockCount());
    while (maxLines >= 100) {
        maxLines /= 10;
        ++digits;
    }
    QFont gf = font();
    gf.setPixelSize(qMax(10, m_fontSizePx - 3));
    const QFontMetrics fm(gf);
    return 14 + fm.horizontalAdvance(QLatin1Char('9')) * digits;
}

void MarkdownCodeEditor::updateLineNumberGutterGeometry() {
    if (!m_lineGutter) return;
    const QRect cr = contentsRect();
    const int gw = lineNumberGutterWidth();
    m_lineGutter->setGeometry(QRect(cr.left(), cr.top(), gw, cr.height()));
}

void MarkdownCodeEditor::paintLineNumberGutter(QPaintEvent *event) {
    if (!m_showLineNumbers || !m_lineGutter) return;
    auto *layout = document()->documentLayout();
    if (!layout) return;

    QPainter p(m_lineGutter);
    const QColor gutterBg(m_palette.isDark ? QStringLiteral("#1c2026") : QStringLiteral("#f8f9fa"));
    const QColor gutterBorder(m_palette.borderSubtle);
    p.fillRect(event->rect(), gutterBg);
    p.setPen(gutterBorder);
    p.drawLine(m_lineGutter->width() - 1, event->rect().top(), m_lineGutter->width() - 1, event->rect().bottom());

    QFont gf = font();
    gf.setPixelSize(qMax(10, m_fontSizePx - 3));
    p.setFont(gf);

    const qreal scrollY = verticalScrollBar()->value();
    const int activeBlock = textCursor().blockNumber();
    const int topY = event->rect().top();
    const int botY = event->rect().bottom();
    const QColor normalFg(m_palette.fgMuted);
    const QColor activeFg(m_palette.fg);

    for (QTextBlock blk = document()->begin(); blk.isValid(); blk = blk.next()) {
        const QRectF br = layout->blockBoundingRect(blk);
        const qreal yTop = br.top() - scrollY;
        if (yTop > botY) break;
        if (yTop + br.height() < topY) continue;
        const int num = blk.blockNumber();
        p.setPen(num == activeBlock ? activeFg : normalFg);
        p.drawText(
            QRectF(0, yTop, m_lineGutter->width() - 7, br.height()),
            Qt::AlignRight | Qt::AlignTop,
            QString::number(num + 1)
        );
    }
}

QList<MarkdownHeadingAnchor> MarkdownCodeEditor::extractHeadings() const {
    QList<MarkdownHeadingAnchor> out;
    bool inFence = false;
    static const QRegularExpression hRe(QStringLiteral("^(#{1,6})\\s+(.+)$"));
    for (QTextBlock blk = document()->begin(); blk.isValid(); blk = blk.next()) {
        const QString t = blk.text();
        if (t.trimmed().startsWith(QStringLiteral("```"))) {
            inFence = !inFence;
            continue;
        }
        if (inFence) continue;
        const auto m = hRe.match(t);
        if (m.hasMatch()) {
            MarkdownHeadingAnchor a;
            a.blockNumber = blk.blockNumber();
            a.level = static_cast<int>(m.captured(1).length());
            a.title = m.captured(2).trimmed();
            // Strip trailing closing hashes like `## Heading ##`
            while (a.title.endsWith(QLatin1Char('#'))) a.title.chop(1);
            a.title = a.title.trimmed();
            if (!a.title.isEmpty()) {
                out.append(a);
            }
        }
    }
    return out;
}

void MarkdownCodeEditor::jumpToBlock(int blockNumber) {
    const QTextBlock blk = document()->findBlockByNumber(qBound(0, blockNumber, qMax(0, document()->blockCount() - 1)));
    if (!blk.isValid()) return;
    QTextCursor c(blk);
    setTextCursor(c);
    if (auto *layout = document()->documentLayout()) {
        const QRectF br = layout->blockBoundingRect(blk);
        verticalScrollBar()->setValue(qMax(0, qRound(br.top() - 12.0)));
    } else {
        ensureCursorVisible();
    }
    setFocus();
}

void MarkdownCodeEditor::currentAnchorPosition(int *headingIndex, double *fraction) const {
    if (headingIndex) *headingIndex = -1;
    if (fraction) *fraction = 0.0;
    auto *layout = document()->documentLayout();
    const QScrollBar *sb = verticalScrollBar();
    if (!layout || !sb) return;
    const double scrollY = static_cast<double>(sb->value());
    const double maxY = static_cast<double>(sb->maximum());
    if (maxY <= 0.0) return;

    const auto headings = extractHeadings();
    if (headings.isEmpty()) {
        if (fraction) *fraction = qBound(0.0, scrollY / maxY, 1.0);
        return;
    }

    QVector<double> ys;
    ys.reserve(headings.size());
    for (const auto &h : headings) {
        const QTextBlock blk = document()->findBlockByNumber(h.blockNumber);
        ys.append(blk.isValid() ? layout->blockBoundingRect(blk).top() : 0.0);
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

void MarkdownCodeEditor::scrollToAnchorPosition(int headingIndex, double fraction) {
    auto *layout = document()->documentLayout();
    QScrollBar *sb = verticalScrollBar();
    if (!layout || !sb) return;
    const double maxY = static_cast<double>(sb->maximum());
    if (maxY <= 0.0) return;

    const auto headings = extractHeadings();
    if (headings.isEmpty()) {
        sb->setValue(qRound(qBound(0.0, fraction, 1.0) * maxY));
        return;
    }
    QVector<double> ys;
    ys.reserve(headings.size());
    for (const auto &h : headings) {
        const QTextBlock blk = document()->findBlockByNumber(h.blockNumber);
        ys.append(blk.isValid() ? layout->blockBoundingRect(blk).top() : 0.0);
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

void MarkdownCodeEditor::setContentMaxWidth(int maxWidthPx) {
    m_contentMaxWidth = qMax(0, maxWidthPx);
    updateContentWidthMargins();
}

void MarkdownCodeEditor::pasteAsText() {
    const QClipboard *cb = QApplication::clipboard();
    if (!cb) return;
    const QString plain = cb->text();
    if (!plain.isEmpty()) {
        textCursor().insertText(plain);
    }
}

void MarkdownCodeEditor::pasteAsMarkdown() {
    const QClipboard *cb = QApplication::clipboard();
    if (!cb) return;
    const QMimeData *md = cb->mimeData();
    if (!md) return;
    if (md->hasImage()) {
        const QImage img = qvariant_cast<QImage>(md->imageData());
        if (!img.isNull()) {
            emit imagePasted(img);
            return;
        }
    }
    if (md->hasHtml() && m_client && m_client->isOpen()) {
        const JotResult r = m_client->call(
            QStringLiteral("html_to_markdown"),
            {{QStringLiteral("html"), md->html()}}
        );
        if (r.ok && !r.value.toString().isEmpty()) {
            textCursor().insertText(r.value.toString());
            return;
        }
    }
    if (md->hasText()) {
        textCursor().insertText(md->text());
    }
}

void MarkdownCodeEditor::contextMenuEvent(QContextMenuEvent *event) {
    QMenu menu(this);
    const bool hasSelection = textCursor().hasSelection();
    const bool ro = isReadOnly();

    // Check if right-clicking on a Joplin resource / image link `![alt](:/id)` or `[label](:/id)`
    // or external http(s) URL (exact upstream Joplin CodeMirror/utils/useContextMenu.ts).
    const QTextCursor clickCur = cursorForPosition(event->pos());
    const QString lineText = clickCur.block().text();
    const int col = clickCur.positionInBlock();
    QString hitResourceId;
    bool hitIsImage = false;
    QString hitExternalUrl;

    static const QRegularExpression resRe(QStringLiteral("(!?)\\[[^\\]]*\\]\\(:/([0-9a-fA-F-]{16,})\\)"));
    auto rit = resRe.globalMatch(lineText);
    while (rit.hasNext()) {
        const auto m = rit.next();
        if (col >= m.capturedStart() && col <= m.capturedEnd()) {
            hitIsImage = !m.captured(1).isEmpty();
            hitResourceId = m.captured(2);
            break;
        }
    }
    if (hitResourceId.isEmpty()) {
        static const QRegularExpression urlRe(QStringLiteral("https?://[^\\s)\\]>\"']+"));
        auto uit = urlRe.globalMatch(lineText);
        while (uit.hasNext()) {
            const auto m = uit.next();
            if (col >= m.capturedStart() && col <= m.capturedEnd()) {
                hitExternalUrl = m.captured(0);
                break;
            }
        }
    }

    if (!hitResourceId.isEmpty() && m_client && m_client->isOpen()) {
        bool isNoteTarget = false;
        if (!hitIsImage) {
            const JotResult noteCheck = m_client->call(QStringLiteral("get_note"), {{QStringLiteral("id"), hitResourceId}});
            isNoteTarget = noteCheck.ok && !noteCheck.value.isNull();
        }
        menu.addAction(isNoteTarget ? L("打开笔记", "Open Note") : L("打开…", "Open…"), [this, hitResourceId]() {
            emit internalLinkClicked(hitResourceId);
        });
        if (!isNoteTarget) {
            menu.addAction(L("另存为…", "Save as…"), [this, hitResourceId]() {
                const JotResult meta = m_client->call(QStringLiteral("get_resource_meta"), {{QStringLiteral("id"), hitResourceId}});
                QString defName = meta.ok ? meta.value.toObject().value(QStringLiteral("filename")).toString() : hitResourceId;
                if (defName.isEmpty()) defName = hitResourceId;
                const QString outPath = QFileDialog::getSaveFileName(this, L("附件另存为", "Save Attachment As"), defName);
                if (!outPath.isEmpty()) {
                    const JotResult sr = m_client->call(QStringLiteral("save_resource_as"), {
                        {QStringLiteral("id"), hitResourceId},
                        {QStringLiteral("dest_path"), outPath},
                    });
                    if (!sr.ok) {
                        QMessageBox::warning(this, L("保存失败", "Save failed"), sr.error);
                    }
                }
            });
        }
        if (hitIsImage) {
            menu.addAction(L("复制图片", "Copy image"), [this, hitResourceId]() {
                const ResourceBytes blob = m_client->readResourceBytes(hitResourceId);
                if (blob.found && !blob.data.isEmpty()) {
                    QImage img;
                    if (img.loadFromData(blob.data)) {
                        QApplication::clipboard()->setImage(img);
                    }
                }
            });
        }
        menu.addAction(L("复制链接地址", "Copy Link Address"), [hitResourceId]() {
            QApplication::clipboard()->setText(QStringLiteral(":/") + hitResourceId);
        });
        menu.addSeparator();
    } else if (!hitExternalUrl.isEmpty()) {
        menu.addAction(L("打开…", "Open…"), [this, hitExternalUrl]() {
            if (m_client) m_client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), hitExternalUrl}});
        });
        menu.addAction(L("复制链接地址", "Copy Link Address"), [hitExternalUrl]() {
            QApplication::clipboard()->setText(hitExternalUrl);
        });
        menu.addSeparator();
    }

    // Exact upstream Joplin CodeMirror `appendEditMenuItems`:
    // Cut (enabled iff selection), Copy (enabled iff selection), Paste, Paste as Markdown
    QAction *cutAct = menu.addAction(L("剪切", "Cut"), this, &QTextEdit::cut);
    cutAct->setEnabled(hasSelection && !ro);
    QAction *copyAct = menu.addAction(L("复制", "Copy"), this, &QTextEdit::copy);
    copyAct->setEnabled(hasSelection);
    QAction *pasteAct = menu.addAction(L("粘贴", "Paste"), this, &QTextEdit::paste);
    pasteAct->setEnabled(!ro);
    QAction *pasteMdAct = menu.addAction(L("粘贴为 Markdown", "Paste as Markdown"), this, &MarkdownCodeEditor::pasteAsMarkdown);
    pasteMdAct->setEnabled(!ro);

    // Table operations submenu when cursor is inside a GFM table
    int tblStart = -1, tblEnd = -1;
    if (!ro && findTableBounds(&tblStart, &tblEnd)) {
        menu.addSeparator();
        QMenu *tblMenu = menu.addMenu(L("表格", "Table"));
        tblMenu->addAction(L("对齐格式化表格", "Format table"), this, &MarkdownCodeEditor::formatTableAtCursor);
        tblMenu->addSeparator();
        tblMenu->addAction(L("在下方插入行", "Insert row below"), this, &MarkdownCodeEditor::insertTableRowBelow);
        tblMenu->addAction(L("在右侧插入列", "Insert column right"), this, &MarkdownCodeEditor::insertTableColumnRight);
        tblMenu->addSeparator();
        tblMenu->addAction(L("删除当前行", "Delete row"), this, &MarkdownCodeEditor::deleteTableRow);
        tblMenu->addAction(L("删除当前列", "Delete column"), this, &MarkdownCodeEditor::deleteTableColumn);
    }

    // Section folding actions for headings / code fences
    const QString curLineTrim = textCursor().block().text().trimmed();
    static const QRegularExpression foldHdrRe(QStringLiteral("^#{1,6}\\s+"));
    const bool foldableLine = foldHdrRe.match(curLineTrim).hasMatch()
                           || curLineTrim.startsWith(QStringLiteral("```"))
                           || m_foldedSections.contains(textCursor().blockNumber());
    if (foldableLine || !m_foldedSections.isEmpty()) {
        menu.addSeparator();
        if (foldableLine) {
            const bool isFolded = m_foldedSections.contains(textCursor().blockNumber());
            menu.addAction(
                isFolded ? L("展开当前区块 (Ctrl+Shift+[)", "Unfold section (Ctrl+Shift+[)")
                         : L("折叠当前区块 (Ctrl+Shift+[)", "Fold section (Ctrl+Shift+[)"),
                this, &MarkdownCodeEditor::toggleFoldAtCurrentBlock
            );
        }
        if (!m_foldedSections.isEmpty()) {
            menu.addAction(L("展开全部折叠 (Ctrl+Shift+])", "Unfold all (Ctrl+Shift+])"), this, &MarkdownCodeEditor::unfoldAll);
        }
    }

    menu.exec(event->globalPos());
}

void MarkdownCodeEditor::updateContentWidthMargins() {
    const int gutterW = lineNumberGutterWidth();
    if (m_contentMaxWidth <= 0) {
        setViewportMargins(gutterW, 0, 0, 0);
        return;
    }
    const int avail = width() - gutterW - (verticalScrollBar()->isVisible() ? verticalScrollBar()->width() : 0);
    const int pad = qMax(0, (avail - m_contentMaxWidth) / 2);
    setViewportMargins(gutterW + pad, 0, pad, 0);
}

void MarkdownCodeEditor::resizeEvent(QResizeEvent *event) {
    QTextEdit::resizeEvent(event);
    updateLineNumberGutterGeometry();
    if (m_contentMaxWidth > 0 || m_showLineNumbers) {
        updateContentWidthMargins();
    }
}

namespace {

    bool isInlineHtmlTag(const QString &s, int start, int *endOut, bool *isBrOut) {
        const int len = s.size();
        const int maxEnd = qMin(start + 200, len);
        int j = start + 1;
        if (j >= maxEnd) return false;
        if (s.at(j) == QLatin1Char('/')) ++j;
        const int nameStart = j;
        while (j < maxEnd && s.at(j).isLetter() && s.at(j).unicode() < 128) ++j;
        if (j == nameStart || j >= maxEnd) return false;
        const QChar after = s.at(j);
        if (after != QLatin1Char('>') && after != QLatin1Char('/') && !after.isSpace()) return false;
        const QString tag = s.mid(nameStart, j - nameStart).toLower();
        const bool br = (tag == QLatin1String("br"));
        const bool ok = br
            || tag == QLatin1String("b") || tag == QLatin1String("strong")
            || tag == QLatin1String("i") || tag == QLatin1String("em")
            || tag == QLatin1String("u") || tag == QLatin1String("s")
            || tag == QLatin1String("del") || tag == QLatin1String("ins")
            || tag == QLatin1String("mark") || tag == QLatin1String("sub")
            || tag == QLatin1String("sup") || tag == QLatin1String("code")
            || tag == QLatin1String("span") || tag == QLatin1String("font")
            || tag == QLatin1String("a") || tag == QLatin1String("small")
            || tag == QLatin1String("big") || tag == QLatin1String("kbd")
            || tag == QLatin1String("ruby") || tag == QLatin1String("rp")
            || tag == QLatin1String("rt");
        if (!ok) return false;
        while (j < maxEnd) {
            if (s.at(j) == QLatin1Char('>')) {
                if (endOut) *endOut = j + 1;
                if (isBrOut) *isBrOut = br;
                return true;
            }
            if (s.at(j) == QLatin1Char('<')) return false;
            ++j;
        }
        return false;
    }

    struct PlainTextMap {
        QString plain;
        QVector<int> origStart;
    };

    PlainTextMap buildPlainTextMap(const QString &raw) {
        PlainTextMap map;
        const int len = raw.size();
        map.plain.reserve(len);
        map.origStart.reserve(len);
        int i = 0;
        while (i < len) {
            const QChar ch = raw.at(i);
            if (ch == QLatin1Char('<')) {
                int tagEnd = 0;
                bool isBr = false;
                if (isInlineHtmlTag(raw, i, &tagEnd, &isBr)) {
                    if (isBr && (map.plain.isEmpty() || !map.plain.back().isSpace())) {
                        map.plain.append(QLatin1Char(' '));
                        map.origStart.append(i);
                    }
                    i = tagEnd;
                    continue;
                }
            }
            if (ch == QLatin1Char('&') && i + 6 <= len
                && raw.mid(i, 6).compare(QLatin1String("&nbsp;"), Qt::CaseInsensitive) == 0) {
                map.plain.append(QLatin1Char(' '));
                map.origStart.append(i);
                i += 6;
                continue;
            }
            if ((ch == QLatin1Char('*') || ch == QLatin1Char('_') || ch == QLatin1Char('=')
                 || ch == QLatin1Char('~') || ch == QLatin1Char('+'))
                && i + 1 < len && raw.at(i + 1) == ch) {
                while (i < len && raw.at(i) == ch) ++i;
                continue;
            }
            if (ch == QLatin1Char('*')) {
                const bool prevWs = (i > 0 && raw.at(i - 1).isSpace());
                const bool nextWs = (i + 1 < len && raw.at(i + 1).isSpace());
                if (prevWs && nextWs) {
                    map.plain.append(ch);
                    map.origStart.append(i);
                }
                ++i;
                continue;
            }
            if (ch == QLatin1Char('_')) {
                const bool prevAlnum = (i > 0 && raw.at(i - 1).unicode() < 128 && raw.at(i - 1).isLetterOrNumber());
                const bool nextAlnum = (i + 1 < len && raw.at(i + 1).unicode() < 128 && raw.at(i + 1).isLetterOrNumber());
                if (prevAlnum && nextAlnum) {
                    map.plain.append(ch);
                    map.origStart.append(i);
                }
                ++i;
                continue;
            }
            if (ch == QLatin1Char('`')) {
                ++i;
                continue;
            }
            map.plain.append(ch);
            map.origStart.append(i);
            ++i;
        }
        return map;
    }

    bool queryHasInlineSyntax(const QString &q) {
        for (const QChar c : q) {
            if (c == QLatin1Char('*') || c == QLatin1Char('_') || c == QLatin1Char('=')
                || c == QLatin1Char('~') || c == QLatin1Char('+') || c == QLatin1Char('`')
                || c == QLatin1Char('<')) {
                return true;
            }
        }
        return false;
    }

    void expandSpanToOpeningDelimiter(const QString &raw, int *docStart, int *docEnd) {
        if (!docStart || !docEnd || *docStart < 2) return;
        const QStringView span(raw.constData() + *docStart, *docEnd - *docStart);
        static const QStringList markers = {
            QStringLiteral("**"), QStringLiteral("__"), QStringLiteral("=="),
            QStringLiteral("~~"), QStringLiteral("++")
        };
        for (const QString &m : markers) {
            if (raw.mid(*docStart - 2, 2) == m && span.contains(m)) {
                *docStart -= 2;
                break;
            }
        }
    }

    bool findInPlainMap(
        const QString &raw,
        const PlainTextMap &map,
        const QString &plainQuery,
        int docAnchorPos,
        bool backward,
        bool caseSensitive,
        int *outDocStart,
        int *outDocEnd
    ) {
        if (plainQuery.isEmpty() || map.plain.isEmpty()) return false;
        const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
        int hitPlainIdx = -1;
        if (!backward) {
            int startPlain = 0;
            while (startPlain < map.origStart.size() && map.origStart.at(startPlain) < docAnchorPos) {
                ++startPlain;
            }
            hitPlainIdx = map.plain.indexOf(plainQuery, startPlain, cs);
            if (hitPlainIdx < 0 && startPlain > 0) {
                hitPlainIdx = map.plain.indexOf(plainQuery, 0, cs);
            }
        } else {
            int maxPlainEnd = map.origStart.size();
            while (maxPlainEnd > 0 && map.origStart.at(maxPlainEnd - 1) >= docAnchorPos) {
                --maxPlainEnd;
            }
            const int searchFrom = maxPlainEnd - plainQuery.size();
            if (searchFrom >= 0) {
                hitPlainIdx = map.plain.lastIndexOf(plainQuery, searchFrom, cs);
            }
            if (hitPlainIdx < 0) {
                hitPlainIdx = map.plain.lastIndexOf(plainQuery, -1, cs);
            }
        }
        if (hitPlainIdx < 0 || hitPlainIdx + plainQuery.size() > map.origStart.size()) {
            return false;
        }
        int dStart = map.origStart.at(hitPlainIdx);
        int dEnd = map.origStart.at(hitPlainIdx + plainQuery.size() - 1) + 1;
        expandSpanToOpeningDelimiter(raw, &dStart, &dEnd);
        if (outDocStart) *outDocStart = dStart;
        if (outDocEnd) *outDocEnd = dEnd;
        return true;
    }

    bool findFirstInEditor(QTextDocument *doc, const QString &term, QTextCursor *outCursor) {
        if (!doc || term.isEmpty()) return false;
        QTextCursor lit = doc->find(term, 0);
        if (!lit.isNull()) {
            if (outCursor) *outCursor = lit;
            return true;
        }
        const QString raw = doc->toPlainText();
        const PlainTextMap map = buildPlainTextMap(raw);
        const QString plainTerm = buildPlainTextMap(term).plain;
        int dStart = 0;
        int dEnd = 0;
        if (findInPlainMap(raw, map, plainTerm, 0, false, false, &dStart, &dEnd)) {
            QTextCursor c(doc);
            c.setPosition(dStart);
            c.setPosition(dEnd, QTextCursor::KeepAnchor);
            if (outCursor) *outCursor = c;
            return true;
        }
        return false;
    }

} // namespace

void MarkdownCodeEditor::setSearchHighlightTerms(const QStringList &terms, bool scrollToFirst) {
    m_searchTerms = terms;
    updateActiveLineHighlight();
    if (scrollToFirst && !m_searchTerms.isEmpty()) {
        QTextCursor first;
        if (findFirstInEditor(document(), m_searchTerms.first(), &first) && !first.isNull()) {
            setTextCursor(first);
            ensureCursorVisible();
        }
    }
}

bool MarkdownCodeEditor::detectLinkAtPos(const QPoint &pos, QString *internalId, QString *externalUrl) const {
    if (internalId) internalId->clear();
    if (externalUrl) externalUrl->clear();
    const QTextCursor clickCur = cursorForPosition(pos);
    const QString lineText = clickCur.block().text();
    const int col = clickCur.positionInBlock();

    static const QRegularExpression resRe(QStringLiteral("(!?)\\[[^\\]]*\\]\\(:/([0-9a-fA-F-]{16,})\\)"));
    auto rit = resRe.globalMatch(lineText);
    while (rit.hasNext()) {
        const auto m = rit.next();
        if (col >= m.capturedStart() && col <= m.capturedEnd()) {
            if (internalId) *internalId = m.captured(2);
            return true;
        }
    }
    static const QRegularExpression urlRe(QStringLiteral("https?://[^\\s)\\]>\"']+"));
    auto uit = urlRe.globalMatch(lineText);
    while (uit.hasNext()) {
        const auto m = uit.next();
        if (col >= m.capturedStart() && col <= m.capturedEnd()) {
            if (externalUrl) *externalUrl = m.captured(0);
            return true;
        }
    }
    return false;
}

void MarkdownCodeEditor::mouseMoveEvent(QMouseEvent *event) {
    if (event->modifiers() & Qt::ControlModifier) {
        if (detectLinkAtPos(event->pos(), nullptr, nullptr)) {
            viewport()->setCursor(Qt::PointingHandCursor);
            QTextEdit::mouseMoveEvent(event);
            return;
        }
    }
    if (viewport()->cursor().shape() == Qt::PointingHandCursor) {
        viewport()->setCursor(Qt::IBeamCursor);
    }
    QTextEdit::mouseMoveEvent(event);
}

void MarkdownCodeEditor::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && (event->modifiers() & Qt::ControlModifier)) {
        QString intId;
        QString extUrl;
        if (detectLinkAtPos(event->pos(), &intId, &extUrl)) {
            if (!intId.isEmpty()) {
                emit internalLinkClicked(intId);
                event->accept();
                return;
            }
            if (!extUrl.isEmpty()) {
                emit externalUrlClicked(extUrl);
                event->accept();
                return;
            }
        }
    }
    QTextEdit::mousePressEvent(event);
}

void MarkdownCodeEditor::updateActiveLineHighlight() {
    QList<QTextEdit::ExtraSelection> sels;
    // NOTE: Active-line highlight is painted directly in paintEvent() instead of using
    // QTextFormat::FullWidthSelection in QTextEdit::ExtraSelection, avoiding a Qt 6
    // QTextDocumentLayout::draw() NULL QTextLine::textStart() crash (0xC0000005) when
    // pasting multi-screen text ending with a trailing newline.
    if (!m_searchTerms.isEmpty()) {
        const QColor hitBg = m_palette.isDark ? QColor(QStringLiteral("#854d0e"))
                                              : QColor(QStringLiteral("#fde047"));
        const QColor hitFg = m_palette.isDark ? QColor(QStringLiteral("#fef08a"))
                                              : QColor(QStringLiteral("#111827"));
        const QString raw = toPlainText();
        const PlainTextMap map = buildPlainTextMap(raw);
        int totalHits = 0;
        for (const QString &term : m_searchTerms) {
            if (term.trimmed().isEmpty()) continue;
            const QString plainTerm = buildPlainTextMap(term).plain;
            if (!plainTerm.isEmpty() && !queryHasInlineSyntax(term)) {
                int idx = 0;
                while (totalHits < 400 && (idx = map.plain.indexOf(plainTerm, idx, Qt::CaseInsensitive)) >= 0) {
                    int dStart = map.origStart.at(idx);
                    int dEnd = map.origStart.at(idx + plainTerm.size() - 1) + 1;
                    expandSpanToOpeningDelimiter(raw, &dStart, &dEnd);
                    QTextCursor cur(document());
                    cur.setPosition(dStart);
                    cur.setPosition(dEnd, QTextCursor::KeepAnchor);
                    QTextEdit::ExtraSelection hs;
                    hs.cursor = cur;
                    hs.format.setBackground(hitBg);
                    hs.format.setForeground(hitFg);
                    sels.append(hs);
                    ++totalHits;
                    idx += plainTerm.size();
                }
            } else {
                QTextCursor cur(document());
                while (totalHits < 400 && !(cur = document()->find(term, cur)).isNull()) {
                    QTextEdit::ExtraSelection hs;
                    hs.cursor = cur;
                    hs.format.setBackground(hitBg);
                    hs.format.setForeground(hitFg);
                    sels.append(hs);
                    ++totalHits;
                }
            }
        }
    }
    setExtraSelections(sels);
    if (viewport()) viewport()->update();
}

void MarkdownCodeEditor::setMarkdownQuietly(const QString &markdown) {
    hideWikilinkPopup();
    if (!m_foldedSections.isEmpty()) {
        unfoldAll();
    }
    if (toPlainText() == markdown) {
        return;
    }
    const QSignalBlocker blocker(this);
    m_applyingFormat = true;
    setPlainText(markdown);
    m_applyingFormat = false;
    applyLineSpacing();
    QTextCursor top(document());
    top.movePosition(QTextCursor::Start);
    setTextCursor(top);
    m_highlighter->setActiveBlockRange(0, 0);
    document()->setModified(false);
    updateActiveLineHighlight();
    viewport()->update();
}

void MarkdownCodeEditor::applyLineSpacing() {
    if (m_applyingFormat) return;
    m_applyingFormat = true;
    const QSignalBlocker blocker(this);
    // CRITICAL: Never block signals on document()! QTextDocumentLayout relies on
    // QTextDocument signals to stay in sync with block layout mutations.
    const bool wasMod = document()->isModified();

    // Exact Joplin CodeMirror effective line height (~30.2px physical @ 125% DPI for 15px font)
    const qreal exactLinePx = static_cast<qreal>(m_fontSizePx) * 1.65;
    QTextCursor c(document());
    c.beginEditBlock();
    c.select(QTextCursor::Document);
    QTextBlockFormat bf;
    bf.setLineHeight(exactLinePx, QTextBlockFormat::FixedHeight);
    c.mergeBlockFormat(bf);
    c.endEditBlock();

    document()->setModified(wasMod);
    m_applyingFormat = false;
}

void MarkdownCodeEditor::scheduleLineSpacingForRange(int pos, int added) {
    const int lo = qMax(0, pos);
    const int hi = qMax(lo, pos + qMax(0, added));
    if (m_pendingSpacingStart < 0 || lo < m_pendingSpacingStart) m_pendingSpacingStart = lo;
    if (hi > m_pendingSpacingEnd) m_pendingSpacingEnd = hi;
    if (!m_spacingScheduled) {
        m_spacingScheduled = true;
        QTimer::singleShot(0, this, &MarkdownCodeEditor::flushPendingLineSpacing);
    }
}

void MarkdownCodeEditor::flushPendingLineSpacing() {
    m_spacingScheduled = false;
    if (m_pendingSpacingStart < 0) return;
    const int start = m_pendingSpacingStart;
    const int len = qMax(0, m_pendingSpacingEnd - start);
    m_pendingSpacingStart = -1;
    m_pendingSpacingEnd = -1;
    applyLineSpacingForRange(start, len);
}

void MarkdownCodeEditor::applyLineSpacingForRange(int pos, int added) {
    if (m_applyingFormat) return;
    const qreal exactLinePx = static_cast<qreal>(m_fontSizePx) * 1.65;
    const int docLen = qMax(0, document()->characterCount() - 1);
    QTextBlock startB = document()->findBlock(qBound(0, pos, docLen));
    QTextBlock endB = document()->findBlock(qBound(0, pos + qMax(0, added), docLen));
    if (!startB.isValid()) return;
    if (!endB.isValid()) endB = document()->lastBlock();

    // Fast skip if every affected block already has the exact Joplin line height!
    bool needsFix = false;
    for (QTextBlock b = startB; b.isValid(); b = b.next()) {
        const QTextBlockFormat cur = b.blockFormat();
        if (cur.lineHeightType() != QTextBlockFormat::FixedHeight ||
            qAbs(cur.lineHeight() - exactLinePx) > 0.1) {
            needsFix = true;
            break;
        }
        if (b == endB) break;
    }
    if (!needsFix) return;

    m_applyingFormat = true;
    const QSignalBlocker blocker(this);
    // CRITICAL: Never block document() signals — QTextDocumentLayout must receive relayout events!
    const bool wasMod = document()->isModified();

    QTextCursor c(document());
    c.beginEditBlock();
    QTextBlockFormat bf;
    bf.setLineHeight(exactLinePx, QTextBlockFormat::FixedHeight);
    c.setPosition(startB.position());
    c.setPosition(endB.position() + endB.text().length(), QTextCursor::KeepAnchor);
    c.mergeBlockFormat(bf);
    c.endEditBlock();

    document()->setModified(wasMod);
    m_applyingFormat = false;
}

void MarkdownCodeEditor::updateActiveCursorBlocks() {
    const QTextCursor c = textCursor();
    const int startB = document()->findBlock(c.selectionStart()).blockNumber();
    const int endB = document()->findBlock(c.selectionEnd()).blockNumber();

    // CRITICAL: Block ONLY `this` (QTextEdit::textChanged), NEVER `document()`!
    // Blocking `document()` swallows QTextDocumentLayout's invalidation notifications
    // from QSyntaxHighlighter::rehighlightBlock(), leaving newly pasted/cursor blocks
    // with empty QTextLayout lines that crash QTextDocumentLayout::draw() (0xC0000005).
    m_applyingFormat = true;
    const QSignalBlocker edBlocker(this);
    const bool wasMod = document()->isModified();
    m_highlighter->setActiveBlockRange(qMin(startB, endB), qMax(startB, endB));
    document()->setModified(wasMod);
    m_applyingFormat = false;

    updateActiveLineHighlight();
    viewport()->update();
    if (m_lineGutter && m_lineGutter->isVisible()) m_lineGutter->update();
}

void MarkdownCodeEditor::paintEvent(QPaintEvent *event) {
    QTextEdit::paintEvent(event);

    // Safe active-line highlight painted directly over the active line rect (zero QTextDocumentLayout selection risk)
    if (m_highlightActiveLine && !isReadOnly() && !textCursor().hasSelection()) {
        const QRect cr = cursorRect();
        if (cr.isValid() && cr.height() > 0 && cr.bottom() >= 0 && cr.top() <= viewport()->height()) {
            QPainter ap(viewport());
            const QColor tint = m_palette.isDark ? QColor(255, 255, 255, 13) : QColor(15, 23, 42, 11);
            ap.fillRect(QRect(0, cr.top(), viewport()->width(), cr.height()), tint);
        }
    }

    // Paint folded-section pill badges (`⋯ +N 行`) at end of folded heading/fence lines
    if (!m_foldedSections.isEmpty()) {
        if (auto *layout = document()->documentLayout()) {
            QPainter fp(viewport());
            fp.setRenderHint(QPainter::Antialiasing, true);
            const qreal scrollY = verticalScrollBar()->value();
            const qreal scrollX = horizontalScrollBar()->value();
            const int vpH = viewport()->height();
            QFont badgeFont = font();
            badgeFont.setPixelSize(qMax(10, m_fontSizePx - 3));
            fp.setFont(badgeFont);
            const QFontMetrics fm(badgeFont);
            const QFontMetrics bodyFm(font());
            for (auto it = m_foldedSections.constBegin(); it != m_foldedSections.constEnd(); ++it) {
                const QTextBlock blk = document()->findBlockByNumber(it.key());
                if (!blk.isValid() || !blk.isVisible()) continue;
                const QRectF br = layout->blockBoundingRect(blk);
                const qreal yTop = br.top() - scrollY;
                if (yTop > vpH || yTop + br.height() < 0) continue;
                const QString badge = L(" ⋯ (+%1 行) ", " ⋯ (+%1 lines) ").arg(it.value());
                const int textW = bodyFm.horizontalAdvance(blk.text());
                const int badgeW = fm.horizontalAdvance(badge) + 8;
                const int badgeH = qMin(static_cast<int>(br.height()) - 2, fm.height() + 4);
                const qreal x = document()->documentMargin() - scrollX + textW + 10;
                const qreal y = yTop + (br.height() - badgeH) * 0.5;
                const QRectF pill(x, y, badgeW, badgeH);
                fp.setPen(QColor(m_palette.border));
                fp.setBrush(QColor(m_palette.isDark ? QStringLiteral("#2c3440") : QStringLiteral("#eef2f6")));
                fp.drawRoundedRect(pill, 4, 4);
                fp.setPen(QColor(m_palette.fgMuted));
                fp.drawText(pill, Qt::AlignCenter, badge);
            }
        }
    }

    if (!m_highlighter->inlineRendering()) {
        return;
    }

    // Paint exact Joplin CodeMirror 2px horizontal dividers for non-cursor HR lines (`---` / `* * *`)
    auto *layout = document()->documentLayout();
    if (!layout) return;

    QPainter p(viewport());
    const qreal scrollY = verticalScrollBar()->value();
    const qreal scrollX = horizontalScrollBar()->value();
    const qreal margin = document()->documentMargin();
    const qreal leftX = margin - scrollX;
    const qreal rightX = viewport()->width() - margin;
    const int vpH = viewport()->height();

    const QColor hrColor(m_palette.border);
    p.setPen(Qt::NoPen);
    p.setBrush(hrColor);

    for (QTextBlock blk = document()->begin(); blk.isValid(); blk = blk.next()) {
        const int st = blk.userState();
        if (st > 0 && (st & MarkdownHighlighter::StateHiddenHr)) {
            const QRectF br = layout->blockBoundingRect(blk);
            const qreal yTop = br.top() - scrollY;
            if (yTop > vpH) break;
            if (yTop + br.height() < 0) continue;
            const qreal lineY = yTop + br.height() * 0.5 - 1.0;
            p.drawRect(QRectF(leftX, lineY, qMax<qreal>(10.0, rightX - leftX), 2.0));
        }
    }
}

void MarkdownCodeEditor::wrapSelection(const QString &prefix, const QString &suffix, const QString &placeholder) {
    QTextCursor c = textCursor();
    c.beginEditBlock();
    if (c.hasSelection()) {
        const QString sel = c.selectedText().replace(QChar(0x2029), QLatin1Char('\n'));
        if (sel.startsWith(prefix) && sel.endsWith(suffix) && sel.length() >= prefix.length() + suffix.length()) {
            c.insertText(sel.mid(prefix.length(), sel.length() - prefix.length() - suffix.length()));
        } else {
            c.insertText(prefix + sel + suffix);
        }
    } else {
        const int pos = c.position();
        c.insertText(prefix + placeholder + suffix);
        c.setPosition(pos + prefix.length());
        c.setPosition(pos + prefix.length() + placeholder.length(), QTextCursor::KeepAnchor);
    }
    c.endEditBlock();
    setTextCursor(c);
    setFocus();
}

void MarkdownCodeEditor::prefixSelectedLines(const QString &prefix, bool toggle) {
    QTextCursor c = textCursor();
    const int startPos = c.selectionStart();
    const int endPos = c.selectionEnd();
    QTextBlock startBlock = document()->findBlock(startPos);
    QTextBlock endBlock = document()->findBlock(endPos);

    c.beginEditBlock();
    int idx = 1;
    for (QTextBlock b = startBlock; b.isValid(); b = b.next()) {
        QTextCursor lineCur(b);
        const QString line = b.text();
        QString actualPrefix = prefix;
        if (prefix == QStringLiteral("1. ")) {
            actualPrefix = QStringLiteral("%1. ").arg(idx++);
        }
        if (toggle && line.startsWith(actualPrefix)) {
            lineCur.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, actualPrefix.length());
            lineCur.removeSelectedText();
        } else {
            lineCur.insertText(actualPrefix);
        }
        if (b == endBlock) break;
    }
    c.endEditBlock();
    setFocus();
}

void MarkdownCodeEditor::setHeadingLevel(int level) {
    QTextCursor c = textCursor();
    QTextBlock b = c.block();
    const QString line = b.text();
    static const QRegularExpression re(QStringLiteral("^#{1,6}\\s+"));
    QString stripped = line;
    stripped.remove(re);

    QString target = stripped;
    if (level >= 1 && level <= 6) {
        target = QString(level, QLatin1Char('#')) + QLatin1Char(' ') + stripped;
    }

    c.beginEditBlock();
    c.movePosition(QTextCursor::StartOfBlock);
    c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    c.insertText(target);
    c.endEditBlock();
    setTextCursor(c);
    setFocus();
}

void MarkdownCodeEditor::applyAction(const QString &action, const QString &dateTimeText) {
    if (action == QStringLiteral("undo")) { undo(); return; }
    if (action == QStringLiteral("redo")) { redo(); return; }
    if (action == QStringLiteral("bold")) { wrapSelection("**", "**", "粗体"); return; }
    if (action == QStringLiteral("italic")) { wrapSelection("*", "*", "斜体"); return; }
    if (action == QStringLiteral("underline")) { wrapSelection("++", "++", "下划线"); return; }
    if (action == QStringLiteral("strike")) { wrapSelection("~~", "~~", "删除线"); return; }
    if (action == QStringLiteral("highlight")) { wrapSelection("==", "==", "高亮"); return; }
    if (action == QStringLiteral("superscript")) { wrapSelection("^", "^", "上标"); return; }
    if (action == QStringLiteral("subscript")) { wrapSelection("~", "~", "下标"); return; }
    if (action == QStringLiteral("inlineCode")) { wrapSelection("`", "`", "code"); return; }
    if (action == QStringLiteral("codeBlock")) { wrapSelection("\n```\n", "\n```\n", "code"); return; }
    if (action == QStringLiteral("textCode")) {
        const QTextCursor c = textCursor();
        if (c.hasSelection() && c.selectedText().contains(QChar(0x2029))) {
            wrapSelection("\n```\n", "\n```\n", "code");
        } else {
            wrapSelection("`", "`", "code");
        }
        return;
    }
    if (action == QStringLiteral("heading")) {
        // Exact Joplin `textHeading` toolbar toggle: toggle `## ` on current line (or strip existing `#` prefix)
        QTextBlock b = textCursor().block();
        static const QRegularExpression hRe(QStringLiteral("^(#{1,6})\\s+"));
        const auto m = hRe.match(b.text());
        setHeadingLevel(m.hasMatch() ? 0 : 2);
        return;
    }
    if (action == QStringLiteral("link")) { wrapSelection("[", "](https://)", "链接文字"); return; }
    if (action == QStringLiteral("bulletList")) { prefixSelectedLines("- "); return; }
    if (action == QStringLiteral("orderedList")) { prefixSelectedLines("1. ", false); return; }
    if (action == QStringLiteral("taskList")) { prefixSelectedLines("- [ ] "); return; }
    if (action == QStringLiteral("quote")) { prefixSelectedLines("> "); return; }
    if (action == QStringLiteral("hr")) {
        textCursor().insertText(QStringLiteral("\n---\n"));
        setFocus();
        return;
    }
    if (action == QStringLiteral("table")) {
        textCursor().insertText(QStringLiteral("\n| 列 1 | 列 2 |\n| --- | --- |\n| 内容 1 | 内容 2 |\n"));
        setFocus();
        return;
    }
    if (action == QStringLiteral("mathInline")) { wrapSelection("$", "$", "E=mc^2"); return; }
    if (action == QStringLiteral("mathBlock")) { wrapSelection("\n$$\n", "\n$$\n", "\\sum_{i=1}^{n} i"); return; }
    if (action == QStringLiteral("mermaid")) {
        textCursor().insertText(QStringLiteral("\n```mermaid\nflowchart LR\n  A --> B\n```\n"));
        setFocus();
        return;
    }
    if (action == QStringLiteral("toc")) {
        textCursor().insertText(QStringLiteral("\n[toc]\n"));
        setFocus();
        return;
    }
    if (action == QStringLiteral("dateTime")) {
        textCursor().insertText(dateTimeText);
        setFocus();
        return;
    }
    if (action == QStringLiteral("clearFormat")) {
        QTextCursor c = textCursor();
        if (c.hasSelection()) {
            QString s = c.selectedText();
            s.remove(QRegularExpression(QStringLiteral("(\\*\\*|__|~~|\\+\\+|==|`|\\*|\\^|~)")));
            c.insertText(s);
        }
        return;
    }
    if (action == QStringLiteral("deleteLine")) { deleteCurrentLine(); return; }
    if (action == QStringLiteral("duplicateLine")) { duplicateCurrentLine(); return; }
    if (action == QStringLiteral("swapLineUp")) { swapCurrentLine(-1); return; }
    if (action == QStringLiteral("swapLineDown")) { swapCurrentLine(1); return; }
    if (action == QStringLiteral("indentMore")) { indentSelectedLines(false); return; }
    if (action == QStringLiteral("indentLess")) { indentSelectedLines(true); return; }
    if (action == QStringLiteral("sortSelectedLines")) { sortSelectedLines(); return; }
    if (action == QStringLiteral("pasteAsText")) { pasteAsText(); return; }
    if (action.startsWith(QStringLiteral("heading"))) {
        bool ok = false;
        const int lvl = action.mid(7).toInt(&ok);
        setHeadingLevel(ok ? lvl : 2);
    }
}

void MarkdownCodeEditor::deleteCurrentLine() {
    QTextCursor c = textCursor();
    c.beginEditBlock();
    c.movePosition(QTextCursor::StartOfBlock);
    c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    if (!c.atEnd()) {
        c.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor);
    } else if (!c.atStart()) {
        c.movePosition(QTextCursor::StartOfBlock);
        c.movePosition(QTextCursor::Left);
        c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        c.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
    }
    c.removeSelectedText();
    c.endEditBlock();
    setTextCursor(c);
}

void MarkdownCodeEditor::duplicateCurrentLine() {
    QTextCursor c = textCursor();
    const QString line = c.block().text();
    c.beginEditBlock();
    c.movePosition(QTextCursor::EndOfBlock);
    c.insertText(QLatin1Char('\n') + line);
    c.endEditBlock();
    setTextCursor(c);
}

void MarkdownCodeEditor::swapCurrentLine(int delta) {
    QTextCursor c = textCursor();
    QTextBlock cur = c.block();
    QTextBlock other = (delta < 0) ? cur.previous() : cur.next();
    if (!cur.isValid() || !other.isValid()) return;
    const int col = c.positionInBlock();
    const QString curText = cur.text();
    const QString otherText = other.text();

    c.beginEditBlock();
    QTextCursor cCur(cur);
    cCur.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    cCur.insertText(otherText);
    QTextCursor cOther(other);
    cOther.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    cOther.insertText(curText);
    c.endEditBlock();

    QTextCursor next(other);
    next.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, qMin(col, curText.length()));
    setTextCursor(next);
}

void MarkdownCodeEditor::indentSelectedLines(bool unindent) {
    QTextCursor c = textCursor();
    const int startPos = c.selectionStart();
    const int endPos = c.selectionEnd();
    QTextBlock startB = document()->findBlock(startPos);
    QTextBlock endB = document()->findBlock(endPos);

    c.beginEditBlock();
    for (QTextBlock b = startB; b.isValid(); b = b.next()) {
        QTextCursor lc(b);
        if (unindent) {
            const QString t = b.text();
            if (t.startsWith(QStringLiteral("  "))) {
                lc.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 2);
                lc.removeSelectedText();
            } else if (t.startsWith(QLatin1Char('\t')) || t.startsWith(QLatin1Char(' '))) {
                lc.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 1);
                lc.removeSelectedText();
            }
        } else {
            lc.insertText(QStringLiteral("  "));
        }
        if (b == endB) break;
    }
    c.endEditBlock();
}

void MarkdownCodeEditor::sortSelectedLines() {
    QTextCursor c = textCursor();
    if (!c.hasSelection()) return;
    QTextBlock startB = document()->findBlock(c.selectionStart());
    QTextBlock endB = document()->findBlock(c.selectionEnd());
    if (startB == endB) return;

    QStringList lines;
    for (QTextBlock b = startB; b.isValid(); b = b.next()) {
        lines.append(b.text());
        if (b == endB) break;
    }
    const QCollator col = JoplinSort::makeCollator();
    std::stable_sort(lines.begin(), lines.end(), [&](const QString &a, const QString &b) {
        return JoplinSort::compareNatural(a, b, col) < 0;
    });

    c.beginEditBlock();
    c.setPosition(startB.position());
    c.setPosition(endB.position() + endB.text().length(), QTextCursor::KeepAnchor);
    c.insertText(lines.join(QLatin1Char('\n')));
    c.endEditBlock();
    setTextCursor(c);
}

void MarkdownCodeEditor::insertAttachmentMarkdown(const QString &filename, const QString &resourceId, bool isImage) {
    const QString snippet = isImage
        ? QStringLiteral("![%1](:/%2)").arg(filename, resourceId)
        : QStringLiteral("[%1](:/%2)").arg(filename, resourceId);
    textCursor().insertText(snippet);
    setFocus();
}

bool MarkdownCodeEditor::findText(
    const QString &query,
    bool backward,
    bool caseSensitive,
    bool wholeWord,
    bool useRegex
) {
    if (query.isEmpty()) return false;
    QTextDocument::FindFlags flags;
    if (backward) flags |= QTextDocument::FindBackward;
    if (caseSensitive) flags |= QTextDocument::FindCaseSensitively;
    if (wholeWord) flags |= QTextDocument::FindWholeWords;

    if (useRegex) {
        QRegularExpression::PatternOptions opts = QRegularExpression::UseUnicodePropertiesOption;
        if (!caseSensitive) opts |= QRegularExpression::CaseInsensitiveOption;
        const QString pattern = wholeWord ? (QStringLiteral("\\b(?:") + query + QStringLiteral(")\\b")) : query;
        const QRegularExpression re(pattern, opts);
        if (!re.isValid()) return false;
        QTextCursor found = document()->find(re, textCursor(), flags);
        if (found.isNull()) {
            QTextCursor wrap = textCursor();
            wrap.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
            found = document()->find(re, wrap, flags);
        }
        if (!found.isNull()) {
            setTextCursor(found);
            ensureCursorVisible();
            return true;
        }
        return false;
    }

    const bool hasSyntax = queryHasInlineSyntax(query);
    if (hasSyntax || wholeWord) {
        if (find(query, flags)) return true;
        QTextCursor wrap = textCursor();
        wrap.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
        setTextCursor(wrap);
        if (find(query, flags)) return true;
        if (wholeWord) return false;
    }

    // Format-agnostic search: matches across inline Markdown/HTML markers (e.g. `**あ**いうえ`)
    const QString raw = toPlainText();
    const PlainTextMap map = buildPlainTextMap(raw);
    const QString plainQuery = buildPlainTextMap(query).plain;
    if (!plainQuery.isEmpty()) {
        const QTextCursor cur = textCursor();
        const int anchorPos = backward ? cur.selectionStart() : cur.selectionEnd();
        int dStart = 0;
        int dEnd = 0;
        if (findInPlainMap(raw, map, plainQuery, anchorPos, backward, caseSensitive, &dStart, &dEnd)) {
            QTextCursor next(document());
            next.setPosition(dStart);
            next.setPosition(dEnd, QTextCursor::KeepAnchor);
            setTextCursor(next);
            ensureCursorVisible();
            return true;
        }
    }

    if (!hasSyntax) {
        if (find(query, flags)) return true;
        QTextCursor c = textCursor();
        c.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
        setTextCursor(c);
        return find(query, flags);
    }
    return false;
}

QPair<int, int> MarkdownCodeEditor::matchCountInfo(
    const QString &query,
    bool caseSensitive,
    bool wholeWord,
    bool useRegex
) const {
    if (query.isEmpty()) return {0, 0};
    const QString raw = toPlainText();
    const int selStart = textCursor().selectionStart();
    const int selEnd = textCursor().selectionEnd();
    int total = 0;
    int currentIdx = 0;

    if (useRegex || wholeWord || queryHasInlineSyntax(query)) {
        QRegularExpression::PatternOptions opts = QRegularExpression::UseUnicodePropertiesOption;
        if (!caseSensitive) opts |= QRegularExpression::CaseInsensitiveOption;
        QString pat = useRegex ? query : QRegularExpression::escape(query);
        if (wholeWord) pat = QStringLiteral("\\b(?:") + pat + QStringLiteral(")\\b");
        const QRegularExpression re(pat, opts);
        if (!re.isValid()) return {0, 0};
        auto it = re.globalMatch(raw);
        while (it.hasNext() && total < 5000) {
            const auto m = it.next();
            if (m.capturedLength() == 0) continue;
            ++total;
            if (currentIdx == 0 && m.capturedStart() == selStart && m.capturedEnd() == selEnd) {
                currentIdx = total;
            }
        }
        return {currentIdx, total};
    }

    const PlainTextMap map = buildPlainTextMap(raw);
    const QString plainQuery = buildPlainTextMap(query).plain;
    if (plainQuery.isEmpty()) return {0, 0};
    const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    int pos = 0;
    while (total < 5000) {
        const int hit = map.plain.indexOf(plainQuery, pos, cs);
        if (hit < 0) break;
        const int hitEnd = hit + plainQuery.size();
        int dStart = map.origStart.at(hit);
        int dEnd = map.origStart.at(hitEnd - 1) + 1;
        expandSpanToOpeningDelimiter(raw, &dStart, &dEnd);
        ++total;
        if (currentIdx == 0 && selStart <= dEnd && selEnd >= dStart && selStart < selEnd) {
            currentIdx = total;
        }
        pos = hit + qMax(1, plainQuery.size());
    }
    return {currentIdx, total};
}

int MarkdownCodeEditor::replaceCurrent(
    const QString &query,
    const QString &replacement,
    bool caseSensitive,
    bool wholeWord,
    bool useRegex
) {
    if (query.isEmpty()) return 0;
    QTextCursor c = textCursor();
    if (c.hasSelection()) {
        const QString sel = c.selectedText();
        bool matchesSel = false;
        if (useRegex) {
            QRegularExpression::PatternOptions opts = QRegularExpression::UseUnicodePropertiesOption;
            if (!caseSensitive) opts |= QRegularExpression::CaseInsensitiveOption;
            const QRegularExpression re(QStringLiteral("^(?:") + query + QStringLiteral(")$"), opts);
            matchesSel = re.isValid() && re.match(sel).hasMatch();
        } else {
            const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
            matchesSel = (sel.compare(query, cs) == 0)
                      || (buildPlainTextMap(sel).plain.compare(buildPlainTextMap(query).plain, cs) == 0);
        }
        if (matchesSel) {
            c.insertText(replacement);
            findText(query, false, caseSensitive, wholeWord, useRegex);
            return 1;
        }
    }
    if (findText(query, false, caseSensitive, wholeWord, useRegex)) {
        textCursor().insertText(replacement);
        return 1;
    }
    return 0;
}

int MarkdownCodeEditor::replaceAll(
    const QString &query,
    const QString &replacement,
    bool caseSensitive,
    bool wholeWord,
    bool useRegex
) {
    if (query.isEmpty()) return 0;
    const QString oldText = toPlainText();
    int count = 0;
    QString updated;

    if (useRegex || wholeWord) {
        QRegularExpression::PatternOptions opts = QRegularExpression::UseUnicodePropertiesOption;
        if (!caseSensitive) opts |= QRegularExpression::CaseInsensitiveOption;
        QString pat = useRegex ? query : QRegularExpression::escape(query);
        if (wholeWord) pat = QStringLiteral("\\b(?:") + pat + QStringLiteral(")\\b");
        const QRegularExpression re(pat, opts);
        if (!re.isValid()) return 0;
        auto it = re.globalMatch(oldText);
        while (it.hasNext()) {
            const auto m = it.next();
            if (m.capturedLength() > 0) ++count;
        }
        if (count == 0) return 0;
        updated = oldText;
        updated.replace(re, replacement);
    } else {
        const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
        int idx = 0;
        while ((idx = oldText.indexOf(query, idx, cs)) >= 0) {
            ++count;
            idx += query.length();
        }
        if (count == 0) return 0;
        updated = oldText;
        updated.replace(query, replacement, cs);
    }

    QTextCursor c = textCursor();
    c.beginEditBlock();
    c.select(QTextCursor::Document);
    c.insertText(updated);
    c.endEditBlock();
    return count;
}

void MarkdownCodeEditor::keyPressEvent(QKeyEvent *event) {
    // [[ Wikilink autocomplete popup navigation
    if (m_wikilinkPopup && m_wikilinkPopup->isVisible()) {
        if (event->key() == Qt::Key_Escape) {
            hideWikilinkPopup();
            return;
        }
        if (event->key() == Qt::Key_Down) {
            const int cnt = m_wikilinkList->count();
            if (cnt > 0) m_wikilinkList->setCurrentRow((m_wikilinkList->currentRow() + 1) % cnt);
            return;
        }
        if (event->key() == Qt::Key_Up) {
            const int cnt = m_wikilinkList->count();
            if (cnt > 0) m_wikilinkList->setCurrentRow((m_wikilinkList->currentRow() - 1 + cnt) % cnt);
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Tab) {
            if (m_wikilinkList->currentItem()) {
                applyWikilinkSelection();
                return;
            }
            hideWikilinkPopup();
        }
    }

    // Ctrl+Shift+[ / Ctrl+Shift+]: Fold current heading/fence or unfold all
    if ((event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) == (Qt::ControlModifier | Qt::ShiftModifier)) {
        if (event->key() == Qt::Key_BracketLeft || event->key() == Qt::Key_BraceLeft) {
            toggleFoldAtCurrentBlock();
            return;
        }
        if (event->key() == Qt::Key_BracketRight || event->key() == Qt::Key_BraceRight) {
            unfoldAll();
            return;
        }
    }

    // Smart list continuation & Auto-Indent on Enter
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && event->modifiers() == Qt::NoModifier) {
        const QTextCursor curBefore = textCursor();
        const QString line = curBefore.block().text();
        static const QRegularExpression taskRe(QStringLiteral("^(\\s*[-*+]\\s+)\\[[ xX]\\]\\s+(.*)$"));
        static const QRegularExpression bulletRe(QStringLiteral("^(\\s*[-*+]\\s+)(.*)$"));
        static const QRegularExpression orderedRe(QStringLiteral("^(\\s*)(\\d+)(\\.\\s+)(.*)$"));

        QRegularExpressionMatch m;
        if ((m = taskRe.match(line)).hasMatch()) {
            if (m.captured(2).trimmed().isEmpty()) {
                QTextCursor c = textCursor();
                c.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
                c.removeSelectedText();
            } else {
                QTextEdit::keyPressEvent(event);
                textCursor().insertText(m.captured(1) + QStringLiteral("[ ] "));
            }
            return;
        }
        if ((m = bulletRe.match(line)).hasMatch()) {
            if (m.captured(2).trimmed().isEmpty()) {
                QTextCursor c = textCursor();
                c.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
                c.removeSelectedText();
            } else {
                QTextEdit::keyPressEvent(event);
                textCursor().insertText(m.captured(1));
            }
            return;
        }
        if ((m = orderedRe.match(line)).hasMatch()) {
            if (m.captured(4).trimmed().isEmpty()) {
                QTextCursor c = textCursor();
                c.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
                c.removeSelectedText();
            } else {
                QTextEdit::keyPressEvent(event);
                const int nextNum = m.captured(2).toInt() + 1;
                textCursor().insertText(m.captured(1) + QString::number(nextNum) + m.captured(3));
            }
            return;
        }
        // Generic Auto-Indent: inherit leading spaces/tabs of the current line (up to cursor column)
        const int col = curBefore.positionInBlock();
        int wsLen = 0;
        while (wsLen < line.size() && wsLen < col && (line.at(wsLen) == QLatin1Char(' ') || line.at(wsLen) == QLatin1Char('\t'))) {
            ++wsLen;
        }
        if (wsLen > 0) {
            const QString indent = line.left(wsLen);
            QTextEdit::keyPressEvent(event);
            textCursor().insertText(indent);
            return;
        }
    }

    // Ctrl+Shift+V: Paste as plain text
    if (event->key() == Qt::Key_V && (event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier))) {
        pasteAsText();
        return;
    }

    // Alt+Up / Alt+Down: Swap current line up/down
    if (event->modifiers() == Qt::AltModifier && (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
        swapCurrentLine(event->key() == Qt::Key_Up ? -1 : 1);
        return;
    }

    // Tab / Shift+Tab: GFM table cell navigation first (unless multi-line selection), otherwise indentation
    const bool hasMultiLineSel = textCursor().hasSelection() && textCursor().selectedText().contains(QChar(0x2029));
    if (event->key() == Qt::Key_Backtab || (event->key() == Qt::Key_Tab && (event->modifiers() & Qt::ShiftModifier))) {
        if (!hasMultiLineSel && navigateTableCell(true)) {
            return;
        }
        indentSelectedLines(true);
        return;
    }
    if (event->key() == Qt::Key_Tab && event->modifiers() == Qt::NoModifier) {
        if (!hasMultiLineSel && navigateTableCell(false)) {
            return;
        }
        if (hasMultiLineSel) {
            indentSelectedLines(false);
        } else {
            textCursor().insertText(QStringLiteral("  "));
        }
        return;
    }

    // Auto-pair brackets & quotes + Markdown selection quick-wrap (`*`, `~`, `=`)
    if (m_autoMatchingBraces && event->text().size() == 1 &&
        !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
        const QChar ch = event->text().at(0);
        if (textCursor().hasSelection() &&
            (ch == QLatin1Char('*') || ch == QLatin1Char('~') || ch == QLatin1Char('='))) {
            wrapSelection(QString(ch), QString(ch));
            return;
        }
        QChar closeCh;
        if (ch == QLatin1Char('(')) closeCh = QLatin1Char(')');
        else if (ch == QLatin1Char('[')) closeCh = QLatin1Char(']');
        else if (ch == QLatin1Char('{')) closeCh = QLatin1Char('}');
        else if (ch == QLatin1Char('"')) closeCh = QLatin1Char('"');
        else if (ch == QLatin1Char('\'')) closeCh = QLatin1Char('\'');
        else if (ch == QLatin1Char('`')) closeCh = QLatin1Char('`');

        if (!closeCh.isNull()) {
            QTextCursor c = textCursor();
            if (c.hasSelection()) {
                wrapSelection(QString(ch), QString(closeCh));
                return;
            }
            // Skip over existing identical closing quote/bracket
            if (ch == closeCh) {
                const QString blk = c.block().text();
                const int col = c.positionInBlock();
                if (col < blk.length() && blk.at(col) == ch) {
                    c.movePosition(QTextCursor::Right);
                    setTextCursor(c);
                    return;
                }
            }
            c.beginEditBlock();
            c.insertText(QString(ch) + QString(closeCh));
            c.movePosition(QTextCursor::Left);
            c.endEditBlock();
            setTextCursor(c);
            if (ch == QLatin1Char('[')) {
                updateWikilinkPopup();
            }
            return;
        }
        // Skip over closing ), ], } when already immediately to the right
        if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
            QTextCursor c = textCursor();
            const QString blk = c.block().text();
            const int col = c.positionInBlock();
            if (!c.hasSelection() && col < blk.length() && blk.at(col) == ch) {
                c.movePosition(QTextCursor::Right);
                setTextCursor(c);
                return;
            }
        }
    }

    QTextEdit::keyPressEvent(event);
    if (!isReadOnly()) {
        if (event->text() == QStringLiteral("[") || (m_wikilinkPopup && m_wikilinkPopup->isVisible())) {
            updateWikilinkPopup();
        }
    }
}

void MarkdownCodeEditor::insertFromMimeData(const QMimeData *source) {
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
    // Always insert plain text (never paste external rich HTML into Markdown source!)
    if (source && source->hasText()) {
        textCursor().insertText(source->text());
        return;
    }
    QTextEdit::insertFromMimeData(source);
}

void MarkdownCodeEditor::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        return;
    }
    QTextEdit::dragEnterEvent(event);
}

void MarkdownCodeEditor::dropEvent(QDropEvent *event) {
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

// =========================================================================
// [[ Wikilink Autocomplete Popup
// =========================================================================

bool MarkdownCodeEditor::isWikilinkPopupVisible() const {
    return m_wikilinkPopup && m_wikilinkPopup->isVisible();
}

void MarkdownCodeEditor::buildWikilinkPopup() {
    if (m_wikilinkPopup) return;
    m_wikilinkPopup = new QFrame(this, Qt::ToolTip | Qt::FramelessWindowHint);
    m_wikilinkPopup->setFocusPolicy(Qt::NoFocus);
    auto *lay = new QVBoxLayout(m_wikilinkPopup);
    lay->setContentsMargins(4, 4, 4, 4);
    m_wikilinkList = new QListWidget(m_wikilinkPopup);
    m_wikilinkList->setFocusPolicy(Qt::NoFocus);
    m_wikilinkList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_wikilinkList->setMinimumWidth(280);
    m_wikilinkList->setMaximumWidth(440);
    m_wikilinkList->setMaximumHeight(240);
    lay->addWidget(m_wikilinkList);
    connect(m_wikilinkList, &QListWidget::itemClicked, this, [this](QListWidgetItem *) {
        applyWikilinkSelection();
    });
    setTheme(m_palette);
}

void MarkdownCodeEditor::hideWikilinkPopup() {
    m_wikilinkStartPos = -1;
    if (m_wikilinkPopup) {
        m_wikilinkPopup->hide();
    }
}

void MarkdownCodeEditor::updateWikilinkPopup() {
    if (!m_client || !m_client->isOpen()) {
        hideWikilinkPopup();
        return;
    }
    const QTextCursor cur = textCursor();
    if (cur.hasSelection()) {
        hideWikilinkPopup();
        return;
    }
    const QTextBlock blk = cur.block();
    const QString line = blk.text();
    const int col = cur.positionInBlock();
    const int openIdx = line.lastIndexOf(QStringLiteral("[["), col - 1);
    if (openIdx < 0) {
        hideWikilinkPopup();
        return;
    }
    const QString query = line.mid(openIdx + 2, col - (openIdx + 2));
    if (query.contains(QLatin1Char(']')) || query.contains(QLatin1Char('\n'))) {
        hideWikilinkPopup();
        return;
    }
    m_wikilinkStartPos = blk.position() + openIdx;

    QJsonArray items;
    if (query.trimmed().isEmpty()) {
        const JotResult r = m_client->call(QStringLiteral("list_notes"), {
            {QStringLiteral("limit"), 15},
            {QStringLiteral("offset"), 0},
        });
        if (r.ok) items = r.value.toArray();
    } else {
        const JotResult r = m_client->call(QStringLiteral("search"), {
            {QStringLiteral("query"), query.trimmed()},
            {QStringLiteral("limit"), 15},
        });
        if (r.ok) items = r.value.toArray();
    }
    if (items.isEmpty()) {
        hideWikilinkPopup();
        return;
    }

    buildWikilinkPopup();
    m_wikilinkList->clear();
    for (const QJsonValue &v : items) {
        const QJsonObject o = v.toObject();
        const QString id = o.contains(QStringLiteral("note_id"))
            ? o.value(QStringLiteral("note_id")).toString()
            : o.value(QStringLiteral("id")).toString();
        if (id.isEmpty()) continue;
        QString title = o.value(QStringLiteral("title")).toString().trimmed();
        if (title.isEmpty()) title = L("无标题", "Untitled");
        auto *it = new QListWidgetItem(title, m_wikilinkList);
        it->setData(Qt::UserRole, id);
        it->setData(Qt::UserRole + 1, title);
    }
    m_wikilinkList->setCurrentRow(0);
    const int rowH = 30;
    const int h = qMin(240, qMax(42, m_wikilinkList->count() * rowH + 10));
    m_wikilinkPopup->resize(320, h);
    const QRect cr = cursorRect();
    const QPoint gp = viewport()->mapToGlobal(QPoint(cr.left(), cr.bottom() + 4));
    m_wikilinkPopup->move(gp);
    m_wikilinkPopup->show();
}

void MarkdownCodeEditor::applyWikilinkSelection() {
    if (!m_wikilinkList || !m_wikilinkList->currentItem() || m_wikilinkStartPos < 0) {
        hideWikilinkPopup();
        return;
    }
    const QString id = m_wikilinkList->currentItem()->data(Qt::UserRole).toString();
    const QString title = m_wikilinkList->currentItem()->data(Qt::UserRole + 1).toString();
    QTextCursor c = textCursor();
    int endPos = c.position();
    // Consume auto-paired trailing `]` or `]]` immediately after cursor
    const QTextBlock blk = c.block();
    const int col = c.positionInBlock();
    const QString line = blk.text();
    if (col + 2 <= line.length() && line.mid(col, 2) == QStringLiteral("]]")) {
        endPos += 2;
    } else if (col + 1 <= line.length() && line.at(col) == QLatin1Char(']')) {
        endPos += 1;
    }
    c.beginEditBlock();
    c.setPosition(m_wikilinkStartPos);
    c.setPosition(endPos, QTextCursor::KeepAnchor);
    c.insertText(QStringLiteral("[%1](:/%2)").arg(title, id));
    c.endEditBlock();
    setTextCursor(c);
    hideWikilinkPopup();
    setFocus();
}

// =========================================================================
// Heading & Fenced Code Block Section Folding
// =========================================================================

void MarkdownCodeEditor::toggleFoldAtCurrentBlock() {
    const QTextBlock cur = textCursor().block();
    if (!cur.isValid()) return;
    const int hdrNum = cur.blockNumber();

    // Unfold if this block is already folded
    if (m_foldedSections.contains(hdrNum)) {
        const int hiddenCount = m_foldedSections.take(hdrNum);
        QTextBlock b = cur.next();
        for (int i = 0; i < hiddenCount && b.isValid(); ++i, b = b.next()) {
            b.setVisible(true);
        }
        document()->markContentsDirty(cur.position(), document()->characterCount() - cur.position());
        viewport()->update();
        if (m_lineGutter && m_lineGutter->isVisible()) m_lineGutter->update();
        return;
    }

    const QString line = cur.text().trimmed();
    static const QRegularExpression hRe(QStringLiteral("^(#{1,6})\\s+"));
    const auto hm = hRe.match(line);
    int hideCount = 0;

    if (hm.hasMatch()) {
        const int level = static_cast<int>(hm.captured(1).length());
        bool inFence = false;
        for (QTextBlock b = cur.next(); b.isValid(); b = b.next()) {
            const QString t = b.text().trimmed();
            if (t.startsWith(QStringLiteral("```"))) {
                inFence = !inFence;
            } else if (!inFence) {
                const auto nextH = hRe.match(t);
                if (nextH.hasMatch() && static_cast<int>(nextH.captured(1).length()) <= level) {
                    break;
                }
            }
            ++hideCount;
        }
    } else if (line.startsWith(QStringLiteral("```"))) {
        for (QTextBlock b = cur.next(); b.isValid(); b = b.next()) {
            ++hideCount;
            if (b.text().trimmed().startsWith(QStringLiteral("```"))) {
                break;
            }
        }
    } else {
        return;
    }

    if (hideCount <= 0) return;
    QTextBlock b = cur.next();
    for (int i = 0; i < hideCount && b.isValid(); ++i, b = b.next()) {
        b.setVisible(false);
        // Remove nested folds inside newly folded range
        m_foldedSections.remove(b.blockNumber());
    }
    m_foldedSections.insert(hdrNum, hideCount);
    document()->markContentsDirty(cur.position(), document()->characterCount() - cur.position());
    viewport()->update();
    if (m_lineGutter && m_lineGutter->isVisible()) m_lineGutter->update();
}

void MarkdownCodeEditor::unfoldAll() {
    if (m_foldedSections.isEmpty()) return;
    m_foldedSections.clear();
    for (QTextBlock b = document()->begin(); b.isValid(); b = b.next()) {
        if (!b.isVisible()) b.setVisible(true);
    }
    document()->markContentsDirty(0, document()->characterCount());
    viewport()->update();
    if (m_lineGutter && m_lineGutter->isVisible()) m_lineGutter->update();
}

// =========================================================================
// GFM Markdown Table Editing Helpers
// =========================================================================

namespace {
bool isTableLine(const QString &line) {
    const QString t = line.trimmed();
    return t.contains(QLatin1Char('|')) && t.count(QLatin1Char('|')) >= 2;
}

bool isTableSeparatorLine(const QString &line) {
    const QString t = line.trimmed();
    if (!t.contains(QLatin1Char('-')) || !t.contains(QLatin1Char('|'))) return false;
    static const QRegularExpression sepRe(QStringLiteral("^\\|?(\\s*:?-+:?\\s*\\|)+\\s*:?-+:?\\s*\\|?$"));
    return sepRe.match(t).hasMatch();
}

QStringList splitTableCells(const QString &line) {
    QString t = line.trimmed();
    if (t.startsWith(QLatin1Char('|'))) t.remove(0, 1);
    if (t.endsWith(QLatin1Char('|'))) t.chop(1);
    QStringList parts = t.split(QLatin1Char('|'));
    for (QString &p : parts) p = p.trimmed();
    return parts;
}

int displayCellWidth(const QString &s) {
    int w = 0;
    for (const QChar c : s) {
        w += (c.unicode() > 0x2E7F) ? 2 : 1;
    }
    return w;
}
} // namespace

bool MarkdownCodeEditor::findTableBounds(int *startBlock, int *endBlock) const {
    const QTextBlock cur = textCursor().block();
    if (!cur.isValid() || !isTableLine(cur.text())) return false;
    int s = cur.blockNumber();
    int e = s;
    for (QTextBlock b = cur.previous(); b.isValid() && isTableLine(b.text()); b = b.previous()) {
        s = b.blockNumber();
    }
    for (QTextBlock b = cur.next(); b.isValid() && isTableLine(b.text()); b = b.next()) {
        e = b.blockNumber();
    }
    if (e - s < 1) return false;
    // Must contain a separator row on the 2nd line
    const QTextBlock sep = document()->findBlockByNumber(s + 1);
    if (!sep.isValid() || !isTableSeparatorLine(sep.text())) return false;
    if (startBlock) *startBlock = s;
    if (endBlock) *endBlock = e;
    return true;
}

bool MarkdownCodeEditor::navigateTableCell(bool backward) {
    int s = -1, e = -1;
    if (!findTableBounds(&s, &e)) return false;
    QTextCursor cur = textCursor();
    const QTextBlock blk = cur.block();
    const QString line = blk.text();
    const int col = cur.positionInBlock();

    QVector<int> pipes;
    for (int i = 0; i < line.length(); ++i) {
        if (line.at(i) == QLatin1Char('|')) pipes.append(i);
    }
    if (pipes.size() < 2) return false;

    int curCell = 0;
    for (int i = 0; i + 1 < pipes.size(); ++i) {
        if (col >= pipes[i] && col <= pipes[i + 1]) {
            curCell = i;
            break;
        }
    }

    int targetBlockNum = blk.blockNumber();
    int targetCell = backward ? (curCell - 1) : (curCell + 1);
    const int cellCount = static_cast<int>(pipes.size()) - 1;

    if (targetCell >= cellCount) {
        targetCell = 0;
        ++targetBlockNum;
        if (targetBlockNum == s + 1) ++targetBlockNum; // skip separator row
        if (targetBlockNum > e) {
            // Auto-append a new row at bottom of table
            insertTableRowBelow();
            return true;
        }
    } else if (targetCell < 0) {
        --targetBlockNum;
        if (targetBlockNum == s + 1) --targetBlockNum; // skip separator row
        if (targetBlockNum < s) return true;
        targetCell = cellCount - 1;
    }

    const QTextBlock tb = document()->findBlockByNumber(targetBlockNum);
    if (!tb.isValid()) return false;
    const QString tLine = tb.text();
    QVector<int> tPipes;
    for (int i = 0; i < tLine.length(); ++i) {
        if (tLine.at(i) == QLatin1Char('|')) tPipes.append(i);
    }
    if (tPipes.size() < 2) return false;
    const int idx = qBound(0, targetCell, static_cast<int>(tPipes.size()) - 2);
    int cStart = tPipes[idx] + 1;
    int cEnd = tPipes[idx + 1];
    while (cStart < cEnd && tLine.at(cStart) == QLatin1Char(' ')) ++cStart;
    while (cEnd > cStart && tLine.at(cEnd - 1) == QLatin1Char(' ')) --cEnd;
    QTextCursor nc(tb);
    nc.setPosition(tb.position() + cStart);
    if (cEnd > cStart) nc.setPosition(tb.position() + cEnd, QTextCursor::KeepAnchor);
    setTextCursor(nc);
    return true;
}

bool MarkdownCodeEditor::formatTableAtCursor() {
    int s = -1, e = -1;
    if (!findTableBounds(&s, &e)) return false;

    QList<QStringList> rows;
    int maxCols = 0;
    for (int bn = s; bn <= e; ++bn) {
        const QStringList cells = splitTableCells(document()->findBlockByNumber(bn).text());
        maxCols = qMax(maxCols, static_cast<int>(cells.size()));
        rows.append(cells);
    }
    if (maxCols == 0) return false;

    QVector<int> colWidths(maxCols, 3);
    for (int r = 0; r < rows.size(); ++r) {
        if (r == 1) continue; // separator
        for (int c = 0; c < rows[r].size(); ++c) {
            colWidths[c] = qMax(colWidths[c], displayCellWidth(rows[r][c]));
        }
    }

    QStringList formatted;
    for (int r = 0; r < rows.size(); ++r) {
        QString line = QStringLiteral("|");
        for (int c = 0; c < maxCols; ++c) {
            const QString cell = (c < rows[r].size()) ? rows[r][c] : QString();
            if (r == 1) {
                const bool leftAlign = cell.startsWith(QLatin1Char(':'));
                const bool rightAlign = cell.endsWith(QLatin1Char(':'));
                int dashes = qMax(3, colWidths[c] - (leftAlign ? 1 : 0) - (rightAlign ? 1 : 0));
                QString sep = (leftAlign ? QStringLiteral(":") : QString())
                            + QString(dashes, QLatin1Char('-'))
                            + (rightAlign ? QStringLiteral(":") : QString());
                line += QStringLiteral(" ") + sep + QStringLiteral(" |");
            } else {
                const int pad = qMax(0, colWidths[c] - displayCellWidth(cell));
                line += QStringLiteral(" ") + cell + QString(pad, QLatin1Char(' ')) + QStringLiteral(" |");
            }
        }
        formatted.append(line);
    }

    const QTextBlock sb = document()->findBlockByNumber(s);
    const QTextBlock eb = document()->findBlockByNumber(e);
    QTextCursor cur(document());
    cur.beginEditBlock();
    cur.setPosition(sb.position());
    cur.setPosition(eb.position() + eb.text().length(), QTextCursor::KeepAnchor);
    cur.insertText(formatted.join(QLatin1Char('\n')));
    cur.endEditBlock();
    return true;
}

bool MarkdownCodeEditor::insertTableRowBelow() {
    int s = -1, e = -1;
    if (!findTableBounds(&s, &e)) return false;
    const int cols = qMax(1, static_cast<int>(splitTableCells(document()->findBlockByNumber(s).text()).size()));
    QString row = QStringLiteral("|");
    for (int i = 0; i < cols; ++i) row += QStringLiteral("  |");

    QTextBlock target = textCursor().block();
    if (target.blockNumber() == s) target = document()->findBlockByNumber(s + 1);
    QTextCursor c(target);
    c.beginEditBlock();
    c.movePosition(QTextCursor::EndOfBlock);
    c.insertText(QLatin1Char('\n') + row);
    c.endEditBlock();
    // Place cursor inside first cell of new row
    QTextBlock newRow = target.next();
    if (newRow.isValid()) {
        QTextCursor nc(newRow);
        nc.setPosition(newRow.position() + qMin(2, newRow.text().length()));
        setTextCursor(nc);
    }
    return true;
}

bool MarkdownCodeEditor::insertTableColumnRight() {
    int s = -1, e = -1;
    if (!findTableBounds(&s, &e)) return false;
    const QTextBlock curBlk = textCursor().block();
    const int colPos = textCursor().positionInBlock();
    int insertAfter = 0;
    const QString curLine = curBlk.text();
    for (int i = 0; i < colPos && i < curLine.length(); ++i) {
        if (curLine.at(i) == QLatin1Char('|')) ++insertAfter;
    }
    insertAfter = qMax(0, insertAfter - 1);

    QStringList rebuilt;
    for (int bn = s; bn <= e; ++bn) {
        QStringList cells = splitTableCells(document()->findBlockByNumber(bn).text());
        const int idx = qBound(0, insertAfter + 1, static_cast<int>(cells.size()));
        cells.insert(idx, (bn == s + 1) ? QStringLiteral("---") : QString());
        rebuilt.append(QStringLiteral("| ") + cells.join(QStringLiteral(" | ")) + QStringLiteral(" |"));
    }
    const QTextBlock sb = document()->findBlockByNumber(s);
    const QTextBlock eb = document()->findBlockByNumber(e);
    QTextCursor c(document());
    c.beginEditBlock();
    c.setPosition(sb.position());
    c.setPosition(eb.position() + eb.text().length(), QTextCursor::KeepAnchor);
    c.insertText(rebuilt.join(QLatin1Char('\n')));
    c.endEditBlock();
    formatTableAtCursor();
    return true;
}

bool MarkdownCodeEditor::deleteTableRow() {
    int s = -1, e = -1;
    if (!findTableBounds(&s, &e)) return false;
    const int bn = textCursor().blockNumber();
    if (bn <= s + 1 || e - s < 2) return false; // protect header & separator
    deleteCurrentLine();
    return true;
}

bool MarkdownCodeEditor::deleteTableColumn() {
    int s = -1, e = -1;
    if (!findTableBounds(&s, &e)) return false;
    const QString curLine = textCursor().block().text();
    const int colPos = textCursor().positionInBlock();
    int colIdx = 0;
    for (int i = 0; i < colPos && i < curLine.length(); ++i) {
        if (curLine.at(i) == QLatin1Char('|')) ++colIdx;
    }
    colIdx = qMax(0, colIdx - 1);

    const int totalCols = static_cast<int>(splitTableCells(document()->findBlockByNumber(s).text()).size());
    if (totalCols <= 1) return false;

    QStringList rebuilt;
    for (int bn = s; bn <= e; ++bn) {
        QStringList cells = splitTableCells(document()->findBlockByNumber(bn).text());
        if (colIdx < cells.size()) cells.removeAt(colIdx);
        rebuilt.append(QStringLiteral("| ") + cells.join(QStringLiteral(" | ")) + QStringLiteral(" |"));
    }
    const QTextBlock sb = document()->findBlockByNumber(s);
    const QTextBlock eb = document()->findBlockByNumber(e);
    QTextCursor c(document());
    c.beginEditBlock();
    c.setPosition(sb.position());
    c.setPosition(eb.position() + eb.text().length(), QTextCursor::KeepAnchor);
    c.insertText(rebuilt.join(QLatin1Char('\n')));
    c.endEditBlock();
    formatTableAtCursor();
    return true;
}
