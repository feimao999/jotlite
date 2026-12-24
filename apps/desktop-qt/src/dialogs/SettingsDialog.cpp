#include "SettingsDialog.h"

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QKeySequenceEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

#include "SyncStatusDialog.h"
#include "core/I18n.h"
#include "core/IconProvider.h"
#include "core/JotClient.h"
#include "core/ThemeManager.h"

static QWidget *wrapScrollable(QWidget *inner, QWidget *parent) {
    auto *area = new QScrollArea(parent);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setWidget(inner);
    return area;
}

SettingsDialog::SettingsDialog(JotClient *client, const QJsonObject &currentSettings, QWidget *parent)
    : QDialog(parent), m_client(client), m_draft(currentSettings), m_savedSettings(currentSettings) {
    setWindowTitle(L("选项", "Options"));
    resize(880, 620);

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

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    // Feedback banner (auto-clears on tab/input change, plus manual ×)
    m_feedbackBar = new QWidget(this);
    m_feedbackBar->setVisible(false);
    auto *fbLayout = new QHBoxLayout(m_feedbackBar);
    fbLayout->setContentsMargins(10, 6, 8, 6);
    m_feedbackLabel = new QLabel(m_feedbackBar);
    m_feedbackLabel->setWordWrap(true);
    auto *fbClose = new QPushButton(QStringLiteral("×"), m_feedbackBar);
    fbClose->setFixedSize(22, 22);
    connect(fbClose, &QPushButton::clicked, this, &SettingsDialog::clearFeedback);
    fbLayout->addWidget(m_feedbackLabel, 1);
    fbLayout->addWidget(fbClose);
    root->addWidget(m_feedbackBar);

    auto *body = new QHBoxLayout();
    body->setSpacing(10);

    // Left tab rail with search filter
    auto *leftCol = new QVBoxLayout();
    m_tabSearch = new QLineEdit(this);
    m_tabSearch->setPlaceholderText(L("搜索设置…", "Search options…"));
    m_tabSearch->setClearButtonEnabled(true);
    m_tabSearch->addAction(IconProvider::icon(QStringLiteral("search"), QColor("#627184"), 12), QLineEdit::LeadingPosition);
    m_tabSearch->setFixedWidth(185);
    connect(m_tabSearch, &QLineEdit::textChanged, this, [this](const QString &q) {
        const QString needle = q.trimmed().toLower();
        for (int i = 0; i < m_tabList->count(); ++i) {
            auto *item = m_tabList->item(i);
            item->setHidden(!needle.isEmpty() && !item->text().toLower().contains(needle));
        }
    });

    m_tabList = new QListWidget(this);
    m_tabList->setFixedWidth(185);
    connect(m_tabList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_pages->count()) {
            m_pages->setCurrentIndex(row);
            clearFeedback();
        }
    });

    leftCol->addWidget(m_tabSearch);
    leftCol->addWidget(m_tabList, 1);
    body->addLayout(leftCol);

    m_pages = new QStackedWidget(this);
    buildPages();
    body->addWidget(m_pages, 1);
    root->addLayout(body, 1);

    // Footer buttons
    auto *footer = new QHBoxLayout();
    footer->addStretch();
    auto *cancelBtn = new QPushButton(L("取消", "Cancel"), this);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    auto *applyBtn = new QPushButton(L("应用", "Apply"), this);
    connect(applyBtn, &QPushButton::clicked, this, [this]() { handleSave(false); });
    auto *okBtn = new QPushButton(L("确定", "OK"), this);
    okBtn->setProperty("primary", true);
    connect(okBtn, &QPushButton::clicked, this, [this]() { handleSave(true); });
    footer->addWidget(cancelBtn);
    footer->addWidget(applyBtn);
    footer->addWidget(okBtn);
    root->addLayout(footer);

    loadFromDraft();
    m_tabList->setCurrentRow(0);
}

void SettingsDialog::buildPages() {
    auto addTab = [this](const QString &label, QWidget *page) {
        m_tabList->addItem(label);
        m_pages->addWidget(wrapScrollable(page, m_pages));
    };

    addTab(L("通用", "General"), buildGeneralPage());
    addTab(L("同步", "Synchronisation"), buildSyncPage());
    addTab(L("外观", "Appearance"), buildAppearancePage());
    addTab(L("笔记", "Note"), buildNotePage());
    addTab(QStringLiteral("Markdown"), buildMarkdownPage());
    addTab(L("编辑器", "Editor"), buildEditorPage());
    addTab(L("加密 (E2EE)", "Encryption"), buildEncryptionPage());
    addTab(L("笔记历史", "Note History"), buildHistoryPage());
    addTab(L("应用程序", "Application"), buildApplicationPage());
    addTab(L("网络剪藏", "Web Clipper"), buildClipperPage());
    addTab(L("键盘快捷键", "Keyboard Shortcuts"), buildKeymapPage());
    addTab(L("维护与诊断", "Maintenance"), buildMaintenancePage());
}

