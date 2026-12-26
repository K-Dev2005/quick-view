#pragma once

#include "viewers/IViewer.h"
#include "viewers/image/ImageCanvas.h"

#include <QImage>
#include <QUndoStack>
#include <atomic>
#include <cstdint>
#include <memory>

class QLabel;
class QStackedWidget;
class QToolButton;

namespace QuickView::Image {

class ImageViewer final : public IViewer {
    Q_OBJECT

public:
    explicit ImageViewer(QWidget* parent = nullptr);
    ~ImageViewer() override;

    [[nodiscard]] QString viewerId() const override { return QStringLiteral("image"); }
    [[nodiscard]] QString displayName() const override { return QStringLiteral("Image"); }
    [[nodiscard]] QStringList supportedExtensions() const override {
        return {QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"),
                QStringLiteral("webp"), QStringLiteral("bmp"), QStringLiteral("tif"),
                QStringLiteral("tiff")};
    }

    [[nodiscard]] LoadResult openFile(const QString& filePath) override;
    void closeFile() override;
    [[nodiscard]] QString currentFilePath() const override { return m_currentFilePath; }

    [[nodiscard]] bool isReadOnly() const override { return m_image.isNull(); }
    [[nodiscard]] bool isModified() const override { return !m_undoStack.isClean(); }
    [[nodiscard]] bool saveFile() override;
    [[nodiscard]] bool saveFileAs(const QString& destinationPath) override;
    [[nodiscard]] QString saveFileFilter() const override;
    [[nodiscard]] QString lastError() const override { return m_lastError; }

    [[nodiscard]] QUndoStack* undoStack() const override { return const_cast<QUndoStack*>(&m_undoStack); }
    [[nodiscard]] QWidget* toolbarWidget() override { return m_toolbar; }
    bool handleEscape() override;

    // Helpers for editing & automated tests
    [[nodiscard]] QImage currentImage() const { return m_image; }
    [[nodiscard]] QSize imageSize() const { return m_image.size(); }
    [[nodiscard]] bool isLoaded() const { return !m_image.isNull(); }
    void rotateLeft();
    void rotateRight();
    void applyCropRect(const QRect& rect);
    void applyResize(const QSize& newSize);
    bool exportImageTo(const QString& destinationPath, const QByteArray& format, int quality, QString* errorOut = nullptr) const;

    [[nodiscard]] static QByteArray formatForExtension(const QString& extension);
    [[nodiscard]] static bool saveImageAtomically(
        const QImage& image,
        const QString& destinationPath,
        const QByteArray& format,
        int quality,
        QString* errorOut
    );

private slots:
    void toggleCropMode();
    void applyCurrentCrop();
    void openResizeDialog();
    void openConvertDialog();

private:
    void buildToolbar();
    void buildCropBar();
    void buildUi();
    void applyImageState(const QImage& image, bool resetView);
    void updateStatusMessage();
    void updateZoomLabel(double zoom, ZoomMode mode);
    void updateActionStates();
    void showErrorState(const QString& title, const QString& message);
    void onImageLoaded(uint64_t generation, const QString& filePath, const QImage& image,
                       const QString& formatName, const QString& errorMessage);

    QString m_currentFilePath;
    QString m_detectedFormat;
    QString m_lastError;
    QImage m_image;
    QUndoStack m_undoStack;
    std::shared_ptr<std::atomic<uint64_t>> m_loadGeneration;

    QWidget* m_toolbar = nullptr;
    QToolButton* m_zoomOutBtn = nullptr;
    QLabel* m_zoomLabel = nullptr;
    QToolButton* m_zoomInBtn = nullptr;
    QToolButton* m_fitBtn = nullptr;
    QToolButton* m_actualSizeBtn = nullptr;
    QToolButton* m_rotateLeftBtn = nullptr;
    QToolButton* m_rotateRightBtn = nullptr;
    QToolButton* m_cropBtn = nullptr;
    QToolButton* m_resizeBtn = nullptr;
    QToolButton* m_convertBtn = nullptr;

    QWidget* m_cropBar = nullptr;
    QLabel* m_cropInfoLabel = nullptr;
    QToolButton* m_cropApplyBtn = nullptr;

    QStackedWidget* m_contentStack = nullptr;
    ImageCanvas* m_canvas = nullptr;
    QWidget* m_messagePage = nullptr;
    QLabel* m_messageTitle = nullptr;
    QLabel* m_messageBody = nullptr;
};

} // namespace QuickView::Image
