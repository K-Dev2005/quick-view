#include "viewers/pdf/PdfViewer.h"

#include "viewers/pdf/PdfDocumentWorker.h"
#include "viewers/pdf/PdfThumbnailModel.h"

#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMetaObject>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

namespace QuickView::Pdf {

PdfViewer::PdfViewer(QWidget* parent)
    : IViewer(parent) {
    qRegisterMetaType<DocumentInfo>("QuickView::Pdf::DocumentInfo");
    qRegisterMetaType<RenderedPage>("QuickView::Pdf::RenderedPage");
    qRegisterMetaType<SearchResult>("QuickView::Pdf::SearchResult");
    qRegisterMetaType<SearchMatch>("QuickView::Pdf::SearchMatch");

    buildToolbar();
    buildUi();
    startWorkerThread();

    // Shortcuts scoped to the PDF viewer widget
    auto* findShortcut = new QShortcut(QKeySequence::Find, this);
    connect(findShortcut, &QShortcut::activated, this, &PdfViewer::toggleSearchBar);

    auto* findNextShortcut = new QShortcut(QKeySequence::FindNext, this);
    connect(findNextShortcut, &QShortcut::activated, this, &PdfViewer::findNext);

    auto* findPrevShortcut = new QShortcut(QKeySequence::FindPrevious, this);
    connect(findPrevShortcut, &QShortcut::activated, this, &PdfViewer::findPrevious);

    auto* zoomInShortcut = new QShortcut(QKeySequence::ZoomIn, this);
    connect(zoomInShortcut, &QShortcut::activated, m_pdfView, &PdfView::zoomIn);

    auto* zoomOutShortcut = new QShortcut(QKeySequence::ZoomOut, this);
    connect(zoomOutShortcut, &QShortcut::activated, m_pdfView, &PdfView::zoomOut);

    auto* fitWidthShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_1), this);
    connect(fitWidthShortcut, &QShortcut::activated, m_pdfView, [this]() { m_pdfView->setZoomMode(ZoomMode::FitWidth); });

    auto* fitPageShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_0), this);
    connect(fitPageShortcut, &QShortcut::activated, m_pdfView, [this]() { m_pdfView->setZoomMode(ZoomMode::FitPage); });

    auto* thumbsShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_B), this);
    connect(thumbsShortcut, &QShortcut::activated, this, &PdfViewer::toggleThumbnails);
}

PdfViewer::~PdfViewer() {
    closeFile();
    stopWorkerThread();
    // m_toolbar might not be parented to `this` if moved into QToolBar; guard deletion.
    if (m_toolbar && !m_toolbar->parent()) {
        delete m_toolbar;
        m_toolbar = nullptr;
    }
}

