#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTemporaryDir>
#include <cstdint>
#include <memory>

class QTimer;

namespace QuickView::Office {

struct CacheEntry {
    QString pdfPath;
    qint64 sizeBytes = 0;
};

/**
 * Keeps a single warm headless LibreOffice UNO daemon + bundled Python bridge
 * alive for the lifetime of the QuickGlance process so .doc/.docx/.ppt/.pptx
 * previews convert in ~350 ms instead of ~6,000 ms cold-start.
 *
 * Also maintains a bounded per-session LRU PDF cache (strictly inside a
 * QTemporaryDir deleted on shutdown) so re-previewing any file is instant (< 20 ms).
 */
class OfficeDaemon final : public QObject {
    Q_OBJECT

public:
    static OfficeDaemon& instance();

    OfficeDaemon(const OfficeDaemon&) = delete;
    OfficeDaemon& operator=(const OfficeDaemon&) = delete;

    // Optional background startup warmup (no-op if LibreOffice isn't installed).
    void warmup(const QString& sofficeOverride = {});

    // Returns cached PDF path immediately if present and matching file size+mtime, else empty.
    [[nodiscard]] QString lookupCachedPdf(const QString& filePath) const;

    // Requests async conversion. Emits conversionFinished(requestId, sourcePath, pdfPath, errorMessage).
    // Returns 0 immediately if served synchronously from cache (wait: callers should check lookupCachedPdf first).
    uint64_t requestConvert(const QString& filePath, bool isPrefetch = false, const QString& sofficeOverride = {});

    // Pre-converts a file in the background if it isn't already cached or queued.
    void prefetch(const QString& filePath);

    // Releases all child processes (soffice.exe + soffice.bin + python.exe) and deletes all temp files.
    void shutdown();

    // Deletes cached PDFs immediately while keeping the warm daemon alive.
    void clearCache();

    [[nodiscard]] static QString findLibreOfficeExecutable();
    [[nodiscard]] static QString findLibreOfficePython(const QString& sofficePath);
    [[nodiscard]] static bool isOfficeExtension(const QString& filePath);
    [[nodiscard]] static QString makeCacheKey(const QString& filePath);

    [[nodiscard]] QString sessionCacheDir() const { return m_sessionDir ? m_sessionDir->path() : QString(); }

signals:
    void conversionFinished(uint64_t requestId, const QString& sourcePath,
                            const QString& pdfPath, const QString& errorMessage);

private slots:
    void onBridgeStdoutReady();
    void onBridgeProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onBridgeProcessError(QProcess::ProcessError error);
    void onFallbackProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onFallbackProcessError(QProcess::ProcessError error);
    void onJobTimeout();

private:
    explicit OfficeDaemon(QObject* parent = nullptr);
    ~OfficeDaemon() override;

    struct Job {
        uint64_t requestId = 0;
        QString sourcePath;
        QString cacheKey;
        QString stagedInput;
        QString outPdfPath;
        QString filterName;
        QString sofficePath;
        bool isPrefetch = false;
    };

    bool ensureSessionDir();
    bool startDaemonIfNeeded(const QString& sofficePath);
    void processNextJob();
    void startFallbackCli(const Job& job);
    void finishActiveJob(const QString& pdfPath, const QString& errorMessage);
    void insertCacheEntry(const QString& key, const QString& pdfPath);
    void evictCacheIfNeeded();
    void cleanupStagedInput(const QString& stagedPath);
    void killDaemonProcesses();
    static QString filterForExtension(const QString& ext);
    static int findFreeLoopbackPort();
    static QString bridgeScriptSource();

    std::unique_ptr<QTemporaryDir> m_sessionDir;
    QString m_profileDir;
    QString m_cacheDir;
    QString m_bridgeScriptPath;
    QString m_activeSofficePath;
    int m_unoPort = 0;

    // Win32 Job Object handle (void*) so soffice.bin cannot outlive QuickGlance even on hard crash.
    void* m_jobObject = nullptr;

    QProcess* m_sofficeProc = nullptr;
    QProcess* m_bridgeProc = nullptr;
    QProcess* m_fallbackProc = nullptr;
    QTimer* m_timeoutTimer = nullptr;
    QByteArray m_bridgeStdoutBuf;
    bool m_daemonReady = false;
    bool m_bridgeStarting = false;
    bool m_shuttingDown = false;
    bool m_useFallbackOnly = false;

    uint64_t m_nextRequestId = 1;
    bool m_hasActiveJob = false;
    Job m_activeJob;
    QList<Job> m_pendingJobs;

    // Bounded LRU cache (front = oldest, back = newest)
    QHash<QString, CacheEntry> m_cache;
    QList<QString> m_cacheOrder;
    qint64 m_cacheBytes = 0;

    static constexpr int kMaxCacheEntries = 32;
    static constexpr qint64 kMaxCacheBytes = 128LL * 1024LL * 1024LL; // 128 MB
    static constexpr int kJobTimeoutMs = 90000;
};

} // namespace QuickView::Office
