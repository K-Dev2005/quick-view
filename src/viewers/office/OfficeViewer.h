#pragma once

#include "viewers/IViewer.h"

#include <cstdint>

class QLabel;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTimer;

namespace QuickView::Pdf {
class PdfViewer;
}

namespace QuickView::Office {

class OfficeViewer final : public IViewer {
    Q_OBJECT

public:
    explicit OfficeViewer(QWidget* parent = nullptr);
    ~OfficeViewer() override;

    [[nodiscard]] QString viewerId() const override { return QStringLiteral("office"); }
    [[nodiscard]] QString displayName() const override { return QStringLiteral("Office Document"); }
    [[nodiscard]] QStringList supportedExtensions() const override {
        return {QStringLiteral("ppt"), QStringLiteral("pptx"),
                QStringLiteral("doc"), QStringLiteral("docx")};
    }

    [[nodiscard]] LoadResult openFile(const QString& filePath) override;
    void closeFile() override;
    [[nodiscard]] QString currentFilePath() const override { return m_currentFilePath; }
    [[nodiscard]] bool isReadOnly() const override { return true; }
    [[nodiscard]] QWidget* toolbarWidget() override;
    [[nodiscard]] QString lastError() const override { return m_lastError; }
    bool handleEscape() override;

    // Helpers for configuration & testing
    [[nodiscard]] static QString findLibreOfficeExecutable();
    void setLibreOfficeOverride(const QString& exePath) { m_libreOfficeOverride = exePath; }
    [[nodiscard]] bool isConvertedAndLoaded() const { return m_loaded; }
    [[nodiscard]] int pageCount() const;
    [[nodiscard]] QString tempDirPath() const;

private slots:
    void onConversionFinished(uint64_t requestId, const QString& sourcePath,
                              const QString& pdfPath, const QString& errorMessage);
    void locateLibreOffice();
    void retryConversion();

private:
    void buildUi();
    void openConvertedPdf(const QString& pdfPath);
    void showLoadingState(const QString& title, const QString& detail);
    void showErrorState(const QString& title, const QString& message, bool showLocateButton);
    [[nodiscard]] QString resolveLibreOfficePath() const;

    QString m_currentFilePath;
    QString m_lastError;
    QString m_libreOfficeOverride;
    uint64_t m_activeRequestId = 0;
    bool m_loaded = false;
    bool m_pendingShowLoading = false;

    QTimer* m_loadingDelayTimer = nullptr;
    QStackedWidget* m_contentStack = nullptr;
    Pdf::PdfViewer* m_pdfViewer = nullptr;

    QWidget* m_loadingPage = nullptr;
    QLabel* m_loadingTitle = nullptr;
    QLabel* m_loadingDetail = nullptr;
    QProgressBar* m_progressBar = nullptr;

    QWidget* m_errorPage = nullptr;
    QLabel* m_errorBadge = nullptr;
    QLabel* m_errorTitle = nullptr;
    QLabel* m_errorBody = nullptr;
    QPushButton* m_locateBtn = nullptr;
    QPushButton* m_retryBtn = nullptr;
};

} // namespace QuickView::Office
