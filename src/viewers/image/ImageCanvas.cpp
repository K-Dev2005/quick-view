#include "viewers/image/ImageCanvas.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QScrollBar>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace QuickView::Image {

ImageCanvas::ImageCanvas(QWidget* parent)
    : QAbstractScrollArea(parent) {
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    viewport()->setMouseTracking(true);
    viewport()->setAutoFillBackground(false);
    setFocusPolicy(Qt::StrongFocus);
}

void ImageCanvas::setImage(const QImage& image, bool resetView) {
    m_image = image;
    if (resetView) {
        m_zoomMode = ZoomMode::FitToWindow;
        horizontalScrollBar()->setValue(0);
        verticalScrollBar()->setValue(0);
    }
    if (m_cropMode) {
        resetCropRect();
    }
    updateFitZoomIfNeeded();
    updateScrollBars(!resetView);
    viewport()->update();
    emit zoomChanged(m_zoom, m_zoomMode);
}

void ImageCanvas::clearImage() {
    m_image = QImage();
    m_cropMode = false;
    m_cropRect = QRect();
    m_activeHandle = DragHandle::None;
    horizontalScrollBar()->setRange(0, 0);
    verticalScrollBar()->setRange(0, 0);
    viewport()->setCursor(Qt::ArrowCursor);
    viewport()->update();
}

void ImageCanvas::setZoom(double zoom) {
    const double clamped = std::clamp(zoom, kMinZoom, kMaxZoom);
    m_zoomMode = ZoomMode::Custom;
    if (std::abs(clamped - m_zoom) < 0.001) {
        emit zoomChanged(m_zoom, m_zoomMode);
        return;
    }

    // Preserve the image point currently at the viewport center.
    const QPointF viewCenter(viewport()->width() * 0.5, viewport()->height() * 0.5);
    const QPointF imgCenter = screenToImage(viewCenter);

    m_zoom = clamped;
    updateScrollBars(false);

    if (!m_image.isNull()) {
        const double contentW = std::max(static_cast<double>(viewport()->width()), m_image.width() * m_zoom + 2.0 * kMarginPx);
        const double contentH = std::max(static_cast<double>(viewport()->height()), m_image.height() * m_zoom + 2.0 * kMarginPx);
        const double imgLeft = (contentW - m_image.width() * m_zoom) * 0.5;
        const double imgTop = (contentH - m_image.height() * m_zoom) * 0.5;
        horizontalScrollBar()->setValue(static_cast<int>(std::round(imgLeft + imgCenter.x() * m_zoom - viewCenter.x())));
        verticalScrollBar()->setValue(static_cast<int>(std::round(imgTop + imgCenter.y() * m_zoom - viewCenter.y())));
    }

    viewport()->update();
    emit zoomChanged(m_zoom, m_zoomMode);
}

void ImageCanvas::setZoomMode(ZoomMode mode) {
    m_zoomMode = mode;
    updateFitZoomIfNeeded();
    updateScrollBars(false);
    viewport()->update();
    emit zoomChanged(m_zoom, m_zoomMode);
}

void ImageCanvas::setActualSize() {
    setZoom(1.0);
}

void ImageCanvas::zoomIn() {
    static constexpr double kSteps[] = {0.1, 0.15, 0.25, 0.33, 0.5, 0.67, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 4.0, 6.0, 8.0, 12.0, 16.0};
    for (double step : kSteps) {
        if (step > m_zoom + 0.005) {
            setZoom(step);
            return;
        }
    }
    setZoom(kMaxZoom);
}

void ImageCanvas::zoomOut() {
    static constexpr double kSteps[] = {16.0, 12.0, 8.0, 6.0, 4.0, 3.0, 2.0, 1.5, 1.25, 1.0, 0.75, 0.67, 0.5, 0.33, 0.25, 0.15, 0.1, 0.05};
    for (double step : kSteps) {
        if (step < m_zoom - 0.005) {
            setZoom(step);
            return;
        }
    }
    setZoom(kMinZoom);
}

void ImageCanvas::setCropMode(bool enabled) {
    if (m_cropMode == enabled) {
        return;
    }
    m_cropMode = enabled;
    m_activeHandle = DragHandle::None;
    if (m_cropMode && !m_image.isNull()) {
        resetCropRect();
    } else {
        m_cropRect = QRect();
        emit cropRectChanged(QRect());
    }
    viewport()->setCursor(m_cropMode ? Qt::CrossCursor : Qt::ArrowCursor);
    viewport()->update();
}

