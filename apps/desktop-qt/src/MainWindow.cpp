#include "MainWindow.h"

#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCloseEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPageSize>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QShortcut>
#include <QToolButton>
#include <QVBoxLayout>

#include "core/DateFormatter.h"
#include "core/I18n.h"
#include "core/IconProvider.h"
#include "core/JotClient.h"
#include "dialogs/AttachmentsDialog.h"
#include "dialogs/HistoryDialog.h"
#include "dialogs/InfoDialog.h"
#include "dialogs/NotePropertiesDialog.h"
#include "dialogs/SettingsDialog.h"
#include "dialogs/ShareDialog.h"
#include "dialogs/SyncStatusDialog.h"
#include "platform/TrayAndHotkey.h"
#include "widgets/EditorToolbar.h"
#include "widgets/FindReplaceBar.h"
#include "widgets/MarkdownCodeEditor.h"
#include "widgets/MarkdownPreview.h"
#include "widgets/NoteListWidget.h"
#include "widgets/TagStatusBar.h"
#include "widgets/WysiwygEditor.h"

namespace {
class CrispTodoCheckBox : public QCheckBox {
public:
    explicit CrispTodoCheckBox(QWidget *parent = nullptr) : QCheckBox(parent) {
        setFixedSize(18, 18);
        setCursor(Qt::PointingHandCursor);
    }
    ThemePalette palette = ThemeManager::paletteFor(QStringLiteral("light"));

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRect r(2, 2, 14, 14);
        const bool checked = isChecked();
        p.setPen(QPen(checked ? QColor(palette.accent) : QColor(palette.borderBtn), 1.3));
        p.setBrush(checked ? QColor(palette.accent) : QColor(palette.bg));
        p.drawRoundedRect(r, 2.5, 2.5);
        if (checked) {
            QPen tick(QColor(palette.accentFg), 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(tick);
            p.drawLine(QPointF(r.left() + 3.2, r.top() + 7.2), QPointF(r.left() + 6.0, r.top() + 10.0));
            p.drawLine(QPointF(r.left() + 6.0, r.top() + 10.0), QPointF(r.left() + 11.0, r.top() + 4.0));
        }
    }
};
} // namespace

MainWindow::MainWindow(JotClient *client, QWidget *parent)
    : QMainWindow(parent), m_client(client) {
    setWindowTitle(QStringLiteral("JotLite"));
    resize(1220, 780);
    setMinimumSize(640, 460);

    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(450);
    connect(m_saveTimer, &QTimer::timeout, this, &MainWindow::flushPendingSave);

    m_previewTimer = new QTimer(this);
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(120);
    connect(m_previewTimer, &QTimer::timeout, this, [this]() { updatePreviewNow(false); });

    m_searchTimer = new QTimer(this);
    m_searchTimer->setSingleShot(true);
    m_searchTimer->setInterval(180);
    connect(m_searchTimer, &QTimer::timeout, this, &MainWindow::loadCurrentNoteList);

    // Load initial settings before building UI
    const JotResult sRes = m_client->call(QStringLiteral("get_settings"));
    if (sRes.ok) {
        m_settings = sRes.value.toObject();
    }
    I18n::instance().setLocale(m_settings.value(QStringLiteral("language")).toString(QStringLiteral("zh-CN")));

    buildUi();
    buildMenus();

    m_tray = new TrayAndHotkey(this, this);
    connect(m_tray, &TrayAndHotkey::newNoteRequested, this, &MainWindow::handleNewNote);
    connect(m_tray, &TrayAndHotkey::syncNowRequested, this, &MainWindow::handleSyncNow);
    connect(m_tray, &TrayAndHotkey::quitRequested, this, [this]() {
        m_forceQuit = true;
        flushPendingSave();
        close();
        qApp->quit();
    });

    // Runtime events from Rust background sync / Clipper / External editor
    connect(m_client, &JotClient::syncProgress, this, [this](const QJsonObject &p) {
        const QString phase = p.value(QStringLiteral("phase")).toString();
        if (phase == QStringLiteral("starting") || phase == QStringLiteral("pushing") || phase == QStringLiteral("pulling")) {
            m_sidebar->setSyncStatus(L("同步中…", "Syncing…"), p.value(QStringLiteral("message")).toString(), true);
        } else if (phase == QStringLiteral("completed")) {
            const int pushed = p.value(QStringLiteral("pushed")).toInt();
            const int pulled = p.value(QStringLiteral("pulled")).toInt();
            m_sidebar->setSyncStatus(
                L("同步完成", "Synced"),
                QStringLiteral("↑%1  ↓%2").arg(pushed).arg(pulled),
                false
            );
            refreshAll(true);
        } else if (phase == QStringLiteral("failed")) {
            m_sidebar->setSyncStatus(L("同步失败", "Sync failed"), p.value(QStringLiteral("message")).toString(), false);
        }
    });
    connect(m_client, &JotClient::clipperNoteCreated, this, [this](const QJsonObject &note) {
        refreshAll(true);
        const QString id = note.value(QStringLiteral("id")).toString();
        if (!id.isEmpty()) selectNote(id);
    });
    connect(m_client, &JotClient::externalEditorUpdated, this, [this](const QString &noteId, const QString &body) {
        if (noteId == m_activeNoteId) {
            m_loadingNote = true;
            m_currentMarkdown = body;
            m_codeEditor->setMarkdownQuietly(body);
            if (m_layout == LayoutWysiwyg) {
                m_wysiwyg->loadFromMarkdown(body);
            } else {
                updatePreviewNow();
            }
            m_tagStatusBar->setTextStats(body);
            m_tagStatusBar->setSaveState(L("外部已更新", "Updated externally"));
            m_loadingNote = false;
        }
        loadCurrentNoteList();
    });

    applySettings(m_settings);
    restoreWindowLayout();
    refreshE2eeBanner();
    refreshAll(false);
}

MainWindow::~MainWindow() {
    saveWindowLayout();
}

bool MainWindow::shouldStartMinimized() const {
    return m_settings.value(QStringLiteral("show_tray_icon")).toBool(false) &&
           m_settings.value(QStringLiteral("start_minimized")).toBool(false);
}

