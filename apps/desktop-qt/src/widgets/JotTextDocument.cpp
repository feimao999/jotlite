#include "JotTextDocument.h"

#include <QFileInfo>
#include <QUrl>

#include "core/JotClient.h"

JotTextDocument::JotTextDocument(JotClient *client, QObject *parent)
    : QTextDocument(parent), m_client(client), m_imageCache(64) {}

void JotTextDocument::setMaxImageWidth(int widthPx) {
    if (widthPx > 120 && qAbs(widthPx - m_maxImageWidth) > 24) {
        m_maxImageWidth = widthPx;
    }
}

void JotTextDocument::clearImageCache() {
    m_imageCache.clear();
}

QVariant JotTextDocument::loadResource(int type, const QUrl &name) {
    if (type == QTextDocument::ImageResource && name.scheme() == QStringLiteral("jot") && m_client) {
        QString resId = name.host();
        if (resId.isEmpty()) {
            resId = name.path();
            while (resId.startsWith(QLatin1Char('/'))) {
                resId.remove(0, 1);
            }
        }
        if (const int hash = resId.indexOf(QLatin1Char('#')); hash >= 0) {
            resId = resId.left(hash);
        }
        if (resId.isEmpty()) {
            return {};
        }

        if (auto *cached = m_imageCache.object(resId)) {
            if (cached->width() > m_maxImageWidth) {
                return cached->scaledToWidth(m_maxImageWidth, Qt::SmoothTransformation);
            }
            return *cached;
        }

        const ResourceBytes blob = m_client->readResourceBytes(resId);
        if (blob.found && !blob.data.isEmpty()) {
            QImage img;
            if (img.loadFromData(blob.data)) {
                auto *stored = new QImage(img);
                m_imageCache.insert(resId, stored);
                if (img.width() > m_maxImageWidth) {
                    return img.scaledToWidth(m_maxImageWidth, Qt::SmoothTransformation);
                }
                return img;
            }
        }
        return {};
    }
    return QTextDocument::loadResource(type, name);
}
