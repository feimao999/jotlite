#include "MainWindow.h"

#include <QAbstractTextDocumentLayout>
#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPageSize>
#include <QPainter>
#include <QPixmapCache>
#include <QPlainTextEdit>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QTextBlock>
#include <QTextFrame>
#include <QTextTable>
#include <QTextTableCell>
#include <QToolButton>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#include <malloc.h>
#include <windows.h>
#endif

#include "core/DateFormatter.h"
#include "core/I18n.h"
#include "core/IconProvider.h"
#include "core/JoplinSort.h"
#include "core/JotClient.h"
#include "dialogs/AttachmentsDialog.h"
#include "dialogs/GotoAnythingDialog.h"
#include "dialogs/HistoryDialog.h"
#include "dialogs/InfoDialog.h"
#include "dialogs/NotePropertiesDialog.h"
#include "dialogs/NoteWindow.h"
#include "dialogs/SettingsDialog.h"
#include "dialogs/ShareDialog.h"
#include "dialogs/SyncStatusDialog.h"
#include "platform/CrashLogger.h"
#include "platform/TrayAndHotkey.h"
#include "widgets/EditorToolbar.h"
#include "widgets/FindReplaceBar.h"
#include "widgets/JotTextDocument.h"
#include "widgets/MarkdownCodeEditor.h"
#include "widgets/MarkdownHighlighter.h"
#include "widgets/MarkdownPreview.h"
#include "widgets/NoteListWidget.h"
#include "widgets/OutlineBacklinksPanel.h"
#include "widgets/TagStatusBar.h"
#include "widgets/WysiwygEditor.h"

