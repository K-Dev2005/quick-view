#include "viewers/office/OfficeDaemon.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QSettings>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTimer>
#include <QUrl>
#include <QUuid>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace QuickView::Office {

namespace {

void assignProcessToJob(void* jobHandle, QProcess* proc) {
#ifdef Q_OS_WIN
    if (!jobHandle || !proc) {
        return;
    }
    const qint64 pid = proc->processId();
    if (pid <= 0) {
        return;
    }
    HANDLE hProc = ::OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
    if (hProc) {
        ::AssignProcessToJobObject(static_cast<HANDLE>(jobHandle), hProc);
        ::CloseHandle(hProc);
    }
#else
    Q_UNUSED(jobHandle);
    Q_UNUSED(proc);
#endif
}

} // namespace

OfficeDaemon& OfficeDaemon::instance() {
    static OfficeDaemon s_instance;
    return s_instance;
}

OfficeDaemon::OfficeDaemon(QObject* parent)
    : QObject(parent) {
    m_timeoutTimer = new QTimer(this);
    m_timeoutTimer->setSingleShot(true);
    m_timeoutTimer->setInterval(kJobTimeoutMs);
    connect(m_timeoutTimer, &QTimer::timeout, this, &OfficeDaemon::onJobTimeout);

#ifdef Q_OS_WIN
    HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info = {};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
            m_jobObject = job;
        } else {
            ::CloseHandle(job);
        }
    }
#endif
}

OfficeDaemon::~OfficeDaemon() {
    shutdown();
#ifdef Q_OS_WIN
    if (m_jobObject) {
        ::CloseHandle(static_cast<HANDLE>(m_jobObject));
        m_jobObject = nullptr;
    }
#endif
}

QString OfficeDaemon::findLibreOfficeExecutable() {
    QSettings settings;
    const QString configured = settings.value(QStringLiteral("office/sofficePath")).toString();
    if (!configured.isEmpty() && QFileInfo::exists(configured)) {
        return configured;
    }

    const QString fromPath = QStandardPaths::findExecutable(QStringLiteral("soffice.exe"));
    if (!fromPath.isEmpty()) {
        return fromPath;
    }
    const QString fromPathGeneric = QStandardPaths::findExecutable(QStringLiteral("soffice"));
    if (!fromPathGeneric.isEmpty()) {
        return fromPathGeneric;
    }

    const QString localAppData = qEnvironmentVariable("LOCALAPPDATA");
    const QStringList candidates = {
        QStringLiteral("C:/Program Files/LibreOffice/program/soffice.exe"),
        QStringLiteral("C:/Program Files (x86)/LibreOffice/program/soffice.exe"),
        localAppData + QStringLiteral("/Programs/LibreOffice/program/soffice.exe"),
    };
    for (const QString& c : candidates) {
        if (!c.isEmpty() && QFileInfo::exists(c)) {
            return c;
        }
    }
    return {};
}

QString OfficeDaemon::findLibreOfficePython(const QString& sofficePath) {
    if (sofficePath.isEmpty()) {
        return {};
    }
    const QString dir = QFileInfo(sofficePath).absolutePath();
    const QString py = QDir(dir).filePath(QStringLiteral("python.exe"));
    return QFileInfo::exists(py) ? py : QString();
}

bool OfficeDaemon::isOfficeExtension(const QString& filePath) {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    return ext == QLatin1String("doc") || ext == QLatin1String("docx") ||
           ext == QLatin1String("ppt") || ext == QLatin1String("pptx");
}

QString OfficeDaemon::filterForExtension(const QString& ext) {
    const QString lower = ext.toLower();
    if (lower == QLatin1String("doc") || lower == QLatin1String("docx")) {
        return QStringLiteral("writer_pdf_Export");
    }
    return QStringLiteral("impress_pdf_Export");
}

QString OfficeDaemon::makeCacheKey(const QString& filePath) {
    const QFileInfo info(filePath);
    if (!info.exists()) {
        return {};
    }
    return QStringLiteral("%1|%2|%3")
        .arg(info.absoluteFilePath().toLower())
        .arg(info.size())
        .arg(info.lastModified().toMSecsSinceEpoch());
}

int OfficeDaemon::findFreeLoopbackPort() {
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost, 0)) {
        return 0;
    }
    const int port = static_cast<int>(server.serverPort());
    server.close();
    return port;
}

