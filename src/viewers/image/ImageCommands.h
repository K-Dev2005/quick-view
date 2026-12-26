#pragma once

#include <QImage>
#include <QRect>
#include <QSize>
#include <QTransform>
#include <QUndoCommand>
#include <functional>

namespace QuickView::Image {

using ApplyImageFn = std::function<void(const QImage&, bool resetView)>;
using ReadImageFn = std::function<QImage()>;

/**
 * Lossless 90-degree rotation command (stores no pixel copies).
 */
class RotateImageCommand final : public QUndoCommand {
public:
    RotateImageCommand(
        int angleDegrees,
        ReadImageFn getImage,
        ApplyImageFn applyImage,
        QUndoCommand* parent = nullptr
    )
        : QUndoCommand(angleDegrees > 0 ? QObject::tr("Rotate Right") : QObject::tr("Rotate Left"), parent)
        , m_angleDegrees(angleDegrees)
        , m_getImage(std::move(getImage))
        , m_applyImage(std::move(applyImage)) {}

    void redo() override { applyRotation(m_angleDegrees); }
    void undo() override { applyRotation(-m_angleDegrees); }

private:
    void applyRotation(int degrees) const {
        const QImage current = m_getImage();
        if (current.isNull()) {
            return;
        }
        QTransform transform;
        transform.rotate(degrees);
        const QImage rotated = current.transformed(transform, Qt::FastTransformation);
        m_applyImage(rotated, false);
    }

    int m_angleDegrees = 90;
    ReadImageFn m_getImage;
    ApplyImageFn m_applyImage;
};

/**
 * Crop command storing only the pre-crop image + crop rectangle.
 */
class CropImageCommand final : public QUndoCommand {
public:
    CropImageCommand(
        QImage beforeImage,
        QRect cropRect,
        ApplyImageFn applyImage,
        QUndoCommand* parent = nullptr
    )
        : QUndoCommand(QObject::tr("Crop"), parent)
        , m_before(std::move(beforeImage))
        , m_cropRect(cropRect)
        , m_applyImage(std::move(applyImage)) {}

    void redo() override {
        if (!m_before.isNull() && m_cropRect.isValid()) {
            m_applyImage(m_before.copy(m_cropRect), true);
        }
    }

    void undo() override {
        if (!m_before.isNull()) {
            m_applyImage(m_before, true);
        }
    }

private:
    QImage m_before;
    QRect m_cropRect;
    ApplyImageFn m_applyImage;
};

/**
 * Resize command storing the pre-resize image + target dimensions.
 */
class ResizeImageCommand final : public QUndoCommand {
public:
    ResizeImageCommand(
        QImage beforeImage,
        QSize newSize,
        ApplyImageFn applyImage,
        QUndoCommand* parent = nullptr
    )
        : QUndoCommand(QObject::tr("Resize"), parent)
        , m_before(std::move(beforeImage))
        , m_newSize(newSize)
        , m_applyImage(std::move(applyImage)) {}

    void redo() override {
        if (!m_before.isNull() && m_newSize.isValid()) {
            m_applyImage(
                m_before.scaled(m_newSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation),
                true
            );
        }
    }

    void undo() override {
        if (!m_before.isNull()) {
            m_applyImage(m_before, true);
        }
    }

private:
    QImage m_before;
    QSize m_newSize;
    ApplyImageFn m_applyImage;
};

} // namespace QuickView::Image
