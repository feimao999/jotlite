#include "NoteWindow.h"

#include <QBuffer>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHash>
#include <QImageReader>
#include <QJsonArray>
#include <QListWidget>
#include <QMessageBox>
#include <QPair>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QVBoxLayout>

#include "core/DateFormatter.h"
#include "core/I18n.h"
#include "core/IconProvider.h"
#include "core/JotClient.h"
#include "widgets/EditorToolbar.h"
#include "widgets/FindReplaceBar.h"
#include "widgets/MarkdownCodeEditor.h"
#include "widgets/MarkdownPreview.h"
#include "widgets/TagStatusBar.h"
#include "widgets/WysiwygEditor.h"

namespace {
QHash<QString, QString> buildFolderPathsForWindow(const QJsonArray &folders) {
    QHash<QString, QPair<QString, QString>> raw;
    for (const QJsonValue &v : folders) {
        const QJsonObject f = v.toObject();
        raw.insert(
            f.value(QStringLiteral("id")).toString(),
            {f.value(QStringLiteral("title")).toString(), f.value(QStringLiteral("parent_id")).toString()}
        );
    }
    QHash<QString, QString> out;
    for (auto it = raw.constBegin(); it != raw.constEnd(); ++it) {
        QStringList parts;
        QString cur = it.key();
        int guard = 0;
        while (!cur.isEmpty() && raw.contains(cur) && guard++ < 16) {
            const auto &info = raw.value(cur);
            parts.prepend(info.first);
            cur = info.second;
        }
        out.insert(it.key(), parts.join(QStringLiteral(" / ")));
    }
    return out;
}
} // namespace