QString OfficeDaemon::bridgeScriptSource() {
    return QString::fromUtf8(
        "import json, socket, sys, time, uno\n"
        "from com.sun.star.beans import PropertyValue\n"
        "\n"
        "if hasattr(sys.stdin, 'reconfigure'):\n"
        "    sys.stdin.reconfigure(encoding='utf-8')\n"
        "if hasattr(sys.stdout, 'reconfigure'):\n"
        "    sys.stdout.reconfigure(encoding='utf-8')\n"
        "\n"
        "def emit(obj):\n"
        "    sys.stdout.write(json.dumps(obj) + '\\n')\n"
        "    sys.stdout.flush()\n"
        "\n"
        "def pv(name, value):\n"
        "    p = PropertyValue()\n"
        "    p.Name = name\n"
        "    p.Value = value\n"
        "    return p\n"
        "\n"
        "port = int(sys.argv[1])\n"
        "deadline = time.time() + 25.0\n"
        "connected = False\n"
        "while time.time() < deadline:\n"
        "    try:\n"
        "        s = socket.create_connection(('127.0.0.1', port), 0.25)\n"
        "        s.close()\n"
        "        connected = True\n"
        "        break\n"
        "    except OSError:\n"
        "        time.sleep(0.08)\n"
        "\n"
        "if not connected:\n"
        "    emit({'event': 'error', 'msg': 'LibreOffice UNO socket did not start in time.'})\n"
        "    sys.exit(2)\n"
        "\n"
        "try:\n"
        "    local_ctx = uno.getComponentContext()\n"
        "    resolver = local_ctx.ServiceManager.createInstanceWithContext(\n"
        "        'com.sun.star.bridge.UnoUrlResolver', local_ctx)\n"
        "    ctx = resolver.resolve(\n"
        "        f'uno:socket,host=127.0.0.1,port={port};urp;StarOffice.ComponentContext')\n"
        "    desktop = ctx.ServiceManager.createInstanceWithContext('com.sun.star.frame.Desktop', ctx)\n"
        "except Exception as exc:\n"
        "    emit({'event': 'error', 'msg': str(exc)})\n"
        "    sys.exit(3)\n"
        "\n"
        "emit({'event': 'ready'})\n"
        "\n"
        "for raw in sys.stdin:\n"
        "    line = raw.strip()\n"
        "    if not line:\n"
        "        continue\n"
        "    try:\n"
        "        req = json.loads(line)\n"
        "    except Exception:\n"
        "        continue\n"
        "    cmd = req.get('cmd')\n"
        "    if cmd == 'quit':\n"
        "        try:\n"
        "            desktop.terminate()\n"
        "        except Exception:\n"
        "            pass\n"
        "        break\n"
        "    if cmd == 'convert':\n"
        "        rid = req.get('id', 0)\n"
        "        src = req.get('input', '')\n"
        "        outp = req.get('output', '')\n"
        "        flt = req.get('filter', '')\n"
        "        doc = None\n"
        "        try:\n"
        "            in_url = uno.systemPathToFileUrl(src)\n"
        "            out_url = uno.systemPathToFileUrl(outp)\n"
        "            doc = desktop.loadComponentFromURL(\n"
        "                in_url, '_blank', 0, (pv('Hidden', True), pv('ReadOnly', True)))\n"
        "            if doc is None:\n"
        "                raise RuntimeError('LibreOffice returned no document for this file.')\n"
        "            export_props = (pv('FilterName', flt),) if flt else ()\n"
        "            doc.storeToURL(out_url, export_props)\n"
        "            emit({'event': 'done', 'id': rid, 'ok': True})\n"
        "        except Exception as exc:\n"
        "            emit({'event': 'done', 'id': rid, 'ok': False, 'error': str(exc)})\n"
        "        finally:\n"
        "            if doc is not None:\n"
        "                try:\n"
        "                    doc.close(True)\n"
        "                except Exception:\n"
        "                    pass\n"
    );
}