MainWindow::MainWindow(JotClient *client, QWidget *parent)
    : QMainWindow(parent), m_client(client) {
    setWindowTitle(QStringLiteral("JotLite"));
    resize(1220, 780);
    setMinimumSize(640, 460);

    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(900);
    connect(m_saveTimer, &QTimer::timeout, this, &MainWindow::flushPendingSave);

    m_previewTimer = new QTimer(this);
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(120);
    connect(m_previewTimer, &QTimer::timeout, this, [this]() { updatePreviewNow(false); });

    m_searchTimer = new QTimer(this);
    m_searchTimer->setSingleShot(true);
    m_searchTimer->setInterval(180);
    connect(m_searchTimer, &QTimer::timeout, this, [this]() { loadCurrentNoteList(); });

    m_alarmTimer = new QTimer(this);
    m_alarmTimer->setInterval(30000);
    connect(m_alarmTimer, &QTimer::timeout, this, &MainWindow::checkDueTodoAlarms);
    m_alarmTimer->start();

    m_memTrimTimer = new QTimer(this);
    m_memTrimTimer->setSingleShot(true);
    m_memTrimTimer->setInterval(45000);
    connect(m_memTrimTimer, &QTimer::timeout, this, [this]() { trimMemory(false); });

    // Load initial settings before building UI
    const JotResult sRes = m_client->call(QStringLiteral("get_settings"));
    if (sRes.ok) {
        m_settings = sRes.value.toObject();
    }
    const QString initLocale = m_settings.contains(QStringLiteral("locale"))
        ? m_settings.value(QStringLiteral("locale")).toString(QStringLiteral("zh-CN"))
        : m_settings.value(QStringLiteral("language")).toString(QStringLiteral("zh-CN"));
    I18n::instance().setLocale(initLocale);

    buildUi();
    buildMenus();

    m_tray = new TrayAndHotkey(this, this);
    connect(m_tray, &TrayAndHotkey::newNoteRequested, this, &MainWindow::handleNewNote);
    connect(m_tray, &TrayAndHotkey::syncNowRequested, this, &MainWindow::handleSyncNow);
    connect(m_tray, &TrayAndHotkey::notificationClicked, this, [this]() {
        if (!m_lastNotifiedAlarmNoteId.isEmpty()) {
            selectNote(m_lastNotifiedAlarmNoteId, true);
        }
    });
    connect(m_tray, &TrayAndHotkey::quitRequested, this, [this]() {
        m_forceQuit = true;
        flushPendingSave();
        close();
        qApp->quit();
    });

    // Runtime events from Rust background sync / Clipper / External editor
    connect(m_client, &JotClient::syncProgress, this, [this](const QJsonObject &p) {
        const QString stage = p.value(QStringLiteral("stage")).toString();
        if (stage == QStringLiteral("started")) {
            m_sidebar->setSyncStatus(L("同步中…", "Syncing…"), L("正在连接服务器…", "Connecting…"), true);
        } else if (stage == QStringLiteral("pushing")) {
            const int done = p.value(QStringLiteral("done")).toInt();
            const int total = p.value(QStringLiteral("total")).toInt();
            m_sidebar->setSyncStatus(
                L("同步中：上传", "Syncing: pushing"),
                total > 0 ? QStringLiteral("↑ %1 / %2").arg(done).arg(total) : QString(),
                true
            );
        } else if (stage == QStringLiteral("pulling")) {
            const int fetched = p.value(QStringLiteral("fetched")).toInt();
            const int bDone = p.value(QStringLiteral("blobs_done")).toInt();
            const int bTot = p.value(QStringLiteral("blobs_total")).toInt();
            QString detail = L("↓ 已拉取 %1 条", "↓ %1 items").arg(fetched);
            if (bTot > 0) {
                detail += L(" · 附件 %1/%2", " · att %1/%2").arg(bDone).arg(bTot);
            }
            m_sidebar->setSyncStatus(L("同步中：拉取", "Syncing: pulling"), detail, true);
        } else if (stage == QStringLiteral("completed")) {
            const QJsonObject rep = p.value(QStringLiteral("report")).toObject();
            const int pushed = rep.value(QStringLiteral("pushed")).toInt();
            const int pulled = rep.value(QStringLiteral("pulled")).toInt();
            m_sidebar->setSyncStatus(
                L("同步完成", "Synced"),
                QStringLiteral("↑%1  ↓%2").arg(pushed).arg(pulled),
                false
            );
            refreshAll(true);
        } else if (stage == QStringLiteral("cancelled")) {
            m_sidebar->setSyncStatus(L("同步已取消", "Sync cancelled"), {}, false);
            refreshAll(true);
        } else if (stage == QStringLiteral("failed")) {
            m_sidebar->setSyncStatus(L("同步失败", "Sync failed"), p.value(QStringLiteral("message")).toString(), false);
        }
    });
    connect(m_client, &JotClient::clipperNoteCreated, this, [this](const QJsonObject &note) {
        refreshAll(true);
        const QString id = note.value(QStringLiteral("id")).toString();
        if (!id.isEmpty()) selectNote(id);
    });
    connect(m_client, &JotClient::clipperAuthRequested, this, [this](const QString &authToken) {
        if (m_tray) m_tray->showMainWindow();
        else {
            showNormal();
            raise();
            activateWindow();
        }
        const auto ans = QMessageBox::question(
            this,
            L("Web Clipper 连接授权", "Web Clipper Authorization"),
            L("浏览器扩展 JotLite Web Clipper 正在请求连接到本机 JotLite 客户端。\n\n是否允许授权？",
              "The JotLite Web Clipper browser extension is requesting authorization to connect.\n\nAllow access?"),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::Yes
        );
        m_client->call(QStringLiteral("respond_clipper_auth"), {
            {QStringLiteral("auth_token"), authToken},
            {QStringLiteral("accept"), ans == QMessageBox::Yes},
        });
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
    restoreLastSession();
    QTimer::singleShot(3000, this, &MainWindow::checkDueTodoAlarms);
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
        trimMemory(true);
        event->ignore();
        return;
    }
    // Close any open pop-out NoteWindows cleanly and allow QApplication::exec() to return
    // so main() executes client.close() (flushing WAL & sealing vault_lock if enabled).
    for (auto it = m_noteWindows.begin(); it != m_noteWindows.end(); ++it) {
        if (it.value()) {
            it.value()->close();
        }
    }
    qApp->setQuitOnLastWindowClosed(true);
    QMainWindow::closeEvent(event);
    emit mainWindowClosed();
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_editorTabs && event && event->type() == QEvent::MouseButtonRelease) {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::MiddleButton) {
            const int idx = m_editorTabs->tabAt(me->pos());
            if (idx >= 0) {
                closeNoteTab(idx);
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event && event->type() == QEvent::WindowStateChange && isMinimized()) {
        trimMemory(true);
    }
}

void MainWindow::trimMemory(bool aggressive) {
    JotTextDocument::trimProcessImageCache(aggressive);
    QPixmapCache::clear();
#ifdef Q_OS_WIN
    if (aggressive) {
        _heapmin();
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    }
#endif
}

void MainWindow::buildUi() {
    m_mainSplitter = new QSplitter(Qt::Horizontal, this);
    m_mainSplitter->setHandleWidth(1);
    setCentralWidget(m_mainSplitter);

    // 1. Sidebar
    m_sidebar = new SidebarWidget(m_mainSplitter);
    connect(m_sidebar, &SidebarWidget::filterSelected, this, [this](const SidebarFilter &f) {
        const bool changed = (f.kind != m_filter.kind || f.id != m_filter.id);
        m_filter = f;
        m_sidebar->setActiveFilter(f);
        m_noteList->clearSearch();
        m_searchQuery.clear();
        m_pendingRestoreNoteId.clear();
        loadCurrentNoteList(changed);
        updateHeaderNotebookButton();
        if (changed) saveWindowLayout();
    });
    connect(m_sidebar, &SidebarWidget::createFolderRequested, this, &MainWindow::handleNewFolder);
    connect(m_sidebar, &SidebarWidget::renameFolderRequested, this, &MainWindow::handleRenameFolder);
    connect(m_sidebar, &SidebarWidget::editFolderIconRequested, this, &MainWindow::handleEditFolderIcon);
    connect(m_sidebar, &SidebarWidget::moveFolderRequested, this, &MainWindow::handleMoveFolder);
    connect(m_sidebar, &SidebarWidget::foldersReordered, this, &MainWindow::handleReorderFolders);
    connect(m_sidebar, &SidebarWidget::deleteFolderRequested, this, &MainWindow::handleDeleteFolder);
    connect(m_sidebar, &SidebarWidget::exportFolderRequested, this, [this](const QString &fid, const QString &title, const QString &format) {
        if (format == QStringLiteral("pdf")) {
            const JotResult nr = m_client->call(QStringLiteral("list_notes"), {
                {QStringLiteral("folder_id"), fid},
                {QStringLiteral("sort"), QStringLiteral("title_asc")},
                {QStringLiteral("limit"), 5000},
            });
            if (!nr.ok) return;
            QStringList ids;
            for (const QJsonValue &v : nr.value.toArray()) {
                const QString id = v.toObject().value(QStringLiteral("id")).toString();
                if (!id.isEmpty()) ids.append(id);
            }
            if (ids.isEmpty()) {
                QMessageBox::information(this, L("导出 PDF", "Export PDF"), L("该笔记本下没有可导出的笔记。", "This notebook has no notes to export."));
                return;
            }
            handleExportPdfBatch(ids, title);
        } else {
            handleExportAll(format, fid);
        }
    });
    connect(m_sidebar, &SidebarWidget::renameTagRequested, this, &MainWindow::handleRenameTag);
    connect(m_sidebar, &SidebarWidget::deleteTagRequested, this, &MainWindow::handleDeleteTag);
    connect(m_sidebar, &SidebarWidget::tagCtrlClicked, this, [this](const QString &tagTitle) {
        if (tagTitle.trimmed().isEmpty()) return;
        const QString tok = tagTitle.contains(QLatin1Char(' '))
            ? QStringLiteral("tag:\"%1\"").arg(tagTitle)
            : QStringLiteral("tag:%1").arg(tagTitle);
        if (!m_noteList->isVisible()) m_noteList->setVisible(true);
        m_noteList->insertSearchTemplate(tok);
    });
    connect(m_sidebar, &SidebarWidget::savedSearchSelected, this, [this](const QString &, const QString &query) {
        if (query.trimmed().isEmpty()) return;
        m_filter = {SidebarFilter::All, {}, {}};
        m_sidebar->setActiveFilter(m_filter);
        if (!m_noteList->isVisible()) m_noteList->setVisible(true);
        m_noteList->clearSearch();
        m_noteList->insertSearchTemplate(query);
    });
    connect(m_sidebar, &SidebarWidget::deleteSavedSearchRequested, this, &MainWindow::handleDeleteSavedSearch);
    connect(m_sidebar, &SidebarWidget::notesDroppedOnFolder, this, &MainWindow::handleMoveNotesToFolder);
    connect(m_sidebar, &SidebarWidget::notesDroppedOnTag, this, &MainWindow::handleAddTagToNotes);
    connect(m_sidebar, &SidebarWidget::notesDroppedOnTrash, this, &MainWindow::handleTrashNotes);
    connect(m_sidebar, &SidebarWidget::syncNowRequested, this, &MainWindow::handleSyncNow);
    connect(m_sidebar, &SidebarWidget::cancelSyncRequested, this, &MainWindow::handleCancelSync);
    connect(m_sidebar, &SidebarWidget::openSettingsRequested, this, &MainWindow::handleOpenSettings);
    connect(m_sidebar, &SidebarWidget::folderSortChanged, this, [this](const QString &field, bool reverse) {
        m_folderSortField = field;
        m_folderSortReverse = reverse;
        if (m_folderSortTitleAct) m_folderSortTitleAct->setChecked(field == QStringLiteral("title"));
        if (m_folderSortModAct) m_folderSortModAct->setChecked(field == QStringLiteral("last_note_updated_time"));
        if (m_folderSortOrderAct) m_folderSortOrderAct->setChecked(field == QStringLiteral("order"));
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
    connect(m_noteList, &NoteListWidget::selectionIdsChanged, this, &MainWindow::updateBatchPaneState);
    connect(m_noteList, &NoteListWidget::todoToggled, this, &MainWindow::handleToggleTodo);
    connect(m_noteList, &NoteListWidget::searchChanged, this, [this](const QString &q) {
        m_searchQuery = q.trimmed();
        if (m_searchQuery.isEmpty()) {
            m_searchHighlightTerms.clear();
            applySearchHighlightToEditors(false);
            updateHeaderNotebookButton();
        }
        m_searchTimer->start();
    });
    connect(m_noteList, &NoteListWidget::saveSearchRequested, this, &MainWindow::handleSaveSearch);
    connect(m_noteList, &NoteListWidget::searchHelpRequested, this, [this]() {
        InfoDialog::showSearchHelp(this, [this](const QString &syntax) {
            if (!m_noteList->isVisible()) m_noteList->setVisible(true);
            m_noteList->insertSearchTemplate(syntax);
        });
    });
    connect(m_noteList, &NoteListWidget::sortChanged, this, [this](const QString &field, bool asc) {
        m_sortField = field;
        m_sortAsc = asc;
        if (m_noteSortUpdatedAct) m_noteSortUpdatedAct->setChecked(field == QStringLiteral("updated_at"));
        if (m_noteSortCreatedAct) m_noteSortCreatedAct->setChecked(field == QStringLiteral("created_at"));
        if (m_noteSortTitleAct) m_noteSortTitleAct->setChecked(field == QStringLiteral("title"));
        if (m_noteSortOrderAct) m_noteSortOrderAct->setChecked(field == QStringLiteral("order"));
        if (m_noteSortReverseAct) m_noteSortReverseAct->setChecked(!asc);
        saveWindowLayout();
        loadCurrentNoteList();
    });
    connect(m_noteList, &NoteListWidget::notesReordered, this, &MainWindow::handleReorderNotes);
    connect(m_noteList, &NoteListWidget::emptyTrashRequested, this, &MainWindow::handleEmptyTrash);
    connect(m_noteList, &NoteListWidget::noteContextMenuRequested, this, &MainWindow::handleNoteContextMenu);

    // 3. Right Pane Stack (index 0 = Single Note Editor, index 1 = Multi-Select Batch Action Panel)
    m_rightPaneStack = new QStackedWidget(m_mainSplitter);
    auto *editorPane = new QWidget(m_rightPaneStack);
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
    auto *diffConflictBtn = new QPushButton(L("对比原笔记 (Diff)", "Compare with original"), m_conflictBanner);
    diffConflictBtn->setProperty("primary", true);
    connect(diffConflictBtn, &QPushButton::clicked, this, &MainWindow::handleCompareActiveConflict);
    confLayout->addWidget(diffConflictBtn);
    auto *resolveBtn = new QPushButton(L("保留两篇并移出冲突区", "Keep both & resolve"), m_conflictBanner);
    connect(resolveBtn, &QPushButton::clicked, this, &MainWindow::handleResolveActiveConflict);
    confLayout->addWidget(resolveBtn);
    confLayout->addStretch();
    edLayout->addWidget(m_conflictBanner);

    // Subtle WYSIWYG complex-block notice (shown when note has Math / Mermaid / Callout / Footnote in WYSIWYG mode)
    m_wysiwygNoticeBanner = new QWidget(editorPane);
    m_wysiwygNoticeBanner->setVisible(false);
    m_wysiwygNoticeBanner->setStyleSheet(QStringLiteral("background: rgba(59,130,246,0.10); border-bottom: 1px solid rgba(59,130,246,0.22);"));
    auto *wnLay = new QHBoxLayout(m_wysiwygNoticeBanner);
    wnLay->setContentsMargins(12, 3, 10, 3);
    wnLay->setSpacing(8);
    auto *wnLbl = new QLabel(
        L("提示：当前笔记包含公式 / Mermaid / 提示块 / 脚注，建议在 Markdown 分屏模式下编辑以保留精确语法。",
          "Tip: This note contains Math / Mermaid / Callouts / Footnotes. Use Markdown Split mode to preserve exact syntax."),
        m_wysiwygNoticeBanner
    );
    wnLbl->setStyleSheet(QStringLiteral("font-size: 11.5px;"));
    auto *wnSwitchBtn = new QPushButton(L("切换分屏", "Switch to Split"), m_wysiwygNoticeBanner);
    wnSwitchBtn->setStyleSheet(QStringLiteral("padding: 2px 8px; font-size: 11px;"));
    connect(wnSwitchBtn, &QPushButton::clicked, this, [this]() { setEditorLayout(LayoutSplit); });
    auto *wnCloseBtn = new QToolButton(m_wysiwygNoticeBanner);
    wnCloseBtn->setText(QStringLiteral("×"));
    wnCloseBtn->setAutoRaise(true);
    wnCloseBtn->setFixedSize(20, 20);
    connect(wnCloseBtn, &QToolButton::clicked, this, [this]() {
        m_wysiwygNoticeDismissed = true;
        m_wysiwygNoticeBanner->setVisible(false);
    });
    wnLay->addWidget(wnLbl, 1);
    wnLay->addWidget(wnSwitchBtn);
    wnLay->addWidget(wnCloseBtn);
    edLayout->addWidget(m_wysiwygNoticeBanner);

    // Editor multi-tab bar (auto-shown whenever 2+ notes are open in tabs)
    m_editorTabs = new QTabBar(editorPane);
    m_editorTabs->setObjectName(QStringLiteral("EditorTabBar"));
    m_editorTabs->setTabsClosable(true);
    m_editorTabs->setMovable(true);
    m_editorTabs->setExpanding(false);
    m_editorTabs->setElideMode(Qt::ElideRight);
    m_editorTabs->setUsesScrollButtons(true);
    m_editorTabs->setDrawBase(false);
    m_editorTabs->setFixedHeight(28);
    m_editorTabs->setVisible(false);
    m_editorTabs->setContextMenuPolicy(Qt::CustomContextMenu);
    m_editorTabs->installEventFilter(this);
    connect(m_editorTabs, &QTabBar::currentChanged, this, [this](int idx) {
        if (m_updatingTabs || idx < 0) return;
        const QString nid = m_editorTabs->tabData(idx).toString();
        if (!nid.isEmpty() && nid != m_activeNoteId) {
            selectNote(nid, true);
        }
    });
    connect(m_editorTabs, &QTabBar::tabCloseRequested, this, &MainWindow::closeNoteTab);
    connect(m_editorTabs, &QTabBar::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int idx = m_editorTabs->tabAt(pos);
        if (idx < 0) return;
        const QString nid = m_editorTabs->tabData(idx).toString();
        const bool isPinned = m_pinnedTabIds.contains(nid);
        QMenu menu(this);
        menu.addAction(isPinned ? L("取消固定标签", "Unpin Tab") : L("固定标签", "Pin Tab"), [this, idx, nid, isPinned]() {
            if (isPinned) m_pinnedTabIds.remove(nid);
            else m_pinnedTabIds.insert(nid);
            QString t = m_editorTabs->tabText(idx);
            if (!isPinned && !t.startsWith(QStringLiteral("📌 "))) m_editorTabs->setTabText(idx, QStringLiteral("📌 ") + t);
            else if (isPinned && t.startsWith(QStringLiteral("📌 "))) m_editorTabs->setTabText(idx, t.mid(3));
        });
        menu.addSeparator();
        menu.addAction(L("关闭当前标签", "Close Tab"), [this, idx]() { closeNoteTab(idx); });
        menu.addAction(L("关闭其他标签", "Close Other Tabs"), [this, idx]() {
            const QString keepId = m_editorTabs->tabData(idx).toString();
            for (int i = m_editorTabs->count() - 1; i >= 0; --i) {
                const QString id = m_editorTabs->tabData(i).toString();
                if (id != keepId && !m_pinnedTabIds.contains(id)) {
                    m_editorTabs->removeTab(i);
                }
            }
            m_editorTabs->setVisible(m_editorTabs->count() >= 2);
        });
        menu.addAction(L("关闭右侧标签", "Close Tabs to the Right"), [this, idx]() {
            for (int i = m_editorTabs->count() - 1; i > idx; --i) {
                const QString id = m_editorTabs->tabData(i).toString();
                if (!m_pinnedTabIds.contains(id)) m_editorTabs->removeTab(i);
            }
            m_editorTabs->setVisible(m_editorTabs->count() >= 2);
        });
        menu.exec(m_editorTabs->mapToGlobal(pos));
    });
    edLayout->addWidget(m_editorTabs);

    // Note title header bar (exact Joplin: clean left-aligned 18px bold title with NO checkbox, height=40)
    auto *headerBar = new QWidget(editorPane);
    headerBar->setObjectName(QStringLiteral("EditorHeaderBar"));
    headerBar->setAttribute(Qt::WA_StyledBackground, true);
    headerBar->setFixedHeight(40);
    auto *hdrLayout = new QHBoxLayout(headerBar);
    hdrLayout->setContentsMargins(14, 4, 10, 2);
    hdrLayout->setSpacing(3);

    m_titleEdit = new QLineEdit(headerBar);
    m_titleEdit->setObjectName(QStringLiteral("NoteTitleEdit"));
    m_titleEdit->setPlaceholderText(L("笔记标题…", "Note title…"));
    connect(m_titleEdit, &QLineEdit::textEdited, this, [this]() {
        if (!m_loadingNote && !m_activeNoteId.isEmpty()) {
            scheduleSave();
        }
    });

    m_updatedLabel = new QLabel(headerBar);
    m_updatedLabel->setStyleSheet(QStringLiteral("font-size: 11.5px; padding: 0px 6px;"));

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

    m_hdrNotebookBtn = new QPushButton(headerBar);
    m_hdrNotebookBtn->setObjectName(QStringLiteral("HeaderNotebookBtn"));
    m_hdrNotebookBtn->setIconSize(QSize(12, 12));
    m_hdrNotebookBtn->setCursor(Qt::PointingHandCursor);
    m_hdrNotebookBtn->setVisible(false);
    connect(m_hdrNotebookBtn, &QPushButton::clicked, this, [this]() {
        if (m_activeNoteId.isEmpty()) return;
        QMenu menu(this);
        const QString fid = m_activeNote.value(QStringLiteral("parent_id")).toString();
        const QString path = buildFolderDisplayPath(fid);
        if (!fid.isEmpty()) {
            menu.addAction(L("在「%1」中显示", "Reveal in \"%1\"").arg(path), [this]() {
                handleRevealInNotebook(m_activeNoteId);
            });
        }
        menu.addAction(L("移动到其他笔记本…", "Move to another notebook…"), [this]() {
            promptMoveNotesToFolder({m_activeNoteId});
        });
        menu.exec(m_hdrNotebookBtn->mapToGlobal(QPoint(0, m_hdrNotebookBtn->height() + 2)));
    });

    hdrLayout->addWidget(m_titleEdit, 1);
    hdrLayout->addWidget(m_hdrNotebookBtn);
    hdrLayout->addWidget(m_updatedLabel);
    m_hdrAlarmBtn = addHdrBtn(L("设置待办提醒", "Set to-do alarm"), [this]() {
        if (!m_activeNoteId.isEmpty()) handleSetTodoAlarm(m_activeNoteId);
    });
    m_hdrAlarmBtn->setVisible(false);
    m_hdrLayoutBtn = addHdrBtn(L("切换分屏 / 预览 (Ctrl+L)", "Toggle Split / Preview (Ctrl+L)"), [this]() { cycleEditorLayout(); });
    m_hdrOutlineBtn = addHdrBtn(L("文档大纲与反向链接 (Ctrl+Shift+O)", "Outline & Backlinks (Ctrl+Shift+O)"), [this]() { toggleOutlinePanel(); });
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
    connect(m_toolbar, &EditorToolbar::linkToNoteRequested, this, &MainWindow::handleLinkToNote);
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
    auto updateMatchStatus = [this](const QString &q, bool cs, bool ww, bool rx) {
        if (q.isEmpty()) {
            m_findBar->setStatus(QString());
            return;
        }
        if (m_layout == LayoutWysiwyg) {
            return;
        }
        const QPair<int, int> info = (m_layout == LayoutPreviewOnly)
            ? m_preview->matchCountInfo(q, cs, ww, rx)
            : m_codeEditor->matchCountInfo(q, cs, ww, rx);
        m_findBar->setMatchCount(info.first, info.second);
    };
    auto runInNoteFind = [this, updateMatchStatus](const QString &q, bool backward, bool cs, bool ww, bool rx) {
        bool ok = false;
        if (m_layout == LayoutWysiwyg) {
            ok = m_wysiwyg->findText(q, backward, cs);
            m_findBar->setStatus(ok ? QString() : L("未找到匹配项", "No match"));
        } else if (m_layout == LayoutPreviewOnly) {
            ok = m_preview->findText(q, backward, cs, ww, rx);
            updateMatchStatus(q, cs, ww, rx);
        } else {
            ok = m_codeEditor->findText(q, backward, cs, ww, rx);
            if (m_layout == LayoutSplit && m_preview) {
                m_preview->setSearchHighlightTerms((q.isEmpty() || rx) ? m_searchHighlightTerms : QStringList{q}, false);
            }
            updateMatchStatus(q, cs, ww, rx);
        }
    };
    connect(m_findBar, &FindReplaceBar::queryOptionsChanged, this, [this, updateMatchStatus](const QString &q, bool cs, bool ww, bool rx) {
        if (m_layout == LayoutSplit && m_preview) {
            m_preview->setSearchHighlightTerms((q.isEmpty() || rx) ? m_searchHighlightTerms : QStringList{q}, false);
        }
        updateMatchStatus(q, cs, ww, rx);
    });
    connect(m_findBar, &FindReplaceBar::findNextRequested, this, [runInNoteFind](const QString &q, bool cs, bool ww, bool rx) {
        runInNoteFind(q, false, cs, ww, rx);
    });
    connect(m_findBar, &FindReplaceBar::findPrevRequested, this, [runInNoteFind](const QString &q, bool cs, bool ww, bool rx) {
        runInNoteFind(q, true, cs, ww, rx);
    });
    connect(m_findBar, &FindReplaceBar::closed, this, [this]() {
        applySearchHighlightToEditors(false);
    });
    connect(m_findBar, &FindReplaceBar::replaceOneRequested, this, [this](const QString &q, const QString &rep, bool cs, bool ww, bool rx) {
        const int n = (m_layout == LayoutWysiwyg) ? m_wysiwyg->replaceCurrent(q, rep, cs)
                                                  : m_codeEditor->replaceCurrent(q, rep, cs, ww, rx);
        m_findBar->setStatus(L("已替换 ", "Replaced ") + QString::number(n));
    });
    connect(m_findBar, &FindReplaceBar::replaceAllRequested, this, [this](const QString &q, const QString &rep, bool cs, bool ww, bool rx) {
        const int n = (m_layout == LayoutWysiwyg) ? m_wysiwyg->replaceAll(q, rep, cs)
                                                  : m_codeEditor->replaceAll(q, rep, cs, ww, rx);
        m_findBar->setStatus(L("共替换 ", "Replaced ") + QString::number(n));
    });
    edLayout->addWidget(m_findBar);

    // Stacked editor area + collapsible right Outline & Backlinks panel
    m_editorOutlineSplit = new QSplitter(Qt::Horizontal, editorPane);
    m_editorOutlineSplit->setHandleWidth(1);

    m_editorStack = new QStackedWidget(m_editorOutlineSplit);

    m_mdSplit = new QSplitter(Qt::Horizontal, m_editorStack);
    m_mdSplit->setObjectName(QStringLiteral("MdSplit"));
    m_mdSplit->setHandleWidth(1);
    m_codeEditor = new MarkdownCodeEditor(m_mdSplit);
    m_codeEditor->setClient(m_client);
    m_preview = new MarkdownPreview(m_client, m_mdSplit);
    m_mdSplit->addWidget(m_codeEditor);
    m_mdSplit->addWidget(m_preview);
    m_mdSplit->setSizes({420, 420});

    // Bidirectional block/table-row anchor scroll sync between Left Markdown Editor & Right Preview
    connect(m_codeEditor->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int) {
        syncMarkdownScroll(true);
    });
    connect(m_preview->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int) {
        syncMarkdownScroll(false);
    });

    connect(m_codeEditor, &QTextEdit::textChanged, this, [this]() {
        if (m_loadingNote || m_activeNoteId.isEmpty()) return;
        const QString nextText = m_codeEditor->toPlainText();
        if (nextText == m_currentMarkdown) return;
        m_currentMarkdown = nextText;
        m_tagStatusBar->setTextStats(m_currentMarkdown);
        m_previewTimer->start();
        scheduleSave();
    });
    connect(m_codeEditor, &MarkdownCodeEditor::imagePasted, this, &MainWindow::handleAttachImage);
    connect(m_codeEditor, &MarkdownCodeEditor::filesDropped, this, &MainWindow::handleAttachFiles);
    connect(m_codeEditor, &MarkdownCodeEditor::internalLinkClicked, this, &MainWindow::handleInternalLink);
    connect(m_codeEditor, &MarkdownCodeEditor::externalUrlClicked, this, [this](const QString &url) {
        m_client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), url}});
    });

    connect(m_preview, &MarkdownPreview::internalLinkClicked, this, &MainWindow::handleInternalLink);
    connect(m_preview, &MarkdownPreview::taskCheckboxToggled, this, &MainWindow::handlePreviewCheckboxToggle);
    connect(m_preview, &MarkdownPreview::externalUrlClicked, this, [this](const QString &url) {
        m_client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), url}});
    });
    connect(m_preview, &MarkdownPreview::imageClicked, this, &MainWindow::handleOpenImageExternal);
    connect(m_preview, &MarkdownPreview::codeBlockCopied, this, [this]() {
        m_tagStatusBar->setSaveState(L("代码已复制", "Code copied"));
        QTimer::singleShot(1600, this, [this]() {
            if (!m_dirty) m_tagStatusBar->setSaveState({});
        });
    });

    m_wysiwyg = new WysiwygEditor(m_client, m_editorStack);
    connect(m_wysiwyg, &WysiwygEditor::markdownEdited, this, [this](const QString &md) {
        if (m_loadingNote || m_activeNoteId.isEmpty()) return;
        if (md == m_currentMarkdown) return;
        m_currentMarkdown = md;
        m_codeEditor->setMarkdownQuietly(md);
        m_tagStatusBar->setTextStats(md);
        refreshOutlinePanel();
        scheduleSave();
    });
    connect(m_wysiwyg, &WysiwygEditor::imagePasted, this, &MainWindow::handleAttachImage);
    connect(m_wysiwyg, &WysiwygEditor::filesDropped, this, &MainWindow::handleAttachFiles);
    connect(m_wysiwyg, &WysiwygEditor::internalLinkClicked, this, &MainWindow::handleInternalLink);
    connect(m_wysiwyg, &WysiwygEditor::externalUrlClicked, this, [this](const QString &url) {
        m_client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), url}});
    });
    connect(m_wysiwyg, &WysiwygEditor::imageClicked, this, &MainWindow::handleOpenImageExternal);

    m_editorStack->addWidget(m_mdSplit);
    m_editorStack->addWidget(m_wysiwyg);

    m_outlinePanel = new OutlineBacklinksPanel(m_editorOutlineSplit);
    m_outlinePanel->setVisible(false);
    connect(m_outlinePanel, &OutlineBacklinksPanel::headingClicked, this, [this](int headingIdx, int blockNum) {
        if (m_layout == LayoutWysiwyg) {
            m_wysiwyg->jumpToHeadingIndex(headingIdx);
        } else {
            m_codeEditor->jumpToBlock(blockNum);
            m_preview->jumpToHeadingIndex(headingIdx);
        }
    });
    connect(m_outlinePanel, &OutlineBacklinksPanel::backlinkClicked, this, [this](const QString &targetNoteId) {
        selectNote(targetNoteId, true);
    });
    connect(m_outlinePanel, &OutlineBacklinksPanel::outgoingLinkClicked, this, [this](const QString &targetId, const QString &kind) {
        if (kind == QStringLiteral("broken")) {
            QMessageBox::information(this, L("失效内部链接", "Broken Internal Link"),
                                     L("目标 ID `%1` 对应的笔记或附件已不存在（可能已被删除）。",
                                       "Target ID `%1` no longer exists (it may have been deleted).").arg(targetId));
            return;
        }
        if (kind == QStringLiteral("note")) {
            selectNote(targetId, true);
        } else {
            handleInternalLink(targetId);
        }
    });
    connect(m_outlinePanel, &OutlineBacklinksPanel::closeRequested, this, [this]() {
        toggleOutlinePanel();
    });

    m_editorOutlineSplit->addWidget(m_editorStack);
    m_editorOutlineSplit->addWidget(m_outlinePanel);
    m_editorOutlineSplit->setStretchFactor(0, 1);
    m_editorOutlineSplit->setStretchFactor(1, 0);
    edLayout->addWidget(m_editorOutlineSplit, 1);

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
                syncSearchContext();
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
                syncSearchContext();
            }
        }
    });
    edLayout->addWidget(m_tagStatusBar);

    m_batchPane = buildBatchActionPane(m_rightPaneStack);
    m_rightPaneStack->addWidget(editorPane);
    m_rightPaneStack->addWidget(m_batchPane);
    m_rightPaneStack->setCurrentIndex(0);

    m_mainSplitter->addWidget(m_sidebar);
    m_mainSplitter->addWidget(m_noteList);
    m_mainSplitter->addWidget(m_rightPaneStack);
    m_mainSplitter->setSizes({210, 230, 840});

    // Alt+Left / Alt+Right navigation shortcuts & Ctrl+Tab / Ctrl+Shift+Tab / Ctrl+W tab shortcuts
    auto *scBack = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Left), this);
    connect(scBack, &QShortcut::activated, this, [this]() { goHistory(-1); });
    auto *scFwd = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Right), this);
    connect(scFwd, &QShortcut::activated, this, [this]() { goHistory(1); });
    auto *scNextTab = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab), this);
    connect(scNextTab, &QShortcut::activated, this, [this]() {
        if (m_editorTabs && m_editorTabs->count() >= 2) {
            m_editorTabs->setCurrentIndex((m_editorTabs->currentIndex() + 1) % m_editorTabs->count());
        }
    });
    auto *scPrevTab = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Backtab), this);
    connect(scPrevTab, &QShortcut::activated, this, [this]() {
        if (m_editorTabs && m_editorTabs->count() >= 2) {
            const int n = m_editorTabs->count();
            m_editorTabs->setCurrentIndex((m_editorTabs->currentIndex() - 1 + n) % n);
        }
    });
    auto *scCloseTab = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_W), this);
    connect(scCloseTab, &QShortcut::activated, this, [this]() {
        if (m_editorTabs && m_editorTabs->count() >= 2) {
            closeNoteTab(m_editorTabs->currentIndex());
        }
    });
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

    QMenu *tplMenu = fileMenu->addMenu(L("模板", "Templates"));
    tplMenu->addAction(L("从模板新建笔记…", "Create Note from Template…"), [this]() { handleNewFromTemplate(false); });
    tplMenu->addAction(L("从模板新建待办…", "Create To-Do from Template…"), [this]() { handleNewFromTemplate(true); });
    tplMenu->addSeparator();
    tplMenu->addAction(L("将当前笔记保存为模板…", "Save Current Note as Template…"), [this]() { handleSaveNoteAsTemplate(); });
    tplMenu->addAction(L("管理模板…", "Manage Templates…"), [this]() { handleManageTemplates(); });
    tplMenu->addAction(L("打开模板文件夹", "Open Templates Directory"), [this]() {
        m_client->call(QStringLiteral("open_templates_dir"));
    });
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
    reg(editMenu, "pasteAsText", L("粘贴为纯文本", "Paste as Text"), [this]() { handleFormatAction("pasteAsText"); });
    editMenu->addAction(L("粘贴为 Markdown", "Paste as Markdown"), [this]() {
        if (m_layout != LayoutWysiwyg) m_codeEditor->pasteAsMarkdown();
        else m_wysiwyg->paste();
    });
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
    QMenu *lineOpsMenu = editMenu->addMenu(L("行操作", "Line Operations"));
    lineOpsMenu->addAction(L("删除当前行", "Delete Line"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_K), [this]() { handleFormatAction("deleteLine"); });
    lineOpsMenu->addAction(L("复制当前行", "Duplicate Line"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D), [this]() { handleFormatAction("duplicateLine"); });
    lineOpsMenu->addSeparator();
    lineOpsMenu->addAction(L("上移当前行", "Swap Line Up"), QKeySequence(Qt::ALT | Qt::Key_Up), [this]() { handleFormatAction("swapLineUp"); });
    lineOpsMenu->addAction(L("下移当前行", "Swap Line Down"), QKeySequence(Qt::ALT | Qt::Key_Down), [this]() { handleFormatAction("swapLineDown"); });
    lineOpsMenu->addSeparator();
    lineOpsMenu->addAction(L("增加缩进", "Indent More"), QKeySequence(Qt::CTRL | Qt::Key_BracketRight), [this]() { handleFormatAction("indentMore"); });
    lineOpsMenu->addAction(L("减少缩进", "Indent Less"), QKeySequence(Qt::CTRL | Qt::Key_BracketLeft), [this]() { handleFormatAction("indentLess"); });
    lineOpsMenu->addAction(L("排序选中行", "Sort Selected Lines"), [this]() { handleFormatAction("sortSelectedLines"); });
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
    m_outlinePanelAct = viewMenu->addAction(L("文档大纲与反向链接", "Outline & Backlinks"));
    m_outlinePanelAct->setCheckable(true);
    m_outlinePanelAct->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")));
    connect(m_outlinePanelAct, &QAction::triggered, this, [this]() { toggleOutlinePanel(); });

    m_lineNumbersAct = viewMenu->addAction(L("显示编辑器行号", "Show Editor Line Numbers"));
    m_lineNumbersAct->setCheckable(true);
    connect(m_lineNumbersAct, &QAction::triggered, this, [this](bool checked) {
        m_codeEditor->setLineNumbersVisible(checked);
        m_settings.insert(QStringLiteral("editor_line_numbers"), checked);
        m_client->call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), m_settings}});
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
    m_noteSortOrderAct = sortNotesMenu->addAction(L("自定义顺序（拖拽排序）", "Custom order"));
    for (QAction *a : {m_noteSortUpdatedAct, m_noteSortCreatedAct, m_noteSortTitleAct, m_noteSortOrderAct}) {
        a->setCheckable(true);
        noteSortGroup->addAction(a);
    }
    sortNotesMenu->addSeparator();
    m_noteSortReverseAct = sortNotesMenu->addAction(L("反向排序", "Reverse sort order"));
    m_noteSortReverseAct->setCheckable(true);
    m_uncompletedTodosOnTopAct = sortNotesMenu->addAction(L("未完成待办置顶", "Show uncompleted to-dos on top"));
    m_uncompletedTodosOnTopAct->setCheckable(true);
    m_uncompletedTodosOnTopAct->setChecked(m_uncompletedTodosOnTop);
    connect(m_uncompletedTodosOnTopAct, &QAction::triggered, this, [this](bool checked) {
        m_uncompletedTodosOnTop = checked;
        m_noteList->setUncompletedTodosOnTop(checked);
        saveWindowLayout();
        loadCurrentNoteList();
    });
    m_showCompletedTodosAct = viewMenu->addAction(L("显示已完成的待办事项", "Show completed to-dos"));
    m_showCompletedTodosAct->setCheckable(true);
    m_showCompletedTodosAct->setChecked(m_showCompletedTodos);
    connect(m_showCompletedTodosAct, &QAction::triggered, this, [this](bool checked) {
        m_showCompletedTodos = checked;
        m_noteList->setShowCompletedTodos(checked);
        m_settings.insert(QStringLiteral("show_completed_todos"), checked);
        m_client->call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), m_settings}});
        saveWindowLayout();
        loadCurrentNoteList();
    });
    m_showNoteCountsAct = viewMenu->addAction(L("显示笔记数量", "Show note counts"));
    m_showNoteCountsAct->setCheckable(true);
    m_showNoteCountsAct->setChecked(m_showNoteCounts);
    connect(m_showNoteCountsAct, &QAction::triggered, this, [this](bool checked) {
        m_showNoteCounts = checked;
        m_sidebar->setShowNoteCounts(checked);
        m_settings.insert(QStringLiteral("show_note_counts"), checked);
        m_client->call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), m_settings}});
        saveWindowLayout();
    });

    auto applyNoteSort = [this](const QString &field, bool asc) {
        m_sortField = field;
        m_sortAsc = asc;
        m_noteList->setSortState(m_sortField, m_sortAsc);
        if (m_noteSortUpdatedAct) m_noteSortUpdatedAct->setChecked(m_sortField == QStringLiteral("updated_at"));
        if (m_noteSortCreatedAct) m_noteSortCreatedAct->setChecked(m_sortField == QStringLiteral("created_at"));
        if (m_noteSortTitleAct) m_noteSortTitleAct->setChecked(m_sortField == QStringLiteral("title"));
        if (m_noteSortOrderAct) m_noteSortOrderAct->setChecked(m_sortField == QStringLiteral("order"));
        if (m_noteSortReverseAct) m_noteSortReverseAct->setChecked(!m_sortAsc);
        saveWindowLayout();
        loadCurrentNoteList();
    };
    connect(m_noteSortUpdatedAct, &QAction::triggered, this, [applyNoteSort, this]() { applyNoteSort(QStringLiteral("updated_at"), m_sortAsc); });
    connect(m_noteSortCreatedAct, &QAction::triggered, this, [applyNoteSort, this]() { applyNoteSort(QStringLiteral("created_at"), m_sortAsc); });
    connect(m_noteSortTitleAct, &QAction::triggered, this, [applyNoteSort, this]() { applyNoteSort(QStringLiteral("title"), m_sortAsc); });
    connect(m_noteSortOrderAct, &QAction::triggered, this, [applyNoteSort]() { applyNoteSort(QStringLiteral("order"), true); });
    connect(m_noteSortReverseAct, &QAction::triggered, this, [applyNoteSort, this]() { applyNoteSort(m_sortField, !m_sortAsc); });

    QMenu *sortFoldersMenu = viewMenu->addMenu(L("排序笔记本方式", "Sort notebooks by"));
    auto *folderSortGroup = new QActionGroup(this);
    m_folderSortTitleAct = sortFoldersMenu->addAction(L("标题", "Title"));
    m_folderSortModAct = sortFoldersMenu->addAction(L("最后修改时间", "Last modified"));
    m_folderSortOrderAct = sortFoldersMenu->addAction(L("自定义顺序（拖拽排序）", "Custom order"));
    for (QAction *a : {m_folderSortTitleAct, m_folderSortModAct, m_folderSortOrderAct}) {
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
        if (m_folderSortOrderAct) m_folderSortOrderAct->setChecked(m_folderSortField == QStringLiteral("order"));
        if (m_folderSortReverseAct) m_folderSortReverseAct->setChecked(m_folderSortReverse);
        saveWindowLayout();
    };
    connect(m_folderSortTitleAct, &QAction::triggered, this, [applyFolderSort, this]() { applyFolderSort(QStringLiteral("title"), m_folderSortReverse); });
    connect(m_folderSortModAct, &QAction::triggered, this, [applyFolderSort, this]() { applyFolderSort(QStringLiteral("last_note_updated_time"), m_folderSortReverse); });
    connect(m_folderSortOrderAct, &QAction::triggered, this, [applyFolderSort, this]() { applyFolderSort(QStringLiteral("order"), m_folderSortReverse); });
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

    // 4. Go (matches Joplin MenuBar: 文件 编辑 视图 跳转 笔记本 笔记 工具 帮助)
    QMenu *goMenu = menuBar()->addMenu(L("跳转", "&Go"));
    reg(goMenu, "gotoAnything", L("快速跳转 (Goto Anything)…", "Goto Anything…"), [this]() { handleGotoAnything(); });
    goMenu->addSeparator();
    goMenu->addAction(L("后退", "Back"), QKeySequence(Qt::ALT | Qt::Key_Left), [this]() { goHistory(-1); });
    goMenu->addAction(L("前进", "Forward"), QKeySequence(Qt::ALT | Qt::Key_Right), [this]() { goHistory(1); });
    goMenu->addSeparator();
    goMenu->addAction(L("搜索全部笔记…", "Search All Notes…"), QKeySequence(Qt::CTRL | Qt::Key_G), [this]() {
        if (!m_noteList->isVisible()) m_noteList->setVisible(true);
        m_noteList->focusSearch();
    });
    goMenu->addSeparator();
    goMenu->addAction(L("聚焦侧边栏", "Focus Sidebar"), [this]() {
        if (!m_sidebar->isVisible()) m_sidebar->setVisible(true);
        m_sidebar->setFocus();
    });
    goMenu->addAction(L("聚焦笔记列表", "Focus Note List"), [this]() {
        if (!m_noteList->isVisible()) m_noteList->setVisible(true);
        m_noteList->setFocus();
    });
    goMenu->addAction(L("聚焦笔记标题", "Focus Note Title"), [this]() { m_titleEdit->setFocus(); });
    goMenu->addAction(L("聚焦笔记正文", "Focus Note Body"), [this]() {
        if (m_layout == LayoutWysiwyg) m_wysiwyg->setFocus();
        else m_codeEditor->setFocus();
    });

    // 5. Notebook
    QMenu *notebookMenu = menuBar()->addMenu(L("笔记本", "Note&book"));
    notebookMenu->addAction(L("新建笔记本…", "New Notebook…"), [this]() { handleNewFolder(); });
    notebookMenu->addAction(L("新建子笔记本…", "New Sub-notebook…"), [this]() {
        const QString parentId = (m_filter.kind == SidebarFilter::Folder) ? m_filter.id : QString();
        handleNewFolder(parentId);
    });
    notebookMenu->addSeparator();
    notebookMenu->addAction(L("重命名当前笔记本…", "Rename Current Notebook…"), [this]() {
        if (m_filter.kind == SidebarFilter::Folder && !m_filter.id.isEmpty()) {
            handleRenameFolder(m_filter.id, m_filter.label);
        }
    });
    notebookMenu->addAction(L("设置当前笔记本图标…", "Edit Current Notebook Icon…"), [this]() {
        if (m_filter.kind == SidebarFilter::Folder && !m_filter.id.isEmpty()) {
            QString curIcon;
            for (const QJsonValue &v : m_folders) {
                const QJsonObject f = v.toObject();
                if (f.value(QStringLiteral("id")).toString() == m_filter.id) {
                    curIcon = f.value(QStringLiteral("icon")).toString();
                    break;
                }
            }
            handleEditFolderIcon(m_filter.id, curIcon);
        }
    });
    notebookMenu->addAction(L("删除当前笔记本…", "Delete Current Notebook…"), [this]() {
        if (m_filter.kind == SidebarFilter::Folder && !m_filter.id.isEmpty()) {
            handleDeleteFolder(m_filter.id, m_filter.label);
        }
    });

    // 6. Note
    QMenu *noteMenu = menuBar()->addMenu(L("笔记", "&Note"));
    reg(noteMenu, "openInNewWindow", L("在新窗口中打开", "Open in New Window"), [this]() {
        if (!m_activeNoteId.isEmpty()) handleOpenInNewWindow(m_activeNoteId);
    });
    reg(noteMenu, "externalEditor", L("在外部编辑器中打开", "Toggle External Editing"), [this]() { handleToggleExternalEditor(); });
    noteMenu->addSeparator();
    noteMenu->addAction(L("移动到笔记本…", "Move to Notebook…"), [this]() {
        if (!m_activeNoteId.isEmpty()) promptMoveNotesToFolder({m_activeNoteId});
    });
    noteMenu->addAction(L("复制笔记", "Duplicate"), [this]() {
        if (!m_activeNoteId.isEmpty()) handleDuplicateNote(m_activeNoteId);
    });
    noteMenu->addAction(L("在所属笔记本中显示", "Reveal in Notebook"), [this]() {
        if (!m_activeNoteId.isEmpty()) handleRevealInNotebook(m_activeNoteId);
    });
    noteMenu->addSeparator();
    noteMenu->addAction(L("切换待办类型", "Toggle To-Do Type"), [this]() {
        if (m_activeNoteId.isEmpty()) return;
        const bool nowTodo = !m_activeNote.value(QStringLiteral("is_todo")).toBool();
        const JotResult r = m_client->call(QStringLiteral("save_note"), {
            {QStringLiteral("id"), m_activeNoteId},
            {QStringLiteral("is_todo"), nowTodo},
        });
        if (r.ok) {
            m_activeNote = r.value.toObject();
            refreshHeaderIcons();
            loadCurrentNoteList();
        }
    });
    noteMenu->addAction(L("设置待办提醒…", "Set To-Do Alarm…"), [this]() {
        if (!m_activeNoteId.isEmpty()) handleSetTodoAlarm(m_activeNoteId);
    });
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
    helpMenu->addAction(L("搜索语法说明…", "Search Syntax Guide…"), [this]() {
        InfoDialog::showSearchHelp(this, [this](const QString &syntax) {
            if (!m_noteList->isVisible()) m_noteList->setVisible(true);
            m_noteList->insertSearchTemplate(syntax);
        });
    });
    helpMenu->addAction(L("键盘快捷键", "Keyboard Shortcuts"), [this]() { InfoDialog::showShortcuts(m_keymap, this); });
    helpMenu->addAction(L("打开日志与数据目录…", "Open Logs & Data Folder…"), [this]() {
        m_client->call(QStringLiteral("open_app_data_dir"));
    });
    helpMenu->addAction(L("导出脱敏诊断报告…", "Export Sanitized Diagnostic Report…"), [this]() {
        handleExportDiagnosticReport();
    });
    helpMenu->addSeparator();
    helpMenu->addAction(L("检查更新…", "Check for Updates…"), [this]() { handleCheckForUpdates(); });
    helpMenu->addAction(L("关于 JotLite", "About JotLite"), [this]() { InfoDialog::showAbout(this); });
}

