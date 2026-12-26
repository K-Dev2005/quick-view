#include "viewers/image/ImageViewer.h"

#include "viewers/image/ImageCommands.h"
#include "viewers/image/ImageDialogs.h"

#include <QColor>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImageReader>
#include <QImageWriter>
#include <QKeySequence>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QMetaObject>
#include <QPainter>
#include <QPointer>
#include <QSaveFile>
#include <QShortcut>
#include <QStackedWidget>
#include <QThreadPool>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

namespace QuickView::Image {

ImageViewer::ImageViewer(QWidget* parent)
    : IViewer(parent)
    , m_loadGeneration(std::make_shared<std::atomic<uint64_t>>(0)) {
    m_undoStack.setUndoLimit(15);
    connect(&m_undoStack, &QUndoStack::cleanChanged, this, [this](bool clean) {
        emit modificationChanged(!clean);
    });

    buildToolbar();
    buildUi();
    updateActionStates();

    auto* zoomInSc = new QShortcut(QKeySequence::ZoomIn, this);
    connect(zoomInSc, &QShortcut::activated, m_canvas, &ImageCanvas::zoomIn);

    auto* zoomOutSc = new QShortcut(QKeySequence::ZoomOut, this);
    connect(zoomOutSc, &QShortcut::activated, m_canvas, &ImageCanvas::zoomOut);

    auto* fitSc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_0), this);
    connect(fitSc, &QShortcut::activated, m_canvas, [this]() { m_canvas->setZoomMode(ZoomMode::FitToWindow); });

    auto* actualSc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_1), this);
    connect(actualSc, &QShortcut::activated, m_canvas, &ImageCanvas::setActualSize);

    auto* rotLeftSc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_L), this);
    connect(rotLeftSc, &QShortcut::activated, this, &ImageViewer::rotateLeft);

    auto* rotRightSc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_R), this);
    connect(rotRightSc, &QShortcut::activated, this, &ImageViewer::rotateRight);

    auto* enterSc = new QShortcut(QKeySequence(Qt::Key_Return), this);
    connect(enterSc, &QShortcut::activated, this, [this]() {
        if (m_canvas->isCropMode()) {
            applyCurrentCrop();
        }
    });
}

ImageViewer::~ImageViewer() {
    closeFile();
    if (m_toolbar && !m_toolbar->parent()) {
        delete m_toolbar;
        m_toolbar = nullptr;
    }
}