bool OfficeDaemon::ensureSessionDir() {
    if (m_sessionDir && m_sessionDir->isValid()) {
        return true;
    }
    m_sessionDir = std::make_unique<QTemporaryDir>();
    if (!m_sessionDir->isValid()) {
        m_sessionDir.reset();
        return false;
    }
    m_sessionDir->setAutoRemove(true);
    m_profileDir = m_sessionDir->filePath(QStringLiteral("lo_profile"));
    m_cacheDir = m_sessionDir->filePath(QStringLiteral("pdf_cache"));
    m_bridgeScriptPath = m_sessionDir->filePath(QStringLiteral("qv_uno_bridge.py"));
    QDir().mkpath(m_profileDir);
    QDir().mkpath(m_cacheDir);

    QFile scriptFile(m_bridgeScriptPath);
    if (!scriptFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    scriptFile.write(bridgeScriptSource().toUtf8());
    scriptFile.close();
    return true;
}

QString OfficeDaemon::lookupCachedPdf(const QString& filePath) const {
    const QString key = makeCacheKey(filePath);
    if (key.isEmpty()) {
        return {};
    }
    const auto it = m_cache.constFind(key);
    if (it == m_cache.constEnd()) {
        return {};
    }
    const QFileInfo fi(it.value().pdfPath);
    if (!fi.exists() || fi.size() <= 0) {
        return {};
    }
    return it.value().pdfPath;
}

void OfficeDaemon::insertCacheEntry(const QString& key, const QString& pdfPath) {
    const QFileInfo fi(pdfPath);
    if (!fi.exists() || fi.size() <= 0) {
        return;
    }
    if (m_cache.contains(key)) {
        m_cacheBytes -= m_cache.value(key).sizeBytes;
        m_cacheOrder.removeAll(key);
    }
    m_cache.insert(key, CacheEntry{pdfPath, fi.size()});
    m_cacheOrder.append(key);
    m_cacheBytes += fi.size();
    evictCacheIfNeeded();
}

void OfficeDaemon::evictCacheIfNeeded() {
    while (!m_cacheOrder.isEmpty() &&
           (m_cacheOrder.size() > kMaxCacheEntries || m_cacheBytes > kMaxCacheBytes)) {
        const QString oldestKey = m_cacheOrder.takeFirst();
        const CacheEntry entry = m_cache.take(oldestKey);
        m_cacheBytes -= entry.sizeBytes;
        if (m_cacheBytes < 0) m_cacheBytes = 0;
        // Avoid deleting the file if it belongs to the currently active job.
        if (!(m_hasActiveJob && m_activeJob.outPdfPath == entry.pdfPath)) {
            QFile::remove(entry.pdfPath);
        }
    }
}

void OfficeDaemon::cleanupStagedInput(const QString& stagedPath) {
    if (!stagedPath.isEmpty()) {
        QFile::remove(stagedPath);
    }
}

void OfficeDaemon::warmup(const QString& sofficeOverride) {
    if (m_shuttingDown) {
        return;
    }
    const QString soffice = !sofficeOverride.isEmpty() ? sofficeOverride : findLibreOfficeExecutable();
    if (soffice.isEmpty() || !QFileInfo::exists(soffice)) {
        return;
    }
    if (!ensureSessionDir()) {
        return;
    }
    if (!m_useFallbackOnly) {
        startDaemonIfNeeded(soffice);
    }
}

bool OfficeDaemon::startDaemonIfNeeded(const QString& sofficePath) {
    if (m_daemonReady || m_bridgeStarting) {
        if (m_activeSofficePath == sofficePath) {
            return true;
        }
        killDaemonProcesses();
    }

    const QString loPython = findLibreOfficePython(sofficePath);
    if (loPython.isEmpty()) {
        m_useFallbackOnly = true;
        return false;
    }

    const int port = findFreeLoopbackPort();
    if (port <= 0) {
        m_useFallbackOnly = true;
        return false;
    }

    m_unoPort = port;
    m_activeSofficePath = sofficePath;
    m_bridgeStdoutBuf.clear();
    m_daemonReady = false;
    m_bridgeStarting = true;

    m_sofficeProc = new QProcess(this);
    const QString profUrl = QUrl::fromLocalFile(m_profileDir).toString();
    const QStringList loArgs = {
        QStringLiteral("-env:UserInstallation=%1").arg(profUrl),
        QStringLiteral("--headless"),
        QStringLiteral("--invisible"),
        QStringLiteral("--nologo"),
        QStringLiteral("--nodefault"),
        QStringLiteral("--norestore"),
        QStringLiteral("--nofirststartwizard"),
        QStringLiteral("--accept=socket,host=127.0.0.1,port=%1;urp;").arg(port)
    };
    m_sofficeProc->start(sofficePath, loArgs);
    assignProcessToJob(m_jobObject, m_sofficeProc);

    m_bridgeProc = new QProcess(this);
    QProcessEnvironment bridgeEnv = QProcessEnvironment::systemEnvironment();
    bridgeEnv.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    m_bridgeProc->setProcessEnvironment(bridgeEnv);
    connect(m_bridgeProc, &QProcess::readyReadStandardOutput, this, &OfficeDaemon::onBridgeStdoutReady);
    connect(m_bridgeProc, &QProcess::finished, this, &OfficeDaemon::onBridgeProcessFinished);
    connect(m_bridgeProc, &QProcess::errorOccurred, this, &OfficeDaemon::onBridgeProcessError);
    m_bridgeProc->start(loPython, {QStringLiteral("-u"), m_bridgeScriptPath, QString::number(port)});
    assignProcessToJob(m_jobObject, m_bridgeProc);
    return true;
}

uint64_t OfficeDaemon::requestConvert(const QString& filePath, bool isPrefetch, const QString& sofficeOverride) {
    const QFileInfo info(filePath);
    const QString absPath = info.absoluteFilePath();
    const QString soffice = !sofficeOverride.isEmpty() ? sofficeOverride : findLibreOfficeExecutable();
    if (soffice.isEmpty() || !QFileInfo::exists(soffice)) {
        const uint64_t rid = m_nextRequestId++;
        QTimer::singleShot(0, this, [this, rid, absPath]() {
            emit conversionFinished(rid, absPath, {}, tr("LibreOffice executable was not found."));
        });
        return rid;
    }

    const QString cacheKey = makeCacheKey(absPath);
    if (cacheKey.isEmpty()) {
        const uint64_t rid = m_nextRequestId++;
        QTimer::singleShot(0, this, [this, rid, absPath]() {
            emit conversionFinished(rid, absPath, {}, tr("The document file could not be found."));
        });
        return rid;
    }

    // Check cache immediately.
    const QString cached = lookupCachedPdf(absPath);
    if (!cached.isEmpty()) {
        // Bump LRU order
        m_cacheOrder.removeAll(cacheKey);
        m_cacheOrder.append(cacheKey);
        const uint64_t rid = m_nextRequestId++;
        QTimer::singleShot(0, this, [this, rid, absPath, cached]() {
            emit conversionFinished(rid, absPath, cached, {});
        });
        return rid;
    }

    if (!ensureSessionDir()) {
        const uint64_t rid = m_nextRequestId++;
        QTimer::singleShot(0, this, [this, rid, absPath]() {
            emit conversionFinished(rid, absPath, {}, tr("Could not create temporary preview cache directory."));
        });
        return rid;
    }

    const uint64_t rid = m_nextRequestId++;
    const QString idTag = QUuid::createUuid().toString(QUuid::Id128).left(12);
    const QString ext = info.suffix().toLower();
    const QString stagedInput = QDir(m_cacheDir).filePath(QStringLiteral("in_%1.%2").arg(idTag, ext));
    const QString outPdf = QDir(m_cacheDir).filePath(QStringLiteral("doc_%1.pdf").arg(idTag));

    if (!QFile::copy(absPath, stagedInput)) {
        QTimer::singleShot(0, this, [this, rid, absPath]() {
            emit conversionFinished(rid, absPath, {}, tr("Could not copy document into temporary cache."));
        });
        return rid;
    }

    Job job;
    job.requestId = rid;
    job.sourcePath = absPath;
    job.cacheKey = cacheKey;
    job.stagedInput = stagedInput;
    job.outPdfPath = outPdf;
    job.filterName = filterForExtension(ext);
    job.sofficePath = soffice;
    job.isPrefetch = isPrefetch;

    // User-triggered requests jump ahead of speculative background prefetches.
    if (isPrefetch) {
        m_pendingJobs.append(std::move(job));
    } else {
        m_pendingJobs.prepend(std::move(job));
    }

    processNextJob();
    return rid;
}

void OfficeDaemon::prefetch(const QString& filePath) {
    if (m_shuttingDown || !isOfficeExtension(filePath)) {
        return;
    }
    if (findLibreOfficeExecutable().isEmpty()) {
        return;
    }
    if (!lookupCachedPdf(filePath).isEmpty()) {
        return;
    }
    const QString absPath = QFileInfo(filePath).absoluteFilePath();
    if (m_hasActiveJob && m_activeJob.sourcePath.compare(absPath, Qt::CaseInsensitive) == 0) {
        return;
    }
    for (const Job& pending : m_pendingJobs) {
        if (pending.sourcePath.compare(absPath, Qt::CaseInsensitive) == 0) {
            return;
        }
    }
    // Keep prefetch queue tiny (at most 1 pending speculative job) so browsing rapidly stays snappy.
    for (int i = static_cast<int>(m_pendingJobs.size()) - 1; i >= 0; --i) {
        if (m_pendingJobs[i].isPrefetch) {
            cleanupStagedInput(m_pendingJobs[i].stagedInput);
            m_pendingJobs.removeAt(i);
        }
    }
    requestConvert(absPath, true);
}

void OfficeDaemon::processNextJob() {
    if (m_shuttingDown || m_hasActiveJob || m_pendingJobs.isEmpty()) {
        return;
    }

    m_activeJob = m_pendingJobs.takeFirst();
    m_hasActiveJob = true;

    // Check if another job just populated the same cache entry.
    const QString alreadyCached = lookupCachedPdf(m_activeJob.sourcePath);
    if (!alreadyCached.isEmpty()) {
        cleanupStagedInput(m_activeJob.stagedInput);
        const Job finished = m_activeJob;
        m_hasActiveJob = false;
        emit conversionFinished(finished.requestId, finished.sourcePath, alreadyCached, {});
        processNextJob();
        return;
    }

    if (!m_useFallbackOnly) {
        if (startDaemonIfNeeded(m_activeJob.sofficePath)) {
            if (m_daemonReady && m_bridgeProc && m_bridgeProc->state() == QProcess::Running) {
                QJsonObject req;
                req.insert(QStringLiteral("cmd"), QStringLiteral("convert"));
                req.insert(QStringLiteral("id"), static_cast<qint64>(m_activeJob.requestId));
                req.insert(QStringLiteral("input"), QDir::toNativeSeparators(m_activeJob.stagedInput));
                req.insert(QStringLiteral("output"), QDir::toNativeSeparators(m_activeJob.outPdfPath));
                req.insert(QStringLiteral("filter"), m_activeJob.filterName);

                m_timeoutTimer->start();
                const QByteArray line = QJsonDocument(req).toJson(QJsonDocument::Compact) + '\n';
                m_bridgeProc->write(line);
                return;
            }
            // Wait for onBridgeStdoutReady("ready") — start timer so startup cannot hang forever.
            m_timeoutTimer->start();
            return;
        }
    }

    startFallbackCli(m_activeJob);
}

void OfficeDaemon::onBridgeStdoutReady() {
    if (!m_bridgeProc) {
        return;
    }
    m_bridgeStdoutBuf.append(m_bridgeProc->readAllStandardOutput());

    while (true) {
        const int nl = m_bridgeStdoutBuf.indexOf('\n');
        if (nl < 0) {
            break;
        }
        const QByteArray line = m_bridgeStdoutBuf.left(nl).trimmed();
        m_bridgeStdoutBuf.remove(0, nl + 1);
        if (line.isEmpty()) {
            continue;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (!doc.isObject()) {
            continue;
        }
        const QJsonObject obj = doc.object();
        const QString ev = obj.value(QStringLiteral("event")).toString();

        if (ev == QLatin1String("ready")) {
            m_bridgeStarting = false;
            m_daemonReady = true;
            if (m_hasActiveJob && !m_fallbackProc) {
                // Dispatch the queued active job immediately now that UNO is warm.
                QJsonObject req;
                req.insert(QStringLiteral("cmd"), QStringLiteral("convert"));
                req.insert(QStringLiteral("id"), static_cast<qint64>(m_activeJob.requestId));
                req.insert(QStringLiteral("input"), QDir::toNativeSeparators(m_activeJob.stagedInput));
                req.insert(QStringLiteral("output"), QDir::toNativeSeparators(m_activeJob.outPdfPath));
                req.insert(QStringLiteral("filter"), m_activeJob.filterName);
                m_timeoutTimer->start();
                m_bridgeProc->write(QJsonDocument(req).toJson(QJsonDocument::Compact) + '\n');
            }
        } else if (ev == QLatin1String("error")) {
            m_bridgeStarting = false;
            m_daemonReady = false;
            m_useFallbackOnly = true;
            killDaemonProcesses();
            if (m_hasActiveJob && !m_fallbackProc) {
                startFallbackCli(m_activeJob);
            }
        } else if (ev == QLatin1String("done")) {
            const uint64_t rid = static_cast<uint64_t>(obj.value(QStringLiteral("id")).toInteger());
            if (!m_hasActiveJob || rid != m_activeJob.requestId) {
                continue;
            }
            const bool ok = obj.value(QStringLiteral("ok")).toBool();
            if (ok && QFileInfo::exists(m_activeJob.outPdfPath) && QFileInfo(m_activeJob.outPdfPath).size() > 0) {
                finishActiveJob(m_activeJob.outPdfPath, {});
            } else {
                const QString err = obj.value(QStringLiteral("error")).toString();
                finishActiveJob({}, err.isEmpty()
                                        ? tr("LibreOffice could not convert this document. It may be damaged or encrypted.")
                                        : err);
            }
        }
    }
}

void OfficeDaemon::onBridgeProcessFinished(int /*exitCode*/, QProcess::ExitStatus /*exitStatus*/) {
    if (m_shuttingDown) {
        return;
    }
    const bool hadActive = m_hasActiveJob;
    m_bridgeStarting = false;
    m_daemonReady = false;
    killDaemonProcesses();

    if (hadActive && !m_fallbackProc) {
        // Fall back transparently to one-shot CLI conversion if the daemon exited unexpectedly.
        startFallbackCli(m_activeJob);
    }
}

void OfficeDaemon::onBridgeProcessError(QProcess::ProcessError /*error*/) {
    if (m_shuttingDown) {
        return;
    }
    m_bridgeStarting = false;
    m_daemonReady = false;
    m_useFallbackOnly = true;
    killDaemonProcesses();
    if (m_hasActiveJob && !m_fallbackProc) {
        startFallbackCli(m_activeJob);
    }
}

void OfficeDaemon::startFallbackCli(const Job& job) {
    const QString outDir = QFileInfo(job.outPdfPath).absolutePath();
    m_fallbackProc = new QProcess(this);
    connect(m_fallbackProc, &QProcess::finished, this, &OfficeDaemon::onFallbackProcessFinished);
    connect(m_fallbackProc, &QProcess::errorOccurred, this, &OfficeDaemon::onFallbackProcessError);

    const QString profUrl = QUrl::fromLocalFile(m_profileDir).toString();
    const QStringList args = {
        QStringLiteral("-env:UserInstallation=%1").arg(profUrl),
        QStringLiteral("--headless"),
        QStringLiteral("--norestore"),
        QStringLiteral("--nolockcheck"),
        QStringLiteral("--nodefault"),
        QStringLiteral("--nofirststartwizard"),
        QStringLiteral("--convert-to"),
        QStringLiteral("pdf"),
        QStringLiteral("--outdir"),
        QDir::toNativeSeparators(outDir),
        QDir::toNativeSeparators(job.stagedInput)
    };
    m_timeoutTimer->start();
    m_fallbackProc->start(job.sofficePath, args);
    assignProcessToJob(m_jobObject, m_fallbackProc);
}

void OfficeDaemon::onFallbackProcessFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    QProcess* proc = m_fallbackProc;
    m_fallbackProc = nullptr;
    QString stderrText;
    if (proc) {
        stderrText = QString::fromUtf8(proc->readAllStandardError()).trimmed();
        proc->deleteLater();
    }
    if (!m_hasActiveJob) {
        return;
    }

    // LibreOffice CLI names output after stagedInput's base name.
    const QFileInfo stagedInfo(m_activeJob.stagedInput);
    const QString produced = QDir(QFileInfo(m_activeJob.outPdfPath).absolutePath())
                                 .filePath(stagedInfo.completeBaseName() + QStringLiteral(".pdf"));
    if (exitStatus == QProcess::NormalExit && exitCode == 0 &&
        QFileInfo::exists(produced) && QFileInfo(produced).size() > 0) {
        if (produced != m_activeJob.outPdfPath) {
            QFile::remove(m_activeJob.outPdfPath);
            QFile::rename(produced, m_activeJob.outPdfPath);
        }
        finishActiveJob(m_activeJob.outPdfPath, {});
    } else {
        QString msg = tr("LibreOffice could not convert this document. It may be damaged, encrypted, or unsupported.");
        if (!stderrText.isEmpty()) {
            msg += QStringLiteral("\n\n%1").arg(stderrText.left(400));
        }
        finishActiveJob({}, msg);
    }
}

void OfficeDaemon::onFallbackProcessError(QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) {
        return;
    }
    QProcess* proc = m_fallbackProc;
    m_fallbackProc = nullptr;
    const QString detail = proc ? proc->errorString() : tr("Unknown error");
    if (proc) {
        proc->deleteLater();
    }
    if (m_hasActiveJob) {
        finishActiveJob({}, tr("Failed to launch LibreOffice: %1").arg(detail));
    }
}

