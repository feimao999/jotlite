#include "MarkdownCodeEditor.h"

#include <QAbstractTextDocumentLayout>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QPaintEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QUrl>

#include "MarkdownHighlighter.h"

MarkdownCodeEditor::MarkdownCodeEditor(QWidget *parent) : QTextEdit(parent) {
    m_palette = ThemeManager::paletteFor(QStringLiteral("light"));
    setAcceptRichText(false);
    setAcceptDrops(true);
    setTabStopDistance(28.0);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    document()->setDocumentMargin(15);
    m_highlighter = new MarkdownHighlighter(document());
    setEditorFont(QString(), 15);

    connect(this, &QTextEdit::cursorPositionChanged, this, &MarkdownCodeEditor::updateActiveCursorBlocks);
    connect(this, &QTextEdit::selectionChanged, this, &MarkdownCodeEditor::updateActiveCursorBlocks);
    connect(document(), &QTextDocument::contentsChanged, this, [this]() {
        if (!m_applyingFormat) {
            applyLineSpacing();
        }
    });
}

void MarkdownCodeEditor::setTheme(const ThemePalette &palette) {
    m_palette = palette;
    m_highlighter->setTheme(palette);
    viewport()->update();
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
}

void MarkdownCodeEditor::setInlineRenderingEnabled(bool enabled) {
    m_highlighter->setInlineRendering(enabled);
    viewport()->update();
}

bool MarkdownCodeEditor::isInlineRenderingEnabled() const {
    return m_highlighter->inlineRendering();
}

void MarkdownCodeEditor::setMarkdownQuietly(const QString &markdown) {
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
    viewport()->update();
}

void MarkdownCodeEditor::applyLineSpacing() {
    if (m_applyingFormat) return;
    m_applyingFormat = true;
    const QSignalBlocker blocker(this);
    const QSignalBlocker docBlocker(document());
    const bool wasMod = document()->isModified();

    // Exact Joplin CodeMirror effective line height (~24.15px at 15px font -> aligns both 第九课 and Audit)
    const qreal exactLinePx = static_cast<qreal>(m_fontSizePx) * 1.61;
    QTextCursor c(document());
    c.select(QTextCursor::Document);
    QTextBlockFormat bf;
    bf.setLineHeight(exactLinePx, QTextBlockFormat::FixedHeight);
    c.mergeBlockFormat(bf);

    document()->setModified(wasMod);
    m_applyingFormat = false;
}

void MarkdownCodeEditor::updateActiveCursorBlocks() {
    const QTextCursor c = textCursor();
    const int startB = document()->findBlock(c.selectionStart()).blockNumber();
    const int endB = document()->findBlock(c.selectionEnd()).blockNumber();
    m_highlighter->setActiveBlockRange(qMin(startB, endB), qMax(startB, endB));
    viewport()->update();
}

void MarkdownCodeEditor::paintEvent(QPaintEvent *event) {
    QTextEdit::paintEvent(event);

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
    if (action.startsWith(QStringLiteral("heading"))) {
        bool ok = false;
        const int lvl = action.mid(7).toInt(&ok);
        setHeadingLevel(ok ? lvl : 2);
    }
}

void MarkdownCodeEditor::insertAttachmentMarkdown(const QString &filename, const QString &resourceId, bool isImage) {
    const QString snippet = isImage
        ? QStringLiteral("![%1](:/%2)").arg(filename, resourceId)
        : QStringLiteral("[%1](:/%2)").arg(filename, resourceId);
    textCursor().insertText(snippet);
    setFocus();
}

bool MarkdownCodeEditor::findText(const QString &query, bool backward, bool caseSensitive) {
    if (query.isEmpty()) return false;
    QTextDocument::FindFlags flags;
    if (backward) flags |= QTextDocument::FindBackward;
    if (caseSensitive) flags |= QTextDocument::FindCaseSensitively;
    if (find(query, flags)) return true;

    // Wrap around
    QTextCursor c = textCursor();
    c.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
    setTextCursor(c);
    return find(query, flags);
}

int MarkdownCodeEditor::replaceCurrent(const QString &query, const QString &replacement, bool caseSensitive) {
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

int MarkdownCodeEditor::replaceAll(const QString &query, const QString &replacement, bool caseSensitive) {
    if (query.isEmpty()) return 0;
    const QString oldText = toPlainText();
    const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    int count = 0;
    int idx = 0;
    while ((idx = oldText.indexOf(query, idx, cs)) >= 0) {
        ++count;
        idx += query.length();
    }
    if (count == 0) return 0;

    QString updated = oldText;
    updated.replace(query, replacement, cs);
    QTextCursor c = textCursor();
    c.beginEditBlock();
    c.select(QTextCursor::Document);
    c.insertText(updated);
    c.endEditBlock();
    return count;
}

void MarkdownCodeEditor::keyPressEvent(QKeyEvent *event) {
    // Smart list continuation on Enter
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && event->modifiers() == Qt::NoModifier) {
        const QString line = textCursor().block().text();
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
    }

    // Tab inserts 2 spaces for clean Markdown indentation
    if (event->key() == Qt::Key_Tab && event->modifiers() == Qt::NoModifier) {
        textCursor().insertText(QStringLiteral("  "));
        return;
    }

    QTextEdit::keyPressEvent(event);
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
