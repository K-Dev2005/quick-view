#pragma once

#include "viewers/IViewer.h"
#include "viewers/pdf/PdfTypes.h"
#include "viewers/pdf/PdfView.h"

#include <QByteArray>
#include <QImage>
#include <QSet>
#include <QThread>
#include <QUndoStack>
#include <QVector>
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
    void closeFileAndWait();
    [[nodiscard]] QString currentFilePath() const override { return m_currentFilePath; }

    [[nodiscard]] bool isReadOnly() const override { return m_readOnlyMode || m_pages.isEmpty(); }
    [[nodiscard]] bool isModified() const override { return !m_undoStack.isClean(); }
    [[nodiscard]] bool saveFile() override;
    [[nodiscard]] bool saveFileAs(const QString& destinationPath) override;
    [[nodiscard]] QString saveFileFilter() const override;
    [[nodiscard]] QString lastError() const override { return m_lastError; }

    [[nodiscard]] QUndoStack* undoStack() const override { return const_cast<QUndoStack*>(&m_undoStack); }
    [[nodiscard]] QWidget* toolbarWidget() override { return m_toolbar; }
    bool handleEscape() override;

    // Stage 7 (PowerPoint temp PDF) calls this to keep converted presentations strictly view-only.
    void setReadOnlyMode(bool readOnly);
    [[nodiscard]] bool isReadOnlyMode() const { return m_readOnlyMode; }

    // Programmatic editing & test helpers
    [[nodiscard]] int pageCount() const { return static_cast<int>(m_pages.size()); }
    [[nodiscard]] int currentPage() const { return m_pdfView ? m_pdfView->currentPage() : 0; }
    [[nodiscard]] double zoom() const { return m_pdfView ? m_pdfView->zoom() : 1.0; }
    [[nodiscard]] int searchMatchCount() const { return static_cast<int>(m_searchMatches.size()); }
    [[nodiscard]] int annotationCount() const { return static_cast<int>(m_annotations.size()); }
    [[nodiscard]] QVector<PageSlot> pageSlots() const { return m_pages; }
    [[nodiscard]] QVector<PdfAnnotation> annotations() const { return m_annotations; }

    void setSearchQuery(const QString& query);
    void goToPage(int pageIndex);

    void addHighlight(int pageUid, const QRectF& rectPt, const QColor& color = QColor(255, 235, 59));
    void addTextNote(int pageUid, const QPointF& posPt, const QString& text);
    void addSignature(int pageUid, const QPointF& centerPt, const QImage& image, double targetWidthPt = 160.0);
    void movePage(int fromIndex, int toIndex);
    void deletePage(int pageIndex);
    void mergePdfFromPath(const QString& filePath);

private slots:
    void onDocumentOpened(const QString& filePath, const QuickView::Pdf::DocumentInfo& info);
    void onPasswordRequired(const QString& filePath, bool wrongPassword);
    void onOpenFailed(const QString& filePath, const QString& errorMessage);
    void onMergeSourceOpened(const QuickView::Pdf::MergedSourceInfo& info);
    void onPageRendered(const QuickView::Pdf::RenderedPage& rendered);
    void onSearchFinished(const QuickView::Pdf::SearchResult& result);

    void toggleThumbnails();
    void toggleSearchBar();
    void findNext();
    void findPrevious();
    void unlockWithPassword();

    void selectTool(EditTool tool);
    void chooseSignatureImage();
    void moveCurrentPageUp();
    void moveCurrentPageDown();
    void deleteCurrentPage();
    void mergePdfDialog();

private:
    void buildUi();
    void buildToolbar();
    void buildEditBar();
    void buildSearchBar();
    void startWorkerThread();
    void stopWorkerThread();
    void requestRender(int sourceDocId, int sourcePageIndex, double zoom, double dpr, bool isThumbnail);
    void triggerSearch();
    void updateSearchCountLabel();
    void updatePageControls(int pageIndex);
    void updateZoomLabel(double zoom, ZoomMode mode);
    void updateEditControlsState();
    void syncViewsFromState(bool resetScroll = false);
    void showErrorState(const QString& title, const QString& message);
    void applyPagesFromInfo(const DocumentInfo& info);
    bool performExport(const QString& destinationPath);

    // State mutations invoked strictly by QUndoCommands
    void insertAnnotationRaw(const PdfAnnotation& annot);
    void removeAnnotationRaw(int annotationId);
    void replaceAnnotationRaw(const PdfAnnotation& annot);
    void movePageRaw(int fromIndex, int toIndex);
    void insertPageSlotsRaw(int index, const QVector<PageSlot>& pageSlots);
    void removePageSlotsRaw(int index, int count);

    QString m_currentFilePath;
    QString m_lastError;
    QSet<QString> m_openSourcePaths;
    bool m_readOnlyMode = false;

    QVector<PageSlot> m_pages;
    QVector<PdfAnnotation> m_annotations;
    int m_nextPageUid = 1;
    int m_nextAnnotId = 1;
    QUndoStack m_undoStack;

    // Pending signature image when EditTool::PlaceSignature is active
    QImage m_pendingSignatureImg;
    QByteArray m_pendingSignaturePng;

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

    QWidget* m_editBar = nullptr;
    QToolButton* m_toolHandBtn = nullptr;
    QToolButton* m_toolHighlightBtn = nullptr;
    QToolButton* m_toolNoteBtn = nullptr;
    QToolButton* m_toolSignBtn = nullptr;
    QToolButton* m_movePageUpBtn = nullptr;
    QToolButton* m_movePageDownBtn = nullptr;
    QToolButton* m_deletePageBtn = nullptr;
    QToolButton* m_mergePdfBtn = nullptr;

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