void PdfViewer::buildToolbar() {
    m_toolbar = new QWidget(this);
    auto* layout = new QHBoxLayout(m_toolbar);
    layout->setContentsMargins(6, 0, 6, 0);
    layout->setSpacing(4);

    m_thumbsToggleBtn = new QToolButton(m_toolbar);
    m_thumbsToggleBtn->setText(tr("Pages"));
    m_thumbsToggleBtn->setCheckable(true);
    m_thumbsToggleBtn->setChecked(true);
    m_thumbsToggleBtn->setToolTip(tr("Toggle page thumbnails (Ctrl+B)"));
    connect(m_thumbsToggleBtn, &QToolButton::clicked, this, &PdfViewer::toggleThumbnails);
    layout->addWidget(m_thumbsToggleBtn);

    auto* sep1 = new QFrame(m_toolbar);
    sep1->setFrameShape(QFrame::VLine);
    sep1->setFrameShadow(QFrame::Sunken);
    layout->addWidget(sep1);

    m_prevPageBtn = new QToolButton(m_toolbar);
    m_prevPageBtn->setArrowType(Qt::LeftArrow);
    m_prevPageBtn->setToolTip(tr("Previous page"));
    connect(m_prevPageBtn, &QToolButton::clicked, this, [this]() { goToPage(currentPage() - 1); });
    layout->addWidget(m_prevPageBtn);

    m_pageSpinBox = new QSpinBox(m_toolbar);
    m_pageSpinBox->setMinimum(1);
    m_pageSpinBox->setMaximum(1);
    m_pageSpinBox->setFixedWidth(56);
    m_pageSpinBox->setAlignment(Qt::AlignCenter);
    connect(m_pageSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int val) {
        if (val - 1 != currentPage()) {
            goToPage(val - 1);
        }
    });
    layout->addWidget(m_pageSpinBox);

    m_pageCountLabel = new QLabel(tr("/ 0"), m_toolbar);
    m_pageCountLabel->setMinimumWidth(36);
    layout->addWidget(m_pageCountLabel);

    m_nextPageBtn = new QToolButton(m_toolbar);
    m_nextPageBtn->setArrowType(Qt::RightArrow);
    m_nextPageBtn->setToolTip(tr("Next page"));
    connect(m_nextPageBtn, &QToolButton::clicked, this, [this]() { goToPage(currentPage() + 1); });
    layout->addWidget(m_nextPageBtn);

    auto* sep2 = new QFrame(m_toolbar);
    sep2->setFrameShape(QFrame::VLine);
    sep2->setFrameShadow(QFrame::Sunken);
    layout->addWidget(sep2);

    m_zoomOutBtn = new QToolButton(m_toolbar);
    m_zoomOutBtn->setText(QStringLiteral("−"));
    m_zoomOutBtn->setToolTip(tr("Zoom out (Ctrl+-)"));
    connect(m_zoomOutBtn, &QToolButton::clicked, this, [this]() { m_pdfView->zoomOut(); });
    layout->addWidget(m_zoomOutBtn);

    m_zoomLabel = new QLabel(tr("100%"), m_toolbar);
    m_zoomLabel->setMinimumWidth(46);
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_zoomLabel);

    m_zoomInBtn = new QToolButton(m_toolbar);
    m_zoomInBtn->setText(QStringLiteral("+"));
    m_zoomInBtn->setToolTip(tr("Zoom in (Ctrl++)"));
    connect(m_zoomInBtn, &QToolButton::clicked, this, [this]() { m_pdfView->zoomIn(); });
    layout->addWidget(m_zoomInBtn);

    m_fitWidthBtn = new QToolButton(m_toolbar);
    m_fitWidthBtn->setText(tr("Fit Width"));
    m_fitWidthBtn->setCheckable(true);
    m_fitWidthBtn->setChecked(true);
    m_fitWidthBtn->setToolTip(tr("Fit page width (Ctrl+1)"));
    connect(m_fitWidthBtn, &QToolButton::clicked, this, [this]() { m_pdfView->setZoomMode(ZoomMode::FitWidth); });
    layout->addWidget(m_fitWidthBtn);

    m_fitPageBtn = new QToolButton(m_toolbar);
    m_fitPageBtn->setText(tr("Fit Page"));
    m_fitPageBtn->setCheckable(true);
    m_fitPageBtn->setToolTip(tr("Fit whole page (Ctrl+0)"));
    connect(m_fitPageBtn, &QToolButton::clicked, this, [this]() { m_pdfView->setZoomMode(ZoomMode::FitPage); });
    layout->addWidget(m_fitPageBtn);

    auto* sep3 = new QFrame(m_toolbar);
    sep3->setFrameShape(QFrame::VLine);
    sep3->setFrameShadow(QFrame::Sunken);
    layout->addWidget(sep3);

    m_searchToggleBtn = new QToolButton(m_toolbar);
    m_searchToggleBtn->setText(tr("Find"));
    m_searchToggleBtn->setCheckable(true);
    m_searchToggleBtn->setToolTip(tr("Search text in PDF (Ctrl+F)"));
    connect(m_searchToggleBtn, &QToolButton::clicked, this, &PdfViewer::toggleSearchBar);
    layout->addWidget(m_searchToggleBtn);
}

