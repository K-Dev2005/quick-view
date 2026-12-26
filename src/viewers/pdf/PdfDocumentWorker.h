#pragma once

#include "viewers/pdf/PdfTypes.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QVector>
#include <atomic>
#include <cstdint>

struct fz_context;
struct fz_document;

namespace QuickView::Pdf {

/**
 * Owns an fz_context* and all open read-only source fz_document* handles
 * exclusively on a dedicated worker thread.
 * Source ID 0 is the primary opened PDF; IDs >= 1 are merged external PDFs.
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
    void openMergeSource(const QString& filePath);
    void closeDocument();

    void renderPage(
        uint64_t requestId,
        int sourceDocId,
        int sourcePageIndex,
        double zoom,
        double dpr,
        bool isThumbnail,
        uint64_t generation
    );
    void searchText(uint64_t searchId, const QString& query, const QVector<QuickView::Pdf::PageSlot>& pages);
    void exportDocument(const QuickView::Pdf::PdfExportRequest& request);

signals:
    void documentOpened(const QString& filePath, const QuickView::Pdf::DocumentInfo& info);
    void passwordRequired(const QString& filePath, bool wrongPassword);
    void openFailed(const QString& filePath, const QString& errorMessage);

    void mergeSourceOpened(const QuickView::Pdf::MergedSourceInfo& info);
    void pageRendered(const QuickView::Pdf::RenderedPage& rendered);
    void searchFinished(const QuickView::Pdf::SearchResult& result);
    void exportFinished(const QuickView::Pdf::ExportResult& result);

private:
    void closeDocumentInternal();
    bool readDocumentInfo(fz_document* doc, DocumentInfo& outInfo, QString& outError) const;
    static QString readMetadataString(fz_context* ctx, fz_document* doc, const char* key);
    static bool atomicReplaceFile(const QString& tempPath, const QString& destPath, QString& outError);

    fz_context* m_ctx = nullptr;
    QHash<int, fz_document*> m_sources;
    int m_nextSourceId = 1;
    QString m_currentPath;

    std::atomic<uint64_t> m_searchGeneration{0};
    std::atomic<uint64_t> m_renderGeneration{0};
};

} // namespace QuickView::Pdf
