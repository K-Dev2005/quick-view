#include "viewers/office/OfficeViewer.h"

#include "viewers/pdf/PdfViewer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMetaObject>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace QuickView::Office {

OfficeViewer::OfficeViewer(QWidget* parent)
    : IViewer(parent)
    , m_generation(std::make_shared<std::atomic<uint64_t>>(0)) {
    m_timeoutTimer = new QTimer(this);
    m_timeoutTimer->setSingleShot(true);
    m_timeoutTimer->setInterval(kConversionTimeoutMs);
    connect(m_timeoutTimer, &QTimer::timeout, this, &OfficeViewer::onConversionTimeout);

    buildUi();
}

OfficeViewer::~OfficeViewer() {
    closeFile();
}

void OfficeViewer::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_contentStack = new QStackedWidget(this);
    root->addWidget(m_contentStack, 1);

    // Page 0: Embedded read-only PDF viewer
    m_pdfViewer = new Pdf::PdfViewer(m_contentStack);
    m_pdfViewer->setReadOnlyMode(true);
    connect(m_pdfViewer, &IViewer::fileLoaded, this, [this](const QString&) {
        m_loaded = true;
        const QFileInfo fi(m_currentFilePath);
        const QString name = fi.fileName();
        const QString ext = fi.suffix().toLower();
        const bool isWord = (ext == QLatin1String("doc") || ext == QLatin1String("docx"));
        const int count = m_pdfViewer->pageCount();
        emit fileLoaded(m_currentFilePath);
        if (isWord) {
            emit statusMessageChanged(
                tr("%1  •  %2 %3  •  Read-only Word preview")
                    .arg(name)
                    .arg(count)
                    .arg(count == 1 ? tr("page") : tr("pages"))
            );
        } else {
            emit statusMessageChanged(
                tr("%1  •  %2 %3  •  Read-only PowerPoint preview")
                    .arg(name)
                    .arg(count)
                    .arg(count == 1 ? tr("slide") : tr("slides"))
            );
        }
    });
    connect(m_pdfViewer, &IViewer::loadFailed, this, [this](const QString&, const QString& err) {
        m_lastError = err;
        showErrorState(tr("Cannot Display Converted Presentation"), err, false);
        emit loadFailed(m_currentFilePath, err);
    });
    connect(m_pdfViewer, &IViewer::statusMessageChanged, this, [this](const QString& msg) {
        if (m_loaded) {
            QString clean = msg;
            clean.replace(QStringLiteral("source.pdf"), QFileInfo(m_currentFilePath).fileName());
            emit statusMessageChanged(clean);
        }
    });
    m_contentStack->addWidget(m_pdfViewer);

    // Page 1: Converting progress card
    m_loadingPage = new QWidget(m_contentStack);
    auto* loadOuter = new QVBoxLayout(m_loadingPage);
    loadOuter->addStretch(1);
    auto* loadCard = new QFrame(m_loadingPage);
    loadCard->setObjectName(QStringLiteral("statusCard"));
    loadCard->setMaximumWidth(500);
    auto* loadLayout = new QVBoxLayout(loadCard);
    loadLayout->setContentsMargins(28, 28, 28, 28);
    loadLayout->setSpacing(12);
    m_loadingTitle = new QLabel(tr("Converting Presentation…"), loadCard);
    m_loadingTitle->setObjectName(QStringLiteral("statusTitle"));
    m_loadingTitle->setWordWrap(true);
    m_loadingDetail = new QLabel(loadCard);
    m_loadingDetail->setObjectName(QStringLiteral("statusMessage"));
    m_loadingDetail->setWordWrap(true);
    m_progressBar = new QProgressBar(loadCard);
    m_progressBar->setRange(0, 0); // Indeterminate
    m_progressBar->setTextVisible(false);
    loadLayout->addWidget(m_loadingTitle);
    loadLayout->addWidget(m_loadingDetail);
    loadLayout->addWidget(m_progressBar);
    auto* loadRow = new QHBoxLayout();
    loadRow->addStretch(1);
    loadRow->addWidget(loadCard, 1);
    loadRow->addStretch(1);
    loadOuter->addLayout(loadRow);
    loadOuter->addStretch(1);
    m_contentStack->addWidget(m_loadingPage);

    // Page 2: Error / Missing LibreOffice card
    m_errorPage = new QWidget(m_contentStack);
    auto* errOuter = new QVBoxLayout(m_errorPage);
    errOuter->addStretch(1);
    auto* errCard = new QFrame(m_errorPage);
    errCard->setObjectName(QStringLiteral("statusCard"));
    errCard->setMaximumWidth(560);
    auto* errLayout = new QVBoxLayout(errCard);
    errLayout->setContentsMargins(28, 28, 28, 28);
    errLayout->setSpacing(12);

    m_errorBadge = new QLabel(tr("OFFICE PREVIEW"), errCard);
    m_errorBadge->setObjectName(QStringLiteral("statusBadge"));
    m_errorBadge->setProperty("severity", "warn");
    m_errorTitle = new QLabel(errCard);
    m_errorTitle->setObjectName(QStringLiteral("statusTitle"));
    m_errorTitle->setWordWrap(true);
    m_errorBody = new QLabel(errCard);
    m_errorBody->setObjectName(QStringLiteral("statusMessage"));
    m_errorBody->setWordWrap(true);
    m_errorBody->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto* btnRow = new QHBoxLayout();
    m_locateBtn = new QPushButton(tr("Locate soffice.exe…"), errCard);
    m_locateBtn->setObjectName(QStringLiteral("primaryButton"));
    connect(m_locateBtn, &QPushButton::clicked, this, &OfficeViewer::locateLibreOffice);
    m_retryBtn = new QPushButton(tr("Retry"), errCard);
    connect(m_retryBtn, &QPushButton::clicked, this, &OfficeViewer::retryConversion);
    btnRow->addWidget(m_locateBtn);
    btnRow->addWidget(m_retryBtn);
    btnRow->addStretch(1);

    errLayout->addWidget(m_errorBadge, 0, Qt::AlignLeft);
    errLayout->addWidget(m_errorTitle);
    errLayout->addWidget(m_errorBody);
    errLayout->addLayout(btnRow);

    auto* errRow = new QHBoxLayout();
    errRow->addStretch(1);
    errRow->addWidget(errCard, 1);
    errRow->addStretch(1);
    errOuter->addLayout(errRow);
    errOuter->addStretch(1);
    m_contentStack->addWidget(m_errorPage);
}