QWidget *SettingsDialog::buildGeneralPage() {
    auto *w = new QWidget();
    auto *form = new QFormLayout(w);

    m_langCombo = new QComboBox(w);
    m_langCombo->addItem(QStringLiteral("简体中文 (zh-CN)"), QStringLiteral("zh-CN"));
    m_langCombo->addItem(QStringLiteral("English (en-US)"), QStringLiteral("en-US"));
    form->addRow(L("界面语言:", "Language:"), m_langCombo);

    m_dateFmtCombo = new QComboBox(w);
    for (const QString &f : {QStringLiteral("YYYY/MM/DD"), QStringLiteral("YYYY-MM-DD"),
                             QStringLiteral("DD/MM/YYYY"), QStringLiteral("MM/DD/YYYY"),
                             QStringLiteral("DD.MM.YYYY")}) {
        m_dateFmtCombo->addItem(f, f);
    }
    form->addRow(L("日期格式:", "Date format:"), m_dateFmtCombo);

    m_timeFmtCombo = new QComboBox(w);
    m_timeFmtCombo->addItem(QStringLiteral("24 小时制 (HH:mm)"), QStringLiteral("HH:mm"));
    m_timeFmtCombo->addItem(QStringLiteral("12 小时制 (hh:mm A)"), QStringLiteral("hh:mm A"));
    form->addRow(L("时间格式:", "Time format:"), m_timeFmtCombo);

    m_pdfSizeCombo = new QComboBox(w);
    for (const QString &s : {QStringLiteral("A4"), QStringLiteral("Letter"), QStringLiteral("Legal"), QStringLiteral("A5")}) {
        m_pdfSizeCombo->addItem(s, s);
    }
    form->addRow(L("PDF 导出纸张:", "PDF page size:"), m_pdfSizeCombo);

    m_extEditorPath = new QLineEdit(w);
    m_extEditorPath->setPlaceholderText(L("留空则使用系统默认应用打开 .md", "Leave blank for OS default"));
    form->addRow(L("外部编辑器路径:", "External editor path:"), m_extEditorPath);

    m_extEditorArgs = new QLineEdit(w);
    m_extEditorArgs->setPlaceholderText(L("可选启动参数", "Optional arguments"));
    form->addRow(L("外部编辑器参数:", "External editor args:"), m_extEditorArgs);

    return w;
}

