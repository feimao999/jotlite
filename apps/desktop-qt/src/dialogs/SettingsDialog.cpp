#include "SettingsDialog.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequenceEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include "SyncStatusDialog.h"
#include "core/I18n.h"
#include "core/IconProvider.h"
#include "core/JotClient.h"
#include "core/ThemeManager.h"
#include "platform/TrayAndHotkey.h"

namespace {

QWidget *wrapSettingsPage(const QString &title, const QString &subtitle, QWidget *content, QWidget *parent) {
    auto *scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setObjectName(QStringLiteral("SettingsContentArea"));

    auto *canvas = new QWidget();
    canvas->setObjectName(QStringLiteral("SettingsContentArea"));
    canvas->setAttribute(Qt::WA_StyledBackground, true);

    auto *outer = new QVBoxLayout(canvas);
    outer->setContentsMargins(28, 22, 28, 24);
    outer->setSpacing(14);

    // Constrain content column to clean Joplin 640px reading width
    auto *column = new QWidget(canvas);
    column->setMaximumWidth(640);
    auto *colLayout = new QVBoxLayout(column);
    colLayout->setContentsMargins(0, 0, 0, 0);
    colLayout->setSpacing(14);

    auto *titleLbl = new QLabel(title, column);
    titleLbl->setObjectName(QStringLiteral("SettingsPageTitle"));
    colLayout->addWidget(titleLbl);

    if (!subtitle.isEmpty()) {
        auto *descLbl = new QLabel(subtitle, column);
        descLbl->setObjectName(QStringLiteral("SettingsPageDesc"));
        descLbl->setWordWrap(true);
        colLayout->addWidget(descLbl);
    }

    auto *div = new QFrame(column);
    div->setFrameShape(QFrame::HLine);
    div->setStyleSheet(QStringLiteral("background: rgba(128,136,148,0.22); max-height: 1px; margin: 2px 0 4px 0;"));
    colLayout->addWidget(div);

    content->setParent(column);
    colLayout->addWidget(content);
    colLayout->addStretch(1);

    outer->addWidget(column);
    outer->addStretch(1);

    scroll->setWidget(canvas);
    return scroll;
}

QFrame *makeCard(const QString &title, QVBoxLayout **outLayout, QWidget *parent = nullptr) {
    auto *card = new QFrame(parent);
    card->setObjectName(QStringLiteral("SettingsCard"));
    card->setAttribute(Qt::WA_StyledBackground, true);
    auto *lay = new QVBoxLayout(card);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);
    if (!title.isEmpty()) {
        auto *lbl = new QLabel(title, card);
        lbl->setObjectName(QStringLiteral("SettingsCardTitle"));
        lay->addWidget(lbl);
    }
    if (outLayout) *outLayout = lay;
    return card;
}

void addField(QVBoxLayout *parent, const QString &label, QWidget *input, const QString &hint = QString()) {
    auto *box = new QVBoxLayout();
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(4);
    auto *lbl = new QLabel(label);
    lbl->setObjectName(QStringLiteral("SettingsFieldLabel"));
    box->addWidget(lbl);
    box->addWidget(input);
    if (!hint.isEmpty()) {
        auto *h = new QLabel(hint);
        h->setObjectName(QStringLiteral("SettingsFieldHint"));
        h->setWordWrap(true);
        box->addWidget(h);
    }
    parent->addLayout(box);
}

} // namespace

SettingsDialog::SettingsDialog(JotClient *client, const QJsonObject &currentSettings, QWidget *parent)
    : QDialog(parent), m_client(client), m_draft(currentSettings), m_savedSettings(currentSettings) {
    setWindowTitle(L("选项", "Options"));
    resize(920, 640);
    setMinimumSize(760, 520);

    m_oidcPollTimer = new QTimer(this);
    m_oidcPollTimer->setInterval(2000);
    connect(m_oidcPollTimer, &QTimer::timeout, this, [this]() {
        if (m_pendingOidcFlowId.isEmpty() || m_pendingOidcServerUrl.isEmpty()) {
            m_oidcPollTimer->stop();
            return;
        }
        m_client->callAsync(
            QStringLiteral("oidc_poll_login"),
            {{QStringLiteral("server_url"), m_pendingOidcServerUrl},
             {QStringLiteral("flow_id"), m_pendingOidcFlowId}},
            [this](const JotResult &r) {
                if (!r.ok) {
                    m_oidcPollTimer->stop();
                    showFeedback(r.error, true);
                    return;
                }
                const QJsonObject obj = r.value.toObject();
                const QString status = obj.value(QStringLiteral("status")).toString();
                if (status == QStringLiteral("completed")) {
                    m_oidcPollTimer->stop();
                    const QJsonObject sess = obj.value(QStringLiteral("session")).toObject();
                    m_draft.insert(QStringLiteral("auth_token"), sess.value(QStringLiteral("token")).toString());
                    m_draft.insert(QStringLiteral("email"), sess.value(QStringLiteral("email")).toString());
                    m_draft.insert(QStringLiteral("server_auth_mode"), QStringLiteral("oidc"));
                    m_oidcStatusLabel->setText(L("已登录：", "Logged in: ") + sess.value(QStringLiteral("email")).toString());
                    showFeedback(L("OIDC / SSO 登录成功", "OIDC / SSO login succeeded"), false);
                } else if (status == QStringLiteral("expired") || status == QStringLiteral("error")) {
                    m_oidcPollTimer->stop();
                    showFeedback(L("OIDC 登录已过期或失败，请重试", "OIDC login expired or failed"), true);
                }
            }
        );
    });

    // Edge-to-edge Joplin ConfigScreen layout: left icon rail | right content + bottom bar
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Left Navigation Rail
    auto *sidePanel = new QWidget(this);
    sidePanel->setObjectName(QStringLiteral("SettingsSidebar"));
    sidePanel->setAttribute(Qt::WA_StyledBackground, true);
    sidePanel->setFixedWidth(214);
    auto *sideLayout = new QVBoxLayout(sidePanel);
    sideLayout->setContentsMargins(0, 14, 0, 10);
    sideLayout->setSpacing(8);

    auto *sideTitle = new QLabel(L("选项", "Options"), sidePanel);
    sideTitle->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 700; padding: 0px 14px 2px 14px;"));
    sideLayout->addWidget(sideTitle);

    auto *searchWrap = new QWidget(sidePanel);
    auto *swLay = new QHBoxLayout(searchWrap);
    swLay->setContentsMargins(10, 0, 10, 4);
    m_tabSearch = new QLineEdit(searchWrap);
    m_tabSearch->setPlaceholderText(L("搜索设置…", "Search options…"));
    m_tabSearch->setClearButtonEnabled(true);
    m_tabSearch->addAction(IconProvider::icon(QStringLiteral("search"), QColor("#627184"), 12), QLineEdit::LeadingPosition);
    connect(m_tabSearch, &QLineEdit::textChanged, this, [this](const QString &q) {
        const QString needle = q.trimmed().toLower();
        for (int i = 0; i < m_tabList->count(); ++i) {
            auto *item = m_tabList->item(i);
            item->setHidden(!needle.isEmpty() && !item->text().toLower().contains(needle));
        }
    });
    swLay->addWidget(m_tabSearch);
    sideLayout->addWidget(searchWrap);

    m_tabList = new QListWidget(sidePanel);
    m_tabList->setIconSize(QSize(15, 15));
    m_tabList->setFocusPolicy(Qt::NoFocus);
    connect(m_tabList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_pages->count()) {
            m_pages->setCurrentIndex(row);
            clearFeedback();
        }
    });
    sideLayout->addWidget(m_tabList, 1);
    root->addWidget(sidePanel);

    // Right Main Pane (feedback bar + scrollable pages + clean footer bar)
    auto *rightPane = new QWidget(this);
    rightPane->setObjectName(QStringLiteral("SettingsContentArea"));
    rightPane->setAttribute(Qt::WA_StyledBackground, true);
    auto *rightLayout = new QVBoxLayout(rightPane);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);

    // Feedback toast bar
    m_feedbackBar = new QWidget(rightPane);
    m_feedbackBar->setVisible(false);
    auto *fbLayout = new QHBoxLayout(m_feedbackBar);
    fbLayout->setContentsMargins(20, 8, 14, 8);
    m_feedbackLabel = new QLabel(m_feedbackBar);
    m_feedbackLabel->setWordWrap(true);
    auto *fbClose = new QPushButton(QStringLiteral("×"), m_feedbackBar);
    fbClose->setFixedSize(22, 22);
    fbClose->setStyleSheet(QStringLiteral("padding: 0px; border: none; background: transparent; font-size: 14px;"));
    connect(fbClose, &QPushButton::clicked, this, &SettingsDialog::clearFeedback);
    fbLayout->addWidget(m_feedbackLabel, 1);
    fbLayout->addWidget(fbClose);
    rightLayout->addWidget(m_feedbackBar);

    m_pages = new QStackedWidget(rightPane);
    buildPages();
    rightLayout->addWidget(m_pages, 1);

    // Bottom Footer Bar
    auto *footerBar = new QWidget(rightPane);
    footerBar->setObjectName(QStringLiteral("SettingsFooter"));
    footerBar->setAttribute(Qt::WA_StyledBackground, true);
    auto *footer = new QHBoxLayout(footerBar);
    footer->setContentsMargins(20, 10, 20, 10);
    footer->setSpacing(8);
    footer->addStretch();

    auto *cancelBtn = new QPushButton(L("取消", "Cancel"), footerBar);
    cancelBtn->setMinimumWidth(76);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    auto *applyBtn = new QPushButton(L("应用", "Apply"), footerBar);
    applyBtn->setMinimumWidth(76);
    connect(applyBtn, &QPushButton::clicked, this, [this]() { handleSave(false); });

    auto *okBtn = new QPushButton(L("确定", "OK"), footerBar);
    okBtn->setProperty("primary", true);
    okBtn->setMinimumWidth(76);
    connect(okBtn, &QPushButton::clicked, this, [this]() { handleSave(true); });

    footer->addWidget(cancelBtn);
    footer->addWidget(applyBtn);
    footer->addWidget(okBtn);
    rightLayout->addWidget(footerBar);

    root->addWidget(rightPane, 1);

    loadFromDraft();
    m_tabList->setCurrentRow(0);
}

void SettingsDialog::buildPages() {
    const QColor iconCol("#627184");
    auto addTab = [this, iconCol](const QString &iconName, const QString &label,
                                  const QString &subtitle, QWidget *page) {
        auto *item = new QListWidgetItem(IconProvider::icon(iconName, iconCol, 15), label, m_tabList);
        item->setSizeHint(QSize(180, 34));
        m_pages->addWidget(wrapSettingsPage(label, subtitle, page, m_pages));
    };

    addTab("settings", L("通用", "General"), L("语言、日期时间格式、打印纸张、外部编辑器与回收站保留策略", "Language, date format, PDF page size, external editor, and trash retention"), buildGeneralPage());
    addTab("sync", L("同步", "Synchronisation"), L("配置 JotLite 自建服务器（普通登录或 OIDC）或 WebDAV 自动同步", "Configure JotLite Server or WebDAV synchronization"), buildSyncPage());
    addTab("palette", L("外观", "Appearance"), L("切换 8 套 Joplin 官方配色主题、编辑器字号与自定义样式", "Choose from 8 Joplin themes, font sizes, and custom styles"), buildAppearancePage());
    addTab("all-notes", L("笔记", "Note"), L("笔记列表密度、默认排序、新建焦点与图片压缩策略", "Note list density, sorting, focus behavior, and image resizing"), buildNotePage());
    addTab("markdown", QStringLiteral("Markdown"), L("按需开启或关闭 14 项 Joplin 兼容 Markdown 渲染扩展", "Toggle 14 Joplin-compatible Markdown rendering extensions"), buildMarkdownPage());
    addTab("edit", L("编辑器", "Editor"), L("配置默认编辑布局、行内渲染、括号配对、当前行高亮与阅读宽度", "Configure editor layout, inline rendering, auto-pairing, active line, and width"), buildEditorPage());
    addTab("lock", L("加密 (E2EE)", "Encryption"), L("端到端加密（Argon2id + AES-256-GCM）保护你的同步笔记", "End-to-end encryption for synced notes and attachments"), buildEncryptionPage());
    addTab("history", L("笔记历史", "Note History"), L("自动保存历史修订快照，防止误改丢失内容", "Automatic revision snapshots and retention days"), buildHistoryPage());
    addTab("sidebar", L("应用程序", "Application"), L("系统托盘常驻、最小化启动与全局唤出快捷键", "System tray icon, start minimized, and global show/hide hotkey"), buildApplicationPage());
    addTab("clipper", L("网络剪藏", "Web Clipper"), L("本地 127.0.0.1 HTTP 服务，供 Chrome / Firefox 剪藏扩展连接", "Local Web Clipper server for Chrome and Firefox extensions"), buildClipperPage());
    addTab("keyboard", L("键盘快捷键", "Keyboard Shortcuts"), L("点击任意命令即可录制自定义快捷键，支持冲突检测与 JSON 导入导出", "Customize shortcuts with conflict detection and JSON import/export"), buildKeymapPage());
    addTab("database", L("维护与诊断", "Maintenance"), L("数据目录位置、同步对象统计以及手动清理过期数据", "Data directory, sync diagnostics, and manual pruning"), buildMaintenancePage());
}

