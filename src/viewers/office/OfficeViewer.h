#pragma once

#include "viewers/IViewer.h"

#include <QProcess>
#include <QTemporaryDir>
#include <atomic>
#include <cstdint>
#include <memory>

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
    [[nodiscard]] QString tempDirPath() const { return m_tempDir ? m_tempDir->path() : QString(); }

private slots:
    void onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onProcessError(QProcess::ProcessError error);
    void onConversionTimeout();
    void locateLibreOffice();
    void retryConversion();

private:
    void buildUi();
    void startConversionProcess(uint64_t generation, const QString& sofficePath,
                                const QString& stagedInput, const QString& outDir,
                                const QString& profileDir);
    void cleanupActiveJob();
    void showLoadingState(const QString& title, const QString& detail);
    void showErrorState(const QString& title, const QString& message, bool showLocateButton);
    [[nodiscard]] QString resolveLibreOfficePath() const;

    QString m_currentFilePath;
    QString m_lastError;
    QString m_libreOfficeOverride;
    QString m_expectedPdfPath;
    bool m_loaded = false;
    bool m_libreOfficeMissing = false;
    std::shared_ptr<std::atomic<uint64_t>> m_generation;

    std::unique_ptr<QTemporaryDir> m_tempDir;
    QProcess* m_process = nullptr;
    QTimer* m_timeoutTimer = nullptr;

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

    static constexpr int kConversionTimeoutMs = 90000;
};

} // namespace QuickView::Office
