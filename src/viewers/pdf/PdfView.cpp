#include "viewers/pdf/PdfView.h"

#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QScrollBar>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace QuickView::Pdf {

PdfView::PdfView(QWidget* parent)
    : QAbstractScrollArea(parent) {
    m_pageCache.setMaxCost(kMaxCacheCostBytes);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    viewport()->setBackgroundRole(QPalette::Dark);
    viewport()->setAutoFillBackground(false);
    viewport()->setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
}

void PdfView::setPages(const QVector<PageSlot>& pages, bool resetScroll) {
    // Evict cached pages whose source keys are no longer in the document.
    QSet<PageKey> liveKeys;
    for (const PageSlot& slot : pages) {
        liveKeys.insert(PageKey{slot.sourceDocId, slot.sourcePageIndex});
    }
    const QList<PageKey> cachedKeys = m_pageCache.keys();
    for (const PageKey& k : cachedKeys) {
        if (!liveKeys.contains(k)) {
            m_pageCache.remove(k);
        }
    }
    for (auto it = m_inFlightZoom.begin(); it != m_inFlightZoom.end(); ) {
        if (!liveKeys.contains(it.key())) {
            it = m_inFlightZoom.erase(it);
        } else {
            ++it;
        }
    }

    m_pages = pages;
    if (resetScroll) {
        m_searchMatches.clear();
        m_matchesByPage.clear();
        m_activeMatchIndex = -1;
        m_currentPage = 0;
        m_selectedAnnotId = -1;
        horizontalScrollBar()->setValue(0);
        verticalScrollBar()->setValue(0);
    } else if (!m_pages.isEmpty()) {
        m_currentPage = std::clamp(m_currentPage, 0, static_cast<int>(m_pages.size()) - 1);
    } else {
        m_currentPage = 0;
    }

    updateAutoZoomIfNeeded();
    recomputeLayout(!resetScroll);
    viewport()->update();
    requestVisiblePages();

    if (!m_pages.isEmpty()) {
        emit currentPageChanged(m_currentPage);
    }
    emit zoomChanged(m_zoom, m_zoomMode);
}

void PdfView::setAnnotations(const QVector<PdfAnnotation>& annotations) {
    m_annotations = annotations;
    m_annotsByPageUid.clear();
    bool selectionStillExists = false;
    for (int i = 0; i < m_annotations.size(); ++i) {
        m_annotsByPageUid[m_annotations[i].pageUid].append(i);
        if (m_annotations[i].id == m_selectedAnnotId) {
            selectionStillExists = true;
        }
    }
    if (!selectionStillExists) {
        m_selectedAnnotId = -1;
    }
    viewport()->update();
}

void PdfView::clearDocument() {
    m_pages.clear();
    m_layout.clear();
    m_pageCache.clear();
    m_inFlightZoom.clear();
    m_searchMatches.clear();
    m_matchesByPage.clear();
    m_activeMatchIndex = -1;
    m_annotations.clear();
    m_annotsByPageUid.clear();
    m_selectedAnnotId = -1;
    m_dragMode = DragMode::None;
    m_totalHeight = 0.0;
    m_maxPageWidth = 0.0;
    m_currentPage = 0;
    horizontalScrollBar()->setRange(0, 0);
    verticalScrollBar()->setRange(0, 0);
    viewport()->update();
}

void PdfView::setZoom(double zoom) {
    const double clamped = std::clamp(zoom, kMinZoom, kMaxZoom);
    m_zoomMode = ZoomMode::Custom;
    if (std::abs(clamped - m_zoom) < 0.001) {
        emit zoomChanged(m_zoom, m_zoomMode);
        return;
    }
    m_zoom = clamped;
    m_inFlightZoom.clear();
    recomputeLayout(true);
    viewport()->update();
    requestVisiblePages();
    emit zoomChanged(m_zoom, m_zoomMode);
}

void PdfView::setZoomMode(ZoomMode mode) {
    m_zoomMode = mode;
    updateAutoZoomIfNeeded();
    m_inFlightZoom.clear();
    recomputeLayout(true);
    viewport()->update();
    requestVisiblePages();
    emit zoomChanged(m_zoom, m_zoomMode);
}