QWidget *SettingsDialog::buildSyncPage() {
    auto *w = new QWidget();
    auto *root = new QVBoxLayout(w);

    auto *topForm = new QFormLayout();
    m_syncTargetCombo = new QComboBox(w);
    m_syncTargetCombo->addItem(L("无（仅本地）", "None (local only)"), QStringLiteral("none"));
    m_syncTargetCombo->addItem(L("JotLite 自建服务器", "JotLite Server"), QStringLiteral("jot_server"));
    m_syncTargetCombo->addItem(QStringLiteral("WebDAV"), QStringLiteral("webdav"));
    connect(m_syncTargetCombo, &QComboBox::currentIndexChanged, this, [this]() {
        clearFeedback();
        refreshSyncVisibility();
    });
    topForm->addRow(L("同步目标:", "Sync target:"), m_syncTargetCombo);

    m_syncIntervalCombo = new QComboBox(w);
    m_syncIntervalCombo->addItem(L("禁用自动同步", "Disabled"), 0);
    m_syncIntervalCombo->addItem(L("每 1 分钟", "1 minute"), 60);
    m_syncIntervalCombo->addItem(L("每 5 分钟", "5 minutes"), 300);
    m_syncIntervalCombo->addItem(L("每 10 分钟", "10 minutes"), 600);
    m_syncIntervalCombo->addItem(L("每 30 分钟", "30 minutes"), 1800);
    m_syncIntervalCombo->addItem(L("每 1 小时", "1 hour"), 3600);
    topForm->addRow(L("自动同步间隔:", "Sync interval:"), m_syncIntervalCombo);
    root->addLayout(topForm);

    // JotLite Server box (split Standard Email/Password vs OIDC/SSO)
    m_jotServerBox = new QGroupBox(L("JotLite 服务器配置", "JotLite Server"), w);
    auto *jsLayout = new QVBoxLayout(m_jotServerBox);

    auto *urlRow = new QFormLayout();
    m_serverUrlEdit = new QLineEdit(m_jotServerBox);
    m_serverUrlEdit->setPlaceholderText(QStringLiteral("https://notes.example.com"));
    connect(m_serverUrlEdit, &QLineEdit::textEdited, this, &SettingsDialog::clearFeedback);
    urlRow->addRow(L("服务器地址:", "Server URL:"), m_serverUrlEdit);
    jsLayout->addLayout(urlRow);

    m_authTabs = new QTabWidget(m_jotServerBox);
    connect(m_authTabs, &QTabWidget::currentChanged, this, [this](int) { clearFeedback(); });

    // Tab 0: Password login (Joplin Server style — auto-login & auto-renew)
    auto *pwTab = new QWidget();
    auto *pwForm = new QFormLayout(pwTab);
    m_emailEdit = new QLineEdit(pwTab);
    m_emailEdit->setPlaceholderText(QStringLiteral("user@example.com"));
    connect(m_emailEdit, &QLineEdit::textEdited, this, &SettingsDialog::clearFeedback);
    m_serverPassEdit = new QLineEdit(pwTab);
    m_serverPassEdit->setEchoMode(QLineEdit::Password);
    connect(m_serverPassEdit, &QLineEdit::textEdited, this, &SettingsDialog::clearFeedback);
    pwForm->addRow(L("邮箱:", "Email:"), m_emailEdit);
    pwForm->addRow(L("密码:", "Password:"), m_serverPassEdit);
    auto *pwHint = new QLabel(L("与 Joplin Server 一致：保存后同步时自动登录并在会话过期时自动续期，无需手动点登录。",
                                "Auto-authenticates and renews session on sync, matching Joplin Server."), pwTab);
    pwHint->setWordWrap(true);
    pwHint->setStyleSheet(QStringLiteral("font-size: 11px; opacity: 0.78;"));
    pwForm->addRow(pwHint);
    m_authTabs->addTab(pwTab, L("普通登录（邮箱 / 密码）", "Email / Password"));

    // Tab 1: OIDC / SSO login
    auto *oidcTab = new QWidget();
    auto *oidcLayout = new QVBoxLayout(oidcTab);
    m_oidcStatusLabel = new QLabel(L("尚未通过 OIDC / SSO 登录", "Not signed in via OIDC / SSO"), oidcTab);
    oidcLayout->addWidget(m_oidcStatusLabel);
    auto *oidcBtns = new QHBoxLayout();
    m_oidcLoginBtn = new QPushButton(L("使用 OIDC / SSO 登录", "Sign in with OIDC / SSO"), oidcTab);
    m_oidcLoginBtn->setProperty("primary", true);
    connect(m_oidcLoginBtn, &QPushButton::clicked, this, &SettingsDialog::handleStartOidcLogin);
    m_oidcLogoutBtn = new QPushButton(L("退出登录", "Sign out"), oidcTab);
    connect(m_oidcLogoutBtn, &QPushButton::clicked, this, &SettingsDialog::handleOidcLogout);
    oidcBtns->addWidget(m_oidcLoginBtn);
    oidcBtns->addWidget(m_oidcLogoutBtn);
    oidcBtns->addStretch();
    oidcLayout->addLayout(oidcBtns);
    oidcLayout->addStretch();
    m_authTabs->addTab(oidcTab, L("OIDC / SSO 登录", "OIDC / SSO"));

    jsLayout->addWidget(m_authTabs);
    root->addWidget(m_jotServerBox);

    // WebDAV box
    m_webdavBox = new QGroupBox(QStringLiteral("WebDAV"), w);
    auto *wdForm = new QFormLayout(m_webdavBox);
    m_webdavUrlEdit = new QLineEdit(m_webdavBox);
    m_webdavUrlEdit->setPlaceholderText(QStringLiteral("https://dav.example.com/jotlite/"));
    connect(m_webdavUrlEdit, &QLineEdit::textEdited, this, &SettingsDialog::clearFeedback);
    m_webdavUserEdit = new QLineEdit(m_webdavBox);
    m_webdavPassEdit = new QLineEdit(m_webdavBox);
    m_webdavPassEdit->setEchoMode(QLineEdit::Password);
    wdForm->addRow(L("WebDAV 地址:", "WebDAV URL:"), m_webdavUrlEdit);
    wdForm->addRow(L("用户名:", "Username:"), m_webdavUserEdit);
    wdForm->addRow(L("密码:", "Password:"), m_webdavPassEdit);
    root->addWidget(m_webdavBox);

    // Check Sync Config button
    auto *checkRow = new QHBoxLayout();
    auto *checkBtn = new QPushButton(L("检查同步配置", "Check synchronisation configuration"), w);
    connect(checkBtn, &QPushButton::clicked, this, &SettingsDialog::handleCheckSyncConfig);
    checkRow->addWidget(checkBtn);
    checkRow->addStretch();
    root->addLayout(checkRow);

    // Advanced network options
    auto *advBox = new QGroupBox(L("高级网络选项", "Advanced"), w);
    auto *advForm = new QFormLayout(advBox);
    m_ignoreTlsCheck = new QCheckBox(L("忽略自签名 TLS 证书错误", "Ignore TLS certificate errors"), advBox);
    advForm->addRow(m_ignoreTlsCheck);
    m_proxyUrlEdit = new QLineEdit(advBox);
    m_proxyUrlEdit->setPlaceholderText(QStringLiteral("http://127.0.0.1:7890"));
    advForm->addRow(L("HTTP 代理:", "Proxy URL:"), m_proxyUrlEdit);
    m_timeoutSpin = new QSpinBox(advBox);
    m_timeoutSpin->setRange(5, 600);
    m_timeoutSpin->setSuffix(L(" 秒", " s"));
    advForm->addRow(L("请求超时:", "Timeout:"), m_timeoutSpin);
    m_concurrencySpin = new QSpinBox(advBox);
    m_concurrencySpin->setRange(1, 32);
    advForm->addRow(L("最大并发连接:", "Max concurrent connections:"), m_concurrencySpin);
    m_failsafeCheck = new QCheckBox(L("防误删保护（远端清空时拒绝清空本地）", "Fail-safe wipe protection"), advBox);
    advForm->addRow(m_failsafeCheck);
    root->addWidget(advBox);
    root->addStretch();

    return w;
}