void MainWindow::closeEvent(QCloseEvent *event) {
    flushPendingSave();
    saveWindowLayout();
    if (!m_forceQuit && m_settings.value(QStringLiteral("show_tray_icon")).toBool(false) && m_tray->isTrayVisible()) {
        hide();
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::buildUi() {
    m_mainSplitter = new QSplitter(Qt::Horizontal, this);
    m_mainSplitter->setHandleWidth(1);
    setCentralWidget(m_mainSplitter);

    // 1. Sidebar
    m_sidebar = new SidebarWidget(m_mainSplitter);
    connect(m_sidebar, &SidebarWidget::filterSelected, this, [this](const SidebarFilter &f) {
        m_filter = f;
        m_sidebar->setActiveFilter(f);
        m_noteList->clearSearch();
        m_searchQuery.clear();
        loadCurrentNoteList();
    });
    connect(m_sidebar, &SidebarWidget::createFolderRequested, this, &MainWindow::handleNewFolder);
    connect(m_sidebar, &SidebarWidget::renameFolderRequested, this, &MainWindow::handleRenameFolder);
    connect(m_sidebar, &SidebarWidget::deleteFolderRequested, this, &MainWindow::handleDeleteFolder);
    connect(m_sidebar, &SidebarWidget::exportFolderRequested, this, [this](const QString &fid, const QString &) {
        handleExportAll(QStringLiteral("jex"), fid);
    });
    connect(m_sidebar, &SidebarWidget::renameTagRequested, this, &MainWindow::handleRenameTag);
    connect(m_sidebar, &SidebarWidget::deleteTagRequested, this, &MainWindow::handleDeleteTag);
    connect(m_sidebar, &SidebarWidget::syncNowRequested, this, &MainWindow::handleSyncNow);
    connect(m_sidebar, &SidebarWidget::openSettingsRequested, this, &MainWindow::handleOpenSettings);
    connect(m_sidebar, &SidebarWidget::folderSortChanged, this, [this](const QString &field, bool reverse) {
        m_folderSortField = field;
        m_folderSortReverse = reverse;
        if (m_folderSortTitleAct) m_folderSortTitleAct->setChecked(field == QStringLiteral("title"));
        if (m_folderSortModAct) m_folderSortModAct->setChecked(field == QStringLiteral("last_note_updated_time"));
        if (m_folderSortReverseAct) m_folderSortReverseAct->setChecked(reverse);
        saveWindowLayout();
    });

    // 2. Note List
    m_noteList = new NoteListWidget(m_mainSplitter);
    connect(m_noteList, &NoteListWidget::newNoteRequested, this, &MainWindow::handleNewNote);
    connect(m_noteList, &NoteListWidget::newTodoRequested, this, &MainWindow::handleNewTodo);
    connect(m_noteList, &NoteListWidget::noteSelected, this, [this](const QString &id) {
        selectNote(id, true);
    });
    connect(m_noteList, &NoteListWidget::todoToggled, this, &MainWindow::handleToggleTodo);
    connect(m_noteList, &NoteListWidget::searchChanged, this, [this](const QString &q) {
        m_searchQuery = q.trimmed();
        m_searchTimer->start();
    });
    connect(m_noteList, &NoteListWidget::sortChanged, this, [this](const QString &field, bool asc) {
        m_sortField = field;
        m_sortAsc = asc;
        if (m_noteSortUpdatedAct) m_noteSortUpdatedAct->setChecked(field == QStringLiteral("updated_at"));
        if (m_noteSortCreatedAct) m_noteSortCreatedAct->setChecked(field == QStringLiteral("created_at"));
        if (m_noteSortTitleAct) m_noteSortTitleAct->setChecked(field == QStringLiteral("title"));
        if (m_noteSortReverseAct) m_noteSortReverseAct->setChecked(!asc);
        saveWindowLayout();
        loadCurrentNoteList();
    });
    connect(m_noteList, &NoteListWidget::emptyTrashRequested, this, &MainWindow::handleEmptyTrash);
    connect(m_noteList, &NoteListWidget::noteContextMenuRequested, this, &MainWindow::handleNoteContextMenu);

    // 3. Editor Pane
    auto *editorPane = new QWidget(m_mainSplitter);
    auto *edLayout = new QVBoxLayout(editorPane);
    edLayout->setContentsMargins(0, 0, 0, 0);
    edLayout->setSpacing(0);

    // E2EE locked banner
    m_e2eeBanner = new QWidget(editorPane);
    m_e2eeBanner->setVisible(false);
    m_e2eeBanner->setStyleSheet(QStringLiteral("background: rgba(201,122,22,0.16); padding: 4px 10px;"));
    auto *e2eeLayout = new QHBoxLayout(m_e2eeBanner);
    e2eeLayout->setContentsMargins(10, 4, 10, 4);
    e2eeLayout->addWidget(new QLabel(L("端到端加密已锁定，请输入主密码解锁：", "E2EE locked. Enter passphrase:"), m_e2eeBanner));
    m_e2eeQuickPass = new QLineEdit(m_e2eeBanner);
    m_e2eeQuickPass->setEchoMode(QLineEdit::Password);
    m_e2eeQuickPass->setMaximumWidth(220);
    auto *unlockBtn = new QPushButton(L("解锁", "Unlock"), m_e2eeBanner);
    unlockBtn->setProperty("primary", true);
    connect(unlockBtn, &QPushButton::clicked, this, [this]() {
        const QString pass = m_e2eeQuickPass->text();
        m_client->callAsync(QStringLiteral("unlock_e2ee"), {{QStringLiteral("passphrase"), pass}}, [this](const JotResult &r) {
            if (!r.ok) {
                QMessageBox::warning(this, L("解锁失败", "Unlock failed"), r.error);
            } else {
                m_e2eeQuickPass->clear();
                refreshE2eeBanner();
                refreshAll(true);
            }
        });
    });
    e2eeLayout->addWidget(m_e2eeQuickPass);
    e2eeLayout->addWidget(unlockBtn);
    e2eeLayout->addStretch();
    edLayout->addWidget(m_e2eeBanner);

    // Conflict banner
    m_conflictBanner = new QWidget(editorPane);
    m_conflictBanner->setVisible(false);
    m_conflictBanner->setStyleSheet(QStringLiteral("background: rgba(207,63,63,0.14); padding: 4px 10px;"));
    auto *confLayout = new QHBoxLayout(m_conflictBanner);
    confLayout->setContentsMargins(10, 4, 10, 4);
    confLayout->addWidget(new QLabel(L("此笔记为同步冲突副本。", "This note is a sync conflict copy."), m_conflictBanner));
    auto *resolveBtn = new QPushButton(L("标记为已解决并移出冲突区", "Resolve conflict"), m_conflictBanner);
    connect(resolveBtn, &QPushButton::clicked, this, &MainWindow::handleResolveActiveConflict);
    confLayout->addWidget(resolveBtn);
    confLayout->addStretch();
    edLayout->addWidget(m_conflictBanner);

    // Note title header bar (compact Joplin height=34, 15px bold title, clean 5-icon group)
    auto *headerBar = new QWidget(editorPane);
    headerBar->setObjectName(QStringLiteral("EditorHeaderBar"));
    headerBar->setAttribute(Qt::WA_StyledBackground, true);
    headerBar->setFixedHeight(34);
    auto *hdrLayout = new QHBoxLayout(headerBar);
    hdrLayout->setContentsMargins(10, 2, 10, 2);
    hdrLayout->setSpacing(3);

    m_headerTodoCheck = new CrispTodoCheckBox(headerBar);
    m_headerTodoCheck->setVisible(false);
    connect(m_headerTodoCheck, &QCheckBox::clicked, this, [this]() {
        if (!m_activeNoteId.isEmpty()) handleToggleTodo(m_activeNoteId);
    });

    m_titleEdit = new QLineEdit(headerBar);
    m_titleEdit->setObjectName(QStringLiteral("NoteTitleEdit"));
    m_titleEdit->setPlaceholderText(L("笔记标题…", "Note title…"));
    connect(m_titleEdit, &QLineEdit::textEdited, this, [this]() {
        if (!m_loadingNote && !m_activeNoteId.isEmpty()) {
            scheduleSave();
        }
    });

    m_updatedLabel = new QLabel(headerBar);
    m_updatedLabel->setStyleSheet(QStringLiteral("font-size: 11px; padding: 0px 6px;"));

    auto addHdrBtn = [headerBar, hdrLayout](const QString &tip, std::function<void()> cb) -> QToolButton * {
        auto *b = new QToolButton(headerBar);
        b->setToolTip(tip);
        b->setFixedSize(24, 24);
        b->setIconSize(QSize(14, 14));
        b->setCursor(Qt::PointingHandCursor);
        QObject::connect(b, &QToolButton::clicked, b, std::move(cb));
        hdrLayout->addWidget(b);
        return b;
    };

    hdrLayout->addWidget(m_headerTodoCheck);
    hdrLayout->addWidget(m_titleEdit, 1);
    hdrLayout->addWidget(m_updatedLabel);
    m_hdrLayoutBtn = addHdrBtn(L("切换编辑器布局 (Ctrl+L)", "Cycle layout (Ctrl+L)"), [this]() { cycleEditorLayout(); });
    m_hdrHistoryBtn = addHdrBtn(L("笔记历史版本", "Note history"), [this]() { handleOpenHistory(); });
    m_hdrShareBtn = addHdrBtn(L("公开分享", "Share note"), [this]() { handleOpenShare(); });
    m_hdrInfoBtn = addHdrBtn(L("笔记属性", "Note properties"), [this]() { handleOpenProperties(); });
    m_hdrDeleteBtn = addHdrBtn(L("移至回收站", "Move to trash"), [this]() {
        if (!m_activeNoteId.isEmpty()) handleTrashNote(m_activeNoteId);
    });
    edLayout->addWidget(headerBar);

    // Responsive formatting toolbar
    m_toolbar = new EditorToolbar(editorPane);
    connect(m_toolbar, &EditorToolbar::formatAction, this, &MainWindow::handleFormatAction);
    connect(m_toolbar, &EditorToolbar::attachFileRequested, this, &MainWindow::handlePickAttachment);
    connect(m_toolbar, &EditorToolbar::findRequested, this, [this]() { m_findBar->openFind(false); });
    connect(m_toolbar, &EditorToolbar::backRequested, this, [this]() { goHistory(-1); });
    connect(m_toolbar, &EditorToolbar::forwardRequested, this, [this]() { goHistory(1); });
    connect(m_toolbar, &EditorToolbar::externalEditorRequested, this, &MainWindow::handleToggleExternalEditor);
    connect(m_toolbar, &EditorToolbar::browserPreviewRequested, this, [this]() {
        if (m_activeNoteId.isEmpty()) return;
        flushPendingSave();
        const JotResult r = m_client->call(QStringLiteral("open_note_browser_preview"), {{QStringLiteral("note_id"), m_activeNoteId}});
        if (!r.ok) QMessageBox::warning(this, L("预览失败", "Preview failed"), r.error);
    });
    connect(m_toolbar, &EditorToolbar::editorModeToggled, this, &MainWindow::toggleWysiwyg);
    edLayout->addWidget(m_toolbar);

    // Find & replace bar
    m_findBar = new FindReplaceBar(editorPane);
    connect(m_findBar, &FindReplaceBar::findNextRequested, this, [this](const QString &q, bool cs) {
        const bool ok = (m_layout == LayoutWysiwyg) ? m_wysiwyg->findText(q, false, cs)
                                                    : m_codeEditor->findText(q, false, cs);
        m_findBar->setStatus(ok ? QString() : L("未找到匹配项", "No match"));
    });
    connect(m_findBar, &FindReplaceBar::findPrevRequested, this, [this](const QString &q, bool cs) {
        const bool ok = (m_layout == LayoutWysiwyg) ? m_wysiwyg->findText(q, true, cs)
                                                    : m_codeEditor->findText(q, true, cs);
        m_findBar->setStatus(ok ? QString() : L("未找到匹配项", "No match"));
    });
    connect(m_findBar, &FindReplaceBar::replaceOneRequested, this, [this](const QString &q, const QString &rep, bool cs) {
        const int n = (m_layout == LayoutWysiwyg) ? m_wysiwyg->replaceCurrent(q, rep, cs)
                                                  : m_codeEditor->replaceCurrent(q, rep, cs);
        m_findBar->setStatus(L("已替换 ", "Replaced ") + QString::number(n));
    });
    connect(m_findBar, &FindReplaceBar::replaceAllRequested, this, [this](const QString &q, const QString &rep, bool cs) {
        const int n = (m_layout == LayoutWysiwyg) ? m_wysiwyg->replaceAll(q, rep, cs)
                                                  : m_codeEditor->replaceAll(q, rep, cs);
        m_findBar->setStatus(L("共替换 ", "Replaced ") + QString::number(n));
    });
    edLayout->addWidget(m_findBar);

    // Stacked editor area: index 0 = Markdown Split (Code + Preview), index 1 = Native WYSIWYG
    m_editorStack = new QStackedWidget(editorPane);

    m_mdSplit = new QSplitter(Qt::Horizontal, m_editorStack);
    m_mdSplit->setHandleWidth(1);
    m_codeEditor = new MarkdownCodeEditor(m_mdSplit);
    m_preview = new MarkdownPreview(m_client, m_mdSplit);
    m_mdSplit->addWidget(m_codeEditor);
    m_mdSplit->addWidget(m_preview);
    m_mdSplit->setSizes({420, 420});

    connect(m_codeEditor, &QPlainTextEdit::textChanged, this, [this]() {
        if (m_loadingNote || m_activeNoteId.isEmpty()) return;
        m_currentMarkdown = m_codeEditor->toPlainText();
        m_tagStatusBar->setTextStats(m_currentMarkdown);
        m_previewTimer->start();
        scheduleSave();
    });
    connect(m_codeEditor, &MarkdownCodeEditor::imagePasted, this, &MainWindow::handleAttachImage);
    connect(m_codeEditor, &MarkdownCodeEditor::filesDropped, this, &MainWindow::handleAttachFiles);

    connect(m_preview, &MarkdownPreview::internalLinkClicked, this, &MainWindow::handleInternalLink);
    connect(m_preview, &MarkdownPreview::taskCheckboxToggled, this, &MainWindow::handlePreviewCheckboxToggle);
    connect(m_preview, &MarkdownPreview::externalUrlClicked, this, [this](const QString &url) {
        m_client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), url}});
    });

    m_wysiwyg = new WysiwygEditor(m_client, m_editorStack);
    connect(m_wysiwyg, &WysiwygEditor::markdownEdited, this, [this](const QString &md) {
        if (m_loadingNote || m_activeNoteId.isEmpty()) return;
        m_currentMarkdown = md;
        m_codeEditor->setMarkdownQuietly(md);
        m_tagStatusBar->setTextStats(md);
        scheduleSave();
    });
    connect(m_wysiwyg, &WysiwygEditor::imagePasted, this, &MainWindow::handleAttachImage);
    connect(m_wysiwyg, &WysiwygEditor::filesDropped, this, &MainWindow::handleAttachFiles);

    m_editorStack->addWidget(m_mdSplit);
    m_editorStack->addWidget(m_wysiwyg);
    edLayout->addWidget(m_editorStack, 1);

    // Bottom tag & status bar
    m_tagStatusBar = new TagStatusBar(editorPane);
    connect(m_tagStatusBar, &TagStatusBar::addTagRequested, this, [this](const QString &title) {
        if (m_activeNoteId.isEmpty()) return;
        const JotResult r = m_client->call(QStringLiteral("add_tag_to_note"), {
            {QStringLiteral("note_id"), m_activeNoteId},
            {QStringLiteral("title"), title},
        });
        if (r.ok) {
            const JotResult nt = m_client->call(QStringLiteral("get_note_tags"), {{QStringLiteral("note_id"), m_activeNoteId}});
            if (nt.ok) m_tagStatusBar->setNoteTags(nt.value.toArray());
            const JotResult allT = m_client->call(QStringLiteral("list_tags"));
            if (allT.ok) {
                m_tags = allT.value.toArray();
                m_sidebar->setTags(m_tags);
            }
        }
    });
    connect(m_tagStatusBar, &TagStatusBar::removeTagRequested, this, [this](const QString &tagId) {
        if (m_activeNoteId.isEmpty()) return;
        const JotResult r = m_client->call(QStringLiteral("remove_tag_from_note"), {
            {QStringLiteral("note_id"), m_activeNoteId},
            {QStringLiteral("tag_id"), tagId},
        });
        if (r.ok) {
            const JotResult nt = m_client->call(QStringLiteral("get_note_tags"), {{QStringLiteral("note_id"), m_activeNoteId}});
            if (nt.ok) m_tagStatusBar->setNoteTags(nt.value.toArray());
            const JotResult allT = m_client->call(QStringLiteral("list_tags"));
            if (allT.ok) {
                m_tags = allT.value.toArray();
                m_sidebar->setTags(m_tags);
            }
        }
    });
    edLayout->addWidget(m_tagStatusBar);

    m_mainSplitter->addWidget(m_sidebar);
    m_mainSplitter->addWidget(m_noteList);
    m_mainSplitter->addWidget(editorPane);
    m_mainSplitter->setSizes({210, 230, 840});

    // Alt+Left / Alt+Right navigation shortcuts
    auto *scBack = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Left), this);
    connect(scBack, &QShortcut::activated, this, [this]() { goHistory(-1); });
    auto *scFwd = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Right), this);
    connect(scFwd, &QShortcut::activated, this, [this]() { goHistory(1); });
}