void PdfView::zoomIn() {
    static constexpr double kSteps[] = {0.25, 0.33, 0.5, 0.67, 0.75, 0.9, 1.0, 1.1, 1.25, 1.5, 1.75, 2.0, 2.5, 3.0, 4.0};
    for (double step : kSteps) {
        if (step > m_zoom + 0.01) {
            setZoom(step);
            return;
        }
    }
    setZoom(kMaxZoom);
}

void PdfView::zoomOut() {
    static constexpr double kSteps[] = {4.0, 3.0, 2.5, 2.0, 1.75, 1.5, 1.25, 1.1, 1.0, 0.9, 0.75, 0.67, 0.5, 0.33, 0.25};
    for (double step : kSteps) {
        if (step < m_zoom - 0.01) {
            setZoom(step);
            return;
        }
    }
    setZoom(kMinZoom);
}

void PdfView::goToPage(int pageIndex) {
    if (m_layout.isEmpty()) {
        return;
    }
    const int clamped = std::clamp(pageIndex, 0, static_cast<int>(m_layout.size()) - 1);
    const int targetY = static_cast<int>(std::max(0.0, m_layout[clamped].yTop - kMarginPx * 0.5));
    verticalScrollBar()->setValue(targetY);
    if (m_currentPage != clamped) {
        m_currentPage = clamped;
        emit currentPageChanged(clamped);
    }
    requestVisiblePages();
    viewport()->update();
}

void PdfView::scrollToMatch(const SearchMatch& match) {
    if (match.pageIndex < 0 || match.pageIndex >= m_layout.size()) {
        return;
    }
    const PageLayout& pl = m_layout[match.pageIndex];
    const double scale = kPointsToDip * m_zoom;

    double targetY = pl.yTop - kMarginPx * 0.5;
    double targetX = horizontalScrollBar()->value();

    if (!match.rects.isEmpty()) {
        const QRectF r = match.rects.first();
        const double matchTop = pl.yTop + r.top() * scale;
        const double matchBottom = pl.yTop + r.bottom() * scale;
        const double viewH = viewport()->height();
        if (matchTop < verticalScrollBar()->value() || matchBottom > verticalScrollBar()->value() + viewH) {
            targetY = matchTop - viewH * 0.35;
        } else {
            targetY = verticalScrollBar()->value();
        }

        const double matchLeft = pageLeftX(pl) + r.left() * scale;
        const double matchRight = pageLeftX(pl) + r.right() * scale;
        const double viewW = viewport()->width();
        if (matchLeft < horizontalScrollBar()->value() || matchRight > horizontalScrollBar()->value() + viewW) {
            targetX = matchLeft - viewW * 0.25;
        }
    }

    verticalScrollBar()->setValue(static_cast<int>(std::max(0.0, targetY)));
    horizontalScrollBar()->setValue(static_cast<int>(std::max(0.0, targetX)));
    viewport()->update();
}

void PdfView::setEditTool(EditTool tool) {
    m_editTool = m_readOnly ? EditTool::Hand : tool;
    m_dragMode = DragMode::None;
    updateCursorForTool();
    viewport()->update();
}

void PdfView::setReadOnly(bool readOnly) {
    m_readOnly = readOnly;
    if (m_readOnly) {
        m_editTool = EditTool::Hand;
        m_selectedAnnotId = -1;
        m_dragMode = DragMode::None;
    }
    updateCursorForTool();
    viewport()->update();
}

void PdfView::setSelectedAnnotation(int annotationId) {
    m_selectedAnnotId = annotationId;
    viewport()->update();
}

void PdfView::updateCursorForTool() {
    if (m_readOnly) {
        viewport()->setCursor(Qt::ArrowCursor);
        return;
    }
    switch (m_editTool) {
    case EditTool::Hand:
        viewport()->setCursor(Qt::ArrowCursor);
        break;
    case EditTool::Highlight:
    case EditTool::PlaceSignature:
        viewport()->setCursor(Qt::CrossCursor);
        break;
    case EditTool::TextNote:
        viewport()->setCursor(Qt::PointingHandCursor);
        break;
    }
}