void ImageViewer::buildToolbar() {
    m_toolbar = new QWidget(this);
    auto* layout = new QHBoxLayout(m_toolbar);
    layout->setContentsMargins(6, 0, 6, 0);
    layout->setSpacing(4);

    m_zoomOutBtn = new QToolButton(m_toolbar);
    m_zoomOutBtn->setText(QStringLiteral("−"));
    m_zoomOutBtn->setToolTip(tr("Zoom out (Ctrl+-)"));
    connect(m_zoomOutBtn, &QToolButton::clicked, this, [this]() { m_canvas->zoomOut(); });
    layout->addWidget(m_zoomOutBtn);

    m_zoomLabel = new QLabel(tr("100%"), m_toolbar);
    m_zoomLabel->setMinimumWidth(46);
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_zoomLabel);

    m_zoomInBtn = new QToolButton(m_toolbar);
    m_zoomInBtn->setText(QStringLiteral("+"));
    m_zoomInBtn->setToolTip(tr("Zoom in (Ctrl++)"));
    connect(m_zoomInBtn, &QToolButton::clicked, this, [this]() { m_canvas->zoomIn(); });
    layout->addWidget(m_zoomInBtn);

    m_fitBtn = new QToolButton(m_toolbar);
    m_fitBtn->setText(tr("Fit"));
    m_fitBtn->setCheckable(true);
    m_fitBtn->setChecked(true);
    m_fitBtn->setToolTip(tr("Fit image to window (Ctrl+0)"));
    connect(m_fitBtn, &QToolButton::clicked, this, [this]() { m_canvas->setZoomMode(ZoomMode::FitToWindow); });
    layout->addWidget(m_fitBtn);

    m_actualSizeBtn = new QToolButton(m_toolbar);
    m_actualSizeBtn->setText(tr("1:1"));
    m_actualSizeBtn->setCheckable(true);
    m_actualSizeBtn->setToolTip(tr("Actual size 100% (Ctrl+1)"));
    connect(m_actualSizeBtn, &QToolButton::clicked, this, [this]() { m_canvas->setActualSize(); });
    layout->addWidget(m_actualSizeBtn);

    auto* sep = new QFrame(m_toolbar);
    sep->setFrameShape(QFrame::VLine);
    sep->setFrameShadow(QFrame::Sunken);
    layout->addWidget(sep);

    m_rotateLeftBtn = new QToolButton(m_toolbar);
    m_rotateLeftBtn->setText(tr("↺ Left"));
    m_rotateLeftBtn->setToolTip(tr("Rotate 90° left (Ctrl+L)"));
    connect(m_rotateLeftBtn, &QToolButton::clicked, this, &ImageViewer::rotateLeft);
    layout->addWidget(m_rotateLeftBtn);

    m_rotateRightBtn = new QToolButton(m_toolbar);
    m_rotateRightBtn->setText(tr("↻ Right"));
    m_rotateRightBtn->setToolTip(tr("Rotate 90° right (Ctrl+R)"));
    connect(m_rotateRightBtn, &QToolButton::clicked, this, &ImageViewer::rotateRight);
    layout->addWidget(m_rotateRightBtn);

    m_cropBtn = new QToolButton(m_toolbar);
    m_cropBtn->setText(tr("Crop"));
    m_cropBtn->setCheckable(true);
    m_cropBtn->setToolTip(tr("Crop image"));
    connect(m_cropBtn, &QToolButton::clicked, this, &ImageViewer::toggleCropMode);
    layout->addWidget(m_cropBtn);

    m_resizeBtn = new QToolButton(m_toolbar);
    m_resizeBtn->setText(tr("Resize…"));
    m_resizeBtn->setToolTip(tr("Resize image dimensions"));
    connect(m_resizeBtn, &QToolButton::clicked, this, &ImageViewer::openResizeDialog);
    layout->addWidget(m_resizeBtn);

    m_convertBtn = new QToolButton(m_toolbar);
    m_convertBtn->setText(tr("Convert…"));
    m_convertBtn->setToolTip(tr("Export copy to another format (PNG, JPG, WebP, BMP, TIFF)"));
    connect(m_convertBtn, &QToolButton::clicked, this, &ImageViewer::openConvertDialog);
    layout->addWidget(m_convertBtn);
}

void ImageViewer::buildCropBar() {
    m_cropBar = new QWidget(this);
    m_cropBar->setVisible(false);

    auto* layout = new QHBoxLayout(m_cropBar);
    layout->setContentsMargins(10, 6, 10, 6);
    layout->setSpacing(8);

    m_cropInfoLabel = new QLabel(tr("Drag on the image to adjust crop region"), m_cropBar);
    layout->addWidget(m_cropInfoLabel);
    layout->addStretch(1);

    auto* resetBtn = new QToolButton(m_cropBar);
    resetBtn->setText(tr("Reset"));
    connect(resetBtn, &QToolButton::clicked, this, [this]() { m_canvas->resetCropRect(); });
    layout->addWidget(resetBtn);

    m_cropApplyBtn = new QToolButton(m_cropBar);
    m_cropApplyBtn->setText(tr("Apply Crop"));
    m_cropApplyBtn->setToolTip(tr("Apply crop (Enter)"));
    connect(m_cropApplyBtn, &QToolButton::clicked, this, &ImageViewer::applyCurrentCrop);
    layout->addWidget(m_cropApplyBtn);

    auto* cancelBtn = new QToolButton(m_cropBar);
    cancelBtn->setText(tr("Cancel"));
    cancelBtn->setToolTip(tr("Cancel crop (Esc)"));
    connect(cancelBtn, &QToolButton::clicked, this, [this]() {
        m_canvas->setCropMode(false);
        m_cropBtn->setChecked(false);
        m_cropBar->setVisible(false);
    });
    layout->addWidget(cancelBtn);
}