void MainWindow::buildMenus() {
    auto reg = [this](QMenu *menu, const QString &cmdId, const QString &label, std::function<void()> slot) -> QAction * {
        QAction *act = menu->addAction(label);
        connect(act, &QAction::triggered, this, std::move(slot));
        if (!cmdId.isEmpty()) m_actions.insert(cmdId, act);
        return act;
    };

    // 1. File
    QMenu *fileMenu = menuBar()->addMenu(L("文件", "&File"));
    reg(fileMenu, "newNote", L("新建笔记", "New Note"), [this]() { handleNewNote(); });
    reg(fileMenu, "newTodo", L("新建待办", "New To-Do"), [this]() { handleNewTodo(); });
    reg(fileMenu, "newNotebook", L("新建笔记本", "New Notebook"), [this]() { handleNewFolder(); });
    fileMenu->addSeparator();

    QMenu *importMenu = fileMenu->addMenu(L("导入", "Import"));
    const QList<QPair<QString, QString>> imports = {
        {"jex", L("JEX - Joplin 导出文件 (.jex)", "JEX - Joplin Export File")},
        {"raw", L("RAW - Joplin 导出目录", "RAW - Joplin Export Directory")},
        {"joplin_db", L("Joplin 数据库 (database.sqlite)", "Joplin database.sqlite")},
        {"md_file", L("MD - Markdown 文件", "MD - Markdown (File)")},
        {"md_dir", L("MD - Markdown 目录", "MD - Markdown (Directory)")},
        {"md_fm_file", L("MD - Markdown + Front Matter (文件)", "MD + Front Matter (File)")},
        {"md_fm_dir", L("MD - Markdown + Front Matter (目录)", "MD + Front Matter (Directory)")},
        {"obsidian", L("Obsidian 笔记库 (目录)", "Obsidian Vault (Directory)")},
        {"enex_md", L("ENEX - 印象笔记转 Markdown (.enex)", "ENEX - Evernote as Markdown")},
        {"enex_html", L("ENEX - 印象笔记保留 HTML (.enex)", "ENEX - Evernote as HTML")},
        {"html_file", L("HTML 文件（自动清洗转 Markdown）", "HTML (File)")},
        {"html_dir", L("HTML 目录", "HTML (Directory)")},
        {"txt_file", L("TXT 纯文本文件", "TXT (File)")},
        {"txt_dir", L("TXT 纯文本目录", "TXT (Directory)")},
    };
    for (const auto &it : imports) {
        importMenu->addAction(it.second, [this, fmt = it.first]() { handleImport(fmt); });
    }

    QMenu *exportAllMenu = fileMenu->addMenu(L("全部导出", "Export all"));
    exportAllMenu->addAction(L("JEX - Joplin 导出文件", "JEX - Joplin Export File"), [this]() { handleExportAll("jex"); });
    exportAllMenu->addAction(L("RAW - Joplin 导出目录", "RAW - Joplin Export Directory"), [this]() { handleExportAll("raw"); });
    exportAllMenu->addAction(L("MD - Markdown 目录", "MD - Markdown"), [this]() { handleExportAll("md"); });
    exportAllMenu->addAction(L("MD - Markdown + Front Matter", "MD + Front Matter"), [this]() { handleExportAll("md_fm"); });
    exportAllMenu->addAction(L("HTML 目录", "HTML Directory"), [this]() { handleExportAll("html_dir"); });

    QMenu *exportNoteMenu = fileMenu->addMenu(L("导出当前笔记", "Export note"));
    exportNoteMenu->addAction(L("PDF 文档 (.pdf)", "PDF File"), [this]() { handlePrintPdf(true); });
    exportNoteMenu->addAction(L("HTML 单文件 (.html)", "HTML File"), [this]() { handleExportNote("html_file"); });
    exportNoteMenu->addAction(L("MD - Markdown", "Markdown"), [this]() { handleExportNote("md"); });
    exportNoteMenu->addAction(L("MD - Markdown + Front Matter", "Markdown + Front Matter"), [this]() { handleExportNote("md_fm"); });
    exportNoteMenu->addAction(L("JEX - Joplin 导出文件", "JEX File"), [this]() { handleExportNote("jex"); });

    fileMenu->addSeparator();
    reg(fileMenu, "printPdf", L("打印 / 导出 PDF", "Print / Export PDF"), [this]() { handlePrintPdf(false); });
    reg(fileMenu, "syncNow", L("立即同步", "Synchronize"), [this]() { handleSyncNow(); });
    fileMenu->addSeparator();
    fileMenu->addAction(L("退出", "Quit"), [this]() {
        m_forceQuit = true;
        close();
        qApp->quit();
    });

    // 2. Edit
    QMenu *editMenu = menuBar()->addMenu(L("编辑", "&Edit"));
    editMenu->addAction(L("撤销", "Undo"), QKeySequence::Undo, [this]() { handleFormatAction("undo"); });
    editMenu->addAction(L("重做", "Redo"), QKeySequence::Redo, [this]() { handleFormatAction("redo"); });
    editMenu->addSeparator();
    editMenu->addAction(L("粗体", "Bold"), QKeySequence(Qt::CTRL | Qt::Key_B), [this]() { handleFormatAction("bold"); });
    editMenu->addAction(L("斜体", "Italic"), QKeySequence(Qt::CTRL | Qt::Key_I), [this]() { handleFormatAction("italic"); });
    editMenu->addAction(L("下划线", "Underline"), QKeySequence(Qt::CTRL | Qt::Key_U), [this]() { handleFormatAction("underline"); });
    editMenu->addAction(L("高亮", "Highlight"), [this]() { handleFormatAction("highlight"); });
    editMenu->addAction(L("插入链接", "Insert Link"), QKeySequence(Qt::CTRL | Qt::Key_K), [this]() { handleFormatAction("link"); });
    editMenu->addAction(L("代码块", "Code Block"), [this]() { handleFormatAction("codeBlock"); });
    editMenu->addAction(L("插入附件…", "Attach File…"), [this]() { handlePickAttachment(); });
    editMenu->addAction(L("插入日期时间", "Insert Date & Time"), [this]() { handleFormatAction("dateTime"); });
    editMenu->addSeparator();
    reg(editMenu, "findInNote", L("笔记内查找", "Find in Note"), [this]() { m_findBar->openFind(false); });
    reg(editMenu, "replaceInNote", L("笔记内替换", "Replace in Note"), [this]() { m_findBar->openFind(true); });
    reg(editMenu, "searchAllNotes", L("全局搜索笔记", "Search All Notes"), [this]() { m_noteList->focusSearch(); });

    // 3. View
    QMenu *viewMenu = menuBar()->addMenu(L("视图", "&View"));
    reg(viewMenu, "toggleSidebar", L("切换侧边栏", "Toggle Sidebar"), [this]() {
        m_sidebar->setVisible(!m_sidebar->isVisible());
    });
    reg(viewMenu, "toggleNoteList", L("切换笔记列表", "Toggle Note List"), [this]() {
        m_noteList->setVisible(!m_noteList->isVisible());
    });
    reg(viewMenu, "cycleLayout", L("循环切换编辑器布局", "Toggle Editor Layout"), [this]() { cycleEditorLayout(); });
    reg(viewMenu, "toggleWysiwyg", L("切换 Markdown / 富文本", "Toggle Markdown / Rich Text"), [this]() {
        toggleWysiwyg(m_layout != LayoutWysiwyg);
    });
    viewMenu->addSeparator();

    auto *layoutGroup = new QActionGroup(this);
    m_layoutSplitAct = viewMenu->addAction(L("分屏（编辑 + 预览）", "Split (Editor + Preview)"));
    m_layoutEditAct = viewMenu->addAction(L("仅编辑", "Editor Only"));
    m_layoutPreviewAct = viewMenu->addAction(L("仅预览", "Preview Only"));
    m_layoutWysiwygAct = viewMenu->addAction(L("富文本模式 (WYSIWYG)", "Rich Text (WYSIWYG)"));
    for (QAction *a : {m_layoutSplitAct, m_layoutEditAct, m_layoutPreviewAct, m_layoutWysiwygAct}) {
        a->setCheckable(true);
        layoutGroup->addAction(a);
    }
    connect(m_layoutSplitAct, &QAction::triggered, this, [this]() { setEditorLayout(LayoutSplit); });
    connect(m_layoutEditAct, &QAction::triggered, this, [this]() { setEditorLayout(LayoutEditOnly); });
    connect(m_layoutPreviewAct, &QAction::triggered, this, [this]() { setEditorLayout(LayoutPreviewOnly); });
    connect(m_layoutWysiwygAct, &QAction::triggered, this, [this]() { setEditorLayout(LayoutWysiwyg); });

    viewMenu->addSeparator();
    auto *densityGroup = new QActionGroup(this);
    m_densityCompactAct = viewMenu->addAction(L("紧凑笔记列表", "Compact Note List"));
    m_densityDetailedAct = viewMenu->addAction(L("详细笔记列表", "Detailed Note List"));
    m_densityCompactAct->setCheckable(true);
    m_densityDetailedAct->setCheckable(true);
    densityGroup->addAction(m_densityCompactAct);
    densityGroup->addAction(m_densityDetailedAct);
    connect(m_densityCompactAct, &QAction::triggered, this, [this]() { m_noteList->setCompactDensity(true); });
    connect(m_densityDetailedAct, &QAction::triggered, this, [this]() { m_noteList->setCompactDensity(false); });

    // Authentic Joplin View -> Sort notes by & Sort notebooks by submenus (MenuBar.tsx:773-779)
    viewMenu->addSeparator();
    QMenu *sortNotesMenu = viewMenu->addMenu(L("排序笔记方式", "Sort notes by"));
    auto *noteSortGroup = new QActionGroup(this);
    m_noteSortUpdatedAct = sortNotesMenu->addAction(L("更新时间", "Updated date"));
    m_noteSortCreatedAct = sortNotesMenu->addAction(L("创建时间", "Created date"));
    m_noteSortTitleAct = sortNotesMenu->addAction(L("标题", "Title"));
    for (QAction *a : {m_noteSortUpdatedAct, m_noteSortCreatedAct, m_noteSortTitleAct}) {
        a->setCheckable(true);
        noteSortGroup->addAction(a);
    }
    sortNotesMenu->addSeparator();
    m_noteSortReverseAct = sortNotesMenu->addAction(L("反向排序", "Reverse sort order"));
    m_noteSortReverseAct->setCheckable(true);

    auto applyNoteSort = [this](const QString &field, bool asc) {
        m_sortField = field;
        m_sortAsc = asc;
        m_noteList->setSortState(m_sortField, m_sortAsc);
        if (m_noteSortUpdatedAct) m_noteSortUpdatedAct->setChecked(m_sortField == QStringLiteral("updated_at"));
        if (m_noteSortCreatedAct) m_noteSortCreatedAct->setChecked(m_sortField == QStringLiteral("created_at"));
        if (m_noteSortTitleAct) m_noteSortTitleAct->setChecked(m_sortField == QStringLiteral("title"));
        if (m_noteSortReverseAct) m_noteSortReverseAct->setChecked(!m_sortAsc);
        saveWindowLayout();
        loadCurrentNoteList();
    };
    connect(m_noteSortUpdatedAct, &QAction::triggered, this, [applyNoteSort, this]() { applyNoteSort(QStringLiteral("updated_at"), m_sortAsc); });
    connect(m_noteSortCreatedAct, &QAction::triggered, this, [applyNoteSort, this]() { applyNoteSort(QStringLiteral("created_at"), m_sortAsc); });
    connect(m_noteSortTitleAct, &QAction::triggered, this, [applyNoteSort, this]() { applyNoteSort(QStringLiteral("title"), m_sortAsc); });
    connect(m_noteSortReverseAct, &QAction::triggered, this, [applyNoteSort, this]() { applyNoteSort(m_sortField, !m_sortAsc); });

    QMenu *sortFoldersMenu = viewMenu->addMenu(L("排序笔记本方式", "Sort notebooks by"));
    auto *folderSortGroup = new QActionGroup(this);
    m_folderSortTitleAct = sortFoldersMenu->addAction(L("标题", "Title"));
    m_folderSortModAct = sortFoldersMenu->addAction(L("最后修改时间", "Last modified"));
    for (QAction *a : {m_folderSortTitleAct, m_folderSortModAct}) {
        a->setCheckable(true);
        folderSortGroup->addAction(a);
    }
    sortFoldersMenu->addSeparator();
    m_folderSortReverseAct = sortFoldersMenu->addAction(L("反向排序", "Reverse sort order"));
    m_folderSortReverseAct->setCheckable(true);

    auto applyFolderSort = [this](const QString &field, bool reverse) {
        m_folderSortField = field;
        m_folderSortReverse = reverse;
        m_sidebar->setFolderSort(m_folderSortField, m_folderSortReverse);
        if (m_folderSortTitleAct) m_folderSortTitleAct->setChecked(m_folderSortField == QStringLiteral("title"));
        if (m_folderSortModAct) m_folderSortModAct->setChecked(m_folderSortField == QStringLiteral("last_note_updated_time"));
        if (m_folderSortReverseAct) m_folderSortReverseAct->setChecked(m_folderSortReverse);
        saveWindowLayout();
    };
    connect(m_folderSortTitleAct, &QAction::triggered, this, [applyFolderSort, this]() { applyFolderSort(QStringLiteral("title"), m_folderSortReverse); });
    connect(m_folderSortModAct, &QAction::triggered, this, [applyFolderSort, this]() { applyFolderSort(QStringLiteral("last_note_updated_time"), m_folderSortReverse); });
    connect(m_folderSortReverseAct, &QAction::triggered, this, [applyFolderSort, this]() { applyFolderSort(m_folderSortField, !m_folderSortReverse); });

    viewMenu->addSeparator();
    QMenu *themeMenu = viewMenu->addMenu(L("主题", "Theme"));
    for (const QString &tid : ThemeManager::allThemeIds()) {
        themeMenu->addAction(ThemeManager::displayName(tid), [this, tid]() {
            m_settings.insert(QStringLiteral("theme"), tid);
            const JotResult r = m_client->call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), m_settings}});
            if (r.ok) applySettings(r.value.toObject());
        });
    }

    // 4. Note
    QMenu *noteMenu = menuBar()->addMenu(L("笔记", "&Note"));
    noteMenu->addAction(L("切换待办类型", "Toggle To-Do Type"), [this]() {
        if (m_activeNoteId.isEmpty()) return;
        const bool nowTodo = !m_activeNote.value(QStringLiteral("is_todo")).toBool();
        const JotResult r = m_client->call(QStringLiteral("save_note"), {
            {QStringLiteral("id"), m_activeNoteId},
            {QStringLiteral("is_todo"), nowTodo},
        });
        if (r.ok) {
            m_activeNote = r.value.toObject();
            m_headerTodoCheck->setVisible(nowTodo);
            loadCurrentNoteList();
        }
    });
    reg(noteMenu, "externalEditor", L("在外部编辑器中打开", "Toggle External Editing"), [this]() { handleToggleExternalEditor(); });
    noteMenu->addAction(L("复制 Markdown 内部链接", "Copy Markdown Link"), [this]() {
        if (!m_activeNoteId.isEmpty()) handleCopyMarkdownLink(m_activeNoteId, m_titleEdit->text());
    });
    noteMenu->addAction(L("在系统浏览器中预览", "Preview in System Browser"), [this]() {
        if (m_activeNoteId.isEmpty()) return;
        flushPendingSave();
        m_client->call(QStringLiteral("open_note_browser_preview"), {{QStringLiteral("note_id"), m_activeNoteId}});
    });
    noteMenu->addSeparator();
    reg(noteMenu, "noteProperties", L("笔记属性", "Note Properties"), [this]() { handleOpenProperties(); });
    reg(noteMenu, "noteHistory", L("历史版本", "Note History"), [this]() { handleOpenHistory(); });
    reg(noteMenu, "shareNote", L("公开分享", "Share Note"), [this]() { handleOpenShare(); });
    noteMenu->addSeparator();
    noteMenu->addAction(L("移至回收站", "Delete Note"), [this]() {
        if (!m_activeNoteId.isEmpty()) handleTrashNote(m_activeNoteId);
    });

    // 5. Tools
    QMenu *toolsMenu = menuBar()->addMenu(L("工具", "&Tools"));
    reg(toolsMenu, "openSettings", L("选项…", "Options…"), [this]() { handleOpenSettings(); });
    reg(toolsMenu, "openAttachments", L("笔记附件…", "Note Attachments…"), [this]() { handleOpenAttachments(); });
    reg(toolsMenu, "openSyncStatus", L("同步状态…", "Synchronisation Status…"), [this]() { handleOpenSyncStatus(); });
    toolsMenu->addSeparator();
    toolsMenu->addAction(L("立即同步", "Synchronize"), [this]() { handleSyncNow(); });

    // 6. Help
    QMenu *helpMenu = menuBar()->addMenu(L("帮助", "&Help"));
    helpMenu->addAction(L("键盘快捷键", "Keyboard Shortcuts"), [this]() { InfoDialog::showShortcuts(m_keymap, this); });
    helpMenu->addAction(L("关于 JotLite", "About JotLite"), [this]() { InfoDialog::showAbout(this); });
}

