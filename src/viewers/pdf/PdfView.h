#pragma once

#include "viewers/pdf/PdfTypes.h"

#include <QAbstractScrollArea>
#include <QCache>
#include <QHash>
#include <QImage>
#include <QSizeF>
#include <QVector>

namespace QuickView::Pdf {

enum class ZoomMode {
    Custom,
    FitWidth,
    FitPage
};

class PdfView final : public QAbstractScrollArea {
    Q_OBJECT

public:
    explicit PdfView(QWidget* parent = nullptr);
    ~PdfView() override = default;

    void setDocumentGeometry(const QVector<QSizeF>& pageSizesPt);
    void clearDocument();

    [[nodiscard]] int pageCount() const { return static_cast<int>(m_pageSizesPt.size()); }
    [[nodiscard]] int currentPage() const { return m_currentPage; }
    [[nodiscard]] double zoom() const { return m_zoom; }
    [[nodiscard]] ZoomMode zoomMode() const { return m_zoomMode; }

    void setZoom(double zoom);
    void setZoomMode(ZoomMode mode);
    void zoomIn();
    void zoomOut();
    void goToPage(int pageIndex);
    void scrollToMatch(const SearchMatch& match);

    void onPageRendered(const RenderedPage& rendered);
    void setSearchMatches(const QVector<SearchMatch>& matches, int activeMatchIndex);

signals:
    void currentPageChanged(int pageIndex);
    void zoomChanged(double zoom, ZoomMode mode);
    void pageRenderNeeded(int pageIndex, double zoom, double dpr);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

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

    void recomputeLayout(bool preserveScrollAnchor = true);
    void updateAutoZoomIfNeeded();
    void updateScrollBars();
    void updateCurrentPageFromScroll();
    void requestVisiblePages();
    int pageAtY(double docY) const;
    double pageLeftX(const PageLayout& layout) const;
    bool isCacheMatchFresh(const CachedPage* entry, double targetZoom, double targetDpr) const;

    static constexpr double kMinZoom = 0.25;
    static constexpr double kMaxZoom = 4.0;
    static constexpr double kPageGapPx = 14.0;
    static constexpr double kMarginPx = 20.0;
    static constexpr double kPointsToDip = 96.0 / 72.0; // Base 100% scale: 96 DPI screen vs 72 DPI PDF pts
    static constexpr int kMaxCacheCostBytes = 96 * 1024 * 1024; // ~96 MB LRU page image cache

    QVector<QSizeF> m_pageSizesPt;
    QVector<PageLayout> m_layout;
    double m_totalHeight = 0.0;
    double m_maxPageWidth = 0.0;

    double m_zoom = 1.0;
    ZoomMode m_zoomMode = ZoomMode::FitWidth;
    int m_currentPage = 0;

    QCache<int, CachedPage> m_pageCache;
    QHash<int, double> m_inFlightZoom; // pageIndex -> requested zoom

    QVector<SearchMatch> m_searchMatches;
    QHash<int, QVector<int>> m_matchesByPage; // pageIndex -> indices in m_searchMatches
    int m_activeMatchIndex = -1;
};

} // namespace QuickView::Pdf
