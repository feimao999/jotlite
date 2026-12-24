#pragma once

#include <QCache>
#include <QImage>
#include <QTextDocument>

class JotClient;

class JotTextDocument : public QTextDocument {
    Q_OBJECT
public:
    explicit JotTextDocument(JotClient *client, QObject *parent = nullptr);

    void setClient(JotClient *client) { m_client = client; }
    void setMaxImageWidth(int widthPx);
    void clearImageCache();

protected:
    QVariant loadResource(int type, const QUrl &name) override;

private:
    JotClient *m_client = nullptr;
    int m_maxImageWidth = 720;
    QCache<QString, QImage> m_imageCache;
};