NoteWindow::NoteWindow(
    JotClient *client,
    const QString &noteId,
    const QJsonObject &settings,
    const ThemePalette &palette,
    const QString &customStyleCss,
    QWidget *parent
)
    : QMainWindow(parent), m_client(client), m_noteId(noteId), m_settings(settings), m_palette(palette) {
    setAttribute(Qt::WA_DeleteOnClose, true);
    resize(980, 680);

    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(900);
    connect(m_saveTimer, &QTimer::timeout, this, &NoteWindow::flushSave);

    m_previewTimer = new QTimer(this);
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(120);
    connect(m_previewTimer, &QTimer::timeout, this, &NoteWindow::updatePreview);

    auto *central = new QWidget(this);
    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *header = new QWidget(central);
    header->setObjectName(QStringLiteral("EditorHeaderBar"));
    header->setAttribute(Qt::WA_StyledBackground, true);
    header->setFixedHeight(40);
    auto *hLay = new QHBoxLayout(header);
    hLay->setContentsMargins(14, 0, 10, 0);
    hLay->setSpacing(6);

    m_titleEdit = new QLineEdit(header);
    m_titleEdit->setObjectName(QStringLiteral("NoteTitleEdit"));
    m_titleEdit->setPlaceholderText(L("无标题笔记", "Untitled note"));
    connect(m_titleEdit, &QLineEdit::textEdited, this, [this](const QString &t) {
        if (m_loading) return;
        setWindowTitle(t.trimmed().isEmpty() ? QStringLiteral("JotLite") : t.trimmed() + QStringLiteral(" — JotLite"));
        m_dirty = true;
        m_saveTimer->start();
    });

    m_layoutBtn = new QToolButton(header);
    m_layoutBtn->setAutoRaise(true);
    m_layoutBtn->setFixedSize(26, 26);
    m_layoutBtn->setToolTip(L("切换分屏 / 预览 (Ctrl+L)", "Toggle Split / Preview (Ctrl+L)"));
    const QColor ic(palette.isDark ? QStringLiteral("#8f98a6") : QStringLiteral("#78808a"));
    m_layoutBtn->setIcon(IconProvider::icon(QStringLiteral("layout-split"), ic, 14));
    connect(m_layoutBtn, &QToolButton::clicked, this, &NoteWindow::toggleSplitPreview);

    hLay->addWidget(m_titleEdit, 1);
    hLay->addWidget(m_layoutBtn);
    root->addWidget(header);

    m_toolbar = new EditorToolbar(central);
    m_toolbar->setTheme(palette);
    m_toolbar->setHistoryEnabled(false, false);
    connect(m_toolbar, &EditorToolbar::formatAction, this, [this](const QString &action) {
        const QString dt = DateFormatter::formatNow(
            m_settings.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD")),
            m_settings.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm"))
        );
        if (m_isWysiwyg) {
            m_wysiwyg->applyAction(action, dt);
        } else {
            if (m_previewOnly) toggleSplitPreview();
            m_codeEditor->applyAction(action, dt);
        }
    });
    connect(m_toolbar, &EditorToolbar::attachFileRequested, this, &NoteWindow::handlePickAttachment);
    connect(m_toolbar, &EditorToolbar::linkToNoteRequested, this, &NoteWindow::handleLinkToNote);
    connect(m_toolbar, &EditorToolbar::externalEditorRequested, this, &NoteWindow::handleToggleExternalEditor);
    connect(m_toolbar, &EditorToolbar::findRequested, this, [this]() { m_findBar->openFind(false); });
    connect(m_toolbar, &EditorToolbar::editorModeToggled, this, &NoteWindow::setWysiwygMode);
    root->addWidget(m_toolbar);

    m_findBar = new FindReplaceBar(central);
    m_findBar->setTheme(palette);
    auto updateWinMatchCount = [this](const QString &q, bool cs, bool ww, bool rx) {
        if (m_isWysiwyg) {
            m_findBar->setStatus(QString());
        } else {
            const auto info = m_codeEditor->matchCountInfo(q, cs, ww, rx);
            m_findBar->setMatchCount(info.first, info.second);
        }
    };
    connect(m_findBar, &FindReplaceBar::queryOptionsChanged, this, [this, updateWinMatchCount](const QString &q, bool cs, bool ww, bool rx) {
        if (!m_isWysiwyg && m_preview) {
            m_preview->setSearchHighlightTerms((q.isEmpty() || rx) ? QStringList{} : QStringList{q}, false);
        }
        updateWinMatchCount(q, cs, ww, rx);
    });
    connect(m_findBar, &FindReplaceBar::findNextRequested, this, [this, updateWinMatchCount](const QString &q, bool cs, bool ww, bool rx) {
        const bool ok = m_isWysiwyg ? m_wysiwyg->findText(q, false, cs)
                                    : m_codeEditor->findText(q, false, cs, ww, rx);
        if (!m_isWysiwyg && m_preview) {
            m_preview->setSearchHighlightTerms((q.isEmpty() || rx) ? QStringList{} : QStringList{q}, false);
        }
        if (m_isWysiwyg) m_findBar->setStatus(ok ? QString() : L("未找到匹配项", "No match"));
        else updateWinMatchCount(q, cs, ww, rx);
    });
    connect(m_findBar, &FindReplaceBar::findPrevRequested, this, [this, updateWinMatchCount](const QString &q, bool cs, bool ww, bool rx) {
        const bool ok = m_isWysiwyg ? m_wysiwyg->findText(q, true, cs)
                                    : m_codeEditor->findText(q, true, cs, ww, rx);
        if (!m_isWysiwyg && m_preview) {
            m_preview->setSearchHighlightTerms((q.isEmpty() || rx) ? QStringList{} : QStringList{q}, false);
        }
        if (m_isWysiwyg) m_findBar->setStatus(ok ? QString() : L("未找到匹配项", "No match"));
        else updateWinMatchCount(q, cs, ww, rx);
    });
    connect(m_findBar, &FindReplaceBar::closed, this, [this]() {
        if (m_preview) m_preview->setSearchHighlightTerms({}, false);
    });
    connect(m_findBar, &FindReplaceBar::replaceOneRequested, this, [this](const QString &q, const QString &rep, bool cs, bool ww, bool rx) {
        const int n = m_isWysiwyg ? m_wysiwyg->replaceCurrent(q, rep, cs)
                                  : m_codeEditor->replaceCurrent(q, rep, cs, ww, rx);
        m_findBar->setStatus(L("已替换 ", "Replaced ") + QString::number(n));
    });
    connect(m_findBar, &FindReplaceBar::replaceAllRequested, this, [this](const QString &q, const QString &rep, bool cs, bool ww, bool rx) {
        const int n = m_isWysiwyg ? m_wysiwyg->replaceAll(q, rep, cs)
                                  : m_codeEditor->replaceAll(q, rep, cs, ww, rx);
        m_findBar->setStatus(L("共替换 ", "Replaced ") + QString::number(n));
    });
    root->addWidget(m_findBar);

    m_stack = new QStackedWidget(central);
    m_split = new QSplitter(Qt::Horizontal, m_stack);
    m_split->setObjectName(QStringLiteral("MdSplit"));
    m_split->setHandleWidth(1);

    const int fontPx = settings.value(QStringLiteral("editor_font_size")).toInt(15);
    const QString monoFont = settings.value(QStringLiteral("editor_monospace_font")).toString();
    const int maxW = settings.value(QStringLiteral("editor_max_width")).toInt(0);

    m_codeEditor = new MarkdownCodeEditor(m_split);
    m_codeEditor->setClient(client);
    m_codeEditor->setTheme(palette);
    m_codeEditor->setEditorFont(monoFont, fontPx);
    m_codeEditor->setInlineRenderingEnabled(settings.value(QStringLiteral("editor_inline_rendering")).toBool(true));
    m_codeEditor->setAutoMatchingBraces(settings.value(QStringLiteral("editor_auto_matching_braces")).toBool(true));
    m_codeEditor->setHighlightActiveLine(settings.value(QStringLiteral("editor_highlight_active_line")).toBool(true));
    m_codeEditor->setContentMaxWidth(maxW);
    connect(m_codeEditor, &QTextEdit::textChanged, this, [this]() {
        if (m_loading) return;
        const QString nextText = m_codeEditor->toPlainText();
        if (nextText == m_currentMarkdown) return;
        m_currentMarkdown = nextText;
        m_tagStatusBar->setTextStats(m_currentMarkdown);
        m_dirty = true;
        m_previewTimer->start();
        m_saveTimer->start();
    });
    connect(m_codeEditor, &MarkdownCodeEditor::imagePasted, this, &NoteWindow::handleAttachImage);
    connect(m_codeEditor, &MarkdownCodeEditor::filesDropped, this, &NoteWindow::handleAttachFiles);
    connect(m_codeEditor, &MarkdownCodeEditor::internalLinkClicked, this, &NoteWindow::handleInternalLink);
    connect(m_codeEditor, &MarkdownCodeEditor::externalUrlClicked, this, [this](const QString &url) {
        if (m_client) m_client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), url}});
    });

    m_preview = new MarkdownPreview(client, m_split);
    m_preview->setThemeAndStyle(palette, fontPx, customStyleCss, monoFont);
    m_preview->setContentMaxWidth(maxW);
    connect(m_preview, &MarkdownPreview::internalLinkClicked, this, &NoteWindow::handleInternalLink);
    connect(m_preview, &MarkdownPreview::imageClicked, this, [this](const QString &resId) {
        if (m_client && !resId.isEmpty()) {
            m_client->call(QStringLiteral("open_resource_external"), {{QStringLiteral("id"), resId}});
        }
    });
    connect(m_preview, &MarkdownPreview::taskCheckboxToggled, this, &NoteWindow::handlePreviewCheckboxToggle);
    connect(m_preview, &MarkdownPreview::externalUrlClicked, this, [this](const QString &url) {
        if (m_client) m_client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), url}});
    });

    connect(m_codeEditor->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int) { syncScroll(true); });
    connect(m_preview->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int) { syncScroll(false); });

    m_split->addWidget(m_codeEditor);
    m_split->addWidget(m_preview);
    m_split->setSizes({480, 480});

    m_wysiwyg = new WysiwygEditor(client, m_stack);
    m_wysiwyg->setThemeAndStyle(palette, fontPx, customStyleCss, monoFont);
    m_wysiwyg->setContentMaxWidth(maxW);
    connect(m_wysiwyg, &WysiwygEditor::markdownEdited, this, [this](const QString &md) {
        if (m_loading || md == m_currentMarkdown) return;
        m_currentMarkdown = md;
        m_codeEditor->setMarkdownQuietly(md);
        m_tagStatusBar->setTextStats(md);
        m_dirty = true;
        m_saveTimer->start();
    });
    connect(m_wysiwyg, &WysiwygEditor::imagePasted, this, &NoteWindow::handleAttachImage);
    connect(m_wysiwyg, &WysiwygEditor::filesDropped, this, &NoteWindow::handleAttachFiles);
    connect(m_wysiwyg, &WysiwygEditor::internalLinkClicked, this, &NoteWindow::handleInternalLink);
    connect(m_wysiwyg, &WysiwygEditor::imageClicked, this, [this](const QString &resId) {
        if (m_client && !resId.isEmpty()) {
            m_client->call(QStringLiteral("open_resource_external"), {{QStringLiteral("id"), resId}});
        }
    });
    connect(m_wysiwyg, &WysiwygEditor::externalUrlClicked, this, [this](const QString &url) {
        if (m_client) m_client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), url}});
    });

    m_stack->addWidget(m_split);
    m_stack->addWidget(m_wysiwyg);
    root->addWidget(m_stack, 1);

    m_tagStatusBar = new TagStatusBar(central);
    m_tagStatusBar->setTheme(palette);
    connect(m_tagStatusBar, &TagStatusBar::addTagRequested, this, [this](const QString &title) {
        if (!m_client || m_noteId.isEmpty()) return;
        if (m_client->call(QStringLiteral("add_tag_to_note"), {{QStringLiteral("note_id"), m_noteId}, {QStringLiteral("title"), title}}).ok) {
            refreshTags();
            emit tagsChanged(m_noteId);
        }
    });
    connect(m_tagStatusBar, &TagStatusBar::removeTagRequested, this, [this](const QString &tagId) {
        if (!m_client || m_noteId.isEmpty()) return;
        if (m_client->call(QStringLiteral("remove_tag_from_note"), {{QStringLiteral("note_id"), m_noteId}, {QStringLiteral("tag_id"), tagId}}).ok) {
            refreshTags();
            emit tagsChanged(m_noteId);
        }
    });
    root->addWidget(m_tagStatusBar);

    // Keyboard shortcuts matching MainWindow
    connect(new QShortcut(QKeySequence::Find, this), &QShortcut::activated, this, [this]() { m_findBar->openFind(false); });
    connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_H), this), &QShortcut::activated, this, [this]() { m_findBar->openFind(true); });
    connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_L), this), &QShortcut::activated, this, &NoteWindow::toggleSplitPreview);
    connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_E), this), &QShortcut::activated, this, &NoteWindow::handleToggleExternalEditor);

    if (m_client) {
        connect(m_client, &JotClient::externalEditorUpdated, this, [this](const QString &updatedId, const QString &body) {
            if (updatedId != m_noteId) return;
            m_loading = true;
            m_currentMarkdown = body;
            m_codeEditor->setMarkdownQuietly(body);
            if (m_isWysiwyg) m_wysiwyg->loadFromMarkdown(body);
            else updatePreview();
            m_tagStatusBar->setTextStats(body);
            m_loading = false;
            emit noteSaved(m_noteId);
        });
    }

    setCentralWidget(central);
    reloadFromStore();
}