void PdfViewer::buildSearchBar() {
    m_searchBar = new QWidget(this);
    m_searchBar->setVisible(false);

    auto* layout = new QHBoxLayout(m_searchBar);
    layout->setContentsMargins(10, 6, 10, 6);
    layout->setSpacing(6);

    auto* iconLabel = new QLabel(tr("Find:"), m_searchBar);
    layout->addWidget(iconLabel);

    m_searchInput = new QLineEdit(m_searchBar);
    m_searchInput->setPlaceholderText(tr("Search document text…"));
    m_searchInput->setClearButtonEnabled(true);
    m_searchInput->setMaximumWidth(320);
    layout->addWidget(m_searchInput, 1);

    m_searchCountLabel = new QLabel(m_searchBar);
    m_searchCountLabel->setMinimumWidth(72);
    layout->addWidget(m_searchCountLabel);

    m_searchPrevBtn = new QToolButton(m_searchBar);
    m_searchPrevBtn->setArrowType(Qt::UpArrow);
    m_searchPrevBtn->setToolTip(tr("Previous match (Shift+F3)"));
    connect(m_searchPrevBtn, &QToolButton::clicked, this, &PdfViewer::findPrevious);
    layout->addWidget(m_searchPrevBtn);

    m_searchNextBtn = new QToolButton(m_searchBar);
    m_searchNextBtn->setArrowType(Qt::DownArrow);
    m_searchNextBtn->setToolTip(tr("Next match (F3 / Enter)"));
    connect(m_searchNextBtn, &QToolButton::clicked, this, &PdfViewer::findNext);
    layout->addWidget(m_searchNextBtn);

    layout->addStretch(1);

    m_searchCloseBtn = new QToolButton(m_searchBar);
    m_searchCloseBtn->setText(QStringLiteral("✕"));
    m_searchCloseBtn->setToolTip(tr("Close search bar (Esc)"));
    connect(m_searchCloseBtn, &QToolButton::clicked, this, [this]() {
        m_searchBar->setVisible(false);
        m_searchToggleBtn->setChecked(false);
        m_searchMatches.clear();
        m_activeMatchIndex = -1;
        m_pdfView->setSearchMatches({}, -1);
    });
    layout->addWidget(m_searchCloseBtn);

    m_searchDebounce = new QTimer(this);
    m_searchDebounce->setSingleShot(true);
    m_searchDebounce->setInterval(200);
    connect(m_searchDebounce, &QTimer::timeout, this, &PdfViewer::triggerSearch);

    connect(m_searchInput, &QLineEdit::textChanged, this, [this]() {
        m_searchDebounce->start();
    });
    connect(m_searchInput, &QLineEdit::returnPressed, this, [this]() {
        if (m_searchDebounce->isActive()) {
            m_searchDebounce->stop();
            triggerSearch();
        } else {
            findNext();
        }
    });
}