void PdfView::onPageRendered(const RenderedPage& rendered) {
    if (rendered.isThumbnail || rendered.sourcePageIndex < 0) {
        return;
    }

    const PageKey key{rendered.sourceDocId, rendered.sourcePageIndex};
    m_inFlightZoom.remove(key);

    if (rendered.image.isNull()) {
        return;
    }

    if (const auto* existing = m_pageCache.object(key)) {
        const double oldDelta = std::abs(existing->zoom - m_zoom);
        const double newDelta = std::abs(rendered.zoom - m_zoom);
        if (newDelta > oldDelta + 0.01) {
            return;
        }
    }

    const int cost = std::max(1, static_cast<int>(rendered.image.sizeInBytes()));
    auto* entry = new CachedPage{rendered.image, rendered.zoom, rendered.devicePixelRatio};
    m_pageCache.insert(key, entry, cost);

    const double currentDpr = devicePixelRatioF();
    if (std::abs(rendered.zoom - m_zoom) > 0.01 || std::abs(rendered.devicePixelRatio - currentDpr) > 0.05) {
        requestVisiblePages();
    }

    viewport()->update();
}

void PdfView::setSearchMatches(const QVector<SearchMatch>& matches, int activeMatchIndex) {
    m_searchMatches = matches;
    m_matchesByPage.clear();
    for (int i = 0; i < m_searchMatches.size(); ++i) {
        m_matchesByPage[m_searchMatches[i].pageIndex].append(i);
    }
    m_activeMatchIndex = activeMatchIndex;
    viewport()->update();
}

void PdfView::updateAutoZoomIfNeeded() {
    if (m_pages.isEmpty() || m_zoomMode == ZoomMode::Custom) {
        return;
    }

    const double availW = std::max(100.0, viewport()->width() - 2.0 * kMarginPx);
    const double availH = std::max(100.0, viewport()->height() - 2.0 * kMarginPx);

    const int refPage = std::clamp(m_currentPage, 0, static_cast<int>(m_pages.size()) - 1);
    const QSizeF ptSize = m_pages[refPage].sizePt;
    if (ptSize.width() <= 0 || ptSize.height() <= 0) {
        return;
    }

    const double dipW = ptSize.width() * kPointsToDip;
    const double dipH = ptSize.height() * kPointsToDip;

    double target = m_zoom;
    if (m_zoomMode == ZoomMode::FitWidth) {
        target = availW / dipW;
    } else if (m_zoomMode == ZoomMode::FitPage) {
        target = std::min(availW / dipW, availH / dipH);
    }

    m_zoom = std::clamp(target, kMinZoom, kMaxZoom);
}

void PdfView::recomputeLayout(bool preserveScrollAnchor) {
    double anchorRatio = 0.0;
    const int anchorPage = m_currentPage;
    if (preserveScrollAnchor && anchorPage >= 0 && anchorPage < m_layout.size()) {
        const PageLayout& oldPl = m_layout[anchorPage];
        if (oldPl.height > 0.0) {
            anchorRatio = (verticalScrollBar()->value() - oldPl.yTop) / oldPl.height;
        }
    }

    m_layout.resize(m_pages.size());
    const double scale = kPointsToDip * m_zoom;

    double y = kMarginPx;
    double maxW = 0.0;

    for (int i = 0; i < m_pages.size(); ++i) {
        const QSizeF pt = m_pages[i].sizePt;
        const double w = std::max(1.0, pt.width() * scale);
        const double h = std::max(1.0, pt.height() * scale);
        m_layout[i] = PageLayout{y, w, h};
        y += h + kPageGapPx;
        maxW = std::max(maxW, w);
    }

    m_totalHeight = m_layout.isEmpty() ? 0.0 : (y - kPageGapPx + kMarginPx);
    m_maxPageWidth = maxW;

    updateScrollBars();

    if (preserveScrollAnchor && anchorPage >= 0 && anchorPage < m_layout.size()) {
        const PageLayout& newPl = m_layout[anchorPage];
        const int newScrollY = static_cast<int>(std::round(newPl.yTop + anchorRatio * newPl.height));
        verticalScrollBar()->setValue(std::clamp(newScrollY, 0, verticalScrollBar()->maximum()));
    }
}

void PdfView::updateScrollBars() {
    const int viewW = viewport()->width();
    const int viewH = viewport()->height();

    const int maxV = std::max(0, static_cast<int>(std::ceil(m_totalHeight)) - viewH);
    verticalScrollBar()->setPageStep(viewH);
    verticalScrollBar()->setSingleStep(48);
    verticalScrollBar()->setRange(0, maxV);

    const double docW = m_maxPageWidth + 2.0 * kMarginPx;
    const int maxH = std::max(0, static_cast<int>(std::ceil(docW)) - viewW);
    horizontalScrollBar()->setPageStep(viewW);
    horizontalScrollBar()->setSingleStep(48);
    horizontalScrollBar()->setRange(0, maxH);
}

