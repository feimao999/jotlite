#pragma once

#include <QLocalServer>
#include <QObject>
#include <QString>

// Cross-platform single-instance guard (Windows Named Pipe / Linux Unix Socket).
// Scoped per data directory so normal launches block duplicates & wake the running
// window, while tests using isolated temp data directories never collide.
class SingleInstanceGuard : public QObject {
    Q_OBJECT
public:
    explicit SingleInstanceGuard(const QString &dataDir, QObject *parent = nullptr);
    ~SingleInstanceGuard() override;

    // Returns true if this process acquired primary ownership.
    // Returns false if another live instance is already running (after signaling it to wake).
    bool tryAcquire();

    QString serverName() const { return m_serverName; }

signals:
    void activateRequested();

private:
    QString m_serverName;
    QLocalServer *m_server = nullptr;
};
