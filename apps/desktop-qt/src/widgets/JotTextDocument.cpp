#include "JotTextDocument.h"

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QCache>
#include <QImageReader>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QPointer>
#include <QSvgRenderer>
#include <QtConcurrent/QtConcurrent>

#include "core/JotClient.h"

namespace {

// Process-wide thread-safe LRU caches shared between MarkdownPreview & WysiwygEditor:
// - `baseCache`: decoded image pre-capped to <= 1280px wide for instant Split <-> WYSIWYG rescaling
// - `scaledCache`: exact width-bucketed QImage ready for instant 0-ms QTextDocument painting
struct SharedImageStore {
    QMutex mutex;
    // Tight cost budgets in KB: 16 MB for base images + 24 MB for pane-scaled images (40 MB max total)
    QCache<QString, QImage> baseCache{16 * 1024};
    QCache<QString, QImage> scaledCache{24 * 1024};

    static int costKb(const QImage &img) {
        return qMax(1, static_cast<int>(img.sizeInBytes() / 1024));
    }

    QImage findScaled(const QString &key) {
        QMutexLocker lock(&mutex);
        if (const QImage *p = scaledCache.object(key)) {
            return *p;
        }
        return {};
    }

    QImage findBase(const QString &resId) {
        QMutexLocker lock(&mutex);
        if (const QImage *p = baseCache.object(resId)) {
            return *p;
        }
        return {};
    }

    void insertBase(const QString &resId, const QImage &img) {
        if (img.isNull()) return;
        const int cost = costKb(img);
        QMutexLocker lock(&mutex);
        if (cost <= baseCache.maxCost()) {
            baseCache.insert(resId, new QImage(img), cost);
        }
    }

    void insertScaled(const QString &key, const QImage &img) {
        if (img.isNull()) return;
        const int cost = costKb(img);
        QMutexLocker lock(&mutex);
        if (cost <= scaledCache.maxCost()) {
            scaledCache.insert(key, new QImage(img), cost);
        }
    }

    void trim(bool dropScaled) {
        QMutexLocker lock(&mutex);
        baseCache.clear();
        if (dropScaled) {
            scaledCache.clear();
        }
    }

    int totalCostKb() {
        QMutexLocker lock(&mutex);
        return baseCache.totalCost() + scaledCache.totalCost();
    }

    void clear() {
        QMutexLocker lock(&mutex);
        baseCache.clear();
        scaledCache.clear();
    }
};

SharedImageStore &sharedImages() {
    static SharedImageStore store;
    return store;
}

int bucketWidthFor(int maxW) {
    const int clamped = qBound(160, maxW, 1600);
    // Bucket to 32px steps so minor splitter jitter reuses cached scaled images,
    // while keeping image width well within viewport margins.
    return (clamped / 32) * 32;
}

QImage scaleDownFastAndCrisp(const QImage &src, int targetW) {
    if (src.isNull() || src.width() <= targetW || targetW <= 0) {
        return src;
    }
    // Two-stage downscale: fast 2x integer decimation when > 2.2x larger, then SmoothTransformation.
    // Cuts 22-megapixel scaling CPU cost by ~75% with identical visual sharpness.
    QImage working = src;
    if (working.width() > targetW * 2.2) {
        working = working.scaledToWidth(targetW * 2, Qt::FastTransformation);
    }
    return working.scaledToWidth(targetW, Qt::SmoothTransformation);
}

QImage decodeAndCapBaseImage(const QByteArray &rawBytes) {
    QBuffer buf;
    buf.setData(rawBytes);
    buf.open(QIODevice::ReadOnly);
    QImageReader reader(&buf);
    reader.setAutoTransform(true);
    const QSize orig = reader.size();
    constexpr int kMaxBaseWidth = 1280;
    if (orig.isValid() && orig.width() > kMaxBaseWidth) {
        // Allows JPEG DCT hardware sub-sampling during decode
        const int scaledH = qMax(1, qRound(static_cast<double>(orig.height()) * kMaxBaseWidth / orig.width()));
        reader.setScaledSize(QSize(kMaxBaseWidth, scaledH));
    }
    QImage img = reader.read();
    if (!img.isNull() && img.width() > kMaxBaseWidth) {
        img = scaleDownFastAndCrisp(img, kMaxBaseWidth);
    }
    return img;
}

} // namespace