QWidget *SettingsDialog::buildAppearancePage() {
    auto *w = new QWidget();
    auto *form = new QFormLayout(w);

    m_themeCombo = new QComboBox(w);
    for (const QString &id : ThemeManager::allThemeIds()) {
        m_themeCombo->addItem(ThemeManager::displayName(id), id);
    }
    form->addRow(L("主题:", "Theme:"), m_themeCombo);

    m_preferredDarkCombo = new QComboBox(w);
    for (const QString &id : {QStringLiteral("dark"), QStringLiteral("dracula"),
                              QStringLiteral("solarized-dark"), QStringLiteral("nord"),
                              QStringLiteral("aritim-dark"), QStringLiteral("oled-dark")}) {
        m_preferredDarkCombo->addItem(ThemeManager::displayName(id), id);
    }
    form->addRow(L("系统深色时偏好主题:", "Preferred dark theme:"), m_preferredDarkCombo);

    m_fontSizeSpin = new QSpinBox(w);
    m_fontSizeSpin->setRange(10, 26);
    m_fontSizeSpin->setSuffix(QStringLiteral(" px"));
    form->addRow(L("编辑器字号:", "Editor font size:"), m_fontSizeSpin);

    m_editorFontEdit = new QLineEdit(w);
    m_editorFontEdit->setPlaceholderText(L("留空使用默认统一字体，或填写 Consolas / JetBrains Mono", "Optional custom font family"));
    form->addRow(L("自定义编辑器字体:", "Editor font family:"), m_editorFontEdit);

    auto *cssRow = new QHBoxLayout();
    auto *chromeBtn = new QPushButton(L("编辑界面样式 (userchrome.css)", "Edit userchrome.css"), w);
    connect(chromeBtn, &QPushButton::clicked, this, [this]() {
        m_client->call(QStringLiteral("open_custom_css_external"), {{QStringLiteral("kind"), QStringLiteral("userchrome")}});
    });
    auto *styleBtn = new QPushButton(L("编辑笔记样式 (userstyle.css)", "Edit userstyle.css"), w);
    connect(styleBtn, &QPushButton::clicked, this, [this]() {
        m_client->call(QStringLiteral("open_custom_css_external"), {{QStringLiteral("kind"), QStringLiteral("userstyle")}});
    });
    cssRow->addWidget(chromeBtn);
    cssRow->addWidget(styleBtn);
    form->addRow(L("自定义样式:", "Custom CSS:"), cssRow);

    return w;
}

QWidget *SettingsDialog::buildNotePage() {
    auto *w = new QWidget();
    auto *form = new QFormLayout(w);

    m_densityCombo = new QComboBox(w);
    m_densityCombo->addItem(L("紧凑（单行标题）", "Compact"), QStringLiteral("compact"));
    m_densityCombo->addItem(L("详细（标题 + 摘要）", "Detailed"), QStringLiteral("detailed"));
    form->addRow(L("笔记列表密度:", "List density:"), m_densityCombo);

    m_sortFieldCombo = new QComboBox(w);
    m_sortFieldCombo->addItem(L("更新时间", "Updated date"), QStringLiteral("updated_at"));
    m_sortFieldCombo->addItem(L("创建时间", "Created date"), QStringLiteral("created_at"));
    m_sortFieldCombo->addItem(L("标题", "Title"), QStringLiteral("title"));
    form->addRow(L("默认排序字段:", "Sort field:"), m_sortFieldCombo);

    m_sortOrderCombo = new QComboBox(w);
    m_sortOrderCombo->addItem(L("降序（最新在前）", "Descending"), QStringLiteral("desc"));
    m_sortOrderCombo->addItem(L("升序", "Ascending"), QStringLiteral("asc"));
    form->addRow(L("默认排序方向:", "Sort order:"), m_sortOrderCombo);

    m_imageResizeCombo = new QComboBox(w);
    m_imageResizeCombo->addItem(L("始终压缩大图 (1920px)", "Always resize"), QStringLiteral("always"));
    m_imageResizeCombo->addItem(L("不压缩原图", "Never resize"), QStringLiteral("never"));
    form->addRow(L("粘贴图片尺寸:", "Resize large images:"), m_imageResizeCombo);

    m_trashAutoDeleteCheck = new QCheckBox(L("自动永久清理过期回收站笔记", "Auto-delete expired trash"), w);
    form->addRow(m_trashAutoDeleteCheck);

    m_trashTtlSpin = new QSpinBox(w);
    m_trashTtlSpin->setRange(1, 3650);
    m_trashTtlSpin->setSuffix(L(" 天", " days"));
    form->addRow(L("回收站保留天数:", "Trash TTL:"), m_trashTtlSpin);

    return w;
}