void NoteWindow::reloadFromStore() {
    if (!m_client || !m_client->isOpen() || m_noteId.isEmpty()) return;
    const JotResult r = m_client->call(QStringLiteral("get_note"), {{QStringLiteral("id"), m_noteId}});
    if (!r.ok || r.value.isNull()) return;

    m_loading = true;
    const QJsonObject note = r.value.toObject();
    const QString title = note.value(QStringLiteral("title")).toString();
    m_currentMarkdown = note.value(QStringLiteral("body")).toString();
    m_titleEdit->setText(title);
    setWindowTitle(title.trimmed().isEmpty() ? QStringLiteral("JotLite") : title.trimmed() + QStringLiteral(" — JotLite"));
    m_codeEditor->setMarkdownQuietly(m_currentMarkdown);
    if (m_isWysiwyg) {
        m_wysiwyg->loadFromMarkdown(m_currentMarkdown);
    } else {
        updatePreview();
    }
    m_tagStatusBar->setTextStats(m_currentMarkdown);
    m_tagStatusBar->setSaveState({});
    refreshTags();
    m_dirty = false;
    m_loading = false;
}

void NoteWindow::refreshTags() {
    if (!m_client || !m_client->isOpen() || !m_tagStatusBar) return;
    const JotResult nt = m_client->call(QStringLiteral("get_note_tags"), {{QStringLiteral("note_id"), m_noteId}});
    if (nt.ok) m_tagStatusBar->setNoteTags(nt.value.toArray());
    const JotResult allT = m_client->call(QStringLiteral("list_tags"));
    if (allT.ok) {
        QStringList names;
        for (const QJsonValue &v : allT.value.toArray()) {
            const QString t = v.toObject().value(QStringLiteral("title")).toString().trimmed();
            if (!t.isEmpty()) names.append(t);
        }
        m_tagStatusBar->setAllTagSuggestions(names);
    }
}