QWidget* OfficeViewer::toolbarWidget() {
    return m_pdfViewer ? m_pdfViewer->toolbarWidget() : nullptr;
}

bool OfficeViewer::handleEscape() {
    return m_pdfViewer ? m_pdfViewer->handleEscape() : false;
}

int OfficeViewer::pageCount() const {
    return m_pdfViewer ? m_pdfViewer->pageCount() : 0;
}

QString OfficeViewer::resolveLibreOfficePath() const {
    if (!m_libreOfficeOverride.isEmpty()) {
        return QFileInfo::exists(m_libreOfficeOverride) ? m_libreOfficeOverride : QString();
    }
    return findLibreOfficeExecutable();
}

QString OfficeViewer::findLibreOfficeExecutable() {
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

LoadResult OfficeViewer::openFile(const QString& filePath) {
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        const QString msg = tr("The presentation file could not be found.");
        m_lastError = msg;
        showErrorState(tr("File Not Found"), msg, false);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }

    QFile probe(filePath);
    if (!probe.open(QIODevice::ReadOnly)) {
        const QString msg = tr("Unable to read this presentation: %1").arg(probe.errorString());
        m_lastError = msg;
        showErrorState(tr("Cannot Read File"), msg, false);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }
    const qint64 fileSize = probe.size();
    probe.close();

    if (fileSize <= 0) {
        const QString msg = tr("This presentation file is empty or damaged.");
        m_lastError = msg;
        showErrorState(tr("Cannot Open Presentation"), msg, false);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }

    cleanupActiveJob();
    m_currentFilePath = info.absoluteFilePath();
    m_lastError.clear();
    m_loaded = false;
    m_libreOfficeMissing = false;

    const QString sofficePath = resolveLibreOfficePath();
    if (sofficePath.isEmpty()) {
        m_libreOfficeMissing = true;
        const QString msg = tr(
            "LibreOffice is required to preview Word (.doc / .docx) and PowerPoint (.ppt / .pptx) files.\n\n"
            "Install LibreOffice from https://www.libreoffice.org (all other file types work without it), "
            "or click \"Locate soffice.exe…\" if it is installed in a custom folder."
        );
        m_lastError = msg;
        showErrorState(tr("LibreOffice Not Found"), msg, true);
        emit statusMessageChanged(tr("LibreOffice is required to preview Word and PowerPoint files"));
        emit loadFailed(m_currentFilePath, msg);
        return LoadResult::failure(msg);
    }

    m_tempDir = std::make_unique<QTemporaryDir>();
    if (!m_tempDir->isValid()) {
        const QString msg = tr("Could not create a temporary directory for PowerPoint conversion.");
        m_lastError = msg;
        showErrorState(tr("Conversion Failed"), msg, false);
        emit loadFailed(m_currentFilePath, msg);
        return LoadResult::failure(msg);
    }
    m_tempDir->setAutoRemove(true);

    const QString ext = info.suffix().toLower();
    const QString stagedInput = m_tempDir->filePath(QStringLiteral("source.%1").arg(ext));
    const QString outDir = m_tempDir->filePath(QStringLiteral("pdf_out"));
    const QString profileDir = m_tempDir->filePath(QStringLiteral("lo_profile"));
    QDir().mkpath(outDir);
    QDir().mkpath(profileDir);
    m_expectedPdfPath = QDir(outDir).filePath(QStringLiteral("source.pdf"));

    showLoadingState(tr("Converting Document…"),
                     tr("Preparing \"%1\" for read-only preview with LibreOffice…").arg(info.fileName()));
    emit statusMessageChanged(tr("Converting %1 to PDF…").arg(info.fileName()));

    const uint64_t generation = m_generation->fetch_add(1, std::memory_order_relaxed) + 1;
    const QString absSource = m_currentFilePath;
    QPointer<OfficeViewer> self(this);
    auto genToken = m_generation;

    // Stage a read-only copy off the UI thread so the original is never touched and Unicode names stay safe.
    QThreadPool::globalInstance()->start([self, genToken, generation, absSource, stagedInput, sofficePath, outDir, profileDir]() {
        if (generation != genToken->load(std::memory_order_relaxed)) {
            return;
        }
        const bool copied = QFile::copy(absSource, stagedInput);
        if (generation != genToken->load(std::memory_order_relaxed)) {
            return;
        }
        if (QCoreApplication* app = QCoreApplication::instance()) {
            QMetaObject::invokeMethod(
                app,
                [self, generation, copied, sofficePath, stagedInput, outDir, profileDir]() {
                    if (!self) {
                        return;
                    }
                    if (!copied) {
                        self->m_lastError = tr("Could not copy presentation into temporary workspace.");
                        self->showErrorState(tr("Conversion Failed"), self->m_lastError, false);
                        self->cleanupActiveJob();
                        emit self->loadFailed(self->m_currentFilePath, self->m_lastError);
                        return;
                    }
                    self->startConversionProcess(generation, sofficePath, stagedInput, outDir, profileDir);
                },
                Qt::QueuedConnection
            );
        }
    });

    return LoadResult::success();
}