QWidget *SettingsDialog::buildMarkdownPage() {
    auto *w = new QWidget();
    auto *layout = new QVBoxLayout(w);
    const QList<QPair<QString, QString>> items = {
        {"softbreaks", L("启用软换行（单个换行即换行）", "Enable soft breaks")},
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
        {"media_player", L("启用附件卡片快捷打开", "Enable attachment cards")},
    };
    for (const auto &pair : items) {
        auto *cb = new QCheckBox(pair.second, w);
        m_mdChecks.insert(pair.first, cb);
        layout->addWidget(cb);
    }
    layout->addStretch();
    return w;
}

QWidget *SettingsDialog::buildEditorPage() {
    auto *w = new QWidget();
    auto *form = new QFormLayout(w);
    m_defaultModeCombo = new QComboBox(w);
    m_defaultModeCombo->addItem(L("Markdown 分屏（左编辑 + 右预览）", "Markdown Split"), QStringLiteral("split"));
    m_defaultModeCombo->addItem(L("仅 Markdown 源码", "Markdown Editor Only"), QStringLiteral("edit"));
    m_defaultModeCombo->addItem(L("仅预览", "Preview Only"), QStringLiteral("preview"));
    m_defaultModeCombo->addItem(L("所见即所得富文本 (WYSIWYG)", "Rich Text (WYSIWYG)"), QStringLiteral("wysiwyg"));
    form->addRow(L("默认编辑布局:", "Default editor layout:"), m_defaultModeCombo);
    return w;
}

QWidget *SettingsDialog::buildEncryptionPage() {
    auto *w = new QWidget();
    auto *layout = new QVBoxLayout(w);

    m_e2eeStatusLabel = new QLabel(w);
    m_e2eeStatusLabel->setWordWrap(true);
    layout->addWidget(m_e2eeStatusLabel);

    auto *form = new QFormLayout();
    m_e2eePassEdit = new QLineEdit(w);
    m_e2eePassEdit->setEchoMode(QLineEdit::Password);
    form->addRow(L("主密码:", "Passphrase:"), m_e2eePassEdit);

    m_e2eeNewPassEdit = new QLineEdit(w);
    m_e2eeNewPassEdit->setEchoMode(QLineEdit::Password);
    m_e2eeNewPassEdit->setPlaceholderText(L("仅修改主密码时填写", "Only needed when changing passphrase"));
    form->addRow(L("新主密码:", "New passphrase:"), m_e2eeNewPassEdit);
    layout->addLayout(form);

    auto *btns = new QHBoxLayout();
    auto *enableBtn = new QPushButton(L("启用加密", "Enable E2EE"), w);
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

    auto *changeBtn = new QPushButton(L("修改主密码", "Change passphrase"), w);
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

    auto *disableBtn = new QPushButton(L("停用加密", "Disable E2EE"), w);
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
    layout->addLayout(btns);
    layout->addStretch();
    return w;
}

QWidget *SettingsDialog::buildHistoryPage() {
    auto *w = new QWidget();
    auto *form = new QFormLayout(w);
    m_revEnabledCheck = new QCheckBox(L("启用笔记修订历史自动快照", "Enable note revision history"), w);
    form->addRow(m_revEnabledCheck);

    m_revTtlSpin = new QSpinBox(w);
    m_revTtlSpin->setRange(1, 3650);
    m_revTtlSpin->setSuffix(L(" 天", " days"));
    form->addRow(L("保留历史天数:", "Keep revisions for:"), m_revTtlSpin);
    return w;
}

