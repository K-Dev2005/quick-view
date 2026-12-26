#include "viewers/pdf/PdfView.h"

#include <QKeyEvent>
#include <QPainter>
#include <QPalette>
#include <QScrollBar>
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
    setFocusPolicy(Qt::StrongFocus);
}

void PdfView::setDocumentGeometry(const QVector<QSizeF>& pageSizesPt) {
    m_pageSizesPt = pageSizesPt;
    m_pageCache.clear();
    m_inFlightZoom.clear();
    m_searchMatches.clear();
    m_matchesByPage.clear();
    m_activeMatchIndex = -1;
    m_currentPage = 0;

    horizontalScrollBar()->setValue(0);
    verticalScrollBar()->setValue(0);

    updateAutoZoomIfNeeded();
    recomputeLayout(false);
    viewport()->update();
    requestVisiblePages();

    if (!m_pageSizesPt.isEmpty()) {
        emit currentPageChanged(0);
    }
    emit zoomChanged(m_zoom, m_zoomMode);
}

void PdfView::clearDocument() {
    m_pageSizesPt.clear();
    m_layout.clear();
    m_pageCache.clear();
    m_inFlightZoom.clear();
    m_searchMatches.clear();
    m_matchesByPage.clear();
    m_activeMatchIndex = -1;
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

void PdfView::onPageRendered(const RenderedPage& rendered) {
    if (rendered.isThumbnail || rendered.pageIndex < 0 || rendered.pageIndex >= m_pageSizesPt.size()) {
        return;
    }

    m_inFlightZoom.remove(rendered.pageIndex);

    if (rendered.image.isNull()) {
        return;
    }

    // Store in cache even if zoom slightly changed so it can serve as a scaled placeholder,
    // but only overwrite if closer to current zoom.
    if (const auto* existing = m_pageCache.object(rendered.pageIndex)) {
        const double oldDelta = std::abs(existing->zoom - m_zoom);
        const double newDelta = std::abs(rendered.zoom - m_zoom);
        if (newDelta > oldDelta + 0.01) {
            return;
        }
    }

    const int cost = std::max(1, static_cast<int>(rendered.image.sizeInBytes()));
    auto* entry = new CachedPage{rendered.image, rendered.zoom, rendered.devicePixelRatio};
    m_pageCache.insert(rendered.pageIndex, entry, cost);

    // If zoom changed while this was rendering, request the fresh resolution right away.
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
    if (m_pageSizesPt.isEmpty() || m_zoomMode == ZoomMode::Custom) {
        return;
    }

    const double availW = std::max(100.0, viewport()->width() - 2.0 * kMarginPx);
    const double availH = std::max(100.0, viewport()->height() - 2.0 * kMarginPx);

    const int refPage = std::clamp(m_currentPage, 0, static_cast<int>(m_pageSizesPt.size()) - 1);
    const QSizeF ptSize = m_pageSizesPt[refPage];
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
    int anchorPage = m_currentPage;
    if (preserveScrollAnchor && anchorPage >= 0 && anchorPage < m_layout.size()) {
        const PageLayout& oldPl = m_layout[anchorPage];
        if (oldPl.height > 0.0) {
            anchorRatio = (verticalScrollBar()->value() - oldPl.yTop) / oldPl.height;
        }
    }

    m_layout.resize(m_pageSizesPt.size());
    const double scale = kPointsToDip * m_zoom;

    double y = kMarginPx;
    double maxW = 0.0;

    for (int i = 0; i < m_pageSizesPt.size(); ++i) {
        const QSizeF pt = m_pageSizesPt[i];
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

    const int first = std::max(0, pageAtY(viewTop) - 1); // 1 page prefetch above
    const int last = std::min(static_cast<int>(m_layout.size()) - 1, pageAtY(viewBottom) + 1); // 1 below
    const double dpr = devicePixelRatioF();

    for (int i = first; i <= last; ++i) {
        const auto* cached = m_pageCache.object(i);
        if (isCacheMatchFresh(cached, m_zoom, dpr)) {
            continue;
        }
        const auto inflight = m_inFlightZoom.constFind(i);
        if (inflight != m_inFlightZoom.constEnd() && std::abs(inflight.value() - m_zoom) <= 0.01) {
            continue;
        }
        m_inFlightZoom.insert(i, m_zoom);
        emit pageRenderNeeded(i, m_zoom, dpr);
    }
}

void PdfView::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(viewport());
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const bool isDark = palette().color(QPalette::Window).lightness() < 128;
    const QColor bgColor = isDark ? QColor(30, 32, 36) : QColor(228, 231, 236);
    const QColor shadowColor = isDark ? QColor(0, 0, 0, 120) : QColor(0, 0, 0, 38);
    const QColor borderColor = isDark ? QColor(65, 68, 76) : QColor(198, 203, 212);

    p.fillRect(viewport()->rect(), bgColor);

    if (m_layout.isEmpty()) {
        return;
    }

    const int scrollX = horizontalScrollBar()->value();
    const int scrollY = verticalScrollBar()->value();
    const double viewTop = scrollY;
    const double viewBottom = scrollY + viewport()->height();

    const int first = std::max(0, pageAtY(viewTop));
    const int last = std::min(static_cast<int>(m_layout.size()) - 1, pageAtY(viewBottom));
    const double scale = kPointsToDip * m_zoom;

    for (int i = first; i <= last; ++i) {
        const PageLayout& pl = m_layout[i];
        const QRectF pageRect(pageLeftX(pl) - scrollX, pl.yTop - scrollY, pl.width, pl.height);

        // Subtle drop shadow & white paper background
        p.fillRect(pageRect.translated(0, 3), shadowColor);
        p.fillRect(pageRect, Qt::white);

        if (const auto* cached = m_pageCache.object(i)) {
            p.drawImage(pageRect, cached->image);
        }

        // Draw search highlights for this page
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

} // namespace QuickView::Pdf