void PdfViewer::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    buildSearchBar();
    root->addWidget(m_searchBar);

    m_contentStack = new QStackedWidget(this);
    root->addWidget(m_contentStack, 1);

    // Page 0: PDF viewer + thumbnail sidebar
    m_viewerPage = new QWidget(m_contentStack);
    auto* viewerLayout = new QVBoxLayout(m_viewerPage);
    viewerLayout->setContentsMargins(0, 0, 0, 0);

    m_splitter = new QSplitter(Qt::Horizontal, m_viewerPage);
    m_splitter->setChildrenCollapsible(false);

    m_thumbModel = new PdfThumbnailModel(this);
    connect(m_thumbModel, &PdfThumbnailModel::thumbnailRequested,
            this, [this](int pageIndex, double zoom, double dpr) {
                requestRender(pageIndex, zoom, dpr, true);
            });

    m_thumbList = new QListView(m_splitter);
    m_thumbList->setModel(m_thumbModel);
    m_thumbList->setViewMode(QListView::IconMode);
    m_thumbList->setFlow(QListView::TopToBottom);
    m_thumbList->setWrapping(false);
    m_thumbList->setResizeMode(QListView::Adjust);
    m_thumbList->setMovement(QListView::Static);
    m_thumbList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_thumbList->setUniformItemSizes(false);
    m_thumbList->setSpacing(8);
    m_thumbList->setMinimumWidth(148);
    m_thumbList->setMaximumWidth(240);
    m_thumbList->setIconSize(QSize(PdfThumbnailModel::kThumbnailWidthPx, 170));
    connect(m_thumbList, &QListView::clicked, this, [this](const QModelIndex& idx) {
        if (idx.isValid()) {
            goToPage(idx.row());
        }
    });

    m_pdfView = new PdfView(m_splitter);
    connect(m_pdfView, &PdfView::pageRenderNeeded,
            this, [this](int pageIndex, double zoom, double dpr) {
                requestRender(pageIndex, zoom, dpr, false);
            });
    connect(m_pdfView, &PdfView::currentPageChanged,
            this, &PdfViewer::updatePageControls);
    connect(m_pdfView, &PdfView::zoomChanged,
            this, &PdfViewer::updateZoomLabel);

    m_splitter->addWidget(m_thumbList);
    m_splitter->addWidget(m_pdfView);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setSizes({164, 860});

    viewerLayout->addWidget(m_splitter);
    m_contentStack->addWidget(m_viewerPage);

    // Page 1: Message / Loading / Error card
    m_messagePage = new QWidget(m_contentStack);
    auto* msgOuter = new QVBoxLayout(m_messagePage);
    msgOuter->addStretch(1);
    auto* msgCard = new QFrame(m_messagePage);
    msgCard->setObjectName(QStringLiteral("statusCard"));
    msgCard->setMaximumWidth(520);
    auto* msgCardLayout = new QVBoxLayout(msgCard);
    msgCardLayout->setContentsMargins(28, 28, 28, 28);
    msgCardLayout->setSpacing(10);
    m_messageTitle = new QLabel(msgCard);
    m_messageTitle->setObjectName(QStringLiteral("statusTitle"));
    m_messageTitle->setWordWrap(true);
    m_messageBody = new QLabel(msgCard);
    m_messageBody->setObjectName(QStringLiteral("statusMessage"));
    m_messageBody->setWordWrap(true);
    msgCardLayout->addWidget(m_messageTitle);
    msgCardLayout->addWidget(m_messageBody);
    auto* msgRow = new QHBoxLayout();
    msgRow->addStretch(1);
    msgRow->addWidget(msgCard, 1);
    msgRow->addStretch(1);
    msgOuter->addLayout(msgRow);
    msgOuter->addStretch(1);
    m_contentStack->addWidget(m_messagePage);

    // Page 2: Password prompt card
    m_passwordPage = new QWidget(m_contentStack);
    auto* pwdOuter = new QVBoxLayout(m_passwordPage);
    pwdOuter->addStretch(1);
    auto* pwdCard = new QFrame(m_passwordPage);
    pwdCard->setObjectName(QStringLiteral("statusCard"));
    pwdCard->setMaximumWidth(460);
    auto* pwdLayout = new QVBoxLayout(pwdCard);
    pwdLayout->setContentsMargins(28, 28, 28, 28);
    pwdLayout->setSpacing(12);
    auto* pwdTitle = new QLabel(tr("Password-Protected PDF"), pwdCard);
    pwdTitle->setObjectName(QStringLiteral("statusTitle"));
    m_passwordHint = new QLabel(tr("Enter the password to unlock and view this document."), pwdCard);
    m_passwordHint->setObjectName(QStringLiteral("statusMessage"));
    m_passwordHint->setWordWrap(true);
    m_passwordInput = new QLineEdit(pwdCard);
    m_passwordInput->setEchoMode(QLineEdit::Password);
    m_passwordInput->setPlaceholderText(tr("Document password"));
    connect(m_passwordInput, &QLineEdit::returnPressed, this, &PdfViewer::unlockWithPassword);
    auto* unlockBtn = new QPushButton(tr("Unlock PDF"), pwdCard);
    unlockBtn->setObjectName(QStringLiteral("primaryButton"));
    connect(unlockBtn, &QPushButton::clicked, this, &PdfViewer::unlockWithPassword);
    pwdLayout->addWidget(pwdTitle);
    pwdLayout->addWidget(m_passwordHint);
    pwdLayout->addWidget(m_passwordInput);
    pwdLayout->addWidget(unlockBtn, 0, Qt::AlignLeft);
    auto* pwdRow = new QHBoxLayout();
    pwdRow->addStretch(1);
    pwdRow->addWidget(pwdCard, 1);
    pwdRow->addStretch(1);
    pwdOuter->addLayout(pwdRow);
    pwdOuter->addStretch(1);
    m_contentStack->addWidget(m_passwordPage);
}

