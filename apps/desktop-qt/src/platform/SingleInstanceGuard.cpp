#include "SingleInstanceGuard.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QLocalSocket>

namespace {
QString buildServerNameForDataDir(const QString &dataDir) {
    QFileInfo fi(dataDir);
    QString norm = fi.canonicalFilePath();
    if (norm.isEmpty()) {
        norm = QDir::cleanPath(fi.absoluteFilePath());
    }
#ifdef Q_OS_WIN
    norm = norm.toLower();
#endif
    const QByteArray digest = QCryptographicHash::hash(norm.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStringLiteral("jotlite_inst_%1").arg(QString::fromLatin1(digest.left(16)));
}
} // namespace

SingleInstanceGuard::SingleInstanceGuard(const QString &dataDir, QObject *parent)
    : QObject(parent), m_serverName(buildServerNameForDataDir(dataDir)) {}

SingleInstanceGuard::~SingleInstanceGuard() {
    if (m_server) {
        m_server->close();
        QLocalServer::removeServer(m_serverName);
    }
}

bool SingleInstanceGuard::tryAcquire() {
    // 1. Check if an active instance is already listening.
    {
        QLocalSocket probe;
        probe.connectToServer(m_serverName, QIODevice::WriteOnly);
        if (probe.waitForConnected(250)) {
            probe.write("ACTIVATE\n");
            probe.flush();
            probe.waitForBytesWritten(250);
            probe.disconnectFromServer();
            return false;
        }
    }

    // 2. Clean up any stale socket left by an earlier crashed instance and start listening.
    QLocalServer::removeServer(m_serverName);
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(m_serverName)) {
        // Race condition: another instance grabbed the lock simultaneously.
        QLocalSocket probe;
        probe.connectToServer(m_serverName, QIODevice::WriteOnly);
        if (probe.waitForConnected(250)) {
            probe.write("ACTIVATE\n");
            probe.flush();
            probe.waitForBytesWritten(250);
            probe.disconnectFromServer();
            delete m_server;
            m_server = nullptr;
            return false;
        }
        delete m_server;
        m_server = nullptr;
        return true; // Fallback: don't block startup if IPC is unavailable in restricted sandbox
    }

    connect(m_server, &QLocalServer::newConnection, this, [this]() {
        bool woke = false;
        while (QLocalSocket *client = m_server->nextPendingConnection()) {
            connect(client, &QLocalSocket::readyRead, client, [client]() {
                client->readAll();
            });
            connect(client, &QLocalSocket::disconnected, client, &QLocalSocket::deleteLater);
            client->readAll();
            if (!woke) {
                woke = true;
                emit activateRequested();
            }
        }
    });
    return true;
}
