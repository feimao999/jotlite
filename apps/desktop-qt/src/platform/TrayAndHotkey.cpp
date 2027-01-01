#include "TrayAndHotkey.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QKeySequence>
#include <QMainWindow>
#include <QMenu>
#include <QSettings>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>

#include "core/I18n.h"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
constexpr int kGlobalHotkeyId = 0x4A4F54; // "JOT"
}

TrayAndHotkey::TrayAndHotkey(QMainWindow *mainWindow, QObject *parent)
    : QObject(parent), m_window(mainWindow) {
    qApp->installNativeEventFilter(this);
}

TrayAndHotkey::~TrayAndHotkey() {
    unregisterGlobalHotkey();
    qApp->removeNativeEventFilter(this);
}

void TrayAndHotkey::configureTray(bool show) {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        return;
    }
    if (!show) {
        if (m_tray) m_tray->hide();
        return;
    }
    if (!m_tray) {
        m_tray = new QSystemTrayIcon(m_window->windowIcon(), this);
        m_tray->setToolTip(QStringLiteral("JotLite"));

        auto *menu = new QMenu();
        menu->addAction(L("显示 / 隐藏 JotLite", "Show / Hide JotLite"), this, &TrayAndHotkey::toggleMainWindow);
        menu->addSeparator();
        menu->addAction(L("新建笔记", "New Note"), this, [this]() {
            showMainWindow();
            emit newNoteRequested();
        });
        menu->addAction(L("立即同步", "Synchronize"), this, &TrayAndHotkey::syncNowRequested);
        menu->addSeparator();
        menu->addAction(L("退出 JotLite", "Quit JotLite"), this, &TrayAndHotkey::quitRequested);

        m_tray->setContextMenu(menu);
        connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
                toggleMainWindow();
            }
        });
        connect(m_tray, &QSystemTrayIcon::messageClicked, this, [this]() {
            showMainWindow();
            emit notificationClicked();
        });
    }
    m_tray->show();
}

bool TrayAndHotkey::isTrayVisible() const {
    return m_tray && m_tray->isVisible();
}

void TrayAndHotkey::showNotification(const QString &title, const QString &message) {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        return;
    }
    if (m_tray && m_tray->isVisible()) {
        m_tray->showMessage(title, message, QSystemTrayIcon::Information, 6000);
        return;
    }
    // Temporarily display a system notification even when tray icon is disabled
    auto *tempTray = new QSystemTrayIcon(m_window ? m_window->windowIcon() : QIcon(), this);
    connect(tempTray, &QSystemTrayIcon::messageClicked, this, [this]() {
        showMainWindow();
        emit notificationClicked();
    });
    tempTray->show();
    tempTray->showMessage(title, message, QSystemTrayIcon::Information, 6000);
    QTimer::singleShot(7000, tempTray, [tempTray]() {
        tempTray->hide();
        tempTray->deleteLater();
    });
}

bool TrayAndHotkey::isAutostartEnabled() {
#ifdef Q_OS_WIN
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    return !reg.value(QStringLiteral("JotLite")).toString().trimmed().isEmpty();
#elif defined(Q_OS_LINUX)
    const QString path = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
        + QStringLiteral("/autostart/jotlite.desktop");
    return QFileInfo::exists(path);
#else
    return false;
#endif
}

bool TrayAndHotkey::setAutostartEnabled(bool enable, QString *errorOut) {
#ifdef Q_OS_WIN
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    if (enable) {
        const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        reg.setValue(QStringLiteral("JotLite"), QStringLiteral("\"%1\"").arg(exe));
    } else {
        reg.remove(QStringLiteral("JotLite"));
    }
    reg.sync();
    if (reg.status() != QSettings::NoError) {
        if (errorOut) *errorOut = L("写入 Windows 启动项失败", "Failed to update Windows startup entry");
        return false;
    }
    return true;
#elif defined(Q_OS_LINUX)
    const QString dirPath = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
        + QStringLiteral("/autostart");
    const QString filePath = dirPath + QStringLiteral("/jotlite.desktop");
    if (!enable) {
        if (QFile::exists(filePath) && !QFile::remove(filePath)) {
            if (errorOut) *errorOut = L("删除 Linux 自启动文件失败", "Failed to remove Linux autostart desktop file");
            return false;
        }
        return true;
    }
    QDir().mkpath(dirPath);
    QFile f(filePath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        if (errorOut) *errorOut = L("写入 Linux 自启动文件失败", "Failed to write Linux autostart desktop file");
        return false;
    }
    QTextStream ts(&f);
    ts << "[Desktop Entry]\n"
       << "Type=Application\n"
       << "Name=JotLite\n"
       << "Exec=\"" << QCoreApplication::applicationFilePath() << "\"\n"
       << "Icon=jotlite\n"
       << "Terminal=false\n"
       << "X-GNOME-Autostart-enabled=true\n";
    f.close();
    return true;
#else
    Q_UNUSED(enable);
    if (errorOut) *errorOut = L("当前平台暂不支持开机自启", "Autostart not supported on this platform");
    return false;
#endif
}