void NoteWindow::flushSave() {
    m_saveTimer->stop();
    if (!m_dirty || m_noteId.isEmpty() || !m_client || !m_client->isOpen()) return;
    if (m_isWysiwyg && m_wysiwyg->hasUnsavedEdits()) {
        m_currentMarkdown = m_wysiwyg->exportMarkdown();
    }
    const JotResult r = m_client->call(QStringLiteral("save_note"), {
        {QStringLiteral("id"), m_noteId},
        {QStringLiteral("title"), m_titleEdit->text()},
        {QStringLiteral("body"), m_currentMarkdown},
    });
    if (r.ok) {
        m_dirty = false;
        m_tagStatusBar->setSaveState({});
        emit noteSaved(m_noteId);
    } else {
        m_tagStatusBar->setSaveState(L("保存失败", "Save error"), true);
    }
}

void NoteWindow::updatePreview() {
    if (m_isWysiwyg || !m_client || !m_client->isOpen()) return;
    const JotResult r = m_client->call(QStringLiteral("render_markdown_cmd"), {{QStringLiteral("markdown"), m_currentMarkdown}});
    if (r.ok) {
        m_syncingScroll = true;
        m_preview->setRenderedHtml(r.value.toObject().value(QStringLiteral("html")).toString(), false);
        m_syncingScroll = false;
        if (!m_previewOnly) syncScroll(true);
    }
}