QWidget *SettingsDialog::buildGeneralPage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    QVBoxLayout *c1 = nullptr;
    root->addWidget(makeCard(L("区域与格式", "Locale & Formatting"), &c1, w));

    m_langCombo = new QComboBox(w);
    m_langCombo->addItem(QStringLiteral("简体中文 (zh-CN)"), QStringLiteral("zh-CN"));
    m_langCombo->addItem(QStringLiteral("English (en-US)"), QStringLiteral("en-US"));
    addField(c1, L("界面语言", "Language"), m_langCombo, L("切换语言后，重启应用可刷新全部菜单栏词条。", "Restart to refresh all menu labels after changing language."));

    auto *dtRow = new QHBoxLayout();
    dtRow->setSpacing(12);
    m_dateFmtCombo = new QComboBox(w);
    for (const QString &f : {QStringLiteral("YYYY/MM/DD"), QStringLiteral("YYYY-MM-DD"),
                             QStringLiteral("DD/MM/YYYY"), QStringLiteral("MM/DD/YYYY"),
                             QStringLiteral("DD.MM.YYYY")}) {
        m_dateFmtCombo->addItem(f, f);
    }
    m_timeFmtCombo = new QComboBox(w);
    m_timeFmtCombo->addItem(QStringLiteral("24 小时制 (HH:mm)"), QStringLiteral("HH:mm"));
    m_timeFmtCombo->addItem(QStringLiteral("12 小时制 (hh:mm A)"), QStringLiteral("hh:mm A"));

    auto *dCol = new QVBoxLayout();
    addField(dCol, L("日期格式", "Date format"), m_dateFmtCombo);
    auto *tCol = new QVBoxLayout();
    addField(tCol, L("时间格式", "Time format"), m_timeFmtCombo);
    dtRow->addLayout(dCol, 1);
    dtRow->addLayout(tCol, 1);
    c1->addLayout(dtRow);

    m_pdfSizeCombo = new QComboBox(w);
    for (const QString &s : {QStringLiteral("A4"), QStringLiteral("Letter"), QStringLiteral("Legal"), QStringLiteral("A5")}) {
        m_pdfSizeCombo->addItem(s, s);
    }
    addField(c1, L("PDF 导出纸张尺寸", "PDF export page size"), m_pdfSizeCombo);

    QVBoxLayout *c2 = nullptr;
    root->addWidget(makeCard(L("外部文本编辑器", "External Text Editor"), &c2, w));

    m_extEditorPath = new QLineEdit(w);
    m_extEditorPath->setPlaceholderText(L("留空则使用系统默认程序打开 .md 文件", "Leave blank for OS default application"));
    addField(c2, L("可执行文件路径", "Editor path"), m_extEditorPath);

    m_extEditorArgs = new QLineEdit(w);
    m_extEditorArgs->setPlaceholderText(L("例如 --wait 或留空", "Optional command-line arguments"));
    addField(c2, L("启动参数", "Arguments"), m_extEditorArgs);

    // Trash retention — separated into General page, matching upstream Joplin
    QVBoxLayout *c3 = nullptr;
    root->addWidget(makeCard(L("回收站", "Trash"), &c3, w));

    m_trashAutoDeleteCheck = new QCheckBox(L("自动删除回收站中超过保留天数的笔记", "Automatically delete notes in the trash after a number of days"), w);
    c3->addWidget(m_trashAutoDeleteCheck);

    m_trashTtlSpin = new QSpinBox(w);
    m_trashTtlSpin->setRange(1, 3650);
    m_trashTtlSpin->setSuffix(L(" 天", " days"));
    addField(c3, L("回收站保留天数", "Keep notes in the trash for"), m_trashTtlSpin);
    connect(m_trashAutoDeleteCheck, &QCheckBox::toggled, m_trashTtlSpin, &QSpinBox::setEnabled);

    return w;
}

QWidget *SettingsDialog::buildSyncPage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    QVBoxLayout *c1 = nullptr;
    root->addWidget(makeCard(L("同步目标与频率", "Target & Interval"), &c1, w));

    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(12);
    m_syncTargetCombo = new QComboBox(w);
    m_syncTargetCombo->addItem(L("无（仅本地）", "None (local only)"), QStringLiteral("none"));
    m_syncTargetCombo->addItem(L("JotLite 自建服务器", "JotLite Server"), QStringLiteral("jot_server"));
    m_syncTargetCombo->addItem(QStringLiteral("WebDAV"), QStringLiteral("webdav"));
    connect(m_syncTargetCombo, &QComboBox::currentIndexChanged, this, [this]() {
        clearFeedback();
        refreshSyncVisibility();
    });

    m_syncIntervalCombo = new QComboBox(w);
    m_syncIntervalCombo->addItem(L("禁用自动同步", "Disabled"), 0);
    m_syncIntervalCombo->addItem(L("每 1 分钟", "1 minute"), 60);
    m_syncIntervalCombo->addItem(L("每 5 分钟", "5 minutes"), 300);
    m_syncIntervalCombo->addItem(L("每 10 分钟", "10 minutes"), 600);
    m_syncIntervalCombo->addItem(L("每 30 分钟", "30 minutes"), 1800);
    m_syncIntervalCombo->addItem(L("每 1 小时", "1 hour"), 3600);

    auto *tgCol = new QVBoxLayout();
    addField(tgCol, L("同步目标", "Synchronisation target"), m_syncTargetCombo);
    auto *ivCol = new QVBoxLayout();
    addField(ivCol, L("自动同步间隔", "Synchronisation interval"), m_syncIntervalCombo);
    topRow->addLayout(tgCol, 1);
    topRow->addLayout(ivCol, 1);
    c1->addLayout(topRow);

    m_resourceDownloadModeCombo = new QComboBox(w);
    m_resourceDownloadModeCombo->addItem(L("始终下载全部附件（推荐）", "Always download attachments"), QStringLiteral("always"));
    m_resourceDownloadModeCombo->addItem(L("自动（按需优先同步正文）", "Auto"), QStringLiteral("auto"));
    m_resourceDownloadModeCombo->addItem(L("手动（仅查看时按需下载，节省硬盘）", "Manual / On-demand"), QStringLiteral("manual"));
    addField(c1, L("附件下载策略", "Attachment download behaviour"), m_resourceDownloadModeCombo,
             L("设为「手动」时同步仅拉取笔记正文，图片与附件在打开或查看时按需下载。",
               "Manual mode syncs note text only and fetches attachments on demand."));

    // JotLite Server Card (Password vs OIDC)
    QVBoxLayout *jsLayout = nullptr;
    m_jotServerBox = makeCard(L("JotLite 服务器配置", "JotLite Server"), &jsLayout, w);
    root->addWidget(m_jotServerBox);

    m_serverUrlEdit = new QLineEdit(m_jotServerBox);
    m_serverUrlEdit->setPlaceholderText(QStringLiteral("https://notes.example.com"));
    connect(m_serverUrlEdit, &QLineEdit::textEdited, this, &SettingsDialog::clearFeedback);
    addField(jsLayout, L("服务器地址 (URL)", "Server URL"), m_serverUrlEdit);

    m_authTabs = new QTabWidget(m_jotServerBox);
    connect(m_authTabs, &QTabWidget::currentChanged, this, [this](int) { clearFeedback(); });

    auto *pwTab = new QWidget();
    auto *pwLay = new QVBoxLayout(pwTab);
    pwLay->setContentsMargins(14, 14, 14, 14);
    pwLay->setSpacing(10);
    m_emailEdit = new QLineEdit(pwTab);
    m_emailEdit->setPlaceholderText(QStringLiteral("user@example.com"));
    connect(m_emailEdit, &QLineEdit::textEdited, this, &SettingsDialog::clearFeedback);
    addField(pwLay, L("账号邮箱", "Email"), m_emailEdit);

    m_serverPassEdit = new QLineEdit(pwTab);
    m_serverPassEdit->setEchoMode(QLineEdit::Password);
    connect(m_serverPassEdit, &QLineEdit::textEdited, this, &SettingsDialog::clearFeedback);
    addField(pwLay, L("密码", "Password"), m_serverPassEdit,
             L("与原版 Joplin Server 一致：保存后同步时自动认证并在 401 过期时无感续期。",
               "Auto-authenticates and transparently renews expired sessions during sync."));
    m_authTabs->addTab(pwTab, L("普通登录（邮箱 / 密码）", "Email / Password"));

    auto *oidcTab = new QWidget();
    auto *oidcLay = new QVBoxLayout(oidcTab);
    oidcLay->setContentsMargins(14, 14, 14, 14);
    oidcLay->setSpacing(10);
    m_oidcStatusLabel = new QLabel(L("尚未通过 OIDC / SSO 登录", "Not signed in via OIDC / SSO"), oidcTab);
    oidcLay->addWidget(m_oidcStatusLabel);
    auto *oidcBtns = new QHBoxLayout();
    m_oidcLoginBtn = new QPushButton(L("使用 OIDC / SSO 登录", "Sign in with OIDC / SSO"), oidcTab);
    m_oidcLoginBtn->setProperty("primary", true);
    connect(m_oidcLoginBtn, &QPushButton::clicked, this, &SettingsDialog::handleStartOidcLogin);
    m_oidcLogoutBtn = new QPushButton(L("退出登录", "Sign out"), oidcTab);
    connect(m_oidcLogoutBtn, &QPushButton::clicked, this, &SettingsDialog::handleOidcLogout);
    oidcBtns->addWidget(m_oidcLoginBtn);
    oidcBtns->addWidget(m_oidcLogoutBtn);
    oidcBtns->addStretch();
    oidcLay->addLayout(oidcBtns);
    m_authTabs->addTab(oidcTab, L("OIDC / SSO 登录", "OIDC / SSO"));
    jsLayout->addWidget(m_authTabs);

    // WebDAV Card
    QVBoxLayout *wdLay = nullptr;
    m_webdavBox = makeCard(QStringLiteral("WebDAV"), &wdLay, w);
    root->addWidget(m_webdavBox);

    m_webdavUrlEdit = new QLineEdit(m_webdavBox);
    m_webdavUrlEdit->setPlaceholderText(QStringLiteral("https://dav.example.com/jotlite/"));
    connect(m_webdavUrlEdit, &QLineEdit::textEdited, this, &SettingsDialog::clearFeedback);
    addField(wdLay, L("WebDAV 地址", "WebDAV URL"), m_webdavUrlEdit);

    m_webdavUserEdit = new QLineEdit(m_webdavBox);
    addField(wdLay, L("用户名", "Username"), m_webdavUserEdit);

    m_webdavPassEdit = new QLineEdit(m_webdavBox);
    m_webdavPassEdit->setEchoMode(QLineEdit::Password);
    addField(wdLay, L("密码", "Password"), m_webdavPassEdit);

    // Check Sync button
    auto *checkRow = new QHBoxLayout();
    auto *checkBtn = new QPushButton(L("检查同步配置", "Check synchronisation configuration"), w);
    connect(checkBtn, &QPushButton::clicked, this, &SettingsDialog::handleCheckSyncConfig);
    checkRow->addWidget(checkBtn);
    checkRow->addStretch();
    root->addLayout(checkRow);

    // Advanced Network Card
    QVBoxLayout *advLay = nullptr;
    root->addWidget(makeCard(L("高级网络与保护", "Advanced Network Options"), &advLay, w));

    m_ignoreTlsCheck = new QCheckBox(L("忽略自签名 TLS 证书错误", "Ignore TLS certificate errors"), w);
    advLay->addWidget(m_ignoreTlsCheck);

    m_failsafeCheck = new QCheckBox(L("防误删保护（远端清空时拒绝清空本地笔记）", "Fail-safe wipe protection"), w);
    advLay->addWidget(m_failsafeCheck);

    m_proxyUrlEdit = new QLineEdit(w);
    m_proxyUrlEdit->setPlaceholderText(QStringLiteral("http://127.0.0.1:7890"));
    addField(advLay, L("HTTP 代理地址", "Proxy URL"), m_proxyUrlEdit);

    auto *numRow = new QHBoxLayout();
    numRow->setSpacing(12);
    m_timeoutSpin = new QSpinBox(w);
    m_timeoutSpin->setRange(5, 600);
    m_timeoutSpin->setSuffix(L(" 秒", " s"));
    m_concurrencySpin = new QSpinBox(w);
    m_concurrencySpin->setRange(1, 32);

    auto *toCol = new QVBoxLayout();
    addField(toCol, L("请求超时", "Timeout"), m_timeoutSpin);
    auto *ccCol = new QVBoxLayout();
    addField(ccCol, L("最大并发连接", "Max concurrent connections"), m_concurrencySpin);
    numRow->addLayout(toCol, 1);
    numRow->addLayout(ccCol, 1);
    advLay->addLayout(numRow);

    // Sync Maintenance (Advanced recovery tools matching upstream Joplin)
    QVBoxLayout *maintLay = nullptr;
    root->addWidget(makeCard(L("同步维护（高级）", "Synchronisation Maintenance"), &maintLay, w));

    auto *maintHint = new QLabel(
        L("当同步目标异常、需要重建远端数据或丢弃本地缓存重新全量拉取时使用。",
          "Use when recovering sync state: re-upload all local items or wipe local cache and re-download from target."),
        w
    );
    maintHint->setObjectName(QStringLiteral("SettingsFieldHint"));
    maintHint->setWordWrap(true);
    maintLay->addWidget(maintHint);

    auto *maintBtns = new QHBoxLayout();
    maintBtns->setSpacing(8);
    auto *reuploadBtn = new QPushButton(L("重新上传本地数据到同步目标", "Re-upload local data to sync target"), w);
    connect(reuploadBtn, &QPushButton::clicked, this, &SettingsDialog::handleReuploadAll);
    auto *redownloadBtn = new QPushButton(L("清空本地并从远端重新下载", "Delete local data and re-download"), w);
    redownloadBtn->setProperty("danger", true);
    connect(redownloadBtn, &QPushButton::clicked, this, &SettingsDialog::handleClearLocalAndRedownload);
    maintBtns->addWidget(reuploadBtn);
    maintBtns->addWidget(redownloadBtn);
    maintBtns->addStretch();
    maintLay->addLayout(maintBtns);

    return w;
}