void ImageCanvas::resetCropRect() {
    if (m_image.isNull()) {
        m_cropRect = QRect();
    } else {
        // Default inset by ~8% on each side so the selection frame is immediately obvious,
        // or full image for tiny images.
        const int w = m_image.width();
        const int h = m_image.height();
        if (w >= 40 && h >= 40) {
            const int padX = w / 12;
            const int padY = h / 12;
            m_cropRect = QRect(padX, padY, w - 2 * padX, h - 2 * padY);
        } else {
            m_cropRect = m_image.rect();
        }
    }
    emit cropRectChanged(m_cropRect);
    viewport()->update();
}

void ImageCanvas::updateFitZoomIfNeeded() {
    if (m_image.isNull() || m_zoomMode != ZoomMode::FitToWindow) {
        return;
    }
    const double availW = std::max(64.0, viewport()->width() - 2.0 * kMarginPx);
    const double availH = std::max(64.0, viewport()->height() - 2.0 * kMarginPx);
    const double fitW = availW / m_image.width();
    const double fitH = availH / m_image.height();
    // Never upscale tiny images past 100% in FitToWindow mode.
    m_zoom = std::clamp(std::min({fitW, fitH, 1.0}), kMinZoom, kMaxZoom);
}

void ImageCanvas::updateScrollBars(bool preserveCenter) {
    if (m_image.isNull()) {
        horizontalScrollBar()->setRange(0, 0);
        verticalScrollBar()->setRange(0, 0);
        return;
    }

    const int viewW = viewport()->width();
    const int viewH = viewport()->height();
    const double contentW = m_image.width() * m_zoom + 2.0 * kMarginPx;
    const double contentH = m_image.height() * m_zoom + 2.0 * kMarginPx;

    const int maxH = std::max(0, static_cast<int>(std::ceil(contentW)) - viewW);
    const int maxV = std::max(0, static_cast<int>(std::ceil(contentH)) - viewH);

    const double oldFracX = horizontalScrollBar()->maximum() > 0
                                ? static_cast<double>(horizontalScrollBar()->value()) / horizontalScrollBar()->maximum()
                                : 0.5;
    const double oldFracY = verticalScrollBar()->maximum() > 0
                                ? static_cast<double>(verticalScrollBar()->value()) / verticalScrollBar()->maximum()
                                : 0.5;

    horizontalScrollBar()->setPageStep(viewW);
    horizontalScrollBar()->setSingleStep(32);
    horizontalScrollBar()->setRange(0, maxH);

    verticalScrollBar()->setPageStep(viewH);
    verticalScrollBar()->setSingleStep(32);
    verticalScrollBar()->setRange(0, maxV);

    if (preserveCenter) {
        horizontalScrollBar()->setValue(static_cast<int>(std::round(oldFracX * maxH)));
        verticalScrollBar()->setValue(static_cast<int>(std::round(oldFracY * maxV)));
    }
}

QRectF ImageCanvas::imageScreenRect() const {
    if (m_image.isNull()) {
        return {};
    }
    const double drawW = m_image.width() * m_zoom;
    const double drawH = m_image.height() * m_zoom;
    const double contentW = std::max(static_cast<double>(viewport()->width()), drawW + 2.0 * kMarginPx);
    const double contentH = std::max(static_cast<double>(viewport()->height()), drawH + 2.0 * kMarginPx);

    const double left = (contentW - drawW) * 0.5 - horizontalScrollBar()->value();
    const double top = (contentH - drawH) * 0.5 - verticalScrollBar()->value();
    return QRectF(left, top, drawW, drawH);
}

QPointF ImageCanvas::screenToImage(const QPointF& pos) const {
    const QRectF dst = imageScreenRect();
    if (dst.isEmpty() || m_zoom <= 0.0) {
        return {};
    }
    return QPointF((pos.x() - dst.left()) / m_zoom, (pos.y() - dst.top()) / m_zoom);
}

QRectF ImageCanvas::imageToScreen(const QRect& rect) const {
    const QRectF dst = imageScreenRect();
    return QRectF(
        dst.left() + rect.x() * m_zoom,
        dst.top() + rect.y() * m_zoom,
        rect.width() * m_zoom,
        rect.height() * m_zoom
    );
}

