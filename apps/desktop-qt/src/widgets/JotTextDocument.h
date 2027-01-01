#pragma once

#include <QHash>
#include <QImage>
#include <QSet>
#include <QTextDocument>
#include <QTimer>
#include <QUrl>

class JotClient;

class JotTextDocument : public QTextDocument {
    Q_OBJECT
public:
    explicit JotTextDocument(JotClient *client, QObject *parent = nullptr);

    void setClient(JotClient *client) { m_client = client; }
    void setMaxImageWidth(int widthPx);
    int maxImageWidth() const { return m_maxImageWidth; }
    void setSynchronousImageLoad(bool sync) { m_synchronousLoad = sync; }
    void resetForNewDocument();
    void clearImageCache();
    QSize registerSvgResource(const QUrl &url, const QByteArray &svgUtf8, int maxWidthPx = 0);

    static void trimProcessImageCache(bool dropScaled = false);
    static int processImageCacheCostKb();

signals:
    void imagesUpdated();

protected:
    QVariant loadResource(int type, const QUrl &name) override;

private:
    void onAsyncImageReady(const QUrl &url, const QString &scaledKey, const QImage &img);

    JotClient *m_client = nullptr;
    int m_maxImageWidth = 720;
    bool m_synchronousLoad = false;
    quint64 m_generation = 0;
    QHash<QString, quint64> m_inflightGen;
    QHash<QUrl, QImage> m_pendingResources;
    QSet<QUrl> m_registeredResourceUrls;
    QTimer *m_repaintTimer = nullptr;
};