void ImageViewer::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    buildCropBar();
    root->addWidget(m_cropBar);

    m_contentStack = new QStackedWidget(this);
    root->addWidget(m_contentStack, 1);

    m_canvas = new ImageCanvas(m_contentStack);
    connect(m_canvas, &ImageCanvas::zoomChanged, this, &ImageViewer::updateZoomLabel);
    connect(m_canvas, &ImageCanvas::cropRectChanged, this, [this](const QRect& rect) {
        if (rect.isValid()) {
            m_cropInfoLabel->setText(tr("Crop selection: %1 × %2 px").arg(rect.width()).arg(rect.height()));
            m_cropApplyBtn->setEnabled(true);
        } else {
            m_cropInfoLabel->setText(tr("Drag on the image to select a crop region"));
            m_cropApplyBtn->setEnabled(false);
        }
    });
    m_contentStack->addWidget(m_canvas);

    m_messagePage = new QWidget(m_contentStack);
    auto* msgOuter = new QVBoxLayout(m_messagePage);
    msgOuter->addStretch(1);
    auto* card = new QFrame(m_messagePage);
    card->setObjectName(QStringLiteral("statusCard"));
    card->setMaximumWidth(520);
    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(28, 28, 28, 28);
    cardLayout->setSpacing(10);
    m_messageTitle = new QLabel(card);
    m_messageTitle->setObjectName(QStringLiteral("statusTitle"));
    m_messageTitle->setWordWrap(true);
    m_messageBody = new QLabel(card);
    m_messageBody->setObjectName(QStringLiteral("statusMessage"));
    m_messageBody->setWordWrap(true);
    cardLayout->addWidget(m_messageTitle);
    cardLayout->addWidget(m_messageBody);
    auto* row = new QHBoxLayout();
    row->addStretch(1);
    row->addWidget(card, 1);
    row->addStretch(1);
    msgOuter->addLayout(row);
    msgOuter->addStretch(1);
    m_contentStack->addWidget(m_messagePage);
}

LoadResult ImageViewer::openFile(const QString& filePath) {
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        const QString msg = tr("The image file could not be found.");
        showErrorState(tr("File Not Found"), msg);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }

    QFile probe(filePath);
    if (!probe.open(QIODevice::ReadOnly)) {
        const QString msg = tr("Unable to read this image: %1").arg(probe.errorString());
        showErrorState(tr("Cannot Read File"), msg);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }
    probe.close();

    m_currentFilePath = info.absoluteFilePath();
    m_detectedFormat.clear();
    m_lastError.clear();
    m_image = QImage();
    m_undoStack.clear();
    m_canvas->clearImage();
    m_cropBar->setVisible(false);
    m_cropBtn->setChecked(false);
    updateActionStates();

    m_messageTitle->setText(tr("Opening Image…"));
    m_messageBody->setText(info.fileName());
    m_contentStack->setCurrentWidget(m_messagePage);
    emit statusMessageChanged(tr("Loading %1…").arg(info.fileName()));

    const uint64_t generation = m_loadGeneration->fetch_add(1, std::memory_order_relaxed) + 1;
    const QString absPath = m_currentFilePath;
    QPointer<ImageViewer> self(this);
    auto genToken = m_loadGeneration;

    QThreadPool::globalInstance()->start([self, genToken, generation, absPath]() {
        if (generation != genToken->load(std::memory_order_relaxed)) {
            return;
        }

        QImageReader reader(absPath);
        reader.setAutoTransform(true);
        reader.setAllocationLimit(512); // Safety cap (512 MB) against corrupted/crafted dimensions

        const QByteArray fmt = reader.format().toUpper();
        QImage loaded = reader.read();
        QString errMsg;

        if (loaded.isNull()) {
            errMsg = reader.errorString().isEmpty()
                         ? QObject::tr("The file appears damaged or is not a supported image format.")
                         : reader.errorString();
        } else {
            // Normalize into a fast, predictable format while preserving alpha when present.
            if (loaded.hasAlphaChannel()) {
                if (loaded.format() != QImage::Format_ARGB32 && loaded.format() != QImage::Format_ARGB32_Premultiplied) {
                    loaded = loaded.convertToFormat(QImage::Format_ARGB32);
                }
            } else if (loaded.format() != QImage::Format_RGB32 && loaded.format() != QImage::Format_ARGB32) {
                loaded = loaded.convertToFormat(QImage::Format_RGB32);
            }
        }

        if (generation != genToken->load(std::memory_order_relaxed)) {
            return;
        }

        const QString fmtName = QString::fromLatin1(fmt);
        if (QCoreApplication* app = QCoreApplication::instance()) {
            QMetaObject::invokeMethod(
                app,
                [self, generation, absPath, img = std::move(loaded), fmtName, errMsg]() {
                    if (self) {
                        self->onImageLoaded(generation, absPath, img, fmtName, errMsg);
                    }
                },
                Qt::QueuedConnection
            );
        }
    });

    return LoadResult::success();
}