void OfficeDaemon::onJobTimeout() {
    if (!m_hasActiveJob) {
        return;
    }
    if (m_fallbackProc) {
        disconnect(m_fallbackProc, nullptr, this, nullptr);
        m_fallbackProc->kill();
        m_fallbackProc->waitForFinished(2000);
        m_fallbackProc->deleteLater();
        m_fallbackProc = nullptr;
    } else {
        killDaemonProcesses();
    }
    finishActiveJob({}, tr("Converting this document took longer than 90 seconds and was stopped."));
}

void OfficeDaemon::finishActiveJob(const QString& pdfPath, const QString& errorMessage) {
    m_timeoutTimer->stop();
    const Job done = m_activeJob;
    m_hasActiveJob = false;

    cleanupStagedInput(done.stagedInput);
    if (!pdfPath.isEmpty() && errorMessage.isEmpty()) {
        insertCacheEntry(done.cacheKey, pdfPath);
    } else {
        QFile::remove(done.outPdfPath);
    }

    emit conversionFinished(done.requestId, done.sourcePath, pdfPath, errorMessage);
    processNextJob();
}

void OfficeDaemon::killDaemonProcesses() {
    m_daemonReady = false;
    m_bridgeStarting = false;

    if (m_bridgeProc) {
        QProcess* bp = m_bridgeProc;
        m_bridgeProc = nullptr;
        disconnect(bp, nullptr, this, nullptr);
        if (bp->state() != QProcess::NotRunning) {
            bp->write("{\"cmd\":\"quit\"}\n");
            bp->closeWriteChannel();
            if (!bp->waitForFinished(1200)) {
                bp->kill();
                bp->waitForFinished(1500);
            }
        }
        bp->deleteLater();
    }

    if (m_sofficeProc) {
        QProcess* sp = m_sofficeProc;
        m_sofficeProc = nullptr;
        disconnect(sp, nullptr, this, nullptr);
        if (sp->state() != QProcess::NotRunning) {
            if (!sp->waitForFinished(1500)) {
                sp->kill();
                sp->waitForFinished(1500);
            }
        }
        sp->deleteLater();
    }
}