QWidget *SettingsDialog::buildAppearancePage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    QVBoxLayout *c1 = nullptr;
    root->addWidget(makeCard(L("主题与配色", "Theme"), &c1, w));

    m_themeCombo = new QComboBox(w);
    for (const QString &id : ThemeManager::allThemeIds()) {
        m_themeCombo->addItem(ThemeManager::displayName(id), id);
    }
    addField(c1, L("当前主题", "Theme"), m_themeCombo);

    m_preferredDarkCombo = new QComboBox(w);
    for (const QString &id : {QStringLiteral("dark"), QStringLiteral("dracula"),
                              QStringLiteral("solarized-dark"), QStringLiteral("nord"),
                              QStringLiteral("aritim-dark"), QStringLiteral("oled-dark")}) {
        m_preferredDarkCombo->addItem(ThemeManager::displayName(id), id);
    }
    addField(c1, L("跟随系统深色时的偏好主题", "Preferred dark theme"), m_preferredDarkCombo);

    QVBoxLayout *c2 = nullptr;
    root->addWidget(makeCard(L("编辑器排版与自定义样式", "Typography & Custom Styles"), &c2, w));

    m_fontSizeSpin = new QSpinBox(w);
    m_fontSizeSpin->setRange(10, 26);
    m_fontSizeSpin->setSuffix(QStringLiteral(" px"));
    addField(c2, L("编辑器与预览字号", "Editor font size"), m_fontSizeSpin);

    m_editorFontEdit = new QLineEdit(w);
    m_editorFontEdit->setPlaceholderText(L("留空使用默认统一 Joplin 字体，或填写 Consolas / JetBrains Mono", "Optional font family"));
    addField(c2, L("自定义编辑器字体", "Editor font family"), m_editorFontEdit);

    auto *cssRow = new QHBoxLayout();
    auto *chromeBtn = new QPushButton(L("自定义界面样式 (userchrome.css)", "Custom stylesheet (userchrome.css)"), w);
    connect(chromeBtn, &QPushButton::clicked, this, [this]() {
        m_client->call(QStringLiteral("open_custom_css_external"), {{QStringLiteral("kind"), QStringLiteral("userchrome")}});
    });
    auto *styleBtn = new QPushButton(L("自定义笔记样式 (userstyle.css)", "Custom rendered Markdown (userstyle.css)"), w);
    connect(styleBtn, &QPushButton::clicked, this, [this]() {
        m_client->call(QStringLiteral("open_custom_css_external"), {{QStringLiteral("kind"), QStringLiteral("userstyle")}});
    });
    cssRow->addWidget(chromeBtn);
    cssRow->addWidget(styleBtn);
    cssRow->addStretch();
    c2->addLayout(cssRow);

    return w;
}

QWidget *SettingsDialog::buildNotePage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    QVBoxLayout *c1 = nullptr;
    root->addWidget(makeCard(L("笔记列表与排序", "Note List & Sorting"), &c1, w));

    m_densityCombo = new QComboBox(w);
    m_densityCombo->addItem(L("紧凑（单行标题，对齐原版 Joplin）", "Compact"), QStringLiteral("compact"));
    m_densityCombo->addItem(L("详细（标题 + 摘要）", "Detailed"), QStringLiteral("detailed"));
    addField(c1, L("列表显示密度", "List density"), m_densityCombo);

    auto *sortRow = new QHBoxLayout();
    sortRow->setSpacing(12);
    m_sortFieldCombo = new QComboBox(w);
    m_sortFieldCombo->addItem(L("更新时间", "Updated date"), QStringLiteral("updated_at"));
    m_sortFieldCombo->addItem(L("创建时间", "Created date"), QStringLiteral("created_at"));
    m_sortFieldCombo->addItem(L("标题", "Title"), QStringLiteral("title"));
    m_sortFieldCombo->addItem(L("自定义顺序（拖拽排序）", "Custom order"), QStringLiteral("order"));

    m_sortOrderCombo = new QComboBox(w);
    m_sortOrderCombo->addItem(L("降序（最新在前）", "Descending"), QStringLiteral("desc"));
    m_sortOrderCombo->addItem(L("升序", "Ascending"), QStringLiteral("asc"));

    auto *sfCol = new QVBoxLayout();
    addField(sfCol, L("默认排序字段", "Sort field"), m_sortFieldCombo);
    auto *soCol = new QVBoxLayout();
    addField(soCol, L("排序方向", "Sort order"), m_sortOrderCombo);
    sortRow->addLayout(sfCol, 1);
    sortRow->addLayout(soCol, 1);
    c1->addLayout(sortRow);

    auto *focusRow = new QHBoxLayout();
    focusRow->setSpacing(12);
    m_newNoteFocusCombo = new QComboBox(w);
    m_newNoteFocusCombo->addItem(L("聚焦到标题", "Focus title"), QStringLiteral("title"));
    m_newNoteFocusCombo->addItem(L("聚焦到正文", "Focus note body"), QStringLiteral("body"));
    m_newTodoFocusCombo = new QComboBox(w);
    m_newTodoFocusCombo->addItem(L("聚焦到标题", "Focus title"), QStringLiteral("title"));
    m_newTodoFocusCombo->addItem(L("聚焦到正文", "Focus note body"), QStringLiteral("body"));
    auto *nfCol = new QVBoxLayout();
    addField(nfCol, L("新建笔记时默认聚焦", "When creating a new note"), m_newNoteFocusCombo);
    auto *tfCol = new QVBoxLayout();
    addField(tfCol, L("新建待办时默认聚焦", "When creating a new to-do"), m_newTodoFocusCombo);
    focusRow->addLayout(nfCol, 1);
    focusRow->addLayout(tfCol, 1);
    c1->addLayout(focusRow);

    QVBoxLayout *c2 = nullptr;
    root->addWidget(makeCard(L("图片与附件", "Images & Attachments"), &c2, w));

    m_imageResizeCombo = new QComboBox(w);
    m_imageResizeCombo->addItem(L("总是询问（默认）", "Always ask"), QStringLiteral("ask"));
    m_imageResizeCombo->addItem(L("总是压缩（最大 1920px）", "Always resize (max 1920px)"), QStringLiteral("always"));
    m_imageResizeCombo->addItem(L("从不压缩（保留原图）", "Never resize"), QStringLiteral("never"));
    addField(c2, L("压缩大图", "Resize large images"), m_imageResizeCombo,
             L("在粘贴、拖拽或添加超过 1920 像素的大图前提示是否缩放，节省空间并加快同步。",
               "Shrink images larger than 1920px before attaching them to notes."));

    return w;
}

QWidget *SettingsDialog::buildMarkdownPage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    QVBoxLayout *c1 = nullptr;
    root->addWidget(makeCard(L("Markdown 语法与渲染扩展", "Markdown Extensions"), &c1, w));

    const QList<QPair<QString, QString>> items = {
        {"softbreaks", L("启用软换行（单个换行即折行）", "Enable soft breaks")},
        {"typographer", L("智能排版引号与破折号 (Typographer)", "Enable typographer")},
        {"linkify", L("自动识别纯文本链接 (Linkify)", "Enable linkify")},
        {"katex", L("启用数学公式语法 ($ / $$)", "Enable math expressions")},
        {"mermaid", L("启用 Mermaid 代码块标识", "Enable Mermaid blocks")},
        {"mark", L("启用高亮语法 (==高亮==)", "Enable ==mark==")},
        {"insert", L("启用下划线语法 (++下划线++)", "Enable ++insert++")},
        {"sub", L("启用下标语法 (~sub~)", "Enable ~subscript~")},
        {"sup", L("启用上标语法 (^sup^)", "Enable ^superscript^")},
        {"footnote", L("启用脚注语法 ([^1])", "Enable footnotes")},
        {"toc", L("启用目录语法 ([toc])", "Enable [toc]")},
        {"deflist", L("启用定义列表 (deflist)", "Enable definition lists")},
        {"emoji", L("启用 Emoji 短码 (:smile:)", "Enable emoji shortcodes")},
    };
    for (const auto &pair : items) {
        auto *cb = new QCheckBox(pair.second, w);
        m_mdChecks.insert(pair.first, cb);
        c1->addWidget(cb);
    }
    auto *nativeNote = new QLabel(
        L("说明：代码块已内置纯原生语法高亮，数学公式在原生预览中采用轻量符号排版；如需渲染 Mermaid 流程图或完整 KaTeX，可点击菜单「笔记 → 在系统浏览器中预览」（保持零 WebView 极低内存）。",
          "Note: Code blocks use native syntax highlighting and math uses lightweight native formatting. For Mermaid diagrams or full KaTeX, use Note → Preview in System Browser (keeps zero-WebView low RAM)."),
        w
    );
    nativeNote->setObjectName(QStringLiteral("SettingsFieldHint"));
    nativeNote->setWordWrap(true);
    c1->addWidget(nativeNote);
    return w;
}

QWidget *SettingsDialog::buildEditorPage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    QVBoxLayout *c1 = nullptr;
    root->addWidget(makeCard(L("默认编辑视图", "Default Editor View"), &c1, w));

    m_defaultModeCombo = new QComboBox(w);
    m_defaultModeCombo->addItem(L("Markdown 分屏（左源码 + 右预览）", "Markdown Split"), QStringLiteral("split"));
    m_defaultModeCombo->addItem(L("仅 Markdown 源码", "Markdown Editor Only"), QStringLiteral("edit"));
    m_defaultModeCombo->addItem(L("仅预览", "Preview Only"), QStringLiteral("preview"));
    m_defaultModeCombo->addItem(L("所见即所得富文本 (WYSIWYG)", "Rich Text (WYSIWYG)"), QStringLiteral("wysiwyg"));
    addField(c1, L("启动时默认布局", "Default layout"), m_defaultModeCombo);

    QVBoxLayout *c2 = nullptr;
    root->addWidget(makeCard(L("Markdown 编辑器", "Markdown Editor"), &c2, w));

    m_inlineRenderingCheck = new QCheckBox(L("Markdown 编辑器：在编辑器中渲染标记", "Markdown editor: Render markup in editor"), w);
    c2->addWidget(m_inlineRenderingCheck);
    auto *inlineHint = new QLabel(
        L("在未放置光标的所有行上渲染 Markdown 标记（自动隐藏 **、==、# 等符号并将 --- 显示为水平分割线）；光标移入该行时还原源码。",
          "Renders markup on all lines that don't include the cursor."),
        w
    );
    inlineHint->setObjectName(QStringLiteral("SettingsFieldHint"));
    inlineHint->setWordWrap(true);
    c2->addWidget(inlineHint);

    m_autoBracesCheck = new QCheckBox(L("自动补全括号、方括号与引号", "Auto-pair braces, parentheses, quotations, etc."), w);
    c2->addWidget(m_autoBracesCheck);

    m_highlightActiveLineCheck = new QCheckBox(L("Markdown 编辑器：高亮当前行", "Markdown editor: Highlight active line"), w);
    c2->addWidget(m_highlightActiveLineCheck);

    m_lineNumbersCheck = new QCheckBox(L("Markdown 编辑器：显示左侧行号", "Markdown editor: Show line numbers"), w);
    c2->addWidget(m_lineNumbersCheck);

    m_editorMaxWidthSpin = new QSpinBox(w);
    m_editorMaxWidthSpin->setRange(0, 1600);
    m_editorMaxWidthSpin->setSingleStep(40);
    m_editorMaxWidthSpin->setSuffix(QStringLiteral(" px"));
    m_editorMaxWidthSpin->setSpecialValueText(L("自适应全宽 (0)", "Full width (0)"));
    addField(c2, L("编辑器最大内容宽度", "Editor maximum width"), m_editorMaxWidthSpin,
             L("设为 0 表示铺满窗口；设为正值（如 760 px）时编辑区自动居中显示。",
               "Set to 0 for full width, or a positive pixel width (e.g. 760 px) for centered reading."));
    return w;
}