int PdfView::pageAtY(double docY) const {
    if (m_layout.isEmpty()) {
        return -1;
    }
    auto it = std::lower_bound(
        m_layout.begin(),
        m_layout.end(),
        docY,
        [](const PageLayout& pl, double y) { return (pl.yTop + pl.height) < y; }
    );
    if (it == m_layout.end()) {
        return static_cast<int>(m_layout.size()) - 1;
    }
    return static_cast<int>(it - m_layout.begin());
}

double PdfView::pageLeftX(const PageLayout& layout) const {
    const double contentW = std::max(static_cast<double>(viewport()->width()),
                                     m_maxPageWidth + 2.0 * kMarginPx);
    return (contentW - layout.width) * 0.5;
}

QRectF PdfView::pageScreenRect(int pageIndex) const {
    const PageLayout& pl = m_layout[pageIndex];
    return QRectF(
        pageLeftX(pl) - horizontalScrollBar()->value(),
        pl.yTop - verticalScrollBar()->value(),
        pl.width,
        pl.height
    );
}

int PdfView::pageIndexAtScreenPos(const QPointF& pos, QPointF* outPagePt) const {
    if (m_layout.isEmpty()) {
        return -1;
    }
    const double docY = pos.y() + verticalScrollBar()->value();
    const int idx = pageAtY(docY);
    if (idx < 0 || idx >= m_pages.size()) {
        return -1;
    }
    const QRectF pr = pageScreenRect(idx);
    if (!pr.contains(pos)) {
        return -1;
    }
    if (outPagePt) {
        const double scale = kPointsToDip * m_zoom;
        const QSizeF sz = m_pages[idx].sizePt;
        *outPagePt = QPointF(
            std::clamp((pos.x() - pr.left()) / scale, 0.0, sz.width()),
            std::clamp((pos.y() - pr.top()) / scale, 0.0, sz.height())
        );
    }
    return idx;
}

void PdfView::updateCurrentPageFromScroll() {
    if (m_layout.isEmpty()) {
        return;
    }
    const double centerY = verticalScrollBar()->value() + viewport()->height() * 0.35;
    const int newPage = std::clamp(pageAtY(centerY), 0, static_cast<int>(m_layout.size()) - 1);
    if (newPage != m_currentPage) {
        m_currentPage = newPage;
        emit currentPageChanged(newPage);
    }
}

bool PdfView::isCacheMatchFresh(const CachedPage* entry, double targetZoom, double targetDpr) const {
    if (!entry) {
        return false;
    }
    return std::abs(entry->zoom - targetZoom) <= 0.01 &&
           std::abs(entry->dpr - targetDpr) <= 0.05;
}

void PdfView::requestVisiblePages() {
    if (m_layout.isEmpty()) {
        return;
    }
    const double viewTop = verticalScrollBar()->value();
    const double viewBottom = viewTop + viewport()->height();

    const int first = std::max(0, pageAtY(viewTop) - 1);
    const int last = std::min(static_cast<int>(m_layout.size()) - 1, pageAtY(viewBottom) + 1);
    const double dpr = devicePixelRatioF();

    for (int i = first; i <= last; ++i) {
        const PageSlot& slot = m_pages[i];
        const PageKey key{slot.sourceDocId, slot.sourcePageIndex};
        const auto* cached = m_pageCache.object(key);
        if (isCacheMatchFresh(cached, m_zoom, dpr)) {
            continue;
        }
        const auto inflight = m_inFlightZoom.constFind(key);
        if (inflight != m_inFlightZoom.constEnd() && std::abs(inflight.value() - m_zoom) <= 0.01) {
            continue;
        }
        m_inFlightZoom.insert(key, m_zoom);
        emit pageRenderNeeded(slot.sourceDocId, slot.sourcePageIndex, m_zoom, dpr);
    }
}

const PdfAnnotation* PdfView::findAnnotationById(int id) const {
    for (const PdfAnnotation& a : m_annotations) {
        if (a.id == id) {
            return &a;
        }
    }
    return nullptr;
}