void OfficeDaemon::shutdown() {
    if (m_shuttingDown) {
        return;
    }
    m_shuttingDown = true;

    if (m_timeoutTimer) {
        m_timeoutTimer->stop();
    }
    for (const Job& j : m_pendingJobs) {
        cleanupStagedInput(j.stagedInput);
    }
    m_pendingJobs.clear();
    if (m_hasActiveJob) {
        cleanupStagedInput(m_activeJob.stagedInput);
        m_hasActiveJob = false;
    }

    if (m_fallbackProc) {
        disconnect(m_fallbackProc, nullptr, this, nullptr);
        if (m_fallbackProc->state() != QProcess::NotRunning) {
            m_fallbackProc->kill();
            m_fallbackProc->waitForFinished(1500);
        }
        m_fallbackProc->deleteLater();
        m_fallbackProc = nullptr;
    }

    killDaemonProcesses();

    m_cache.clear();
    m_cacheOrder.clear();
    m_cacheBytes = 0;
    m_sessionDir.reset();
}

void OfficeDaemon::clearCache() {
    for (auto it = m_cache.constBegin(); it != m_cache.constEnd(); ++it) {
        if (!(m_hasActiveJob && m_activeJob.outPdfPath == it.value().pdfPath)) {
            QFile::remove(it.value().pdfPath);
        }
    }
    m_cache.clear();
    m_cacheOrder.clear();
    m_cacheBytes = 0;
}

} // namespace QuickView::Office