void NoteWindow::syncScroll(bool fromEditor) {
    if (m_syncingScroll || m_loading || m_isWysiwyg || m_previewOnly) return;
    QScrollBar *src = fromEditor ? m_codeEditor->verticalScrollBar() : m_preview->verticalScrollBar();
    QScrollBar *dst = fromEditor ? m_preview->verticalScrollBar() : m_codeEditor->verticalScrollBar();
    if (src->maximum() <= 0 || dst->maximum() <= 0) return;
    const double ratio = static_cast<double>(src->value()) / static_cast<double>(src->maximum());
    m_syncingScroll = true;
    dst->setValue(qBound(0, qRound(ratio * dst->maximum()), dst->maximum()));
    m_syncingScroll = false;
}

void NoteWindow::setWysiwygMode(bool enable) {
    if (m_isWysiwyg && !enable && m_wysiwyg->hasUnsavedEdits()) {
        m_currentMarkdown = m_wysiwyg->exportMarkdown();
        m_codeEditor->setMarkdownQuietly(m_currentMarkdown);
    }
    m_isWysiwyg = enable;
    m_toolbar->setWysiwygMode(enable);
    if (enable) {
        m_preview->releaseDocument();
        m_stack->setCurrentIndex(1);
        m_wysiwyg->loadFromMarkdown(m_currentMarkdown);
    } else {
        m_wysiwyg->releaseDocument();
        m_stack->setCurrentIndex(0);
        updatePreview();
    }
}

void NoteWindow::toggleSplitPreview() {
    if (m_isWysiwyg) {
        setWysiwygMode(false);
        return;
    }
    m_previewOnly = !m_previewOnly;
    m_codeEditor->setVisible(!m_previewOnly);
    m_preview->setVisible(true);
    const QColor ic(m_palette.isDark ? QStringLiteral("#8f98a6") : QStringLiteral("#78808a"));
    m_layoutBtn->setIcon(IconProvider::icon(
        m_previewOnly ? QStringLiteral("layout-preview") : QStringLiteral("layout-split"), ic, 14
    ));
}

