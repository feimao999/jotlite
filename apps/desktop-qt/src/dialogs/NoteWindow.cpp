#include "NoteWindow.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QVBoxLayout>

#include "core/DateFormatter.h"
#include "core/I18n.h"
#include "core/IconProvider.h"
#include "core/JotClient.h"
#include "widgets/EditorToolbar.h"
#include "widgets/MarkdownCodeEditor.h"
#include "widgets/MarkdownPreview.h"
#include "widgets/WysiwygEditor.h"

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
    m_layoutBtn->setToolTip(L("切换分屏 / 预览", "Toggle Split / Preview"));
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
        if (m_isWysiwyg) m_wysiwyg->applyAction(action, dt);
        else m_codeEditor->applyAction(action, dt);
    });
    connect(m_toolbar, &EditorToolbar::editorModeToggled, this, &NoteWindow::setWysiwygMode);
    root->addWidget(m_toolbar);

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
        m_dirty = true;
        m_previewTimer->start();
        m_saveTimer->start();
    });

    m_preview = new MarkdownPreview(client, m_split);
    m_preview->setThemeAndStyle(palette, fontPx, customStyleCss, monoFont);
    m_preview->setContentMaxWidth(maxW);

    m_split->addWidget(m_codeEditor);
    m_split->addWidget(m_preview);
    m_split->setSizes({480, 480});

    m_wysiwyg = new WysiwygEditor(client, m_stack);
    m_wysiwyg->setThemeAndStyle(palette, fontPx, customStyleCss, monoFont);
    m_wysiwyg->setContentMaxWidth(maxW);
    connect(m_wysiwyg, &WysiwygEditor::markdownEdited, this, [this](const QString &md) {
        if (m_loading) return;
        m_currentMarkdown = md;
        m_codeEditor->setMarkdownQuietly(md);
        m_dirty = true;
        m_saveTimer->start();
    });

    m_stack->addWidget(m_split);
    m_stack->addWidget(m_wysiwyg);
    root->addWidget(m_stack, 1);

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
    m_dirty = false;
    m_loading = false;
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
        emit noteSaved(m_noteId);
    }
}

void NoteWindow::updatePreview() {
    if (m_isWysiwyg || !m_client || !m_client->isOpen()) return;
    const JotResult r = m_client->call(QStringLiteral("render_markdown_cmd"), {{QStringLiteral("markdown"), m_currentMarkdown}});
    if (r.ok) {
        m_preview->setRenderedHtml(r.value.toObject().value(QStringLiteral("html")).toString(), false);
    }
}

void NoteWindow::setWysiwygMode(bool enable) {
    if (m_isWysiwyg && !enable && m_wysiwyg->hasUnsavedEdits()) {
        m_currentMarkdown = m_wysiwyg->exportMarkdown();
        m_codeEditor->setMarkdownQuietly(m_currentMarkdown);
    }
    m_isWysiwyg = enable;
    m_toolbar->setWysiwygMode(enable);
    if (enable) {
        m_stack->setCurrentIndex(1);
        m_wysiwyg->loadFromMarkdown(m_currentMarkdown);
    } else {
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

void NoteWindow::closeEvent(QCloseEvent *event) {
    flushSave();
    QMainWindow::closeEvent(event);
}
