#include "viewers/pdf/PdfViewer.h"

#include "viewers/pdf/PdfCommands.h"
#include "viewers/pdf/PdfDocumentWorker.h"
#include "viewers/pdf/PdfThumbnailModel.h"

#include <QApplication>
#include <QBuffer>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QMetaObject>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace QuickView::Pdf {

PdfViewer::PdfViewer(QWidget* parent)
    : IViewer(parent) {
    qRegisterMetaType<PageSlot>("QuickView::Pdf::PageSlot");
    qRegisterMetaType<PdfAnnotation>("QuickView::Pdf::PdfAnnotation");
    qRegisterMetaType<DocumentInfo>("QuickView::Pdf::DocumentInfo");
    qRegisterMetaType<MergedSourceInfo>("QuickView::Pdf::MergedSourceInfo");
    qRegisterMetaType<RenderedPage>("QuickView::Pdf::RenderedPage");
    qRegisterMetaType<SearchResult>("QuickView::Pdf::SearchResult");
    qRegisterMetaType<SearchMatch>("QuickView::Pdf::SearchMatch");
    qRegisterMetaType<PdfExportRequest>("QuickView::Pdf::PdfExportRequest");
    qRegisterMetaType<ExportResult>("QuickView::Pdf::ExportResult");

    m_undoStack.setUndoLimit(50);
    connect(&m_undoStack, &QUndoStack::cleanChanged, this, [this](bool clean) {
        emit modificationChanged(!clean);
    });

    buildToolbar();
    buildUi();
    startWorkerThread();
    updateEditControlsState();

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
    m_fitWidthBtn->setText(tr("Width"));
    m_fitWidthBtn->setCheckable(true);
    m_fitWidthBtn->setChecked(true);
    m_fitWidthBtn->setToolTip(tr("Fit page width (Ctrl+1)"));
    connect(m_fitWidthBtn, &QToolButton::clicked, this, [this]() { m_pdfView->setZoomMode(ZoomMode::FitWidth); });
    layout->addWidget(m_fitWidthBtn);

    m_fitPageBtn = new QToolButton(m_toolbar);
    m_fitPageBtn->setText(tr("Fit"));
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

void PdfViewer::buildEditBar() {
    m_editBar = new QWidget(this);
    auto* layout = new QHBoxLayout(m_editBar);
    layout->setContentsMargins(10, 4, 10, 4);
    layout->setSpacing(6);

    auto makeToolBtn = [this](const QString& text, const QString& tip, bool checkable) {
        auto* btn = new QToolButton(m_editBar);
        btn->setText(text);
        btn->setToolTip(tip);
        btn->setCheckable(checkable);
        return btn;
    };

    m_toolHandBtn = makeToolBtn(tr("Select"), tr("Select, move, resize, or edit annotations"), true);
    m_toolHandBtn->setChecked(true);
    connect(m_toolHandBtn, &QToolButton::clicked, this, [this]() { selectTool(EditTool::Hand); });
    layout->addWidget(m_toolHandBtn);

    m_toolHighlightBtn = makeToolBtn(tr("Highlight"), tr("Drag across a page area to add a yellow highlight"), true);
    connect(m_toolHighlightBtn, &QToolButton::clicked, this, [this]() { selectTool(EditTool::Highlight); });
    layout->addWidget(m_toolHighlightBtn);

    m_toolNoteBtn = makeToolBtn(tr("Note"), tr("Click on a page to place a text note"), true);
    connect(m_toolNoteBtn, &QToolButton::clicked, this, [this]() { selectTool(EditTool::TextNote); });
    layout->addWidget(m_toolNoteBtn);

    m_toolSignBtn = makeToolBtn(tr("Sign…"), tr("Choose a signature image (PNG/JPG/etc.) and click to place it"), true);
    connect(m_toolSignBtn, &QToolButton::clicked, this, &PdfViewer::chooseSignatureImage);
    layout->addWidget(m_toolSignBtn);

    auto* sep = new QFrame(m_editBar);
    sep->setFrameShape(QFrame::VLine);
    sep->setFrameShadow(QFrame::Sunken);
    layout->addWidget(sep);

    m_movePageUpBtn = makeToolBtn(tr("Page ↑"), tr("Move current page earlier (or drag thumbnails)"), false);
    connect(m_movePageUpBtn, &QToolButton::clicked, this, &PdfViewer::moveCurrentPageUp);
    layout->addWidget(m_movePageUpBtn);

    m_movePageDownBtn = makeToolBtn(tr("Page ↓"), tr("Move current page later (or drag thumbnails)"), false);
    connect(m_movePageDownBtn, &QToolButton::clicked, this, &PdfViewer::moveCurrentPageDown);
    layout->addWidget(m_movePageDownBtn);

    m_deletePageBtn = makeToolBtn(tr("Delete Page"), tr("Delete the current page (undoable)"), false);
    connect(m_deletePageBtn, &QToolButton::clicked, this, &PdfViewer::deleteCurrentPage);
    layout->addWidget(m_deletePageBtn);

    m_mergePdfBtn = makeToolBtn(tr("Merge PDF…"), tr("Insert pages from another PDF after the current page"), false);
    connect(m_mergePdfBtn, &QToolButton::clicked, this, &PdfViewer::mergePdfDialog);
    layout->addWidget(m_mergePdfBtn);

    layout->addStretch(1);
}

void PdfViewer::buildSearchBar() {
    m_searchBar = new QWidget(this);
    m_searchBar->setVisible(false);

    auto* layout = new QHBoxLayout(m_searchBar);
    layout->setContentsMargins(10, 6, 10, 6);
    layout->setSpacing(6);

    layout->addWidget(new QLabel(tr("Find:"), m_searchBar));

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

    connect(m_searchInput, &QLineEdit::textChanged, this, [this]() { m_searchDebounce->start(); });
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

    buildEditBar();
    buildSearchBar();
    root->addWidget(m_editBar);
    root->addWidget(m_searchBar);

    m_contentStack = new QStackedWidget(this);
    root->addWidget(m_contentStack, 1);

    m_viewerPage = new QWidget(m_contentStack);
    auto* viewerLayout = new QVBoxLayout(m_viewerPage);
    viewerLayout->setContentsMargins(0, 0, 0, 0);

    m_splitter = new QSplitter(Qt::Horizontal, m_viewerPage);
    m_splitter->setChildrenCollapsible(false);

    m_thumbModel = new PdfThumbnailModel(this);
    connect(m_thumbModel, &PdfThumbnailModel::thumbnailRequested,
            this, [this](int sourceDocId, int sourcePageIndex, double zoom, double dpr) {
                requestRender(sourceDocId, sourcePageIndex, zoom, dpr, true);
            });
    connect(m_thumbModel, &PdfThumbnailModel::movePageRequested,
            this, &PdfViewer::movePage);

    m_thumbList = new QListView(m_splitter);
    m_thumbList->setModel(m_thumbModel);
    m_thumbList->setViewMode(QListView::IconMode);
    m_thumbList->setFlow(QListView::TopToBottom);
    m_thumbList->setWrapping(false);
    m_thumbList->setResizeMode(QListView::Adjust);
    m_thumbList->setMovement(QListView::Static);
    m_thumbList->setDragEnabled(true);
    m_thumbList->setAcceptDrops(true);
    m_thumbList->setDropIndicatorShown(true);
    m_thumbList->setDragDropMode(QAbstractItemView::InternalMove);
    m_thumbList->setDefaultDropAction(Qt::MoveAction);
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
            this, [this](int sourceDocId, int sourcePageIndex, double zoom, double dpr) {
                requestRender(sourceDocId, sourcePageIndex, zoom, dpr, false);
            });
    connect(m_pdfView, &PdfView::currentPageChanged, this, &PdfViewer::updatePageControls);
    connect(m_pdfView, &PdfView::zoomChanged, this, &PdfViewer::updateZoomLabel);

    connect(m_pdfView, &PdfView::highlightRequested, this, [this](int pageUid, const QRectF& rectPt) {
        addHighlight(pageUid, rectPt);
    });
    connect(m_pdfView, &PdfView::textNoteRequested, this, [this](int pageUid, const QPointF& posPt) {
        bool ok = false;
        const QString text = QInputDialog::getMultiLineText(
            this, tr("Add Text Note"), tr("Note text:"), QString(), &ok
        );
        if (ok && !text.trimmed().isEmpty()) {
            addTextNote(pageUid, posPt, text.trimmed());
        }
    });
    connect(m_pdfView, &PdfView::signaturePlaceRequested, this, [this](int pageUid, const QPointF& centerPt) {
        if (m_pendingSignatureImg.isNull()) {
            selectTool(EditTool::Hand);
            return;
        }
        addSignature(pageUid, centerPt, m_pendingSignatureImg);
        selectTool(EditTool::Hand);
    });
    connect(m_pdfView, &PdfView::annotationEditRequested, this, [this](int annotationId) {
        for (const PdfAnnotation& a : m_annotations) {
            if (a.id == annotationId && a.type == AnnotationType::TextNote) {
                bool ok = false;
                const QString updated = QInputDialog::getMultiLineText(
                    this, tr("Edit Text Note"), tr("Note text:"), a.text, &ok
                );
                if (ok && updated.trimmed() != a.text) {
                    PdfAnnotation after = a;
                    after.text = updated.trimmed();
                    m_undoStack.push(new UpdateAnnotationCommand(
                        a, after, tr("Edit Note"),
                        [this](const PdfAnnotation& val) { replaceAnnotationRaw(val); }
                    ));
                }
                return;
            }
        }
    });
    connect(m_pdfView, &PdfView::annotationMoveResized,
            this, [this](int annotationId, const QRectF& oldRect, const QRectF& newRect) {
                for (const PdfAnnotation& a : m_annotations) {
                    if (a.id == annotationId) {
                        PdfAnnotation before = a;
                        before.rectPt = oldRect;
                        PdfAnnotation after = a;
                        after.rectPt = newRect;
                        m_undoStack.push(new UpdateAnnotationCommand(
                            before, after,
                            a.type == AnnotationType::Signature ? tr("Move/Resize Signature") : tr("Move Annotation"),
                            [this](const PdfAnnotation& val) { replaceAnnotationRaw(val); }
                        ));
                        return;
                    }
                }
            });
    connect(m_pdfView, &PdfView::annotationDeleteRequested, this, [this](int annotationId) {
        for (const PdfAnnotation& a : m_annotations) {
            if (a.id == annotationId) {
                m_undoStack.push(new RemoveAnnotationCommand(
                    a,
                    [this](const PdfAnnotation& val) { insertAnnotationRaw(val); },
                    [this](int id) { removeAnnotationRaw(id); }
                ));
                return;
            }
        }
    });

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
    connect(m_worker, &PdfDocumentWorker::mergeSourceOpened,
            this, &PdfViewer::onMergeSourceOpened, Qt::QueuedConnection);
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

void PdfViewer::setReadOnlyMode(bool readOnly) {
    m_readOnlyMode = readOnly;
    m_editBar->setVisible(!readOnly);
    m_pdfView->setReadOnly(readOnly);
    m_thumbModel->setReorderEnabled(!readOnly);
    m_thumbList->setDragEnabled(!readOnly);
    m_thumbList->setAcceptDrops(!readOnly);
    if (readOnly) {
        selectTool(EditTool::Hand);
    }
    updateEditControlsState();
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
    m_openSourcePaths.clear();
    m_lastError.clear();
    m_pages.clear();
    m_annotations.clear();
    m_undoStack.clear();
    m_searchMatches.clear();
    m_activeMatchIndex = -1;
    m_searchCountLabel->clear();
    m_pdfView->clearDocument();
    m_thumbModel->clear();
    selectTool(EditTool::Hand);
    updateEditControlsState();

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
    m_openSourcePaths.clear();
    m_pages.clear();
    m_annotations.clear();
    m_undoStack.clear();
    m_searchMatches.clear();
    m_activeMatchIndex = -1;
    if (m_pdfView) {
        m_pdfView->clearDocument();
    }
    if (m_thumbModel) {
        m_thumbModel->clear();
    }
    updateEditControlsState();
}

void PdfViewer::closeFileAndWait() {
    if (m_searchDebounce) {
        m_searchDebounce->stop();
    }
    if (m_worker && m_workerThread && m_workerThread->isRunning()) {
        m_worker->cancelSearch();
        m_worker->bumpRenderGeneration();
        QMetaObject::invokeMethod(m_worker, &PdfDocumentWorker::closeDocument, Qt::BlockingQueuedConnection);
    }
    m_currentFilePath.clear();
    m_openSourcePaths.clear();
    m_pages.clear();
    m_annotations.clear();
    m_undoStack.clear();
    m_searchMatches.clear();
    m_activeMatchIndex = -1;
    if (m_pdfView) {
        m_pdfView->clearDocument();
    }
    if (m_thumbModel) {
        m_thumbModel->clear();
    }
    updateEditControlsState();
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
    if (m_pdfView && m_pdfView->editTool() != EditTool::Hand) {
        selectTool(EditTool::Hand);
        return true;
    }
    return false;
}

void PdfViewer::applyPagesFromInfo(const DocumentInfo& info) {
    m_pages.clear();
    m_pages.reserve(info.pageSizesPt.size());
    for (int i = 0; i < info.pageSizesPt.size(); ++i) {
        m_pages.append(PageSlot{m_nextPageUid++, 0, i, info.pageSizesPt[i]});
    }
}

void PdfViewer::onDocumentOpened(const QString& filePath, const DocumentInfo& info) {
    if (filePath != m_currentFilePath) {
        return;
    }

    m_openSourcePaths.clear();
    m_openSourcePaths.insert(QFileInfo(filePath).absoluteFilePath().toLower());
    m_annotations.clear();
    m_undoStack.clear();
    m_undoStack.setClean();
    applyPagesFromInfo(info);

    m_contentStack->setCurrentWidget(m_viewerPage);
    syncViewsFromState(true);
    updateEditControlsState();

    emit modificationChanged(false);
    emit fileLoaded(filePath);
    emit statusMessageChanged(
        tr("%1  •  %2 %3").arg(QFileInfo(filePath).fileName()).arg(info.pageCount)
            .arg(info.pageCount == 1 ? tr("page") : tr("pages"))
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
    updateEditControlsState();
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

void PdfViewer::syncViewsFromState(bool resetScroll) {
    const int count = static_cast<int>(m_pages.size());
    m_pageSpinBox->blockSignals(true);
    m_pageSpinBox->setRange(1, std::max(1, count));
    m_pageSpinBox->setValue(count > 0 ? std::clamp(currentPage() + 1, 1, count) : 1);
    m_pageSpinBox->blockSignals(false);
    m_pageCountLabel->setText(tr("/ %1").arg(count));

    QSet<int> annotatedUids;
    for (const PdfAnnotation& a : m_annotations) {
        annotatedUids.insert(a.pageUid);
    }

    m_thumbModel->setPages(m_pages);
    m_thumbModel->setAnnotatedPageUids(annotatedUids);
    m_pdfView->setPages(m_pages, resetScroll);
    m_pdfView->setAnnotations(m_annotations);
    updatePageControls(m_pdfView->currentPage());
    updateEditControlsState();
}

void PdfViewer::requestRender(int sourceDocId, int sourcePageIndex, double zoom, double dpr, bool isThumbnail) {
    if (!m_worker || m_pages.isEmpty()) {
        return;
    }
    const uint64_t reqId = m_nextRequestId++;
    const uint64_t gen = m_worker->currentRenderGeneration();
    QMetaObject::invokeMethod(
        m_worker,
        [worker = m_worker, reqId, sourceDocId, sourcePageIndex, zoom, dpr, isThumbnail, gen]() {
            worker->renderPage(reqId, sourceDocId, sourcePageIndex, zoom, dpr, isThumbnail, gen);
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

void PdfViewer::selectTool(EditTool tool) {
    if (m_readOnlyMode) {
        tool = EditTool::Hand;
    }
    m_toolHandBtn->setChecked(tool == EditTool::Hand);
    m_toolHighlightBtn->setChecked(tool == EditTool::Highlight);
    m_toolNoteBtn->setChecked(tool == EditTool::TextNote);
    m_toolSignBtn->setChecked(tool == EditTool::PlaceSignature);
    m_pdfView->setEditTool(tool);

    if (tool == EditTool::Highlight) {
        emit statusMessageChanged(tr("Drag on any page to highlight. Press Esc to finish."));
    } else if (tool == EditTool::TextNote) {
        emit statusMessageChanged(tr("Click on any page to add a text note. Press Esc to finish."));
    } else if (tool == EditTool::PlaceSignature) {
        emit statusMessageChanged(tr("Click where you want to place the signature. Press Esc to cancel."));
    }
}

void PdfViewer::chooseSignatureImage() {
    if (m_readOnlyMode || m_pages.isEmpty()) {
        selectTool(EditTool::Hand);
        return;
    }

    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("Choose Signature Image"),
        QDir::homePath(),
        tr("Images (*.png *.jpg *.jpeg *.webp *.bmp *.tif *.tiff)")
    );
    if (path.isEmpty()) {
        selectTool(EditTool::Hand);
        return;
    }

    QImageReader reader(path);
    reader.setAutoTransform(true);
    reader.setAllocationLimit(128);
    QImage img = reader.read();
    if (img.isNull()) {
        QMessageBox::warning(this, tr("Invalid Signature Image"),
                             tr("Could not read that image: %1").arg(reader.errorString()));
        selectTool(EditTool::Hand);
        return;
    }

    // Cap overly huge signature images so PDFs stay crisp and lightweight.
    if (img.width() > 1000 || img.height() > 600) {
        img = img.scaled(1000, 600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    m_pendingSignatureImg = img;
    selectTool(EditTool::PlaceSignature);
}

void PdfViewer::addHighlight(int pageUid, const QRectF& rectPt, const QColor& color) {
    if (m_readOnlyMode || !rectPt.isValid()) {
        return;
    }
    PdfAnnotation annot;
    annot.id = m_nextAnnotId++;
    annot.pageUid = pageUid;
    annot.type = AnnotationType::Highlight;
    annot.rectPt = rectPt.normalized();
    annot.quadsPt.append(annot.rectPt);
    annot.color = color;

    m_undoStack.push(new AddAnnotationCommand(
        annot,
        [this](const PdfAnnotation& val) { insertAnnotationRaw(val); },
        [this](int id) { removeAnnotationRaw(id); }
    ));
}

void PdfViewer::addTextNote(int pageUid, const QPointF& posPt, const QString& text) {
    if (m_readOnlyMode || text.trimmed().isEmpty()) {
        return;
    }
    PdfAnnotation annot;
    annot.id = m_nextAnnotId++;
    annot.pageUid = pageUid;
    annot.type = AnnotationType::TextNote;
    annot.rectPt = QRectF(posPt.x() - 10.0, posPt.y() - 10.0, 22.0, 22.0);
    annot.color = QColor(245, 180, 0);
    annot.text = text;

    m_undoStack.push(new AddAnnotationCommand(
        annot,
        [this](const PdfAnnotation& val) { insertAnnotationRaw(val); },
        [this](int id) { removeAnnotationRaw(id); }
    ));
}

void PdfViewer::addSignature(int pageUid, const QPointF& centerPt, const QImage& image, double targetWidthPt) {
    if (m_readOnlyMode || image.isNull()) {
        return;
    }

    QImage cleanImg = image;
    if (cleanImg.format() != QImage::Format_ARGB32) {
        cleanImg = cleanImg.convertToFormat(QImage::Format_ARGB32);
    }

    QByteArray pngBytes;
    QBuffer buffer(&pngBytes);
    buffer.open(QIODevice::WriteOnly);
    cleanImg.save(&buffer, "PNG");
    buffer.close();

    const double aspect = cleanImg.height() > 0
                              ? (static_cast<double>(cleanImg.width()) / cleanImg.height())
                              : 2.5;
    const double wPt = std::max(32.0, targetWidthPt);
    const double hPt = std::max(16.0, wPt / aspect);

    PdfAnnotation annot;
    annot.id = m_nextAnnotId++;
    annot.pageUid = pageUid;
    annot.type = AnnotationType::Signature;
    annot.rectPt = QRectF(centerPt.x() - wPt * 0.5, centerPt.y() - hPt * 0.5, wPt, hPt);
    annot.signaturePng = std::move(pngBytes);
    annot.signatureImage = cleanImg;

    m_undoStack.push(new AddAnnotationCommand(
        annot,
        [this](const PdfAnnotation& val) { insertAnnotationRaw(val); },
        [this](int id) { removeAnnotationRaw(id); }
    ));
    m_pdfView->setSelectedAnnotation(annot.id);
}

void PdfViewer::insertAnnotationRaw(const PdfAnnotation& annot) {
    m_annotations.append(annot);
    QSet<int> uids;
    for (const PdfAnnotation& a : m_annotations) uids.insert(a.pageUid);
    m_thumbModel->setAnnotatedPageUids(uids);
    m_pdfView->setAnnotations(m_annotations);
}

void PdfViewer::removeAnnotationRaw(int annotationId) {
    for (int i = 0; i < m_annotations.size(); ++i) {
        if (m_annotations[i].id == annotationId) {
            m_annotations.removeAt(i);
            break;
        }
    }
    QSet<int> uids;
    for (const PdfAnnotation& a : m_annotations) uids.insert(a.pageUid);
    m_thumbModel->setAnnotatedPageUids(uids);
    m_pdfView->setAnnotations(m_annotations);
}

void PdfViewer::replaceAnnotationRaw(const PdfAnnotation& annot) {
    for (PdfAnnotation& existing : m_annotations) {
        if (existing.id == annot.id) {
            existing = annot;
            break;
        }
    }
    m_pdfView->setAnnotations(m_annotations);
}

void PdfViewer::movePage(int fromIndex, int toIndex) {
    if (m_readOnlyMode || fromIndex == toIndex ||
        fromIndex < 0 || fromIndex >= m_pages.size() ||
        toIndex < 0 || toIndex >= m_pages.size()) {
        return;
    }
    m_undoStack.push(new ReorderPageCommand(
        fromIndex, toIndex,
        [this](int f, int t) { movePageRaw(f, t); }
    ));
    goToPage(toIndex);
}

void PdfViewer::movePageRaw(int fromIndex, int toIndex) {
    if (fromIndex < 0 || fromIndex >= m_pages.size() || toIndex < 0 || toIndex >= m_pages.size()) {
        return;
    }
    const PageSlot slot = m_pages.takeAt(fromIndex);
    m_pages.insert(toIndex, slot);
    syncViewsFromState(false);
}

void PdfViewer::moveCurrentPageUp() {
    const int idx = currentPage();
    if (idx > 0) {
        movePage(idx, idx - 1);
    }
}

void PdfViewer::moveCurrentPageDown() {
    const int idx = currentPage();
    if (idx >= 0 && idx < m_pages.size() - 1) {
        movePage(idx, idx + 1);
    }
}

void PdfViewer::deletePage(int pageIndex) {
    if (m_readOnlyMode || pageIndex < 0 || pageIndex >= m_pages.size()) {
        return;
    }
    if (m_pages.size() <= 1) {
        QMessageBox::information(this, tr("Cannot Delete Last Page"),
                                 tr("A PDF must contain at least one page."));
        return;
    }
    const PageSlot slot = m_pages[pageIndex];
    m_undoStack.push(new DeletePageCommand(
        pageIndex, slot,
        [this](int idx, const QVector<PageSlot>& pageSlots) { insertPageSlotsRaw(idx, pageSlots); },
        [this](int idx, int count) { removePageSlotsRaw(idx, count); }
    ));
}

void PdfViewer::deleteCurrentPage() {
    deletePage(currentPage());
}

void PdfViewer::insertPageSlotsRaw(int index, const QVector<PageSlot>& pageSlots) {
    const int safeIdx = std::clamp(index, 0, static_cast<int>(m_pages.size()));
    for (int i = 0; i < pageSlots.size(); ++i) {
        m_pages.insert(safeIdx + i, pageSlots[i]);
    }
    syncViewsFromState(false);
}

void PdfViewer::removePageSlotsRaw(int index, int count) {
    if (index < 0 || count <= 0 || index + count > m_pages.size()) {
        return;
    }
    m_pages.remove(index, count);
    syncViewsFromState(false);
}

void PdfViewer::mergePdfDialog() {
    if (m_readOnlyMode || m_pages.isEmpty()) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("Merge PDF Pages"),
        QFileInfo(m_currentFilePath).absolutePath(),
        tr("PDF Documents (*.pdf)")
    );
    if (!path.isEmpty()) {
        mergePdfFromPath(path);
    }
}

void PdfViewer::mergePdfFromPath(const QString& filePath) {
    if (m_readOnlyMode || !m_worker || filePath.isEmpty()) {
        return;
    }
    emit statusMessageChanged(tr("Loading %1 to merge…").arg(QFileInfo(filePath).fileName()));
    QMetaObject::invokeMethod(
        m_worker,
        [worker = m_worker, filePath]() { worker->openMergeSource(filePath); },
        Qt::QueuedConnection
    );
}

void PdfViewer::onMergeSourceOpened(const MergedSourceInfo& info) {
    if (info.sourceDocId < 0 || !info.errorMessage.isEmpty()) {
        QMessageBox::warning(this, tr("Cannot Merge PDF"),
                             info.errorMessage.isEmpty() ? tr("Failed to open PDF.") : info.errorMessage);
        emit statusMessageChanged(tr("Merge cancelled"));
        return;
    }

    m_openSourcePaths.insert(QFileInfo(info.filePath).absoluteFilePath().toLower());

    QVector<PageSlot> newSlots;
    newSlots.reserve(info.pageSizesPt.size());
    for (int i = 0; i < info.pageSizesPt.size(); ++i) {
        newSlots.append(PageSlot{m_nextPageUid++, info.sourceDocId, i, info.pageSizesPt[i]});
    }

    const int insertIdx = m_pages.isEmpty() ? 0 : std::min(static_cast<int>(m_pages.size()), currentPage() + 1);
    m_undoStack.push(new MergePagesCommand(
        insertIdx, std::move(newSlots),
        [this](int idx, const QVector<PageSlot>& pageSlots) { insertPageSlotsRaw(idx, pageSlots); },
        [this](int idx, int count) { removePageSlotsRaw(idx, count); }
    ));

    emit statusMessageChanged(
        tr("Merged %1 %2 from %3")
            .arg(info.pageSizesPt.size())
            .arg(info.pageSizesPt.size() == 1 ? tr("page") : tr("pages"))
            .arg(QFileInfo(info.filePath).fileName())
    );
}

bool PdfViewer::performExport(const QString& destinationPath) {
    m_lastError.clear();
    if (!m_worker || m_pages.isEmpty()) {
        m_lastError = tr("No PDF is currently loaded.");
        return false;
    }

    const QString absDest = QFileInfo(destinationPath).absoluteFilePath();
    const bool overwriteInPlace = m_openSourcePaths.contains(absDest.toLower());

    PdfExportRequest req;
    req.destinationPath = absDest;
    req.overwriteInPlace = overwriteInPlace;
    req.pages = m_pages;
    req.annotations = m_annotations;

    QApplication::setOverrideCursor(Qt::WaitCursor);
    emit statusMessageChanged(tr("Saving PDF…"));

    ExportResult result;
    QEventLoop loop;
    const auto conn = connect(
        m_worker, &PdfDocumentWorker::exportFinished,
        this, [&result, &loop](const ExportResult& res) {
            result = res;
            loop.quit();
        },
        Qt::QueuedConnection
    );

    QMetaObject::invokeMethod(
        m_worker,
        [worker = m_worker, req]() { worker->exportDocument(req); },
        Qt::QueuedConnection
    );

    loop.exec();
    disconnect(conn);
    QApplication::restoreOverrideCursor();

    if (!result.ok) {
        m_lastError = result.errorMessage.isEmpty() ? tr("Failed to save PDF.") : result.errorMessage;
        emit statusMessageChanged(m_lastError);
        return false;
    }

    if (result.reopenedInPlace) {
        m_currentFilePath = absDest;
        m_openSourcePaths.clear();
        m_openSourcePaths.insert(absDest.toLower());
        m_annotations.clear();
        m_undoStack.clear();
        m_undoStack.setClean();
        applyPagesFromInfo(result.reopenedInfo);
        m_worker->bumpRenderGeneration();
        syncViewsFromState(false);
    } else {
        m_currentFilePath = absDest;
        m_undoStack.setClean();
    }

    emit filePathChanged(m_currentFilePath);
    emit modificationChanged(false);
    emit statusMessageChanged(tr("Saved %1").arg(QFileInfo(absDest).fileName()));
    return true;
}

bool PdfViewer::saveFile() {
    if (m_readOnlyMode || m_currentFilePath.isEmpty()) {
        m_lastError = tr("Cannot save in read-only mode.");
        return false;
    }
    return performExport(m_currentFilePath);
}

bool PdfViewer::saveFileAs(const QString& destinationPath) {
    if (m_readOnlyMode || destinationPath.trimmed().isEmpty()) {
        m_lastError = tr("Invalid destination path.");
        return false;
    }
    return performExport(destinationPath);
}

QString PdfViewer::saveFileFilter() const {
    return tr("PDF Document (*.pdf)");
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

    if (query.isEmpty() || m_pages.isEmpty()) {
        m_searchMatches.clear();
        m_activeMatchIndex = -1;
        m_searchCountLabel->clear();
        m_pdfView->setSearchMatches({}, -1);
        return;
    }

    m_searchCountLabel->setText(tr("Searching…"));
    const QVector<PageSlot> pagesCopy = m_pages;
    QMetaObject::invokeMethod(
        m_worker,
        [worker = m_worker, searchId, query, pagesCopy]() {
            worker->searchText(searchId, query, pagesCopy);
        },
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
    if (m_pages.isEmpty()) {
        return;
    }
    m_pdfView->goToPage(pageIndex);
}

void PdfViewer::updatePageControls(int pageIndex) {
    const int count = static_cast<int>(m_pages.size());
    if (count <= 0) {
        return;
    }
    m_pageSpinBox->blockSignals(true);
    m_pageSpinBox->setValue(pageIndex + 1);
    m_pageSpinBox->blockSignals(false);

    m_prevPageBtn->setEnabled(pageIndex > 0);
    m_nextPageBtn->setEnabled(pageIndex < count - 1);

    const QModelIndex idx = m_thumbModel->index(pageIndex, 0);
    m_thumbList->setCurrentIndex(idx);
    m_thumbList->scrollTo(idx);
    updateEditControlsState();
}

void PdfViewer::updateZoomLabel(double zoom, ZoomMode mode) {
    m_zoomLabel->setText(QStringLiteral("%1%").arg(qRound(zoom * 100.0)));
    m_fitWidthBtn->setChecked(mode == ZoomMode::FitWidth);
    m_fitPageBtn->setChecked(mode == ZoomMode::FitPage);
}

void PdfViewer::updateEditControlsState() {
    const bool ready = !m_readOnlyMode && !m_pages.isEmpty();
    const int idx = currentPage();
    m_toolHandBtn->setEnabled(ready);
    m_toolHighlightBtn->setEnabled(ready);
    m_toolNoteBtn->setEnabled(ready);
    m_toolSignBtn->setEnabled(ready);
    m_movePageUpBtn->setEnabled(ready && idx > 0);
    m_movePageDownBtn->setEnabled(ready && idx >= 0 && idx < m_pages.size() - 1);
    m_deletePageBtn->setEnabled(ready && m_pages.size() > 1);
    m_mergePdfBtn->setEnabled(ready);
}

void PdfViewer::showErrorState(const QString& title, const QString& message) {
    m_messageTitle->setText(title);
    m_messageBody->setText(message);
    m_contentStack->setCurrentWidget(m_messagePage);
}

} // namespace QuickView::Pdf
