#include "ImageLightboxDialog.h"

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "core/I18n.h"
#include "core/JotClient.h"

ImageLightboxDialog::ImageLightboxDialog(
    JotClient *client,
    const QString &resourceId,
    const QImage &image,
    const QString &filename,
    QWidget *parent
)
    : QDialog(parent),
      m_client(client),
      m_resourceId(resourceId),
      m_filename(filename.isEmpty() ? resourceId : filename),
      m_image(image) {
    setWindowTitle(QStringLiteral("%1 (%2 × %3)").arg(m_filename).arg(image.width()).arg(image.height()));
    resize(920, 680);
    setModal(false);
    setAttribute(Qt::WA_DeleteOnClose, true);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Top control bar
    auto *bar = new QWidget(this);
    bar->setStyleSheet(QStringLiteral(
        "QWidget { background: #1e2228; color: #e5e7eb; }"
        "QPushButton { background: #2d333d; color: #e5e7eb; border: 1px solid #444c56; border-radius: 4px; padding: 4px 10px; font-size: 12px; }"
        "QPushButton:hover { background: #3b4250; }"
    ));
    auto *bl = new QHBoxLayout(bar);
    bl->setContentsMargins(12, 8, 12, 8);
    bl->setSpacing(8);

    auto *titleLbl = new QLabel(QStringLiteral("%1  ·  %2 × %3").arg(m_filename).arg(image.width()).arg(image.height()), bar);
    titleLbl->setStyleSheet(QStringLiteral("font-weight: 600; font-size: 12px;"));
    bl->addWidget(titleLbl, 1);

    auto *zoomOutBtn = new QPushButton(QStringLiteral("−"), bar);
    zoomOutBtn->setFixedWidth(30);
    connect(zoomOutBtn, &QPushButton::clicked, this, [this]() { applyZoom(m_zoom / 1.25); });

    m_zoomLabel = new QLabel(QStringLiteral("100%"), bar);
    m_zoomLabel->setMinimumWidth(46);
    m_zoomLabel->setAlignment(Qt::AlignCenter);

    auto *zoomInBtn = new QPushButton(QStringLiteral("+"), bar);
    zoomInBtn->setFixedWidth(30);
    connect(zoomInBtn, &QPushButton::clicked, this, [this]() { applyZoom(m_zoom * 1.25); });

    auto *fitBtn = new QPushButton(L("适应窗口", "Fit"), bar);
    connect(fitBtn, &QPushButton::clicked, this, [this]() { fitToWindow(); });

    auto *actualBtn = new QPushButton(QStringLiteral("100%"), bar);
    connect(actualBtn, &QPushButton::clicked, this, [this]() { applyZoom(1.0); });

    auto *copyBtn = new QPushButton(L("复制图片", "Copy"), bar);
    connect(copyBtn, &QPushButton::clicked, this, [this]() {
        if (!m_image.isNull()) {
            QApplication::clipboard()->setImage(m_image);
        }
    });

    auto *saveBtn = new QPushButton(L("另存为…", "Save As…"), bar);
    connect(saveBtn, &QPushButton::clicked, this, [this]() {
        const QString outPath = QFileDialog::getSaveFileName(this, L("图片另存为", "Save Image As"), m_filename);
        if (outPath.isEmpty()) return;
        if (m_client && m_client->isOpen() && !m_resourceId.isEmpty()) {
            const JotResult sr = m_client->call(QStringLiteral("save_resource_as"), {
                {QStringLiteral("id"), m_resourceId},
                {QStringLiteral("dest_path"), outPath},
            });
            if (!sr.ok) {
                QMessageBox::warning(this, L("保存失败", "Save failed"), sr.error);
            }
        } else if (!m_image.save(outPath)) {
            QMessageBox::warning(this, L("保存失败", "Save failed"), L("无法保存图片文件", "Could not save image"));
        }
    });

    bl->addWidget(zoomOutBtn);
    bl->addWidget(m_zoomLabel);
    bl->addWidget(zoomInBtn);
    bl->addWidget(fitBtn);
    bl->addWidget(actualBtn);
    bl->addSpacing(8);
    bl->addWidget(copyBtn);
    bl->addWidget(saveBtn);
    root->addWidget(bar);

    // Canvas area
    m_scroll = new QScrollArea(this);
    m_scroll->setAlignment(Qt::AlignCenter);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setStyleSheet(QStringLiteral("QScrollArea { background: #14171c; }"));
    m_scroll->viewport()->installEventFilter(this);

    m_imgLabel = new QLabel(m_scroll);
    m_imgLabel->setAlignment(Qt::AlignCenter);
    m_imgLabel->setStyleSheet(QStringLiteral("background: transparent;"));
    m_imgLabel->installEventFilter(this);
    m_scroll->setWidget(m_imgLabel);
    root->addWidget(m_scroll, 1);

    fitToWindow();
}