void PdfViewer::startWorkerThread() {
    m_workerThread = new QThread(this);
    m_worker = new PdfDocumentWorker();
    m_worker->moveToThread(m_workerThread);

    connect(m_workerThread, &QThread::started, m_worker, &PdfDocumentWorker::initialize);
    connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);

    connect(m_worker, &PdfDocumentWorker::documentOpened,
            this, &PdfViewer::onDocumentOpened, Qt::QueuedConnection);
    connect(m_worker, &PdfDocumentWorker::passwordRequired,
            this, &PdfViewer::onPasswordRequired, Qt::QueuedConnection);
    connect(m_worker, &PdfDocumentWorker::openFailed,
            this, &PdfViewer::onOpenFailed, Qt::QueuedConnection);
    connect(m_worker, &PdfDocumentWorker::pageRendered,
            this, &PdfViewer::onPageRendered, Qt::QueuedConnection);
    connect(m_worker, &PdfDocumentWorker::searchFinished,
            this, &PdfViewer::onSearchFinished, Qt::QueuedConnection);

    m_workerThread->start();
}

void PdfViewer::stopWorkerThread() {
    if (!m_workerThread) {
        return;
    }
    if (m_worker) {
        m_worker->cancelSearch();
        m_worker->bumpRenderGeneration();
        QMetaObject::invokeMethod(m_worker, &PdfDocumentWorker::shutdown, Qt::BlockingQueuedConnection);
        m_worker = nullptr;
    }
    m_workerThread->quit();
    m_workerThread->wait();
    m_workerThread = nullptr;
}

LoadResult PdfViewer::openFile(const QString& filePath) {
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        const QString msg = tr("The PDF file could not be found.");
        showErrorState(tr("File Not Found"), msg);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }

    QFile probe(filePath);
    if (!probe.open(QIODevice::ReadOnly)) {
        const QString msg = tr("Unable to read this PDF: %1").arg(probe.errorString());
        showErrorState(tr("Cannot Read File"), msg);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }
    probe.close();

    m_currentFilePath = info.absoluteFilePath();
    m_pageCount = 0;
    m_searchMatches.clear();
    m_activeMatchIndex = -1;
    m_searchCountLabel->clear();
    m_pdfView->clearDocument();
    m_thumbModel->clear();
    if (m_worker) {
        m_worker->bumpRenderGeneration();
    }

    m_messageTitle->setText(tr("Opening PDF…"));
    m_messageBody->setText(info.fileName());
    m_contentStack->setCurrentWidget(m_messagePage);
    emit statusMessageChanged(tr("Loading %1…").arg(info.fileName()));

    const QString absPath = m_currentFilePath;
    QMetaObject::invokeMethod(
        m_worker,
        [worker = m_worker, absPath]() { worker->openDocument(absPath); },
        Qt::QueuedConnection
    );

    return LoadResult::success();
}

void PdfViewer::closeFile() {
    if (m_searchDebounce) {
        m_searchDebounce->stop();
    }
    if (m_worker) {
        m_worker->cancelSearch();
        m_worker->bumpRenderGeneration();
        QMetaObject::invokeMethod(m_worker, &PdfDocumentWorker::closeDocument, Qt::QueuedConnection);
    }
    m_currentFilePath.clear();
    m_pageCount = 0;
    m_searchMatches.clear();
    m_activeMatchIndex = -1;
    if (m_pdfView) {
        m_pdfView->clearDocument();
    }
    if (m_thumbModel) {
        m_thumbModel->clear();
    }
}

bool PdfViewer::handleEscape() {
    if (m_searchBar && m_searchBar->isVisible()) {
        m_searchBar->setVisible(false);
        m_searchToggleBtn->setChecked(false);
        m_searchMatches.clear();
        m_activeMatchIndex = -1;
        m_pdfView->setSearchMatches({}, -1);
        return true;
    }
    return false;
}