int PdfView::hitTestAnnotation(const QPointF& screenPos, DragMode* outHandle) const {
    if (outHandle) *outHandle = DragMode::None;
    const int pageIdx = pageIndexAtScreenPos(screenPos, nullptr);
    if (pageIdx < 0) {
        return -1;
    }
    const QRectF pr = pageScreenRect(pageIdx);
    const double scale = kPointsToDip * m_zoom;
    const auto indices = m_annotsByPageUid.value(m_pages[pageIdx].uid);

    // Hit-test topmost (last drawn) annotation first.
    for (int k = static_cast<int>(indices.size()) - 1; k >= 0; --k) {
        const PdfAnnotation& a = m_annotations[indices[k]];
        const QRectF sr(
            pr.left() + a.rectPt.left() * scale,
            pr.top() + a.rectPt.top() * scale,
            a.rectPt.width() * scale,
            a.rectPt.height() * scale
        );

        if (a.type == AnnotationType::Signature && a.id == m_selectedAnnotId) {
            constexpr double r = 8.0;
            auto nearCorner = [screenPos, r](const QPointF& c) {
                return std::abs(screenPos.x() - c.x()) <= r && std::abs(screenPos.y() - c.y()) <= r;
            };
            if (nearCorner(sr.topLeft()))     { if (outHandle) *outHandle = DragMode::ResizeSigTL; return a.id; }
            if (nearCorner(sr.topRight()))    { if (outHandle) *outHandle = DragMode::ResizeSigTR; return a.id; }
            if (nearCorner(sr.bottomRight())) { if (outHandle) *outHandle = DragMode::ResizeSigBR; return a.id; }
            if (nearCorner(sr.bottomLeft()))  { if (outHandle) *outHandle = DragMode::ResizeSigBL; return a.id; }
        }

        const QRectF hitRect = (a.type == AnnotationType::TextNote) ? sr.adjusted(-4, -4, 4, 4) : sr;
        if (hitRect.contains(screenPos)) {
            if (outHandle) *outHandle = DragMode::MoveAnnot;
            return a.id;
        }
    }
    return -1;
}