QWidget *SettingsDialog::buildEncryptionPage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    QVBoxLayout *c1 = nullptr;
    root->addWidget(makeCard(L("端到端加密管理", "End-to-End Encryption"), &c1, w));

    m_e2eeStatusLabel = new QLabel(w);
    m_e2eeStatusLabel->setWordWrap(true);
    m_e2eeStatusLabel->setStyleSheet(QStringLiteral("font-weight: 600;"));
    c1->addWidget(m_e2eeStatusLabel);

    m_e2eePassEdit = new QLineEdit(w);
    m_e2eePassEdit->setEchoMode(QLineEdit::Password);
    addField(c1, L("主密码", "Master passphrase"), m_e2eePassEdit);

    m_e2eeNewPassEdit = new QLineEdit(w);
    m_e2eeNewPassEdit->setEchoMode(QLineEdit::Password);
    m_e2eeNewPassEdit->setPlaceholderText(L("仅修改主密码时填写", "Only needed when changing passphrase"));
    addField(c1, L("新主密码", "New passphrase"), m_e2eeNewPassEdit);

    auto *btns = new QHBoxLayout();
    auto *enableBtn = new QPushButton(L("启用加密", "Enable E2EE"), w);
    enableBtn->setProperty("primary", true);
    connect(enableBtn, &QPushButton::clicked, this, [this]() {
        const QString p = m_e2eePassEdit->text();
        if (p.length() < 6) { showFeedback(L("主密码至少 6 位", "Passphrase must be at least 6 chars"), true); return; }
        m_client->callAsync(QStringLiteral("enable_e2ee"), {{QStringLiteral("passphrase"), p}}, [this](const JotResult &r) {
            showFeedback(r.ok ? L("已启用端到端加密", "E2EE enabled") : r.error, !r.ok);
            refreshE2eePanel();
        });
    });

    auto *unlockBtn = new QPushButton(L("解锁", "Unlock"), w);
    connect(unlockBtn, &QPushButton::clicked, this, [this]() {
        m_client->callAsync(QStringLiteral("unlock_e2ee"), {{QStringLiteral("passphrase"), m_e2eePassEdit->text()}}, [this](const JotResult &r) {
            showFeedback(r.ok ? L("已解锁", "Unlocked") : r.error, !r.ok);
            refreshE2eePanel();
        });
    });

    auto *lockBtn = new QPushButton(L("锁定", "Lock"), w);
    connect(lockBtn, &QPushButton::clicked, this, [this]() {
        const JotResult r = m_client->call(QStringLiteral("lock_e2ee"));
        showFeedback(r.ok ? L("已锁定", "Locked") : r.error, !r.ok);
        refreshE2eePanel();
    });

    auto *changeBtn = new QPushButton(L("修改主密码", "Change"), w);
    connect(changeBtn, &QPushButton::clicked, this, [this]() {
        m_client->callAsync(
            QStringLiteral("change_e2ee_passphrase"),
            {{QStringLiteral("old_passphrase"), m_e2eePassEdit->text()},
             {QStringLiteral("new_passphrase"), m_e2eeNewPassEdit->text()}},
            [this](const JotResult &r) {
                showFeedback(r.ok ? L("主密码已更新", "Passphrase updated") : r.error, !r.ok);
                refreshE2eePanel();
            }
        );
    });

    auto *disableBtn = new QPushButton(L("停用加密", "Disable"), w);
    disableBtn->setProperty("danger", true);
    connect(disableBtn, &QPushButton::clicked, this, [this]() {
        const JotResult r = m_client->call(QStringLiteral("disable_e2ee"));
        showFeedback(r.ok ? L("已停用加密", "E2EE disabled") : r.error, !r.ok);
        refreshE2eePanel();
    });

    btns->addWidget(enableBtn);
    btns->addWidget(unlockBtn);
    btns->addWidget(lockBtn);
    btns->addWidget(changeBtn);
    btns->addWidget(disableBtn);
    btns->addStretch();
    c1->addLayout(btns);

    auto *recRow = new QHBoxLayout();
    recRow->setSpacing(8);
    auto *exportRecBtn = new QPushButton(L("导出恢复密钥…", "Export recovery key…"), w);
    connect(exportRecBtn, &QPushButton::clicked, this, &SettingsDialog::handleExportRecoveryKey);
    auto *useRecBtn = new QPushButton(L("使用恢复密钥重置主密码…", "Recover with recovery key…"), w);
    connect(useRecBtn, &QPushButton::clicked, this, &SettingsDialog::handleRecoverWithKey);
    recRow->addWidget(exportRecBtn);
    recRow->addWidget(useRecBtn);
    recRow->addStretch();
    c1->addLayout(recRow);

    // Local Vault At-Rest Encryption & Startup Password Lock
    QVBoxLayout *c2 = nullptr;
    root->addWidget(makeCard(L("本地数据库加密与启动口令锁", "Local Database Encryption & Startup Lock"), &c2, w));

    auto *vaultDesc = new QLabel(
        L("启用后，退出 JotLite 时会自动使用 Argon2id + AES-256-GCM 加密本地数据库文件（jotlite.db.enc）；下次启动时需输入口令方可打开。",
          "When enabled, JotLite encrypts the local SQLite database (jotlite.db.enc) with Argon2id + AES-256-GCM on exit and requires your passphrase on startup."),
        w
    );
    vaultDesc->setObjectName(QStringLiteral("SettingsFieldHint"));
    vaultDesc->setWordWrap(true);
    c2->addWidget(vaultDesc);

    m_vaultLockStatusLabel = new QLabel(w);
    m_vaultLockStatusLabel->setStyleSheet(QStringLiteral("font-weight: 600;"));
    c2->addWidget(m_vaultLockStatusLabel);

    m_vaultPassEdit = new QLineEdit(w);
    m_vaultPassEdit->setEchoMode(QLineEdit::Password);
    m_vaultPassEdit->setPlaceholderText(L("输入本地启动口令（至少 6 位）", "Enter startup passphrase (min 6 chars)"));
    addField(c2, L("本地启动口令", "Startup passphrase"), m_vaultPassEdit);

    auto *vBtns = new QHBoxLayout();
    vBtns->setSpacing(8);
    auto *enableVaultBtn = new QPushButton(L("启用启动口令加密", "Enable startup lock"), w);
    enableVaultBtn->setProperty("primary", true);
    connect(enableVaultBtn, &QPushButton::clicked, this, [this]() {
        const QString p = m_vaultPassEdit->text();
        if (p.length() < 6) {
            showFeedback(L("启动口令至少需要 6 位字符", "Passphrase must be at least 6 characters"), true);
            return;
        }
        showFeedback(L("正在配置本地加密锁…", "Configuring local vault lock…"), false);
        m_client->callAsync(QStringLiteral("enable_vault_lock"), {{QStringLiteral("passphrase"), p}}, [this](const JotResult &r) {
            if (r.ok) {
                m_vaultPassEdit->clear();
                showFeedback(L("已启用本地数据库加密与启动口令锁（退出程序后立即落盘加密）", "Local vault lock enabled (database encrypts on exit)"), false);
            } else {
                showFeedback(r.error, true);
            }
            refreshVaultLockPanel();
        });
    });
    auto *disableVaultBtn = new QPushButton(L("停用启动口令锁", "Disable startup lock"), w);
    disableVaultBtn->setProperty("danger", true);
    connect(disableVaultBtn, &QPushButton::clicked, this, [this]() {
        const QString p = m_vaultPassEdit->text();
        if (p.isEmpty()) {
            showFeedback(L("请先输入当前启动口令以验证停用", "Enter current startup passphrase to disable"), true);
            return;
        }
        m_client->callAsync(QStringLiteral("disable_vault_lock"), {{QStringLiteral("passphrase"), p}}, [this](const JotResult &r) {
            if (r.ok) {
                m_vaultPassEdit->clear();
                showFeedback(L("已停用本地数据库启动口令锁", "Local vault lock disabled"), false);
            } else {
                showFeedback(r.error, true);
            }
            refreshVaultLockPanel();
        });
    });
    vBtns->addWidget(enableVaultBtn);
    vBtns->addWidget(disableVaultBtn);
    vBtns->addStretch();
    c2->addLayout(vBtns);
    return w;
}

QWidget *SettingsDialog::buildHistoryPage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    QVBoxLayout *c1 = nullptr;
    root->addWidget(makeCard(L("版本保留策略", "Revision Retention"), &c1, w));

    m_revEnabledCheck = new QCheckBox(L("启用笔记修订历史自动快照", "Enable note revision history"), w);
    c1->addWidget(m_revEnabledCheck);

    m_revTtlSpin = new QSpinBox(w);
    m_revTtlSpin->setRange(1, 3650);
    m_revTtlSpin->setSuffix(L(" 天", " days"));
    addField(c1, L("保留历史天数", "Keep note history for"), m_revTtlSpin);
    return w;
}

QWidget *SettingsDialog::buildApplicationPage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    QVBoxLayout *c1 = nullptr;
    root->addWidget(makeCard(L("启动、托盘与后台行为", "Startup, Tray & Hotkey"), &c1, w));

    m_autostartCheck = new QCheckBox(L("开机自动启动 JotLite", "Start JotLite automatically on system login"), w);
    c1->addWidget(m_autostartCheck);

    m_trayCheck = new QCheckBox(L("显示系统托盘图标（关闭窗口时最小化到托盘）", "Show tray icon"), w);
    c1->addWidget(m_trayCheck);

    m_startMinCheck = new QCheckBox(L("启动时最小化到托盘", "Start application minimized in tray"), w);
    c1->addWidget(m_startMinCheck);

    m_globalHotkeyEdit = new QLineEdit(w);
    m_globalHotkeyEdit->setPlaceholderText(QStringLiteral("Ctrl+Alt+J"));
    addField(c1, L("全局显示 / 隐藏窗口快捷键", "Global show/hide hotkey"), m_globalHotkeyEdit,
             L("留空表示禁用全局快捷键。", "Leave blank to disable global hotkey."));
    return w;
}

QWidget *SettingsDialog::buildClipperPage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    QVBoxLayout *c1 = nullptr;
    root->addWidget(makeCard(L("本地 Web Clipper 服务", "Local Web Clipper Service"), &c1, w));

    m_clipperStatusLabel = new QLabel(w);
    m_clipperStatusLabel->setStyleSheet(QStringLiteral("font-weight: 600;"));
    c1->addWidget(m_clipperStatusLabel);

    m_clipperEnabledCheck = new QCheckBox(L("启用本地 Web Clipper 服务 (127.0.0.1)", "Enable Web Clipper service"), w);
    c1->addWidget(m_clipperEnabledCheck);

    m_clipperPortSpin = new QSpinBox(w);
    m_clipperPortSpin->setRange(1024, 65535);
    addField(c1, L("监听端口", "Port"), m_clipperPortSpin);

    auto *tokWidget = new QWidget(w);
    auto *tokRow = new QHBoxLayout(tokWidget);
    tokRow->setContentsMargins(0, 0, 0, 0);
    tokRow->setSpacing(6);
    m_clipperTokenEdit = new QLineEdit(tokWidget);
    m_clipperTokenEdit->setReadOnly(true);
    auto *copyTokBtn = new QPushButton(L("复制", "Copy"), tokWidget);
    connect(copyTokBtn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_clipperTokenEdit->text());
        showFeedback(L("已复制 Clipper 令牌", "Clipper token copied"), false);
    });
    auto *regenBtn = new QPushButton(L("重新生成", "Regenerate"), tokWidget);
    connect(regenBtn, &QPushButton::clicked, this, [this]() {
        const JotResult r = m_client->call(QStringLiteral("regenerate_clipper_token"));
        if (r.ok) {
            m_clipperTokenEdit->setText(r.value.toString());
            m_draft.insert(QStringLiteral("clipper_token"), r.value.toString());
            showFeedback(L("已重新生成令牌", "Token regenerated"), false);
        }
    });
    tokRow->addWidget(m_clipperTokenEdit, 1);
    tokRow->addWidget(copyTokBtn);
    tokRow->addWidget(regenBtn);
    addField(c1, L("授权令牌", "Authorization token"), tokWidget);
    return w;
}

