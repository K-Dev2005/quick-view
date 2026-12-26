#include "viewers/pdf/PdfThumbnailModel.h"

#include <QDataStream>
#include <QIODevice>
#include <QMimeData>
#include <QPainter>
#include <QSize>
#include <algorithm>

namespace QuickView::Pdf {

namespace {
constexpr const char* kPageRowMimeType = "application/x-quickview-pdf-page-row";
}

PdfThumbnailModel::PdfThumbnailModel(QObject* parent)
    : QAbstractListModel(parent) {}

void PdfThumbnailModel::setPages(const QVector<PageSlot>& pages) {
    // Keep existing cached thumbnails when pages are simply reordered/deleted/merged.
    QSet<PageKey> liveKeys;
    for (const PageSlot& slot : pages) {
        liveKeys.insert(PageKey{slot.sourceDocId, slot.sourcePageIndex});
    }
    for (auto it = m_cache.begin(); it != m_cache.end(); ) {
        if (!liveKeys.contains(it.key())) {
            it = m_cache.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = m_requested.begin(); it != m_requested.end(); ) {
        if (!liveKeys.contains(*it)) {
            it = m_requested.erase(it);
        } else {
            ++it;
        }
    }

    beginResetModel();
    m_pages = pages;
    endResetModel();
}

void PdfThumbnailModel::setAnnotatedPageUids(const QSet<int>& uids) {
    if (m_annotatedPageUids == uids) {
        return;
    }
    m_annotatedPageUids = uids;
    if (!m_pages.isEmpty()) {
        emit dataChanged(index(0, 0), index(static_cast<int>(m_pages.size()) - 1, 0), {Qt::DisplayRole});
    }
}

void PdfThumbnailModel::setReorderEnabled(bool enabled) {
    m_reorderEnabled = enabled;
}

void PdfThumbnailModel::clear() {
    beginResetModel();
    m_pages.clear();
    m_annotatedPageUids.clear();
    m_cache.clear();
    m_requested.clear();
    endResetModel();
}

void PdfThumbnailModel::onThumbnailRendered(const RenderedPage& rendered) {
    if (!rendered.isThumbnail || rendered.image.isNull()) {
        return;
    }
    const PageKey key{rendered.sourceDocId, rendered.sourcePageIndex};
    m_requested.remove(key);
    m_cache.insert(key, QPixmap::fromImage(rendered.image));

    for (int row = 0; row < m_pages.size(); ++row) {
        const PageSlot& slot = m_pages[row];
        if (slot.sourceDocId == rendered.sourceDocId && slot.sourcePageIndex == rendered.sourcePageIndex) {
            const QModelIndex idx = index(row, 0);
            emit dataChanged(idx, idx, {Qt::DecorationRole});
        }
    }
}

int PdfThumbnailModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(m_pages.size());
}

QVariant PdfThumbnailModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_pages.size()) {
        return {};
    }

    const PageSlot& slot = m_pages[index.row()];
    const QSizeF pt = slot.sizePt;
    const double aspect = (pt.width() > 0.0 && pt.height() > 0.0) ? (pt.height() / pt.width()) : 1.414;
    const int thumbW = kThumbnailWidthPx;
    const int thumbH = std::clamp(static_cast<int>(thumbW * aspect), 60, 200);

    switch (role) {
    case Qt::DisplayRole: {
        const bool hasAnnots = m_annotatedPageUids.contains(slot.uid);
        return hasAnnots
                   ? QStringLiteral("%1 •").arg(index.row() + 1)
                   : QString::number(index.row() + 1);
    }
    case Qt::TextAlignmentRole:
        return static_cast<int>(Qt::AlignHCenter | Qt::AlignTop);
    case Qt::SizeHintRole:
        return QSize(thumbW + 24, thumbH + 28);
    case Qt::DecorationRole: {
        const PageKey key{slot.sourceDocId, slot.sourcePageIndex};
        const auto it = m_cache.constFind(key);
        if (it != m_cache.constEnd()) {
            return it.value();
        }
        if (!m_requested.contains(key) && pt.width() > 0.0) {
            m_requested.insert(key);
            const double baseDipW = pt.width() * (96.0 / 72.0);
            const double thumbZoom = std::max(0.05, thumbW / std::max(1.0, baseDipW));
            emit thumbnailRequested(slot.sourceDocId, slot.sourcePageIndex, thumbZoom, 1.0);
        }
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

Qt::ItemFlags PdfThumbnailModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags f = QAbstractListModel::flags(index);
    if (!m_reorderEnabled) {
        return f;
    }
    if (index.isValid()) {
        return f | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled;
    }
    return f | Qt::ItemIsDropEnabled;
}

Qt::DropActions PdfThumbnailModel::supportedDropActions() const {
    return m_reorderEnabled ? Qt::MoveAction : Qt::IgnoreAction;
}

QStringList PdfThumbnailModel::mimeTypes() const {
    return {QString::fromLatin1(kPageRowMimeType)};
}

QMimeData* PdfThumbnailModel::mimeData(const QModelIndexList& indexes) const {
    if (indexes.isEmpty() || !indexes.first().isValid()) {
        return nullptr;
    }
    auto* mime = new QMimeData();
    QByteArray encoded;
    QDataStream ds(&encoded, QIODevice::WriteOnly);
    ds << indexes.first().row();
    mime->setData(QString::fromLatin1(kPageRowMimeType), encoded);
    return mime;
}

bool PdfThumbnailModel::dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int /*column*/,
                                     const QModelIndex& parent) {
    if (!m_reorderEnabled || action != Qt::MoveAction || !data ||
        !data->hasFormat(QString::fromLatin1(kPageRowMimeType))) {
        return false;
    }

    int fromRow = -1;
    QByteArray encoded = data->data(QString::fromLatin1(kPageRowMimeType));
    QDataStream ds(&encoded, QIODevice::ReadOnly);
    ds >> fromRow;

    if (fromRow < 0 || fromRow >= m_pages.size()) {
        return false;
    }

    int targetRow = row;
    if (targetRow == -1) {
        targetRow = parent.isValid() ? parent.row() : static_cast<int>(m_pages.size()) - 1;
    } else if (targetRow > fromRow) {
        targetRow -= 1;
    }
    targetRow = std::clamp(targetRow, 0, static_cast<int>(m_pages.size()) - 1);

    if (fromRow != targetRow) {
        emit movePageRequested(fromRow, targetRow);
    }
    return true;
}

} // namespace QuickView::Pdf
