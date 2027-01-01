#pragma once

#include <QByteArray>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QString>
#include <functional>

#include "jot_ffi.h"

struct JotResult {
    bool ok = false;
    QJsonValue value;
    QString error;
};

struct ResourceBytes {
    bool found = false;
    QByteArray data;
    QString mime;
    QString filename;
    QString error;
};

class JotClient : public QObject {
    Q_OBJECT
public:
    explicit JotClient(QObject *parent = nullptr);
    ~JotClient() override;

    bool open(const QString &dataDir, QString *errorOut = nullptr);
    void close();
    bool isOpen() const { return m_engine != nullptr; }

    // Local vault at-rest encryption & startup password gate (before open())
    static bool isVaultLocked(const QString &dataDir);
    static bool unlockVault(const QString &dataDir, const QString &passphrase, QString *errorOut = nullptr);

    // Synchronous JSON-RPC call (fast for local SQLite reads/writes, <1ms).
    JotResult call(const QString &method, const QJsonObject &params = QJsonObject()) const;

    // Asynchronous call on Qt thread pool; callback runs safely on the GUI thread.
    void callAsync(
        const QString &method,
        const QJsonObject &params,
        std::function<void(const JotResult &)> onFinished
    );

    // Direct binary resource load without base64/JSON overhead.
    ResourceBytes readResourceBytes(const QString &resourceId) const;

signals:
    void syncProgress(const QJsonObject &progress);
    void clipperNoteCreated(const QJsonObject &note);
    void clipperAuthRequested(const QString &authToken);
    void externalEditorUpdated(const QString &noteId, const QString &body);

private:
    static void handleRawEvent(const char *eventJsonUtf8, void *userData);
    void dispatchEventJson(const QByteArray &utf8);

    JotEngine *m_engine = nullptr;
};