void ImageViewer::onImageLoaded(
    uint64_t generation,
    const QString& filePath,
    const QImage& image,
    const QString& formatName,
    const QString& errorMessage
) {
    if (generation != m_loadGeneration->load(std::memory_order_relaxed) || filePath != m_currentFilePath) {
        return;
    }

    if (image.isNull()) {
        const QString msg = tr("Could not open image: %1").arg(errorMessage);
        showErrorState(tr("Unable to Open Image"), msg);
        updateActionStates();
        emit loadFailed(filePath, msg);
        emit statusMessageChanged(msg);
        return;
    }

    m_image = image;
    m_detectedFormat = formatName;
    m_undoStack.clear();
    m_undoStack.setClean();

    m_contentStack->setCurrentWidget(m_canvas);
    m_canvas->setImage(m_image, true);
    updateActionStates();
    updateStatusMessage();

    emit modificationChanged(false);
    emit fileLoaded(filePath);
}

void ImageViewer::closeFile() {
    m_loadGeneration->fetch_add(1, std::memory_order_relaxed);
    m_currentFilePath.clear();
    m_detectedFormat.clear();
    m_lastError.clear();
    m_image = QImage();
    m_undoStack.clear();
    if (m_canvas) {
        m_canvas->clearImage();
    }
    if (m_cropBar) {
        m_cropBar->setVisible(false);
    }
    if (m_cropBtn) {
        m_cropBtn->setChecked(false);
    }
    updateActionStates();
}

bool ImageViewer::handleEscape() {
    if (m_canvas && m_canvas->isCropMode()) {
        m_canvas->setCropMode(false);
        m_cropBtn->setChecked(false);
        m_cropBar->setVisible(false);
        return true;
    }
    return false;
}

void ImageViewer::applyImageState(const QImage& image, bool resetView) {
    m_image = image;
    m_canvas->setImage(m_image, resetView);
    updateStatusMessage();
}

void ImageViewer::rotateLeft() {
    if (m_image.isNull()) {
        return;
    }
    if (m_canvas->isCropMode()) {
        handleEscape();
    }
    m_undoStack.push(new RotateImageCommand(
        -90,
        [this]() { return m_image; },
        [this](const QImage& img, bool resetView) { applyImageState(img, resetView); }
    ));
}

void ImageViewer::rotateRight() {
    if (m_image.isNull()) {
        return;
    }
    if (m_canvas->isCropMode()) {
        handleEscape();
    }
    m_undoStack.push(new RotateImageCommand(
        90,
        [this]() { return m_image; },
        [this](const QImage& img, bool resetView) { applyImageState(img, resetView); }
    ));
}

void ImageViewer::toggleCropMode() {
    if (m_image.isNull()) {
        return;
    }
    const bool enable = !m_canvas->isCropMode();
    m_canvas->setCropMode(enable);
    m_cropBtn->setChecked(enable);
    m_cropBar->setVisible(enable);
}

void ImageViewer::applyCurrentCrop() {
    if (!m_canvas->isCropMode() || m_image.isNull()) {
        return;
    }
    const QRect rect = m_canvas->cropRect().intersected(m_image.rect());
    m_canvas->setCropMode(false);
    m_cropBtn->setChecked(false);
    m_cropBar->setVisible(false);
    applyCropRect(rect);
}

