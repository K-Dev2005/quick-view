#include "viewers/pdf/PdfDocumentWorker.h"

extern "C" {
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
}

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace QuickView::Pdf {

namespace {
constexpr size_t kMuPdfStoreBytes = 64u * 1024u * 1024u; // 64 MB store limit
constexpr double kPointsToDip = 96.0 / 72.0;
constexpr int kMaxRenderDimensionPx = 8192;
constexpr int kMaxHitsPerPage = 256;

// Plain-C helpers keep C++ objects out of frames containing fz_try / setjmp (avoids C4611).
int initMuPdfHandlers(fz_context* ctx) {
    int err = 0;
    fz_var(err);
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
    } fz_catch(ctx) {
        err = 1;
    }
    return err;
}

fz_document* openDocSafe(fz_context* ctx, const char* utf8Path, char* errBuf, size_t errBufSize) {
    fz_document* doc = nullptr;
    fz_var(doc);
    fz_try(ctx) {
        doc = fz_open_document(ctx, utf8Path);
    } fz_catch(ctx) {
        doc = nullptr;
        const char* msg = fz_caught_message(ctx);
        if (msg && errBuf && errBufSize > 0) {
            std::strncpy(errBuf, msg, errBufSize - 1);
            errBuf[errBufSize - 1] = '\0';
        }
    }
    return doc;
}

int checkAuthSafe(fz_context* ctx, fz_document* doc, const char* utf8Password,
                  int* outEncrypted, int* outNeedsPwd, int* outAuthFailed,
                  char* errBuf, size_t errBufSize) {
    int err = 0;
    int enc = 0;
    int needs = 0;
    int failed = 0;
    fz_var(err);
    fz_var(enc);
    fz_var(needs);
    fz_var(failed);
    fz_try(ctx) {
        if (fz_needs_password(ctx, doc)) {
            enc = 1;
            if (!utf8Password || utf8Password[0] == '\0') {
                needs = 1;
            } else if (!fz_authenticate_password(ctx, doc, utf8Password)) {
                needs = 1;
                failed = 1;
            }
        }
    } fz_catch(ctx) {
        err = 1;
        const char* msg = fz_caught_message(ctx);
        if (msg && errBuf && errBufSize > 0) {
            std::strncpy(errBuf, msg, errBufSize - 1);
            errBuf[errBufSize - 1] = '\0';
        }
    }
    *outEncrypted = enc;
    *outNeedsPwd = needs;
    *outAuthFailed = failed;
    return err;
}

int countPagesSafe(fz_context* ctx, fz_document* doc, char* errBuf, size_t errBufSize) {
    int count = -1;
    fz_var(count);
    fz_try(ctx) {
        count = fz_count_pages(ctx, doc);
    } fz_catch(ctx) {
        count = -1;
        const char* msg = fz_caught_message(ctx);
        if (msg && errBuf && errBufSize > 0) {
            std::strncpy(errBuf, msg, errBufSize - 1);
            errBuf[errBufSize - 1] = '\0';
        }
    }
    return count;
}

void readPageSizeSafe(fz_context* ctx, fz_document* doc, int pageIndex, float* outW, float* outH) {
    float w = 612.0f;
    float h = 792.0f;
    fz_page* page = nullptr;
    fz_var(page);
    fz_var(w);
    fz_var(h);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, pageIndex);
        const fz_rect bounds = fz_bound_page(ctx, page);
        w = bounds.x1 - bounds.x0;
        h = bounds.y1 - bounds.y0;
        if (w < 1.0f) w = 1.0f;
        if (h < 1.0f) h = 1.0f;
    } fz_always(ctx) {
        if (page) fz_drop_page(ctx, page);
    } fz_catch(ctx) {
        w = 612.0f;
        h = 792.0f;
    }
    *outW = w;
    *outH = h;
}

int readMetaSafe(fz_context* ctx, fz_document* doc, const char* key, char* buf, size_t bufSize) {
    int len = 0;
    fz_var(len);
    fz_try(ctx) {
        len = fz_lookup_metadata(ctx, doc, key, buf, bufSize);
    } fz_catch(ctx) {
        len = 0;
    }
    return len;
}

