#include "viewers/office/OfficeViewer.h"

#include "viewers/office/OfficeDaemon.h"
#include "viewers/pdf/PdfViewer.h"

#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace QuickView::Office {

OfficeViewer::OfficeViewer(QWidget* parent)
    : IViewer(parent) {
    m_loadingDelayTimer = new QTimer(this);
    m_loadingDelayTimer->setSingleShot(true);
    m_loadingDelayTimer->setInterval(180);
    connect(m_loadingDelayTimer, &QTimer::timeout, this, [this]() {
        if (m_pendingShowLoading && !m_loaded) {
            m_contentStack->setCurrentWidget(m_loadingPage);
        }
    });

    buildUi();

    connect(&OfficeDaemon::instance(), &OfficeDaemon::conversionFinished,
            this, &OfficeViewer::onConversionFinished);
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
        m_pendingShowLoading = false;
        m_loadingDelayTimer->stop();
        const QFileInfo fi(m_currentFilePath);
        const QString name = fi.fileName();
        const QString ext = fi.suffix().toLower();
        const bool isWord = (ext == QLatin1String("doc") || ext == QLatin1String("docx"));
        const int count = m_pdfViewer->pageCount();
        m_contentStack->setCurrentWidget(m_pdfViewer);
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
        m_pendingShowLoading = false;
        m_loadingDelayTimer->stop();
        m_lastError = err;
        showErrorState(tr("Cannot Display Converted Document"), err, false);
        emit loadFailed(m_currentFilePath, err);
    });
    connect(m_pdfViewer, &IViewer::statusMessageChanged, this, [this](const QString& msg) {
        if (m_loaded) {
            QString clean = msg;
            const QString cachedBase = QFileInfo(m_pdfViewer->currentFilePath()).fileName();
            if (!cachedBase.isEmpty()) {
                clean.replace(cachedBase, QFileInfo(m_currentFilePath).fileName());
            }
            emit statusMessageChanged(clean);
        }
    });
    m_contentStack->addWidget(m_pdfViewer);

    // Page 1: Converting progress card (shown only if conversion exceeds 180 ms)
    m_loadingPage = new QWidget(m_contentStack);
    auto* loadOuter = new QVBoxLayout(m_loadingPage);
    loadOuter->addStretch(1);
    auto* loadCard = new QFrame(m_loadingPage);
    loadCard->setObjectName(QStringLiteral("statusCard"));
    loadCard->setMaximumWidth(500);
    auto* loadLayout = new QVBoxLayout(loadCard);
    loadLayout->setContentsMargins(28, 28, 28, 28);
    loadLayout->setSpacing(12);
    m_loadingTitle = new QLabel(tr("Converting Document…"), loadCard);
    m_loadingTitle->setObjectName(QStringLiteral("statusTitle"));
    m_loadingTitle->setWordWrap(true);
    m_loadingDetail = new QLabel(loadCard);
    m_loadingDetail->setObjectName(QStringLiteral("statusMessage"));
    m_loadingDetail->setWordWrap(true);
    m_progressBar = new QProgressBar(loadCard);
    m_progressBar->setRange(0, 0);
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

QString OfficeViewer::tempDirPath() const {
    return OfficeDaemon::instance().sessionCacheDir();
}

QString OfficeViewer::findLibreOfficeExecutable() {
    return OfficeDaemon::findLibreOfficeExecutable();
}

QString OfficeViewer::resolveLibreOfficePath() const {
    if (!m_libreOfficeOverride.isEmpty()) {
        return QFileInfo::exists(m_libreOfficeOverride) ? m_libreOfficeOverride : QString();
    }
    return OfficeDaemon::findLibreOfficeExecutable();
}