void MainWindow::applySettings(const QJsonObject &settings) {
    m_settings = settings;
    I18n::instance().setLocale(settings.value(QStringLiteral("language")).toString(QStringLiteral("zh-CN")));

    const QString themeId = ThemeManager::resolveThemeId(
        settings.value(QStringLiteral("theme")).toString(QStringLiteral("light")),
        settings.value(QStringLiteral("preferred_dark_theme")).toString(QStringLiteral("dark"))
    );
    m_palette = ThemeManager::paletteFor(themeId);

    const JotResult cssRes = m_client->call(QStringLiteral("get_custom_css"));
    const QString userChrome = cssRes.ok ? cssRes.value.toObject().value(QStringLiteral("userchrome")).toString() : QString();
    const QString userStyle = cssRes.ok ? cssRes.value.toObject().value(QStringLiteral("userstyle")).toString() : QString();

    const int editorFontPx = settings.value(QStringLiteral("editor_font_size")).toInt(15);
    const QString customFont = settings.value(QStringLiteral("editor_monospace_font")).toString();

    qApp->setStyleSheet(ThemeManager::buildAppStyleSheet(m_palette, 12, userChrome, editorFontPx));
    m_sidebar->setTheme(m_palette);
    m_noteList->setPaletteColors(m_palette);
    m_toolbar->setTheme(m_palette);
    m_tagStatusBar->setTheme(m_palette);
    if (auto *cb = dynamic_cast<CrispTodoCheckBox *>(m_headerTodoCheck)) {
        cb->palette = m_palette;
        cb->update();
    }
    refreshHeaderIcons();
    m_updatedLabel->setStyleSheet(QStringLiteral("font-size: 11.5px; color: %1; padding: 0px 6px;").arg(m_palette.fgMuted));
    m_noteList->setDateFormat(
        settings.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD")),
        settings.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm"))
    );
    const bool compact = settings.value(QStringLiteral("note_list_density")).toString(QStringLiteral("compact")) != QStringLiteral("detailed");
    m_noteList->setCompactDensity(compact);
    if (m_densityCompactAct) m_densityCompactAct->setChecked(compact);
    if (m_densityDetailedAct) m_densityDetailedAct->setChecked(!compact);

    m_codeEditor->setTheme(m_palette);
    m_codeEditor->setEditorFont(customFont, editorFontPx);
    m_preview->setThemeAndStyle(m_palette, editorFontPx, userStyle, customFont);
    m_wysiwyg->setThemeAndStyle(m_palette, editorFontPx, userStyle, customFont);

    m_sortField = settings.value(QStringLiteral("default_sort_field")).toString(QStringLiteral("updated_at"));
    m_sortAsc = settings.value(QStringLiteral("default_sort_order")).toString(QStringLiteral("desc")) == QStringLiteral("asc");
    m_noteList->setSortState(m_sortField, m_sortAsc);
    if (m_noteSortUpdatedAct) m_noteSortUpdatedAct->setChecked(m_sortField == QStringLiteral("updated_at"));
    if (m_noteSortCreatedAct) m_noteSortCreatedAct->setChecked(m_sortField == QStringLiteral("created_at"));
    if (m_noteSortTitleAct) m_noteSortTitleAct->setChecked(m_sortField == QStringLiteral("title"));
    if (m_noteSortReverseAct) m_noteSortReverseAct->setChecked(!m_sortAsc);

    const QString defMode = settings.value(QStringLiteral("default_editor_mode")).toString(QStringLiteral("split"));
    if (m_activeNoteId.isEmpty()) {
        if (defMode == QStringLiteral("wysiwyg")) setEditorLayout(LayoutWysiwyg);
        else if (defMode == QStringLiteral("edit")) setEditorLayout(LayoutEditOnly);
        else if (defMode == QStringLiteral("preview")) setEditorLayout(LayoutPreviewOnly);
        else setEditorLayout(LayoutSplit);
    }

    m_keymap.loadOverridesJson(settings.value(QStringLiteral("keymap_overrides")).toString());
    applyShortcuts();

    if (m_tray) {
        m_tray->configureTray(settings.value(QStringLiteral("show_tray_icon")).toBool(false));
        m_tray->applyGlobalHotkey(settings.value(QStringLiteral("global_hotkey")).toString());
    }
}