QWidget *SettingsDialog::buildApplicationPage() {
    auto *w = new QWidget();
    auto *form = new QFormLayout(w);

    m_trayCheck = new QCheckBox(L("显示系统托盘图标（关闭窗口时最小化到托盘）", "Show system tray icon"), w);
    form->addRow(m_trayCheck);

    m_startMinCheck = new QCheckBox(L("启动时最小化到托盘", "Start minimized in tray"), w);
    form->addRow(m_startMinCheck);

    m_globalHotkeyEdit = new QLineEdit(w);
    m_globalHotkeyEdit->setPlaceholderText(QStringLiteral("Ctrl+Alt+J"));
    form->addRow(L("全局显示/隐藏快捷键:", "Global show/hide hotkey:"), m_globalHotkeyEdit);
    return w;
}

QWidget *SettingsDialog::buildClipperPage() {
    auto *w = new QWidget();
    auto *form = new QFormLayout(w);

    m_clipperStatusLabel = new QLabel(w);
    form->addRow(L("服务状态:", "Service status:"), m_clipperStatusLabel);

    m_clipperEnabledCheck = new QCheckBox(L("启用本地 Web Clipper 服务 (127.0.0.1)", "Enable local Web Clipper"), w);
    form->addRow(m_clipperEnabledCheck);

    m_clipperPortSpin = new QSpinBox(w);
    m_clipperPortSpin->setRange(1024, 65535);
    form->addRow(L("监听端口:", "Port:"), m_clipperPortSpin);

    auto *tokRow = new QHBoxLayout();
    m_clipperTokenEdit = new QLineEdit(w);
    m_clipperTokenEdit->setReadOnly(true);
    auto *copyTokBtn = new QPushButton(L("复制", "Copy"), w);
    connect(copyTokBtn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_clipperTokenEdit->text());
        showFeedback(L("已复制 Clipper 令牌", "Clipper token copied"), false);
    });
    auto *regenBtn = new QPushButton(L("重新生成", "Regenerate"), w);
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
    form->addRow(L("授权令牌:", "Auth token:"), tokRow);
    return w;
}

QWidget *SettingsDialog::buildKeymapPage() {
    auto *w = new QWidget();
    auto *layout = new QVBoxLayout(w);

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
    m_keymapTable->setHorizontalHeaderLabels({L("功能", "Command"), L("快捷键（点击录制）", "Shortcut")});
    m_keymapTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_keymapTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_keymapTable->setColumnWidth(1, 180);
    layout->addWidget(m_keymapTable, 1);
    return w;
}

QWidget *SettingsDialog::buildMaintenancePage() {
    auto *w = new QWidget();
    auto *layout = new QVBoxLayout(w);

    const JotResult dirRes = m_client->call(QStringLiteral("get_app_data_dir"));
    layout->addWidget(new QLabel(L("数据目录：", "Data directory: ") + dirRes.value.toString(), w));

    auto *row = new QHBoxLayout();
    auto *openDir = new QPushButton(L("打开数据目录", "Open data folder"), w);
    connect(openDir, &QPushButton::clicked, this, [this]() {
        m_client->call(QStringLiteral("open_app_data_dir"));
    });
    auto *diagBtn = new QPushButton(L("打开同步诊断", "Sync diagnostics"), w);
    connect(diagBtn, &QPushButton::clicked, this, [this]() {
        SyncStatusDialog dlg(m_client, this);
        dlg.exec();
    });
    auto *pruneTrashBtn = new QPushButton(L("立即清理过期回收站", "Prune trash now"), w);
    connect(pruneTrashBtn, &QPushButton::clicked, this, [this]() {
        const JotResult r = m_client->call(QStringLiteral("prune_trash_now"), {{QStringLiteral("ttl_days"), m_trashTtlSpin->value()}});
        showFeedback(r.ok ? L("已清理回收站条目数: ", "Pruned trash items: ") + QString::number(r.value.toInt()) : r.error, !r.ok);
    });
    auto *pruneRevBtn = new QPushButton(L("立即清理过期历史", "Prune revisions now"), w);
    connect(pruneRevBtn, &QPushButton::clicked, this, [this]() {
        const JotResult r = m_client->call(QStringLiteral("prune_revisions_now"), {{QStringLiteral("ttl_days"), m_revTtlSpin->value()}});
        showFeedback(r.ok ? L("已清理历史条目数: ", "Pruned revisions: ") + QString::number(r.value.toInt()) : r.error, !r.ok);
    });
    row->addWidget(openDir);
    row->addWidget(diagBtn);
    row->addWidget(pruneTrashBtn);
    row->addWidget(pruneRevBtn);
    layout->addLayout(row);
    layout->addStretch();
    return w;
}

