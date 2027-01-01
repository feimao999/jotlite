#include "JotClient.h"

#include <QJsonDocument>
#include <QMetaObject>
#include <QtConcurrent/QtConcurrent>

JotClient::JotClient(QObject *parent) : QObject(parent) {}

JotClient::~JotClient() {
    close();
}

bool JotClient::open(const QString &dataDir, QString *errorOut) {
    close();
    QByteArray dirUtf8 = dataDir.toUtf8();
    char *rawErr = nullptr;
    m_engine = jot_engine_open(dirUtf8.constData(), &JotClient::handleRawEvent, this, &rawErr);
    if (!m_engine) {
        if (errorOut) {
            *errorOut = rawErr ? QString::fromUtf8(rawErr) : QStringLiteral("无法打开本地数据库");
        }
        if (rawErr) {
            jot_string_free(rawErr);
        }
        return false;
    }
    if (rawErr) {
        jot_string_free(rawErr);
    }
    return true;
}

void JotClient::close() {
    if (m_engine) {
        jot_engine_close(m_engine);
        m_engine = nullptr;
    }
}

bool JotClient::isVaultLocked(const QString &dataDir) {
    const QByteArray dirUtf8 = dataDir.toUtf8();
    return jot_vault_is_locked(dirUtf8.constData());
}

bool JotClient::unlockVault(const QString &dataDir, const QString &passphrase, QString *errorOut) {
    const QByteArray dirUtf8 = dataDir.toUtf8();
    const QByteArray passUtf8 = passphrase.toUtf8();
    char *rawErr = nullptr;
    const bool ok = jot_vault_unlock(dirUtf8.constData(), passUtf8.constData(), &rawErr);
    if (!ok && errorOut) {
        *errorOut = rawErr ? QString::fromUtf8(rawErr) : QStringLiteral("解锁本地数据库失败");
    }
    if (rawErr) {
        jot_string_free(rawErr);
    }
    return ok;
}

JotResult JotClient::call(const QString &method, const QJsonObject &params) const {
    JotResult res;
    if (!m_engine) {
        res.error = QStringLiteral("引擎未初始化");
        return res;
    }
    const QByteArray methodUtf8 = method.toUtf8();
    const QByteArray paramsUtf8 = QJsonDocument(params).toJson(QJsonDocument::Compact);

    char *raw = jot_engine_call(m_engine, methodUtf8.constData(), paramsUtf8.constData());
    if (!raw) {
        res.error = QStringLiteral("Rust FFI 返回空指针");
        return res;
    }
    const QByteArray respBytes(raw);
    jot_string_free(raw);

    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(respBytes, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        res.error = QStringLiteral("解析引擎响应失败: %1").arg(parseErr.errorString());
        return res;
    }
    const QJsonObject obj = doc.object();
    if (obj.contains(QStringLiteral("error"))) {
        res.ok = false;
        res.error = obj.value(QStringLiteral("error")).toString();
        return res;
    }
    res.ok = true;
    res.value = obj.value(QStringLiteral("ok"));
    return res;
}

void JotClient::callAsync(
    const QString &method,
    const QJsonObject &params,
    std::function<void(const JotResult &)> onFinished
) {
    QPointer<JotClient> guard(this);
    (void)QtConcurrent::run([guard, method, params, onFinished = std::move(onFinished)]() mutable {
        JotResult res;
        if (guard) {
            res = guard->call(method, params);
        } else {
            res.error = QStringLiteral("引擎已关闭");
        }
        if (guard && onFinished) {
            QMetaObject::invokeMethod(
                guard,
                [res, cb = std::move(onFinished)]() { cb(res); },
                Qt::QueuedConnection
            );
        }
    });
}

ResourceBytes JotClient::readResourceBytes(const QString &resourceId) const {
    ResourceBytes out;
    if (!m_engine || resourceId.trimmed().isEmpty()) {
        return out;
    }
    const QByteArray idUtf8 = resourceId.trimmed().toUtf8();
    JotBytes raw{};
    char *rawErr = nullptr;
    const bool found = jot_engine_read_resource_bytes(m_engine, idUtf8.constData(), &raw, &rawErr);
    if (rawErr) {
        out.error = QString::fromUtf8(rawErr);
        jot_string_free(rawErr);
    }
    if (found) {
        out.found = true;
        if (raw.data && raw.len > 0) {
            out.data = QByteArray(reinterpret_cast<const char *>(raw.data), static_cast<qsizetype>(raw.len));
        }
        if (raw.mime) {
            out.mime = QString::fromUtf8(raw.mime);
        }
        if (raw.filename) {
            out.filename = QString::fromUtf8(raw.filename);
        }
        jot_bytes_free(&raw);
    }
    return out;
}

void JotClient::handleRawEvent(const char *eventJsonUtf8, void *userData) {
    if (!eventJsonUtf8 || !userData) {
        return;
    }
    auto *self = static_cast<JotClient *>(userData);
    const QByteArray copy(eventJsonUtf8);
    QMetaObject::invokeMethod(
        self,
        [self, copy]() { self->dispatchEventJson(copy); },
        Qt::QueuedConnection
    );
}

void JotClient::dispatchEventJson(const QByteArray &utf8) {
    const QJsonDocument doc = QJsonDocument::fromJson(utf8);
    if (!doc.isObject()) {
        return;
    }
    const QJsonObject obj = doc.object();
    const QString event = obj.value(QStringLiteral("event")).toString();
    const QJsonObject payload = obj.value(QStringLiteral("payload")).toObject();

    if (event == QStringLiteral("sync-progress")) {
        emit syncProgress(payload);
    } else if (event == QStringLiteral("clipper-note-created")) {
        emit clipperNoteCreated(payload);
    } else if (event == QStringLiteral("clipper-auth-requested")) {
        const QString tok = payload.value(QStringLiteral("auth_token")).toString();
        if (!tok.isEmpty()) emit clipperAuthRequested(tok);
    } else if (event == QStringLiteral("external-editor-updated")) {
        emit externalEditorUpdated(
            payload.value(QStringLiteral("note_id")).toString(),
            payload.value(QStringLiteral("body")).toString()
        );
    }
}