fz_pixmap* renderPagePixmapSafe(fz_context* ctx, fz_document* doc, int pageIndex, float scale,
                                char* errBuf, size_t errBufSize) {
    fz_page* page = nullptr;
    fz_pixmap* pix = nullptr;
    fz_device* dev = nullptr;
    int err = 0;
    fz_var(page);
    fz_var(pix);
    fz_var(dev);
    fz_var(err);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, pageIndex);
        const fz_rect bounds = fz_bound_page(ctx, page);
        const float wPx = (bounds.x1 - bounds.x0) * scale;
        const float hPx = (bounds.y1 - bounds.y0) * scale;
        float effScale = scale;
        const float maxDim = wPx > hPx ? wPx : hPx;
        if (maxDim > static_cast<float>(kMaxRenderDimensionPx)) {
            effScale *= static_cast<float>(kMaxRenderDimensionPx) / maxDim;
        }
        const fz_matrix ctm = fz_scale(effScale, effScale);
        const fz_irect bbox = fz_round_rect(fz_transform_rect(bounds, ctm));
        pix = fz_new_pixmap_with_bbox(ctx, fz_device_rgb(ctx), bbox, nullptr, 0);
        fz_clear_pixmap_with_value(ctx, pix, 0xff);
        dev = fz_new_draw_device(ctx, fz_identity, pix);
        fz_run_page(ctx, page, dev, ctm, nullptr);
        fz_close_device(ctx, dev);
    } fz_always(ctx) {
        if (dev) fz_drop_device(ctx, dev);
        if (page) fz_drop_page(ctx, page);
    } fz_catch(ctx) {
        err = 1;
        if (pix) {
            fz_drop_pixmap(ctx, pix);
            pix = nullptr;
        }
        const char* msg = fz_caught_message(ctx);
        if (msg && errBuf && errBufSize > 0) {
            std::strncpy(errBuf, msg, errBufSize - 1);
            errBuf[errBufSize - 1] = '\0';
        }
    }
    return err == 0 ? pix : nullptr;
}

int searchPageSafe(fz_context* ctx, fz_document* doc, int pageIndex, const char* utf8Needle,
                   fz_quad* outQuads, int maxQuads, fz_rect* outBounds) {
    fz_page* page = nullptr;
    fz_stext_page* text = nullptr;
    fz_rect bounds = fz_empty_rect;
    int hitCount = 0;
    fz_var(page);
    fz_var(text);
    fz_var(bounds);
    fz_var(hitCount);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, pageIndex);
        bounds = fz_bound_page(ctx, page);
        fz_stext_options opts = {0};
        text = fz_new_stext_page_from_page(ctx, page, &opts);
        hitCount = fz_search_stext_page(ctx, text, utf8Needle, nullptr, outQuads, maxQuads);
    } fz_always(ctx) {
        if (text) fz_drop_stext_page(ctx, text);
        if (page) fz_drop_page(ctx, page);
    } fz_catch(ctx) {
        hitCount = 0;
    }
    *outBounds = bounds;
    return hitCount;
}

pdf_document* createPdfSafe(fz_context* ctx, char* errBuf, size_t errBufSize) {
    pdf_document* doc = nullptr;
    fz_var(doc);
    fz_try(ctx) {
        doc = pdf_create_document(ctx);
    } fz_catch(ctx) {
        doc = nullptr;
        const char* msg = fz_caught_message(ctx);
        if (msg && errBuf && errBufSize > 0) {
            std::strncpy(errBuf, msg, errBufSize - 1);
            errBuf[errBufSize - 1] = '\0';
        }
    }
    return doc;
}

pdf_graft_map* newGraftMapSafe(fz_context* ctx, pdf_document* dst) {
    pdf_graft_map* map = nullptr;
    fz_var(map);
    fz_try(ctx) {
        map = pdf_new_graft_map(ctx, dst);
    } fz_catch(ctx) {
        map = nullptr;
    }
    return map;
}

int graftPageSafe(fz_context* ctx, pdf_graft_map* map, pdf_document* src, int srcPageIndex,
                  char* errBuf, size_t errBufSize) {
    int err = 0;
    fz_var(err);
    fz_try(ctx) {
        pdf_graft_mapped_page(ctx, map, -1, src, srcPageIndex);
    } fz_catch(ctx) {
        err = 1;
        const char* msg = fz_caught_message(ctx);
        if (msg && errBuf && errBufSize > 0) {
            std::strncpy(errBuf, msg, errBufSize - 1);
            errBuf[errBufSize - 1] = '\0';
        }
    }
    return err;
}