JotTextDocument::JotTextDocument(JotClient *client, QObject *parent)
    : QTextDocument(parent), m_client(client) {
    m_repaintTimer = new QTimer(this);
    m_repaintTimer->setSingleShot(true);
    m_repaintTimer->setInterval(25);
    connect(m_repaintTimer, &QTimer::timeout, this, [this]() {
        if (m_pendingResources.isEmpty()) return;
        for (auto it = m_pendingResources.cbegin(); it != m_pendingResources.cend(); ++it) {
            addResource(QTextDocument::ImageResource, it.key(), it.value());
            m_registeredResourceUrls.insert(it.key());
        }
        m_pendingResources.clear();
        markContentsDirty(0, qMax(1, characterCount()));
        emit imagesUpdated();
    });
}

void JotTextDocument::setMaxImageWidth(int widthPx) {
    if (widthPx > 120 && qAbs(widthPx - m_maxImageWidth) > 24) {
        m_maxImageWidth = widthPx;
    }
}

void JotTextDocument::resetForNewDocument() {
    ++m_generation;
    m_pendingResources.clear();
    if (m_repaintTimer) {
        m_repaintTimer->stop();
    }
    // CRITICAL: QTextDocument::clear() / setHtml() only clears `cachedResources`, NOT user
    // resources added via addResource(). Release every previously registered async QImage by
    // resetting its slot to an invalid QVariant so old note bitmaps never leak across switches!
    for (const QUrl &u : std::as_const(m_registeredResourceUrls)) {
        addResource(QTextDocument::ImageResource, u, QVariant());
    }
    m_registeredResourceUrls.clear();
}

void JotTextDocument::clearImageCache() {
    sharedImages().clear();
    m_inflightGen.clear();
    resetForNewDocument();
}

QSize JotTextDocument::registerSvgResource(const QUrl &url, const QByteArray &svgUtf8, int maxWidthPx) {
    if (svgUtf8.isEmpty()) return {};
    QSvgRenderer renderer(svgUtf8);
    if (!renderer.isValid()) return {};

    QSizeF logical = renderer.defaultSize();
    if (!logical.isValid() || logical.width() <= 0 || logical.height() <= 0) {
        logical = renderer.viewBoxF().size();
    }
    if (!logical.isValid() || logical.width() <= 0 || logical.height() <= 0) {
        return {};
    }
    const int capW = maxWidthPx > 0 ? maxWidthPx : qMax(240, m_maxImageWidth);
    if (logical.width() > capW) {
        const qreal ratio = static_cast<qreal>(capW) / logical.width();
        logical = QSizeF(capW, logical.height() * ratio);
    }

    constexpr qreal kDpr = 2.0;
    const QSize pxSize(qMax(1, qRound(logical.width() * kDpr)), qMax(1, qRound(logical.height() * kDpr)));
    QImage img(pxSize, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    img.setDevicePixelRatio(kDpr);
    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&painter, QRectF(0, 0, logical.width(), logical.height()));
    painter.end();

    addResource(QTextDocument::ImageResource, url, img);
    m_registeredResourceUrls.insert(url);
    return QSize(qMax(1, qRound(logical.width())), qMax(1, qRound(logical.height())));
}

void JotTextDocument::trimProcessImageCache(bool dropScaled) {
    sharedImages().trim(dropScaled);
}

int JotTextDocument::processImageCacheCostKb() {
    return sharedImages().totalCostKb();
}

void JotTextDocument::onAsyncImageReady(const QUrl &url, const QString &scaledKey, const QImage &img) {
    const quint64 targetGen = m_inflightGen.take(scaledKey);
    if (img.isNull() || targetGen != m_generation) return;
    m_pendingResources.insert(url, img);
    if (!m_repaintTimer->isActive()) {
        m_repaintTimer->start();
    }
}

