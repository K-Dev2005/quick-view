#pragma once

#include <QAbstractScrollArea>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QRectF>

namespace QuickView::Image {

enum class ZoomMode {
    FitToWindow,
    Custom
};

class ImageCanvas final : public QAbstractScrollArea {
    Q_OBJECT

public:
    explicit ImageCanvas(QWidget* parent = nullptr);
    ~ImageCanvas() override = default;

    void setImage(const QImage& image, bool resetView = true);
    void clearImage();

    [[nodiscard]] const QImage& image() const { return m_image; }
    [[nodiscard]] double zoom() const { return m_zoom; }
    [[nodiscard]] ZoomMode zoomMode() const { return m_zoomMode; }

    void setZoom(double zoom);
    void setZoomMode(ZoomMode mode);
    void setActualSize();
    void zoomIn();
    void zoomOut();

    void setCropMode(bool enabled);
    [[nodiscard]] bool isCropMode() const { return m_cropMode; }
    [[nodiscard]] QRect cropRect() const { return m_cropRect; }
    void resetCropRect();

signals:
    void zoomChanged(double zoom, ZoomMode mode);
    void cropRectChanged(const QRect& rect);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    enum class DragHandle {
        None,
        Pan,
        MoveCrop,
        NewCrop,
        TopLeft,
        Top,
        TopRight,
        Right,
        BottomRight,
        Bottom,
        BottomLeft,
        Left
    };

    void updateFitZoomIfNeeded();
    void updateScrollBars(bool preserveCenter = false);
    QRectF imageScreenRect() const;
    QPointF screenToImage(const QPointF& pos) const;
    QRectF imageToScreen(const QRect& rect) const;
    DragHandle hitTestCropHandle(const QPointF& pos) const;
    Qt::CursorShape cursorForHandle(DragHandle handle) const;
    void drawCheckerboard(QPainter& p, const QRectF& target) const;

    static constexpr double kMinZoom = 0.05;
    static constexpr double kMaxZoom = 16.0;
    static constexpr double kMarginPx = 24.0;
    static constexpr double kHandleHitRadiusPx = 9.0;

    QImage m_image;
    double m_zoom = 1.0;
    ZoomMode m_zoomMode = ZoomMode::FitToWindow;

    bool m_cropMode = false;
    QRect m_cropRect; // In image pixel coordinates

    DragHandle m_activeHandle = DragHandle::None;
    QPointF m_dragStartPos;
    QPoint m_dragStartScroll;
    QRect m_dragStartCropRect;
    QPointF m_dragAnchorImagePos;
};

} // namespace QuickView::Image
