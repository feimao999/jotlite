#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>

#include "core/KeymapManager.h"

class JotClient;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(JotClient *client, const QJsonObject &currentSettings, QWidget *parent = nullptr);

    QJsonObject resultingSettings() const { return m_savedSettings; }
    bool wasSaved() const { return m_wasSaved; }

signals:
    void settingsApplied(const QJsonObject &newSettings);
    void syncDataResetCompleted();

private:
    void buildPages();
    void loadFromDraft();
    QJsonObject collectDraft() const;
    void showFeedback(const QString &msg, bool isError);
    void clearFeedback();
    static bool isValidHttpUrl(const QString &url);

    QWidget *buildGeneralPage();
    QWidget *buildSyncPage();
    QWidget *buildAppearancePage();
    QWidget *buildNotePage();
    QWidget *buildMarkdownPage();
    QWidget *buildEditorPage();
    QWidget *buildEncryptionPage();
    QWidget *buildHistoryPage();
    QWidget *buildApplicationPage();
    QWidget *buildClipperPage();
    QWidget *buildKeymapPage();
    QWidget *buildMaintenancePage();

    void refreshSyncVisibility();
    void refreshE2eePanel();
    void refreshVaultLockPanel();
    void refreshClipperPanel();
    void handleExportRecoveryKey();
    void handleRecoverWithKey();
    void handleRunIntegrityCheck();
    void handleOpenBackupRestore();
    void populateKeymapTable();
    void handleCheckSyncConfig();
    void handleStartOidcLogin();
    void handleOidcLogout();
    void handleReuploadAll();
    void handleClearLocalAndRedownload();
    void handleSave(bool closeAfter);

    JotClient *m_client = nullptr;
    QJsonObject m_draft;
    QJsonObject m_savedSettings;
    bool m_wasSaved = false;

    QLineEdit *m_tabSearch = nullptr;
    QListWidget *m_tabList = nullptr;
    QStackedWidget *m_pages = nullptr;

    QWidget *m_feedbackBar = nullptr;
    QLabel *m_feedbackLabel = nullptr;

    // General (+ Trash retention, matching upstream Joplin)
    QComboBox *m_langCombo = nullptr;
    QComboBox *m_dateFmtCombo = nullptr;
    QComboBox *m_timeFmtCombo = nullptr;
    QComboBox *m_pdfSizeCombo = nullptr;
    QLineEdit *m_extEditorPath = nullptr;
    QLineEdit *m_extEditorArgs = nullptr;
    QCheckBox *m_trashAutoDeleteCheck = nullptr;
    QSpinBox *m_trashTtlSpin = nullptr;

    // Sync
    QComboBox *m_syncTargetCombo = nullptr;
    QComboBox *m_syncIntervalCombo = nullptr;
    QComboBox *m_resourceDownloadModeCombo = nullptr;
    QWidget *m_jotServerBox = nullptr;
    QWidget *m_webdavBox = nullptr;
    QLineEdit *m_serverUrlEdit = nullptr;
    QTabWidget *m_authTabs = nullptr;
    QLineEdit *m_emailEdit = nullptr;
    QLineEdit *m_serverPassEdit = nullptr;
    QLabel *m_oidcStatusLabel = nullptr;
    QPushButton *m_oidcLoginBtn = nullptr;
    QPushButton *m_oidcLogoutBtn = nullptr;
    QLineEdit *m_webdavUrlEdit = nullptr;
    QLineEdit *m_webdavUserEdit = nullptr;
    QLineEdit *m_webdavPassEdit = nullptr;
    QCheckBox *m_ignoreTlsCheck = nullptr;
    QLineEdit *m_proxyUrlEdit = nullptr;
    QSpinBox *m_timeoutSpin = nullptr;
    QSpinBox *m_concurrencySpin = nullptr;
    QCheckBox *m_failsafeCheck = nullptr;
    QTimer *m_oidcPollTimer = nullptr;
    QString m_pendingOidcFlowId;
    QString m_pendingOidcServerUrl;

    // Appearance
    QComboBox *m_themeCombo = nullptr;
    QComboBox *m_preferredDarkCombo = nullptr;
    QSpinBox *m_fontSizeSpin = nullptr;
    QLineEdit *m_editorFontEdit = nullptr;

    // Note (list, focus & image resizing — separated from Trash)
    QComboBox *m_densityCombo = nullptr;
    QComboBox *m_sortFieldCombo = nullptr;
    QComboBox *m_sortOrderCombo = nullptr;
    QComboBox *m_newNoteFocusCombo = nullptr;
    QComboBox *m_newTodoFocusCombo = nullptr;
    QComboBox *m_imageResizeCombo = nullptr;

    // Markdown (14 switches)
    QHash<QString, QCheckBox *> m_mdChecks;

    // Editor
    QComboBox *m_defaultModeCombo = nullptr;
    QCheckBox *m_inlineRenderingCheck = nullptr;
    QCheckBox *m_autoBracesCheck = nullptr;
    QCheckBox *m_highlightActiveLineCheck = nullptr;
    QCheckBox *m_lineNumbersCheck = nullptr;
    QSpinBox *m_editorMaxWidthSpin = nullptr;

    // Local Auto-Backup (Maintenance)
    QCheckBox *m_backupEnabledCheck = nullptr;
    QLineEdit *m_backupDirEdit = nullptr;
    QSpinBox *m_backupIntervalSpin = nullptr;
    QSpinBox *m_backupKeepSpin = nullptr;
    QLabel *m_backupStatusLabel = nullptr;

    // Encryption & Local Vault Lock
    QLabel *m_e2eeStatusLabel = nullptr;
    QLineEdit *m_e2eePassEdit = nullptr;
    QLineEdit *m_e2eeNewPassEdit = nullptr;
    QLabel *m_vaultLockStatusLabel = nullptr;
    QLineEdit *m_vaultPassEdit = nullptr;

    // History
    QCheckBox *m_revEnabledCheck = nullptr;
    QSpinBox *m_revTtlSpin = nullptr;

    // Application
    QCheckBox *m_autostartCheck = nullptr;
    QCheckBox *m_trayCheck = nullptr;
    QCheckBox *m_startMinCheck = nullptr;
    QLineEdit *m_globalHotkeyEdit = nullptr;

    // Clipper
    QCheckBox *m_clipperEnabledCheck = nullptr;
    QSpinBox *m_clipperPortSpin = nullptr;
    QLineEdit *m_clipperTokenEdit = nullptr;
    QLabel *m_clipperStatusLabel = nullptr;

    // Keymap
    KeymapManager m_keymap;
    QTableWidget *m_keymapTable = nullptr;
};