QWidget *SettingsDialog::buildKeymapPage() {
    auto *w = new QWidget();
    auto *layout = new QVBoxLayout(w);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *topBtns = new QHBoxLayout();
    auto *importBtn = new QPushButton(L("导入 JSON", "Import JSON"), w);
    connect(importBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, L("导入快捷键", "Import keymap"), {}, QStringLiteral("JSON (*.json)"));
        if (p.isEmpty()) return;
        QFile f(p);
        if (f.open(QIODevice::ReadOnly)) {
            m_keymap.loadOverridesJson(QString::fromUtf8(f.readAll()));
            populateKeymapTable();
            showFeedback(L("已导入快捷键配置", "Keymap imported"), false);
        }
    });
    auto *exportBtn = new QPushButton(L("导出 JSON", "Export JSON"), w);
    connect(exportBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getSaveFileName(this, L("导出快捷键", "Export keymap"), QStringLiteral("jotlite-keymap.json"), QStringLiteral("JSON (*.json)"));
        if (p.isEmpty()) return;
        QFile f(p);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(m_keymap.exportOverridesJson().toUtf8());
            showFeedback(L("已导出快捷键配置", "Keymap exported"), false);
        }
    });
    auto *resetBtn = new QPushButton(L("全部恢复默认", "Reset all"), w);
    connect(resetBtn, &QPushButton::clicked, this, [this]() {
        m_keymap.resetAll();
        populateKeymapTable();
    });
    topBtns->addWidget(importBtn);
    topBtns->addWidget(exportBtn);
    topBtns->addStretch();
    topBtns->addWidget(resetBtn);
    layout->addLayout(topBtns);

    m_keymapTable = new QTableWidget(0, 2, w);
    m_keymapTable->setMinimumHeight(380);
    m_keymapTable->setHorizontalHeaderLabels({L("功能", "Command"), L("快捷键（点击录制）", "Shortcut")});
    m_keymapTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_keymapTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_keymapTable->setColumnWidth(1, 180);
    m_keymapTable->verticalHeader()->setVisible(false);
    layout->addWidget(m_keymapTable, 1);
    return w;
}

QWidget *SettingsDialog::buildMaintenancePage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    QVBoxLayout *c1 = nullptr;
    root->addWidget(makeCard(L("本地数据与清理", "Data Directory & Pruning"), &c1, w));

    const JotResult dirRes = m_client->call(QStringLiteral("get_app_data_dir"));
    auto *dirEdit = new QLineEdit(dirRes.value.toString(), w);
    dirEdit->setReadOnly(true);
    addField(c1, L("本地数据目录", "Profile directory"), dirEdit);

    auto *row = new QHBoxLayout();
    row->setSpacing(8);
    auto *openDir = new QPushButton(L("打开数据目录", "Open folder"), w);
    connect(openDir, &QPushButton::clicked, this, [this]() {
        m_client->call(QStringLiteral("open_app_data_dir"));
    });
    auto *diagBtn = new QPushButton(L("同步诊断", "Sync diagnostics"), w);
    connect(diagBtn, &QPushButton::clicked, this, [this]() {
        SyncStatusDialog dlg(m_client, this);
        dlg.exec();
    });
    auto *pruneTrashBtn = new QPushButton(L("清理过期回收站", "Prune trash"), w);
    connect(pruneTrashBtn, &QPushButton::clicked, this, [this]() {
        const JotResult r = m_client->call(QStringLiteral("prune_trash_now"), {{QStringLiteral("ttl_days"), m_trashTtlSpin->value()}});
        showFeedback(r.ok ? L("已清理回收站条目数: ", "Pruned trash items: ") + QString::number(r.value.toInt()) : r.error, !r.ok);
    });
    auto *pruneRevBtn = new QPushButton(L("清理过期历史", "Prune revisions"), w);
    connect(pruneRevBtn, &QPushButton::clicked, this, [this]() {
        const JotResult r = m_client->call(QStringLiteral("prune_revisions_now"), {{QStringLiteral("ttl_days"), m_revTtlSpin->value()}});
        showFeedback(r.ok ? L("已清理历史条目数: ", "Pruned revisions: ") + QString::number(r.value.toInt()) : r.error, !r.ok);
    });
    row->addWidget(openDir);
    row->addWidget(diagBtn);
    row->addWidget(pruneTrashBtn);
    row->addWidget(pruneRevBtn);
    row->addStretch();
    c1->addLayout(row);

    auto *healthRow = new QHBoxLayout();
    healthRow->setSpacing(8);
    auto *integrityBtn = new QPushButton(L("运行数据完整性体检…", "Run Data Integrity Check…"), w);
    integrityBtn->setProperty("primary", true);
    connect(integrityBtn, &QPushButton::clicked, this, &SettingsDialog::handleRunIntegrityCheck);
    auto *exportDiagBtn = new QPushButton(L("导出脱敏诊断报告…", "Export Diagnostic Report…"), w);
    connect(exportDiagBtn, &QPushButton::clicked, this, [this]() {
        const QString dest = QFileDialog::getSaveFileName(
            this, L("导出脱敏诊断报告", "Export Sanitized Diagnostic Report"),
            QStringLiteral("jotlite-diagnostics.txt"), QStringLiteral("Text (*.txt)")
        );
        if (dest.isEmpty()) return;
        const JotResult r = m_client->call(QStringLiteral("export_diagnostic_bundle"), {{QStringLiteral("dest_file"), dest}});
        showFeedback(r.ok ? L("已导出脱敏诊断报告：", "Diagnostic report saved: ") + dest : r.error, !r.ok);
    });
    healthRow->addWidget(integrityBtn);
    healthRow->addWidget(exportDiagBtn);
    healthRow->addStretch();
    c1->addLayout(healthRow);

    // Scheduled local JEX auto-backup card
    QVBoxLayout *c2 = nullptr;
    root->addWidget(makeCard(L("本地定时自动备份 (.jex)", "Scheduled Local Backup (.jex)"), &c2, w));

    m_backupEnabledCheck = new QCheckBox(L("启用后台定时自动备份为 Joplin .jex 归档", "Enable automatic scheduled .jex backups"), w);
    c2->addWidget(m_backupEnabledCheck);

    auto *dirRow = new QHBoxLayout();
    dirRow->setSpacing(8);
    m_backupDirEdit = new QLineEdit(w);
    m_backupDirEdit->setPlaceholderText(L("留空则默认保存到 <数据目录>/backups", "Leave blank to use <data_dir>/backups"));
    auto *browseBackupBtn = new QPushButton(L("选择目录…", "Browse…"), w);
    connect(browseBackupBtn, &QPushButton::clicked, this, [this]() {
        const QString picked = QFileDialog::getExistingDirectory(this, L("选择备份存放目录", "Choose Backup Folder"), m_backupDirEdit->text());
        if (!picked.isEmpty()) m_backupDirEdit->setText(picked);
    });
    dirRow->addWidget(m_backupDirEdit, 1);
    dirRow->addWidget(browseBackupBtn);
    auto *dirWrap = new QWidget(w);
    dirWrap->setLayout(dirRow);
    addField(c2, L("备份存放目录", "Backup folder"), dirWrap);

    auto *bkParamsRow = new QHBoxLayout();
    bkParamsRow->setSpacing(12);
    m_backupIntervalSpin = new QSpinBox(w);
    m_backupIntervalSpin->setRange(1, 720);
    m_backupIntervalSpin->setSuffix(L(" 小时", " hours"));
    m_backupKeepSpin = new QSpinBox(w);
    m_backupKeepSpin->setRange(1, 100);
    m_backupKeepSpin->setSuffix(L(" 份", " backups"));
    auto *iCol = new QVBoxLayout();
    addField(iCol, L("备份周期", "Backup interval"), m_backupIntervalSpin);
    auto *kCol = new QVBoxLayout();
    addField(kCol, L("最多保留份数", "Max backups to keep"), m_backupKeepSpin);
    bkParamsRow->addLayout(iCol, 1);
    bkParamsRow->addLayout(kCol, 1);
    c2->addLayout(bkParamsRow);

    m_backupStatusLabel = new QLabel(w);
    m_backupStatusLabel->setObjectName(QStringLiteral("SettingsFieldHint"));
    c2->addWidget(m_backupStatusLabel);

    auto *bkActRow = new QHBoxLayout();
    bkActRow->setSpacing(8);
    auto *backupNowBtn = new QPushButton(L("立即备份 (.jex)", "Back up now (.jex)"), w);
    connect(backupNowBtn, &QPushButton::clicked, this, [this]() {
        QJsonObject params;
        const QString dir = m_backupDirEdit->text().trimmed();
        if (!dir.isEmpty()) params.insert(QStringLiteral("dir"), dir);
        const JotResult r = m_client->call(QStringLiteral("run_backup_now"), params);
        if (r.ok) {
            const QJsonObject o = r.value.toObject();
            const qint64 szKb = qMax<qint64>(1, o.value(QStringLiteral("size_bytes")).toInteger() / 1024);
            const QString path = o.value(QStringLiteral("path")).toString();
            m_backupStatusLabel->setText(L("最近备份：", "Last backup: ") + path + QStringLiteral(" (%1 KB)").arg(szKb));
            showFeedback(L("本地备份完成：", "Local backup saved: ") + path, false);
        } else {
            showFeedback(r.error, true);
        }
    });
    bkActRow->addWidget(backupNowBtn);
    auto *restoreBkBtn = new QPushButton(L("备份历史与一键恢复…", "Backup History & Restore…"), w);
    connect(restoreBkBtn, &QPushButton::clicked, this, &SettingsDialog::handleOpenBackupRestore);
    bkActRow->addWidget(restoreBkBtn);
    bkActRow->addStretch();
    c2->addLayout(bkActRow);

    return w;
}