int addHighlightAnnotSafe(fz_context* ctx, pdf_page* page, const fz_quad* quads, int numQuads,
                          const float rgb[3], float opacity,
                          char* errBuf, size_t errBufSize) {
    pdf_annot* annot = nullptr;
    int err = 0;
    fz_var(annot);
    fz_var(err);
    fz_try(ctx) {
        annot = pdf_create_annot(ctx, page, PDF_ANNOT_HIGHLIGHT);
        if (numQuads > 0) {
            pdf_set_annot_quad_points(ctx, annot, numQuads, quads);
        }
        pdf_set_annot_color(ctx, annot, 3, rgb);
        pdf_set_annot_opacity(ctx, annot, opacity);
        pdf_update_annot(ctx, annot);
    } fz_always(ctx) {
        if (annot) pdf_drop_annot(ctx, annot);
    } fz_catch(ctx) {
        err = 1;
        const char* msg = fz_caught_message(ctx);
        if (msg && errBuf && errBufSize > 0) {
            std::strncpy(errBuf, msg, errBufSize - 1);
            errBuf[errBufSize - 1] = '\0';
        }
    }
    return err;
}

int addTextNoteAnnotSafe(fz_context* ctx, pdf_page* page, fz_rect rect, const float rgb[3],
                         const char* utf8Text, char* errBuf, size_t errBufSize) {
    pdf_annot* annot = nullptr;
    int err = 0;
    fz_var(annot);
    fz_var(err);
    fz_try(ctx) {
        annot = pdf_create_annot(ctx, page, PDF_ANNOT_TEXT);
        pdf_set_annot_rect(ctx, annot, rect);
        pdf_set_annot_icon_name(ctx, annot, "Note");
        pdf_set_annot_color(ctx, annot, 3, rgb);
        pdf_set_annot_contents(ctx, annot, utf8Text ? utf8Text : "");
        pdf_update_annot(ctx, annot);
    } fz_always(ctx) {
        if (annot) pdf_drop_annot(ctx, annot);
    } fz_catch(ctx) {
        err = 1;
        const char* msg = fz_caught_message(ctx);
        if (msg && errBuf && errBufSize > 0) {
            std::strncpy(errBuf, msg, errBufSize - 1);
            errBuf[errBufSize - 1] = '\0';
        }
    }
    return err;
}

int addSignatureAnnotSafe(fz_context* ctx, pdf_page* page, fz_rect rect,
                          const unsigned char* pngData, size_t pngLen,
                          char* errBuf, size_t errBufSize) {
    fz_buffer* buf = nullptr;
    fz_image* img = nullptr;
    pdf_annot* annot = nullptr;
    int err = 0;
    fz_var(buf);
    fz_var(img);
    fz_var(annot);
    fz_var(err);
    fz_try(ctx) {
        buf = fz_new_buffer_from_copied_data(ctx, pngData, pngLen);
        img = fz_new_image_from_buffer(ctx, buf);
        annot = pdf_create_annot(ctx, page, PDF_ANNOT_STAMP);
        pdf_set_annot_rect(ctx, annot, rect);
        pdf_set_annot_stamp_image(ctx, annot, img);
        pdf_update_annot(ctx, annot);
    } fz_always(ctx) {
        if (annot) pdf_drop_annot(ctx, annot);
        if (img) fz_drop_image(ctx, img);
        if (buf) fz_drop_buffer(ctx, buf);
    } fz_catch(ctx) {
        err = 1;
        const char* msg = fz_caught_message(ctx);
        if (msg && errBuf && errBufSize > 0) {
            std::strncpy(errBuf, msg, errBufSize - 1);
            errBuf[errBufSize - 1] = '\0';
        }
    }
    return err;
}

