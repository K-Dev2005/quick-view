#include "viewers/pdf/PdfDocumentWorker.h"

extern "C" {
#include <mupdf/fitz.h>
}

#include <QByteArray>
#include <QFileInfo>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace QuickView::Pdf {

namespace {
constexpr size_t kMuPdfStoreBytes = 64u * 1024u * 1024u; // 64 MB store limit
constexpr double kPointsToDip = 96.0 / 72.0;
constexpr int kMaxRenderDimensionPx = 8192;
constexpr int kMaxHitsPerPage = 256;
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
    if (m_ctx) {
        fz_try(m_ctx) {
            fz_register_document_handlers(m_ctx);
        } fz_catch(m_ctx) {
            fz_drop_context(m_ctx);
            m_ctx = nullptr;
        }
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
    if (m_ctx && m_doc) {
        fz_drop_document(m_ctx, m_doc);
        m_doc = nullptr;
    }
    m_currentPath.clear();
}

void PdfDocumentWorker::closeDocument() {
    closeDocumentInternal();
}

QString PdfDocumentWorker::readMetadataString(fz_context* ctx, fz_document* doc, const char* key) {
    char buf[512] = {};
    int len = 0;
    fz_try(ctx) {
        len = fz_lookup_metadata(ctx, doc, key, buf, static_cast<int>(sizeof(buf)));
    } fz_catch(ctx) {
        len = 0;
    }
    if (len <= 0) {
        return {};
    }
    return QString::fromUtf8(buf);
}

void PdfDocumentWorker::openDocument(const QString& filePath, const QString& password) {
    initialize();
    closeDocumentInternal();

    if (!m_ctx) {
        emit openFailed(filePath, tr("Failed to initialize the MuPDF rendering engine."));
        return;
    }

    const QByteArray utf8Path = QFileInfo(filePath).absoluteFilePath().toUtf8();
    const QByteArray utf8Password = password.toUtf8();

    fz_document* doc = nullptr;
    int errorCode = 0;
    char errorBuf[512] = {};

    fz_var(doc);
    fz_try(m_ctx) {
        doc = fz_open_document(m_ctx, utf8Path.constData());
    } fz_catch(m_ctx) {
        errorCode = 1;
        const char* msg = fz_caught_message(m_ctx);
        if (msg) {
            std::strncpy(errorBuf, msg, sizeof(errorBuf) - 1);
        }
    }

    if (errorCode != 0 || !doc) {
        const QString reason = errorBuf[0] != '\0'
                                   ? QString::fromUtf8(errorBuf)
                                   : tr("The file may be damaged or is not a valid PDF document.");
        emit openFailed(filePath, tr("Could not open PDF: %1").arg(reason));
        return;
    }

    bool encrypted = false;
    bool needsPwd = false;
    bool authFailed = false;

    fz_var(encrypted);
    fz_var(needsPwd);
    fz_var(authFailed);
    fz_try(m_ctx) {
        if (fz_needs_password(m_ctx, doc)) {
            encrypted = true;
            if (password.isEmpty()) {
                needsPwd = true;
            } else if (!fz_authenticate_password(m_ctx, doc, utf8Password.constData())) {
                needsPwd = true;
                authFailed = true;
            }
        }
    } fz_catch(m_ctx) {
        errorCode = 1;
        const char* msg = fz_caught_message(m_ctx);
        if (msg) {
            std::strncpy(errorBuf, msg, sizeof(errorBuf) - 1);
        }
    }

    if (errorCode != 0) {
        fz_drop_document(m_ctx, doc);
        emit openFailed(filePath, tr("Could not read PDF security settings: %1").arg(QString::fromUtf8(errorBuf)));
        return;
    }

    if (needsPwd) {
        // Keep doc open so unlocking doesn't reopen from disk unnecessarily.
        m_doc = doc;
        m_currentPath = filePath;
        emit passwordRequired(filePath, authFailed);
        return;
    }

    DocumentInfo info;
    info.isEncrypted = encrypted;
    info.needsPassword = false;

    int pageCount = 0;
    fz_var(pageCount);
    fz_try(m_ctx) {
        pageCount = fz_count_pages(m_ctx, doc);
    } fz_catch(m_ctx) {
        errorCode = 1;
        const char* msg = fz_caught_message(m_ctx);
        if (msg) {
            std::strncpy(errorBuf, msg, sizeof(errorBuf) - 1);
        }
    }

    if (errorCode != 0 || pageCount <= 0) {
        fz_drop_document(m_ctx, doc);
        const QString msg = errorCode != 0
                                ? tr("This PDF appears damaged: %1").arg(QString::fromUtf8(errorBuf))
                                : tr("This PDF contains no readable pages.");
        emit openFailed(filePath, msg);
        return;
    }

    info.pageCount = pageCount;
    info.pageSizesPt.reserve(pageCount);

    for (int i = 0; i < pageCount; ++i) {
        float w = 612.0f;
        float h = 792.0f;
        fz_page* page = nullptr;
        fz_var(page);
        fz_try(m_ctx) {
            page = fz_load_page(m_ctx, doc, i);
            const fz_rect bounds = fz_bound_page(m_ctx, page);
            w = std::max(1.0f, bounds.x1 - bounds.x0);
            h = std::max(1.0f, bounds.y1 - bounds.y0);
        } fz_always(m_ctx) {
            if (page) {
                fz_drop_page(m_ctx, page);
            }
        } fz_catch(m_ctx) {
            // Fall back to US Letter size for a damaged page entry so other pages remain viewable.
            w = 612.0f;
            h = 792.0f;
        }
        info.pageSizesPt.append(QSizeF(w, h));
    }

    info.title = readMetadataString(m_ctx, doc, FZ_META_INFO_TITLE);
    info.author = readMetadataString(m_ctx, doc, FZ_META_INFO_AUTHOR);

    m_doc = doc;
    m_currentPath = filePath;
    emit documentOpened(filePath, info);
}

void PdfDocumentWorker::renderPage(
    uint64_t requestId,
    int pageIndex,
    double zoom,
    double dpr,
    bool isThumbnail,
    uint64_t generation
) {
    RenderedPage out;
    out.requestId = requestId;
    out.pageIndex = pageIndex;
    out.zoom = zoom;
    out.devicePixelRatio = dpr;
    out.isThumbnail = isThumbnail;

    if (!m_ctx || !m_doc) {
        return;
    }

    if (generation != m_renderGeneration.load(std::memory_order_relaxed)) {
        return;
    }

    fz_page* page = nullptr;
    fz_pixmap* pix = nullptr;
    fz_device* dev = nullptr;
    int errorCode = 0;
    char errorBuf[256] = {};

    const float scale = static_cast<float>(kPointsToDip * zoom * dpr);

    fz_var(page);
    fz_var(pix);
    fz_var(dev);

    fz_try(m_ctx) {
        page = fz_load_page(m_ctx, m_doc, pageIndex);
        const fz_rect bounds = fz_bound_page(m_ctx, page);
        float wPx = (bounds.x1 - bounds.x0) * scale;
        float hPx = (bounds.y1 - bounds.y0) * scale;
        float effScale = scale;

        const float maxDim = std::max(wPx, hPx);
        if (maxDim > static_cast<float>(kMaxRenderDimensionPx)) {
            effScale *= static_cast<float>(kMaxRenderDimensionPx) / maxDim;
        }

        const fz_matrix ctm = fz_scale(effScale, effScale);
        const fz_irect bbox = fz_round_rect(fz_transform_rect(bounds, ctm));

        pix = fz_new_pixmap_with_bbox(m_ctx, fz_device_rgb(m_ctx), bbox, nullptr, 0);
        fz_clear_pixmap_with_value(m_ctx, pix, 0xff);

        dev = fz_new_draw_device(m_ctx, fz_identity, pix);
        fz_run_page(m_ctx, page, dev, ctm, nullptr);
        fz_close_device(m_ctx, dev);
    } fz_always(m_ctx) {
        if (dev) {
            fz_drop_device(m_ctx, dev);
        }
        if (page) {
            fz_drop_page(m_ctx, page);
        }
    } fz_catch(m_ctx) {
        errorCode = 1;
        const char* msg = fz_caught_message(m_ctx);
        if (msg) {
            std::strncpy(errorBuf, msg, sizeof(errorBuf) - 1);
        }
    }

    if (errorCode != 0 || !pix) {
        if (pix) {
            fz_drop_pixmap(m_ctx, pix);
        }
        out.errorMessage = errorBuf[0] != '\0' ? QString::fromUtf8(errorBuf) : tr("Failed to render page.");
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

void PdfDocumentWorker::searchText(uint64_t searchId, const QString& query) {
    SearchResult result;
    result.searchId = searchId;
    result.query = query;

    if (!m_ctx || !m_doc || query.trimmed().isEmpty()) {
        emit searchFinished(result);
        return;
    }

    const QByteArray utf8Needle = query.toUtf8();
    int pageCount = 0;

    fz_try(m_ctx) {
        pageCount = fz_count_pages(m_ctx, m_doc);
    } fz_catch(m_ctx) {
        result.errorMessage = tr("Failed to inspect PDF pages during search.");
        emit searchFinished(result);
        return;
    }

    fz_quad quads[kMaxHitsPerPage];

    for (int i = 0; i < pageCount; ++i) {
        if (searchId != m_searchGeneration.load(std::memory_order_relaxed)) {
            result.cancelled = true;
            emit searchFinished(result);
            return;
        }

        fz_page* page = nullptr;
        fz_stext_page* text = nullptr;
        fz_rect bounds = fz_empty_rect;
        int hitCount = 0;

        fz_var(page);
        fz_var(text);

        fz_try(m_ctx) {
            page = fz_load_page(m_ctx, m_doc, i);
            bounds = fz_bound_page(m_ctx, page);
            fz_stext_options opts = {0};
            text = fz_new_stext_page_from_page(m_ctx, page, &opts);
            hitCount = fz_search_stext_page(m_ctx, text, utf8Needle.constData(), nullptr, quads, kMaxHitsPerPage);
        } fz_always(m_ctx) {
            if (text) {
                fz_drop_stext_page(m_ctx, text);
            }
            if (page) {
                fz_drop_page(m_ctx, page);
            }
        } fz_catch(m_ctx) {
            hitCount = 0;
        }

        for (int h = 0; h < hitCount; ++h) {
            const fz_rect r = fz_rect_from_quad(quads[h]);
            const double x = r.x0 - bounds.x0;
            const double y = r.y0 - bounds.y0;
            const double w = std::max(0.0, static_cast<double>(r.x1 - r.x0));
            const double ht = std::max(0.0, static_cast<double>(r.y1 - r.y0));
            SearchMatch match;
            match.pageIndex = i;
            match.rects.append(QRectF(x, y, w, ht));
            result.matches.append(std::move(match));
        }
    }

    emit searchFinished(result);
}

} // namespace QuickView::Pdf