void OfficeViewer::startConversionProcess(
    uint64_t generation,
    const QString& sofficePath,
    const QString& stagedInput,
    const QString& outDir,
    const QString& profileDir
) {
    if (generation != m_generation->load(std::memory_order_relaxed)) {
        return;
    }

    m_process = new QProcess(this);
    connect(m_process, &QProcess::finished, this, &OfficeViewer::onProcessFinished);
    connect(m_process, &QProcess::errorOccurred, this, &OfficeViewer::onProcessError);

    const QString profileUrl = QUrl::fromLocalFile(profileDir).toString();
    const QStringList args = {
        QStringLiteral("-env:UserInstallation=%1").arg(profileUrl),
        QStringLiteral("--headless"),
        QStringLiteral("--norestore"),
        QStringLiteral("--nolockcheck"),
        QStringLiteral("--nodefault"),
        QStringLiteral("--nofirststartwizard"),
        QStringLiteral("--convert-to"),
        QStringLiteral("pdf"),
        QStringLiteral("--outdir"),
        QDir::toNativeSeparators(outDir),
        QDir::toNativeSeparators(stagedInput)
    };

    m_timeoutTimer->start();
    m_process->start(sofficePath, args);
}

void OfficeViewer::onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    m_timeoutTimer->stop();
    QProcess* proc = m_process;
    m_process = nullptr;

    QString stderrText;
    if (proc) {
        stderrText = QString::fromUtf8(proc->readAllStandardError()).trimmed();
        proc->deleteLater();
    }

    const QFileInfo pdfInfo(m_expectedPdfPath);
    if (exitStatus != QProcess::NormalExit || exitCode != 0 || !pdfInfo.exists() || pdfInfo.size() <= 0) {
        QString msg = tr("LibreOffice could not convert this document. It may be damaged, encrypted, or unsupported.");
        if (!stderrText.isEmpty()) {
            msg += QStringLiteral("\n\n%1").arg(stderrText.left(400));
        }
        m_lastError = msg;
        cleanupActiveJob();
        showErrorState(tr("Conversion Failed"), msg, false);
        emit statusMessageChanged(tr("PowerPoint conversion failed"));
        emit loadFailed(m_currentFilePath, msg);
        return;
    }

    m_contentStack->setCurrentWidget(m_pdfViewer);
    const LoadResult res = m_pdfViewer->openFile(m_expectedPdfPath);
    if (!res.ok) {
        m_lastError = res.errorMessage;
        cleanupActiveJob();
        showErrorState(tr("Cannot Display Presentation"), res.errorMessage, false);
        emit loadFailed(m_currentFilePath, res.errorMessage);
    }
}

