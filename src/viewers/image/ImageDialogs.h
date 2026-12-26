#pragma once

#include <QDialog>
#include <QSize>
#include <QString>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSlider;
class QSpinBox;

namespace QuickView::Image {

class ResizeImageDialog final : public QDialog {
    Q_OBJECT

public:
    explicit ResizeImageDialog(const QSize& currentSize, QWidget* parent = nullptr);

    [[nodiscard]] QSize selectedSize() const;

private:
    void applyPercentage(int percent);
    void updateEstimateLabel();

    QSize m_originalSize;
    double m_aspectRatio = 1.0;
    bool m_updating = false;

    QSpinBox* m_widthSpin = nullptr;
    QSpinBox* m_heightSpin = nullptr;
    QCheckBox* m_lockAspectCheck = nullptr;
    QLabel* m_estimateLabel = nullptr;
};

class ConvertImageDialog final : public QDialog {
    Q_OBJECT

public:
    explicit ConvertImageDialog(
        const QString& sourceFilePath,
        bool sourceHasAlpha,
        QWidget* parent = nullptr
    );

    [[nodiscard]] QString destinationPath() const;
    [[nodiscard]] QByteArray selectedFormat() const;
    [[nodiscard]] int quality() const;

private:
    void populateFormats();
    void updateFormatUi();
    void suggestOutputPath();
    void browseOutputPath();

    QString m_sourcePath;
    bool m_sourceHasAlpha = false;

    QComboBox* m_formatCombo = nullptr;
    QSlider* m_qualitySlider = nullptr;
    QLabel* m_qualityValueLabel = nullptr;
    QLabel* m_alphaWarningLabel = nullptr;
    QLineEdit* m_outputPathEdit = nullptr;
};

} // namespace QuickView::Image