void SettingsDialog::loadFromDraft() {
    auto setCombo = [](QComboBox *c, const QVariant &val) {
        const int idx = c->findData(val);
        if (idx >= 0) c->setCurrentIndex(idx);
    };

    setCombo(m_langCombo, m_draft.value(QStringLiteral("language")).toString(QStringLiteral("zh-CN")));
    setCombo(m_dateFmtCombo, m_draft.value(QStringLiteral("date_format")).toString(QStringLiteral("YYYY/MM/DD")));
    setCombo(m_timeFmtCombo, m_draft.value(QStringLiteral("time_format")).toString(QStringLiteral("HH:mm")));
    setCombo(m_pdfSizeCombo, m_draft.value(QStringLiteral("pdf_page_size")).toString(QStringLiteral("A4")));
    m_extEditorPath->setText(m_draft.value(QStringLiteral("external_editor_path")).toString());
    m_extEditorArgs->setText(m_draft.value(QStringLiteral("external_editor_args")).toString());

    QString target = m_draft.value(QStringLiteral("sync_target")).toString();
    if (target.isEmpty() && !m_draft.value(QStringLiteral("server_url")).toString().trimmed().isEmpty()) {
        target = QStringLiteral("jot_server");
    }
    if (target.isEmpty()) target = QStringLiteral("none");
    setCombo(m_syncTargetCombo, target);
    setCombo(m_syncIntervalCombo, m_draft.value(QStringLiteral("sync_interval_secs")).toInt(300));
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
    m_ignoreTlsCheck->setChecked(m_draft.value(QStringLiteral("sync_ignore_tls_errors")).toBool(false));
    m_proxyUrlEdit->setText(m_draft.value(QStringLiteral("sync_proxy_url")).toString());
    m_timeoutSpin->setValue(m_draft.value(QStringLiteral("sync_timeout_secs")).toInt(60));
    m_concurrencySpin->setValue(m_draft.value(QStringLiteral("sync_max_concurrent")).toInt(5));
    m_failsafeCheck->setChecked(m_draft.value(QStringLiteral("sync_fail_safe")).toBool(true));

    setCombo(m_themeCombo, m_draft.value(QStringLiteral("theme")).toString(QStringLiteral("light")));
    setCombo(m_preferredDarkCombo, m_draft.value(QStringLiteral("preferred_dark_theme")).toString(QStringLiteral("dark")));
    m_fontSizeSpin->setValue(m_draft.value(QStringLiteral("editor_font_size")).toInt(14));
    m_editorFontEdit->setText(m_draft.value(QStringLiteral("editor_monospace_font")).toString());

    setCombo(m_densityCombo, m_draft.value(QStringLiteral("note_list_density")).toString(QStringLiteral("compact")));
    setCombo(m_sortFieldCombo, m_draft.value(QStringLiteral("default_sort_field")).toString(QStringLiteral("updated_at")));
    setCombo(m_sortOrderCombo, m_draft.value(QStringLiteral("default_sort_order")).toString(QStringLiteral("desc")));
    setCombo(m_imageResizeCombo, m_draft.value(QStringLiteral("image_resize_mode")).toString(QStringLiteral("always")));
    m_trashAutoDeleteCheck->setChecked(m_draft.value(QStringLiteral("trash_auto_delete")).toBool(true));
    m_trashTtlSpin->setValue(m_draft.value(QStringLiteral("trash_ttl_days")).toInt(90));

    const QJsonObject md = m_draft.value(QStringLiteral("markdown")).toObject();
    for (auto it = m_mdChecks.constBegin(); it != m_mdChecks.constEnd(); ++it) {
        it.value()->setChecked(md.value(it.key()).toBool(true));
    }

    setCombo(m_defaultModeCombo, m_draft.value(QStringLiteral("default_editor_mode")).toString(QStringLiteral("split")));
    m_revEnabledCheck->setChecked(m_draft.value(QStringLiteral("revision_enabled")).toBool(true));
    m_revTtlSpin->setValue(m_draft.value(QStringLiteral("revision_ttl_days")).toInt(90));

    m_trayCheck->setChecked(m_draft.value(QStringLiteral("show_tray_icon")).toBool(false));
    m_startMinCheck->setChecked(m_draft.value(QStringLiteral("start_minimized")).toBool(false));
    m_globalHotkeyEdit->setText(m_draft.value(QStringLiteral("global_hotkey")).toString());

    m_clipperEnabledCheck->setChecked(m_draft.value(QStringLiteral("clipper_enabled")).toBool(false));
    m_clipperPortSpin->setValue(m_draft.value(QStringLiteral("clipper_port")).toInt(41184));
    m_clipperTokenEdit->setText(m_draft.value(QStringLiteral("clipper_token")).toString());

    m_keymap.loadOverridesJson(m_draft.value(QStringLiteral("keymap_overrides")).toString());
    populateKeymapTable();

    refreshSyncVisibility();
    refreshE2eePanel();
    refreshClipperPanel();
}