void ImageViewer::applyCropRect(const QRect& rect) {
    if (m_image.isNull()) {
        return;
    }
    const QRect clamped = rect.intersected(m_image.rect());
    if (!clamped.isValid() || clamped == m_image.rect()) {
        return;
    }
    m_undoStack.push(new CropImageCommand(
        m_image,
        clamped,
        [this](const QImage& img, bool resetView) { applyImageState(img, resetView); }
    ));
}

void ImageViewer::openResizeDialog() {
    if (m_image.isNull()) {
        return;
    }
    if (m_canvas->isCropMode()) {
        handleEscape();
    }
    ResizeImageDialog dlg(m_image.size(), this);
    if (dlg.exec() == QDialog::Accepted) {
        applyResize(dlg.selectedSize());
    }
}

void ImageViewer::applyResize(const QSize& newSize) {
    if (m_image.isNull() || !newSize.isValid() || newSize == m_image.size()) {
        return;
    }
    m_undoStack.push(new ResizeImageCommand(
        m_image,
        newSize,
        [this](const QImage& img, bool resetView) { applyImageState(img, resetView); }
    ));
}

void ImageViewer::openConvertDialog() {
    if (m_image.isNull()) {
        return;
    }
    ConvertImageDialog dlg(m_currentFilePath, m_image.hasAlphaChannel(), this);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    QString err;
    const QString dest = dlg.destinationPath();
    if (!exportImageTo(dest, dlg.selectedFormat(), dlg.quality(), &err)) {
        QMessageBox::critical(this, tr("Export Failed"), err);
        return;
    }
    emit statusMessageChanged(tr("Exported copy to %1").arg(QFileInfo(dest).fileName()));
}

QByteArray ImageViewer::formatForExtension(const QString& extension) {
    const QString ext = extension.trimmed().toLower();
    if (ext == QLatin1String("jpg") || ext == QLatin1String("jpeg")) return QByteArrayLiteral("jpeg");
    if (ext == QLatin1String("png")) return QByteArrayLiteral("png");
    if (ext == QLatin1String("webp")) return QByteArrayLiteral("webp");
    if (ext == QLatin1String("bmp")) return QByteArrayLiteral("bmp");
    if (ext == QLatin1String("tif") || ext == QLatin1String("tiff")) return QByteArrayLiteral("tiff");
    return ext.toLatin1();
}

bool ImageViewer::saveImageAtomically(
    const QImage& image,
    const QString& destinationPath,
    const QByteArray& format,
    int quality,
    QString* errorOut
) {
    if (image.isNull()) {
        if (errorOut) *errorOut = QObject::tr("There is no image loaded to save.");
        return false;
    }

    QByteArray fmt = format.toLower();
    if (fmt.isEmpty()) {
        fmt = formatForExtension(QFileInfo(destinationPath).suffix());
    }
    if (!QImageWriter::supportedImageFormats().contains(fmt)) {
        if (errorOut) {
            *errorOut = QObject::tr("Saving as \"%1\" is not supported on this system.")
                            .arg(QString::fromLatin1(fmt));
        }
        return false;
    }

    // Formats without alpha support get composited onto a clean white background.
    QImage toWrite = image;
    if ((fmt == "jpeg" || fmt == "bmp") && toWrite.hasAlphaChannel()) {
        QImage flattened(toWrite.size(), QImage::Format_RGB32);
        flattened.fill(Qt::white);
        QPainter p(&flattened);
        p.drawImage(0, 0, toWrite);
        p.end();
        toWrite = std::move(flattened);
    }

    QSaveFile outFile(destinationPath);
    if (!outFile.open(QIODevice::WriteOnly)) {
        if (errorOut) {
            *errorOut = QObject::tr("Could not open destination for writing: %1").arg(outFile.errorString());
        }
        return false;
    }

    QImageWriter writer(&outFile, fmt);
    if (fmt == "jpeg" || fmt == "webp") {
        writer.setQuality(std::clamp(quality, 1, 100));
    } else if (fmt == "tiff") {
        writer.setCompression(1); // LZW compression
    }

    if (!writer.write(toWrite)) {
        const QString err = writer.errorString().isEmpty()
                                ? QObject::tr("Failed to encode image.")
                                : writer.errorString();
        outFile.cancelWriting();
        if (errorOut) *errorOut = err;
        return false;
    }

    if (!outFile.commit()) {
        if (errorOut) {
            *errorOut = QObject::tr("Failed to finalize saved file: %1").arg(outFile.errorString());
        }
        return false;
    }

    return true;
}

