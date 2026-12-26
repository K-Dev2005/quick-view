#include "viewers/image/ImageDialogs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImageWriter>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace QuickView::Image {

ResizeImageDialog::ResizeImageDialog(const QSize& currentSize, QWidget* parent)
    : QDialog(parent)
    , m_originalSize(currentSize)
    , m_aspectRatio(currentSize.height() > 0
                        ? static_cast<double>(currentSize.width()) / currentSize.height()
                        : 1.0) {
    setWindowTitle(tr("Resize Image"));
    setModal(true);
    setMinimumWidth(360);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(12);

    auto* infoLabel = new QLabel(
        tr("Current size: %1 × %2 px").arg(currentSize.width()).arg(currentSize.height()),
        this
    );
    root->addWidget(infoLabel);

    auto* form = new QFormLayout();
    m_widthSpin = new QSpinBox(this);
    m_widthSpin->setRange(1, 16384);
    m_widthSpin->setValue(std::max(1, currentSize.width()));
    m_widthSpin->setSuffix(tr(" px"));

    m_heightSpin = new QSpinBox(this);
    m_heightSpin->setRange(1, 16384);
    m_heightSpin->setValue(std::max(1, currentSize.height()));
    m_heightSpin->setSuffix(tr(" px"));

    form->addRow(tr("Width:"), m_widthSpin);
    form->addRow(tr("Height:"), m_heightSpin);
    root->addLayout(form);

    m_lockAspectCheck = new QCheckBox(tr("Lock aspect ratio"), this);
    m_lockAspectCheck->setChecked(true);
    root->addWidget(m_lockAspectCheck);

    auto* presetRow = new QHBoxLayout();
    presetRow->addWidget(new QLabel(tr("Scale:"), this));
    for (int pct : {25, 50, 75, 100, 150, 200}) {
        auto* btn = new QPushButton(QStringLiteral("%1%").arg(pct), this);
        btn->setAutoDefault(false);
        connect(btn, &QPushButton::clicked, this, [this, pct]() { applyPercentage(pct); });
        presetRow->addWidget(btn);
    }
    root->addLayout(presetRow);

    m_estimateLabel = new QLabel(this);
    root->addWidget(m_estimateLabel);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    connect(m_widthSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int w) {
        if (m_updating) return;
        m_updating = true;
        if (m_lockAspectCheck->isChecked() && m_aspectRatio > 0.0) {
            m_heightSpin->setValue(std::clamp(static_cast<int>(std::round(w / m_aspectRatio)), 1, 16384));
        }
        m_updating = false;
        updateEstimateLabel();
    });

    connect(m_heightSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int h) {
        if (m_updating) return;
        m_updating = true;
        if (m_lockAspectCheck->isChecked() && m_aspectRatio > 0.0) {
            m_widthSpin->setValue(std::clamp(static_cast<int>(std::round(h * m_aspectRatio)), 1, 16384));
        }
        m_updating = false;
        updateEstimateLabel();
    });

    updateEstimateLabel();
}

QSize ResizeImageDialog::selectedSize() const {
    return QSize(m_widthSpin->value(), m_heightSpin->value());
}

void ResizeImageDialog::applyPercentage(int percent) {
    m_updating = true;
    const int newW = std::clamp(static_cast<int>(std::round(m_originalSize.width() * percent / 100.0)), 1, 16384);
    const int newH = std::clamp(static_cast<int>(std::round(m_originalSize.height() * percent / 100.0)), 1, 16384);
    m_widthSpin->setValue(newW);
    m_heightSpin->setValue(newH);
    m_updating = false;
    updateEstimateLabel();
}

void ResizeImageDialog::updateEstimateLabel() {
    const int w = m_widthSpin->value();
    const int h = m_heightSpin->value();
    const double scaleW = m_originalSize.width() > 0 ? (100.0 * w / m_originalSize.width()) : 100.0;
    const double scaleH = m_originalSize.height() > 0 ? (100.0 * h / m_originalSize.height()) : 100.0;
    m_estimateLabel->setText(
        tr("New size: %1 × %2 px (%3% × %4%)")
            .arg(w)
            .arg(h)
            .arg(qRound(scaleW))
            .arg(qRound(scaleH))
    );
}