ImageCanvas::DragHandle ImageCanvas::hitTestCropHandle(const QPointF& pos) const {
    if (!m_cropMode || !m_cropRect.isValid()) {
        return DragHandle::NewCrop;
    }

    const QRectF r = imageToScreen(m_cropRect);
    const double rad = kHandleHitRadiusPx;

    auto nearPt = [pos, rad](double x, double y) {
        return std::abs(pos.x() - x) <= rad && std::abs(pos.y() - y) <= rad;
    };

    if (nearPt(r.left(), r.top())) return DragHandle::TopLeft;
    if (nearPt(r.right(), r.top())) return DragHandle::TopRight;
    if (nearPt(r.right(), r.bottom())) return DragHandle::BottomRight;
    if (nearPt(r.left(), r.bottom())) return DragHandle::BottomLeft;

    if (nearPt(r.center().x(), r.top())) return DragHandle::Top;
    if (nearPt(r.center().x(), r.bottom())) return DragHandle::Bottom;
    if (nearPt(r.left(), r.center().y())) return DragHandle::Left;
    if (nearPt(r.right(), r.center().y())) return DragHandle::Right;

    if (r.contains(pos)) {
        return DragHandle::MoveCrop;
    }
    return DragHandle::NewCrop;
}

Qt::CursorShape ImageCanvas::cursorForHandle(DragHandle handle) const {
    switch (handle) {
    case DragHandle::TopLeft:
    case DragHandle::BottomRight:
        return Qt::SizeFDiagCursor;
    case DragHandle::TopRight:
    case DragHandle::BottomLeft:
        return Qt::SizeBDiagCursor;
    case DragHandle::Top:
    case DragHandle::Bottom:
        return Qt::SizeVerCursor;
    case DragHandle::Left:
    case DragHandle::Right:
        return Qt::SizeHorCursor;
    case DragHandle::MoveCrop:
        return Qt::SizeAllCursor;
    case DragHandle::NewCrop:
        return Qt::CrossCursor;
    case DragHandle::Pan:
        return Qt::ClosedHandCursor;
    case DragHandle::None:
        return Qt::ArrowCursor;
    }
    return Qt::ArrowCursor;
}

void ImageCanvas::drawCheckerboard(QPainter& p, const QRectF& target) const {
    static const QPixmap tile = []() {
        QPixmap pm(16, 16);
        pm.fill(QColor(232, 234, 238));
        QPainter tp(&pm);
        tp.fillRect(0, 0, 8, 8, QColor(200, 204, 212));
        tp.fillRect(8, 8, 8, 8, QColor(200, 204, 212));
        return pm;
    }();
    p.drawTiledPixmap(target, tile);
}

