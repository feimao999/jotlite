#include <QApplication>
#include <QDir>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPixmapCache>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include "MainWindow.h"
#include "core/JotClient.h"
#include "core/ThemeManager.h"
#include "platform/CrashLogger.h"
#include "platform/SingleInstanceGuard.h"

static QString resolveDataDir() {
    const QString envOverride = qEnvironmentVariable("JOTLITE_DATA_DIR").trimmed();
    if (!envOverride.isEmpty()) {
        return envOverride;
    }
    // Share the exact same AppData folder (`io.github.feimao999.jotlite`)
    // so existing notes, settings, sync tokens, and resources load seamlessly.
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return QDir(base).filePath(QStringLiteral("io.github.feimao999.jotlite"));
}

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("JotLite"));
    app.setOrganizationName(QStringLiteral("JotLite"));
    app.setApplicationVersion(QStringLiteral("0.4.1"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icon.png")));
    app.setQuitOnLastWindowClosed(false);
    QPixmapCache::setCacheLimit(4096); // 4 MB cap instead of Qt's 10 MB default
    ThemeManager::registerBundledFonts();
    QFont uiFont = ThemeManager::editorFont(QString(), 12);
    app.setFont(uiFont);

    const QString dataDir = resolveDataDir();
    QDir().mkpath(dataDir);
    CrashLogger::install(dataDir);

    // Enforce single running instance per data directory (prevents duplicate windows & SQLite lock contention).
    // If another instance is already open, wake it and exit immediately.
    SingleInstanceGuard instanceGuard(dataDir);
    if (!instanceGuard.tryAcquire()) {
        return 0;
    }

    // If local vault startup password lock is enabled, prompt & decrypt jotlite.db.enc before opening SQLite.
    if (JotClient::isVaultLocked(dataDir)) {
        QString prompt = QStringLiteral("此设备已启用本地数据库加密与启动口令锁。\n请输入启动口令解锁 JotLite：");
        while (true) {
            bool ok = false;
            const QString pass = QInputDialog::getText(
                nullptr,
                QStringLiteral("解锁 JotLite 本地加密库"),
                prompt,
                QLineEdit::Password,
                QString(),
                &ok
            );
            if (!ok) {
                return 0;
            }
            QString unlockErr;
            if (JotClient::unlockVault(dataDir, pass, &unlockErr)) {
                break;
            }
            prompt = QStringLiteral("解锁失败：%1\n\n请重新输入启动口令：").arg(unlockErr);
        }
    }

    JotClient client;
    QString err;
    if (!client.open(dataDir, &err)) {
        QMessageBox::critical(
            nullptr,
            QStringLiteral("JotLite 启动失败"),
            QStringLiteral("无法打开本地数据库 (%1):\n%2").arg(dataDir, err)
        );
        return 1;
    }

    MainWindow win(&client);
    QObject::connect(&win, &MainWindow::mainWindowClosed, &app, &QCoreApplication::quit, Qt::QueuedConnection);
    QObject::connect(&instanceGuard, &SingleInstanceGuard::activateRequested, &win, [&win]() {
        if (win.isMinimized() || !win.isVisible()) {
            win.showNormal();
        } else {
            win.show();
        }
        win.raise();
        win.activateWindow();
#ifdef Q_OS_WIN
        const HWND hwnd = reinterpret_cast<HWND>(win.winId());
        if (hwnd) {
            ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
        }
#endif
    });

    if (!win.shouldStartMinimized()) {
        win.show();
    }

    const int code = app.exec();
    client.close();
    return code;
}