void MainWindow::applySettings(const QJsonObject &settings) {
    m_settings = settings;
    const QString loc = settings.contains(QStringLiteral("locale"))
        ? settings.value(QStringLiteral("locale")).toString(QStringLiteral("zh-CN"))
        : settings.value(QStringLiteral("language")).toString(QStringLiteral("zh-CN"));
    I18n::instance().setLocale(loc);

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
    m_sidebar->setSavedSearches(settings.value(QStringLiteral("saved_searches")).toArray());
    if (m_editorTabs) {
        m_editorTabs->setStyleSheet(QStringLiteral(
            "QTabBar#EditorTabBar { background: %1; border-bottom: 1px solid %2; }"
            "QTabBar#EditorTabBar::tab { background: transparent; color: %3; padding: 4px 10px; "
            "  border-right: 1px solid %2; max-width: 220px; font-size: 12px; }"
            "QTabBar#EditorTabBar::tab:selected { background: %4; color: %5; font-weight: 600; "
            "  border-bottom: 2px solid %6; }"
            "QTabBar#EditorTabBar::tab:hover:!selected { background: %7; }"
        ).arg(m_palette.bgPanel, m_palette.borderSubtle, m_palette.fgMuted,
              m_palette.bg, m_palette.fg, m_palette.accent, m_palette.bgHover));
    }
    m_noteList->setPaletteColors(m_palette);
    m_toolbar->setTheme(m_palette);
    if (m_findBar) m_findBar->setTheme(m_palette);
    m_tagStatusBar->setTheme(m_palette);
    if (m_outlinePanel) m_outlinePanel->setTheme(m_palette);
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

    const int maxW = settings.value(QStringLiteral("editor_max_width")).toInt(0);
    m_codeEditor->setTheme(m_palette);
    m_codeEditor->setEditorFont(customFont, editorFontPx);
    m_codeEditor->setInlineRenderingEnabled(settings.value(QStringLiteral("editor_inline_rendering")).toBool(true));
    m_codeEditor->setAutoMatchingBraces(settings.value(QStringLiteral("editor_auto_matching_braces")).toBool(true));
    m_codeEditor->setHighlightActiveLine(settings.value(QStringLiteral("editor_highlight_active_line")).toBool(true));
    const bool showLineNums = settings.value(QStringLiteral("editor_line_numbers")).toBool(false);
    m_codeEditor->setLineNumbersVisible(showLineNums);
    if (m_lineNumbersAct) m_lineNumbersAct->setChecked(showLineNums);
    m_codeEditor->setContentMaxWidth(maxW);

    m_pinnedNoteIds.clear();
    for (const QJsonValue &pv : settings.value(QStringLiteral("pinned_note_ids")).toArray()) {
        const QString pid = pv.toString().trimmed();
        if (!pid.isEmpty()) m_pinnedNoteIds.insert(pid);
    }
    m_noteList->setPinnedNoteIds(m_pinnedNoteIds);
    m_preview->setThemeAndStyle(m_palette, editorFontPx, userStyle, customFont);
    m_preview->setContentMaxWidth(maxW);
    m_wysiwyg->setThemeAndStyle(m_palette, editorFontPx, userStyle, customFont);
    m_wysiwyg->setContentMaxWidth(maxW);

    m_showNoteCounts = settings.value(QStringLiteral("show_note_counts")).toBool(true);
    m_sidebar->setShowNoteCounts(m_showNoteCounts);
    if (m_showNoteCountsAct) m_showNoteCountsAct->setChecked(m_showNoteCounts);

    m_showCompletedTodos = settings.value(QStringLiteral("show_completed_todos")).toBool(true);
    m_noteList->setShowCompletedTodos(m_showCompletedTodos);
    if (m_showCompletedTodosAct) m_showCompletedTodosAct->setChecked(m_showCompletedTodos);

    m_sortField = settings.value(QStringLiteral("default_sort_field")).toString(QStringLiteral("updated_at"));
    m_sortAsc = settings.value(QStringLiteral("default_sort_order")).toString(QStringLiteral("desc")) == QStringLiteral("asc");
    m_noteList->setSortState(m_sortField, m_sortAsc);
    if (m_noteSortUpdatedAct) m_noteSortUpdatedAct->setChecked(m_sortField == QStringLiteral("updated_at"));
    if (m_noteSortCreatedAct) m_noteSortCreatedAct->setChecked(m_sortField == QStringLiteral("created_at"));
    if (m_noteSortTitleAct) m_noteSortTitleAct->setChecked(m_sortField == QStringLiteral("title"));
    if (m_noteSortOrderAct) m_noteSortOrderAct->setChecked(m_sortField == QStringLiteral("order"));
    if (m_noteSortReverseAct) m_noteSortReverseAct->setChecked(!m_sortAsc);

    const QString defMode = settings.value(QStringLiteral("default_editor_mode")).toString(QStringLiteral("split"));
    if (m_activeNoteId.isEmpty()) {
        if (defMode == QStringLiteral("wysiwyg")) setEditorLayout(LayoutWysiwyg);
        else if (defMode == QStringLiteral("edit")) setEditorLayout(LayoutEditOnly);
        else if (defMode == QStringLiteral("preview")) setEditorLayout(LayoutPreviewOnly);
        else setEditorLayout(LayoutSplit);
    }

    if (settings.value(QStringLiteral("custom_keymaps")).isObject()) {
        m_keymap.loadOverridesJson(QString::fromUtf8(
            QJsonDocument(settings.value(QStringLiteral("custom_keymaps")).toObject()).toJson(QJsonDocument::Compact)
        ));
    } else {
        m_keymap.loadOverridesJson(settings.value(QStringLiteral("keymap_overrides")).toString());
    }
    applyShortcuts();

    if (m_tray) {
        m_tray->configureTray(settings.value(QStringLiteral("show_tray_icon")).toBool(false));
        m_tray->applyGlobalHotkey(settings.value(QStringLiteral("global_hotkey")).toString());
    }
}

void MainWindow::refreshHeaderIcons() {
    // Exact Joplin softer muted gray header icons (#78808a light / #8f98a6 dark)
    const QColor ic(m_palette.isDark ? QStringLiteral("#8f98a6") : QStringLiteral("#78808a"));
    if (m_hdrAlarmBtn) {
        const bool isTodo = m_activeNote.value(QStringLiteral("is_todo")).toBool();
        const qint64 due = m_activeNote.value(QStringLiteral("todo_due")).toInteger();
        m_hdrAlarmBtn->setVisible(isTodo && !m_activeNoteId.isEmpty());
        QColor alarmCol = ic;
        if (due > 0) {
            const bool overdue = due < QDateTime::currentMSecsSinceEpoch()
                              && m_activeNote.value(QStringLiteral("todo_completed")).toInteger() == 0;
            alarmCol = QColor(overdue ? m_palette.danger : m_palette.accent);
            m_hdrAlarmBtn->setToolTip(
                L("待办提醒：", "To-do alarm: ")
                + DateFormatter::formatDateTime(
                    due,
                    m_settings.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD")),
                    m_settings.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm"))
                )
            );
        } else {
            m_hdrAlarmBtn->setToolTip(L("设置待办提醒", "Set to-do alarm"));
        }
        m_hdrAlarmBtn->setIcon(IconProvider::icon(QStringLiteral("history"), alarmCol, 14));
    }
    if (m_hdrLayoutBtn) {
        const QString iconName = (m_layout == LayoutEditOnly) ? QStringLiteral("layout-edit")
                               : (m_layout == LayoutPreviewOnly) ? QStringLiteral("layout-preview")
                                                                 : QStringLiteral("layout-split");
        m_hdrLayoutBtn->setIcon(IconProvider::icon(iconName, ic, 14));
    }
    if (m_hdrOutlineBtn) {
        const bool open = m_outlinePanel && m_outlinePanel->isVisible();
        m_hdrOutlineBtn->setIcon(IconProvider::icon(QStringLiteral("outline"), open ? QColor(m_palette.accent) : ic, 14));
    }
    if (m_hdrHistoryBtn) m_hdrHistoryBtn->setIcon(IconProvider::icon(QStringLiteral("history"), ic, 14));
    if (m_hdrShareBtn) m_hdrShareBtn->setIcon(IconProvider::icon(QStringLiteral("share"), ic, 14));
    if (m_hdrInfoBtn) m_hdrInfoBtn->setIcon(IconProvider::icon(QStringLiteral("info"), ic, 14));
    if (m_hdrDeleteBtn) m_hdrDeleteBtn->setIcon(IconProvider::icon(QStringLiteral("trash"), ic, 14));
    if (m_hdrNotebookBtn) m_hdrNotebookBtn->setIcon(IconProvider::icon(QStringLiteral("folder"), ic, 12));
    updateHeaderNotebookButton();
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
        if (m_noteSortOrderAct) m_noteSortOrderAct->setChecked(m_sortField == QStringLiteral("order"));
        if (m_noteSortReverseAct) m_noteSortReverseAct->setChecked(!m_sortAsc);
    }
    m_uncompletedTodosOnTop = qs.value(QStringLiteral("uncompletedTodosOnTop"), true).toBool();
    m_noteList->setUncompletedTodosOnTop(m_uncompletedTodosOnTop);
    if (m_uncompletedTodosOnTopAct) m_uncompletedTodosOnTopAct->setChecked(m_uncompletedTodosOnTop);
    m_folderSortField = qs.value(QStringLiteral("folderSortField"), QStringLiteral("title")).toString();
    m_folderSortReverse = qs.value(QStringLiteral("folderSortReverse"), false).toBool();
    m_sidebar->setFolderSort(m_folderSortField, m_folderSortReverse);
    if (m_folderSortTitleAct) m_folderSortTitleAct->setChecked(m_folderSortField == QStringLiteral("title"));
    if (m_folderSortModAct) m_folderSortModAct->setChecked(m_folderSortField == QStringLiteral("last_note_updated_time"));
    if (m_folderSortOrderAct) m_folderSortOrderAct->setChecked(m_folderSortField == QStringLiteral("order"));
    if (m_folderSortReverseAct) m_folderSortReverseAct->setChecked(m_folderSortReverse);

    // Load last session filter & active note ID (validated against live DB in restoreLastSession())
    const int savedKind = qs.value(QStringLiteral("lastFilterKind"), static_cast<int>(SidebarFilter::All)).toInt();
    m_pendingRestoreFilter.kind = static_cast<SidebarFilter::Kind>(
        qBound(static_cast<int>(SidebarFilter::All), savedKind, static_cast<int>(SidebarFilter::Trash))
    );
    m_pendingRestoreFilter.id = qs.value(QStringLiteral("lastFilterId")).toString();
    m_pendingRestoreFilter.label = qs.value(QStringLiteral("lastFilterLabel")).toString();
    m_pendingRestoreNoteId = qs.value(QStringLiteral("lastActiveNoteId")).toString();
    m_hasPendingRestore = true;
}

void MainWindow::saveWindowLayout() {
    QSettings qs(QStringLiteral("JotLite"), QStringLiteral("JotLiteNative"));
    qs.setValue(QStringLiteral("geometry"), saveGeometry());
    qs.setValue(QStringLiteral("mainSplitter"), m_mainSplitter->saveState());
    qs.setValue(QStringLiteral("noteSortField"), m_sortField);
    qs.setValue(QStringLiteral("noteSortAsc"), m_sortAsc);
    qs.setValue(QStringLiteral("uncompletedTodosOnTop"), m_uncompletedTodosOnTop);
    qs.setValue(QStringLiteral("folderSortField"), m_folderSortField);
    qs.setValue(QStringLiteral("folderSortReverse"), m_folderSortReverse);
    if (m_filter.kind != SidebarFilter::Trash) {
        qs.setValue(QStringLiteral("lastFilterKind"), static_cast<int>(m_filter.kind));
        qs.setValue(QStringLiteral("lastFilterId"), m_filter.id);
        qs.setValue(QStringLiteral("lastFilterLabel"), m_filter.label);
    }
    if (!m_activeNoteId.isEmpty()) {
        qs.setValue(QStringLiteral("lastActiveNoteId"), m_activeNoteId);
    }
    if (m_editorTabs) {
        QStringList tabIds;
        for (int i = 0; i < m_editorTabs->count(); ++i) {
            const QString id = m_editorTabs->tabData(i).toString();
            if (!id.isEmpty()) tabIds.append(id);
        }
        qs.setValue(QStringLiteral("openTabNoteIds"), tabIds);
        qs.setValue(QStringLiteral("pinnedTabNoteIds"), QStringList(m_pinnedTabIds.begin(), m_pinnedTabIds.end()));
    }
}

void MainWindow::restoreLastSession() {
    const JotResult fRes = m_client->call(QStringLiteral("list_folders"));
    if (fRes.ok) {
        m_folders = fRes.value.toArray();
        m_sidebar->setFolders(m_folders);
    }
    const JotResult tRes = m_client->call(QStringLiteral("list_tags"));
    if (tRes.ok) {
        m_tags = tRes.value.toArray();
        m_sidebar->setTags(m_tags);
    }
    syncSearchContext();

    int allCount = 0;
    for (const QJsonValue &v : m_folders) {
        allCount += v.toObject().value(QStringLiteral("note_count")).toInt();
    }
    syncPinnedNoteIdsFromStore();
    const int openTodos = m_client->call(QStringLiteral("open_todo_count")).value.toInt();
    const int conflicts = m_client->call(QStringLiteral("conflict_count")).value.toInt();
    const int trash = m_client->call(QStringLiteral("trash_count")).value.toInt();
    m_sidebar->setCounts(allCount, openTodos, conflicts, trash, static_cast<int>(m_pinnedNoteIds.size()));

    if (m_hasPendingRestore) {
        m_hasPendingRestore = false;
        SidebarFilter target = m_pendingRestoreFilter;
        bool valid = true;
        if (target.kind == SidebarFilter::Folder) {
            valid = false;
            for (const QJsonValue &v : m_folders) {
                const QJsonObject f = v.toObject();
                if (f.value(QStringLiteral("id")).toString() == target.id) {
                    target.label = f.value(QStringLiteral("title")).toString();
                    valid = true;
                    break;
                }
            }
        } else if (target.kind == SidebarFilter::Tag) {
            valid = false;
            for (const QJsonValue &v : m_tags) {
                const QJsonObject t = v.toObject();
                if (t.value(QStringLiteral("id")).toString() == target.id) {
                    target.label = t.value(QStringLiteral("title")).toString();
                    valid = true;
                    break;
                }
            }
        } else if (target.kind == SidebarFilter::Trash) {
            valid = false;
        }
        m_filter = valid ? target : SidebarFilter{SidebarFilter::All, {}, {}};
        m_sidebar->setActiveFilter(m_filter);
    }

    loadCurrentNoteList(false);

    // Restore previously open editor tabs (filtered against live non-trashed notes)
    if (m_editorTabs) {
        QSettings qs(QStringLiteral("JotLite"), QStringLiteral("JotLiteNative"));
        const QStringList pinned = qs.value(QStringLiteral("pinnedTabNoteIds")).toStringList();
        m_pinnedTabIds = QSet<QString>(pinned.begin(), pinned.end());
        const QStringList tabIds = qs.value(QStringLiteral("openTabNoteIds")).toStringList();
        for (const QString &tid : tabIds) {
            const JotResult nr = m_client->call(QStringLiteral("get_note"), {{QStringLiteral("id"), tid}});
            if (nr.ok && nr.value.isObject()) {
                const QJsonObject no = nr.value.toObject();
                if (no.value(QStringLiteral("deleted_time")).isNull()) {
                    ensureNoteTab(tid, no.value(QStringLiteral("title")).toString());
                }
            }
        }
        if (!m_activeNoteId.isEmpty()) {
            ensureNoteTab(m_activeNoteId, m_titleEdit->text());
        }
    }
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
    }
    syncSearchContext();

    int allCount = 0;
    for (const QJsonValue &v : m_folders) {
        allCount += v.toObject().value(QStringLiteral("note_count")).toInt();
    }
    syncPinnedNoteIdsFromStore();
    const int openTodos = m_client->call(QStringLiteral("open_todo_count")).value.toInt();
    const int conflicts = m_client->call(QStringLiteral("conflict_count")).value.toInt();
    const int trash = m_client->call(QStringLiteral("trash_count")).value.toInt();
    m_sidebar->setCounts(allCount, openTodos, conflicts, trash, static_cast<int>(m_pinnedNoteIds.size()));

    const QString prevId = keepSelection ? m_activeNoteId : QString();
    loadCurrentNoteList();
    if (!prevId.isEmpty()) {
        m_noteList->setSelectedNoteId(prevId);
    }
}