void SettingsDialog::loadFromDraft() {
    auto setCombo = [](QComboBox *c, const QVariant &val) {
        const int idx = c->findData(val);
        if (idx >= 0) c->setCurrentIndex(idx);
    };

    const QString langVal = m_draft.contains(QStringLiteral("locale"))
        ? m_draft.value(QStringLiteral("locale")).toString(QStringLiteral("zh-CN"))
        : m_draft.value(QStringLiteral("language")).toString(QStringLiteral("zh-CN"));
    setCombo(m_langCombo, langVal);
    setCombo(m_dateFmtCombo, m_draft.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD")));
    setCombo(m_timeFmtCombo, m_draft.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm")));
    const QString pdfVal = m_draft.contains(QStringLiteral("export_pdf_page_size"))
        ? m_draft.value(QStringLiteral("export_pdf_page_size")).toString(QStringLiteral("A4"))
        : m_draft.value(QStringLiteral("pdf_page_size")).toString(QStringLiteral("A4"));
    setCombo(m_pdfSizeCombo, pdfVal);
    m_extEditorPath->setText(m_draft.value(QStringLiteral("external_editor_path")).toString());
    m_extEditorArgs->setText(m_draft.value(QStringLiteral("external_editor_args")).toString());
    const bool trashAuto = m_draft.value(QStringLiteral("trash_auto_delete")).toBool(true);
    m_trashAutoDeleteCheck->setChecked(trashAuto);
    m_trashTtlSpin->setValue(m_draft.value(QStringLiteral("trash_ttl_days")).toInt(90));
    m_trashTtlSpin->setEnabled(trashAuto);

    QString target = m_draft.value(QStringLiteral("sync_target")).toString();
    if (target.isEmpty() && !m_draft.value(QStringLiteral("server_url")).toString().trimmed().isEmpty()) {
        target = QStringLiteral("jot_server");
    }
    if (target.isEmpty()) target = QStringLiteral("none");
    setCombo(m_syncTargetCombo, target);
    setCombo(m_syncIntervalCombo, m_draft.value(QStringLiteral("sync_interval_secs")).toInt(300));
    const QString dlMode = m_draft.value(QStringLiteral("sync_resource_download_mode")).toString(QStringLiteral("always"));
    setCombo(m_resourceDownloadModeCombo, dlMode == QStringLiteral("on_demand") ? QStringLiteral("manual") : dlMode);
    m_serverUrlEdit->setText(m_draft.value(QStringLiteral("server_url")).toString());
    m_emailEdit->setText(m_draft.value(QStringLiteral("email")).toString());
    m_serverPassEdit->setText(m_draft.value(QStringLiteral("server_password")).toString());

    const QString authMode = m_draft.value(QStringLiteral("server_auth_mode")).toString(QStringLiteral("password"));
    m_authTabs->setCurrentIndex(authMode == QStringLiteral("oidc") ? 1 : 0);
    const QString tok = m_draft.value(QStringLiteral("auth_token")).toString();
    m_oidcStatusLabel->setText(
        tok.isEmpty() ? L("尚未通过 OIDC / SSO 登录", "Not signed in via OIDC / SSO")
                      : L("已登录：", "Logged in: ") + m_draft.value(QStringLiteral("email")).toString()
    );

    m_webdavUrlEdit->setText(m_draft.value(QStringLiteral("webdav_url")).toString());
    m_webdavUserEdit->setText(m_draft.value(QStringLiteral("webdav_username")).toString());
    m_webdavPassEdit->setText(m_draft.value(QStringLiteral("webdav_password")).toString());
    m_ignoreTlsCheck->setChecked(
        m_draft.contains(QStringLiteral("net_ignore_tls_errors"))
            ? m_draft.value(QStringLiteral("net_ignore_tls_errors")).toBool(false)
            : m_draft.value(QStringLiteral("sync_ignore_tls_errors")).toBool(false)
    );
    m_proxyUrlEdit->setText(
        m_draft.contains(QStringLiteral("net_proxy_url"))
            ? m_draft.value(QStringLiteral("net_proxy_url")).toString()
            : m_draft.value(QStringLiteral("sync_proxy_url")).toString()
    );
    m_timeoutSpin->setValue(
        m_draft.contains(QStringLiteral("net_proxy_timeout_secs"))
            ? m_draft.value(QStringLiteral("net_proxy_timeout_secs")).toInt(60)
            : m_draft.value(QStringLiteral("sync_timeout_secs")).toInt(60)
    );
    m_concurrencySpin->setValue(
        m_draft.contains(QStringLiteral("sync_max_concurrent_connections"))
            ? m_draft.value(QStringLiteral("sync_max_concurrent_connections")).toInt(5)
            : m_draft.value(QStringLiteral("sync_max_concurrent")).toInt(5)
    );
    m_failsafeCheck->setChecked(
        m_draft.contains(QStringLiteral("sync_wipe_out_fail_safe"))
            ? m_draft.value(QStringLiteral("sync_wipe_out_fail_safe")).toBool(true)
            : m_draft.value(QStringLiteral("sync_fail_safe")).toBool(true)
    );

    setCombo(m_themeCombo, m_draft.value(QStringLiteral("theme")).toString(QStringLiteral("light")));
    setCombo(m_preferredDarkCombo, m_draft.value(QStringLiteral("preferred_dark_theme")).toString(QStringLiteral("dark")));
    m_fontSizeSpin->setValue(m_draft.value(QStringLiteral("editor_font_size")).toInt(15));
    m_editorFontEdit->setText(m_draft.value(QStringLiteral("editor_monospace_font")).toString());

    setCombo(m_densityCombo, m_draft.value(QStringLiteral("note_list_density")).toString(QStringLiteral("compact")));
    setCombo(m_sortFieldCombo, m_draft.value(QStringLiteral("default_sort_field")).toString(QStringLiteral("updated_at")));
    setCombo(m_sortOrderCombo, m_draft.value(QStringLiteral("default_sort_order")).toString(QStringLiteral("desc")));
    setCombo(m_newNoteFocusCombo, m_draft.value(QStringLiteral("new_note_focus")).toString(QStringLiteral("title")));
    setCombo(m_newTodoFocusCombo, m_draft.value(QStringLiteral("new_todo_focus")).toString(QStringLiteral("title")));
    const QString resizeVal = m_draft.contains(QStringLiteral("image_resizing"))
        ? m_draft.value(QStringLiteral("image_resizing")).toString(QStringLiteral("ask"))
        : m_draft.value(QStringLiteral("image_resize_mode")).toString(QStringLiteral("ask"));
    setCombo(m_imageResizeCombo, resizeVal);

    const QJsonObject md = m_draft.value(QStringLiteral("markdown")).toObject();
    for (auto it = m_mdChecks.constBegin(); it != m_mdChecks.constEnd(); ++it) {
        it.value()->setChecked(md.value(it.key()).toBool(true));
    }

    setCombo(m_defaultModeCombo, m_draft.value(QStringLiteral("default_editor_mode")).toString(QStringLiteral("split")));
    m_inlineRenderingCheck->setChecked(m_draft.value(QStringLiteral("editor_inline_rendering")).toBool(true));
    m_autoBracesCheck->setChecked(m_draft.value(QStringLiteral("editor_auto_matching_braces")).toBool(true));
    m_highlightActiveLineCheck->setChecked(m_draft.value(QStringLiteral("editor_highlight_active_line")).toBool(true));
    m_lineNumbersCheck->setChecked(m_draft.value(QStringLiteral("editor_line_numbers")).toBool(false));
    m_editorMaxWidthSpin->setValue(m_draft.value(QStringLiteral("editor_max_width")).toInt(0));
    m_backupEnabledCheck->setChecked(m_draft.value(QStringLiteral("backup_enabled")).toBool(false));
    m_backupDirEdit->setText(m_draft.value(QStringLiteral("backup_dir")).toString());
    m_backupIntervalSpin->setValue(qBound(1, m_draft.value(QStringLiteral("backup_interval_hours")).toInt(24), 720));
    m_backupKeepSpin->setValue(qBound(1, m_draft.value(QStringLiteral("backup_keep_count")).toInt(7), 100));
    const qint64 lastBkMs = m_draft.value(QStringLiteral("backup_last_run_ms")).toInteger(0);
    if (lastBkMs > 0) {
        m_backupStatusLabel->setText(
            L("上次自动备份：", "Last backup: ")
            + QDateTime::fromMSecsSinceEpoch(lastBkMs).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
        );
    } else {
        m_backupStatusLabel->setText(L("尚未执行过本地自动备份", "No local backup recorded yet"));
    }
    m_revEnabledCheck->setChecked(m_draft.value(QStringLiteral("revision_enabled")).toBool(true));
    m_revTtlSpin->setValue(m_draft.value(QStringLiteral("revision_ttl_days")).toInt(90));

    m_autostartCheck->setChecked(TrayAndHotkey::isAutostartEnabled());
    m_trayCheck->setChecked(m_draft.value(QStringLiteral("show_tray_icon")).toBool(false));
    m_startMinCheck->setChecked(m_draft.value(QStringLiteral("start_minimized")).toBool(false));
    m_globalHotkeyEdit->setText(m_draft.value(QStringLiteral("global_hotkey")).toString());

    m_clipperEnabledCheck->setChecked(m_draft.value(QStringLiteral("clipper_enabled")).toBool(false));
    m_clipperPortSpin->setValue(m_draft.value(QStringLiteral("clipper_port")).toInt(41184));
    m_clipperTokenEdit->setText(m_draft.value(QStringLiteral("clipper_token")).toString());

    if (m_draft.value(QStringLiteral("custom_keymaps")).isObject()) {
        m_keymap.loadOverridesJson(QString::fromUtf8(QJsonDocument(m_draft.value(QStringLiteral("custom_keymaps")).toObject()).toJson(QJsonDocument::Compact)));
    } else {
        m_keymap.loadOverridesJson(m_draft.value(QStringLiteral("keymap_overrides")).toString());
    }
    populateKeymapTable();

    refreshSyncVisibility();
    refreshE2eePanel();
    refreshVaultLockPanel();
    refreshClipperPanel();
}

QJsonObject SettingsDialog::collectDraft() const {
    QJsonObject s = m_draft;
    s.insert(QStringLiteral("locale"), m_langCombo->currentData().toString());
    s.insert(QStringLiteral("date_format"), m_dateFmtCombo->currentData().toString());
    s.insert(QStringLiteral("time_format"), m_timeFmtCombo->currentData().toString());
    s.insert(QStringLiteral("export_pdf_page_size"), m_pdfSizeCombo->currentData().toString());
    s.insert(QStringLiteral("external_editor_path"), m_extEditorPath->text().trimmed());
    s.insert(QStringLiteral("external_editor_args"), m_extEditorArgs->text().trimmed());
    s.insert(QStringLiteral("trash_auto_delete"), m_trashAutoDeleteCheck->isChecked());
    s.insert(QStringLiteral("trash_ttl_days"), m_trashTtlSpin->value());

    s.insert(QStringLiteral("sync_target"), m_syncTargetCombo->currentData().toString());
    s.insert(QStringLiteral("sync_interval_secs"), m_syncIntervalCombo->currentData().toInt());
    s.insert(QStringLiteral("sync_resource_download_mode"), m_resourceDownloadModeCombo->currentData().toString());
    s.insert(QStringLiteral("server_url"), m_serverUrlEdit->text().trimmed());
    s.insert(QStringLiteral("server_auth_mode"), m_authTabs->currentIndex() == 1 ? QStringLiteral("oidc") : QStringLiteral("password"));
    s.insert(QStringLiteral("email"), m_emailEdit->text().trimmed());
    s.insert(QStringLiteral("server_password"), m_serverPassEdit->text());
    s.insert(QStringLiteral("webdav_url"), m_webdavUrlEdit->text().trimmed());
    s.insert(QStringLiteral("webdav_username"), m_webdavUserEdit->text().trimmed());
    s.insert(QStringLiteral("webdav_password"), m_webdavPassEdit->text());
    s.insert(QStringLiteral("net_ignore_tls_errors"), m_ignoreTlsCheck->isChecked());
    const QString proxyUrl = m_proxyUrlEdit->text().trimmed();
    s.insert(QStringLiteral("net_proxy_enabled"), !proxyUrl.isEmpty());
    s.insert(QStringLiteral("net_proxy_url"), proxyUrl);
    s.insert(QStringLiteral("net_proxy_timeout_secs"), m_timeoutSpin->value());
    s.insert(QStringLiteral("sync_max_concurrent_connections"), m_concurrencySpin->value());
    s.insert(QStringLiteral("sync_wipe_out_fail_safe"), m_failsafeCheck->isChecked());

    s.insert(QStringLiteral("theme"), m_themeCombo->currentData().toString());
    s.insert(QStringLiteral("preferred_dark_theme"), m_preferredDarkCombo->currentData().toString());
    s.insert(QStringLiteral("editor_font_size"), m_fontSizeSpin->value());
    s.insert(QStringLiteral("editor_monospace_font"), m_editorFontEdit->text().trimmed());

    s.insert(QStringLiteral("note_list_density"), m_densityCombo->currentData().toString());
    s.insert(QStringLiteral("default_sort_field"), m_sortFieldCombo->currentData().toString());
    s.insert(QStringLiteral("default_sort_order"), m_sortOrderCombo->currentData().toString());
    s.insert(QStringLiteral("new_note_focus"), m_newNoteFocusCombo->currentData().toString());
    s.insert(QStringLiteral("new_todo_focus"), m_newTodoFocusCombo->currentData().toString());
    s.insert(QStringLiteral("image_resizing"), m_imageResizeCombo->currentData().toString());

    QJsonObject md;
    for (auto it = m_mdChecks.constBegin(); it != m_mdChecks.constEnd(); ++it) {
        md.insert(it.key(), it.value()->isChecked());
    }
    s.insert(QStringLiteral("markdown"), md);

    s.insert(QStringLiteral("default_editor_mode"), m_defaultModeCombo->currentData().toString());
    s.insert(QStringLiteral("editor_inline_rendering"), m_inlineRenderingCheck->isChecked());
    s.insert(QStringLiteral("editor_auto_matching_braces"), m_autoBracesCheck->isChecked());
    s.insert(QStringLiteral("editor_highlight_active_line"), m_highlightActiveLineCheck->isChecked());
    s.insert(QStringLiteral("editor_line_numbers"), m_lineNumbersCheck->isChecked());
    s.insert(QStringLiteral("editor_max_width"), m_editorMaxWidthSpin->value());
    s.insert(QStringLiteral("backup_enabled"), m_backupEnabledCheck->isChecked());
    s.insert(QStringLiteral("backup_dir"), m_backupDirEdit->text().trimmed());
    s.insert(QStringLiteral("backup_interval_hours"), m_backupIntervalSpin->value());
    s.insert(QStringLiteral("backup_keep_count"), m_backupKeepSpin->value());
    s.insert(QStringLiteral("revision_enabled"), m_revEnabledCheck->isChecked());
    s.insert(QStringLiteral("revision_ttl_days"), m_revTtlSpin->value());

    s.insert(QStringLiteral("show_tray_icon"), m_trayCheck->isChecked());
    s.insert(QStringLiteral("start_minimized"), m_startMinCheck->isChecked());
    s.insert(QStringLiteral("global_hotkey"), m_globalHotkeyEdit->text().trimmed());

    s.insert(QStringLiteral("clipper_enabled"), m_clipperEnabledCheck->isChecked());
    s.insert(QStringLiteral("clipper_port"), m_clipperPortSpin->value());
    s.insert(QStringLiteral("clipper_token"), m_clipperTokenEdit->text().trimmed());
    s.insert(QStringLiteral("custom_keymaps"),
             QJsonDocument::fromJson(m_keymap.exportOverridesJson().toUtf8()).object());
    return s;
}

void SettingsDialog::refreshSyncVisibility() {
    const QString t = m_syncTargetCombo->currentData().toString();
    m_jotServerBox->setVisible(t == QStringLiteral("jot_server"));
    m_webdavBox->setVisible(t == QStringLiteral("webdav"));
}

void SettingsDialog::refreshE2eePanel() {
    const JotResult r = m_client->call(QStringLiteral("e2ee_status"));
    if (!r.ok) return;
    const QJsonObject o = r.value.toObject();
    const bool enabled = o.value(QStringLiteral("enabled")).toBool();
    const bool unlocked = o.value(QStringLiteral("unlocked")).toBool();
    if (!enabled) {
        m_e2eeStatusLabel->setText(L("当前状态：未启用端到端加密", "Status: E2EE disabled"));
    } else if (unlocked) {
        m_e2eeStatusLabel->setText(L("当前状态：已启用并已解锁", "Status: Enabled & unlocked"));
    } else {
        m_e2eeStatusLabel->setText(L("当前状态：已启用但已锁定，请输入主密码解锁", "Status: Enabled & locked"));
    }
}

void SettingsDialog::refreshVaultLockPanel() {
    if (!m_vaultLockStatusLabel) return;
    const JotResult r = m_client->call(QStringLiteral("vault_lock_status"));
    if (!r.ok) return;
    const QJsonObject o = r.value.toObject();
    const bool enabled = o.value(QStringLiteral("enabled")).toBool();
    m_vaultLockStatusLabel->setText(
        enabled ? L("当前状态：已启用本地数据库加密与启动口令锁", "Status: Enabled (encrypts local DB on exit)")
                : L("当前状态：未启用", "Status: Disabled")
    );
}

void SettingsDialog::handleExportRecoveryKey() {
    const JotResult r = m_client->call(QStringLiteral("export_e2ee_recovery_key"));
    if (!r.ok) {
        showFeedback(r.error, true);
        return;
    }
    const QString key = r.value.toString();
    QDialog dlg(this);
    dlg.setWindowTitle(L("E2EE 恢复密钥", "E2EE Recovery Key"));
    dlg.resize(520, 240);
    auto *lay = new QVBoxLayout(&dlg);
    auto *warn = new QLabel(
        L("请妥善保存下方恢复密钥（建议离线打印或存入密码管理器）。\n忘记端到端加密主密码时，可使用此密钥重置主密码而无需丢失笔记数据。",
          "Store this recovery key in a safe offline place or password manager.\nIf you forget your E2EE passphrase, you can use it to set a new passphrase without losing notes."),
        &dlg
    );
    warn->setWordWrap(true);
    lay->addWidget(warn);

    auto *keyBox = new QLineEdit(key, &dlg);
    keyBox->setReadOnly(true);
    keyBox->setStyleSheet(QStringLiteral("font-family: Consolas, monospace; font-size: 13px; padding: 8px;"));
    lay->addWidget(keyBox);

    auto *row = new QHBoxLayout();
    auto *copyBtn = new QPushButton(L("复制恢复密钥", "Copy Key"), &dlg);
    copyBtn->setProperty("primary", true);
    connect(copyBtn, &QPushButton::clicked, &dlg, [this, key]() {
        QApplication::clipboard()->setText(key);
        showFeedback(L("已复制 E2EE 恢复密钥到剪贴板", "Recovery key copied"), false);
    });
    auto *saveBtn = new QPushButton(L("保存为文本文件…", "Save to File…"), &dlg);
    connect(saveBtn, &QPushButton::clicked, &dlg, [this, &dlg, key]() {
        const QString p = QFileDialog::getSaveFileName(&dlg, L("保存恢复密钥", "Save Recovery Key"), QStringLiteral("jotlite-e2ee-recovery-key.txt"), QStringLiteral("Text (*.txt)"));
        if (p.isEmpty()) return;
        QFile f(p);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            f.write(("JotLite E2EE Recovery Key:\n" + key + "\n").toUtf8());
            showFeedback(L("已保存恢复密钥到：", "Saved recovery key to: ") + p, false);
        }
    });
    auto *closeBtn = new QPushButton(L("关闭", "Close"), &dlg);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    row->addWidget(copyBtn);
    row->addWidget(saveBtn);
    row->addStretch();
    row->addWidget(closeBtn);
    lay->addLayout(row);
    dlg.exec();
}

void SettingsDialog::handleRecoverWithKey() {
    QDialog dlg(this);
    dlg.setWindowTitle(L("使用恢复密钥重置主密码", "Reset Passphrase with Recovery Key"));
    dlg.resize(480, 210);
    auto *lay = new QVBoxLayout(&dlg);
    auto *form = new QFormLayout();
    auto *keyEdit = new QLineEdit(&dlg);
    keyEdit->setPlaceholderText(QStringLiteral("XXXX-XXXX-..."));
    auto *newPassEdit = new QLineEdit(&dlg);
    newPassEdit->setEchoMode(QLineEdit::Password);
    newPassEdit->setPlaceholderText(L("至少 6 位新主密码", "New passphrase (min 6 chars)"));
    form->addRow(L("恢复密钥：", "Recovery key:"), keyEdit);
    form->addRow(L("新主密码：", "New passphrase:"), newPassEdit);
    lay->addLayout(form);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    btns->button(QDialogButtonBox::Ok)->setText(L("重置主密码并解锁", "Reset & Unlock"));
    btns->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(btns);

    if (dlg.exec() != QDialog::Accepted) return;
    const QString rk = keyEdit->text().trimmed();
    const QString np = newPassEdit->text();
    if (rk.isEmpty() || np.length() < 6) {
        showFeedback(L("请输入恢复密钥且新主密码至少 6 位", "Enter recovery key and a passphrase of at least 6 chars"), true);
        return;
    }
    showFeedback(L("正在验证恢复密钥并重置主密码…", "Verifying recovery key…"), false);
    m_client->callAsync(QStringLiteral("recover_e2ee_with_key"), {
        {QStringLiteral("recovery_key"), rk},
        {QStringLiteral("new_passphrase"), np},
    }, [this](const JotResult &r) {
        showFeedback(r.ok ? L("已通过恢复密钥重置主密码并解锁", "Passphrase reset & unlocked via recovery key") : r.error, !r.ok);
        refreshE2eePanel();
    });
}

void SettingsDialog::handleRunIntegrityCheck() {
    showFeedback(L("正在执行 SQLite、附件哈希与断链体检…", "Running SQLite, blob SHA-256 & link check…"), false);
    m_client->callAsync(QStringLiteral("run_integrity_check"), {}, [this](const JotResult &r) {
        if (!r.ok) {
            showFeedback(r.error, true);
            return;
        }
        clearFeedback();
        const QJsonObject rep = r.value.toObject();
        const bool sqlOk = rep.value(QStringLiteral("sqlite_ok")).toBool();
        const int totalNotes = rep.value(QStringLiteral("total_notes")).toInt();
        const int totalFolders = rep.value(QStringLiteral("total_folders")).toInt();
        const int totalRes = rep.value(QStringLiteral("total_resources")).toInt();
        const QJsonArray missing = rep.value(QStringLiteral("missing_blobs")).toArray();
        const QJsonArray corrupt = rep.value(QStringLiteral("corrupt_blobs")).toArray();
        const QJsonArray broken = rep.value(QStringLiteral("broken_links")).toArray();

        QString html = QStringLiteral("<div style='font-size:13px; line-height:1.6;'>");
        html += QStringLiteral("<h3>%1</h3>").arg(L("本地数据完整性体检报告", "Data Integrity Check Report"));
        html += QStringLiteral("<p><b>SQLite PRAGMA integrity_check:</b> <span style='color:%1;font-weight:700;'>%2</span></p>")
            .arg(sqlOk ? QStringLiteral("#1b7f37") : QStringLiteral("#d00707"),
                 sqlOk ? L("通过 (OK)", "OK") : L("异常", "FAILED"));
        html += QStringLiteral("<p>%1</p>").arg(
            L("活跃笔记：%1 篇 · 笔记本：%2 个 · 附件：%3 个", "Active notes: %1 · Notebooks: %2 · Attachments: %3")
                .arg(totalNotes).arg(totalFolders).arg(totalRes)
        );
        html += QStringLiteral("<p><b>%1</b> %2 &nbsp;|&nbsp; <b>%3</b> %4 &nbsp;|&nbsp; <b>%5</b> %6</p>")
            .arg(L("缺失附件文件：", "Missing blobs:")).arg(missing.size())
            .arg(L("哈希损坏附件：", "Corrupt blobs:")).arg(corrupt.size())
            .arg(L("失效内部链接：", "Broken links:")).arg(broken.size());

        if (!missing.isEmpty()) {
            html += QStringLiteral("<h4>%1</h4><ul>").arg(L("缺失附件列表", "Missing Attachment Blobs"));
            for (const QJsonValue &v : missing) {
                const QJsonObject o = v.toObject();
                html += QStringLiteral("<li>%1 (<code>%2</code>)</li>")
                    .arg(o.value(QStringLiteral("title")).toString().toHtmlEscaped(),
                         o.value(QStringLiteral("id")).toString().toHtmlEscaped());
            }
            html += QStringLiteral("</ul>");
        }
        if (!corrupt.isEmpty()) {
            html += QStringLiteral("<h4>%1</h4><ul>").arg(L("SHA-256 校验失败附件", "Corrupt Attachment Blobs"));
            for (const QJsonValue &v : corrupt) {
                const QJsonObject o = v.toObject();
                html += QStringLiteral("<li>%1 (<code>%2</code>)</li>")
                    .arg(o.value(QStringLiteral("title")).toString().toHtmlEscaped(),
                         o.value(QStringLiteral("id")).toString().toHtmlEscaped());
            }
            html += QStringLiteral("</ul>");
        }
        if (!broken.isEmpty()) {
            html += QStringLiteral("<h4>%1</h4><ul>").arg(L("失效内部链接 (:/id)", "Broken Internal Links"));
            int shown = 0;
            for (const QJsonValue &v : broken) {
                if (++shown > 100) break;
                const QJsonObject o = v.toObject();
                html += QStringLiteral("<li><b>%1</b> → <code>:/%2</code></li>")
                    .arg(o.value(QStringLiteral("note_title")).toString().toHtmlEscaped(),
                         o.value(QStringLiteral("target_id")).toString().toHtmlEscaped());
            }
            html += QStringLiteral("</ul>");
        }
        if (sqlOk && missing.isEmpty() && corrupt.isEmpty() && broken.isEmpty()) {
            html += QStringLiteral("<p style='color:#1b7f37;font-weight:600;'>✅ %1</p>")
                .arg(L("全部检查项均健康，未发现损坏文件或断链。", "All checks passed cleanly. No corruption or broken links found."));
        }
        html += QStringLiteral("</div>");

        QDialog dlg(this);
        dlg.setWindowTitle(L("数据完整性体检报告", "Data Integrity Check"));
        dlg.resize(620, 440);
        auto *lay = new QVBoxLayout(&dlg);
        auto *viewer = new QTextBrowser(&dlg);
        viewer->setHtml(html);
        lay->addWidget(viewer, 1);
        auto *closeBtn = new QPushButton(L("关闭", "Close"), &dlg);
        connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
        auto *br = new QHBoxLayout();
        br->addStretch();
        br->addWidget(closeBtn);
        lay->addLayout(br);
        dlg.exec();
    });
}

void SettingsDialog::handleOpenBackupRestore() {
    QJsonObject params;
    const QString dir = m_backupDirEdit->text().trimmed();
    if (!dir.isEmpty()) params.insert(QStringLiteral("dir"), dir);
    const JotResult r = m_client->call(QStringLiteral("list_local_backups"), params);
    if (!r.ok) {
        showFeedback(r.error, true);
        return;
    }
    const QJsonArray arr = r.value.toArray();

    QDialog dlg(this);
    dlg.setWindowTitle(L("本地备份历史与一键恢复", "Local Backup History & Restore"));
    dlg.resize(640, 400);
    auto *lay = new QVBoxLayout(&dlg);
    auto *tip = new QLabel(
        L("恢复备份前，JotLite 会自动为当前数据库创建一份安全副本（jotlite.db.pre-restore-*.bak），确保操作可回退。",
          "Before restoring, JotLite automatically copies the current database to a safety backup (jotlite.db.pre-restore-*.bak)."),
        &dlg
    );
    tip->setWordWrap(true);
    lay->addWidget(tip);

    auto *list = new QListWidget(&dlg);
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        const QString fname = o.value(QStringLiteral("filename")).toString();
        const QString path = o.value(QStringLiteral("path")).toString();
        const qint64 szKb = qMax<qint64>(1, o.value(QStringLiteral("size_bytes")).toInteger() / 1024);
        const qint64 mtime = o.value(QStringLiteral("modified_ms")).toInteger();
        const bool hasSidecar = o.value(QStringLiteral("has_settings_sidecar")).toBool();
        const QString ts = mtime > 0
            ? QDateTime::fromMSecsSinceEpoch(mtime).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
            : QString();
        QString disp = QStringLiteral("%1   ·   %2 KB   ·   %3").arg(fname).arg(szKb).arg(ts);
        if (hasSidecar) disp += L("   [含配置]", "   [+settings]");
        auto *it = new QListWidgetItem(disp, list);
        it->setData(Qt::UserRole, path);
    }
    if (list->count() == 0) {
        auto *emptyIt = new QListWidgetItem(L("当前备份目录下暂无 .jex 备份文件，可先点击「立即备份 (.jex)」。", "No .jex backups found yet."), list);
        emptyIt->setFlags(Qt::NoItemFlags);
    } else {
        list->setCurrentRow(0);
    }
    lay->addWidget(list, 1);

    auto *btnRow = new QHBoxLayout();
    auto *restoreBtn = new QPushButton(L("一键恢复选中备份…", "Restore Selected Backup…"), &dlg);
    restoreBtn->setProperty("primary", true);
    restoreBtn->setEnabled(arr.size() > 0);
    connect(restoreBtn, &QPushButton::clicked, &dlg, [this, &dlg, list]() {
        auto *cur = list->currentItem();
        if (!cur) return;
        const QString path = cur->data(Qt::UserRole).toString();
        if (path.isEmpty()) return;
        if (QMessageBox::question(
                &dlg,
                L("确认恢复备份", "Confirm Restore Backup"),
                L("确定从以下备份文件恢复笔记与附件？\n\n%1\n\n（当前数据库会先自动备份到安全副本）",
                  "Restore notes and attachments from this backup?\n\n%1\n\n(Current database will be backed up first)").arg(path),
                QMessageBox::Yes | QMessageBox::No
            ) != QMessageBox::Yes) {
            return;
        }
        const JotResult rr = m_client->call(QStringLiteral("restore_local_backup"), {{QStringLiteral("path"), path}});
        if (!rr.ok) {
            QMessageBox::warning(&dlg, L("恢复失败", "Restore Failed"), rr.error);
            return;
        }
        const QJsonObject rep = rr.value.toObject();
        QMessageBox::information(
            &dlg,
            L("备份恢复完成", "Backup Restored"),
            L("已成功导入笔记 %1 篇、笔记本 %2 个、附件 %3 个。\n安全副本已保存至：%4",
              "Restored %1 notes, %2 notebooks, %3 attachments.\nSafety DB backup: %4")
                .arg(rep.value(QStringLiteral("notes")).toInt())
                .arg(rep.value(QStringLiteral("folders")).toInt())
                .arg(rep.value(QStringLiteral("resources")).toInt())
                .arg(rep.value(QStringLiteral("safety_backup")).toString())
        );
        emit syncDataResetCompleted();
        dlg.accept();
    });
    auto *closeBtn = new QPushButton(L("关闭", "Close"), &dlg);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    btnRow->addWidget(restoreBtn);
    btnRow->addStretch();
    btnRow->addWidget(closeBtn);
    lay->addLayout(btnRow);
    dlg.exec();
}