void ImageCanvas::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(viewport());
    const bool isDark = palette().color(QPalette::Window).lightness() < 128;
    const QColor bgColor = isDark ? QColor(26, 28, 32) : QColor(228, 231, 236);
    const QColor shadowColor = isDark ? QColor(0, 0, 0, 120) : QColor(0, 0, 0, 38);
    const QColor borderColor = isDark ? QColor(65, 68, 76) : QColor(192, 198, 208);

    p.fillRect(viewport()->rect(), bgColor);

    if (m_image.isNull()) {
        return;
    }

    const QRectF dst = imageScreenRect();
    p.fillRect(dst.translated(0, 3), shadowColor);

    if (m_image.hasAlphaChannel()) {
        drawCheckerboard(p, dst);
    } else {
        p.fillRect(dst, Qt::white);
    }

    // Crisp pixel edges when magnified beyond 200%, smooth downscaling otherwise.
    p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom <= 2.0);
    p.drawImage(dst, m_image);

    p.setRenderHint(QPainter::SmoothPixmapTransform, false);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(borderColor, 1.0));
    p.drawRect(dst);

    if (m_cropMode && m_cropRect.isValid()) {
        const QRectF sel = imageToScreen(m_cropRect);
        const QColor dim(0, 0, 0, 140);

        // Dim outside selection using 4 crisp strips around sel within dst
        p.fillRect(QRectF(dst.left(), dst.top(), dst.width(), sel.top() - dst.top()), dim);
        p.fillRect(QRectF(dst.left(), sel.bottom(), dst.width(), dst.bottom() - sel.bottom()), dim);
        p.fillRect(QRectF(dst.left(), sel.top(), sel.left() - dst.left(), sel.height()), dim);
        p.fillRect(QRectF(sel.right(), sel.top(), dst.right() - sel.right(), sel.height()), dim);

        // Rule-of-thirds guides
        p.setPen(QPen(QColor(255, 255, 255, 110), 1.0));
        for (int k = 1; k <= 2; ++k) {
            const double gx = sel.left() + sel.width() * k / 3.0;
            const double gy = sel.top() + sel.height() * k / 3.0;
            p.drawLine(QPointF(gx, sel.top()), QPointF(gx, sel.bottom()));
            p.drawLine(QPointF(sel.left(), gy), QPointF(sel.right(), gy));
        }

        // Outer crop border
        p.setPen(QPen(Qt::white, 1.5));
        p.drawRect(sel);

        // 8 resize handles
        const double hs = 7.0;
        const QPointF handles[] = {
            sel.topLeft(), {sel.center().x(), sel.top()}, sel.topRight(),
            {sel.right(), sel.center().y()}, sel.bottomRight(),
            {sel.center().x(), sel.bottom()}, sel.bottomLeft(),
            {sel.left(), sel.center().y()}
        };
        p.setBrush(Qt::white);
        p.setPen(QPen(QColor(37, 99, 235), 1.5));
        for (const QPointF& hp : handles) {
            p.drawRect(QRectF(hp.x() - hs * 0.5, hp.y() - hs * 0.5, hs, hs));
        }

        // Live dimensions badge
        const QString dimText = QStringLiteral("%1 × %2 px").arg(m_cropRect.width()).arg(m_cropRect.height());
        const QFontMetrics fm(p.font());
        const QRect textRect = fm.boundingRect(dimText).adjusted(-7, -3, 7, 3);
        const double badgeX = std::clamp(sel.center().x() - textRect.width() * 0.5, 4.0,
                                         static_cast<double>(viewport()->width() - textRect.width() - 4));
        const double badgeY = (sel.top() > textRect.height() + 10)
                                  ? sel.top() - textRect.height() - 6
                                  : sel.top() + 8;
        const QRectF pill(badgeX, badgeY, textRect.width(), textRect.height());
        p.setBrush(QColor(20, 22, 26, 210));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(pill, 4, 4);
        p.setPen(Qt::white);
        p.drawText(pill, Qt::AlignCenter, dimText);
    }
}

void ImageCanvas::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    if (m_zoomMode == ZoomMode::FitToWindow) {
        const double prev = m_zoom;
        updateFitZoomIfNeeded();
        if (std::abs(m_zoom - prev) > 0.002) {
            emit zoomChanged(m_zoom, m_zoomMode);
        }
    }
    updateScrollBars(true);
}

void ImageCanvas::wheelEvent(QWheelEvent* event) {
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        const int delta = event->angleDelta().y();
        if (delta > 0) {
            setZoom(m_zoom * 1.15);
        } else if (delta < 0) {
            setZoom(m_zoom / 1.15);
        }
        event->accept();
        return;
    }
    QAbstractScrollArea::wheelEvent(event);
}

void ImageCanvas::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || m_image.isNull()) {
        QAbstractScrollArea::mousePressEvent(event);
        return;
    }

    m_dragStartPos = event->position();
    if (m_cropMode) {
        m_activeHandle = hitTestCropHandle(m_dragStartPos);
        m_dragStartCropRect = m_cropRect;
        m_dragAnchorImagePos = screenToImage(m_dragStartPos);
        if (m_activeHandle == DragHandle::NewCrop) {
            const int ix = std::clamp(static_cast<int>(std::round(m_dragAnchorImagePos.x())), 0, m_image.width());
            const int iy = std::clamp(static_cast<int>(std::round(m_dragAnchorImagePos.y())), 0, m_image.height());
            m_dragAnchorImagePos = QPointF(ix, iy);
        }
        viewport()->setCursor(cursorForHandle(m_activeHandle));
        event->accept();
        return;
    }

    if (horizontalScrollBar()->maximum() > 0 || verticalScrollBar()->maximum() > 0) {
        m_activeHandle = DragHandle::Pan;
        m_dragStartScroll = QPoint(horizontalScrollBar()->value(), verticalScrollBar()->value());
        viewport()->setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
}

void ImageCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (m_image.isNull()) {
        return;
    }

    if (m_activeHandle == DragHandle::None) {
        if (m_cropMode) {
            viewport()->setCursor(cursorForHandle(hitTestCropHandle(event->position())));
        } else if (horizontalScrollBar()->maximum() > 0 || verticalScrollBar()->maximum() > 0) {
            viewport()->setCursor(Qt::OpenHandCursor);
        } else {
            viewport()->setCursor(Qt::ArrowCursor);
        }
        return;
    }

    if (m_activeHandle == DragHandle::Pan) {
        const QPointF delta = event->position() - m_dragStartPos;
        horizontalScrollBar()->setValue(m_dragStartScroll.x() - static_cast<int>(std::round(delta.x())));
        verticalScrollBar()->setValue(m_dragStartScroll.y() - static_cast<int>(std::round(delta.y())));
        event->accept();
        return;
    }

    const QPointF imgPos = screenToImage(event->position());
    const int ix = std::clamp(static_cast<int>(std::round(imgPos.x())), 0, m_image.width());
    const int iy = std::clamp(static_cast<int>(std::round(imgPos.y())), 0, m_image.height());

    if (m_activeHandle == DragHandle::NewCrop) {
        const int x0 = static_cast<int>(std::round(m_dragAnchorImagePos.x()));
        const int y0 = static_cast<int>(std::round(m_dragAnchorImagePos.y()));
        const QRect r = QRect(QPoint(std::min(x0, ix), std::min(y0, iy)),
                              QPoint(std::max(x0, ix) - 1, std::max(y0, iy) - 1));
        if (r.width() >= 1 && r.height() >= 1) {
            m_cropRect = r.intersected(m_image.rect());
            emit cropRectChanged(m_cropRect);
            viewport()->update();
        }
        return;
    }

    if (m_activeHandle == DragHandle::MoveCrop) {
        const int dx = static_cast<int>(std::round(imgPos.x() - m_dragAnchorImagePos.x()));
        const int dy = static_cast<int>(std::round(imgPos.y() - m_dragAnchorImagePos.y()));
        QRect moved = m_dragStartCropRect.translated(dx, dy);
        if (moved.left() < 0) moved.moveLeft(0);
        if (moved.top() < 0) moved.moveTop(0);
        if (moved.right() >= m_image.width()) moved.moveRight(m_image.width() - 1);
        if (moved.bottom() >= m_image.height()) moved.moveBottom(m_image.height() - 1);
        m_cropRect = moved;
        emit cropRectChanged(m_cropRect);
        viewport()->update();
        return;
    }

    // Edge/corner resize
    int l = m_dragStartCropRect.left();
    int t = m_dragStartCropRect.top();
    int r = m_dragStartCropRect.right();
    int b = m_dragStartCropRect.bottom();

    switch (m_activeHandle) {
    case DragHandle::TopLeft:     l = std::min(ix, r); t = std::min(iy, b); break;
    case DragHandle::Top:         t = std::min(iy, b); break;
    case DragHandle::TopRight:    r = std::max(ix - 1, l); t = std::min(iy, b); break;
    case DragHandle::Right:       r = std::max(ix - 1, l); break;
    case DragHandle::BottomRight: r = std::max(ix - 1, l); b = std::max(iy - 1, t); break;
    case DragHandle::Bottom:      b = std::max(iy - 1, t); break;
    case DragHandle::BottomLeft:  l = std::min(ix, r); b = std::max(iy - 1, t); break;
    case DragHandle::Left:        l = std::min(ix, r); break;
    default: break;
    }

    m_cropRect = QRect(QPoint(l, t), QPoint(r, b)).intersected(m_image.rect());
    emit cropRectChanged(m_cropRect);
    viewport()->update();
}

void ImageCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_activeHandle != DragHandle::None) {
        m_activeHandle = DragHandle::None;
        if (m_cropMode) {
            viewport()->setCursor(cursorForHandle(hitTestCropHandle(event->position())));
        } else if (horizontalScrollBar()->maximum() > 0 || verticalScrollBar()->maximum() > 0) {
            viewport()->setCursor(Qt::OpenHandCursor);
        } else {
            viewport()->setCursor(Qt::ArrowCursor);
        }
        event->accept();
        return;
    }
    QAbstractScrollArea::mouseReleaseEvent(event);
}

} // namespace QuickView::Image
