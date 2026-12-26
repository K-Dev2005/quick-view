#pragma once

#include "viewers/pdf/PdfTypes.h"

#include <QAbstractScrollArea>
#include <QCache>
#include <QHash>
#include <QImage>
#include <QVector>

namespace QuickView::Pdf {

enum class ZoomMode {
    Custom,
    FitWidth,
    FitPage
};

enum class EditTool {
    Hand,
    Highlight,
    TextNote,
    PlaceSignature
};

class PdfView final : public QAbstractScrollArea {
    Q_OBJECT

public:
    explicit PdfView(QWidget* parent = nullptr);
    ~PdfView() override = default;

    void setPages(const QVector<PageSlot>& pages, bool resetScroll = false);
    void setAnnotations(const QVector<PdfAnnotation>& annotations);
    void clearDocument();

    [[nodiscard]] int pageCount() const { return static_cast<int>(m_pages.size()); }
    [[nodiscard]] int currentPage() const { return m_currentPage; }
    [[nodiscard]] double zoom() const { return m_zoom; }
    [[nodiscard]] ZoomMode zoomMode() const { return m_zoomMode; }
    [[nodiscard]] EditTool editTool() const { return m_editTool; }
    [[nodiscard]] int selectedAnnotationId() const { return m_selectedAnnotId; }

    void setZoom(double zoom);
    void setZoomMode(ZoomMode mode);
    void zoomIn();
    void zoomOut();
    void goToPage(int pageIndex);
    void scrollToMatch(const SearchMatch& match);

    void setEditTool(EditTool tool);
    void setReadOnly(bool readOnly);
    void setSelectedAnnotation(int annotationId);

    void onPageRendered(const RenderedPage& rendered);
    void setSearchMatches(const QVector<SearchMatch>& matches, int activeMatchIndex);

signals:
    void currentPageChanged(int pageIndex);
    void zoomChanged(double zoom, ZoomMode mode);
    void pageRenderNeeded(int sourceDocId, int sourcePageIndex, double zoom, double dpr);

    // Editing signals emitted to PdfViewer (which pushes QUndoCommands onto its stack)
    void highlightRequested(int pageUid, const QRectF& rectPt);
    void textNoteRequested(int pageUid, const QPointF& posPt);
    void signaturePlaceRequested(int pageUid, const QPointF& centerPt);
    void annotationEditRequested(int annotationId);
    void annotationMoveResized(int annotationId, const QRectF& oldRectPt, const QRectF& newRectPt);
    void annotationDeleteRequested(int annotationId);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    struct PageLayout {
        double yTop = 0.0;
        double width = 0.0;
        double height = 0.0;
    };

    struct CachedPage {
        QImage image;
        double zoom = 1.0;
        double dpr = 1.0;
    };

    enum class DragMode {
        None,
        HighlightDraw,
        MoveAnnot,
        ResizeSigTL,
        ResizeSigTR,
        ResizeSigBR,
        ResizeSigBL
    };

    void recomputeLayout(bool preserveScrollAnchor = true);
    void updateAutoZoomIfNeeded();
    void updateScrollBars();
    void updateCurrentPageFromScroll();
    void requestVisiblePages();
    int pageAtY(double docY) const;
    int pageIndexAtScreenPos(const QPointF& pos, QPointF* outPagePt = nullptr) const;
    double pageLeftX(const PageLayout& layout) const;
    QRectF pageScreenRect(int pageIndex) const;
    bool isCacheMatchFresh(const CachedPage* entry, double targetZoom, double targetDpr) const;
    const PdfAnnotation* findAnnotationById(int id) const;
    int hitTestAnnotation(const QPointF& screenPos, DragMode* outHandle = nullptr) const;
    void updateCursorForTool();

    static constexpr double kMinZoom = 0.25;
    static constexpr double kMaxZoom = 4.0;
    static constexpr double kPageGapPx = 14.0;
    static constexpr double kMarginPx = 20.0;
    static constexpr double kPointsToDip = 96.0 / 72.0;
    static constexpr int kMaxCacheCostBytes = 96 * 1024 * 1024;

    QVector<PageSlot> m_pages;
    QVector<PageLayout> m_layout;
    double m_totalHeight = 0.0;
    double m_maxPageWidth = 0.0;

    double m_zoom = 1.0;
    ZoomMode m_zoomMode = ZoomMode::FitWidth;
    int m_currentPage = 0;

    QCache<PageKey, CachedPage> m_pageCache;
    QHash<PageKey, double> m_inFlightZoom;

    QVector<SearchMatch> m_searchMatches;
    QHash<int, QVector<int>> m_matchesByPage;
    int m_activeMatchIndex = -1;

    // Editing overlay state
    bool m_readOnly = false;
    EditTool m_editTool = EditTool::Hand;
    QVector<PdfAnnotation> m_annotations;
    QHash<int, QVector<int>> m_annotsByPageUid;
    int m_selectedAnnotId = -1;

    DragMode m_dragMode = DragMode::None;
    int m_dragPageIndex = -1;
    int m_dragAnnotId = -1;
    QPointF m_dragStartPt;
    QPointF m_dragCurrentPt;
    QRectF m_dragOrigRectPt;
    QRectF m_dragPreviewRectPt;
};

} // namespace QuickView::Pdf