void TrayAndHotkey::toggleMainWindow() {
    if (!m_window) return;
    if (m_window->isVisible() && !m_window->isMinimized()) {
        m_window->hide();
    } else {
        showMainWindow();
    }
}

void TrayAndHotkey::showMainWindow() {
    if (!m_window) return;
    m_window->showNormal();
    m_window->raise();
    m_window->activateWindow();
}

bool TrayAndHotkey::applyGlobalHotkey(const QString &hotkeySpec, QString *errorOut) {
    unregisterGlobalHotkey();
    const QString trimmed = hotkeySpec.trimmed();
    if (trimmed.isEmpty()) {
        return true;
    }

#ifdef Q_OS_WIN
    const QKeySequence seq(trimmed);
    if (seq.isEmpty()) {
        if (errorOut) *errorOut = L("无法解析全局快捷键格式", "Invalid global hotkey format");
        return false;
    }
    const QKeyCombination comb = seq[0];
    UINT mods = 0;
    if (comb.keyboardModifiers() & Qt::ControlModifier) mods |= MOD_CONTROL;
    if (comb.keyboardModifiers() & Qt::AltModifier) mods |= MOD_ALT;
    if (comb.keyboardModifiers() & Qt::ShiftModifier) mods |= MOD_SHIFT;
    if (comb.keyboardModifiers() & Qt::MetaModifier) mods |= MOD_WIN;

    UINT vk = 0;
    const int k = comb.key();
    if (k >= Qt::Key_A && k <= Qt::Key_Z) {
        vk = static_cast<UINT>('A' + (k - Qt::Key_A));
    } else if (k >= Qt::Key_0 && k <= Qt::Key_9) {
        vk = static_cast<UINT>('0' + (k - Qt::Key_0));
    } else if (k >= Qt::Key_F1 && k <= Qt::Key_F12) {
        vk = static_cast<UINT>(VK_F1 + (k - Qt::Key_F1));
    } else if (k == Qt::Key_Space) {
        vk = VK_SPACE;
    }
    if (vk == 0) {
        if (errorOut) *errorOut = L("全局快捷键仅支持字母、数字、空格或 F1-F12", "Unsupported global hotkey key");
        return false;
    }
    if (!RegisterHotKey(nullptr, kGlobalHotkeyId, mods | MOD_NOREPEAT, vk)) {
        if (errorOut) *errorOut = L("注册全局快捷键失败（可能已被其他程序占用）", "Failed to register global hotkey");
        return false;
    }
    m_hotkeyRegistered = true;
    return true;
#else
    if (errorOut) {
        *errorOut = L("当前桌面环境请在系统快捷键设置中绑定 jotlite", "Configure global hotkey in your desktop environment");
    }
    return true;
#endif
}

void TrayAndHotkey::unregisterGlobalHotkey() {
#ifdef Q_OS_WIN
    if (m_hotkeyRegistered) {
        UnregisterHotKey(nullptr, kGlobalHotkeyId);
        m_hotkeyRegistered = false;
    }
#endif
}

bool TrayAndHotkey::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *) {
#ifdef Q_OS_WIN
    if (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG") {
        auto *msg = static_cast<MSG *>(message);
        if (msg && msg->message == WM_HOTKEY && msg->wParam == kGlobalHotkeyId) {
            toggleMainWindow();
            return true;
        }
    }
#else
    Q_UNUSED(eventType);
    Q_UNUSED(message);
#endif
    return false;
}