void SettingsDialog::refreshClipperPanel() {
    const JotResult r = m_client->call(QStringLiteral("clipper_status"));
    if (!r.ok) return;
    const QJsonObject o = r.value.toObject();
    const bool running = o.value(QStringLiteral("running")).toBool();
    const int port = o.value(QStringLiteral("port")).toInt(41184);
    const QString err = o.value(QStringLiteral("error")).toString();
    if (running) {
        m_clipperStatusLabel->setText(L("运行中：127.0.0.1:", "Running: 127.0.0.1:") + QString::number(port));
    } else if (!err.isEmpty()) {
        m_clipperStatusLabel->setText(err);
    } else {
        m_clipperStatusLabel->setText(L("未运行", "Stopped"));
    }
}

void SettingsDialog::populateKeymapTable() {
    const auto entries = KeymapManager::defaults();
    m_keymapTable->setRowCount(entries.size());
    for (int i = 0; i < entries.size(); ++i) {
        const auto &e = entries[i];
        auto *lblItem = new QTableWidgetItem(I18n::instance().isEnglish() ? e.labelEn : e.labelZh);
        lblItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        m_keymapTable->setItem(i, 0, lblItem);

        auto *seqEdit = new QKeySequenceEdit(m_keymap.keySequenceFor(e.id), m_keymapTable);
        connect(seqEdit, &QKeySequenceEdit::editingFinished, this, [this, id = e.id, seqEdit]() {
            const QString acc = seqEdit->keySequence().toString(QKeySequence::PortableText);
            const QString conflict = m_keymap.findConflict(id, acc);
            if (!conflict.isEmpty()) {
                showFeedback(L("快捷键冲突，已被占用：", "Shortcut conflict with: ") + conflict, true);
                seqEdit->setKeySequence(m_keymap.keySequenceFor(id));
                return;
            }
            clearFeedback();
            m_keymap.setOverride(id, acc);
        });
        m_keymapTable->setCellWidget(i, 1, seqEdit);
    }
}