void MainWindow::refreshHeaderIcons() {
    const QColor ic(m_palette.fgIcon);
    if (m_hdrLayoutBtn) {
        const QString iconName = (m_layout == LayoutEditOnly) ? QStringLiteral("layout-edit")
                               : (m_layout == LayoutPreviewOnly) ? QStringLiteral("layout-preview")
                                                                 : QStringLiteral("layout-split");
        m_hdrLayoutBtn->setIcon(IconProvider::icon(iconName, ic, 14));
    }
    if (m_hdrHistoryBtn) m_hdrHistoryBtn->setIcon(IconProvider::icon(QStringLiteral("history"), ic, 14));
    if (m_hdrShareBtn) m_hdrShareBtn->setIcon(IconProvider::icon(QStringLiteral("share"), ic, 14));
    if (m_hdrInfoBtn) m_hdrInfoBtn->setIcon(IconProvider::icon(QStringLiteral("info"), ic, 14));
    if (m_hdrDeleteBtn) m_hdrDeleteBtn->setIcon(IconProvider::icon(QStringLiteral("trash"), ic, 14));
}

void MainWindow::applyShortcuts() {
    for (auto it = m_actions.constBegin(); it != m_actions.constEnd(); ++it) {
        it.value()->setShortcut(m_keymap.keySequenceFor(it.key()));
    }
}

void MainWindow::restoreWindowLayout() {
    QSettings qs(QStringLiteral("JotLite"), QStringLiteral("JotLiteNative"));
    if (qs.contains(QStringLiteral("geometry"))) {
        restoreGeometry(qs.value(QStringLiteral("geometry")).toByteArray());
    }
    if (qs.contains(QStringLiteral("mainSplitter"))) {
        m_mainSplitter->restoreState(qs.value(QStringLiteral("mainSplitter")).toByteArray());
    }
    if (qs.contains(QStringLiteral("noteSortField"))) {
        m_sortField = qs.value(QStringLiteral("noteSortField"), m_sortField).toString();
        m_sortAsc = qs.value(QStringLiteral("noteSortAsc"), m_sortAsc).toBool();
        m_noteList->setSortState(m_sortField, m_sortAsc);
        if (m_noteSortUpdatedAct) m_noteSortUpdatedAct->setChecked(m_sortField == QStringLiteral("updated_at"));
        if (m_noteSortCreatedAct) m_noteSortCreatedAct->setChecked(m_sortField == QStringLiteral("created_at"));
        if (m_noteSortTitleAct) m_noteSortTitleAct->setChecked(m_sortField == QStringLiteral("title"));
        if (m_noteSortReverseAct) m_noteSortReverseAct->setChecked(!m_sortAsc);
    }
    m_folderSortField = qs.value(QStringLiteral("folderSortField"), QStringLiteral("title")).toString();
    m_folderSortReverse = qs.value(QStringLiteral("folderSortReverse"), false).toBool();
    m_sidebar->setFolderSort(m_folderSortField, m_folderSortReverse);
    if (m_folderSortTitleAct) m_folderSortTitleAct->setChecked(m_folderSortField == QStringLiteral("title"));
    if (m_folderSortModAct) m_folderSortModAct->setChecked(m_folderSortField == QStringLiteral("last_note_updated_time"));
    if (m_folderSortReverseAct) m_folderSortReverseAct->setChecked(m_folderSortReverse);
}

void MainWindow::saveWindowLayout() {
    QSettings qs(QStringLiteral("JotLite"), QStringLiteral("JotLiteNative"));
    qs.setValue(QStringLiteral("geometry"), saveGeometry());
    qs.setValue(QStringLiteral("mainSplitter"), m_mainSplitter->saveState());
    qs.setValue(QStringLiteral("noteSortField"), m_sortField);
    qs.setValue(QStringLiteral("noteSortAsc"), m_sortAsc);
    qs.setValue(QStringLiteral("folderSortField"), m_folderSortField);
    qs.setValue(QStringLiteral("folderSortReverse"), m_folderSortReverse);
}

void MainWindow::refreshAll(bool keepSelection) {
    const JotResult fRes = m_client->call(QStringLiteral("list_folders"));
    if (fRes.ok) {
        m_folders = fRes.value.toArray();
        m_sidebar->setFolders(m_folders);
    }
    const JotResult tRes = m_client->call(QStringLiteral("list_tags"));
    if (tRes.ok) {
        m_tags = tRes.value.toArray();
        m_sidebar->setTags(m_tags);
        QStringList tagNames;
        for (const QJsonValue &v : m_tags) {
            tagNames.append(v.toObject().value(QStringLiteral("title")).toString());
        }
        m_tagStatusBar->setAllTagSuggestions(tagNames);
    }

    int allCount = 0;
    for (const QJsonValue &v : m_folders) {
        allCount += v.toObject().value(QStringLiteral("note_count")).toInt();
    }
    const int openTodos = m_client->call(QStringLiteral("open_todo_count")).value.toInt();
    const int conflicts = m_client->call(QStringLiteral("conflict_count")).value.toInt();
    const int trash = m_client->call(QStringLiteral("trash_count")).value.toInt();
    m_sidebar->setCounts(allCount, openTodos, conflicts, trash);

    const QString prevId = keepSelection ? m_activeNoteId : QString();
    loadCurrentNoteList();
    if (!prevId.isEmpty()) {
        m_noteList->setSelectedNoteId(prevId);
    }
}

void MainWindow::loadCurrentNoteList() {
    if (!m_searchQuery.isEmpty()) {
        const JotResult r = m_client->call(QStringLiteral("search"), {{QStringLiteral("query"), m_searchQuery}});
        if (r.ok) m_noteList->setNotes(r.value.toArray(), false, true);
        return;
    }

    QString sortKey = QStringLiteral("updated_desc");
    if (m_sortField == QStringLiteral("updated_at")) {
        sortKey = m_sortAsc ? QStringLiteral("updated_asc") : QStringLiteral("updated_desc");
    } else if (m_sortField == QStringLiteral("created_at")) {
        sortKey = m_sortAsc ? QStringLiteral("created_asc") : QStringLiteral("created_desc");
    } else if (m_sortField == QStringLiteral("title")) {
        sortKey = m_sortAsc ? QStringLiteral("title_asc") : QStringLiteral("title_desc");
    }

    JotResult r;
    bool isTrash = false;
    switch (m_filter.kind) {
    case SidebarFilter::All:
        r = m_client->call(QStringLiteral("list_notes"), {{QStringLiteral("sort"), sortKey}});
        break;
    case SidebarFilter::Todos:
        r = m_client->call(QStringLiteral("list_todos"), {{QStringLiteral("include_completed"), true}, {QStringLiteral("sort"), sortKey}});
        break;
    case SidebarFilter::Folder:
        r = m_client->call(QStringLiteral("list_notes"), {{QStringLiteral("folder_id"), m_filter.id}, {QStringLiteral("sort"), sortKey}});
        break;
    case SidebarFilter::Tag:
        r = m_client->call(QStringLiteral("list_notes_by_tag"), {{QStringLiteral("tag_id"), m_filter.id}, {QStringLiteral("sort"), sortKey}});
        break;
    case SidebarFilter::Conflicts:
        r = m_client->call(QStringLiteral("list_conflict_notes"));
        break;
    case SidebarFilter::Trash:
        isTrash = true;
        r = m_client->call(QStringLiteral("list_trashed_notes"));
        break;
    }

    if (r.ok) {
        const QJsonArray arr = r.value.toArray();
        m_noteList->setNotes(arr, isTrash, false);
        if (m_activeNoteId.isEmpty() && !arr.isEmpty() && !isTrash) {
            const QString firstId = m_noteList->firstNoteId();
            if (!firstId.isEmpty()) selectNote(firstId, false);
        } else if (!m_activeNoteId.isEmpty()) {
            m_noteList->setSelectedNoteId(m_activeNoteId);
        }
    }
}