void ImageLightboxDialog::applyZoom(double factor) {
    m_fitMode = false;
    m_zoom = qBound(0.1, factor, 8.0);
    updatePixmap();
}

void ImageLightboxDialog::fitToWindow() {
    m_fitMode = true;
    if (m_image.isNull() || !m_scroll) return;
    const QSize avail = m_scroll->viewport()->size() - QSize(24, 24);
    if (avail.width() > 20 && avail.height() > 20) {
        const double sx = static_cast<double>(avail.width()) / qMax(1, m_image.width());
        const double sy = static_cast<double>(avail.height()) / qMax(1, m_image.height());
        m_zoom = qMin(1.0, qMin(sx, sy));
    } else {
        m_zoom = 1.0;
    }
    updatePixmap();
}

void ImageLightboxDialog::updatePixmap() {
    if (m_image.isNull() || !m_imgLabel) return;
    const int tw = qMax(1, qRound(m_image.width() * m_zoom));
    const int th = qMax(1, qRound(m_image.height() * m_zoom));
    const QPixmap pm = QPixmap::fromImage(
        m_image.scaled(tw, th, Qt::KeepAspectRatio, Qt::SmoothTransformation)
    );
    m_imgLabel->setPixmap(pm);
    m_imgLabel->resize(pm.size());
    if (m_zoomLabel) {
        m_zoomLabel->setText(QStringLiteral("%1%").arg(qRound(m_zoom * 100.0)));
    }
}

void ImageLightboxDialog::resizeEvent(QResizeEvent *event) {
    QDialog::resizeEvent(event);
    if (m_fitMode) {
        fitToWindow();
    }
}

bool ImageLightboxDialog::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_scroll->viewport() || watched == m_imgLabel) {
        if (event->type() == QEvent::Wheel) {
            auto *we = static_cast<QWheelEvent *>(event);
            const int dy = we->angleDelta().y();
            if (dy != 0) {
                applyZoom(dy > 0 ? (m_zoom * 1.15) : (m_zoom / 1.15));
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                m_dragging = true;
                m_dragStart = me->globalPosition().toPoint();
                m_scrollStart = QPoint(m_scroll->horizontalScrollBar()->value(), m_scroll->verticalScrollBar()->value());
                m_scroll->viewport()->setCursor(Qt::ClosedHandCursor);
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && m_dragging) {
            auto *me = static_cast<QMouseEvent *>(event);
            const QPoint delta = me->globalPosition().toPoint() - m_dragStart;
            m_scroll->horizontalScrollBar()->setValue(m_scrollStart.x() - delta.x());
            m_scroll->verticalScrollBar()->setValue(m_scrollStart.y() - delta.y());
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease && m_dragging) {
            m_dragging = false;
            m_scroll->viewport()->setCursor(Qt::ArrowCursor);
            return true;
        } else if (event->type() == QEvent::MouseButtonDblClick) {
            if (m_fitMode) {
                applyZoom(1.0);
            } else {
                fitToWindow();
            }
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}