void PdfView::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(viewport());
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool isDark = palette().color(QPalette::Window).lightness() < 128;
    const QColor bgColor = isDark ? QColor(30, 32, 36) : QColor(228, 231, 236);
    const QColor shadowColor = isDark ? QColor(0, 0, 0, 120) : QColor(0, 0, 0, 38);
    const QColor borderColor = isDark ? QColor(65, 68, 76) : QColor(198, 203, 212);

    p.fillRect(viewport()->rect(), bgColor);

    if (m_layout.isEmpty()) {
        return;
    }

    const int scrollY = verticalScrollBar()->value();
    const int first = std::max(0, pageAtY(scrollY));
    const int last = std::min(static_cast<int>(m_layout.size()) - 1, pageAtY(scrollY + viewport()->height()));
    const double scale = kPointsToDip * m_zoom;

    for (int i = first; i <= last; ++i) {
        const PageSlot& slot = m_pages[i];
        const QRectF pageRect = pageScreenRect(i);

        p.fillRect(pageRect.translated(0, 3), shadowColor);
        p.fillRect(pageRect, Qt::white);

        const PageKey key{slot.sourceDocId, slot.sourcePageIndex};
        if (const auto* cached = m_pageCache.object(key)) {
            p.drawImage(pageRect, cached->image);
        }

        // Draw search highlights
        const auto matchIt = m_matchesByPage.constFind(i);
        if (matchIt != m_matchesByPage.constEnd()) {
            for (int matchIdx : matchIt.value()) {
                const bool isActive = (matchIdx == m_activeMatchIndex);
                const QColor fill = isActive ? QColor(255, 140, 0, 125) : QColor(255, 235, 59, 105);
                const QColor stroke = isActive ? QColor(230, 100, 0, 220) : QColor(210, 175, 0, 120);
                p.setBrush(fill);
                p.setPen(QPen(stroke, isActive ? 1.5 : 0.75));
                for (const QRectF& rPt : m_searchMatches[matchIdx].rects) {
                    const QRectF rScreen(
                        pageRect.left() + rPt.left() * scale,
                        pageRect.top() + rPt.top() * scale,
                        rPt.width() * scale,
                        rPt.height() * scale
                    );
                    p.drawRoundedRect(rScreen.adjusted(-1, -1, 1, 1), 2, 2);
                }
            }
        }

        // Draw user annotations (highlights, sticky notes, signatures)
        const auto annotIt = m_annotsByPageUid.constFind(slot.uid);
        if (annotIt != m_annotsByPageUid.constEnd()) {
            for (int aIdx : annotIt.value()) {
                const PdfAnnotation& a = m_annotations[aIdx];
                const bool draggingThis = (m_dragAnnotId == a.id && m_dragMode != DragMode::None);
                const QRectF rectPt = draggingThis ? m_dragPreviewRectPt : a.rectPt;
                const QRectF sr(
                    pageRect.left() + rectPt.left() * scale,
                    pageRect.top() + rectPt.top() * scale,
                    rectPt.width() * scale,
                    rectPt.height() * scale
                );

                if (a.type == AnnotationType::Highlight) {
                    QColor fill = a.color;
                    fill.setAlpha(105);
                    p.setBrush(fill);
                    p.setPen(a.id == m_selectedAnnotId
                                 ? QPen(QColor(37, 99, 235), 1.5, Qt::DashLine)
                                 : Qt::NoPen);
                    p.drawRoundedRect(sr, 2, 2);
                } else if (a.type == AnnotationType::TextNote) {
                    p.setBrush(QColor(253, 224, 71));
                    p.setPen(QPen(a.id == m_selectedAnnotId ? QColor(37, 99, 235) : QColor(180, 120, 0),
                                  a.id == m_selectedAnnotId ? 2.0 : 1.2));
                    p.drawRoundedRect(sr, 4, 4);
                    // Mini note lines glyph
                    p.setPen(QPen(QColor(120, 80, 0), 1.2));
                    const double pad = sr.width() * 0.24;
                    p.drawLine(QPointF(sr.left() + pad, sr.top() + sr.height() * 0.35),
                               QPointF(sr.right() - pad, sr.top() + sr.height() * 0.35));
                    p.drawLine(QPointF(sr.left() + pad, sr.top() + sr.height() * 0.55),
                               QPointF(sr.right() - pad, sr.top() + sr.height() * 0.55));
                    p.drawLine(QPointF(sr.left() + pad, sr.top() + sr.height() * 0.75),
                               QPointF(sr.right() - pad * 1.6, sr.top() + sr.height() * 0.75));
                } else if (a.type == AnnotationType::Signature) {
                    if (!a.signatureImage.isNull()) {
                        p.drawImage(sr, a.signatureImage);
                    }
                    if (a.id == m_selectedAnnotId) {
                        p.setBrush(Qt::NoBrush);
                        p.setPen(QPen(QColor(37, 99, 235), 1.5, Qt::DashLine));
                        p.drawRect(sr);
                        constexpr double hs = 7.0;
                        p.setBrush(Qt::white);
                        p.setPen(QPen(QColor(37, 99, 235), 1.5));
                        for (const QPointF& corner : {sr.topLeft(), sr.topRight(), sr.bottomRight(), sr.bottomLeft()}) {
                            p.drawRect(QRectF(corner.x() - hs * 0.5, corner.y() - hs * 0.5, hs, hs));
                        }
                    }
                }
            }
        }

        // In-progress highlight drag preview
        if (m_dragMode == DragMode::HighlightDraw && m_dragPageIndex == i) {
            const QRectF dragPt = QRectF(m_dragStartPt, m_dragCurrentPt).normalized();
            const QRectF dragScreen(
                pageRect.left() + dragPt.left() * scale,
                pageRect.top() + dragPt.top() * scale,
                dragPt.width() * scale,
                dragPt.height() * scale
            );
            p.setBrush(QColor(255, 235, 59, 115));
            p.setPen(QPen(QColor(200, 160, 0), 1.0, Qt::DashLine));
            p.drawRoundedRect(dragScreen, 2, 2);
        }

        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(borderColor, 1.0));
        p.drawRect(pageRect);
    }
}

void PdfView::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    if (m_zoomMode != ZoomMode::Custom) {
        const double prevZoom = m_zoom;
        updateAutoZoomIfNeeded();
        if (std::abs(m_zoom - prevZoom) > 0.005) {
            m_inFlightZoom.clear();
            emit zoomChanged(m_zoom, m_zoomMode);
        }
    }
    recomputeLayout(true);
    requestVisiblePages();
}

void PdfView::scrollContentsBy(int /*dx*/, int /*dy*/) {
    updateCurrentPageFromScroll();
    requestVisiblePages();
    viewport()->update();
}