LoadResult OfficeViewer::openFile(const QString& filePath) {
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        const QString msg = tr("The document file could not be found.");
        m_lastError = msg;
        showErrorState(tr("File Not Found"), msg, false);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }

    QFile probe(filePath);
    if (!probe.open(QIODevice::ReadOnly)) {
        const QString msg = tr("Unable to read this document: %1").arg(probe.errorString());
        m_lastError = msg;
        showErrorState(tr("Cannot Read File"), msg, false);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }
    const qint64 fileSize = probe.size();
    probe.close();

    if (fileSize <= 0) {
        const QString msg = tr("This document file is empty or damaged.");
        m_lastError = msg;
        showErrorState(tr("Cannot Open Document"), msg, false);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }

    closeFile();
    m_currentFilePath = info.absoluteFilePath();
    m_lastError.clear();
    m_loaded = false;

    const QString sofficePath = resolveLibreOfficePath();
    if (sofficePath.isEmpty()) {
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

    // Fast path: already converted & cached (from earlier preview or background Explorer pre-warm)!
    const QString cachedPdf = OfficeDaemon::instance().lookupCachedPdf(m_currentFilePath);
    if (!cachedPdf.isEmpty()) {
        openConvertedPdf(cachedPdf);
        return LoadResult::success();
    }

    // Slow path: queue conversion on warm LibreOffice daemon. Delay showing spinner by 180 ms
    // so warm conversions feel crisp with zero distracting flash.
    m_pendingShowLoading = true;
    showLoadingState(tr("Converting Document…"),
                     tr("Preparing \"%1\" for read-only preview with LibreOffice…").arg(info.fileName()));
    m_contentStack->setCurrentWidget(m_pdfViewer);
    m_loadingDelayTimer->start();
    emit statusMessageChanged(tr("Converting %1…").arg(info.fileName()));

    m_activeRequestId = OfficeDaemon::instance().requestConvert(m_currentFilePath, false, m_libreOfficeOverride);
    return LoadResult::success();
}

void OfficeViewer::openConvertedPdf(const QString& pdfPath) {
    m_pendingShowLoading = false;
    m_loadingDelayTimer->stop();
    m_contentStack->setCurrentWidget(m_pdfViewer);
    const LoadResult res = m_pdfViewer->openFile(pdfPath);
    if (!res.ok) {
        m_lastError = res.errorMessage;
        showErrorState(tr("Cannot Display Document"), res.errorMessage, false);
        emit loadFailed(m_currentFilePath, res.errorMessage);
    }
}

void OfficeViewer::onConversionFinished(
    uint64_t requestId,
    const QString& sourcePath,
    const QString& pdfPath,
    const QString& errorMessage
) {
    if (requestId != m_activeRequestId || sourcePath != m_currentFilePath) {
        return;
    }
    m_activeRequestId = 0;
    m_pendingShowLoading = false;
    m_loadingDelayTimer->stop();

    if (!errorMessage.isEmpty() || pdfPath.isEmpty()) {
        m_lastError = errorMessage.isEmpty()
                          ? tr("LibreOffice could not convert this document. It may be damaged or encrypted.")
                          : errorMessage;
        showErrorState(tr("Conversion Failed"), m_lastError, false);
        emit statusMessageChanged(tr("Document conversion failed"));
        emit loadFailed(m_currentFilePath, m_lastError);
        return;
    }

    openConvertedPdf(pdfPath);
}

void OfficeViewer::closeFile() {
    m_activeRequestId = 0;
    m_pendingShowLoading = false;
    if (m_loadingDelayTimer) {
        m_loadingDelayTimer->stop();
    }
    if (m_pdfViewer) {
        m_pdfViewer->closeFileAndWait();
    }
    m_currentFilePath.clear();
    m_lastError.clear();
    m_loaded = false;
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
}

void OfficeViewer::showErrorState(const QString& title, const QString& message, bool showLocateButton) {
    m_errorTitle->setText(title);
    m_errorBody->setText(message);
    m_locateBtn->setVisible(showLocateButton);
    m_retryBtn->setVisible(!m_currentFilePath.isEmpty());
    m_contentStack->setCurrentWidget(m_errorPage);
}

} // namespace QuickView::Office
