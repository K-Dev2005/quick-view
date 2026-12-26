#include "viewers/pdf/PdfThumbnailModel.h"

#include <QPainter>
#include <QSize>
#include <algorithm>

namespace QuickView::Pdf {

PdfThumbnailModel::PdfThumbnailModel(QObject* parent)
    : QAbstractListModel(parent) {}

void PdfThumbnailModel::setPageSizes(const QVector<QSizeF>& pageSizesPt) {
    beginResetModel();
    m_pageSizesPt = pageSizesPt;
    m_cache.clear();
    m_requested.clear();
    endResetModel();
}

void PdfThumbnailModel::clear() {
    beginResetModel();
    m_pageSizesPt.clear();
    m_cache.clear();
    m_requested.clear();
    endResetModel();
}

void PdfThumbnailModel::onThumbnailRendered(const RenderedPage& rendered) {
    if (!rendered.isThumbnail || rendered.pageIndex < 0 || rendered.pageIndex >= m_pageSizesPt.size()) {
        return;
    }
    m_requested.remove(rendered.pageIndex);
    if (rendered.image.isNull()) {
        return;
    }

    m_cache.insert(rendered.pageIndex, QPixmap::fromImage(rendered.image));
    const QModelIndex idx = index(rendered.pageIndex, 0);
    emit dataChanged(idx, idx, {Qt::DecorationRole});
}

int PdfThumbnailModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(m_pageSizesPt.size());
}

QVariant PdfThumbnailModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_pageSizesPt.size()) {
        return {};
    }

    const int pageIdx = index.row();
    const QSizeF pt = m_pageSizesPt[pageIdx];
    const double aspect = (pt.width() > 0.0 && pt.height() > 0.0) ? (pt.height() / pt.width()) : 1.414;
    const int thumbW = kThumbnailWidthPx;
    const int thumbH = std::clamp(static_cast<int>(thumbW * aspect), 60, 200);

    switch (role) {
    case Qt::DisplayRole:
        return QString::number(pageIdx + 1);
    case Qt::TextAlignmentRole:
        return static_cast<int>(Qt::AlignHCenter | Qt::AlignTop);
    case Qt::SizeHintRole:
        return QSize(thumbW + 24, thumbH + 28);
    case Qt::DecorationRole: {
        const auto it = m_cache.constFind(pageIdx);
        if (it != m_cache.constEnd()) {
            return it.value();
        }
        if (!m_requested.contains(pageIdx) && pt.width() > 0.0) {
            m_requested.insert(pageIdx);
            // PdfDocumentWorker uses base scale 96/72 = 1.3333 px per pt at zoom=1.0
            const double baseDipW = pt.width() * (96.0 / 72.0);
            const double thumbZoom = std::max(0.05, thumbW / std::max(1.0, baseDipW));
            emit thumbnailRequested(pageIdx, thumbZoom, 1.0);
        }
        // Lightweight white page placeholder while thumbnail renders off-thread
        QPixmap placeholder(thumbW, thumbH);
        placeholder.fill(Qt::white);
        QPainter p(&placeholder);
        p.setPen(QColor(200, 205, 214));
        p.drawRect(0, 0, thumbW - 1, thumbH - 1);
        return placeholder;
    }
    default:
        return {};
    }
}

} // namespace QuickView::Pdf
