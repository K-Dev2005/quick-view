#pragma once

#include "viewers/pdf/PdfTypes.h"

#include <QAbstractListModel>
#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QSizeF>
#include <QVector>

namespace QuickView::Pdf {

class PdfThumbnailModel final : public QAbstractListModel {
    Q_OBJECT

public:
    explicit PdfThumbnailModel(QObject* parent = nullptr);

    void setPageSizes(const QVector<QSizeF>& pageSizesPt);
    void clear();
    void onThumbnailRendered(const RenderedPage& rendered);

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;

    static constexpr int kThumbnailWidthPx = 112;

signals:
    void thumbnailRequested(int pageIndex, double zoom, double dpr) const;

private:
    QVector<QSizeF> m_pageSizesPt;
    mutable QHash<int, QPixmap> m_cache;
    mutable QSet<int> m_requested;
};

} // namespace QuickView::Pdf