void OfficeViewer::onProcessError(QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
        m_timeoutTimer->stop();
        QProcess* proc = m_process;
        m_process = nullptr;
        const QString detail = proc ? proc->errorString() : tr("Unknown error");
        if (proc) {
            proc->deleteLater();
        }
        m_lastError = tr("Failed to launch LibreOffice: %1").arg(detail);
        cleanupActiveJob();
        showErrorState(tr("Cannot Start LibreOffice"), m_lastError, true);
        emit loadFailed(m_currentFilePath, m_lastError);
    }
}

void OfficeViewer::onConversionTimeout() {
    if (m_process) {
        disconnect(m_process, nullptr, this, nullptr);
        m_process->kill();
        m_process->waitForFinished(3000);
        m_process->deleteLater();
        m_process = nullptr;
    }
    m_lastError = tr("Converting this presentation took longer than 90 seconds and was stopped.");
    cleanupActiveJob();
    showErrorState(tr("Conversion Timed Out"), m_lastError, false);
    emit statusMessageChanged(tr("PowerPoint conversion timed out"));
    emit loadFailed(m_currentFilePath, m_lastError);
}

void OfficeViewer::cleanupActiveJob() {
    m_generation->fetch_add(1, std::memory_order_relaxed);
    if (m_timeoutTimer) {
        m_timeoutTimer->stop();
    }
    if (m_process) {
        disconnect(m_process, nullptr, this, nullptr);
        if (m_process->state() != QProcess::NotRunning) {
            m_process->kill();
            m_process->waitForFinished(3000);
        }
        m_process->deleteLater();
        m_process = nullptr;
    }
    // Wait for MuPDF worker thread to release the temp PDF handle before deleting m_tempDir!
    if (m_pdfViewer) {
        m_pdfViewer->closeFileAndWait();
    }
    m_expectedPdfPath.clear();
    m_tempDir.reset();
    m_loaded = false;
}

void OfficeViewer::closeFile() {
    cleanupActiveJob();
    m_currentFilePath.clear();
    m_lastError.clear();
}

void OfficeViewer::locateLibreOffice() {
    const QString chosen = QFileDialog::getOpenFileName(
        this,
        tr("Locate LibreOffice (soffice.exe)"),
        QStringLiteral("C:/Program Files"),
        tr("LibreOffice Executable (soffice.exe soffice.com);;All Files (*.*)")
    );
    if (chosen.isEmpty()) {
        return;
    }
    QSettings settings;
    settings.setValue(QStringLiteral("office/sofficePath"), chosen);
    retryConversion();
}

void OfficeViewer::retryConversion() {
    if (!m_currentFilePath.isEmpty()) {
        (void)openFile(m_currentFilePath);
    }
}

void OfficeViewer::showLoadingState(const QString& title, const QString& detail) {
    m_loadingTitle->setText(title);
    m_loadingDetail->setText(detail);
    m_contentStack->setCurrentWidget(m_loadingPage);
}

void OfficeViewer::showErrorState(const QString& title, const QString& message, bool showLocateButton) {
    m_errorTitle->setText(title);
    m_errorBody->setText(message);
    m_locateBtn->setVisible(showLocateButton);
    m_retryBtn->setVisible(!m_currentFilePath.isEmpty());
    m_contentStack->setCurrentWidget(m_errorPage);
}

} // namespace QuickView::Office
