#pragma once

#include <QImage>
#include <QMetaType>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVector>
#include <cstdint>

namespace QuickView::Pdf {

struct SearchMatch {
    int pageIndex = -1;
    // Match quads stored as bounding rects in page PDF points (top-left origin after mediabox adjustment).
    QVector<QRectF> rects;
};

struct DocumentInfo {
    int pageCount = 0;
    QVector<QSizeF> pageSizesPt; // Unzoomed page sizes in PDF points (1/72 in)
    QString title;
    QString author;
    bool isEncrypted = false;
    bool needsPassword = false;
};

struct RenderedPage {
    uint64_t requestId = 0;
    int pageIndex = -1;
    double zoom = 1.0;
    double devicePixelRatio = 1.0;
    QImage image;
    bool isThumbnail = false;
    QString errorMessage;
};

struct SearchResult {
    uint64_t searchId = 0;
    QString query;
    QVector<SearchMatch> matches;
    bool cancelled = false;
    QString errorMessage;
};

} // namespace QuickView::Pdf

Q_DECLARE_METATYPE(QuickView::Pdf::DocumentInfo)
Q_DECLARE_METATYPE(QuickView::Pdf::RenderedPage)
Q_DECLARE_METATYPE(QuickView::Pdf::SearchResult)
Q_DECLARE_METATYPE(QuickView::Pdf::SearchMatch)