void MainWindow::loadCurrentNoteList(bool selectFirstOnSwitch) {
    if (!m_searchQuery.isEmpty()) {
        const JotResult r = m_client->call(QStringLiteral("search"), {{QStringLiteral("query"), m_searchQuery}});
        if (r.ok) {
            const QJsonArray hits = r.value.toArray();
            QStringList terms;
            if (!hits.isEmpty()) {
                const QJsonArray ht = hits.first().toObject().value(QStringLiteral("highlight_terms")).toArray();
                for (const QJsonValue &tv : ht) {
                    const QString t = tv.toString().trimmed();
                    if (!t.isEmpty() && !terms.contains(t, Qt::CaseInsensitive)) terms.append(t);
                }
            }
            m_searchHighlightTerms = terms;
            m_noteList->setNotes(hits, false, true);
            updateHeaderNotebookButton();
            applySearchHighlightToEditors(true);
            if (!hits.isEmpty()) {
                const QString firstId = m_noteList->firstNoteId();
                if (!firstId.isEmpty() && !m_noteList->containsNoteId(m_activeNoteId)) {
                    selectNote(firstId, false);
                }
            }
        }
        return;
    }

    QString sortKey = QStringLiteral("updated_desc");
    if (m_sortField == QStringLiteral("updated_at")) {
        sortKey = m_sortAsc ? QStringLiteral("updated_asc") : QStringLiteral("updated_desc");
    } else if (m_sortField == QStringLiteral("created_at")) {
        sortKey = m_sortAsc ? QStringLiteral("created_asc") : QStringLiteral("created_desc");
    } else if (m_sortField == QStringLiteral("title")) {
        sortKey = m_sortAsc ? QStringLiteral("title_asc") : QStringLiteral("title_desc");
    } else if (m_sortField == QStringLiteral("order")) {
        sortKey = m_sortAsc ? QStringLiteral("order_asc") : QStringLiteral("order_desc");
    }

    JotResult r;
    bool isTrash = false;
    switch (m_filter.kind) {
    case SidebarFilter::All:
        r = m_client->call(QStringLiteral("list_notes"), {{QStringLiteral("sort"), sortKey}});
        break;
    case SidebarFilter::Pinned: {
        const JotResult allR = m_client->call(QStringLiteral("list_notes"), {{QStringLiteral("sort"), sortKey}});
        if (allR.ok) {
            QJsonArray pinnedArr;
            for (const QJsonValue &v : allR.value.toArray()) {
                if (m_pinnedNoteIds.contains(v.toObject().value(QStringLiteral("id")).toString())) {
                    pinnedArr.append(v);
                }
            }
            r.ok = true;
            r.value = pinnedArr;
        } else {
            r = allR;
        }
        break;
    }
    case SidebarFilter::Todos:
        r = m_client->call(QStringLiteral("list_todos"), {{QStringLiteral("include_completed"), m_showCompletedTodos}, {QStringLiteral("sort"), sortKey}});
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
    case SidebarFilter::Trash: {
        isTrash = true;
        QJsonArray combined;
        const JotResult fr = m_client->call(QStringLiteral("list_trashed_folders"));
        if (fr.ok) {
            for (const QJsonValue &fv : fr.value.toArray()) {
                QJsonObject fo = fv.toObject();
                fo.insert(QStringLiteral("item_kind"), QStringLiteral("folder"));
                const int cnt = fo.value(QStringLiteral("note_count")).toInt();
                fo.insert(QStringLiteral("excerpt"),
                          L("已删除笔记本 · %1 篇笔记（右键可还原）", "Deleted notebook · %1 notes (right-click to restore)").arg(cnt));
                combined.append(fo);
            }
        }
        const JotResult nr = m_client->call(QStringLiteral("list_trashed_notes"));
        if (nr.ok) {
            for (const QJsonValue &nv : nr.value.toArray()) {
                combined.append(nv);
            }
        }
        r.ok = true;
        r.value = combined;
        break;
    }
    }

    if (r.ok) {
        const QJsonArray arr = r.value.toArray();
        m_noteList->setNotes(arr, isTrash, false);
        if (!isTrash) {
            if (!m_pendingRestoreNoteId.isEmpty() && m_noteList->containsNoteId(m_pendingRestoreNoteId)) {
                const QString rid = m_pendingRestoreNoteId;
                m_pendingRestoreNoteId.clear();
                selectNote(rid, false);
            } else if (selectFirstOnSwitch) {
                m_pendingRestoreNoteId.clear();
                const QString firstId = m_noteList->firstNoteId();
                if (!firstId.isEmpty()) {
                    selectNote(firstId, true);
                } else {
                    clearEditor();
                }
            } else if (!m_activeNoteId.isEmpty() && m_noteList->containsNoteId(m_activeNoteId)) {
                m_noteList->setSelectedNoteId(m_activeNoteId);
            } else {
                m_pendingRestoreNoteId.clear();
                const QString firstId = m_noteList->firstNoteId();
                if (!firstId.isEmpty()) {
                    selectNote(firstId, false);
                } else {
                    clearEditor();
                }
            }
        } else if (!m_activeNoteId.isEmpty()) {
            m_noteList->setSelectedNoteId(m_activeNoteId);
        }
    }
}

void MainWindow::selectNote(const QString &noteId, bool recordHistory) {
    if (noteId.isEmpty() || noteId == m_activeNoteId) {
        return;
    }
    if (m_noteList && m_noteList->isFolderItem(noteId)) {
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

    m_titleEdit->setText(m_activeNote.value(QStringLiteral("title")).toString());
    m_updatedLabel->setText(DateFormatter::formatDateTime(
        m_activeNote.value(QStringLiteral("user_updated_time")).toInteger(
            m_activeNote.value(QStringLiteral("updated_time")).toInteger()
        ),
        m_settings.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD")),
        m_settings.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm"))
    ));
    m_conflictBanner->setVisible(m_activeNote.value(QStringLiteral("is_conflict")).toBool());
    refreshHeaderIcons();

    m_codeEditor->setMarkdownQuietly(m_currentMarkdown);
    if (m_layout == LayoutWysiwyg) {
        m_preview->releaseDocument();
        m_wysiwyg->loadFromMarkdown(m_currentMarkdown);
    } else if (m_layout == LayoutEditOnly) {
        m_preview->releaseDocument();
        m_wysiwyg->releaseDocument();
    } else {
        m_wysiwyg->releaseDocument();
        updatePreviewNow(true);
    }
    if (m_memTrimTimer) m_memTrimTimer->start();
    applySearchHighlightToEditors(!m_searchHighlightTerms.isEmpty());

    m_tagStatusBar->setTextStats(m_currentMarkdown);
    m_tagStatusBar->setSaveState({});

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

    ensureNoteTab(noteId, m_titleEdit->text());
    updateWysiwygNotice();
    refreshOutlinePanel();
    refreshBacklinksPanel();

    QSettings qs(QStringLiteral("JotLite"), QStringLiteral("JotLiteNative"));
    qs.setValue(QStringLiteral("lastActiveNoteId"), m_activeNoteId);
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
    m_conflictBanner->setVisible(false);
    m_titleEdit->clear();
    if (m_hdrNotebookBtn) m_hdrNotebookBtn->setVisible(false);
    m_updatedLabel->clear();
    m_codeEditor->setMarkdownQuietly({});
    m_preview->setRenderedHtml({});
    m_wysiwyg->loadFromMarkdown({});
    m_tagStatusBar->setNoteTags({});
    m_tagStatusBar->setTextStats({});
    if (m_outlinePanel) m_outlinePanel->clearContent();
    m_loadingNote = false;
}

void MainWindow::scheduleSave() {
    m_dirty = true;
    m_tagStatusBar->setSaveState({});
    m_saveTimer->start();
}

void MainWindow::flushPendingSave() {
    m_saveTimer->stop();
    if (!m_dirty || m_activeNoteId.isEmpty()) return;
    if (m_layout == LayoutWysiwyg && m_wysiwyg->hasUnsavedEdits()) {
        m_currentMarkdown = m_wysiwyg->exportMarkdown();
    }
    const QString prevTitle = m_activeNote.value(QStringLiteral("title")).toString();
    const QString newTitle = m_titleEdit->text();
    const JotResult r = m_client->call(QStringLiteral("save_note"), {
        {QStringLiteral("id"), m_activeNoteId},
        {QStringLiteral("title"), newTitle},
        {QStringLiteral("body"), m_currentMarkdown},
    });
    if (r.ok) {
        m_activeNote = r.value.toObject();
        m_dirty = false;
        m_tagStatusBar->setSaveState({});
        updateEditorTabTitle(m_activeNoteId, newTitle);
        // Avoid resetting the entire note list while silently autosaving body edits
        if (newTitle != prevTitle || m_sortField == QStringLiteral("updated_at")) {
            loadCurrentNoteList();
        }
    } else {
        m_tagStatusBar->setSaveState(L("保存失败", "Save error"), true);
    }
}

void MainWindow::updatePreviewNow(bool resetScroll) {
    refreshOutlinePanel();
    if (m_layout == LayoutEditOnly || m_layout == LayoutWysiwyg) return;
    const JotResult r = m_client->call(QStringLiteral("render_markdown_cmd"), {{QStringLiteral("markdown"), m_currentMarkdown}});
    if (r.ok) {
        m_syncingScroll = true;
        m_preview->setRenderedHtml(r.value.toObject().value(QStringLiteral("html")).toString(), resetScroll);
        m_syncingScroll = false;
        if (!resetScroll && m_layout == LayoutSplit) {
            syncMarkdownScroll(true);
        }
    }
}

void MainWindow::syncMarkdownScroll(bool fromEditor) {
    if (m_syncingScroll || m_loadingNote || m_layout != LayoutSplit) return;
    QScrollBar *edBar = m_codeEditor->verticalScrollBar();
    QScrollBar *pvBar = m_preview->verticalScrollBar();
    QScrollBar *srcBar = fromEditor ? edBar : pvBar;
    QScrollBar *dstBar = fromEditor ? pvBar : edBar;

    const int srcMax = srcBar->maximum();
    const int dstMax = dstBar->maximum();
    if (srcMax <= 0 || dstMax <= 0) return;

    const int srcVal = srcBar->value();
    if (srcVal <= 0) {
        m_syncingScroll = true;
        dstBar->setValue(0);
        m_syncingScroll = false;
        return;
    }
    if (srcVal >= srcMax) {
        m_syncingScroll = true;
        dstBar->setValue(dstMax);
        m_syncingScroll = false;
        return;
    }

    QTextDocument *edDoc = m_codeEditor->document();
    QTextDocument *pvDoc = m_preview->document();
    auto *edLayout = edDoc ? edDoc->documentLayout() : nullptr;
    auto *pvLayout = pvDoc ? pvDoc->documentLayout() : nullptr;
    if (!edLayout || !pvLayout || !pvDoc->rootFrame()) return;

    const qreal edMargin = edDoc->documentMargin();
    const qreal pvMargin = pvDoc->documentMargin();

    struct Anchor {
        qreal edY;
        qreal pvY;
    };
    QVector<Anchor> anchors;
    anchors.append({0.0, 0.0});

    const qreal edMaxF = static_cast<qreal>(edBar->maximum());
    const qreal pvMaxF = static_cast<qreal>(pvBar->maximum());
    auto pushPair = [&](qreal rawEdTop, qreal rawPvTop) {
        const qreal ey = qBound<qreal>(0.0, rawEdTop - edMargin, edMaxF);
        const qreal py = qBound<qreal>(0.0, rawPvTop - pvMargin, pvMaxF);
        if (ey >= anchors.last().edY && py >= anchors.last().pvY) {
            if (ey > anchors.last().edY || py > anchors.last().pvY) {
                anchors.append({ey, py});
            }
        }
    };

    static const QRegularExpression hrRe(QStringLiteral("^\\s*([-*_]\\s*){3,}$"));
    static const QRegularExpression delimRe(QStringLiteral("^\\s*\\|?\\s*:?-{3,}:?\\s*(\\|\\s*:?-{3,}:?\\s*)+\\|?\\s*$"));
    static const QRegularExpression headOrListRe(QStringLiteral("^(#{1,6}\\s+|\\s*([-*+]|\\d+\\.)\\s+|>)"));

    auto isEdTableRow = [&](const QTextBlock &b) {
        if (!b.isValid()) return false;
        const int st = b.userState();
        if (st > 0 && (st & MarkdownHighlighter::StateTableRow)) return true;
        const QString t = b.text().trimmed();
        return t.startsWith(QLatin1Char('|')) || delimRe.match(t).hasMatch();
    };

    QTextBlock eb = edDoc->begin();
    QTextFrame::iterator pvIt = pvDoc->rootFrame()->begin();

    while (eb.isValid() && !pvIt.atEnd()) {
        const QString line = eb.text();
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty()) {
            eb = eb.next();
            continue;
        }

        // 1. Fenced code block (renders as a 2-row borderless QTextTable card in MarkdownPreview)
        if (trimmed.startsWith(QStringLiteral("```"))) {
            const qreal eTop = edLayout->blockBoundingRect(eb).top();
            while (!pvIt.atEnd() && pvIt.currentBlock().isValid() && pvIt.currentBlock().text().trimmed().isEmpty()) {
                ++pvIt;
            }
            if (!pvIt.atEnd()) {
                if (auto *codeTbl = qobject_cast<QTextTable *>(pvIt.currentFrame())) {
                    pushPair(eTop, pvLayout->frameBoundingRect(codeTbl).top());
                    ++pvIt;
                } else if (QTextBlock pb = pvIt.currentBlock(); pb.isValid()) {
                    pushPair(eTop, pvLayout->blockBoundingRect(pb).top());
                    ++pvIt;
                }
            }
            eb = eb.next();
            while (eb.isValid() && !eb.text().trimmed().startsWith(QStringLiteral("```"))) {
                eb = eb.next();
            }
            if (eb.isValid()) eb = eb.next();
            continue;
        }

        // 1b. Callout blockquote (`> [!NOTE]` etc. -> 1-row 2-cell borderless QTextTable card in preview)
        static const QRegularExpression calloutStartRe(
            QStringLiteral("^>\\s*\\[!(?:NOTE|TIP|IMPORTANT|WARNING|CAUTION|INFO|HINT|WARN|DANGER)\\]"),
            QRegularExpression::CaseInsensitiveOption
        );
        if (calloutStartRe.match(trimmed).hasMatch()) {
            const qreal eTop = edLayout->blockBoundingRect(eb).top();
            while (!pvIt.atEnd() && pvIt.currentBlock().isValid() && pvIt.currentBlock().text().trimmed().isEmpty()) {
                ++pvIt;
            }
            if (!pvIt.atEnd()) {
                if (auto *cTbl = qobject_cast<QTextTable *>(pvIt.currentFrame())) {
                    pushPair(eTop, pvLayout->frameBoundingRect(cTbl).top());
                    ++pvIt;
                } else if (QTextBlock pb = pvIt.currentBlock(); pb.isValid()) {
                    pushPair(eTop, pvLayout->blockBoundingRect(pb).top());
                    ++pvIt;
                }
            }
            while (eb.isValid() && eb.text().trimmed().startsWith(QLatin1Char('>'))) {
                eb = eb.next();
            }
            continue;
        }

        // 1c. Explicit Markdown headings (`#`..`######`): re-lock directly to the matching preview heading block
        //     so tall images or HTML blocks never cause cumulative scroll drift!
        static const QRegularExpression mdHeadingRe(QStringLiteral("^#{1,6}\\s+"));
        if (mdHeadingRe.match(line).hasMatch()) {
            const qreal eTop = edLayout->blockBoundingRect(eb).top();
            QTextFrame::iterator probe = pvIt;
            while (!probe.atEnd()) {
                if (QTextBlock pb = probe.currentBlock(); pb.isValid() && pb.blockFormat().headingLevel() > 0) {
                    pushPair(eTop, pvLayout->blockBoundingRect(pb).top());
                    pvIt = probe;
                    ++pvIt;
                    break;
                }
                ++probe;
            }
            eb = eb.next();
            continue;
        }

        // 2. GFM Table: map EVERY table row on left to its exact QTextTable row on right!
        if (isEdTableRow(eb)) {
            QTextTable *tbl = qobject_cast<QTextTable *>(pvIt.currentFrame());
            if (!tbl) {
                // Advance pvIt if an empty placeholder block precedes the QTextTable
                while (!pvIt.atEnd() && !qobject_cast<QTextTable *>(pvIt.currentFrame())) {
                    if (pvIt.currentBlock().isValid() && pvIt.currentBlock().text().trimmed().isEmpty()) {
                        ++pvIt;
                    } else {
                        break;
                    }
                }
                if (!pvIt.atEnd()) tbl = qobject_cast<QTextTable *>(pvIt.currentFrame());
            }
            if (tbl && !(tbl->rows() == 1 && tbl->columns() == 1 && tbl->format().border() == 0.0)) {
                int r = 0;
                while (eb.isValid() && isEdTableRow(eb)) {
                    const QString rt = eb.text().trimmed();
                    if (!delimRe.match(rt).hasMatch() && r < tbl->rows()) {
                        const QTextTableCell cell = tbl->cellAt(r, 0);
                        if (cell.isValid()) {
                            const QTextBlock cb = cell.firstCursorPosition().block();
                            const qreal cellPad = cell.format().toTableCellFormat().topPadding();
                            pushPair(edLayout->blockBoundingRect(eb).top(),
                                     pvLayout->blockBoundingRect(cb).top() - cellPad);
                        }
                        ++r;
                    }
                    eb = eb.next();
                }
                ++pvIt;
                continue;
            }
        }

        // 3. Horizontal rule (`---` / `* * *`) -> synthetic 1x1 QTextTable in preview
        if (hrRe.match(trimmed).hasMatch()) {
            while (!pvIt.atEnd() && pvIt.currentBlock().isValid() && pvIt.currentBlock().text().trimmed().isEmpty()) {
                ++pvIt;
            }
            if (!pvIt.atEnd()) {
                if (auto *hrTbl = qobject_cast<QTextTable *>(pvIt.currentFrame())) {
                    const QTextBlock cb = hrTbl->cellAt(0, 0).firstCursorPosition().block();
                    pushPair(edLayout->blockBoundingRect(eb).top(), pvLayout->blockBoundingRect(cb).top());
                    ++pvIt;
                } else if (pvIt.currentBlock().isValid()) {
                    pushPair(edLayout->blockBoundingRect(eb).top(), pvLayout->blockBoundingRect(pvIt.currentBlock()).top());
                    ++pvIt;
                }
            }
            eb = eb.next();
            continue;
        }

        // 4. Heading / list item / blockquote / multi-line softbreak paragraph
        while (!pvIt.atEnd() && pvIt.currentBlock().isValid() && pvIt.currentBlock().text().trimmed().isEmpty()) {
            ++pvIt;
        }
        if (pvIt.atEnd()) break;

        if (QTextBlock pb = pvIt.currentBlock(); pb.isValid()) {
            const QRectF pvRect = pvLayout->blockBoundingRect(pb);
            if (headOrListRe.match(line).hasMatch()) {
                pushPair(edLayout->blockBoundingRect(eb).top(), pvRect.top());
                eb = eb.next();
                ++pvIt;
            } else {
                // Collect consecutive plain prose lines belonging to this <p>
                QVector<QTextBlock> paraLines;
                while (eb.isValid()) {
                    const QString t = eb.text();
                    const QString tr = t.trimmed();
                    if (tr.isEmpty() || tr.startsWith(QStringLiteral("```")) ||
                        isEdTableRow(eb) || hrRe.match(tr).hasMatch() ||
                        (!paraLines.isEmpty() && headOrListRe.match(t).hasMatch())) {
                        break;
                    }
                    paraLines.append(eb);
                    eb = eb.next();
                }
                const int k = paraLines.size();
                for (int j = 0; j < k; ++j) {
                    const qreal frac = static_cast<qreal>(j) / static_cast<qreal>(k);
                    pushPair(edLayout->blockBoundingRect(paraLines[j]).top(),
                             pvRect.top() + pvRect.height() * frac);
                }
                ++pvIt;
            }
        } else {
            ++pvIt;
        }
    }

    anchors.append({edMaxF, pvMaxF});

    const qreal s = static_cast<qreal>(srcVal);
    qreal mapped = 0.0;
    for (int i = 0; i + 1 < anchors.size(); ++i) {
        const qreal s0 = fromEditor ? anchors[i].edY : anchors[i].pvY;
        const qreal s1 = fromEditor ? anchors[i + 1].edY : anchors[i + 1].pvY;
        const qreal d0 = fromEditor ? anchors[i].pvY : anchors[i].edY;
        const qreal d1 = fromEditor ? anchors[i + 1].pvY : anchors[i + 1].edY;
        if (s >= s0 && s <= s1) {
            const qreal span = s1 - s0;
            const qreal t = (span > 0.001) ? ((s - s0) / span) : 0.0;
            mapped = d0 + t * (d1 - d0);
            break;
        }
    }

    m_syncingScroll = true;
    dstBar->setValue(qBound(0, qRound(mapped), dstMax));
    m_syncingScroll = false;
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
        m_wysiwyg->releaseDocument();
        m_editorStack->setCurrentIndex(0);
        m_codeEditor->setVisible(layout != LayoutPreviewOnly);
        m_preview->setVisible(layout != LayoutEditOnly);
        m_toolbar->setWysiwygMode(false);
        if (layout == LayoutEditOnly) {
            m_preview->releaseDocument();
        } else {
            updatePreviewNow(true);
        }
    }
    if (m_memTrimTimer) m_memTrimTimer->start();

    if (m_layoutSplitAct) m_layoutSplitAct->setChecked(layout == LayoutSplit);
    if (m_layoutEditAct) m_layoutEditAct->setChecked(layout == LayoutEditOnly);
    if (m_layoutPreviewAct) m_layoutPreviewAct->setChecked(layout == LayoutPreviewOnly);
    if (m_layoutWysiwygAct) m_layoutWysiwygAct->setChecked(layout == LayoutWysiwyg);
    updateWysiwygNotice();
    refreshHeaderIcons();
}