ConvertImageDialog::ConvertImageDialog(
    const QString& sourceFilePath,
    bool sourceHasAlpha,
    QWidget* parent
)
    : QDialog(parent)
    , m_sourcePath(sourceFilePath)
    , m_sourceHasAlpha(sourceHasAlpha) {
    setWindowTitle(tr("Convert / Export Image"));
    setModal(true);
    setMinimumWidth(460);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(12);

    auto* note = new QLabel(
        tr("Exports a new copy in your chosen format. Your original file will not be modified."),
        this
    );
    note->setWordWrap(true);
    root->addWidget(note);

    auto* form = new QFormLayout();

    m_formatCombo = new QComboBox(this);
    populateFormats();
    form->addRow(tr("Format:"), m_formatCombo);

    auto* qualityRow = new QHBoxLayout();
    m_qualitySlider = new QSlider(Qt::Horizontal, this);
    m_qualitySlider->setRange(1, 100);
    m_qualitySlider->setValue(90);
    m_qualityValueLabel = new QLabel(QStringLiteral("90%"), this);
    m_qualityValueLabel->setMinimumWidth(40);
    qualityRow->addWidget(m_qualitySlider, 1);
    qualityRow->addWidget(m_qualityValueLabel);
    form->addRow(tr("Quality:"), qualityRow);

    auto* pathRow = new QHBoxLayout();
    m_outputPathEdit = new QLineEdit(this);
    auto* browseBtn = new QPushButton(tr("Browse…"), this);
    browseBtn->setAutoDefault(false);
    connect(browseBtn, &QPushButton::clicked, this, &ConvertImageDialog::browseOutputPath);
    pathRow->addWidget(m_outputPathEdit, 1);
    pathRow->addWidget(browseBtn);
    form->addRow(tr("Save to:"), pathRow);

    root->addLayout(form);

    m_alphaWarningLabel = new QLabel(
        tr("Note: This format does not support transparency. Transparent areas will be filled with white."),
        this
    );
    m_alphaWarningLabel->setWordWrap(true);
    m_alphaWarningLabel->setVisible(false);
    root->addWidget(m_alphaWarningLabel);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Save)->setText(tr("Export Copy"));
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        const QString dest = destinationPath();
        if (dest.isEmpty()) {
            QMessageBox::warning(this, tr("Invalid Path"), tr("Please choose an output file path."));
            return;
        }
        const QFileInfo destInfo(dest);
        const QFileInfo srcInfo(m_sourcePath);
        if (destInfo.exists()) {
            const bool isSameFile = destInfo.canonicalFilePath() == srcInfo.canonicalFilePath() &&
                                    !destInfo.canonicalFilePath().isEmpty();
            const QString prompt = isSameFile
                                       ? tr("\"%1\" is the original file. Do you really want to overwrite it?")
                                             .arg(destInfo.fileName())
                                       : tr("\"%1\" already exists. Do you want to replace it?")
                                             .arg(destInfo.fileName());
            if (QMessageBox::question(this, tr("Confirm Overwrite"), prompt,
                                      QMessageBox::Yes | QMessageBox::No,
                                      QMessageBox::No) != QMessageBox::Yes) {
                return;
            }
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    connect(m_qualitySlider, &QSlider::valueChanged, this, [this](int val) {
        m_qualityValueLabel->setText(QStringLiteral("%1%").arg(val));
    });
    connect(m_formatCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        updateFormatUi();
        suggestOutputPath();
    });

    updateFormatUi();
    suggestOutputPath();
}

void ConvertImageDialog::populateFormats() {
    const QList<QByteArray> supported = QImageWriter::supportedImageFormats();
    QSet<QByteArray> available;
    for (const QByteArray& f : supported) {
        available.insert(f.toLower());
    }

    struct FormatSpec {
        const char* label;
        const char* format;
        const char* ext;
    };
    static constexpr FormatSpec kSpecs[] = {
        {"PNG (.png)", "png", "png"},
        {"JPEG (.jpg)", "jpeg", "jpg"},
        {"WebP (.webp)", "webp", "webp"},
        {"BMP (.bmp)", "bmp", "bmp"},
        {"TIFF (.tiff)", "tiff", "tiff"},
    };

    const QString srcExt = QFileInfo(m_sourcePath).suffix().toLower();
    int defaultIndex = 0;
    for (const FormatSpec& spec : kSpecs) {
        if (!available.contains(QByteArray(spec.format))) {
            continue;
        }
        m_formatCombo->addItem(QString::fromLatin1(spec.label), QByteArray(spec.format));
        m_formatCombo->setItemData(m_formatCombo->count() - 1, QString::fromLatin1(spec.ext), Qt::UserRole + 1);
        // Default to a different format from the source if possible (e.g., PNG for JPG, JPG for PNG)
        if (defaultIndex == 0 && srcExt == QLatin1String("png") && QByteArray(spec.format) == "jpeg") {
            defaultIndex = m_formatCombo->count() - 1;
        }
    }
    if (m_formatCombo->count() > 0) {
        m_formatCombo->setCurrentIndex(defaultIndex);
    }
}

void ConvertImageDialog::updateFormatUi() {
    const QByteArray fmt = selectedFormat();
    const bool isLossy = (fmt == "jpeg" || fmt == "webp");
    m_qualitySlider->setEnabled(isLossy);
    m_qualityValueLabel->setEnabled(isLossy);

    const bool dropsAlpha = (fmt == "jpeg" || fmt == "bmp");
    m_alphaWarningLabel->setVisible(m_sourceHasAlpha && dropsAlpha);
}

void ConvertImageDialog::suggestOutputPath() {
    const QString ext = m_formatCombo->currentData(Qt::UserRole + 1).toString();
    if (ext.isEmpty()) {
        return;
    }
    const QFileInfo src(m_sourcePath);
    QString candidate = QDir(src.absolutePath()).filePath(
        src.completeBaseName() + QStringLiteral(".") + ext
    );
    if (QFileInfo::exists(candidate)) {
        candidate = QDir(src.absolutePath()).filePath(
            src.completeBaseName() + QStringLiteral("_converted.") + ext
        );
    }
    m_outputPathEdit->setText(candidate);
}

void ConvertImageDialog::browseOutputPath() {
    const QString ext = m_formatCombo->currentData(Qt::UserRole + 1).toString();
    const QString label = m_formatCombo->currentText();
    const QString filter = QStringLiteral("%1 (*.%2)").arg(label, ext);
    const QString chosen = QFileDialog::getSaveFileName(this, tr("Export Copy"), m_outputPathEdit->text(), filter);
    if (!chosen.isEmpty()) {
        m_outputPathEdit->setText(chosen);
    }
}

QString ConvertImageDialog::destinationPath() const {
    return m_outputPathEdit->text().trimmed();
}

QByteArray ConvertImageDialog::selectedFormat() const {
    return m_formatCombo->currentData().toByteArray();
}

int ConvertImageDialog::quality() const {
    return m_qualitySlider->value();
}

} // namespace QuickView::Image