pdf_page* loadPdfPageSafe(fz_context* ctx, pdf_document* doc, int pageIndex, char* errBuf, size_t errBufSize) {
    pdf_page* page = nullptr;
    fz_var(page);
    fz_try(ctx) {
        page = pdf_load_page(ctx, doc, pageIndex);
    } fz_catch(ctx) {
        page = nullptr;
        const char* msg = fz_caught_message(ctx);
        if (msg && errBuf && errBufSize > 0) {
            std::strncpy(errBuf, msg, errBufSize - 1);
            errBuf[errBufSize - 1] = '\0';
        }
    }
    return page;
}

int savePdfSafe(fz_context* ctx, pdf_document* doc, const char* utf8Path, char* errBuf, size_t errBufSize) {
    int err = 0;
    fz_var(err);
    fz_try(ctx) {
        pdf_write_options opts = pdf_default_write_options;
        opts.do_garbage = 2; // Compact & deduplicate objects
        opts.do_clean = 0;
        pdf_save_document(ctx, doc, utf8Path, &opts);
    } fz_catch(ctx) {
        err = 1;
        const char* msg = fz_caught_message(ctx);
        if (msg && errBuf && errBufSize > 0) {
            std::strncpy(errBuf, msg, errBufSize - 1);
            errBuf[errBufSize - 1] = '\0';
        }
    }
    return err;
}

} // namespace

PdfDocumentWorker::PdfDocumentWorker(QObject* parent)
    : QObject(parent) {}

PdfDocumentWorker::~PdfDocumentWorker() {
    shutdown();
}

void PdfDocumentWorker::initialize() {
    if (m_ctx) {
        return;
    }
    m_ctx = fz_new_context(nullptr, nullptr, kMuPdfStoreBytes);
    if (m_ctx && initMuPdfHandlers(m_ctx) != 0) {
        fz_drop_context(m_ctx);
        m_ctx = nullptr;
    }
}

void PdfDocumentWorker::shutdown() {
    closeDocumentInternal();
    if (m_ctx) {
        fz_drop_context(m_ctx);
        m_ctx = nullptr;
    }
}

void PdfDocumentWorker::closeDocumentInternal() {
    m_searchGeneration.fetch_add(1, std::memory_order_relaxed);
    m_renderGeneration.fetch_add(1, std::memory_order_relaxed);
    if (m_ctx) {
        for (fz_document* doc : m_sources) {
            if (doc) {
                fz_drop_document(m_ctx, doc);
            }
        }
    }
    m_sources.clear();
    m_nextSourceId = 1;
    m_currentPath.clear();
}

void PdfDocumentWorker::closeDocument() {
    closeDocumentInternal();
}

QString PdfDocumentWorker::readMetadataString(fz_context* ctx, fz_document* doc, const char* key) {
    char buf[512] = {};
    const int len = readMetaSafe(ctx, doc, key, buf, sizeof(buf));
    return len > 0 ? QString::fromUtf8(buf) : QString();
}

bool PdfDocumentWorker::readDocumentInfo(fz_document* doc, DocumentInfo& outInfo, QString& outError) const {
    char errBuf[512] = {};
    const int pageCount = countPagesSafe(m_ctx, doc, errBuf, sizeof(errBuf));
    if (pageCount <= 0) {
        outError = errBuf[0] != '\0'
                       ? tr("This PDF appears damaged: %1").arg(QString::fromUtf8(errBuf))
                       : tr("This PDF contains no readable pages.");
        return false;
    }

    outInfo.pageCount = pageCount;
    outInfo.pageSizesPt.clear();
    outInfo.pageSizesPt.reserve(pageCount);
    for (int i = 0; i < pageCount; ++i) {
        float w = 612.0f;
        float h = 792.0f;
        readPageSizeSafe(m_ctx, doc, i, &w, &h);
        outInfo.pageSizesPt.append(QSizeF(w, h));
    }
    outInfo.title = readMetadataString(m_ctx, doc, FZ_META_INFO_TITLE);
    outInfo.author = readMetadataString(m_ctx, doc, FZ_META_INFO_AUTHOR);
    return true;
}