QJsonObject SettingsDialog::collectDraft() const {
    QJsonObject s = m_draft;
    s.insert(QStringLiteral("language"), m_langCombo->currentData().toString());
    s.insert(QStringLiteral("date_format"), m_dateFmtCombo->currentData().toString());
    s.insert(QStringLiteral("time_format"), m_timeFmtCombo->currentData().toString());
    s.insert(QStringLiteral("pdf_page_size"), m_pdfSizeCombo->currentData().toString());
    s.insert(QStringLiteral("external_editor_path"), m_extEditorPath->text().trimmed());
    s.insert(QStringLiteral("external_editor_args"), m_extEditorArgs->text().trimmed());

    s.insert(QStringLiteral("sync_target"), m_syncTargetCombo->currentData().toString());
    s.insert(QStringLiteral("sync_interval_secs"), m_syncIntervalCombo->currentData().toInt());
    s.insert(QStringLiteral("server_url"), m_serverUrlEdit->text().trimmed());
    s.insert(QStringLiteral("server_auth_mode"), m_authTabs->currentIndex() == 1 ? QStringLiteral("oidc") : QStringLiteral("password"));
    s.insert(QStringLiteral("email"), m_emailEdit->text().trimmed());
    s.insert(QStringLiteral("server_password"), m_serverPassEdit->text());
    s.insert(QStringLiteral("webdav_url"), m_webdavUrlEdit->text().trimmed());
    s.insert(QStringLiteral("webdav_username"), m_webdavUserEdit->text().trimmed());
    s.insert(QStringLiteral("webdav_password"), m_webdavPassEdit->text());
    s.insert(QStringLiteral("sync_ignore_tls_errors"), m_ignoreTlsCheck->isChecked());
    s.insert(QStringLiteral("sync_proxy_url"), m_proxyUrlEdit->text().trimmed());
    s.insert(QStringLiteral("sync_timeout_secs"), m_timeoutSpin->value());
    s.insert(QStringLiteral("sync_max_concurrent"), m_concurrencySpin->value());
    s.insert(QStringLiteral("sync_fail_safe"), m_failsafeCheck->isChecked());

    s.insert(QStringLiteral("theme"), m_themeCombo->currentData().toString());
    s.insert(QStringLiteral("preferred_dark_theme"), m_preferredDarkCombo->currentData().toString());
    s.insert(QStringLiteral("editor_font_size"), m_fontSizeSpin->value());
    s.insert(QStringLiteral("editor_monospace_font"), m_editorFontEdit->text().trimmed());

    s.insert(QStringLiteral("note_list_density"), m_densityCombo->currentData().toString());
    s.insert(QStringLiteral("default_sort_field"), m_sortFieldCombo->currentData().toString());
    s.insert(QStringLiteral("default_sort_order"), m_sortOrderCombo->currentData().toString());
    s.insert(QStringLiteral("image_resize_mode"), m_imageResizeCombo->currentData().toString());
    s.insert(QStringLiteral("trash_auto_delete"), m_trashAutoDeleteCheck->isChecked());
    s.insert(QStringLiteral("trash_ttl_days"), m_trashTtlSpin->value());

    QJsonObject md;
    for (auto it = m_mdChecks.constBegin(); it != m_mdChecks.constEnd(); ++it) {
        md.insert(it.key(), it.value()->isChecked());
    }
    s.insert(QStringLiteral("markdown"), md);

    s.insert(QStringLiteral("default_editor_mode"), m_defaultModeCombo->currentData().toString());
    s.insert(QStringLiteral("revision_enabled"), m_revEnabledCheck->isChecked());
    s.insert(QStringLiteral("revision_ttl_days"), m_revTtlSpin->value());

    s.insert(QStringLiteral("show_tray_icon"), m_trayCheck->isChecked());
    s.insert(QStringLiteral("start_minimized"), m_startMinCheck->isChecked());
    s.insert(QStringLiteral("global_hotkey"), m_globalHotkeyEdit->text().trimmed());

    s.insert(QStringLiteral("clipper_enabled"), m_clipperEnabledCheck->isChecked());
    s.insert(QStringLiteral("clipper_port"), m_clipperPortSpin->value());
    s.insert(QStringLiteral("clipper_token"), m_clipperTokenEdit->text().trimmed());
    s.insert(QStringLiteral("keymap_overrides"), m_keymap.exportOverridesJson());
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
        isError ? QStringLiteral("background: rgba(207,63,63,0.16); color: #cf3f3f; border: 1px solid #cf3f3f; border-radius: 4px;")
                : QStringLiteral("background: rgba(42,138,75,0.16); color: #2a8a4b; border: 1px solid #2a8a4b; border-radius: 4px;")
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
        // Preserve unsaved draft edits while clearing only auth_token!
        m_draft.insert(QStringLiteral("auth_token"), QString());
        m_oidcStatusLabel->setText(L("尚未通过 OIDC / SSO 登录", "Not signed in via OIDC / SSO"));
        showFeedback(L("已退出登录", "Signed out"), false);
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