bool SettingsDialog::isValidHttpUrl(const QString &url) {
    const QUrl u(url.trimmed());
    const QString scheme = u.scheme().toLower();
    return u.isValid() && (scheme == QStringLiteral("http") || scheme == QStringLiteral("https")) && !u.host().isEmpty();
}

void SettingsDialog::showFeedback(const QString &msg, bool isError) {
    m_feedbackLabel->setText(msg);
    m_feedbackBar->setStyleSheet(
        isError ? QStringLiteral("background: rgba(208,7,7,0.12); color: #d00707; border-bottom: 1px solid rgba(208,7,7,0.3);")
                : QStringLiteral("background: rgba(27,127,55,0.12); color: #1b7f37; border-bottom: 1px solid rgba(27,127,55,0.3);")
    );
    m_feedbackBar->setVisible(true);
}

void SettingsDialog::clearFeedback() {
    m_feedbackBar->setVisible(false);
    m_feedbackLabel->clear();
}

void SettingsDialog::handleCheckSyncConfig() {
    clearFeedback();
    const QJsonObject draft = collectDraft();
    const QString target = draft.value(QStringLiteral("sync_target")).toString();
    if (target == QStringLiteral("jot_server") && !isValidHttpUrl(m_serverUrlEdit->text())) {
        showFeedback(L("请输入有效的服务器地址（需以 http:// 或 https:// 开头）", "Enter a valid http(s):// server URL"), true);
        return;
    }
    if (target == QStringLiteral("webdav") && !isValidHttpUrl(m_webdavUrlEdit->text())) {
        showFeedback(L("请输入有效的 WebDAV 地址（需以 http:// 或 https:// 开头）", "Enter a valid http(s):// WebDAV URL"), true);
        return;
    }
    showFeedback(L("正在测试同步连接…", "Testing sync connection…"), false);
    m_client->callAsync(QStringLiteral("check_sync_config"), {{QStringLiteral("settings"), draft}}, [this](const JotResult &r) {
        showFeedback(r.ok ? r.value.toString() : r.error, !r.ok);
    });
}

void SettingsDialog::handleStartOidcLogin() {
    clearFeedback();
    const QString url = m_serverUrlEdit->text().trimmed();
    if (!isValidHttpUrl(url)) {
        showFeedback(L("请先填写有效的服务器地址（需以 http:// 或 https:// 开头）", "Enter a valid http(s):// server URL first"), true);
        return;
    }
    showFeedback(L("正在发起 OIDC / SSO 登录…", "Starting OIDC / SSO login…"), false);
    m_client->callAsync(QStringLiteral("oidc_start_login"), {{QStringLiteral("server_url"), url}}, [this, url](const JotResult &r) {
        if (!r.ok) {
            showFeedback(r.error, true);
            return;
        }
        const QJsonObject o = r.value.toObject();
        m_pendingOidcFlowId = o.value(QStringLiteral("flow_id")).toString();
        m_pendingOidcServerUrl = url;
        const QString authUrl = o.value(QStringLiteral("authorize_url")).toString();
        if (!authUrl.isEmpty()) {
            m_client->call(QStringLiteral("open_external_url"), {{QStringLiteral("url"), authUrl}});
        }
        m_oidcPollTimer->start();
        showFeedback(L("已打开浏览器，请在浏览器中完成登录…", "Browser opened, waiting for sign-in…"), false);
    });
}

void SettingsDialog::handleOidcLogout() {
    m_oidcPollTimer->stop();
    m_client->callAsync(QStringLiteral("logout"), {}, [this](const JotResult &r) {
        if (!r.ok) {
            showFeedback(r.error, true);
            return;
        }
        m_draft.insert(QStringLiteral("auth_token"), QString());
        m_oidcStatusLabel->setText(L("尚未通过 OIDC / SSO 登录", "Not signed in via OIDC / SSO"));
        showFeedback(L("已退出登录", "Signed out"), false);
    });
}

void SettingsDialog::handleReuploadAll() {
    const auto ans = QMessageBox::question(
        this,
        L("重新上传本地数据", "Re-upload local data"),
        L("这将清空本地同步游标并将所有本地笔记、笔记本、标签与附件重新推送至同步目标。确定继续？",
          "This resets the local sync state and re-uploads all local notes, notebooks, tags, and attachments to the sync target. Continue?"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );
    if (ans != QMessageBox::Yes) return;

    // Save current sync settings first so target credentials are up to date
    const QJsonObject next = collectDraft();
    const JotResult saveRes = m_client->call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), next}});
    if (!saveRes.ok) {
        showFeedback(saveRes.error, true);
        return;
    }
    showFeedback(L("正在重新上传全部本地数据…", "Re-uploading all local data…"), false);
    m_client->callAsync(QStringLiteral("requeue_all_for_upload"), {}, [this](const JotResult &r) {
        if (!r.ok) {
            showFeedback(L("重新上传失败：", "Re-upload failed: ") + r.error, true);
            return;
        }
        const QJsonObject rep = r.value.toObject();
        showFeedback(
            L("重新上传完成（↑", "Re-upload completed (↑")
                + QString::number(rep.value(QStringLiteral("pushed")).toInt())
                + L(" / ↓", " / ↓")
                + QString::number(rep.value(QStringLiteral("pulled")).toInt())
                + QStringLiteral(")"),
            false
        );
        emit syncDataResetCompleted();
    });
}

void SettingsDialog::handleClearLocalAndRedownload() {
    const auto ans = QMessageBox::warning(
        this,
        L("清空本地并重新下载", "Delete local data and re-download"),
        L("警告：此操作会清空当前设备上的全部本地笔记、笔记本、标签和附件（保留设置和 E2EE 密钥），然后从同步目标重新完整下载。\n\n未同步的本地修改将会丢失！确定继续？",
          "Warning: This deletes all local notes, notebooks, tags, and attachments on this device (keeping settings and E2EE keys) and re-downloads everything from the sync target.\n\nUnsynced local changes will be lost! Continue?"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );
    if (ans != QMessageBox::Yes) return;

    const QJsonObject next = collectDraft();
    const JotResult saveRes = m_client->call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), next}});
    if (!saveRes.ok) {
        showFeedback(saveRes.error, true);
        return;
    }
    showFeedback(L("正在清空本地数据并从远端重新下载…", "Clearing local data and re-downloading…"), false);
    m_client->callAsync(QStringLiteral("clear_local_data_for_resync"), {}, [this](const JotResult &r) {
        if (!r.ok) {
            showFeedback(L("重新下载失败：", "Re-download failed: ") + r.error, true);
            return;
        }
        const QJsonObject rep = r.value.toObject();
        showFeedback(
            L("重新下载完成（↓", "Re-download completed (↓")
                + QString::number(rep.value(QStringLiteral("pulled")).toInt())
                + QStringLiteral(")"),
            false
        );
        emit syncDataResetCompleted();
    });
}

void SettingsDialog::handleSave(bool closeAfter) {
    clearFeedback();
    const QJsonObject next = collectDraft();
    const JotResult res = m_client->call(QStringLiteral("set_settings"), {{QStringLiteral("settings"), next}});
    if (!res.ok) {
        showFeedback(res.error, true);
        return;
    }
    if (m_autostartCheck) {
        const bool wantAutostart = m_autostartCheck->isChecked();
        if (wantAutostart != TrayAndHotkey::isAutostartEnabled()) {
            QString autoErr;
            if (!TrayAndHotkey::setAutostartEnabled(wantAutostart, &autoErr)) {
                showFeedback(autoErr, true);
                return;
            }
        }
    }
    m_draft = res.value.toObject();
    m_savedSettings = m_draft;
    m_wasSaved = true;
    emit settingsApplied(m_savedSettings);
    refreshClipperPanel();
    if (closeAfter) {
        accept();
    } else {
        showFeedback(L("设置已保存", "Settings saved"), false);
    }
}