void PdfDocumentWorker::openDocument(const QString& filePath, const QString& password) {
    initialize();

    if (!m_ctx) {
        emit openFailed(filePath, tr("Failed to initialize the MuPDF rendering engine."));
        return;
    }

    const QString absPath = QFileInfo(filePath).absoluteFilePath();

    // Reuse already-open locked primary document when unlocking with a password.
    fz_document* doc = nullptr;
    if (!password.isEmpty() && m_currentPath == absPath && m_sources.contains(0)) {
        doc = m_sources.take(0);
    } else {
        closeDocumentInternal();
        const QByteArray utf8Path = absPath.toUtf8();
        char errBuf[512] = {};
        doc = openDocSafe(m_ctx, utf8Path.constData(), errBuf, sizeof(errBuf));
        if (!doc) {
            const QString reason = errBuf[0] != '\0'
                                       ? QString::fromUtf8(errBuf)
                                       : tr("The file may be damaged or is not a valid PDF document.");
            emit openFailed(filePath, tr("Could not open PDF: %1").arg(reason));
            return;
        }
    }

    const QByteArray utf8Password = password.toUtf8();
    int encrypted = 0;
    int needsPwd = 0;
    int authFailed = 0;
    char errBuf[512] = {};

    if (checkAuthSafe(m_ctx, doc, utf8Password.constData(), &encrypted, &needsPwd, &authFailed, errBuf, sizeof(errBuf)) != 0) {
        fz_drop_document(m_ctx, doc);
        emit openFailed(filePath, tr("Could not read PDF security settings: %1").arg(QString::fromUtf8(errBuf)));
        return;
    }

    if (needsPwd) {
        m_sources.insert(0, doc);
        m_currentPath = absPath;
        emit passwordRequired(filePath, authFailed != 0);
        return;
    }

    DocumentInfo info;
    info.isEncrypted = encrypted != 0;
    info.needsPassword = false;

    QString readErr;
    if (!readDocumentInfo(doc, info, readErr)) {
        fz_drop_document(m_ctx, doc);
        emit openFailed(filePath, readErr);
        return;
    }

    m_sources.insert(0, doc);
    m_currentPath = absPath;
    emit documentOpened(filePath, info);
}

void PdfDocumentWorker::openMergeSource(const QString& filePath) {
    MergedSourceInfo out;
    out.filePath = QFileInfo(filePath).absoluteFilePath();

    initialize();
    if (!m_ctx) {
        out.errorMessage = tr("Failed to initialize the MuPDF rendering engine.");
        emit mergeSourceOpened(out);
        return;
    }

    const QByteArray utf8Path = out.filePath.toUtf8();
    char errBuf[512] = {};
    fz_document* doc = openDocSafe(m_ctx, utf8Path.constData(), errBuf, sizeof(errBuf));
    if (!doc) {
        out.errorMessage = errBuf[0] != '\0'
                               ? tr("Could not open PDF to merge: %1").arg(QString::fromUtf8(errBuf))
                               : tr("The selected file is not a valid PDF document.");
        emit mergeSourceOpened(out);
        return;
    }

    int encrypted = 0;
    int needsPwd = 0;
    int authFailed = 0;
    if (checkAuthSafe(m_ctx, doc, "", &encrypted, &needsPwd, &authFailed, errBuf, sizeof(errBuf)) != 0 || needsPwd) {
        fz_drop_document(m_ctx, doc);
        out.errorMessage = tr("Password-protected PDFs cannot be merged directly. Unlock and save a copy first.");
        emit mergeSourceOpened(out);
        return;
    }

    if (!pdf_specifics(m_ctx, doc)) {
        fz_drop_document(m_ctx, doc);
        out.errorMessage = tr("Only standard PDF files can be merged.");
        emit mergeSourceOpened(out);
        return;
    }

    DocumentInfo info;
    QString err;
    if (!readDocumentInfo(doc, info, err)) {
        fz_drop_document(m_ctx, doc);
        out.errorMessage = err;
        emit mergeSourceOpened(out);
        return;
    }

    const int id = m_nextSourceId++;
    m_sources.insert(id, doc);
    out.sourceDocId = id;
    out.pageSizesPt = info.pageSizesPt;
    emit mergeSourceOpened(out);
}