void MainWindow::cycleEditorLayout() {
    // Toggle cleanly between Split and Preview as preferred by user
    if (m_layout == LayoutSplit) setEditorLayout(LayoutPreviewOnly);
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

bool MainWindow::promptAndResizeImage(QImage &img, const QString &label) {
    const int maxDim = qBound(320, m_settings.value(QStringLiteral("image_max_dimension")).toInt(1920), 8192);
    if (img.width() <= maxDim && img.height() <= maxDim) {
        return true;
    }
    const QString mode = m_settings.contains(QStringLiteral("image_resizing"))
        ? m_settings.value(QStringLiteral("image_resizing")).toString(QStringLiteral("ask"))
        : m_settings.value(QStringLiteral("image_resize_mode")).toString(QStringLiteral("ask"));

    if (mode == QStringLiteral("never") || mode == QStringLiteral("neverResize")) {
        return true;
    }
    if (mode == QStringLiteral("always") || mode == QStringLiteral("alwaysResize")) {
        img = img.scaled(maxDim, maxDim, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return true;
    }

    // Default: "ask" (matches upstream Joplin `shim-init-node.ts` alwaysAsk dialog)
    QString msg = L("即将附加一张大图（%1×%2 像素）", "You are about to attach a large image (%1×%2 pixels)")
                      .arg(img.width())
                      .arg(img.height());
    if (!label.isEmpty()) {
        msg = label + QStringLiteral("\n") + msg;
    }
    msg += L("。\n是否在附加前将其缩放至 %1 像素？\n\n（可在「选项 → 笔记 → 压缩大图」中修改或关闭此提示）",
             ".\nWould you like to resize it down to %1 pixels before attaching it?\n\n(You may disable this prompt in Options → Note → Resize large images)")
               .arg(maxDim);

    QMessageBox box(QMessageBox::Question, L("压缩大图", "Resize Large Image"), msg, QMessageBox::NoButton, this);
    QPushButton *yesBtn = box.addButton(L("是（压缩）", "Yes (Resize)"), QMessageBox::AcceptRole);
    QPushButton *noBtn = box.addButton(L("否（保留原图）", "No (Keep Original)"), QMessageBox::NoRole);
    QPushButton *cancelBtn = box.addButton(L("取消", "Cancel"), QMessageBox::RejectRole);
    box.setDefaultButton(yesBtn);
    box.exec();

    if (box.clickedButton() == cancelBtn || box.clickedButton() == nullptr) {
        return false;
    }
    if (box.clickedButton() == yesBtn) {
        img = img.scaled(maxDim, maxDim, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    Q_UNUSED(noBtn);
    return true;
}

void MainWindow::handleAttachImage(const QImage &img) {
    if (m_activeNoteId.isEmpty() || img.isNull()) return;
    QImage finalImg = img;
    if (!promptAndResizeImage(finalImg)) {
        return;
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
    const int maxDim = qBound(320, m_settings.value(QStringLiteral("image_max_dimension")).toInt(1920), 8192);
    const QString mode = m_settings.contains(QStringLiteral("image_resizing"))
        ? m_settings.value(QStringLiteral("image_resizing")).toString(QStringLiteral("ask"))
        : m_settings.value(QStringLiteral("image_resize_mode")).toString(QStringLiteral("ask"));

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
        if ((ext == "png" || ext == "jpg" || ext == "jpeg") &&
            mode != QStringLiteral("never") && mode != QStringLiteral("neverResize")) {
            QImageReader reader(p);
            reader.setAutoTransform(true);
            const QSize sz = reader.size();
            if (sz.isValid() && (sz.width() > maxDim || sz.height() > maxDim)) {
                QImage loaded = reader.read();
                if (!loaded.isNull()) {
                    const QSize origSz = loaded.size();
                    if (!promptAndResizeImage(loaded, fi.fileName())) {
                        continue; // user cancelled this image
                    }
                    if (loaded.size() != origSz) {
                        QByteArray outBytes;
                        QBuffer buf(&outBytes);
                        buf.open(QIODevice::WriteOnly);
                        const char *fmt = (ext == "png") ? "PNG" : "JPEG";
                        loaded.save(&buf, fmt, (ext == "png") ? -1 : 90);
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
            r = m_client->call(QStringLiteral("attach_file_path"), {
                {QStringLiteral("path"), p},
                {QStringLiteral("mime"), mime},
            });
        }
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

void MainWindow::focusNewNoteTarget(bool isTodo) {
    const QString key = isTodo ? QStringLiteral("new_todo_focus") : QStringLiteral("new_note_focus");
    const QString target = m_settings.value(key).toString(QStringLiteral("title"));
    if (target == QStringLiteral("body")) {
        if (m_layout == LayoutWysiwyg) m_wysiwyg->setFocus();
        else {
            if (m_layout == LayoutPreviewOnly) setEditorLayout(LayoutSplit);
            m_codeEditor->setFocus();
        }
    } else {
        m_titleEdit->setFocus();
    }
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
        focusNewNoteTarget(false);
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
        focusNewNoteTarget(true);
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
            refreshHeaderIcons();
        }
        refreshAll(true);
    }
}

void MainWindow::handleSetTodoAlarm(const QString &noteId) {
    const JotResult gr = m_client->call(QStringLiteral("get_note"), {{QStringLiteral("id"), noteId}});
    if (!gr.ok || gr.value.isNull()) return;
    const QJsonObject note = gr.value.toObject();
    const qint64 existingDue = note.value(QStringLiteral("todo_due")).toInteger();

    QDialog dlg(this);
    dlg.setWindowTitle(L("设置待办提醒", "Set To-Do Alarm"));
    dlg.setMinimumWidth(320);
    auto *lay = new QVBoxLayout(&dlg);
    lay->setSpacing(10);
    lay->addWidget(new QLabel(L("选择提醒日期与时间：", "Alarm date & time:"), &dlg));

    auto *dtEdit = new QDateTimeEdit(&dlg);
    dtEdit->setCalendarPopup(true);
    dtEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm"));
    dtEdit->setDateTime(existingDue > 0 ? QDateTime::fromMSecsSinceEpoch(existingDue)
                                        : QDateTime::currentDateTime().addSecs(3600));
    lay->addWidget(dtEdit);

    auto *snoozeRow = new QHBoxLayout();
    snoozeRow->setSpacing(6);
    auto addSnooze = [&](const QString &label, qint64 addSecs) {
        auto *b = new QPushButton(label, &dlg);
        b->setStyleSheet(QStringLiteral("padding: 3px 8px; font-size: 11px;"));
        connect(b, &QPushButton::clicked, &dlg, [dtEdit, addSecs]() {
            dtEdit->setDateTime(QDateTime::currentDateTime().addSecs(addSecs));
        });
        snoozeRow->addWidget(b);
    };
    addSnooze(L("+10 分钟", "+10 min"), 600);
    addSnooze(L("+1 小时", "+1 hour"), 3600);
    addSnooze(L("明天此时", "Tomorrow"), 86400);
    snoozeRow->addStretch();
    lay->addLayout(snoozeRow);

    auto *btnRow = new QHBoxLayout();
    auto *clearBtn = new QPushButton(L("清除提醒", "Clear alarm"), &dlg);
    clearBtn->setEnabled(existingDue > 0);
    auto *cancelBtn = new QPushButton(L("取消", "Cancel"), &dlg);
    auto *okBtn = new QPushButton(L("保存提醒", "Save alarm"), &dlg);
    okBtn->setProperty("primary", true);
    btnRow->addWidget(clearBtn);
    btnRow->addStretch();
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    lay->addLayout(btnRow);

    int action = 0; // 1 = save, 2 = clear
    connect(okBtn, &QPushButton::clicked, &dlg, [&]() { action = 1; dlg.accept(); });
    connect(clearBtn, &QPushButton::clicked, &dlg, [&]() { action = 2; dlg.accept(); });
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted || action == 0) return;

    QJsonObject payload{
        {QStringLiteral("id"), noteId},
        {QStringLiteral("is_todo"), true},
    };
    if (action == 1) {
        payload.insert(QStringLiteral("todo_due"), dtEdit->dateTime().toMSecsSinceEpoch());
    } else {
        payload.insert(QStringLiteral("todo_due"), QJsonValue::Null);
    }
    const JotResult sr = m_client->call(QStringLiteral("save_note"), payload);
    if (sr.ok) {
        if (noteId == m_activeNoteId) {
            m_activeNote = sr.value.toObject();
            refreshHeaderIcons();
        }
        refreshAll(true);
    }
}

void MainWindow::checkDueTodoAlarms() {
    if (!m_client || !m_client->isOpen() || !m_tray) return;
    const JotResult r = m_client->call(QStringLiteral("list_due_todos"));
    if (!r.ok) return;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    for (const QJsonValue &v : r.value.toArray()) {
        const QJsonObject n = v.toObject();
        const qint64 due = n.value(QStringLiteral("todo_due")).toInteger();
        if (due <= 0 || due > nowMs) continue;
        const QString id = n.value(QStringLiteral("id")).toString();
        const QString key = QStringLiteral("%1|%2").arg(id).arg(due);
        if (m_notifiedAlarmKeys.contains(key)) continue;
        m_notifiedAlarmKeys.insert(key);
        // Only pop notifications for alarms due within the past 24 hours (avoid flooding on old overdue tasks)
        if (nowMs - due <= 24LL * 3600LL * 1000LL) {
            QString title = n.value(QStringLiteral("title")).toString().trimmed();
            if (title.isEmpty()) title = L("无标题待办", "Untitled to-do");
            m_lastNotifiedAlarmNoteId = id;
            m_tray->showNotification(L("JotLite 待办提醒", "JotLite To-Do Alarm"), title);
        }
    }
}

void MainWindow::handleDuplicateNote(const QString &noteId) {
    flushPendingSave();
    const JotResult r = m_client->call(QStringLiteral("duplicate_note"), {{QStringLiteral("id"), noteId}});
    if (r.ok) {
        const QString newId = r.value.toObject().value(QStringLiteral("id")).toString();
        refreshAll(false);
        if (!newId.isEmpty()) selectNote(newId, true);
    }
}

void MainWindow::handleRevealInNotebook(const QString &noteId) {
    const JotResult r = m_client->call(QStringLiteral("get_note"), {{QStringLiteral("id"), noteId}});
    if (!r.ok || r.value.isNull()) return;
    const QString fid = r.value.toObject().value(QStringLiteral("parent_id")).toString();
    if (fid.isEmpty()) return;
    QString folderLabel;
    for (const QJsonValue &v : m_folders) {
        const QJsonObject f = v.toObject();
        if (f.value(QStringLiteral("id")).toString() == fid) {
            folderLabel = f.value(QStringLiteral("title")).toString();
            break;
        }
    }
    m_noteList->clearSearch();
    m_searchQuery.clear();
    m_filter = {SidebarFilter::Folder, fid, folderLabel};
    m_sidebar->setActiveFilter(m_filter);
    loadCurrentNoteList();
    selectNote(noteId, true);
}

void MainWindow::handleMoveNotesToFolder(const QStringList &noteIds, const QString &folderId) {
    if (noteIds.isEmpty() || folderId.isEmpty()) return;
    flushPendingSave();
    for (const QString &nid : noteIds) {
        const JotResult r = m_client->call(QStringLiteral("save_note"), {
            {QStringLiteral("id"), nid},
            {QStringLiteral("parent_id"), folderId},
        });
        if (r.ok && nid == m_activeNoteId) {
            m_activeNote = r.value.toObject();
        }
    }
    refreshAll(true);
}

void MainWindow::promptMoveNotesToFolder(const QStringList &noteIds) {
    if (noteIds.isEmpty() || m_folders.isEmpty()) return;

    struct FolderEntry {
        QString id;
        QString path;
        int count;
    };
    QList<FolderEntry> entries;
    entries.reserve(m_folders.size());
    for (const QJsonValue &v : m_folders) {
        const QJsonObject f = v.toObject();
        const QString fid = f.value(QStringLiteral("id")).toString();
        if (fid.isEmpty()) continue;
        QString path = buildFolderDisplayPath(fid);
        if (path.isEmpty()) path = f.value(QStringLiteral("title")).toString();
        entries.append({fid, path, f.value(QStringLiteral("note_count")).toInt()});
    }
    const QCollator col = JoplinSort::makeCollator();
    std::stable_sort(entries.begin(), entries.end(), [&](const FolderEntry &a, const FolderEntry &b) {
        return JoplinSort::compareNatural(a.path, b.path, col) < 0;
    });

    QDialog dlg(this);
    dlg.setWindowTitle(L("移动到笔记本", "Move to Notebook"));
    dlg.resize(440, 380);
    auto *lay = new QVBoxLayout(&dlg);
    lay->setSpacing(8);

    auto *filterEdit = new QLineEdit(&dlg);
    filterEdit->setPlaceholderText(L("输入关键词筛选笔记本（支持父级 / 子级）…", "Filter notebooks by path…"));
    filterEdit->setClearButtonEnabled(true);
    lay->addWidget(filterEdit);

    auto *list = new QListWidget(&dlg);
    list->setIconSize(QSize(14, 14));
    const QIcon folderIc = IconProvider::icon(QStringLiteral("folder"), QColor(m_palette.accent), 14);
    auto populate = [&](const QString &q) {
        list->clear();
        const QString low = q.trimmed().toLower();
        for (const auto &e : entries) {
            if (!low.isEmpty() && !e.path.toLower().contains(low)) continue;
            auto *it = new QListWidgetItem(folderIc, QStringLiteral("%1   (%2)").arg(e.path).arg(e.count), list);
            it->setData(Qt::UserRole, e.id);
        }
        if (list->count() > 0) list->setCurrentRow(0);
    };
    populate({});
    connect(filterEdit, &QLineEdit::textChanged, &dlg, populate);
    connect(filterEdit, &QLineEdit::returnPressed, &dlg, &QDialog::accept);
    connect(list, &QListWidget::itemDoubleClicked, &dlg, [&dlg](QListWidgetItem *) { dlg.accept(); });
    lay->addWidget(list, 1);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    btns->button(QDialogButtonBox::Ok)->setText(L("移动", "Move"));
    btns->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    btns->button(QDialogButtonBox::Cancel)->setText(L("取消", "Cancel"));
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(btns);

    filterEdit->setFocus();
    if (dlg.exec() != QDialog::Accepted) return;
    if (auto *cur = list->currentItem()) {
        handleMoveNotesToFolder(noteIds, cur->data(Qt::UserRole).toString());
    }
}

void MainWindow::handleAddTagToNotes(const QStringList &noteIds, const QString &tagTitle) {
    const QString t = tagTitle.trimmed();
    if (noteIds.isEmpty() || t.isEmpty()) return;
    for (const QString &nid : noteIds) {
        m_client->call(QStringLiteral("add_tag_to_note"), {
            {QStringLiteral("note_id"), nid},
            {QStringLiteral("title"), t},
        });
    }
    refreshAll(true);
    if (!m_activeNoteId.isEmpty() && noteIds.contains(m_activeNoteId)) {
        const JotResult nt = m_client->call(QStringLiteral("get_note_tags"), {{QStringLiteral("note_id"), m_activeNoteId}});
        if (nt.ok) m_tagStatusBar->setNoteTags(nt.value.toArray());
    }
}

void MainWindow::promptAddTagToNotes(const QStringList &noteIds) {
    if (noteIds.isEmpty()) return;

    struct TagEntry {
        QString title;
        int count;
    };
    QList<TagEntry> tags;
    tags.reserve(m_tags.size());
    for (const QJsonValue &v : m_tags) {
        const QJsonObject t = v.toObject();
        const QString title = t.value(QStringLiteral("title")).toString().trimmed();
        if (!title.isEmpty()) {
            tags.append({title, t.value(QStringLiteral("note_count")).toInt()});
        }
    }
    const QCollator col = JoplinSort::makeCollator();
    std::stable_sort(tags.begin(), tags.end(), [&](const TagEntry &a, const TagEntry &b) {
        return JoplinSort::compareNatural(a.title, b.title, col) < 0;
    });

    QDialog dlg(this);
    dlg.setWindowTitle(noteIds.size() > 1 ? L("批量添加标签", "Add Tag to Notes") : L("添加标签", "Add Tag"));
    dlg.resize(400, 360);
    auto *lay = new QVBoxLayout(&dlg);
    lay->setSpacing(8);

    auto *input = new QLineEdit(&dlg);
    input->setPlaceholderText(L("输入已有标签筛选，或直接输入新标签名回车…", "Filter existing tags or type a new tag name…"));
    input->setClearButtonEnabled(true);
    lay->addWidget(input);

    auto *list = new QListWidget(&dlg);
    list->setIconSize(QSize(13, 13));
    const QIcon tagIc = IconProvider::icon(QStringLiteral("tag"), QColor(m_palette.accent), 13);
    auto populate = [&](const QString &q) {
        list->clear();
        const QString trimmed = q.trimmed();
        const QString low = trimmed.toLower();
        bool exactExists = false;
        for (const auto &t : tags) {
            if (t.title.compare(trimmed, Qt::CaseInsensitive) == 0) exactExists = true;
            if (!low.isEmpty() && !t.title.toLower().contains(low)) continue;
            auto *it = new QListWidgetItem(tagIc, QStringLiteral("#%1   (%2)").arg(t.title).arg(t.count), list);
            it->setData(Qt::UserRole, t.title);
        }
        if (!trimmed.isEmpty() && !exactExists) {
            auto *newIt = new QListWidgetItem(
                IconProvider::icon(QStringLiteral("plus"), QColor(m_palette.accent), 13),
                L("新建并添加标签「%1」", "Create & add tag \"%1\"").arg(trimmed)
            );
            newIt->setData(Qt::UserRole, trimmed);
            list->insertItem(0, newIt);
        }
        if (list->count() > 0) list->setCurrentRow(0);
    };
    populate({});
    connect(input, &QLineEdit::textChanged, &dlg, populate);
    connect(input, &QLineEdit::returnPressed, &dlg, &QDialog::accept);
    connect(list, &QListWidget::itemDoubleClicked, &dlg, [&dlg](QListWidgetItem *) { dlg.accept(); });
    lay->addWidget(list, 1);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    btns->button(QDialogButtonBox::Ok)->setText(L("添加", "Add"));
    btns->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    btns->button(QDialogButtonBox::Cancel)->setText(L("取消", "Cancel"));
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(btns);

    input->setFocus();
    if (dlg.exec() != QDialog::Accepted) return;
    QString chosen;
    if (auto *cur = list->currentItem()) {
        chosen = cur->data(Qt::UserRole).toString().trimmed();
    } else {
        chosen = input->text().trimmed();
    }
    if (!chosen.isEmpty()) {
        handleAddTagToNotes(noteIds, chosen);
    }
}

void MainWindow::handleExportNotesBatch(const QStringList &noteIds) {
    if (noteIds.isEmpty()) return;
    const QString dir = QFileDialog::getExistingDirectory(this, L("选择批量导出目录", "Choose Export Directory"));
    if (dir.isEmpty()) return;
    flushPendingSave();
    int exported = 0;
    for (const QString &nid : noteIds) {
        const JotResult er = m_client->call(QStringLiteral("export_note_md_cmd"), {
            {QStringLiteral("note_id"), nid},
            {QStringLiteral("output_dir"), dir},
        });
        if (er.ok) ++exported;
    }
    QMessageBox::information(this, L("批量导出完成", "Batch Export Done"),
                             L("已导出 %1 篇 Markdown 笔记。", "Exported %1 Markdown notes.").arg(exported));
}

void MainWindow::handleTrashNotes(const QStringList &noteIds) {
    if (noteIds.isEmpty()) return;
    for (const QString &nid : noteIds) {
        m_client->call(QStringLiteral("trash_note"), {{QStringLiteral("id"), nid}});
        removeNoteTabById(nid);
        if (nid == m_activeNoteId) clearEditor();
    }
    refreshAll(false);
}

void MainWindow::handleTrashNote(const QString &noteId) {
    const JotResult r = m_client->call(QStringLiteral("trash_note"), {{QStringLiteral("id"), noteId}});
    if (r.ok) {
        removeNoteTabById(noteId);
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
        removeNoteTabById(noteId);
        if (noteId == m_activeNoteId) clearEditor();
        refreshAll(false);
    }
}

void MainWindow::handleRestoreFolder(const QString &folderId) {
    const JotResult r = m_client->call(QStringLiteral("restore_folder"), {{QStringLiteral("id"), folderId}});
    if (!r.ok) {
        QMessageBox::warning(this, L("还原失败", "Restore failed"), r.error);
        return;
    }
    refreshAll(false);
}

void MainWindow::handlePurgeFolder(const QString &folderId) {
    if (QMessageBox::warning(this, L("彻底删除笔记本", "Permanently Delete Notebook"),
                             L("确定永久删除此笔记本及其内全部回收站笔记？此操作无法撤销。",
                               "Permanently delete this notebook and all its trashed notes? This cannot be undone."),
                             QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    const JotResult r = m_client->call(QStringLiteral("purge_folder"), {{QStringLiteral("id"), folderId}});
    if (r.ok) {
        clearEditor();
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

void MainWindow::handleCompareActiveConflict() {
    if (m_activeNoteId.isEmpty()) return;
    flushPendingSave();
    const QString origId = m_activeNote.value(QStringLiteral("conflict_original_id")).toString();
    QJsonObject origNote;
    bool hasOriginal = false;
    if (!origId.isEmpty()) {
        const JotResult r = m_client->call(QStringLiteral("get_note"), {{QStringLiteral("id"), origId}});
        if (r.ok && r.value.isObject()) {
            origNote = r.value.toObject();
            hasOriginal = true;
        }
    }

    QDialog dlg(this);
    dlg.setWindowTitle(L("同步冲突对比与合并", "Compare & Resolve Sync Conflict"));
    dlg.resize(860, 560);
    auto *root = new QVBoxLayout(&dlg);
    root->setSpacing(8);

    auto *legend = new QLabel(
        hasOriginal
            ? L("<span style='background:#fde8e8;color:#9b1c1c;padding:2px 6px;'>- 原笔记（远端版本）</span> "
                "<span style='background:#def7ec;color:#03543f;padding:2px 6px;'>+ 当前冲突副本（本地版本）</span>",
                "<span style='background:#fde8e8;color:#9b1c1c;padding:2px 6px;'>- Original note (remote)</span> "
                "<span style='background:#def7ec;color:#03543f;padding:2px 6px;'>+ Conflict copy (local)</span>")
            : L("未找到对应的原笔记（可能已在其他设备被删除）。您可以保留此副本为普通笔记，或直接删除。",
                "Original note was not found (it may have been deleted on another device). You can keep this copy as a normal note or delete it."),
        &dlg
    );
    legend->setWordWrap(true);
    root->addWidget(legend);

    auto *viewer = new QTextBrowser(&dlg);
    viewer->setOpenExternalLinks(false);
    viewer->setFont(QFont(QStringLiteral("Consolas"), 10));
    const QString confFull = m_activeNote.value(QStringLiteral("title")).toString()
        + QStringLiteral("\n\n") + m_currentMarkdown;
    if (hasOriginal) {
        const QString origFull = origNote.value(QStringLiteral("title")).toString()
            + QStringLiteral("\n\n") + origNote.value(QStringLiteral("body")).toString();
        viewer->setHtml(HistoryDialog::buildLineDiffHtml(
            origFull, confFull, L("冲突副本与原笔记内容完全一致。", "Conflict copy is identical to original note.")
        ));
    } else {
        viewer->setPlainText(confFull);
    }
    root->addWidget(viewer, 1);

    auto *btns = new QHBoxLayout();
    if (hasOriginal) {
        auto *overwriteBtn = new QPushButton(L("用冲突副本覆盖原笔记", "Overwrite original with conflict"), &dlg);
        overwriteBtn->setProperty("primary", true);
        overwriteBtn->setToolTip(L("会自动先为原笔记保存历史版本快照，再用当前冲突副本覆盖原笔记并删除副本",
                                   "Saves a revision snapshot of the original first, then replaces it and removes the conflict copy"));
        connect(overwriteBtn, &QPushButton::clicked, &dlg, [this, &dlg, origId]() {
            const JotResult r = m_client->call(QStringLiteral("overwrite_note_from_conflict"), {{QStringLiteral("id"), m_activeNoteId}});
            if (!r.ok) {
                QMessageBox::warning(&dlg, L("合并失败", "Merge failed"), r.error);
                return;
            }
            dlg.accept();
            clearEditor();
            refreshAll(false);
            if (!origId.isEmpty()) selectNote(origId, true);
        });
        btns->addWidget(overwriteBtn);

        auto *keepOrigBtn = new QPushButton(L("保留原笔记，删除此副本", "Keep original & delete copy"), &dlg);
        keepOrigBtn->setProperty("danger", true);
        connect(keepOrigBtn, &QPushButton::clicked, &dlg, [this, &dlg, origId]() {
            const JotResult r = m_client->call(QStringLiteral("purge_note"), {{QStringLiteral("id"), m_activeNoteId}});
            if (!r.ok) {
                QMessageBox::warning(&dlg, L("删除失败", "Delete failed"), r.error);
                return;
            }
            dlg.accept();
            clearEditor();
            refreshAll(false);
            if (!origId.isEmpty()) selectNote(origId, true);
        });
        btns->addWidget(keepOrigBtn);
    }

    auto *keepBothBtn = new QPushButton(L("保留两篇（移出冲突区）", "Keep both"), &dlg);
    connect(keepBothBtn, &QPushButton::clicked, &dlg, [this, &dlg]() {
        dlg.accept();
        handleResolveActiveConflict();
    });
    btns->addWidget(keepBothBtn);
    btns->addStretch();

    auto *closeBtn = new QPushButton(L("取消", "Cancel"), &dlg);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    btns->addWidget(closeBtn);
    root->addLayout(btns);

    dlg.exec();
}

void MainWindow::handleNoteContextMenu(const QString &noteId, const QPoint &globalPos) {
    QMenu menu(this);
    QStringList selected = m_noteList->selectedNoteIds();
    if (!selected.contains(noteId)) {
        selected = {noteId};
    }

    if (m_filter.kind == SidebarFilter::Trash) {
        if (m_noteList && m_noteList->isFolderItem(noteId)) {
            menu.addAction(L("还原整个笔记本", "Restore notebook"), [this, noteId]() { handleRestoreFolder(noteId); });
            menu.addAction(L("彻底删除笔记本", "Delete notebook permanently"), [this, noteId]() { handlePurgeFolder(noteId); });
            menu.exec(globalPos);
            return;
        }
        if (selected.size() > 1) {
            menu.addAction(L("批量恢复 (%1 项)", "Restore %1 items").arg(selected.size()), [this, selected]() {
                for (const QString &id : selected) {
                    if (m_noteList && m_noteList->isFolderItem(id)) {
                        m_client->call(QStringLiteral("restore_folder"), {{QStringLiteral("id"), id}});
                    } else {
                        m_client->call(QStringLiteral("restore_note"), {{QStringLiteral("id"), id}});
                    }
                }
                refreshAll(true);
            });
            menu.addAction(L("批量彻底删除 (%1 项)", "Delete %1 items permanently").arg(selected.size()), [this, selected]() {
                if (QMessageBox::warning(this, L("彻底删除", "Permanently Delete"),
                                         L("确定永久删除选中的 %1 项？", "Permanently delete %1 selected items?").arg(selected.size()),
                                         QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
                for (const QString &id : selected) {
                    if (m_noteList && m_noteList->isFolderItem(id)) {
                        m_client->call(QStringLiteral("purge_folder"), {{QStringLiteral("id"), id}});
                    } else {
                        m_client->call(QStringLiteral("purge_note"), {{QStringLiteral("id"), id}});
                    }
                    if (id == m_activeNoteId) clearEditor();
                }
                refreshAll(false);
            });
        } else {
            menu.addAction(L("恢复笔记", "Restore"), [this, noteId]() { handleRestoreNote(noteId); });
            menu.addAction(L("彻底删除", "Delete permanently"), [this, noteId]() { handlePurgeNote(noteId); });
        }
        menu.exec(globalPos);
        return;
    }

    if (selected.size() > 1) {
        QAction *hdr = menu.addAction(L("已选中 %1 篇笔记", "%1 notes selected").arg(selected.size()));
        hdr->setEnabled(false);
        menu.addSeparator();
        menu.addAction(L("移动到笔记本…", "Move to notebook…"), [this, selected]() { promptMoveNotesToFolder(selected); });
        menu.addAction(L("添加标签…", "Add tag…"), [this, selected]() { promptAddTagToNotes(selected); });
        menu.addAction(L("批量移除标签…", "Remove tag…"), [this, selected]() { promptRemoveTagFromNotes(selected); });
        menu.addAction(L("合并选中笔记…", "Merge selected notes…"), [this, selected]() { handleMergeNotes(selected); });
        menu.addSeparator();
        menu.addAction(L("批量导出 Markdown…", "Export as Markdown…"), [this, selected]() { handleExportNotesBatch(selected); });
        menu.addAction(L("批量导出 PDF…", "Export as PDF…"), [this, selected]() { handleExportPdfBatch(selected, L("笔记合集", "notes-export")); });
        menu.addSeparator();
        menu.addAction(L("移至回收站", "Move to trash"), [this, selected]() { handleTrashNotes(selected); });
        menu.exec(globalPos);
        return;
    }

    selectNote(noteId, true);
    const bool isPinned = m_pinnedNoteIds.contains(noteId);
    menu.addAction(isPinned ? L("取消置顶", "Unpin note") : L("置顶笔记", "Pin note to top"), [this, noteId]() {
        handleTogglePinNote(noteId);
    });
    menu.addAction(L("在新窗口中打开", "Open in new window"), [this, noteId]() { handleOpenInNewWindow(noteId); });
    menu.addAction(L("在外部编辑器中打开", "Open in external editor"), [this]() { handleToggleExternalEditor(); });
    menu.addSeparator();
    menu.addAction(L("移动到笔记本…", "Move to notebook…"), [this, noteId]() { promptMoveNotesToFolder({noteId}); });
    menu.addAction(L("复制笔记", "Duplicate"), [this, noteId]() { handleDuplicateNote(noteId); });
    menu.addAction(L("在所属笔记本中显示", "Reveal in notebook"), [this, noteId]() { handleRevealInNotebook(noteId); });
    menu.addSeparator();
    menu.addAction(L("切换待办完成状态", "Toggle To-Do"), [this, noteId]() { handleToggleTodo(noteId); });
    menu.addAction(L("设置待办提醒…", "Set to-do alarm…"), [this, noteId]() { handleSetTodoAlarm(noteId); });
    menu.addAction(L("复制 Markdown 内部链接", "Copy Markdown link"), [this, noteId]() {
        handleCopyMarkdownLink(noteId, m_titleEdit->text());
    });
    menu.addSeparator();
    menu.addAction(L("笔记历史版本", "History"), [this]() { handleOpenHistory(); });
    menu.addAction(L("公开分享", "Share"), [this]() { handleOpenShare(); });
    menu.addAction(L("笔记属性", "Properties"), [this]() { handleOpenProperties(); });
    menu.addAction(L("导出为 Markdown…", "Export Markdown…"), [this, noteId]() { handleExportNote("md", noteId); });
    menu.addSeparator();
    menu.addAction(L("移至回收站", "Move to trash"), [this, noteId]() { handleTrashNote(noteId); });
    menu.exec(globalPos);
}

void MainWindow::handleGotoAnything() {
    GotoAnythingDialog dlg(m_client, m_folders, m_tags, m_palette, this);
    if (dlg.exec() != QDialog::Accepted || dlg.selectedId().isEmpty()) return;
    if (dlg.selectedKind() == GotoAnythingDialog::Folder) {
        m_noteList->clearSearch();
        m_searchQuery.clear();
        m_filter = {SidebarFilter::Folder, dlg.selectedId(), dlg.selectedLabel()};
        m_sidebar->setActiveFilter(m_filter);
        loadCurrentNoteList();
    } else if (dlg.selectedKind() == GotoAnythingDialog::Tag) {
        m_noteList->clearSearch();
        m_searchQuery.clear();
        m_filter = {SidebarFilter::Tag, dlg.selectedId(), dlg.selectedLabel()};
        m_sidebar->setActiveFilter(m_filter);
        loadCurrentNoteList();
    } else {
        selectNote(dlg.selectedId(), true);
    }
}

void MainWindow::handleOpenInNewWindow(const QString &noteId) {
    if (noteId.isEmpty()) return;
    flushPendingSave();
    if (auto existing = m_noteWindows.value(noteId); existing) {
        existing->showNormal();
        existing->raise();
        existing->activateWindow();
        return;
    }
    const JotResult cssRes = m_client->call(QStringLiteral("get_custom_css"));
    const QString userStyle = cssRes.ok ? cssRes.value.toObject().value(QStringLiteral("userstyle")).toString() : QString();
    auto *nw = new NoteWindow(m_client, noteId, m_settings, m_palette, userStyle, nullptr);
    nw->setWindowIcon(windowIcon());
    m_noteWindows.insert(noteId, nw);
    connect(nw, &NoteWindow::noteSaved, this, [this](const QString &savedId) {
        loadCurrentNoteList();
        if (savedId == m_activeNoteId) {
            const QString id = m_activeNoteId;
            m_activeNoteId.clear();
            selectNote(id, false);
        }
    });
    connect(nw, &NoteWindow::openNoteRequested, this, [this](const QString &targetNoteId) {
        showNormal();
        raise();
        activateWindow();
        selectNote(targetNoteId, true);
    });
    connect(nw, &NoteWindow::tagsChanged, this, [this](const QString &changedNoteId) {
        const JotResult allT = m_client->call(QStringLiteral("list_tags"));
        if (allT.ok) {
            m_tags = allT.value.toArray();
            m_sidebar->setTags(m_tags);
            syncSearchContext();
        }
        if (changedNoteId == m_activeNoteId) {
            const JotResult nt = m_client->call(QStringLiteral("get_note_tags"), {{QStringLiteral("note_id"), m_activeNoteId}});
            if (nt.ok) m_tagStatusBar->setNoteTags(nt.value.toArray());
        }
    });
    nw->show();
}

void MainWindow::handleCopyMarkdownLink(const QString &noteId, const QString &title) {
    const QString safe = title.trimmed().isEmpty() ? L("无标题", "Untitled") : title.trimmed();
    QApplication::clipboard()->setText(QStringLiteral("[%1](:/%2)").arg(safe, noteId));
    m_tagStatusBar->setSaveState(L("已复制内部链接", "Link copied"));
}

void MainWindow::handleLinkToNote() {
    if (m_activeNoteId.isEmpty()) return;
    const JotResult r = m_client->call(QStringLiteral("list_notes"), {
        {QStringLiteral("sort"), QStringLiteral("updated_desc")},
        {QStringLiteral("limit"), 50000},
    });
    if (!r.ok) return;
    const QJsonArray arr = r.value.toArray();

    struct NoteTarget {
        QString id;
        QString title;
        QString nbPath;
        bool isTodo;
    };
    QList<NoteTarget> targets;
    targets.reserve(arr.size());
    for (const QJsonValue &v : arr) {
        const QJsonObject n = v.toObject();
        const QString id = n.value(QStringLiteral("id")).toString();
        if (id.isEmpty() || id == m_activeNoteId) continue;
        QString title = n.value(QStringLiteral("title")).toString().trimmed();
        if (title.isEmpty()) title = L("无标题", "Untitled");
        const QString nbPath = buildFolderDisplayPath(n.value(QStringLiteral("parent_id")).toString());
        targets.append({id, title, nbPath, n.value(QStringLiteral("is_todo")).toBool()});
    }
    if (targets.isEmpty()) {
        QMessageBox::information(this, L("链接到笔记", "Link to note"), L("暂无其他可链接的笔记。", "No other notes available."));
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(L("链接到笔记", "Link to Note"));
    dlg.resize(500, 420);
    auto *lay = new QVBoxLayout(&dlg);
    lay->setSpacing(8);

    auto *searchEdit = new QLineEdit(&dlg);
    searchEdit->setPlaceholderText(L("输入笔记标题、笔记本路径或正文关键词搜索…", "Filter by note title, notebook, or body text…"));
    searchEdit->setClearButtonEnabled(true);
    lay->addWidget(searchEdit);

    auto *list = new QListWidget(&dlg);
    list->setIconSize(QSize(14, 14));
    const QIcon noteIc = IconProvider::icon(QStringLiteral("all-notes"), QColor(m_palette.fgMuted), 14);
    const QIcon todoIc = IconProvider::icon(QStringLiteral("todo"), QColor(m_palette.accent), 14);

    auto populate = [&](const QString &q) {
        list->clear();
        const QString low = q.trimmed().toLower();
        QSet<QString> seen;
        int added = 0;
        for (const auto &t : targets) {
            if (!low.isEmpty() && !t.title.toLower().contains(low) && !t.nbPath.toLower().contains(low)) continue;
            seen.insert(t.id);
            const QString disp = t.nbPath.isEmpty() ? t.title : QStringLiteral("%1   [%2]").arg(t.title, t.nbPath);
            auto *it = new QListWidgetItem(t.isTodo ? todoIc : noteIc, disp, list);
            it->setData(Qt::UserRole, t.id);
            it->setData(Qt::UserRole + 1, t.title);
            if (++added >= 200) break;
        }
        if (!low.isEmpty() && added < 100) {
            const JotResult sr = m_client->call(QStringLiteral("search"), {{QStringLiteral("query"), q.trimmed()}});
            if (sr.ok) {
                for (const QJsonValue &v : sr.value.toArray()) {
                    const QJsonObject o = v.toObject();
                    const QString id = o.value(QStringLiteral("note_id")).toString();
                    if (id.isEmpty() || id == m_activeNoteId || seen.contains(id)) continue;
                    seen.insert(id);
                    QString title = o.value(QStringLiteral("title")).toString().trimmed();
                    if (title.isEmpty()) title = L("无标题", "Untitled");
                    const QString nbPath = buildFolderDisplayPath(o.value(QStringLiteral("parent_id")).toString());
                    const QString disp = nbPath.isEmpty() ? title : QStringLiteral("%1   [%2]").arg(title, nbPath);
                    auto *it = new QListWidgetItem(o.value(QStringLiteral("is_todo")).toBool() ? todoIc : noteIc, disp, list);
                    it->setData(Qt::UserRole, id);
                    it->setData(Qt::UserRole + 1, title);
                    if (++added >= 200) break;
                }
            }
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

    if (m_layout == LayoutWysiwyg) {
        const QString sel = m_wysiwyg->textCursor().selectedText().replace(QChar(0x2029), QLatin1Char(' ')).trimmed();
        m_wysiwyg->insertNoteLink(sel.isEmpty() ? targetTitle : sel, targetId);
    } else {
        if (m_layout == LayoutPreviewOnly) setEditorLayout(LayoutSplit);
        const QString sel = m_codeEditor->textCursor().selectedText().replace(QChar(0x2029), QLatin1Char(' ')).trimmed();
        const QString label = sel.isEmpty() ? targetTitle : sel;
        m_codeEditor->textCursor().insertText(QStringLiteral("[%1](:/%2)").arg(label, targetId));
        m_codeEditor->setFocus();
    }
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
    const QString sz = m_settings.contains(QStringLiteral("export_pdf_page_size"))
        ? m_settings.value(QStringLiteral("export_pdf_page_size")).toString(QStringLiteral("A4"))
        : m_settings.value(QStringLiteral("pdf_page_size")).toString(QStringLiteral("A4"));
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

    const QString noteTitle = m_titleEdit->text().trimmed().isEmpty() ? L("无标题", "Untitled") : m_titleEdit->text().trimmed();
    const QString updatedTxt = m_updatedLabel ? m_updatedLabel->text() : QString();
    const JotResult rendered = m_client->call(QStringLiteral("render_markdown_cmd"), {{QStringLiteral("markdown"), m_currentMarkdown}});
    if (rendered.ok) {
        const ThemePalette lightPal = ThemeManager::paletteFor(QStringLiteral("light"));
        const int fontPx = m_settings.value(QStringLiteral("editor_font_size")).toInt(15);
        const QString customFont = m_settings.value(QStringLiteral("editor_monospace_font")).toString();
        const QString bodyHtml = rendered.value.toObject().value(QStringLiteral("html")).toString();
        const QString headerHtml = QStringLiteral(
            "<div style=\"border-bottom:1px solid #d8dee4; padding-bottom:8px; margin-bottom:14px;\">"
            "<h1 style=\"margin:0 0 4px 0; font-size:20px;\">%1</h1>"
            "<div style=\"font-size:11px; color:#6b7280;\">%2</div>"
            "</div>"
        ).arg(noteTitle.toHtmlEscaped(), updatedTxt.toHtmlEscaped());
        MarkdownPreview printView(m_client);
        printView.setThemeAndStyle(lightPal, fontPx, QString(), customFont);
        printView.resize(720, 960);
        printView.setRenderedHtmlForPrint(headerHtml + bodyHtml);
        printView.document()->print(&printer);
    } else if (m_layout == LayoutWysiwyg) {
        m_wysiwyg->document()->print(&printer);
    } else {
        m_preview->document()->print(&printer);
    }
}

void MainWindow::handleExportPdfBatch(const QStringList &noteIds, const QString &defaultBaseName) {
    if (noteIds.isEmpty()) return;
    flushPendingSave();
    const QString baseName = defaultBaseName.trimmed().isEmpty() ? QStringLiteral("jotlite-export") : defaultBaseName.trimmed();
    const QString dest = QFileDialog::getSaveFileName(
        this, L("合并导出 PDF", "Export Combined PDF"), baseName + QStringLiteral(".pdf"), QStringLiteral("PDF (*.pdf)")
    );
    if (dest.isEmpty()) return;

    QPrinter printer(QPrinter::HighResolution);
    const QString sz = m_settings.contains(QStringLiteral("export_pdf_page_size"))
        ? m_settings.value(QStringLiteral("export_pdf_page_size")).toString(QStringLiteral("A4"))
        : QStringLiteral("A4");
    if (sz == QStringLiteral("Letter")) printer.setPageSize(QPageSize(QPageSize::Letter));
    else if (sz == QStringLiteral("Legal")) printer.setPageSize(QPageSize(QPageSize::Legal));
    else if (sz == QStringLiteral("A5")) printer.setPageSize(QPageSize(QPageSize::A5));
    else printer.setPageSize(QPageSize(QPageSize::A4));
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(dest);

    const QString dateFmt = m_settings.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD"));
    const QString timeFmt = m_settings.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm"));
    QString combinedHtml;
    int exported = 0;
    for (const QString &nid : noteIds) {
        const JotResult nr = m_client->call(QStringLiteral("get_note"), {{QStringLiteral("id"), nid}});
        if (!nr.ok || !nr.value.isObject()) continue;
        const QJsonObject n = nr.value.toObject();
        const QString title = n.value(QStringLiteral("title")).toString().trimmed();
        const QString body = n.value(QStringLiteral("body")).toString();
        const qint64 upd = n.value(QStringLiteral("user_updated_time")).toInteger(n.value(QStringLiteral("updated_time")).toInteger());
        const JotResult rr = m_client->call(QStringLiteral("render_markdown_cmd"), {{QStringLiteral("markdown"), body}});
        const QString bodyHtml = rr.ok ? rr.value.toObject().value(QStringLiteral("html")).toString() : body.toHtmlEscaped();
        if (exported > 0) {
            combinedHtml += QStringLiteral("<div style=\"page-break-before: always;\"></div>");
        }
        combinedHtml += QStringLiteral(
            "<div style=\"border-bottom:1px solid #d8dee4; padding-bottom:8px; margin-bottom:14px;\">"
            "<h1 style=\"margin:0 0 4px 0; font-size:20px;\">%1</h1>"
            "<div style=\"font-size:11px; color:#6b7280;\">%2</div>"
            "</div>%3"
        ).arg((title.isEmpty() ? L("无标题", "Untitled") : title).toHtmlEscaped(),
              DateFormatter::formatDateTime(upd, dateFmt, timeFmt).toHtmlEscaped(),
              bodyHtml);
        ++exported;
    }

    const ThemePalette lightPal = ThemeManager::paletteFor(QStringLiteral("light"));
    const int fontPx = m_settings.value(QStringLiteral("editor_font_size")).toInt(15);
    const QString customFont = m_settings.value(QStringLiteral("editor_monospace_font")).toString();
    MarkdownPreview printView(m_client);
    printView.setThemeAndStyle(lightPal, fontPx, QString(), customFont);
    printView.resize(720, 960);
    printView.setRenderedHtmlForPrint(combinedHtml);
    printView.document()->print(&printer);
    QMessageBox::information(this, L("PDF 导出完成", "PDF Export Completed"),
                             L("已合并导出 %1 篇笔记到 PDF。", "Exported %1 notes to PDF.").arg(exported));
}

void MainWindow::syncPinnedNoteIdsFromStore() {
    if (!m_client || !m_client->isOpen()) return;
    const JotResult pr = m_client->call(QStringLiteral("list_pinned_note_ids"));
    if (!pr.ok || !pr.value.isArray()) return;
    m_pinnedNoteIds.clear();
    for (const QJsonValue &v : pr.value.toArray()) {
        const QString pid = v.toString();
        if (!pid.isEmpty()) m_pinnedNoteIds.insert(pid);
    }
    if (m_noteList) {
        m_noteList->setPinnedNoteIds(m_pinnedNoteIds);
    }
}

void MainWindow::handleCancelSync() {
    m_sidebar->setSyncStatus(L("正在取消同步…", "Cancelling sync…"), {}, true);
    m_client->callAsync(QStringLiteral("cancel_sync"), {}, [](const JotResult &) {});
}

void MainWindow::handleSyncNow() {
    flushPendingSave();
    m_sidebar->setSyncStatus(L("同步中…", "Syncing…"), {}, true);
    m_client->callAsync(QStringLiteral("sync_now"), {}, [this](const JotResult &r) {
        if (!r.ok) {
            if (r.error.contains(QStringLiteral("同步已取消"))) {
                m_sidebar->setSyncStatus(L("同步已取消", "Sync cancelled"), {}, false);
                refreshAll(true);
            } else {
                m_sidebar->setSyncStatus(L("同步失败", "Sync failed"), r.error, false);
                QMessageBox::warning(this, L("同步失败", "Sync failed"), r.error);
            }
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
    connect(&dlg, &SettingsDialog::syncDataResetCompleted, this, [this]() {
        if (m_editorTabs) {
            m_updatingTabs = true;
            while (m_editorTabs->count() > 0) m_editorTabs->removeTab(0);
            m_editorTabs->setVisible(false);
            m_pinnedTabIds.clear();
            m_updatingTabs = false;
        }
        clearEditor();
        refreshAll(false);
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
        m_client,
        this
    );
    if (dlg.exec() == QDialog::Accepted) {
        QJsonObject payload{
            {QStringLiteral("id"), m_activeNoteId},
            {QStringLiteral("parent_id"), dlg.selectedFolderId()},
            {QStringLiteral("is_todo"), dlg.isTodoChecked()},
        };
        const QString src = dlg.sourceUrl();
        if (src.isEmpty()) {
            payload.insert(QStringLiteral("source_url"), QJsonValue::Null);
        } else {
            payload.insert(QStringLiteral("source_url"), src);
        }
        if (dlg.createdTimeChanged()) {
            payload.insert(QStringLiteral("user_created_time"), dlg.userCreatedTimeMs());
        }
        if (dlg.updatedTimeChanged()) {
            payload.insert(QStringLiteral("user_updated_time"), dlg.userUpdatedTimeMs());
        }
        const JotResult r = m_client->call(QStringLiteral("save_note"), payload);
        if (r.ok) {
            m_activeNote = r.value.toObject();
            m_updatedLabel->setText(DateFormatter::formatDateTime(
                m_activeNote.value(QStringLiteral("user_updated_time")).toInteger(
                    m_activeNote.value(QStringLiteral("updated_time")).toInteger()
                ),
                m_settings.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD")),
                m_settings.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm"))
            ));
            refreshHeaderIcons();
            refreshAll(true);
        }
    }
}

QWidget *MainWindow::buildBatchActionPane(QWidget *parent) {
    auto *container = new QWidget(parent);
    auto *outer = new QVBoxLayout(container);
    outer->setContentsMargins(32, 32, 32, 32);
    outer->addStretch(1);

    auto *card = new QWidget(container);
    card->setObjectName(QStringLiteral("BatchPaneCard"));
    card->setAttribute(Qt::WA_StyledBackground, true);
    card->setMaximumWidth(380);
    card->setMinimumWidth(300);

    auto *lay = new QVBoxLayout(card);
    lay->setContentsMargins(24, 24, 24, 24);
    lay->setSpacing(10);

    m_batchTitleLabel = new QLabel(L("已选中多篇笔记", "Multiple notes selected"), card);
    m_batchTitleLabel->setAlignment(Qt::AlignCenter);
    m_batchTitleLabel->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700; margin-bottom: 6px;"));
    lay->addWidget(m_batchTitleLabel);

    // Normal notes batch actions
    m_batchNormalBox = new QWidget(card);
    auto *nLay = new QVBoxLayout(m_batchNormalBox);
    nLay->setContentsMargins(0, 0, 0, 0);
    nLay->setSpacing(8);

    auto addBatchBtn = [](QWidget *p, QVBoxLayout *l, const QString &text, bool danger, std::function<void()> cb) {
        auto *b = new QPushButton(text, p);
        b->setCursor(Qt::PointingHandCursor);
        if (danger) b->setProperty("danger", true);
        QObject::connect(b, &QPushButton::clicked, b, std::move(cb));
        l->addWidget(b);
    };

    addBatchBtn(m_batchNormalBox, nLay, L("移动到笔记本…", "Move to notebook…"), false, [this]() {
        promptMoveNotesToFolder(m_batchSelectedIds);
    });
    addBatchBtn(m_batchNormalBox, nLay, L("批量添加标签…", "Add tag…"), false, [this]() {
        promptAddTagToNotes(m_batchSelectedIds);
    });
    addBatchBtn(m_batchNormalBox, nLay, L("批量移除标签…", "Remove tag…"), false, [this]() {
        promptRemoveTagFromNotes(m_batchSelectedIds);
    });
    addBatchBtn(m_batchNormalBox, nLay, L("合并选中笔记…", "Merge notes…"), false, [this]() {
        handleMergeNotes(m_batchSelectedIds);
    });
    addBatchBtn(m_batchNormalBox, nLay, L("批量复制笔记", "Duplicate notes"), false, [this]() {
        flushPendingSave();
        for (const QString &nid : m_batchSelectedIds) {
            m_client->call(QStringLiteral("duplicate_note"), {{QStringLiteral("id"), nid}});
        }
        refreshAll(false);
    });
    addBatchBtn(m_batchNormalBox, nLay, L("批量切换待办状态", "Toggle to-do status"), false, [this]() {
        for (const QString &nid : m_batchSelectedIds) {
            m_client->call(QStringLiteral("toggle_todo_completed"), {{QStringLiteral("id"), nid}});
        }
        refreshAll(true);
    });
    addBatchBtn(m_batchNormalBox, nLay, L("批量导出 Markdown…", "Export as Markdown…"), false, [this]() {
        handleExportNotesBatch(m_batchSelectedIds);
    });
    addBatchBtn(m_batchNormalBox, nLay, L("批量导出 PDF…", "Export as PDF…"), false, [this]() {
        handleExportPdfBatch(m_batchSelectedIds, L("笔记合集", "notes-export"));
    });
    addBatchBtn(m_batchNormalBox, nLay, L("移至回收站", "Move to trash"), true, [this]() {
        handleTrashNotes(m_batchSelectedIds);
    });
    lay->addWidget(m_batchNormalBox);

    // Trash batch actions
    m_batchTrashBox = new QWidget(card);
    m_batchTrashBox->setVisible(false);
    auto *tLay = new QVBoxLayout(m_batchTrashBox);
    tLay->setContentsMargins(0, 0, 0, 0);
    tLay->setSpacing(8);

    addBatchBtn(m_batchTrashBox, tLay, L("批量恢复选中笔记", "Restore selected notes"), false, [this]() {
        for (const QString &id : m_batchSelectedIds) {
            m_client->call(QStringLiteral("restore_note"), {{QStringLiteral("id"), id}});
        }
        refreshAll(true);
    });
    addBatchBtn(m_batchTrashBox, tLay, L("批量彻底删除", "Delete permanently"), true, [this]() {
        if (QMessageBox::warning(this, L("彻底删除", "Permanently Delete"),
                                 L("确定永久删除选中的 %1 篇笔记？此操作无法撤销。",
                                   "Permanently delete %1 selected notes?").arg(m_batchSelectedIds.size()),
                                 QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
        for (const QString &id : m_batchSelectedIds) {
            m_client->call(QStringLiteral("purge_note"), {{QStringLiteral("id"), id}});
            if (id == m_activeNoteId) clearEditor();
        }
        refreshAll(false);
    });
    lay->addWidget(m_batchTrashBox);

    auto *hCenter = new QHBoxLayout();
    hCenter->addStretch(1);
    hCenter->addWidget(card);
    hCenter->addStretch(1);
    outer->addLayout(hCenter);
    outer->addStretch(1);
    return container;
}

void MainWindow::updateBatchPaneState(const QStringList &selectedIds) {
    m_batchSelectedIds = selectedIds;
    if (!m_rightPaneStack) return;
    if (selectedIds.size() >= 2) {
        const bool isTrash = (m_filter.kind == SidebarFilter::Trash);
        m_batchTitleLabel->setText(L("已选中 %1 篇笔记", "%1 notes selected").arg(selectedIds.size()));
        m_batchNormalBox->setVisible(!isTrash);
        m_batchTrashBox->setVisible(isTrash);
        m_rightPaneStack->setCurrentIndex(1);
    } else {
        m_rightPaneStack->setCurrentIndex(0);
    }
}

QString MainWindow::buildFolderDisplayPath(const QString &folderId) const {
    if (folderId.isEmpty()) return {};
    QHash<QString, QPair<QString, QString>> map; // id -> (title, parentId)
    for (const QJsonValue &v : m_folders) {
        const QJsonObject f = v.toObject();
        map.insert(f.value(QStringLiteral("id")).toString(),
                   {f.value(QStringLiteral("title")).toString(),
                    f.value(QStringLiteral("parent_id")).toString()});
    }
    QStringList parts;
    QString cur = folderId;
    int guard = 0;
    while (!cur.isEmpty() && map.contains(cur) && guard++ < 16) {
        const auto &info = map.value(cur);
        parts.prepend(info.first);
        cur = info.second;
    }
    return parts.join(QStringLiteral(" / "));
}

void MainWindow::syncSearchContext() {
    QHash<QString, QPair<QString, QString>> map;
    QHash<QString, QString> emojiMap;
    for (const QJsonValue &v : m_folders) {
        const QJsonObject f = v.toObject();
        const QString fid = f.value(QStringLiteral("id")).toString();
        map.insert(fid, {f.value(QStringLiteral("title")).toString().trimmed(),
                         f.value(QStringLiteral("parent_id")).toString()});
        QString rawIcon = f.value(QStringLiteral("icon")).toString().trimmed();
        if (rawIcon.startsWith(QLatin1Char('{'))) {
            const QJsonDocument doc = QJsonDocument::fromJson(rawIcon.toUtf8());
            rawIcon = doc.isObject() ? doc.object().value(QStringLiteral("emoji")).toString().trimmed() : QString();
        }
        if (!rawIcon.isEmpty()) emojiMap.insert(fid, rawIcon);
    }

    QList<QPair<QString, QString>> nbPairs;
    nbPairs.reserve(map.size());
    for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
        QStringList parts;
        QString cur = it.key();
        int guard = 0;
        while (!cur.isEmpty() && map.contains(cur) && guard++ < 16) {
            const auto &info = map.value(cur);
            parts.prepend(info.first);
            cur = info.second;
        }
        if (parts.isEmpty()) continue;
        QString disp = parts.join(QStringLiteral(" / "));
        const QString em = emojiMap.value(it.key());
        if (!em.isEmpty()) disp = em + QLatin1Char(' ') + disp;
        const QString filterVal = parts.join(QLatin1Char('/'));
        nbPairs.append({disp, filterVal});
    }

    const QCollator col = JoplinSort::makeCollator();
    std::stable_sort(nbPairs.begin(), nbPairs.end(), [&](const auto &a, const auto &b) {
        return JoplinSort::compareNatural(a.first, b.first, col) < 0;
    });

    QStringList tagNames;
    tagNames.reserve(m_tags.size());
    for (const QJsonValue &v : m_tags) {
        const QString t = v.toObject().value(QStringLiteral("title")).toString().trimmed();
        if (!t.isEmpty()) tagNames.append(t);
    }
    std::stable_sort(tagNames.begin(), tagNames.end(), [&](const QString &a, const QString &b) {
        return JoplinSort::compareNatural(a, b, col) < 0;
    });

    if (m_tagStatusBar) m_tagStatusBar->setAllTagSuggestions(tagNames);
    if (m_noteList) m_noteList->setSearchContext(nbPairs, tagNames);
}

void MainWindow::updateHeaderNotebookButton() {
    if (!m_hdrNotebookBtn) return;
    if (m_activeNoteId.isEmpty()) {
        m_hdrNotebookBtn->setVisible(false);
        return;
    }
    const bool show = (m_filter.kind != SidebarFilter::Folder) || !m_searchQuery.isEmpty();
    const QString fid = m_activeNote.value(QStringLiteral("parent_id")).toString();
    const QString path = buildFolderDisplayPath(fid);
    if (!show || path.isEmpty()) {
        m_hdrNotebookBtn->setVisible(false);
        return;
    }
    m_hdrNotebookBtn->setText(QStringLiteral(" ") + path);
    m_hdrNotebookBtn->setToolTip(L("所属笔记本：%1（点击跳转或移动）", "Notebook: %1 (click to jump or move)").arg(path));
    m_hdrNotebookBtn->setVisible(true);
}

void MainWindow::applySearchHighlightToEditors(bool scrollToFirst) {
    if (m_codeEditor) m_codeEditor->setSearchHighlightTerms(m_searchHighlightTerms, scrollToFirst && m_layout != LayoutWysiwyg);
    if (m_preview) m_preview->setSearchHighlightTerms(m_searchHighlightTerms, scrollToFirst && m_layout == LayoutPreviewOnly);
    if (m_wysiwyg) m_wysiwyg->setSearchHighlightTerms(m_searchHighlightTerms, scrollToFirst && m_layout == LayoutWysiwyg);
}

void MainWindow::handleEditFolderIcon(const QString &folderId, const QString &currentIcon) {
    if (folderId.isEmpty()) return;
    QString initEmoji = currentIcon.trimmed();
    if (initEmoji.startsWith(QLatin1Char('{'))) {
        const QJsonDocument d = QJsonDocument::fromJson(initEmoji.toUtf8());
        if (d.isObject()) initEmoji = d.object().value(QStringLiteral("emoji")).toString();
    }

    QDialog dlg(this);
    dlg.setWindowTitle(L("设置笔记本图标", "Edit Notebook Icon"));
    dlg.setMinimumWidth(380);
    auto *lay = new QVBoxLayout(&dlg);
    lay->setSpacing(10);

    auto *inputRow = new QHBoxLayout();
    auto *emojiEdit = new QLineEdit(initEmoji, &dlg);
    emojiEdit->setPlaceholderText(L("点击下方 Emoji 或输入任意字符…", "Pick an emoji below or type one…"));
    auto *clearBtn = new QPushButton(L("清除图标", "Clear"), &dlg);
    connect(clearBtn, &QPushButton::clicked, emojiEdit, &QLineEdit::clear);
    inputRow->addWidget(emojiEdit, 1);
    inputRow->addWidget(clearBtn);
    lay->addLayout(inputRow);

    const QStringList emojis = {
        QStringLiteral("📚"), QStringLiteral("📘"), QStringLiteral("📗"), QStringLiteral("📙"),
        QStringLiteral("📕"), QStringLiteral("📓"), QStringLiteral("📝"), QStringLiteral("💡"),
        QStringLiteral("💼"), QStringLiteral("🎯"), QStringLiteral("💻"), QStringLiteral("🖥️"),
        QStringLiteral("📱"), QStringLiteral("🔧"), QStringLiteral("⚙️"), QStringLiteral("📊"),
        QStringLiteral("🌐"), QStringLiteral("☁️"), QStringLiteral("🔒"), QStringLiteral("🔑"),
        QStringLiteral("🇯🇵"), QStringLiteral("🇨🇳"), QStringLiteral("🇺🇸"), QStringLiteral("🎓"),
        QStringLiteral("⭐"), QStringLiteral("🔥"), QStringLiteral("❤️"), QStringLiteral("📌"),
        QStringLiteral("✅"), QStringLiteral("📋"), QStringLiteral("📅"), QStringLiteral("⏰"),
        QStringLiteral("🧠"), QStringLiteral("🎨"), QStringLiteral("🎵"), QStringLiteral("🎬"),
        QStringLiteral("📷"), QStringLiteral("🏠"), QStringLiteral("✈️"), QStringLiteral("💰"),
        QStringLiteral("🛒"), QStringLiteral("🍔"), QStringLiteral("☕"), QStringLiteral("🌱"),
        QStringLiteral("🚀"), QStringLiteral("🧩"), QStringLiteral("📁"), QStringLiteral("🗂️"),
    };

    auto *grid = new QGridLayout();
    grid->setSpacing(4);
    for (int i = 0; i < emojis.size(); ++i) {
        auto *btn = new QPushButton(emojis[i], &dlg);
        btn->setFixedSize(36, 32);
        btn->setStyleSheet(QStringLiteral("font-size: 16px; padding: 0px;"));
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, &dlg, [emojiEdit, e = emojis[i]]() {
            emojiEdit->setText(e);
        });
        grid->addWidget(btn, i / 8, i % 8);
    }
    lay->addLayout(grid);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    btns->button(QDialogButtonBox::Ok)->setText(L("保存", "Save"));
    btns->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    btns->button(QDialogButtonBox::Cancel)->setText(L("取消", "Cancel"));
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(btns);

    if (dlg.exec() != QDialog::Accepted) return;

    const QString chosen = emojiEdit->text().trimmed();
    QJsonObject params{{QStringLiteral("id"), folderId}};
    if (chosen.isEmpty()) {
        params.insert(QStringLiteral("icon"), QJsonValue::Null);
    } else {
        const QJsonObject iconObj{{QStringLiteral("type"), 1}, {QStringLiteral("emoji"), chosen}};
        params.insert(QStringLiteral("icon"), QString::fromUtf8(QJsonDocument(iconObj).toJson(QJsonDocument::Compact)));
    }
    const JotResult r = m_client->call(QStringLiteral("update_folder"), params);
    if (!r.ok) {
        QMessageBox::warning(this, L("设置图标失败", "Failed to set icon"), r.error);
    } else {
        refreshAll(true);
    }
}

void MainWindow::handleMoveFolder(const QString &folderId, const QString &newParentId) {
    if (folderId.isEmpty() || folderId == newParentId) return;
    QJsonObject params{{QStringLiteral("id"), folderId}};
    if (newParentId.isEmpty()) {
        params.insert(QStringLiteral("parent_id"), QJsonValue::Null);
    } else {
        params.insert(QStringLiteral("parent_id"), newParentId);
    }
    const JotResult r = m_client->call(QStringLiteral("update_folder"), params);
    if (!r.ok) {
        QMessageBox::warning(this, L("移动笔记本失败", "Failed to move notebook"), r.error);
    } else {
        refreshAll(true);
    }
}

void MainWindow::handleReorderFolders(
    const QString &movedFolderId,
    const QString &newParentId,
    const QStringList &orderedSiblingIds
) {
    if (movedFolderId.isEmpty() || orderedSiblingIds.isEmpty()) return;
    // Update parent_id first (in case dragged across nesting levels)
    QJsonObject moveParams{{QStringLiteral("id"), movedFolderId}};
    if (newParentId.isEmpty()) moveParams.insert(QStringLiteral("parent_id"), QJsonValue::Null);
    else moveParams.insert(QStringLiteral("parent_id"), newParentId);
    const JotResult mr = m_client->call(QStringLiteral("update_folder"), moveParams);
    if (!mr.ok) {
        QMessageBox::warning(this, L("移动笔记本失败", "Failed to move notebook"), mr.error);
        refreshAll(true);
        return;
    }

    QJsonArray idsArr;
    for (const QString &id : orderedSiblingIds) idsArr.append(id);
    const JotResult rr = m_client->call(QStringLiteral("reorder_folders"), {{QStringLiteral("ids"), idsArr}});
    if (!rr.ok) {
        QMessageBox::warning(this, L("排序失败", "Reorder failed"), rr.error);
    }
    m_folderSortField = QStringLiteral("order");
    m_folderSortReverse = false;
    if (m_folderSortTitleAct) m_folderSortTitleAct->setChecked(false);
    if (m_folderSortModAct) m_folderSortModAct->setChecked(false);
    if (m_folderSortOrderAct) m_folderSortOrderAct->setChecked(true);
    if (m_folderSortReverseAct) m_folderSortReverseAct->setChecked(false);
    saveWindowLayout();
    refreshAll(true);
}

void MainWindow::handleReorderNotes(const QStringList &orderedIds) {
    if (orderedIds.isEmpty()) return;
    QJsonArray idsArr;
    for (const QString &id : orderedIds) idsArr.append(id);
    const JotResult rr = m_client->call(QStringLiteral("reorder_notes"), {{QStringLiteral("ids"), idsArr}});
    if (!rr.ok) {
        QMessageBox::warning(this, L("排序失败", "Reorder failed"), rr.error);
        loadCurrentNoteList();
        return;
    }
    m_sortField = QStringLiteral("order");
    m_sortAsc = true;
    if (m_noteSortUpdatedAct) m_noteSortUpdatedAct->setChecked(false);
    if (m_noteSortCreatedAct) m_noteSortCreatedAct->setChecked(false);
    if (m_noteSortTitleAct) m_noteSortTitleAct->setChecked(false);
    if (m_noteSortOrderAct) m_noteSortOrderAct->setChecked(true);
    if (m_noteSortReverseAct) m_noteSortReverseAct->setChecked(false);
    saveWindowLayout();
}

QString MainWindow::expandTemplateVariables(QString text) const {
    const QString dateFmt = m_settings.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD"));
    const QString timeFmt = m_settings.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm"));
    const QString nowFull = DateFormatter::formatNow(dateFmt, timeFmt);
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const QString nowDate = DateFormatter::formatDateTime(nowMs, dateFmt, QString()).trimmed();
    const QString nowTime = DateFormatter::formatDateTime(nowMs, QString(), timeFmt).trimmed();
    text.replace(QStringLiteral("{{datetime}}"), nowFull, Qt::CaseInsensitive);
    text.replace(QStringLiteral("{{date}}"), nowDate, Qt::CaseInsensitive);
    text.replace(QStringLiteral("{{time}}"), nowTime, Qt::CaseInsensitive);
    return text;
}

void MainWindow::handleNewFromTemplate(bool isTodo) {
    flushPendingSave();
    const JotResult r = m_client->call(QStringLiteral("list_templates"));
    if (!r.ok) {
        QMessageBox::warning(this, L("加载模板失败", "Failed to load templates"), r.error);
        return;
    }
    const QJsonArray arr = r.value.toArray();
    if (arr.isEmpty()) {
        const auto ans = QMessageBox::information(
            this,
            L("暂无笔记模板", "No Templates Yet"),
            L("还没有保存任何模板。\n\n你可以先打开一篇常用格式的笔记，点击「文件 → 模板 → 将当前笔记保存为模板…」，或点击「确定」打开模板管理界面新建模板。",
              "No templates found yet.\n\nYou can save any note via File → Templates → Save Current Note as Template…, or click OK to open Manage Templates."),
            QMessageBox::Ok | QMessageBox::Cancel
        );
        if (ans == QMessageBox::Ok) handleManageTemplates();
        return;
    }

    QStringList names;
    for (const QJsonValue &v : arr) names << v.toObject().value(QStringLiteral("name")).toString();
    bool ok = false;
    const QString chosen = QInputDialog::getItem(
        this,
        isTodo ? L("从模板新建待办", "New To-Do from Template") : L("从模板新建笔记", "New Note from Template"),
        L("选择一个模板：", "Select a template:"),
        names, 0, false, &ok
    );
    if (!ok) return;
    const int idx = names.indexOf(chosen);
    if (idx < 0 || idx >= arr.size()) return;
    const QJsonObject tpl = arr.at(idx).toObject();
    const QString body = expandTemplateVariables(tpl.value(QStringLiteral("body")).toString());
    const QString title = expandTemplateVariables(tpl.value(QStringLiteral("name")).toString());

    QJsonObject p{{QStringLiteral("title"), title}, {QStringLiteral("body"), body}};
    const QString fid = targetFolderForNewItem();
    if (!fid.isEmpty()) p.insert(QStringLiteral("parent_id"), fid);
    const JotResult cr = m_client->call(isTodo ? QStringLiteral("create_todo") : QStringLiteral("create_note"), p);
    if (cr.ok) {
        const QString id = cr.value.toObject().value(QStringLiteral("id")).toString();
        refreshAll(false);
        selectNote(id, true);
        focusNewNoteTarget(isTodo);
    }
}

void MainWindow::handleSaveNoteAsTemplate() {
    if (m_activeNoteId.isEmpty()) {
        QMessageBox::information(this, L("保存为模板", "Save as Template"), L("请先选中一篇笔记。", "Please select a note first."));
        return;
    }
    flushPendingSave();
    QString defName = m_titleEdit->text().trimmed();
    if (defName.isEmpty()) defName = L("我的模板", "My Template");
    bool ok = false;
    const QString name = QInputDialog::getText(
        this,
        L("将当前笔记保存为模板", "Save Current Note as Template"),
        L("模板名称（支持 {{date}} / {{time}} / {{datetime}} 变量）：", "Template name (supports {{date}} / {{time}} / {{datetime}}):"),
        QLineEdit::Normal, defName, &ok
    );
    if (!ok || name.trimmed().isEmpty()) return;

    const JotResult r = m_client->call(QStringLiteral("save_template"), {
        {QStringLiteral("name"), name.trimmed()},
        {QStringLiteral("body"), m_currentMarkdown},
    });
    if (!r.ok) {
        QMessageBox::warning(this, L("保存模板失败", "Save Template Failed"), r.error);
    } else {
        QMessageBox::information(
            this,
            L("模板已保存", "Template Saved"),
            L("已保存模板「%1」。下次可通过「文件 → 模板 → 从模板新建笔记/待办」快速创建。",
              "Saved template \"%1\". Use File → Templates → Create Note/To-Do from Template next time.")
                .arg(r.value.toObject().value(QStringLiteral("name")).toString())
        );
    }
}

void MainWindow::handleManageTemplates() {
    QDialog dlg(this);
    dlg.setWindowTitle(L("管理笔记模板", "Manage Note Templates"));
    dlg.resize(740, 480);

    auto *root = new QVBoxLayout(&dlg);
    auto *tip = new QLabel(
        L("支持本地 .md 模板与跨设备同步模板（勾选「跨设备同步」即保存为带 template 标签的笔记，随同步自动分发到各设备）；名称与正文支持 {{date}}、{{time}}、{{datetime}} 变量。",
          "Supports local .md templates and synced templates (stored as notes tagged 'template' so they sync across devices). Supports {{date}}, {{time}}, {{datetime}}."),
        &dlg
    );
    tip->setWordWrap(true);
    root->addWidget(tip);

    auto *split = new QSplitter(Qt::Horizontal, &dlg);
    auto *list = new QListWidget(split);
    auto *right = new QWidget(split);
    auto *rLay = new QVBoxLayout(right);
    rLay->setContentsMargins(0, 0, 0, 0);
    auto *nameEdit = new QLineEdit(right);
    nameEdit->setPlaceholderText(L("模板名称…", "Template name…"));
    auto *syncCheck = new QCheckBox(L("跨设备同步此模板（通过 template 标签同步，兼容 Joplin）", "Sync across devices (via 'template' tag)"), right);
    auto *bodyEdit = new QPlainTextEdit(right);
    bodyEdit->setPlaceholderText(L("输入 Markdown 模板正文…", "Enter Markdown template body…"));
    rLay->addWidget(nameEdit);
    rLay->addWidget(syncCheck);
    rLay->addWidget(bodyEdit, 1);
    split->addWidget(list);
    split->addWidget(right);
    split->setSizes({220, 500});
    root->addWidget(split, 1);

    auto reloadList = [this, list, nameEdit, syncCheck, bodyEdit](const QString &selectName = QString()) {
        list->clear();
        const JotResult r = m_client->call(QStringLiteral("list_templates"));
        if (!r.ok) return;
        int selRow = 0;
        const QJsonArray arr = r.value.toArray();
        for (int i = 0; i < arr.size(); ++i) {
            const QJsonObject o = arr.at(i).toObject();
            const QString n = o.value(QStringLiteral("name")).toString();
            const bool synced = o.value(QStringLiteral("synced")).toBool();
            const QString disp = synced ? (n + L("  [已同步]", "  [Synced]")) : n;
            auto *item = new QListWidgetItem(disp, list);
            item->setData(Qt::UserRole, o.value(QStringLiteral("body")).toString());
            item->setData(Qt::UserRole + 1, n);
            item->setData(Qt::UserRole + 2, synced);
            item->setData(Qt::UserRole + 3, o.value(QStringLiteral("note_id")).toString());
            if (!selectName.isEmpty() && n == selectName) selRow = i;
        }
        if (list->count() > 0) {
            list->setCurrentRow(selRow);
        } else {
            nameEdit->clear();
            syncCheck->setChecked(false);
            bodyEdit->clear();
        }
    };

    connect(list, &QListWidget::currentItemChanged, &dlg, [nameEdit, syncCheck, bodyEdit](QListWidgetItem *cur, QListWidgetItem *) {
        if (!cur) return;
        nameEdit->setText(cur->data(Qt::UserRole + 1).toString());
        syncCheck->setChecked(cur->data(Qt::UserRole + 2).toBool());
        bodyEdit->setPlainText(cur->data(Qt::UserRole).toString());
    });

    auto *btns = new QHBoxLayout();
    auto *newBtn = new QPushButton(L("新建空白模板", "New"), &dlg);
    connect(newBtn, &QPushButton::clicked, &dlg, [list, nameEdit, syncCheck, bodyEdit]() {
        list->clearSelection();
        nameEdit->setText(L("新模板", "New Template"));
        syncCheck->setChecked(true);
        bodyEdit->setPlainText(QStringLiteral("## {{date}}\n\n"));
        nameEdit->setFocus();
        nameEdit->selectAll();
    });
    auto *saveBtn = new QPushButton(L("保存模板", "Save"), &dlg);
    saveBtn->setProperty("primary", true);
    connect(saveBtn, &QPushButton::clicked, &dlg, [this, &dlg, list, nameEdit, syncCheck, bodyEdit, reloadList]() {
        const QString n = nameEdit->text().trimmed();
        if (n.isEmpty()) return;
        QString existingNoteId;
        if (auto *cur = list->currentItem(); cur && cur->data(Qt::UserRole + 2).toBool()) {
            existingNoteId = cur->data(Qt::UserRole + 3).toString();
        }
        const bool synced = syncCheck->isChecked();
        const JotResult r = m_client->call(QStringLiteral("save_template"), {
            {QStringLiteral("name"), n},
            {QStringLiteral("body"), bodyEdit->toPlainText()},
            {QStringLiteral("synced"), synced},
            {QStringLiteral("note_id"), existingNoteId},
        });
        if (!r.ok) QMessageBox::warning(&dlg, L("保存失败", "Save failed"), r.error);
        else {
            reloadList(r.value.toObject().value(QStringLiteral("name")).toString());
            if (synced) refreshAll(true);
        }
    });
    auto *delBtn = new QPushButton(L("删除选中", "Delete"), &dlg);
    delBtn->setProperty("danger", true);
    connect(delBtn, &QPushButton::clicked, &dlg, [this, &dlg, list, reloadList]() {
        auto *cur = list->currentItem();
        if (!cur) return;
        const QString rawName = cur->data(Qt::UserRole + 1).toString();
        const bool synced = cur->data(Qt::UserRole + 2).toBool();
        const QString noteId = cur->data(Qt::UserRole + 3).toString();
        const QString prompt = synced
            ? L("确定将「%1」移出模板列表？（将移除其 template 标签，保留原笔记）", "Remove \"%1\" from templates? (Removes its 'template' tag while keeping the note)").arg(rawName)
            : L("确定删除本地模板「%1」？", "Delete local template \"%1\"?").arg(rawName);
        if (QMessageBox::question(&dlg, L("删除模板", "Delete Template"), prompt) != QMessageBox::Yes) {
            return;
        }
        m_client->call(QStringLiteral("delete_template"), {
            {QStringLiteral("name"), rawName},
            {QStringLiteral("note_id"), noteId},
        });
        reloadList();
        if (synced) refreshAll(true);
    });
    auto *openDirBtn = new QPushButton(L("打开模板文件夹", "Open Folder"), &dlg);
    connect(openDirBtn, &QPushButton::clicked, &dlg, [this]() {
        m_client->call(QStringLiteral("open_templates_dir"));
    });
    auto *closeBtn = new QPushButton(L("关闭", "Close"), &dlg);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    btns->addWidget(newBtn);
    btns->addWidget(saveBtn);
    btns->addWidget(delBtn);
    btns->addWidget(openDirBtn);
    btns->addStretch();
    btns->addWidget(closeBtn);
    root->addLayout(btns);

    reloadList();
    dlg.exec();
}

void MainWindow::handleCheckForUpdates() {
    const QString curVer = QCoreApplication::applicationVersion().isEmpty()
        ? QStringLiteral("0.4.1")
        : QCoreApplication::applicationVersion();
    m_client->callAsync(
        QStringLiteral("check_for_updates"),
        {{QStringLiteral("current_version"), curVer}},
        [this](const JotResult &r) {
            if (!r.ok) {
                QMessageBox::warning(this, L("检查更新失败", "Update Check Failed"), r.error);
                return;
            }
            const QJsonObject o = r.value.toObject();
            const QString cur = o.value(QStringLiteral("current_version")).toString();
            const QString latest = o.value(QStringLiteral("latest_version")).toString();
            const bool hasUpd = o.value(QStringLiteral("has_update")).toBool();
            const QString url = o.value(QStringLiteral("release_url")).toString();
            const QString notes = o.value(QStringLiteral("body")).toString().left(600);

            if (!hasUpd) {
                QMessageBox::information(
                    this,
                    L("检查更新", "Check for Updates"),
                    L("当前已是最新版本：v%1（GitHub 最新版本：v%2）。",
                      "You are up to date: v%1 (latest on GitHub: v%2).").arg(cur, latest)
                );
                return;
            }

            QMessageBox box(QMessageBox::Information, L("发现新版本", "Update Available"),
                            L("发现 JotLite 新版本 v%1（当前版本 v%2）！\n\n%3",
                              "A new version v%1 is available (current: v%2).\n\n%3")
                                .arg(latest, cur, notes),
                            QMessageBox::NoButton, this);
            QPushButton *dlBtn = box.addButton(L("前往 GitHub 下载", "Open GitHub Release"), QMessageBox::AcceptRole);
            box.addButton(L("稍后再说", "Later"), QMessageBox::RejectRole);
            box.exec();
            if (box.clickedButton() == dlBtn && !url.isEmpty()) {
                m_client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), url}});
            }
        }
    );
}

void MainWindow::handleOpenImageExternal(const QString &resourceId) {
    if (resourceId.isEmpty() || !m_client || !m_client->isOpen()) return;
    const JotResult openRes = m_client->call(QStringLiteral("open_resource_external"), {{QStringLiteral("id"), resourceId}});
    if (!openRes.ok) {
        QMessageBox::warning(this, L("打开图片失败", "Open Image Failed"), openRes.error);
    }
}

void MainWindow::handleTogglePinNote(const QString &noteId) {
    if (noteId.isEmpty() || !m_client || !m_client->isOpen()) return;
    const JotResult r = m_client->call(QStringLiteral("toggle_pin_note"), {{QStringLiteral("note_id"), noteId}});
    if (!r.ok) return;
    const QJsonArray arr = r.value.toObject().value(QStringLiteral("pinned_note_ids")).toArray();
    m_settings.insert(QStringLiteral("pinned_note_ids"), arr);
    m_pinnedNoteIds.clear();
    for (const QJsonValue &v : arr) {
        const QString id = v.toString().trimmed();
        if (!id.isEmpty()) m_pinnedNoteIds.insert(id);
    }
    m_noteList->setPinnedNoteIds(m_pinnedNoteIds);
    refreshAll(true);
}

void MainWindow::refreshOutlinePanel() {
    if (!m_outlinePanel) return;
    if (m_activeNoteId.isEmpty()) {
        m_outlinePanel->setHeadings({});
        return;
    }
    m_outlinePanel->setHeadings(m_codeEditor->extractHeadings());
}

void MainWindow::refreshBacklinksPanel() {
    if (!m_outlinePanel) return;
    if (m_activeNoteId.isEmpty() || !m_client || !m_client->isOpen()) {
        m_outlinePanel->setBacklinks({});
        m_outlinePanel->setOutgoingLinks({});
        return;
    }
    const JotResult r = m_client->call(QStringLiteral("list_backlinks"), {{QStringLiteral("note_id"), m_activeNoteId}});
    m_outlinePanel->setBacklinks(r.ok ? r.value.toArray() : QJsonArray());
    const JotResult outR = m_client->call(QStringLiteral("list_outgoing_links"), {{QStringLiteral("note_id"), m_activeNoteId}});
    m_outlinePanel->setOutgoingLinks(outR.ok ? outR.value.toArray() : QJsonArray());
}

void MainWindow::promptRemoveTagFromNotes(const QStringList &noteIds) {
    if (noteIds.isEmpty() || m_tags.isEmpty()) return;
    QStringList names;
    for (const QJsonValue &v : m_tags) {
        const QString t = v.toObject().value(QStringLiteral("title")).toString().trimmed();
        if (!t.isEmpty()) names << t;
    }
    if (names.isEmpty()) return;
    bool ok = false;
    const QString chosen = QInputDialog::getItem(
        this, L("批量移除标签", "Remove Tag from Notes"),
        L("选择要从选中的 %1 篇笔记中移除的标签：", "Choose tag to remove from %1 notes:").arg(noteIds.size()),
        names, 0, false, &ok
    );
    if (!ok || chosen.isEmpty()) return;
    QJsonArray ids;
    for (const QString &id : noteIds) ids.append(id);
    const JotResult r = m_client->call(QStringLiteral("remove_tag_from_notes"), {
        {QStringLiteral("ids"), ids},
        {QStringLiteral("title"), chosen},
    });
    if (!r.ok) {
        QMessageBox::warning(this, L("移除失败", "Remove Failed"), r.error);
        return;
    }
    refreshAll(true);
    if (!m_activeNoteId.isEmpty() && noteIds.contains(m_activeNoteId)) {
        const JotResult nt = m_client->call(QStringLiteral("get_note_tags"), {{QStringLiteral("note_id"), m_activeNoteId}});
        if (nt.ok) m_tagStatusBar->setNoteTags(nt.value.toArray());
    }
}

void MainWindow::handleMergeNotes(const QStringList &noteIds) {
    if (noteIds.size() < 2) return;
    flushPendingSave();
    bool ok = false;
    const QString title = QInputDialog::getText(
        this, L("合并选中笔记", "Merge Selected Notes"),
        L("将合并选中的 %1 篇笔记（原笔记将自动移入回收站，标签全部保留）。\n请输入合并后的新笔记标题：",
          "Merge %1 selected notes (originals will be moved to trash, tags combined).\nNew merged note title:").arg(noteIds.size()),
        QLineEdit::Normal, L("合并笔记", "Merged Note"), &ok
    );
    if (!ok || title.trimmed().isEmpty()) return;
    QJsonArray ids;
    for (const QString &id : noteIds) ids.append(id);
    const JotResult r = m_client->call(QStringLiteral("merge_notes"), {
        {QStringLiteral("ids"), ids},
        {QStringLiteral("title"), title.trimmed()},
    });
    if (!r.ok) {
        QMessageBox::warning(this, L("合并失败", "Merge Failed"), r.error);
        return;
    }
    const QString newId = r.value.toObject().value(QStringLiteral("id")).toString();
    refreshAll(false);
    if (!newId.isEmpty()) selectNote(newId, true);
}

void MainWindow::handleSaveSearch(const QString &query) {
    const QString q = query.trimmed();
    if (q.isEmpty()) return;
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, L("收藏当前搜索条件", "Save Search Filter"),
        L("为搜索条件 `%1` 命名：", "Name for saved search `%1`:").arg(q),
        QLineEdit::Normal, q.left(24), &ok
    );
    if (!ok || name.trimmed().isEmpty()) return;
    QJsonArray arr = m_settings.value(QStringLiteral("saved_searches")).toArray();
    arr.append(QJsonObject{
        {QStringLiteral("name"), name.trimmed()},
        {QStringLiteral("query"), q},
    });
    m_settings.insert(QStringLiteral("saved_searches"), arr);
    const JotResult r = m_client->call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), m_settings}});
    if (r.ok) {
        m_settings = r.value.toObject();
        m_sidebar->setSavedSearches(m_settings.value(QStringLiteral("saved_searches")).toArray());
    }
}

void MainWindow::handleDeleteSavedSearch(int index) {
    QJsonArray arr = m_settings.value(QStringLiteral("saved_searches")).toArray();
    if (index < 0 || index >= arr.size()) return;
    arr.removeAt(index);
    m_settings.insert(QStringLiteral("saved_searches"), arr);
    const JotResult r = m_client->call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), m_settings}});
    if (r.ok) {
        m_settings = r.value.toObject();
        m_sidebar->setSavedSearches(m_settings.value(QStringLiteral("saved_searches")).toArray());
    }
}

void MainWindow::handleExportDiagnosticReport() {
    const QString dest = QFileDialog::getSaveFileName(
        this, L("导出脱敏诊断报告", "Export Sanitized Diagnostic Report"),
        QStringLiteral("jotlite-diagnostics.txt"),
        QStringLiteral("Text (*.txt)")
    );
    if (dest.isEmpty()) return;
    const JotResult r = m_client->call(QStringLiteral("export_diagnostic_bundle"), {{QStringLiteral("dest_file"), dest}});
    if (!r.ok) {
        QMessageBox::warning(this, L("导出失败", "Export Failed"), r.error);
    } else {
        QMessageBox::information(
            this, L("诊断报告已导出", "Diagnostic Report Exported"),
            L("已生成不含密码、令牌与笔记正文的脱敏诊断报告：\n%1",
              "Exported sanitized diagnostic report (no passwords, tokens, or note contents):\n%1").arg(dest)
        );
    }
}

void MainWindow::ensureNoteTab(const QString &noteId, const QString &title) {
    if (!m_editorTabs || noteId.isEmpty()) return;
    m_updatingTabs = true;
    int existing = -1;
    for (int i = 0; i < m_editorTabs->count(); ++i) {
        if (m_editorTabs->tabData(i).toString() == noteId) {
            existing = i;
            break;
        }
    }
    const QString baseTitle = title.trimmed().isEmpty() ? L("无标题", "Untitled") : title.trimmed();
    const QString disp = m_pinnedTabIds.contains(noteId) ? (QStringLiteral("📌 ") + baseTitle) : baseTitle;
    if (existing >= 0) {
        m_editorTabs->setTabText(existing, disp);
        m_editorTabs->setCurrentIndex(existing);
    } else {
        // Keep tab bar tidy (cap at 12 unpinned tabs)
        if (m_editorTabs->count() >= 12) {
            for (int i = 0; i < m_editorTabs->count(); ++i) {
                const QString id = m_editorTabs->tabData(i).toString();
                if (!m_pinnedTabIds.contains(id)) {
                    m_editorTabs->removeTab(i);
                    break;
                }
            }
        }
        const int idx = m_editorTabs->addTab(disp);
        m_editorTabs->setTabData(idx, noteId);
        m_editorTabs->setTabToolTip(idx, baseTitle);
        m_editorTabs->setCurrentIndex(idx);
    }
    m_editorTabs->setVisible(m_editorTabs->count() >= 2);
    m_updatingTabs = false;
}

void MainWindow::closeNoteTab(int index) {
    if (!m_editorTabs || index < 0 || index >= m_editorTabs->count()) return;
    const QString id = m_editorTabs->tabData(index).toString();
    m_pinnedTabIds.remove(id);
    const bool wasActive = (index == m_editorTabs->currentIndex());
    m_updatingTabs = true;
    m_editorTabs->removeTab(index);
    m_editorTabs->setVisible(m_editorTabs->count() >= 2);
    m_updatingTabs = false;
    if (wasActive && m_editorTabs->count() > 0) {
        const int nextIdx = qBound(0, index, m_editorTabs->count() - 1);
        const QString nextId = m_editorTabs->tabData(nextIdx).toString();
        if (!nextId.isEmpty()) selectNote(nextId, false);
    }
}

void MainWindow::removeNoteTabById(const QString &noteId) {
    if (!m_editorTabs || noteId.isEmpty()) return;
    m_pinnedTabIds.remove(noteId);
    m_updatingTabs = true;
    for (int i = m_editorTabs->count() - 1; i >= 0; --i) {
        if (m_editorTabs->tabData(i).toString() == noteId) {
            m_editorTabs->removeTab(i);
        }
    }
    m_editorTabs->setVisible(m_editorTabs->count() >= 2);
    m_updatingTabs = false;
}

void MainWindow::updateEditorTabTitle(const QString &noteId, const QString &title) {
    if (!m_editorTabs || noteId.isEmpty()) return;
    const QString baseTitle = title.trimmed().isEmpty() ? L("无标题", "Untitled") : title.trimmed();
    const QString disp = m_pinnedTabIds.contains(noteId) ? (QStringLiteral("📌 ") + baseTitle) : baseTitle;
    for (int i = 0; i < m_editorTabs->count(); ++i) {
        if (m_editorTabs->tabData(i).toString() == noteId) {
            m_editorTabs->setTabText(i, disp);
            m_editorTabs->setTabToolTip(i, baseTitle);
            break;
        }
    }
}

void MainWindow::updateWysiwygNotice() {
    if (!m_wysiwygNoticeBanner) return;
    if (m_layout != LayoutWysiwyg || m_wysiwygNoticeDismissed || m_activeNoteId.isEmpty()) {
        m_wysiwygNoticeBanner->setVisible(false);
        return;
    }
    const bool hasComplex = m_currentMarkdown.contains(QStringLiteral("$$"))
                         || m_currentMarkdown.contains(QStringLiteral("```mermaid"), Qt::CaseInsensitive)
                         || m_currentMarkdown.contains(QStringLiteral("> [!"), Qt::CaseInsensitive)
                         || m_currentMarkdown.contains(QStringLiteral("[^"));
    m_wysiwygNoticeBanner->setVisible(hasComplex);
}

void MainWindow::toggleOutlinePanel() {
    if (!m_outlinePanel) return;
    const bool nextVis = !m_outlinePanel->isVisible();
    m_outlinePanel->setVisible(nextVis);
    if (nextVis && m_editorOutlineSplit) {
        const int total = qMax(500, m_editorOutlineSplit->width());
        m_editorOutlineSplit->setSizes({total - 220, 220});
        refreshOutlinePanel();
        refreshBacklinksPanel();
    }
    if (m_outlinePanelAct) m_outlinePanelAct->setChecked(nextVis);
    refreshHeaderIcons();
}
