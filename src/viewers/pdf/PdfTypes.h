#pragma once

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QMetaType>
#include <QPair>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVector>
#include <cstdint>

namespace QuickView::Pdf {

using PageKey = QPair<int, int>; // (sourceDocId, sourcePageIndex)

struct PageSlot {
    int uid = 0;
    int sourceDocId = 0;
    int sourcePageIndex = 0;
    QSizeF sizePt;
};

enum class AnnotationType {
    Highlight,
    TextNote,
    Signature
};

struct PdfAnnotation {
    int id = 0;
    int pageUid = 0;
    AnnotationType type = AnnotationType::Highlight;
    QRectF rectPt;            // Bounding rect in page PDF points (top-left origin)
    QVector<QRectF> quadsPt;  // Highlight quads in page PDF points (top-left origin)
    QColor color = QColor(255, 235, 59);
    QString text;             // Text note body
    QByteArray signaturePng;  // Encoded PNG bytes for lossless PDF embedding
    QImage signatureImage;    // Cached decoded image for fast viewport painting
};

struct SearchMatch {
    int pageIndex = -1;       // Logical page index in the current document order
    int pageUid = 0;
    QVector<QRectF> rects;    // Match rects in page PDF points (top-left origin)
};

struct DocumentInfo {
    int pageCount = 0;
    QVector<QSizeF> pageSizesPt;
    QString title;
    QString author;
    bool isEncrypted = false;
    bool needsPassword = false;
};

struct MergedSourceInfo {
    int sourceDocId = -1;
    QString filePath;
    QVector<QSizeF> pageSizesPt;
    QString errorMessage;
};

struct RenderedPage {
    uint64_t requestId = 0;
    int sourceDocId = 0;
    int sourcePageIndex = -1;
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

struct PdfExportRequest {
    QString destinationPath;
    bool overwriteInPlace = false;
    QVector<PageSlot> pages;
    QVector<PdfAnnotation> annotations;
};

struct ExportResult {
    bool ok = false;
    QString destinationPath;
    bool reopenedInPlace = false;
    DocumentInfo reopenedInfo;
    QString errorMessage;
};

} // namespace QuickView::Pdf

Q_DECLARE_METATYPE(QuickView::Pdf::PageSlot)
Q_DECLARE_METATYPE(QuickView::Pdf::PdfAnnotation)
Q_DECLARE_METATYPE(QuickView::Pdf::DocumentInfo)
Q_DECLARE_METATYPE(QuickView::Pdf::MergedSourceInfo)
Q_DECLARE_METATYPE(QuickView::Pdf::RenderedPage)
Q_DECLARE_METATYPE(QuickView::Pdf::SearchResult)
Q_DECLARE_METATYPE(QuickView::Pdf::SearchMatch)
Q_DECLARE_METATYPE(QuickView::Pdf::PdfExportRequest)
Q_DECLARE_METATYPE(QuickView::Pdf::ExportResult)
