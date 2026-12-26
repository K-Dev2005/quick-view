#pragma once

#include "viewers/pdf/PdfTypes.h"

#include <QObject>
#include <QString>
#include <atomic>
#include <cstdint>

struct fz_context;
struct fz_document;

namespace QuickView::Pdf {

/**
 * Owns an fz_context* and fz_document* exclusively on a dedicated worker thread.
 * All public slots must be invoked via queued connections onto that thread
 * (except cancelSearch() / cancelPendingRenders() which are atomic).
 */
class PdfDocumentWorker final : public QObject {
    Q_OBJECT

public:
    explicit PdfDocumentWorker(QObject* parent = nullptr);
    ~PdfDocumentWorker() override;

    uint64_t beginNewSearch() { return m_searchGeneration.fetch_add(1, std::memory_order_relaxed) + 1; }
    void cancelSearch() { m_searchGeneration.fetch_add(1, std::memory_order_relaxed); }
    [[nodiscard]] uint64_t currentSearchGeneration() const { return m_searchGeneration.load(std::memory_order_relaxed); }
    void bumpRenderGeneration() { m_renderGeneration.fetch_add(1, std::memory_order_relaxed); }
    [[nodiscard]] uint64_t currentRenderGeneration() const { return m_renderGeneration.load(std::memory_order_relaxed); }

public slots:
    void initialize();
    void shutdown();

    void openDocument(const QString& filePath, const QString& password = {});
    void closeDocument();

    void renderPage(uint64_t requestId, int pageIndex, double zoom, double dpr, bool isThumbnail, uint64_t generation);
    void searchText(uint64_t searchId, const QString& query);

signals:
    void documentOpened(const QString& filePath, const QuickView::Pdf::DocumentInfo& info);
    void passwordRequired(const QString& filePath, bool wrongPassword);
    void openFailed(const QString& filePath, const QString& errorMessage);

    void pageRendered(const QuickView::Pdf::RenderedPage& rendered);
    void searchFinished(const QuickView::Pdf::SearchResult& result);

private:
    void closeDocumentInternal();
    static QString readMetadataString(fz_context* ctx, fz_document* doc, const char* key);

    fz_context* m_ctx = nullptr;
    fz_document* m_doc = nullptr;
    QString m_currentPath;

    std::atomic<uint64_t> m_searchGeneration{0};
    std::atomic<uint64_t> m_renderGeneration{0};
};

} // namespace QuickView::Pdf
