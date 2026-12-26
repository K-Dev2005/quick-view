#pragma once

#include "viewers/pdf/PdfTypes.h"

#include <QAbstractListModel>
#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QVector>

namespace QuickView::Pdf {

class PdfThumbnailModel final : public QAbstractListModel {
    Q_OBJECT

public:
    explicit PdfThumbnailModel(QObject* parent = nullptr);

    void setPages(const QVector<PageSlot>& pages);
    void setAnnotatedPageUids(const QSet<int>& uids);
    void setReorderEnabled(bool enabled);
    void clear();
    void onThumbnailRendered(const RenderedPage& rendered);

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    [[nodiscard]] Qt::DropActions supportedDropActions() const override;
    [[nodiscard]] QStringList mimeTypes() const override;
    [[nodiscard]] QMimeData* mimeData(const QModelIndexList& indexes) const override;
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                      const QModelIndex& parent) override;

    static constexpr int kThumbnailWidthPx = 112;

signals:
    void thumbnailRequested(int sourceDocId, int sourcePageIndex, double zoom, double dpr) const;
    void movePageRequested(int fromIndex, int toIndex);

private:
    QVector<PageSlot> m_pages;
    QSet<int> m_annotatedPageUids;
    bool m_reorderEnabled = true;
    mutable QHash<PageKey, QPixmap> m_cache;
    mutable QSet<PageKey> m_requested;
};

} // namespace QuickView::Pdf