bool ImageViewer::exportImageTo(
    const QString& destinationPath,
    const QByteArray& format,
    int quality,
    QString* errorOut
) const {
    return saveImageAtomically(m_image, destinationPath, format, quality, errorOut);
}

bool ImageViewer::saveFile() {
    m_lastError.clear();
    if (m_currentFilePath.isEmpty()) {
        m_lastError = tr("No file path is associated with this image.");
        return false;
    }
    const QByteArray fmt = formatForExtension(QFileInfo(m_currentFilePath).suffix());
    if (!saveImageAtomically(m_image, m_currentFilePath, fmt, 92, &m_lastError)) {
        return false;
    }
    m_undoStack.setClean();
    updateStatusMessage();
    return true;
}

bool ImageViewer::saveFileAs(const QString& destinationPath) {
    m_lastError.clear();
    const QByteArray fmt = formatForExtension(QFileInfo(destinationPath).suffix());
    if (!saveImageAtomically(m_image, destinationPath, fmt, 92, &m_lastError)) {
        return false;
    }
    m_currentFilePath = QFileInfo(destinationPath).absoluteFilePath();
    m_detectedFormat = QString::fromLatin1(fmt.toUpper());
    m_undoStack.setClean();
    emit filePathChanged(m_currentFilePath);
    updateStatusMessage();
    return true;
}

QString ImageViewer::saveFileFilter() const {
    return tr("PNG Image (*.png);;JPEG Image (*.jpg *.jpeg);;WebP Image (*.webp);;"
              "BMP Image (*.bmp);;TIFF Image (*.tif *.tiff)");
}

void ImageViewer::updateStatusMessage() {
    if (m_image.isNull()) {
        return;
    }
    const QFileInfo info(m_currentFilePath);
    const QString sizeText = QLocale().formattedDataSize(info.size(), 1, QLocale::DataSizeTraditionalFormat);
    const QString fmt = m_detectedFormat.isEmpty() ? info.suffix().toUpper() : m_detectedFormat;
    emit statusMessageChanged(
        tr("%1  •  %2 × %3 px  •  %4  •  %5")
            .arg(info.fileName())
            .arg(m_image.width())
            .arg(m_image.height())
            .arg(sizeText, fmt)
    );
}

void ImageViewer::updateZoomLabel(double zoom, ZoomMode mode) {
    m_zoomLabel->setText(QStringLiteral("%1%").arg(qRound(zoom * 100.0)));
    m_fitBtn->setChecked(mode == ZoomMode::FitToWindow);
    m_actualSizeBtn->setChecked(mode == ZoomMode::Custom && std::abs(zoom - 1.0) < 0.005);
}

void ImageViewer::updateActionStates() {
    const bool ready = !m_image.isNull();
    m_zoomOutBtn->setEnabled(ready);
    m_zoomInBtn->setEnabled(ready);
    m_fitBtn->setEnabled(ready);
    m_actualSizeBtn->setEnabled(ready);
    m_rotateLeftBtn->setEnabled(ready);
    m_rotateRightBtn->setEnabled(ready);
    m_cropBtn->setEnabled(ready);
    m_resizeBtn->setEnabled(ready);
    m_convertBtn->setEnabled(ready);
}

void ImageViewer::showErrorState(const QString& title, const QString& message) {
    m_messageTitle->setText(title);
    m_messageBody->setText(message);
    m_contentStack->setCurrentWidget(m_messagePage);
}

} // namespace QuickView::Image