void MainWindow::selectNote(const QString &noteId, bool recordHistory) {
    if (noteId.isEmpty() || noteId == m_activeNoteId) {
        return;
    }
    flushPendingSave();

    const JotResult r = m_client->call(QStringLiteral("get_note"), {{QStringLiteral("id"), noteId}});
    if (!r.ok || r.value.isNull()) {
        return;
    }

    m_loadingNote = true;
    m_activeNote = r.value.toObject();
    m_activeNoteId = noteId;
    m_currentMarkdown = m_activeNote.value(QStringLiteral("body")).toString();
    m_dirty = false;

    const bool isTodo = m_activeNote.value(QStringLiteral("is_todo")).toBool();
    const bool completed = m_activeNote.value(QStringLiteral("todo_completed")).toInteger() > 0;
    m_headerTodoCheck->setVisible(isTodo);
    m_headerTodoCheck->setChecked(completed);

    m_titleEdit->setText(m_activeNote.value(QStringLiteral("title")).toString());
    m_updatedLabel->setText(DateFormatter::formatDateTime(
        m_activeNote.value(QStringLiteral("updated_time")).toInteger(),
        m_settings.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD")),
        m_settings.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm"))
    ));
    m_conflictBanner->setVisible(m_activeNote.value(QStringLiteral("is_conflict")).toBool());

    m_codeEditor->setMarkdownQuietly(m_currentMarkdown);
    if (m_layout == LayoutWysiwyg) {
        m_wysiwyg->loadFromMarkdown(m_currentMarkdown);
    } else {
        updatePreviewNow(true);
    }

    m_tagStatusBar->setTextStats(m_currentMarkdown);
    m_tagStatusBar->setSaveState(L("已保存", "Saved"));

    const JotResult nt = m_client->call(QStringLiteral("get_note_tags"), {{QStringLiteral("note_id"), noteId}});
    if (nt.ok) m_tagStatusBar->setNoteTags(nt.value.toArray());

    const bool isExt = m_externalEditingIds.contains(noteId);
    m_toolbar->setExternalEditingActive(isExt);
    m_tagStatusBar->setExternalEditing(isExt);

    if (recordHistory) {
        if (m_navIndex >= 0 && m_navIndex < m_navHistory.size() - 1) {
            m_navHistory = m_navHistory.mid(0, m_navIndex + 1);
        }
        if (m_navHistory.isEmpty() || m_navHistory.last() != noteId) {
            m_navHistory.append(noteId);
            m_navIndex = m_navHistory.size() - 1;
        }
    }
    m_toolbar->setHistoryEnabled(m_navIndex > 0, m_navIndex >= 0 && m_navIndex < m_navHistory.size() - 1);
    m_noteList->setSelectedNoteId(noteId);
    m_loadingNote = false;
}

void MainWindow::goHistory(int delta) {
    const int target = m_navIndex + delta;
    if (target < 0 || target >= m_navHistory.size()) return;
    m_navIndex = target;
    selectNote(m_navHistory.at(target), false);
}

void MainWindow::clearEditor() {
    m_loadingNote = true;
    m_activeNote = QJsonObject();
    m_activeNoteId.clear();
    m_currentMarkdown.clear();
    m_dirty = false;
    m_headerTodoCheck->setVisible(false);
    m_conflictBanner->setVisible(false);
    m_titleEdit->clear();
    m_updatedLabel->clear();
    m_codeEditor->setMarkdownQuietly({});
    m_preview->setRenderedHtml({});
    m_wysiwyg->loadFromMarkdown({});
    m_tagStatusBar->setNoteTags({});
    m_tagStatusBar->setTextStats({});
    m_loadingNote = false;
}

void MainWindow::scheduleSave() {
    m_dirty = true;
    m_tagStatusBar->setSaveState(L("保存中…", "Saving…"));
    m_saveTimer->start();
}

void MainWindow::flushPendingSave() {
    m_saveTimer->stop();
    if (!m_dirty || m_activeNoteId.isEmpty()) return;
    if (m_layout == LayoutWysiwyg && m_wysiwyg->hasUnsavedEdits()) {
        m_currentMarkdown = m_wysiwyg->exportMarkdown();
    }
    const JotResult r = m_client->call(QStringLiteral("save_note"), {
        {QStringLiteral("id"), m_activeNoteId},
        {QStringLiteral("title"), m_titleEdit->text()},
        {QStringLiteral("body"), m_currentMarkdown},
    });
    if (r.ok) {
        m_activeNote = r.value.toObject();
        m_dirty = false;
        m_tagStatusBar->setSaveState(L("已保存", "Saved"));
        loadCurrentNoteList();
    } else {
        m_tagStatusBar->setSaveState(L("保存失败", "Save error"));
    }
}

void MainWindow::updatePreviewNow(bool resetScroll) {
    if (m_layout == LayoutEditOnly || m_layout == LayoutWysiwyg) return;
    const JotResult r = m_client->call(QStringLiteral("render_markdown_cmd"), {{QStringLiteral("markdown"), m_currentMarkdown}});
    if (r.ok) {
        m_preview->setRenderedHtml(r.value.toObject().value(QStringLiteral("html")).toString(), resetScroll);
    }
}

void MainWindow::setEditorLayout(EditorLayout layout) {
    if (m_layout == LayoutWysiwyg && layout != LayoutWysiwyg && !m_activeNoteId.isEmpty() && m_wysiwyg->hasUnsavedEdits()) {
        m_currentMarkdown = m_wysiwyg->exportMarkdown();
        m_codeEditor->setMarkdownQuietly(m_currentMarkdown);
    }
    m_layout = layout;

    if (layout == LayoutWysiwyg) {
        m_editorStack->setCurrentIndex(1);
        m_wysiwyg->loadFromMarkdown(m_currentMarkdown);
        m_toolbar->setWysiwygMode(true);
    } else {
        m_editorStack->setCurrentIndex(0);
        m_codeEditor->setVisible(layout != LayoutPreviewOnly);
        m_preview->setVisible(layout != LayoutEditOnly);
        m_toolbar->setWysiwygMode(false);
        updatePreviewNow(true);
    }

    if (m_layoutSplitAct) m_layoutSplitAct->setChecked(layout == LayoutSplit);
    if (m_layoutEditAct) m_layoutEditAct->setChecked(layout == LayoutEditOnly);
    if (m_layoutPreviewAct) m_layoutPreviewAct->setChecked(layout == LayoutPreviewOnly);
    if (m_layoutWysiwygAct) m_layoutWysiwygAct->setChecked(layout == LayoutWysiwyg);
    refreshHeaderIcons();
}

void MainWindow::cycleEditorLayout() {
    if (m_layout == LayoutSplit) setEditorLayout(LayoutEditOnly);
    else if (m_layout == LayoutEditOnly) setEditorLayout(LayoutPreviewOnly);
    else setEditorLayout(LayoutSplit);
}

void MainWindow::toggleWysiwyg(bool enable) {
    setEditorLayout(enable ? LayoutWysiwyg : LayoutSplit);
}

void MainWindow::handleFormatAction(const QString &action) {
    const QString dt = DateFormatter::formatNow(
        m_settings.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD")),
        m_settings.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm"))
    );
    if (m_layout == LayoutWysiwyg) {
        m_wysiwyg->applyAction(action, dt);
    } else {
        if (m_layout == LayoutPreviewOnly) setEditorLayout(LayoutSplit);
        m_codeEditor->applyAction(action, dt);
    }
}

void MainWindow::handlePreviewCheckboxToggle(int checkboxIndex) {
    if (m_activeNoteId.isEmpty() || checkboxIndex < 0) return;
    static const QRegularExpression re(QStringLiteral("(^|\\n)(\\s*[-*+]\\s+)\\[([ xX])\\]"));
    int seen = 0;
    auto it = re.globalMatch(m_currentMarkdown);
    while (it.hasNext()) {
        const auto m = it.next();
        if (seen == checkboxIndex) {
            const QString mark = m.captured(3);
            const QChar nextChar = (mark == QStringLiteral(" ")) ? QLatin1Char('x') : QLatin1Char(' ');
            const int charPos = static_cast<int>(m.capturedStart(3));
            m_currentMarkdown.replace(charPos, 1, nextChar);
            m_codeEditor->setMarkdownQuietly(m_currentMarkdown);
            updatePreviewNow();
            scheduleSave();
            return;
        }
        ++seen;
    }
}

void MainWindow::handleInternalLink(const QString &targetId) {
    const JotResult noteRes = m_client->call(QStringLiteral("get_note"), {{QStringLiteral("id"), targetId}});
    if (noteRes.ok && !noteRes.value.isNull()) {
        selectNote(targetId, true);
        return;
    }
    // Otherwise treat as attachment (PDF, audio, video, binary file) -> open with OS default app
    const JotResult openRes = m_client->call(QStringLiteral("open_resource_external"), {{QStringLiteral("id"), targetId}});
    if (!openRes.ok) {
        QMessageBox::warning(this, L("无法打开链接", "Cannot open link"), openRes.error);
    }
}