void PdfViewer::onDocumentOpened(const QString& filePath, const DocumentInfo& info) {
    if (filePath != m_currentFilePath) {
        return;
    }

    m_pageCount = info.pageCount;

    m_pageSpinBox->blockSignals(true);
    m_pageSpinBox->setRange(1, std::max(1, info.pageCount));
    m_pageSpinBox->setValue(1);
    m_pageSpinBox->blockSignals(false);
    m_pageCountLabel->setText(tr("/ %1").arg(info.pageCount));

    m_contentStack->setCurrentWidget(m_viewerPage);
    m_thumbModel->setPageSizes(info.pageSizesPt);
    m_pdfView->setDocumentGeometry(info.pageSizesPt);
    updatePageControls(0);

    emit fileLoaded(filePath);
    emit statusMessageChanged(
        tr("%1  •  %2 %3").arg(QFileInfo(filePath).fileName()).arg(info.pageCount).arg(info.pageCount == 1 ? tr("page") : tr("pages"))
    );
}

void PdfViewer::onPasswordRequired(const QString& filePath, bool wrongPassword) {
    if (filePath != m_currentFilePath) {
        return;
    }
    m_passwordInput->clear();
    m_passwordHint->setText(
        wrongPassword
            ? tr("Incorrect password. Please try again.")
            : tr("Enter the password to unlock and view this document.")
    );
    m_contentStack->setCurrentWidget(m_passwordPage);
    m_passwordInput->setFocus();
    emit statusMessageChanged(tr("Password required to open PDF"));
}

void PdfViewer::onOpenFailed(const QString& filePath, const QString& errorMessage) {
    if (filePath != m_currentFilePath) {
        return;
    }
    showErrorState(tr("Unable to Open PDF"), errorMessage);
    emit loadFailed(filePath, errorMessage);
    emit statusMessageChanged(errorMessage);
}

void PdfViewer::unlockWithPassword() {
    const QString pwd = m_passwordInput->text();
    if (pwd.isEmpty() || !m_worker || m_currentFilePath.isEmpty()) {
        return;
    }
    const QString path = m_currentFilePath;
    QMetaObject::invokeMethod(
        m_worker,
        [worker = m_worker, path, pwd]() { worker->openDocument(path, pwd); },
        Qt::QueuedConnection
    );
}

void PdfViewer::requestRender(int pageIndex, double zoom, double dpr, bool isThumbnail) {
    if (!m_worker || m_pageCount <= 0) {
        return;
    }
    const uint64_t reqId = m_nextRequestId++;
    const uint64_t gen = m_worker->currentRenderGeneration();
    QMetaObject::invokeMethod(
        m_worker,
        [worker = m_worker, reqId, pageIndex, zoom, dpr, isThumbnail, gen]() {
            worker->renderPage(reqId, pageIndex, zoom, dpr, isThumbnail, gen);
        },
        Qt::QueuedConnection
    );
}

void PdfViewer::onPageRendered(const RenderedPage& rendered) {
    if (rendered.isThumbnail) {
        m_thumbModel->onThumbnailRendered(rendered);
    } else {
        m_pdfView->onPageRendered(rendered);
    }
}

void PdfViewer::toggleThumbnails() {
    const bool show = !m_thumbList->isVisible();
    m_thumbList->setVisible(show);
    m_thumbsToggleBtn->setChecked(show);
}

void PdfViewer::toggleSearchBar() {
    if (!m_searchBar->isVisible()) {
        m_searchBar->setVisible(true);
        m_searchToggleBtn->setChecked(true);
    }
    m_searchInput->setFocus();
    m_searchInput->selectAll();
}

void PdfViewer::setSearchQuery(const QString& query) {
    m_searchBar->setVisible(true);
    m_searchToggleBtn->setChecked(true);
    m_searchInput->setText(query);
    if (m_searchDebounce->isActive()) {
        m_searchDebounce->stop();
    }
    triggerSearch();
}