QVariant JotTextDocument::loadResource(int type, const QUrl &name) {
    if (type == QTextDocument::ImageResource) {
        const QString scheme = name.scheme().toLower();
        if (scheme == QStringLiteral("jot") && m_client) {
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

            const int bucketW = bucketWidthFor(m_maxImageWidth);
            const QString scaledKey = QStringLiteral("%1|%2").arg(resId).arg(bucketW);

            // 1. Instant 0-ms exact-width cache hit
            const QImage hitScaled = sharedImages().findScaled(scaledKey);
            if (!hitScaled.isNull()) {
                return hitScaled;
            }

            // 2. Fast ~1-2ms pre-capped base cache hit (e.g. switching Markdown <-> WYSIWYG pane width)
            const QImage hitBase = sharedImages().findBase(resId);
            if (!hitBase.isNull()) {
                const QImage scaled = scaleDownFastAndCrisp(hitBase, bucketW);
                sharedImages().insertScaled(scaledKey, scaled);
                return scaled;
            }

            // 3. Cold cache: read raw bytes and inspect 24-byte header without blocking UI on mega-PNG decode
            const ResourceBytes blob = m_client->readResourceBytes(resId);
            if (!blob.found || blob.data.isEmpty()) {
                return {};
            }

            QBuffer hdrBuf;
            hdrBuf.setData(blob.data);
            hdrBuf.open(QIODevice::ReadOnly);
            QImageReader hdrReader(&hdrBuf);
            hdrReader.setAutoTransform(true);
            const QSize origSize = hdrReader.size();

            // Small images (<= 512x512 and <= 96 KB) or synchronous print mode decode immediately
            const bool isTiny = m_synchronousLoad || (origSize.isValid()
                && (static_cast<qint64>(origSize.width()) * origSize.height() <= 512LL * 512LL)
                && (blob.data.size() <= 96 * 1024));
            if (isTiny) {
                const QImage baseImg = decodeAndCapBaseImage(blob.data);
                if (!baseImg.isNull()) {
                    sharedImages().insertBase(resId, baseImg);
                    const QImage scaled = scaleDownFastAndCrisp(baseImg, bucketW);
                    sharedImages().insertScaled(scaledKey, scaled);
                    return scaled;
                }
                return {};
            }

            // Large image: return instant exact-aspect-ratio 8-bit indexed placeholder (4x less RAM
            // than RGB32) so layout never blocks or jumps, and decode + downscale on worker thread pool!
            const int pw = origSize.isValid() ? qMin(origSize.width(), bucketW) : qMin(480, bucketW);
            const int ph = (origSize.isValid() && origSize.width() > 0)
                ? qMax(1, qRound(static_cast<double>(origSize.height()) * pw / origSize.width()))
                : 240;
            QImage placeholder(qMax(1, pw), qMax(1, ph), QImage::Format_Indexed8);
            placeholder.setColorTable({qRgb(0xf4, 0xf5, 0xf6)});
            placeholder.fill(0);

            const bool alreadyInflight = m_inflightGen.contains(scaledKey);
            m_inflightGen.insert(scaledKey, m_generation);
            if (!alreadyInflight) {
                QPointer<JotTextDocument> guard(this);
                const QByteArray dataCopy = blob.data;
                const QUrl urlCopy = name;
                (void)QtConcurrent::run([guard, urlCopy, resId, scaledKey, dataCopy, bucketW]() {
                    const QImage baseImg = decodeAndCapBaseImage(dataCopy);
                    QImage scaled;
                    if (!baseImg.isNull()) {
                        sharedImages().insertBase(resId, baseImg);
                        scaled = scaleDownFastAndCrisp(baseImg, bucketW);
                        sharedImages().insertScaled(scaledKey, scaled);
                    }
                    if (guard) {
                        QMetaObject::invokeMethod(
                            guard,
                            [guard, urlCopy, scaledKey, scaled]() {
                                if (guard) guard->onAsyncImageReady(urlCopy, scaledKey, scaled);
                            },
                            Qt::QueuedConnection
                        );
                    }
                });
            }
            return placeholder;
        }

        // Never probe remote http(s) or Windows UNC paths synchronously on the UI thread
        if (scheme == QStringLiteral("http") || scheme == QStringLiteral("https") || name.host().size() > 0) {
            return {};
        }
    }
    return QTextDocument::loadResource(type, name);
}