void PdfView::wheelEvent(QWheelEvent* event) {
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        const int delta = event->angleDelta().y();
        if (delta > 0) {
            setZoom(m_zoom * 1.15);
        } else if (delta < 0) {
            setZoom(m_zoom / 1.15);
        }
        event->accept();
        return;
    }
    QAbstractScrollArea::wheelEvent(event);
}

void PdfView::keyPressEvent(QKeyEvent* event) {
    if (!m_readOnly && (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && m_selectedAnnotId > 0) {
        emit annotationDeleteRequested(m_selectedAnnotId);
        event->accept();
        return;
    }

    switch (event->key()) {
    case Qt::Key_PageDown:
        verticalScrollBar()->setValue(verticalScrollBar()->value() + static_cast<int>(viewport()->height() * 0.9));
        event->accept();
        return;
    case Qt::Key_PageUp:
        verticalScrollBar()->setValue(verticalScrollBar()->value() - static_cast<int>(viewport()->height() * 0.9));
        event->accept();
        return;
    case Qt::Key_Home:
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
            goToPage(0);
            event->accept();
            return;
        }
        break;
    case Qt::Key_End:
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
            goToPage(pageCount() - 1);
            event->accept();
            return;
        }
        break;
    default:
        break;
    }
    QAbstractScrollArea::keyPressEvent(event);
}

void PdfView::mousePressEvent(QMouseEvent* event) {
    if (m_readOnly || event->button() != Qt::LeftButton || m_pages.isEmpty()) {
        QAbstractScrollArea::mousePressEvent(event);
        return;
    }

    QPointF pagePt;
    const int pageIdx = pageIndexAtScreenPos(event->position(), &pagePt);
    if (pageIdx < 0) {
        m_selectedAnnotId = -1;
        viewport()->update();
        return;
    }

    const int pageUid = m_pages[pageIdx].uid;

    if (m_editTool == EditTool::Highlight) {
        m_dragMode = DragMode::HighlightDraw;
        m_dragPageIndex = pageIdx;
        m_dragStartPt = pagePt;
        m_dragCurrentPt = pagePt;
        event->accept();
        return;
    }

    if (m_editTool == EditTool::TextNote) {
        emit textNoteRequested(pageUid, pagePt);
        event->accept();
        return;
    }

    if (m_editTool == EditTool::PlaceSignature) {
        emit signaturePlaceRequested(pageUid, pagePt);
        event->accept();
        return;
    }

    // Hand tool: select / drag / resize annotations
    DragMode handle = DragMode::None;
    const int hitId = hitTestAnnotation(event->position(), &handle);
    m_selectedAnnotId = hitId;
    if (hitId > 0) {
        if (const PdfAnnotation* a = findAnnotationById(hitId)) {
            m_dragMode = handle;
            m_dragPageIndex = pageIdx;
            m_dragAnnotId = hitId;
            m_dragStartPt = pagePt;
            m_dragOrigRectPt = a->rectPt;
            m_dragPreviewRectPt = a->rectPt;
        }
    }
    viewport()->update();
}