void PdfViewer::triggerSearch() {
    if (!m_worker) {
        return;
    }
    const QString query = m_searchInput->text().trimmed();
    const uint64_t searchId = m_worker->beginNewSearch();
    m_currentSearchId = searchId;

    if (query.isEmpty() || m_pageCount <= 0) {
        m_searchMatches.clear();
        m_activeMatchIndex = -1;
        m_searchCountLabel->clear();
        m_pdfView->setSearchMatches({}, -1);
        return;
    }

    m_searchCountLabel->setText(tr("Searching…"));
    QMetaObject::invokeMethod(
        m_worker,
        [worker = m_worker, searchId, query]() { worker->searchText(searchId, query); },
        Qt::QueuedConnection
    );
}

void PdfViewer::onSearchFinished(const SearchResult& result) {
    if (result.cancelled || result.searchId != m_currentSearchId) {
        return;
    }

    m_searchMatches = result.matches;
    m_activeMatchIndex = m_searchMatches.isEmpty() ? -1 : 0;
    m_pdfView->setSearchMatches(m_searchMatches, m_activeMatchIndex);
    updateSearchCountLabel();

    if (m_activeMatchIndex >= 0) {
        m_pdfView->scrollToMatch(m_searchMatches[m_activeMatchIndex]);
    }
}

void PdfViewer::findNext() {
    if (m_searchMatches.isEmpty()) {
        if (!m_searchInput->text().trimmed().isEmpty()) {
            triggerSearch();
        }
        return;
    }
    m_activeMatchIndex = (m_activeMatchIndex + 1) % static_cast<int>(m_searchMatches.size());
    m_pdfView->setSearchMatches(m_searchMatches, m_activeMatchIndex);
    m_pdfView->scrollToMatch(m_searchMatches[m_activeMatchIndex]);
    updateSearchCountLabel();
}

void PdfViewer::findPrevious() {
    if (m_searchMatches.isEmpty()) {
        return;
    }
    const int n = static_cast<int>(m_searchMatches.size());
    m_activeMatchIndex = (m_activeMatchIndex - 1 + n) % n;
    m_pdfView->setSearchMatches(m_searchMatches, m_activeMatchIndex);
    m_pdfView->scrollToMatch(m_searchMatches[m_activeMatchIndex]);
    updateSearchCountLabel();
}

void PdfViewer::updateSearchCountLabel() {
    if (m_searchMatches.isEmpty()) {
        m_searchCountLabel->setText(m_searchInput->text().trimmed().isEmpty() ? QString() : tr("No matches"));
    } else {
        m_searchCountLabel->setText(tr("%1 / %2").arg(m_activeMatchIndex + 1).arg(m_searchMatches.size()));
    }
}

void PdfViewer::goToPage(int pageIndex) {
    if (m_pageCount <= 0) {
        return;
    }
    m_pdfView->goToPage(pageIndex);
}

void PdfViewer::updatePageControls(int pageIndex) {
    if (m_pageCount <= 0) {
        return;
    }
    m_pageSpinBox->blockSignals(true);
    m_pageSpinBox->setValue(pageIndex + 1);
    m_pageSpinBox->blockSignals(false);

    m_prevPageBtn->setEnabled(pageIndex > 0);
    m_nextPageBtn->setEnabled(pageIndex < m_pageCount - 1);

    const QModelIndex idx = m_thumbModel->index(pageIndex, 0);
    m_thumbList->setCurrentIndex(idx);
    m_thumbList->scrollTo(idx);
}

void PdfViewer::updateZoomLabel(double zoom, ZoomMode mode) {
    m_zoomLabel->setText(QStringLiteral("%1%").arg(qRound(zoom * 100.0)));
    m_fitWidthBtn->setChecked(mode == ZoomMode::FitWidth);
    m_fitPageBtn->setChecked(mode == ZoomMode::FitPage);
}

void PdfViewer::showErrorState(const QString& title, const QString& message) {
    m_messageTitle->setText(title);
    m_messageBody->setText(message);
    m_contentStack->setCurrentWidget(m_messagePage);
}

} // namespace QuickView::Pdf