void PdfDocumentWorker::renderPage(
    uint64_t requestId,
    int sourceDocId,
    int sourcePageIndex,
    double zoom,
    double dpr,
    bool isThumbnail,
    uint64_t generation
) {
    RenderedPage out;
    out.requestId = requestId;
    out.sourceDocId = sourceDocId;
    out.sourcePageIndex = sourcePageIndex;
    out.zoom = zoom;
    out.devicePixelRatio = dpr;
    out.isThumbnail = isThumbnail;

    if (!m_ctx || !m_sources.contains(sourceDocId)) {
        return;
    }
    if (generation != m_renderGeneration.load(std::memory_order_relaxed)) {
        return;
    }

    fz_document* doc = m_sources.value(sourceDocId);
    const float scale = static_cast<float>(kPointsToDip * zoom * dpr);
    char errBuf[256] = {};
    fz_pixmap* pix = renderPagePixmapSafe(m_ctx, doc, sourcePageIndex, scale, errBuf, sizeof(errBuf));

    if (!pix) {
        out.errorMessage = errBuf[0] != '\0' ? QString::fromUtf8(errBuf) : tr("Failed to render page.");
        emit pageRendered(out);
        return;
    }

    const int w = fz_pixmap_width(m_ctx, pix);
    const int h = fz_pixmap_height(m_ctx, pix);
    const int stride = fz_pixmap_stride(m_ctx, pix);
    const unsigned char* samples = fz_pixmap_samples(m_ctx, pix);

    if (w > 0 && h > 0 && samples) {
        QImage image(w, h, QImage::Format_RGB888);
        const size_t copyBytes = static_cast<size_t>(w) * 3u;
        for (int y = 0; y < h; ++y) {
            std::memcpy(image.scanLine(y), samples + static_cast<size_t>(y) * static_cast<size_t>(stride), copyBytes);
        }
        image.setDevicePixelRatio(dpr);
        out.image = std::move(image);
    }

    fz_drop_pixmap(m_ctx, pix);
    emit pageRendered(out);
}

void PdfDocumentWorker::searchText(uint64_t searchId, const QString& query, const QVector<PageSlot>& pages) {
    SearchResult result;
    result.searchId = searchId;
    result.query = query;

    if (!m_ctx || pages.isEmpty() || query.trimmed().isEmpty()) {
        emit searchFinished(result);
        return;
    }

    const QByteArray utf8Needle = query.toUtf8();
    fz_quad quads[kMaxHitsPerPage];

    for (int logicalIdx = 0; logicalIdx < pages.size(); ++logicalIdx) {
        if (searchId != m_searchGeneration.load(std::memory_order_relaxed)) {
            result.cancelled = true;
            emit searchFinished(result);
            return;
        }

        const PageSlot& slot = pages[logicalIdx];
        fz_document* doc = m_sources.value(slot.sourceDocId, nullptr);
        if (!doc) {
            continue;
        }

        fz_rect bounds = fz_empty_rect;
        const int hitCount = searchPageSafe(m_ctx, doc, slot.sourcePageIndex, utf8Needle.constData(),
                                            quads, kMaxHitsPerPage, &bounds);
        for (int h = 0; h < hitCount; ++h) {
            const fz_rect r = fz_rect_from_quad(quads[h]);
            SearchMatch match;
            match.pageIndex = logicalIdx;
            match.pageUid = slot.uid;
            match.rects.append(QRectF(
                r.x0 - bounds.x0,
                r.y0 - bounds.y0,
                std::max(0.0, static_cast<double>(r.x1 - r.x0)),
                std::max(0.0, static_cast<double>(r.y1 - r.y0))
            ));
            result.matches.append(std::move(match));
        }
    }

    emit searchFinished(result);
}

