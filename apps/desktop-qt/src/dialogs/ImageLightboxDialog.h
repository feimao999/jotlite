#pragma once

#include <QDialog>
#include <QImage>
#include <QLabel>
#include <QScrollArea>

class JotClient;

class ImageLightboxDialog : public QDialog {
    Q_OBJECT
public:
    ImageLightboxDialog(
        JotClient *client,
        const QString &resourceId,
        const QImage &image,
        const QString &filename,
        QWidget *parent = nullptr
    );

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void applyZoom(double factor);
    void fitToWindow();
    void updatePixmap();

    JotClient *m_client = nullptr;
    QString m_resourceId;
    QString m_filename;
    QImage m_image;
    double m_zoom = 1.0;
    bool m_fitMode = true;
    bool m_dragging = false;
    QPoint m_dragStart;
    QPoint m_scrollStart;

    QScrollArea *m_scroll = nullptr;
    QLabel *m_imgLabel = nullptr;
    QLabel *m_zoomLabel = nullptr;
};
