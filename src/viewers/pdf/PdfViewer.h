#pragma once

#include "viewers/IViewer.h"
#include "viewers/pdf/PdfTypes.h"
#include "viewers/pdf/PdfView.h"

#include <QThread>
#include <QVector>
#include <atomic>
#include <cstdint>

class QLabel;
class QLineEdit;
class QListView;
class QPushButton;
class QSpinBox;
class QSplitter;
class QStackedWidget;
class QTimer;
class QToolButton;

namespace QuickView::Pdf {

class PdfDocumentWorker;
class PdfThumbnailModel;

class PdfViewer final : public IViewer {
    Q_OBJECT

public:
    explicit PdfViewer(QWidget* parent = nullptr);
    ~PdfViewer() override;

    [[nodiscard]] QString viewerId() const override { return QStringLiteral("pdf"); }
    [[nodiscard]] QString displayName() const override { return QStringLiteral("PDF Document"); }
    [[nodiscard]] QStringList supportedExtensions() const override { return {QStringLiteral("pdf")}; }

    [[nodiscard]] LoadResult openFile(const QString& filePath) override;
    void closeFile() override;
    [[nodiscard]] QString currentFilePath() const override { return m_currentFilePath; }
    [[nodiscard]] QWidget* toolbarWidget() override { return m_toolbar; }
    bool handleEscape() override;

    // Helpers for programmatic control and tests
    [[nodiscard]] int pageCount() const { return m_pageCount; }
    [[nodiscard]] int currentPage() const { return m_pdfView ? m_pdfView->currentPage() : 0; }
    [[nodiscard]] double zoom() const { return m_pdfView ? m_pdfView->zoom() : 1.0; }
    [[nodiscard]] int searchMatchCount() const { return static_cast<int>(m_searchMatches.size()); }
    void setSearchQuery(const QString& query);
    void goToPage(int pageIndex);

private slots:
    void onDocumentOpened(const QString& filePath, const QuickView::Pdf::DocumentInfo& info);
    void onPasswordRequired(const QString& filePath, bool wrongPassword);
    void onOpenFailed(const QString& filePath, const QString& errorMessage);
    void onPageRendered(const QuickView::Pdf::RenderedPage& rendered);
    void onSearchFinished(const QuickView::Pdf::SearchResult& result);

    void toggleThumbnails();
    void toggleSearchBar();
    void findNext();
    void findPrevious();
    void unlockWithPassword();

private:
    void buildUi();
    void buildToolbar();
    void buildSearchBar();
    void startWorkerThread();
    void stopWorkerThread();
    void requestRender(int pageIndex, double zoom, double dpr, bool isThumbnail);
    void triggerSearch();
    void updateSearchCountLabel();
    void updatePageControls(int pageIndex);
    void updateZoomLabel(double zoom, ZoomMode mode);
    void showErrorState(const QString& title, const QString& message);

    QString m_currentFilePath;
    int m_pageCount = 0;

    QThread* m_workerThread = nullptr;
    PdfDocumentWorker* m_worker = nullptr;
    uint64_t m_nextRequestId = 1;
    uint64_t m_currentSearchId = 0;

    QWidget* m_toolbar = nullptr;
    QToolButton* m_thumbsToggleBtn = nullptr;
    QToolButton* m_prevPageBtn = nullptr;
    QSpinBox* m_pageSpinBox = nullptr;
    QLabel* m_pageCountLabel = nullptr;
    QToolButton* m_nextPageBtn = nullptr;
    QToolButton* m_zoomOutBtn = nullptr;
    QLabel* m_zoomLabel = nullptr;
    QToolButton* m_zoomInBtn = nullptr;
    QToolButton* m_fitWidthBtn = nullptr;
    QToolButton* m_fitPageBtn = nullptr;
    QToolButton* m_searchToggleBtn = nullptr;

    QWidget* m_searchBar = nullptr;
    QLineEdit* m_searchInput = nullptr;
    QLabel* m_searchCountLabel = nullptr;
    QToolButton* m_searchPrevBtn = nullptr;
    QToolButton* m_searchNextBtn = nullptr;
    QToolButton* m_searchCloseBtn = nullptr;
    QTimer* m_searchDebounce = nullptr;

    QStackedWidget* m_contentStack = nullptr;
    QWidget* m_viewerPage = nullptr;
    QWidget* m_messagePage = nullptr;
    QLabel* m_messageTitle = nullptr;
    QLabel* m_messageBody = nullptr;
    QWidget* m_passwordPage = nullptr;
    QLabel* m_passwordHint = nullptr;
    QLineEdit* m_passwordInput = nullptr;

    QSplitter* m_splitter = nullptr;
    QListView* m_thumbList = nullptr;
    PdfThumbnailModel* m_thumbModel = nullptr;
    PdfView* m_pdfView = nullptr;

    QVector<SearchMatch> m_searchMatches;
    int m_activeMatchIndex = -1;
};

} // namespace QuickView::Pdf