bool NoteWindow::promptAndResizeImage(QImage &img, const QString &label) {
    const int maxDim = qBound(320, m_settings.value(QStringLiteral("image_max_dimension")).toInt(1920), 8192);
    if (img.width() <= maxDim && img.height() <= maxDim) return true;
    const QString mode = m_settings.contains(QStringLiteral("image_resizing"))
        ? m_settings.value(QStringLiteral("image_resizing")).toString(QStringLiteral("ask"))
        : m_settings.value(QStringLiteral("image_resize_mode")).toString(QStringLiteral("ask"));
    if (mode == QStringLiteral("never") || mode == QStringLiteral("neverResize")) return true;
    if (mode == QStringLiteral("always") || mode == QStringLiteral("alwaysResize")) {
        img = img.scaled(maxDim, maxDim, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return true;
    }
    QString msg = L("即将附加一张大图（%1×%2 像素）。\n是否在附加前将其缩放至 %3 像素？",
                    "Resize large image (%1×%2 px) down to %3 px before attaching?")
                      .arg(img.width()).arg(img.height()).arg(maxDim);
    if (!label.isEmpty()) msg = label + QStringLiteral("\n") + msg;
    QMessageBox box(QMessageBox::Question, L("压缩大图", "Resize Large Image"), msg, QMessageBox::NoButton, this);
    QPushButton *yesBtn = box.addButton(L("是（压缩）", "Yes (Resize)"), QMessageBox::AcceptRole);
    box.addButton(L("否（保留原图）", "No (Keep Original)"), QMessageBox::NoRole);
    QPushButton *cancelBtn = box.addButton(L("取消", "Cancel"), QMessageBox::RejectRole);
    box.setDefaultButton(yesBtn);
    box.exec();
    if (box.clickedButton() == cancelBtn || box.clickedButton() == nullptr) return false;
    if (box.clickedButton() == yesBtn) {
        img = img.scaled(maxDim, maxDim, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return true;
}

void NoteWindow::handleAttachImage(const QImage &img) {
    if (!m_client || m_noteId.isEmpty() || img.isNull()) return;
    QImage finalImg = img;
    if (!promptAndResizeImage(finalImg)) return;
    QByteArray pngBytes;
    QBuffer buf(&pngBytes);
    buf.open(QIODevice::WriteOnly);
    finalImg.save(&buf, "PNG");
    const JotResult r = m_client->call(QStringLiteral("attach_bytes"), {
        {QStringLiteral("filename"), QStringLiteral("pasted-image.png")},
        {QStringLiteral("mime"), QStringLiteral("image/png")},
        {QStringLiteral("data_base64"), QString::fromLatin1(pngBytes.toBase64())},
    });
    if (!r.ok) {
        QMessageBox::warning(this, L("图片插入失败", "Image attach failed"), r.error);
        return;
    }
    const QString rid = r.value.toObject().value(QStringLiteral("id")).toString();
    if (m_isWysiwyg) m_wysiwyg->insertAttachment(QStringLiteral("pasted-image.png"), rid, true);
    else m_codeEditor->insertAttachmentMarkdown(QStringLiteral("pasted-image.png"), rid, true);
}

void NoteWindow::handleAttachFiles(const QStringList &paths) {
    if (!m_client || m_noteId.isEmpty()) return;
    const int maxDim = qBound(320, m_settings.value(QStringLiteral("image_max_dimension")).toInt(1920), 8192);
    const QString mode = m_settings.value(QStringLiteral("image_resizing")).toString(QStringLiteral("ask"));
    for (const QString &p : paths) {
        const QFileInfo fi(p);
        const QString ext = fi.suffix().toLower();
        const bool isImg = (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "gif" || ext == "webp" || ext == "bmp");
        QString mime = QStringLiteral("application/octet-stream");
        if (ext == "png") mime = QStringLiteral("image/png");
        else if (ext == "jpg" || ext == "jpeg") mime = QStringLiteral("image/jpeg");
        else if (ext == "gif") mime = QStringLiteral("image/gif");
        else if (ext == "webp") mime = QStringLiteral("image/webp");
        else if (ext == "pdf") mime = QStringLiteral("application/pdf");

        JotResult r;
        bool handledResized = false;
        if ((ext == "png" || ext == "jpg" || ext == "jpeg") && mode != QStringLiteral("never")) {
            QImageReader reader(p);
            reader.setAutoTransform(true);
            const QSize sz = reader.size();
            if (sz.isValid() && (sz.width() > maxDim || sz.height() > maxDim)) {
                QImage loaded = reader.read();
                if (!loaded.isNull()) {
                    const QSize origSz = loaded.size();
                    if (!promptAndResizeImage(loaded, fi.fileName())) continue;
                    if (loaded.size() != origSz) {
                        QByteArray outBytes;
                        QBuffer buf(&outBytes);
                        buf.open(QIODevice::WriteOnly);
                        loaded.save(&buf, (ext == "png") ? "PNG" : "JPEG", (ext == "png") ? -1 : 90);
                        r = m_client->call(QStringLiteral("attach_bytes"), {
                            {QStringLiteral("filename"), fi.fileName()},
                            {QStringLiteral("mime"), mime},
                            {QStringLiteral("data_base64"), QString::fromLatin1(outBytes.toBase64())},
                        });
                        handledResized = true;
                    }
                }
            }
        }
        if (!handledResized) {
            r = m_client->call(QStringLiteral("attach_file_path"), {{QStringLiteral("path"), p}, {QStringLiteral("mime"), mime}});
        }
        if (!r.ok) {
            QMessageBox::warning(this, L("附件导入失败", "Attach failed"), r.error);
            continue;
        }
        const QString rid = r.value.toObject().value(QStringLiteral("id")).toString();
        if (m_isWysiwyg) m_wysiwyg->insertAttachment(fi.fileName(), rid, isImg);
        else m_codeEditor->insertAttachmentMarkdown(fi.fileName(), rid, isImg);
    }
}

void NoteWindow::handlePickAttachment() {
    const QStringList files = QFileDialog::getOpenFileNames(this, L("选择附件", "Attach files"));
    if (!files.isEmpty()) handleAttachFiles(files);
}

void NoteWindow::handleLinkToNote() {
    if (!m_client || m_noteId.isEmpty()) return;
    const JotResult r = m_client->call(QStringLiteral("list_notes"), {
        {QStringLiteral("sort"), QStringLiteral("updated_desc")},
        {QStringLiteral("limit"), 50000},
    });
    if (!r.ok) return;
    const QHash<QString, QString> folderPaths = buildFolderPathsForWindow(m_client->call(QStringLiteral("list_folders")).value.toArray());
    const QJsonArray arr = r.value.toArray();
    if (arr.size() <= 1) {
        QMessageBox::information(this, L("链接到笔记", "Link to note"), L("暂无其他可链接的笔记。", "No other notes available."));
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(L("链接到笔记", "Link to Note"));
    dlg.resize(480, 400);
    auto *lay = new QVBoxLayout(&dlg);
    auto *searchEdit = new QLineEdit(&dlg);
    searchEdit->setPlaceholderText(L("输入笔记标题或笔记本筛选…", "Filter by note title or notebook…"));
    searchEdit->setClearButtonEnabled(true);
    lay->addWidget(searchEdit);

    auto *list = new QListWidget(&dlg);
    const QIcon noteIc = IconProvider::icon(QStringLiteral("all-notes"), QColor(m_palette.fgMuted), 14);
    auto populate = [&](const QString &q) {
        list->clear();
        const QString low = q.trimmed().toLower();
        int added = 0;
        for (const QJsonValue &v : arr) {
            const QJsonObject n = v.toObject();
            const QString id = n.value(QStringLiteral("id")).toString();
            if (id.isEmpty() || id == m_noteId) continue;
            QString title = n.value(QStringLiteral("title")).toString().trimmed();
            if (title.isEmpty()) title = L("无标题", "Untitled");
            const QString nbPath = folderPaths.value(n.value(QStringLiteral("parent_id")).toString());
            if (!low.isEmpty() && !title.toLower().contains(low) && !nbPath.toLower().contains(low)) continue;
            const QString disp = nbPath.isEmpty() ? title : QStringLiteral("%1   [%2]").arg(title, nbPath);
            auto *it = new QListWidgetItem(noteIc, disp, list);
            it->setData(Qt::UserRole, id);
            it->setData(Qt::UserRole + 1, title);
            if (++added >= 200) break;
        }
        if (list->count() > 0) list->setCurrentRow(0);
    };
    populate({});
    connect(searchEdit, &QLineEdit::textChanged, &dlg, populate);
    connect(searchEdit, &QLineEdit::returnPressed, &dlg, &QDialog::accept);
    connect(list, &QListWidget::itemDoubleClicked, &dlg, [&dlg](QListWidgetItem *) { dlg.accept(); });
    lay->addWidget(list, 1);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    btns->button(QDialogButtonBox::Ok)->setText(L("插入链接", "Insert Link"));
    btns->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    btns->button(QDialogButtonBox::Cancel)->setText(L("取消", "Cancel"));
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(btns);

    searchEdit->setFocus();
    if (dlg.exec() != QDialog::Accepted) return;
    auto *cur = list->currentItem();
    if (!cur) return;
    const QString targetId = cur->data(Qt::UserRole).toString();
    const QString targetTitle = cur->data(Qt::UserRole + 1).toString();

    if (m_isWysiwyg) {
        const QString sel = m_wysiwyg->textCursor().selectedText().replace(QChar(0x2029), QLatin1Char(' ')).trimmed();
        m_wysiwyg->insertNoteLink(sel.isEmpty() ? targetTitle : sel, targetId);
    } else {
        if (m_previewOnly) toggleSplitPreview();
        const QString sel = m_codeEditor->textCursor().selectedText().replace(QChar(0x2029), QLatin1Char(' ')).trimmed();
        const QString label = sel.isEmpty() ? targetTitle : sel;
        m_codeEditor->textCursor().insertText(QStringLiteral("[%1](:/%2)").arg(label, targetId));
        m_codeEditor->setFocus();
    }
}

void NoteWindow::handleInternalLink(const QString &targetId) {
    if (!m_client || targetId.isEmpty()) return;
    const JotResult noteRes = m_client->call(QStringLiteral("get_note"), {{QStringLiteral("id"), targetId}});
    if (noteRes.ok && !noteRes.value.isNull()) {
        emit openNoteRequested(targetId);
        return;
    }
    const JotResult openRes = m_client->call(QStringLiteral("open_resource_external"), {{QStringLiteral("id"), targetId}});
    if (!openRes.ok) {
        QMessageBox::warning(this, L("无法打开链接", "Cannot open link"), openRes.error);
    }
}

void NoteWindow::handlePreviewCheckboxToggle(int checkboxIndex) {
    if (m_noteId.isEmpty() || checkboxIndex < 0) return;
    static const QRegularExpression re(QStringLiteral("(^|\\n)(\\s*[-*+]\\s+)\\[([ xX])\\]"));
    int seen = 0;
    auto it = re.globalMatch(m_currentMarkdown);
    while (it.hasNext()) {
        const auto m = it.next();
        if (seen == checkboxIndex) {
            const QChar nextChar = (m.captured(3) == QStringLiteral(" ")) ? QLatin1Char('x') : QLatin1Char(' ');
            m_currentMarkdown.replace(static_cast<int>(m.capturedStart(3)), 1, nextChar);
            m_codeEditor->setMarkdownQuietly(m_currentMarkdown);
            updatePreview();
            m_dirty = true;
            m_saveTimer->start();
            return;
        }
        ++seen;
    }
}

void NoteWindow::handleToggleExternalEditor() {
    if (!m_client || m_noteId.isEmpty()) return;
    flushSave();
    if (m_externalEditing) {
        m_client->call(QStringLiteral("stop_external_editor"), {{QStringLiteral("note_id"), m_noteId}});
        m_externalEditing = false;
    } else {
        const JotResult r = m_client->call(QStringLiteral("open_in_external_editor"), {{QStringLiteral("note_id"), m_noteId}});
        if (!r.ok) {
            QMessageBox::warning(this, L("外部编辑器", "External Editor"), r.error);
            return;
        }
        m_externalEditing = true;
    }
    m_toolbar->setExternalEditingActive(m_externalEditing);
    m_tagStatusBar->setExternalEditing(m_externalEditing);
}

void NoteWindow::closeEvent(QCloseEvent *event) {
    flushSave();
    if (m_externalEditing && m_client && m_client->isOpen()) {
        m_client->call(QStringLiteral("stop_external_editor"), {{QStringLiteral("note_id"), m_noteId}});
    }
    QMainWindow::closeEvent(event);
}
