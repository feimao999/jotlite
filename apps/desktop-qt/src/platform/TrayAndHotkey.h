#pragma once

#include <QAbstractNativeEventFilter>
#include <QIcon>
#include <QObject>
#include <QSystemTrayIcon>

class QMainWindow;

class TrayAndHotkey : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    explicit TrayAndHotkey(QMainWindow *mainWindow, QObject *parent = nullptr);
    ~TrayAndHotkey() override;

    void configureTray(bool show);
    bool isTrayVisible() const;
    void showNotification(const QString &title, const QString &message);
    bool applyGlobalHotkey(const QString &hotkeySpec, QString *errorOut = nullptr);
    void unregisterGlobalHotkey();

    void toggleMainWindow();
    void showMainWindow();

    static bool isAutostartEnabled();
    static bool setAutostartEnabled(bool enable, QString *errorOut = nullptr);

signals:
    void newNoteRequested();
    void syncNowRequested();
    void notificationClicked();
    void quitRequested();

protected:
    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

private:
    QMainWindow *m_window = nullptr;
    QSystemTrayIcon *m_tray = nullptr;
    bool m_hotkeyRegistered = false;
};