void PdfView::mouseMoveEvent(QMouseEvent* event) {
    if (m_readOnly || m_pages.isEmpty()) {
        return;
    }

    if (m_dragMode == DragMode::None) {
        // Show helpful tooltip when hovering over a sticky note
        if (m_editTool == EditTool::Hand) {
            const int hitId = hitTestAnnotation(event->position(), nullptr);
            if (hitId > 0) {
                if (const PdfAnnotation* a = findAnnotationById(hitId); a && a->type == AnnotationType::TextNote && !a->text.isEmpty()) {
                    QToolTip::showText(event->globalPosition().toPoint(), a->text, viewport());
                }
            }
        }
        return;
    }

    if (m_dragPageIndex < 0 || m_dragPageIndex >= m_pages.size()) {
        return;
    }

    const QRectF pr = pageScreenRect(m_dragPageIndex);
    const double scale = kPointsToDip * m_zoom;
    const QSizeF sz = m_pages[m_dragPageIndex].sizePt;
    const QPointF pt(
        std::clamp((event->position().x() - pr.left()) / scale, 0.0, sz.width()),
        std::clamp((event->position().y() - pr.top()) / scale, 0.0, sz.height())
    );

    if (m_dragMode == DragMode::HighlightDraw) {
        m_dragCurrentPt = pt;
        viewport()->update();
        return;
    }

    if (m_dragMode == DragMode::MoveAnnot) {
        const QPointF delta = pt - m_dragStartPt;
        QRectF moved = m_dragOrigRectPt.translated(delta);
        moved.moveLeft(std::clamp(moved.left(), 0.0, std::max(0.0, sz.width() - moved.width())));
        moved.moveTop(std::clamp(moved.top(), 0.0, std::max(0.0, sz.height() - moved.height())));
        m_dragPreviewRectPt = moved;
        viewport()->update();
        return;
    }

    // Corner resize for signature annotations (preserve aspect ratio)
    const double aspect = m_dragOrigRectPt.height() > 0.0
                              ? (m_dragOrigRectPt.width() / m_dragOrigRectPt.height())
                              : 1.0;
    QRectF r = m_dragOrigRectPt;
    constexpr double kMinW = 24.0;
    double newW = r.width();

    if (m_dragMode == DragMode::ResizeSigBR || m_dragMode == DragMode::ResizeSigTR) {
        newW = std::max(kMinW, pt.x() - r.left());
        const double newH = newW / aspect;
        r.setRight(std::min(sz.width(), r.left() + newW));
        if (m_dragMode == DragMode::ResizeSigBR) {
            r.setBottom(std::min(sz.height(), r.top() + newH));
        } else {
            r.setTop(std::max(0.0, r.bottom() - newH));
        }
    } else {
        newW = std::max(kMinW, r.right() - pt.x());
        const double newH = newW / aspect;
        r.setLeft(std::max(0.0, r.right() - newW));
        if (m_dragMode == DragMode::ResizeSigBL) {
            r.setBottom(std::min(sz.height(), r.top() + newH));
        } else {
            r.setTop(std::max(0.0, r.bottom() - newH));
        }
    }
    m_dragPreviewRectPt = r;
    viewport()->update();
}

void PdfView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || m_dragMode == DragMode::None) {
        QAbstractScrollArea::mouseReleaseEvent(event);
        return;
    }

    const DragMode finishedMode = m_dragMode;
    const int pageIdx = m_dragPageIndex;
    const int annotId = m_dragAnnotId;
    m_dragMode = DragMode::None;
    m_dragAnnotId = -1;

    if (finishedMode == DragMode::HighlightDraw && pageIdx >= 0 && pageIdx < m_pages.size()) {
        const QRectF rectPt = QRectF(m_dragStartPt, m_dragCurrentPt).normalized();
        if (rectPt.width() >= 4.0 && rectPt.height() >= 4.0) {
            emit highlightRequested(m_pages[pageIdx].uid, rectPt);
        }
        viewport()->update();
        return;
    }

    if (annotId > 0 && m_dragPreviewRectPt != m_dragOrigRectPt) {
        emit annotationMoveResized(annotId, m_dragOrigRectPt, m_dragPreviewRectPt);
    }
    viewport()->update();
}

void PdfView::mouseDoubleClickEvent(QMouseEvent* event) {
    if (m_readOnly || event->button() != Qt::LeftButton) {
        QAbstractScrollArea::mouseDoubleClickEvent(event);
        return;
    }
    const int hitId = hitTestAnnotation(event->position(), nullptr);
    if (hitId > 0) {
        if (const PdfAnnotation* a = findAnnotationById(hitId); a && a->type == AnnotationType::TextNote) {
            emit annotationEditRequested(hitId);
            event->accept();
            return;
        }
    }
    QAbstractScrollArea::mouseDoubleClickEvent(event);
}

void PdfView::contextMenuEvent(QContextMenuEvent* event) {
    if (m_readOnly) {
        return;
    }
    const int hitId = hitTestAnnotation(event->pos(), nullptr);
    if (hitId <= 0) {
        return;
    }
    m_selectedAnnotId = hitId;
    viewport()->update();

    const PdfAnnotation* a = findAnnotationById(hitId);
    if (!a) {
        return;
    }

    QMenu menu(this);
    if (a->type == AnnotationType::TextNote) {
        menu.addAction(tr("Edit Note…"), this, [this, hitId]() { emit annotationEditRequested(hitId); });
    }
    menu.addAction(tr("Delete Annotation"), this, [this, hitId]() { emit annotationDeleteRequested(hitId); });
    menu.exec(event->globalPos());
}

} // namespace QuickView::Pdf