bool PdfDocumentWorker::atomicReplaceFile(const QString& tempPath, const QString& destPath, QString& outError) {
#ifdef Q_OS_WIN
    const std::wstring wTemp = QDir::toNativeSeparators(tempPath).toStdWString();
    const std::wstring wDest = QDir::toNativeSeparators(destPath).toStdWString();
    if (!::MoveFileExW(wTemp.c_str(), wDest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD code = ::GetLastError();
        outError = tr("Could not finalize saved PDF (Windows error %1). Your original file was preserved.").arg(code);
        return false;
    }
    return true;
#else
    if (QFile::exists(destPath) && !QFile::remove(destPath)) {
        outError = tr("Could not replace the destination file.");
        return false;
    }
    if (!QFile::rename(tempPath, destPath)) {
        outError = tr("Could not move temporary PDF into place.");
        return false;
    }
    return true;
#endif
}

void PdfDocumentWorker::exportDocument(const PdfExportRequest& request) {
    ExportResult res;
    res.destinationPath = QFileInfo(request.destinationPath).absoluteFilePath();

    if (!m_ctx) {
        res.errorMessage = tr("MuPDF engine is not initialized.");
        emit exportFinished(res);
        return;
    }
    if (request.pages.isEmpty()) {
        res.errorMessage = tr("Cannot save a PDF with zero pages.");
        emit exportFinished(res);
        return;
    }

    char errBuf[512] = {};
    pdf_document* outDoc = createPdfSafe(m_ctx, errBuf, sizeof(errBuf));
    if (!outDoc) {
        res.errorMessage = tr("Failed to create output PDF: %1").arg(QString::fromUtf8(errBuf));
        emit exportFinished(res);
        return;
    }

    // Group annotations by pageUid for O(1) lookup while stamping pages.
    QHash<int, QVector<const PdfAnnotation*>> annotsByUid;
    for (const PdfAnnotation& a : request.annotations) {
        annotsByUid[a.pageUid].append(&a);
    }

    QHash<int, pdf_graft_map*> graftMaps;
    auto cleanup = [&]() {
        for (pdf_graft_map* m : graftMaps) {
            if (m) pdf_drop_graft_map(m_ctx, m);
        }
        graftMaps.clear();
        if (outDoc) {
            fz_drop_document(m_ctx, reinterpret_cast<fz_document*>(outDoc));
            outDoc = nullptr;
        }
    };

    for (int dstIdx = 0; dstIdx < request.pages.size(); ++dstIdx) {
        const PageSlot& slot = request.pages[dstIdx];
        fz_document* srcFz = m_sources.value(slot.sourceDocId, nullptr);
        pdf_document* srcPdf = srcFz ? pdf_specifics(m_ctx, srcFz) : nullptr;
        if (!srcPdf) {
            res.errorMessage = tr("A source PDF page is no longer available.");
            cleanup();
            emit exportFinished(res);
            return;
        }

        pdf_graft_map* map = graftMaps.value(slot.sourceDocId, nullptr);
        if (!map) {
            map = newGraftMapSafe(m_ctx, outDoc);
            if (!map) {
                res.errorMessage = tr("Failed to initialize PDF page copier.");
                cleanup();
                emit exportFinished(res);
                return;
            }
            graftMaps.insert(slot.sourceDocId, map);
        }

        if (graftPageSafe(m_ctx, map, srcPdf, slot.sourcePageIndex, errBuf, sizeof(errBuf)) != 0) {
            res.errorMessage = tr("Failed to copy page %1: %2").arg(dstIdx + 1).arg(QString::fromUtf8(errBuf));
            cleanup();
            emit exportFinished(res);
            return;
        }

        const auto annotList = annotsByUid.value(slot.uid);
        if (annotList.isEmpty()) {
            continue;
        }

        pdf_page* dstPage = loadPdfPageSafe(m_ctx, outDoc, dstIdx, errBuf, sizeof(errBuf));
        if (!dstPage) {
            res.errorMessage = tr("Failed to load output page %1 for annotation.").arg(dstIdx + 1);
            cleanup();
            emit exportFinished(res);
            return;
        }

        for (const PdfAnnotation* annot : annotList) {
            const fz_rect rect = fz_make_rect(
                static_cast<float>(annot->rectPt.left()),
                static_cast<float>(annot->rectPt.top()),
                static_cast<float>(annot->rectPt.right()),
                static_cast<float>(annot->rectPt.bottom())
            );
            const float rgb[3] = {
                static_cast<float>(annot->color.redF()),
                static_cast<float>(annot->color.greenF()),
                static_cast<float>(annot->color.blueF())
            };

            int annotErr = 0;
            if (annot->type == AnnotationType::Highlight) {
                QVector<fz_quad> qv;
                if (!annot->quadsPt.isEmpty()) {
                    for (const QRectF& qr : annot->quadsPt) {
                        qv.append(fz_quad_from_rect(fz_make_rect(
                            static_cast<float>(qr.left()),
                            static_cast<float>(qr.top()),
                            static_cast<float>(qr.right()),
                            static_cast<float>(qr.bottom())
                        )));
                    }
                } else {
                    qv.append(fz_quad_from_rect(rect));
                }
                annotErr = addHighlightAnnotSafe(m_ctx, dstPage, qv.constData(), static_cast<int>(qv.size()),
                                                 rgb, 0.45f, errBuf, sizeof(errBuf));
            } else if (annot->type == AnnotationType::TextNote) {
                const QByteArray utf8Text = annot->text.toUtf8();
                annotErr = addTextNoteAnnotSafe(m_ctx, dstPage, rect, rgb, utf8Text.constData(),
                                                errBuf, sizeof(errBuf));
            } else if (annot->type == AnnotationType::Signature) {
                if (!annot->signaturePng.isEmpty()) {
                    annotErr = addSignatureAnnotSafe(
                        m_ctx,
                        dstPage,
                        rect,
                        reinterpret_cast<const unsigned char*>(annot->signaturePng.constData()),
                        static_cast<size_t>(annot->signaturePng.size()),
                        errBuf,
                        sizeof(errBuf)
                    );
                }
            }

            if (annotErr != 0) {
                pdf_drop_page(m_ctx, dstPage);
                res.errorMessage = tr("Failed to write annotation on page %1: %2")
                                       .arg(dstIdx + 1)
                                       .arg(QString::fromUtf8(errBuf));
                cleanup();
                emit exportFinished(res);
                return;
            }
        }

        pdf_drop_page(m_ctx, dstPage);
    }

    // Write to a sibling temp file first so any failure leaves the destination untouched.
    const QFileInfo destInfo(res.destinationPath);
    const QString tempName = QStringLiteral(".%1.%2.qvtmp")
                                 .arg(destInfo.fileName(), QUuid::createUuid().toString(QUuid::Id128).left(8));
    const QString tempPath = QDir(destInfo.absolutePath()).filePath(tempName);
    const QByteArray tempUtf8 = tempPath.toUtf8();

    const int saveErr = savePdfSafe(m_ctx, outDoc, tempUtf8.constData(), errBuf, sizeof(errBuf));
    cleanup();

    if (saveErr != 0 || !QFileInfo::exists(tempPath) || QFileInfo(tempPath).size() <= 0) {
        QFile::remove(tempPath);
        res.errorMessage = errBuf[0] != '\0'
                               ? tr("Failed to save PDF: %1").arg(QString::fromUtf8(errBuf))
                               : tr("Failed to write temporary PDF file.");
        emit exportFinished(res);
        return;
    }

    // On Windows, open source handles lock the original file during in-place overwrite.
    const QString savedPrimaryPath = m_currentPath;
    if (request.overwriteInPlace) {
        closeDocumentInternal();
    }

    QString replaceErr;
    if (!atomicReplaceFile(tempPath, res.destinationPath, replaceErr)) {
        QFile::remove(tempPath);
        res.errorMessage = replaceErr;
        // Attempt to reopen the untouched original so the user stays in a valid state.
        if (request.overwriteInPlace && !savedPrimaryPath.isEmpty()) {
            const QByteArray origUtf8 = savedPrimaryPath.toUtf8();
            if (fz_document* restored = openDocSafe(m_ctx, origUtf8.constData(), errBuf, sizeof(errBuf))) {
                m_sources.insert(0, restored);
                m_currentPath = savedPrimaryPath;
            }
        }
        emit exportFinished(res);
        return;
    }

    // Reopen saved document as the new primary source so subsequent edits/renders match disk.
    if (request.overwriteInPlace) {
        const QByteArray destUtf8 = res.destinationPath.toUtf8();
        fz_document* reopened = openDocSafe(m_ctx, destUtf8.constData(), errBuf, sizeof(errBuf));
        if (!reopened) {
            res.errorMessage = tr("The PDF was saved, but reloading it failed: %1").arg(QString::fromUtf8(errBuf));
            emit exportFinished(res);
            return;
        }
        QString infoErr;
        if (!readDocumentInfo(reopened, res.reopenedInfo, infoErr)) {
            fz_drop_document(m_ctx, reopened);
            res.errorMessage = infoErr;
            emit exportFinished(res);
            return;
        }
        m_sources.insert(0, reopened);
        m_currentPath = res.destinationPath;
        res.reopenedInPlace = true;
    }

    res.ok = true;
    emit exportFinished(res);
}

} // namespace QuickView::Pdf