void MainWindow::handleAttachImage(const QImage &img) {
    if (m_activeNoteId.isEmpty() || img.isNull()) return;
    QImage finalImg = img;
    const QString mode = m_settings.value(QStringLiteral("image_resize_mode")).toString(QStringLiteral("always"));
    if (mode != QStringLiteral("never") && (finalImg.width() > 1920 || finalImg.height() > 1920)) {
        finalImg = finalImg.scaled(1920, 1920, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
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
    if (m_layout == LayoutWysiwyg) {
        m_wysiwyg->insertAttachment(QStringLiteral("pasted-image.png"), rid, true);
    } else {
        m_codeEditor->insertAttachmentMarkdown(QStringLiteral("pasted-image.png"), rid, true);
    }
}

void MainWindow::handleAttachFiles(const QStringList &paths) {
    if (m_activeNoteId.isEmpty()) return;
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

        const JotResult r = m_client->call(QStringLiteral("attach_file_path"), {
            {QStringLiteral("path"), p},
            {QStringLiteral("mime"), mime},
        });
        if (!r.ok) {
            QMessageBox::warning(this, L("附件导入失败", "Attach failed"), r.error);
            continue;
        }
        const QString rid = r.value.toObject().value(QStringLiteral("id")).toString();
        if (m_layout == LayoutWysiwyg) {
            m_wysiwyg->insertAttachment(fi.fileName(), rid, isImg);
        } else {
            m_codeEditor->insertAttachmentMarkdown(fi.fileName(), rid, isImg);
        }
    }
}

void MainWindow::handlePickAttachment() {
    const QStringList files = QFileDialog::getOpenFileNames(this, L("选择附件", "Attach files"));
    if (!files.isEmpty()) handleAttachFiles(files);
}

QString MainWindow::targetFolderForNewItem() const {
    if (m_filter.kind == SidebarFilter::Folder && !m_filter.id.isEmpty()) {
        return m_filter.id;
    }
    if (!m_folders.isEmpty()) {
        return m_folders.first().toObject().value(QStringLiteral("id")).toString();
    }
    return {};
}

void MainWindow::handleNewNote() {
    flushPendingSave();
    QJsonObject p{{QStringLiteral("title"), QString()}, {QStringLiteral("body"), QString()}};
    const QString fid = targetFolderForNewItem();
    if (!fid.isEmpty()) p.insert(QStringLiteral("parent_id"), fid);
    const JotResult r = m_client->call(QStringLiteral("create_note"), p);
    if (r.ok) {
        const QString id = r.value.toObject().value(QStringLiteral("id")).toString();
        refreshAll(false);
        selectNote(id, true);
        m_titleEdit->setFocus();
    }
}

void MainWindow::handleNewTodo() {
    flushPendingSave();
    QJsonObject p{{QStringLiteral("title"), QString()}, {QStringLiteral("body"), QString()}};
    const QString fid = targetFolderForNewItem();
    if (!fid.isEmpty()) p.insert(QStringLiteral("parent_id"), fid);
    const JotResult r = m_client->call(QStringLiteral("create_todo"), p);
    if (r.ok) {
        const QString id = r.value.toObject().value(QStringLiteral("id")).toString();
        refreshAll(false);
        selectNote(id, true);
        m_titleEdit->setFocus();
    }
}

void MainWindow::handleNewFolder(const QString &parentId) {
    bool ok = false;
    const QString name = QInputDialog::getText(this, L("新建笔记本", "New Notebook"), L("笔记本名称:", "Title:"), QLineEdit::Normal, {}, &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    QJsonObject p{{QStringLiteral("title"), name.trimmed()}};
    if (!parentId.isEmpty()) p.insert(QStringLiteral("parent_id"), parentId);
    const JotResult r = m_client->call(QStringLiteral("create_folder"), p);
    if (r.ok) refreshAll(true);
}

void MainWindow::handleRenameFolder(const QString &folderId, const QString &currentTitle) {
    bool ok = false;
    const QString name = QInputDialog::getText(this, L("重命名笔记本", "Rename Notebook"), L("新名称:", "New title:"), QLineEdit::Normal, currentTitle, &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    const JotResult r = m_client->call(QStringLiteral("update_folder"), {{QStringLiteral("id"), folderId}, {QStringLiteral("title"), name.trimmed()}});
    if (r.ok) refreshAll(true);
}

void MainWindow::handleDeleteFolder(const QString &folderId, const QString &title) {
    if (QMessageBox::question(this, L("删除笔记本", "Delete Notebook"),
                              L("确定将笔记本「", "Move notebook \"") + title + L("」及其中的笔记移入回收站？", "\" to trash?")) != QMessageBox::Yes) {
        return;
    }
    const JotResult r = m_client->call(QStringLiteral("trash_folder"), {{QStringLiteral("id"), folderId}});
    if (r.ok) {
        if (m_filter.kind == SidebarFilter::Folder && m_filter.id == folderId) {
            m_filter = {SidebarFilter::All, {}, {}};
            m_sidebar->setActiveFilter(m_filter);
        }
        refreshAll(false);
    }
}

void MainWindow::handleRenameTag(const QString &tagId, const QString &currentTitle) {
    bool ok = false;
    const QString name = QInputDialog::getText(this, L("重命名标签", "Rename Tag"), L("新标签名:", "New name:"), QLineEdit::Normal, currentTitle, &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    const JotResult r = m_client->call(QStringLiteral("rename_tag"), {{QStringLiteral("id"), tagId}, {QStringLiteral("title"), name.trimmed()}});
    if (r.ok) refreshAll(true);
}

void MainWindow::handleDeleteTag(const QString &tagId, const QString &title) {
    if (QMessageBox::question(this, L("删除标签", "Delete Tag"), L("确定删除标签 #", "Delete tag #") + title + QStringLiteral("?")) != QMessageBox::Yes) {
        return;
    }
    const JotResult r = m_client->call(QStringLiteral("delete_tag"), {{QStringLiteral("id"), tagId}});
    if (r.ok) refreshAll(true);
}

void MainWindow::handleToggleTodo(const QString &noteId) {
    const JotResult r = m_client->call(QStringLiteral("toggle_todo_completed"), {{QStringLiteral("id"), noteId}});
    if (r.ok) {
        if (noteId == m_activeNoteId) {
            m_activeNote = r.value.toObject();
            m_headerTodoCheck->setChecked(m_activeNote.value(QStringLiteral("todo_completed")).toInteger() > 0);
        }
        refreshAll(true);
    }
}

void MainWindow::handleTrashNote(const QString &noteId) {
    const JotResult r = m_client->call(QStringLiteral("trash_note"), {{QStringLiteral("id"), noteId}});
    if (r.ok) {
        if (noteId == m_activeNoteId) clearEditor();
        refreshAll(false);
    }
}

void MainWindow::handleRestoreNote(const QString &noteId) {
    const JotResult r = m_client->call(QStringLiteral("restore_note"), {{QStringLiteral("id"), noteId}});
    if (r.ok) refreshAll(true);
}

void MainWindow::handlePurgeNote(const QString &noteId) {
    if (QMessageBox::warning(this, L("彻底删除", "Permanently Delete"),
                             L("彻底删除后无法恢复，确定继续？", "Permanently delete this note?"),
                             QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    const JotResult r = m_client->call(QStringLiteral("purge_note"), {{QStringLiteral("id"), noteId}});
    if (r.ok) {
        if (noteId == m_activeNoteId) clearEditor();
        refreshAll(false);
    }
}

void MainWindow::handleEmptyTrash() {
    if (QMessageBox::warning(this, L("清空回收站", "Empty Trash"),
                             L("将永久删除回收站内全部笔记，确定继续？", "Permanently delete all notes in trash?"),
                             QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    const JotResult r = m_client->call(QStringLiteral("empty_trash"));
    if (r.ok) {
        clearEditor();
        refreshAll(false);
    }
}

void MainWindow::handleResolveActiveConflict() {
    if (m_activeNoteId.isEmpty()) return;
    const JotResult r = m_client->call(QStringLiteral("resolve_conflict"), {{QStringLiteral("id"), m_activeNoteId}});
    if (r.ok) {
        m_conflictBanner->setVisible(false);
        refreshAll(true);
    }
}

void MainWindow::handleNoteContextMenu(const QString &noteId, const QPoint &globalPos) {
    QMenu menu(this);
    if (m_filter.kind == SidebarFilter::Trash) {
        menu.addAction(L("恢复笔记", "Restore"), [this, noteId]() { handleRestoreNote(noteId); });
        menu.addAction(L("彻底删除", "Delete permanently"), [this, noteId]() { handlePurgeNote(noteId); });
        menu.exec(globalPos);
        return;
    }
    selectNote(noteId, true);
    menu.addAction(L("切换待办完成状态", "Toggle To-Do"), [this, noteId]() { handleToggleTodo(noteId); });
    menu.addAction(L("复制 Markdown 内部链接", "Copy Markdown link"), [this, noteId]() {
        handleCopyMarkdownLink(noteId, m_titleEdit->text());
    });
    menu.addAction(L("在外部编辑器中打开", "Open in external editor"), [this]() { handleToggleExternalEditor(); });
    menu.addAction(L("笔记历史版本", "History"), [this]() { handleOpenHistory(); });
    menu.addAction(L("公开分享", "Share"), [this]() { handleOpenShare(); });
    menu.addAction(L("笔记属性", "Properties"), [this]() { handleOpenProperties(); });
    menu.addAction(L("导出为 Markdown…", "Export Markdown…"), [this, noteId]() { handleExportNote("md", noteId); });
    menu.addSeparator();
    menu.addAction(L("移至回收站", "Move to trash"), [this, noteId]() { handleTrashNote(noteId); });
    menu.exec(globalPos);
}

void MainWindow::handleCopyMarkdownLink(const QString &noteId, const QString &title) {
    const QString safe = title.trimmed().isEmpty() ? L("无标题", "Untitled") : title.trimmed();
    QApplication::clipboard()->setText(QStringLiteral("[%1](:/%2)").arg(safe, noteId));
    m_tagStatusBar->setSaveState(L("已复制内部链接", "Link copied"));
}

void MainWindow::handleToggleExternalEditor() {
    if (m_activeNoteId.isEmpty()) return;
    flushPendingSave();
    if (m_externalEditingIds.contains(m_activeNoteId)) {
        m_client->call(QStringLiteral("stop_external_editor"), {{QStringLiteral("note_id"), m_activeNoteId}});
        m_externalEditingIds.removeAll(m_activeNoteId);
        m_toolbar->setExternalEditingActive(false);
        m_tagStatusBar->setExternalEditing(false);
    } else {
        const JotResult r = m_client->call(QStringLiteral("open_in_external_editor"), {{QStringLiteral("note_id"), m_activeNoteId}});
        if (!r.ok) {
            QMessageBox::warning(this, L("外部编辑器", "External Editor"), r.error);
        } else {
            m_externalEditingIds.append(m_activeNoteId);
            m_toolbar->setExternalEditingActive(true);
            m_tagStatusBar->setExternalEditing(true);
        }
    }
}

void MainWindow::handleImport(const QString &format) {
    const bool isDir = (format == "raw" || format == "md_dir" || format == "md_fm_dir" ||
                        format == "obsidian" || format == "html_dir" || format == "txt_dir");
    QString path;
    if (isDir) {
        path = QFileDialog::getExistingDirectory(this, L("选择导入目录", "Select directory to import"));
    } else {
        QString filter = L("所有文件 (*.*)", "All files (*.*)");
        if (format == "jex") filter = QStringLiteral("Joplin JEX (*.jex)");
        else if (format == "joplin_db") filter = QStringLiteral("Joplin SQLite (database.sqlite *.sqlite)");
        else if (format.startsWith("md")) filter = QStringLiteral("Markdown (*.md *.markdown)");
        else if (format.startsWith("enex")) filter = QStringLiteral("Evernote (*.enex)");
        else if (format == "html_file") filter = QStringLiteral("HTML (*.html *.htm)");
        else if (format == "txt_file") filter = QStringLiteral("Text (*.txt)");
        path = QFileDialog::getOpenFileName(this, L("选择导入文件", "Select file to import"), {}, filter);
    }
    if (path.isEmpty()) return;

    QString method;
    QJsonObject params{{QStringLiteral("path"), path}};
    const QString fid = (m_filter.kind == SidebarFilter::Folder) ? m_filter.id : QString();
    if (!fid.isEmpty()) params.insert(QStringLiteral("folder_id"), fid);

    if (format == "jex") method = QStringLiteral("import_jex_cmd");
    else if (format == "raw") method = QStringLiteral("import_raw_dir_cmd");
    else if (format == "joplin_db") method = QStringLiteral("import_joplin_db_cmd");
    else if (format == "md_file" || format == "md_dir") method = QStringLiteral("import_markdown_cmd");
    else if (format == "md_fm_file" || format == "md_fm_dir") method = QStringLiteral("import_markdown_frontmatter_cmd");
    else if (format == "obsidian") method = QStringLiteral("import_obsidian_vault_cmd");
    else if (format == "enex_md") { method = QStringLiteral("import_enex_cmd"); params.insert(QStringLiteral("as_html"), false); }
    else if (format == "enex_html") { method = QStringLiteral("import_enex_cmd"); params.insert(QStringLiteral("as_html"), true); }
    else if (format == "html_file" || format == "html_dir") method = QStringLiteral("import_html_cmd");
    else if (format == "txt_file" || format == "txt_dir") method = QStringLiteral("import_txt_cmd");
    else return;

    m_client->callAsync(method, params, [this](const JotResult &r) {
        if (!r.ok) {
            QMessageBox::warning(this, L("导入失败", "Import failed"), r.error);
        } else {
            const QJsonObject rep = r.value.toObject();
            QMessageBox::information(
                this,
                L("导入完成", "Import completed"),
                L("已导入笔记本: %1，笔记: %2，附件: %3", "Imported folders: %1, notes: %2, attachments: %3")
                    .arg(rep.value(QStringLiteral("folders")).toInt())
                    .arg(rep.value(QStringLiteral("notes")).toInt())
                    .arg(rep.value(QStringLiteral("resources")).toInt())
            );
            refreshAll(true);
        }
    });
}

void MainWindow::handleExportAll(const QString &format, const QString &folderId) {
    flushPendingSave();
    QJsonObject params;
    if (!folderId.isEmpty()) params.insert(QStringLiteral("folder_id"), folderId);

    QString method;
    if (format == "jex") {
        const QString dest = QFileDialog::getSaveFileName(this, L("导出 JEX", "Export JEX"), QStringLiteral("jotlite-export.jex"), QStringLiteral("Joplin JEX (*.jex)"));
        if (dest.isEmpty()) return;
        params.insert(QStringLiteral("dest_file"), dest);
        method = QStringLiteral("export_jex_cmd");
    } else {
        const QString dir = QFileDialog::getExistingDirectory(this, L("选择导出目录", "Select export directory"));
        if (dir.isEmpty()) return;
        params.insert(QStringLiteral("output_dir"), dir);
        if (format == "raw") method = QStringLiteral("export_raw_dir_cmd");
        else if (format == "md") method = QStringLiteral("export_all_md_cmd");
        else if (format == "md_fm") method = QStringLiteral("export_all_md_frontmatter_cmd");
        else if (format == "html_dir") method = QStringLiteral("export_html_dir_cmd");
        else return;
    }

    m_client->callAsync(method, params, [this](const JotResult &r) {
        if (!r.ok) QMessageBox::warning(this, L("导出失败", "Export failed"), r.error);
        else QMessageBox::information(this, L("导出完成", "Export completed"),
                                      L("已导出笔记: %1", "Exported notes: %1").arg(r.value.toObject().value(QStringLiteral("notes")).toInt()));
    });
}

void MainWindow::handleExportNote(const QString &format, const QString &noteId) {
    const QString nid = noteId.isEmpty() ? m_activeNoteId : noteId;
    if (nid.isEmpty()) return;
    flushPendingSave();

    QJsonObject params{{QStringLiteral("note_id"), nid}};
    QString method;
    if (format == "html_file") {
        const QString dest = QFileDialog::getSaveFileName(this, L("导出 HTML", "Export HTML"), m_titleEdit->text() + QStringLiteral(".html"), QStringLiteral("HTML (*.html)"));
        if (dest.isEmpty()) return;
        params.insert(QStringLiteral("dest_file"), dest);
        method = QStringLiteral("export_html_file_cmd");
    } else if (format == "jex") {
        const QString dest = QFileDialog::getSaveFileName(this, L("导出 JEX", "Export JEX"), m_titleEdit->text() + QStringLiteral(".jex"), QStringLiteral("Joplin JEX (*.jex)"));
        if (dest.isEmpty()) return;
        params.insert(QStringLiteral("dest_file"), dest);
        method = QStringLiteral("export_jex_cmd");
    } else {
        const QString dir = QFileDialog::getExistingDirectory(this, L("选择导出目录", "Select export directory"));
        if (dir.isEmpty()) return;
        params.insert(QStringLiteral("output_dir"), dir);
        method = (format == "md_fm") ? QStringLiteral("export_note_md_frontmatter_cmd")
                                     : QStringLiteral("export_note_md_cmd");
    }

    m_client->callAsync(method, params, [this](const JotResult &r) {
        if (!r.ok) QMessageBox::warning(this, L("导出失败", "Export failed"), r.error);
        else QMessageBox::information(this, L("导出完成", "Export completed"), L("笔记导出成功", "Note exported."));
    });
}

void MainWindow::handlePrintPdf(bool toPdfFile) {
    if (m_activeNoteId.isEmpty()) return;
    flushPendingSave();
    updatePreviewNow();

    QPrinter printer(QPrinter::HighResolution);
    const QString sz = m_settings.value(QStringLiteral("pdf_page_size")).toString(QStringLiteral("A4"));
    if (sz == QStringLiteral("Letter")) printer.setPageSize(QPageSize(QPageSize::Letter));
    else if (sz == QStringLiteral("Legal")) printer.setPageSize(QPageSize(QPageSize::Legal));
    else if (sz == QStringLiteral("A5")) printer.setPageSize(QPageSize(QPageSize::A5));
    else printer.setPageSize(QPageSize(QPageSize::A4));

    if (toPdfFile) {
        const QString dest = QFileDialog::getSaveFileName(
            this, L("导出 PDF", "Export PDF"), m_titleEdit->text() + QStringLiteral(".pdf"), QStringLiteral("PDF (*.pdf)")
        );
        if (dest.isEmpty()) return;
        printer.setOutputFormat(QPrinter::PdfFormat);
        printer.setOutputFileName(dest);
    } else {
        QPrintDialog dlg(&printer, this);
        if (dlg.exec() != QDialog::Accepted) return;
    }

    if (m_layout == LayoutWysiwyg) {
        m_wysiwyg->document()->print(&printer);
    } else {
        m_preview->document()->print(&printer);
    }
}

void MainWindow::handleSyncNow() {
    flushPendingSave();
    m_sidebar->setSyncStatus(L("同步中…", "Syncing…"), {}, true);
    m_client->callAsync(QStringLiteral("sync_now"), {}, [this](const JotResult &r) {
        if (!r.ok) {
            m_sidebar->setSyncStatus(L("同步失败", "Sync failed"), r.error, false);
            QMessageBox::warning(this, L("同步失败", "Sync failed"), r.error);
        } else {
            const QJsonObject rep = r.value.toObject();
            m_sidebar->setSyncStatus(
                L("已同步", "Synced"),
                QStringLiteral("↑%1  ↓%2").arg(rep.value(QStringLiteral("pushed")).toInt())
                                          .arg(rep.value(QStringLiteral("pulled")).toInt()),
                false
            );
            refreshAll(true);
        }
    });
}

void MainWindow::refreshE2eeBanner() {
    const JotResult r = m_client->call(QStringLiteral("e2ee_status"));
    if (!r.ok) return;
    const QJsonObject o = r.value.toObject();
    m_e2eeBanner->setVisible(o.value(QStringLiteral("enabled")).toBool() && !o.value(QStringLiteral("unlocked")).toBool());
}

void MainWindow::handleOpenSettings() {
    flushPendingSave();
    const JotResult latest = m_client->call(QStringLiteral("get_settings"));
    SettingsDialog dlg(m_client, latest.ok ? latest.value.toObject() : m_settings, this);
    connect(&dlg, &SettingsDialog::settingsApplied, this, [this](const QJsonObject &s) {
        applySettings(s);
        updatePreviewNow();
        refreshE2eeBanner();
    });
    dlg.exec();
}

void MainWindow::handleOpenAttachments() {
    AttachmentsDialog dlg(m_client, this);
    dlg.exec();
}

void MainWindow::handleOpenSyncStatus() {
    SyncStatusDialog dlg(m_client, this);
    dlg.exec();
    refreshAll(true);
}

void MainWindow::handleOpenHistory() {
    if (m_activeNoteId.isEmpty()) return;
    flushPendingSave();
    HistoryDialog dlg(m_client, m_activeNoteId, this);
    connect(&dlg, &HistoryDialog::revisionRestored, this, [this]() {
        const QString id = m_activeNoteId;
        m_activeNoteId.clear();
        selectNote(id, false);
        loadCurrentNoteList();
    });
    dlg.exec();
}

void MainWindow::handleOpenShare() {
    if (m_activeNoteId.isEmpty()) return;
    flushPendingSave();
    ShareDialog dlg(m_client, m_activeNoteId, m_titleEdit->text(), this);
    dlg.exec();
}

void MainWindow::handleOpenProperties() {
    if (m_activeNoteId.isEmpty()) return;
    flushPendingSave();
    NotePropertiesDialog dlg(
        m_activeNote,
        m_folders,
        m_settings.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD")),
        m_settings.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm")),
        this
    );
    if (dlg.exec() == QDialog::Accepted) {
        const JotResult r = m_client->call(QStringLiteral("save_note"), {
            {QStringLiteral("id"), m_activeNoteId},
            {QStringLiteral("parent_id"), dlg.selectedFolderId()},
            {QStringLiteral("is_todo"), dlg.isTodoChecked()},
        });
        if (r.ok) {
            m_activeNote = r.value.toObject();
            m_headerTodoCheck->setVisible(dlg.isTodoChecked());
            refreshAll(true);
        }
    }
}
