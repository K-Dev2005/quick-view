#include "app/MainWindow.h"

#include "app/AppInfo.h"
#include "viewers/IViewer.h"
#include "viewers/StatusViewer.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPalette>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QToolBar>
#include <QUndoStack>
#include <QUrl>
#include <QVBoxLayout>

namespace QuickView {

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent) {
    setAcceptDrops(true);
    setMinimumSize(640, 440);
    resize(1080, 740);

    loadRecentFiles();
    setupUi();
    setupMenusAndToolbar();
    applyCleanTheme();
    updateEditActions();
    updateWindowTitle();
}

MainWindow::~MainWindow() {
    disconnectUndoStack();
    for (const auto& conn : m_viewerConnections) {
        QObject::disconnect(conn);
    }
    m_viewerConnections.clear();
    if (m_currentViewer) {
        m_currentViewer->closeFile();
        m_currentViewer.reset();
    }
    for (auto& [id, pooled] : m_viewerPool) {
        Q_UNUSED(id);
        if (pooled) {
            pooled->closeFile();
        }
    }
    m_viewerPool.clear();
}

void MainWindow::setupUi() {
    m_stack = new QStackedWidget(this);
    setCentralWidget(m_stack);

    // Welcome screen (index 0)
    m_welcomePage = new QWidget(m_stack);
    m_welcomePage->setObjectName(QStringLiteral("welcomePage"));

    auto* outer = new QVBoxLayout(m_welcomePage);
    outer->setContentsMargins(32, 32, 32, 32);
    outer->addStretch(1);

    auto* card = new QFrame(m_welcomePage);
    card->setObjectName(QStringLiteral("welcomeCard"));
    card->setMaximumWidth(520);
    card->setFrameShape(QFrame::StyledPanel);

    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(36, 36, 36, 32);
    cardLayout->setSpacing(14);

    auto* title = new QLabel(QString::fromLatin1(AppInfo::kAppDisplayName), card);
    title->setObjectName(QStringLiteral("welcomeTitle"));
    title->setAlignment(Qt::AlignCenter);
    cardLayout->addWidget(title);

    auto* subtitle = new QLabel(
        tr("Drop a file here or open one from disk.\nFast, offline, read-safe previews for everyday files."),
        card
    );
    subtitle->setObjectName(QStringLiteral("welcomeSubtitle"));
    subtitle->setAlignment(Qt::AlignCenter);
    subtitle->setWordWrap(true);
    cardLayout->addWidget(subtitle);

    auto* openBtn = new QPushButton(tr("Open File…"), card);
    openBtn->setObjectName(QStringLiteral("primaryButton"));
    openBtn->setCursor(Qt::PointingHandCursor);
    openBtn->setMinimumHeight(38);
    connect(openBtn, &QPushButton::clicked, this, &MainWindow::openFileDialog);
    cardLayout->addSpacing(6);
    cardLayout->addWidget(openBtn, 0, Qt::AlignCenter);

    auto* formats = new QLabel(
        tr("PDF  •  JPG, PNG, WEBP, BMP, TIFF  •  MP4, MKV, AVI, MOV  •  XLSX, CSV  •  DOC, DOCX, PPT, PPTX"),
        card
    );
    formats->setObjectName(QStringLiteral("welcomeFormats"));
    formats->setAlignment(Qt::AlignCenter);
    formats->setWordWrap(true);
    cardLayout->addSpacing(8);
    cardLayout->addWidget(formats);

    auto* hint = new QLabel(tr("Shortcut: Ctrl+O to open  •  Ctrl+S to save  •  Ctrl+W to close"), card);
    hint->setObjectName(QStringLiteral("welcomeHint"));
    hint->setAlignment(Qt::AlignCenter);
    cardLayout->addWidget(hint);

    auto* centerRow = new QHBoxLayout();
    centerRow->addStretch(1);
    centerRow->addWidget(card, 1);
    centerRow->addStretch(1);
    outer->addLayout(centerRow);
    outer->addStretch(1);

    m_stack->addWidget(m_welcomePage);

    // Status bar
    m_statusLabel = new QLabel(tr("Ready"), this);
    m_statusLabel->setContentsMargins(6, 0, 6, 0);
    statusBar()->addWidget(m_statusLabel, 1);
    statusBar()->setSizeGripEnabled(true);
}

void MainWindow::setupMenusAndToolbar() {
    // File menu
    auto* fileMenu = menuBar()->addMenu(tr("&File"));

    auto* openAction = fileMenu->addAction(tr("&Open…"), this, &MainWindow::openFileDialog);
    openAction->setShortcut(QKeySequence::Open);

    m_recentMenu = fileMenu->addMenu(tr("Open &Recent"));
    rebuildRecentMenu();

    fileMenu->addSeparator();

    m_saveAction = fileMenu->addAction(tr("&Save"), this, &MainWindow::saveCurrentFile);
    m_saveAction->setShortcut(QKeySequence::Save);
    m_saveAction->setEnabled(false);

    m_saveAsAction = fileMenu->addAction(tr("Save &As…"), this, &MainWindow::saveCurrentFileAs);
    m_saveAsAction->setShortcut(QKeySequence::SaveAs);
    m_saveAsAction->setEnabled(false);

    fileMenu->addSeparator();

    m_closeFileAction = fileMenu->addAction(tr("&Close File"), this, &MainWindow::closeCurrentFile);
    m_closeFileAction->setShortcut(QKeySequence::Close);
    m_closeFileAction->setEnabled(false);

    fileMenu->addSeparator();
    auto* exitAction = fileMenu->addAction(tr("E&xit"), this, &MainWindow::requestQuit);
    exitAction->setShortcut(QKeySequence::Quit);

    // Edit menu
    auto* editMenu = menuBar()->addMenu(tr("&Edit"));
    m_undoAction = editMenu->addAction(tr("&Undo"), this, &MainWindow::undo);
    m_undoAction->setShortcut(QKeySequence::Undo);
    m_undoAction->setEnabled(false);

    m_redoAction = editMenu->addAction(tr("&Redo"), this, &MainWindow::redo);
    m_redoAction->setShortcuts({QKeySequence::Redo, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)});
    m_redoAction->setEnabled(false);

    // Help menu
    auto* helpMenu = menuBar()->addMenu(tr("&Help"));
    helpMenu->addAction(tr("Preview &Shortcut…"), this, [this]() {
        if (m_hotkeySettingsHandler) {
            m_hotkeySettingsHandler();
        }
    });
    helpMenu->addAction(tr("&Supported Formats"), this, &MainWindow::showSupportedFormats);
    helpMenu->addAction(tr("&About %1").arg(QString::fromLatin1(AppInfo::kAppDisplayName)),
                        this, &MainWindow::showAboutDialog);

    // Main toolbar
    m_mainToolBar = addToolBar(tr("Main"));
    m_mainToolBar->setMovable(false);
    m_mainToolBar->setFloatable(false);
    m_mainToolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

    auto* toolbarOpen = m_mainToolBar->addAction(style()->standardIcon(QStyle::SP_DialogOpenButton),
                                                 tr("Open"), this, &MainWindow::openFileDialog);
    toolbarOpen->setToolTip(tr("Open a file (Ctrl+O)"));
    m_mainToolBar->addAction(m_saveAction);
    m_mainToolBar->addAction(m_closeFileAction);
}

void MainWindow::applyCleanTheme() {
    const QColor base = palette().color(QPalette::Window);
    const bool isDark = base.lightness() < 128;

    const QString cardBg = isDark ? QStringLiteral("#25272b") : QStringLiteral("#ffffff");
    const QString border = isDark ? QStringLiteral("#3a3d45") : QStringLiteral("#d8dce3");
    const QString muted = isDark ? QStringLiteral("#a0a6b2") : QStringLiteral("#5c6470");
    const QString subtle = isDark ? QStringLiteral("#7e8592") : QStringLiteral("#78808c");
    const QString accent = QStringLiteral("#2563eb");
    const QString accentHover = QStringLiteral("#1d4ed8");
    const QString infoBg = isDark ? QStringLiteral("#1e3a5f") : QStringLiteral("#e8f0fe");
    const QString infoFg = isDark ? QStringLiteral("#93c5fd") : QStringLiteral("#1d4ed8");
    const QString warnBg = isDark ? QStringLiteral("#4a3712") : QStringLiteral("#fef3c7");
    const QString warnFg = isDark ? QStringLiteral("#fcd34d") : QStringLiteral("#92400e");
    const QString errBg = isDark ? QStringLiteral("#4c1d24") : QStringLiteral("#fee2e2");
    const QString errFg = isDark ? QStringLiteral("#fca5a5") : QStringLiteral("#991b1b");

    const QString qss = QStringLiteral(R"(
        QFrame#welcomeCard, QFrame#statusCard {
            background-color: %1;
            border: 1px solid %2;
            border-radius: 12px;
        }
        QLabel#welcomeTitle {
            font-size: 26px;
            font-weight: 700;
        }
        QLabel#welcomeSubtitle {
            font-size: 13px;
            color: %3;
        }
        QLabel#welcomeFormats {
            font-size: 11px;
            font-weight: 600;
            color: %3;
        }
        QLabel#welcomeHint {
            font-size: 11px;
            color: %4;
        }
        QPushButton#primaryButton {
            background-color: %5;
            color: #ffffff;
            border: none;
            border-radius: 7px;
            padding: 8px 26px;
            font-size: 13px;
            font-weight: 600;
        }
        QPushButton#primaryButton:hover {
            background-color: %6;
        }
        QLabel#statusBadge {
            border-radius: 5px;
            padding: 4px 10px;
            font-size: 11px;
            font-weight: 700;
            background-color: %7;
            color: %8;
        }
        QLabel#statusBadge[severity="warn"] {
            background-color: %9;
            color: %10;
        }
        QLabel#statusBadge[severity="error"] {
            background-color: %11;
            color: %12;
        }
        QLabel#statusTitle {
            font-size: 18px;
            font-weight: 600;
        }
        QLabel#statusMessage {
            font-size: 13px;
            color: %3;
        }
        QLabel#statusMeta {
            font-size: 12px;
            color: %4;
            padding-top: 6px;
        }
        QToolBar {
            border-bottom: 1px solid %2;
            spacing: 6px;
            padding: 4px 8px;
        }
        QStatusBar {
            border-top: 1px solid %2;
            font-size: 12px;
        }
    )")
                            .arg(cardBg, border, muted, subtle, accent, accentHover,
                                 infoBg, infoFg, warnBg, warnFg, errBg, errFg);

    setStyleSheet(qss);
}

bool MainWindow::confirmDiscardChangesIfNeeded() {
    if (!m_currentViewer || !m_currentViewer->isModified()) {
        return true;
    }

    const QString fileName = QFileInfo(m_currentFilePath).fileName();
    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("Unsaved Changes"));
    box.setText(tr("Do you want to save your changes to \"%1\"?").arg(fileName));
    box.setInformativeText(tr("Your original file has not been modified yet."));

    QPushButton* saveBtn = box.addButton(tr("Save"), QMessageBox::AcceptRole);
    QPushButton* saveAsBtn = box.addButton(tr("Save As Copy…"), QMessageBox::ActionRole);
    QPushButton* discardBtn = box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
    QPushButton* cancelBtn = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(saveBtn);
    box.exec();

    QAbstractButton* clicked = box.clickedButton();
    if (clicked == cancelBtn || !clicked) {
        return false;
    }
    if (clicked == discardBtn) {
        return true;
    }
    if (clicked == saveBtn) {
        return saveCurrentFile();
    }
    if (clicked == saveAsBtn) {
        return saveCurrentFileAs();
    }
    return false;
}

bool MainWindow::openFile(const QString& filePath) {
    if (filePath.trimmed().isEmpty()) {
        return false;
    }

    if (!confirmDiscardChangesIfNeeded()) {
        return false;
    }

    const QFileInfo info(filePath);
    const QString absolutePath = info.absoluteFilePath();

    if (!info.exists()) {
        auto viewer = m_registry.createErrorViewer(m_stack);
        auto* errorViewer = static_cast<StatusViewer*>(viewer.get());
        errorViewer->showMessage(
            tr("File Not Found"),
            tr("The file \"%1\" could not be found. It may have been moved, renamed, or deleted.").arg(info.fileName()),
            absolutePath
        );
        m_currentFilePath = absolutePath;
        setActiveViewer(std::move(viewer));
        m_statusLabel->setText(tr("File not found: %1").arg(info.fileName()));
        updateWindowTitle();
        return false;
    }

    if (info.isDir()) {
        auto viewer = m_registry.createErrorViewer(m_stack);
        auto* errorViewer = static_cast<StatusViewer*>(viewer.get());
        errorViewer->showMessage(
            tr("Cannot Open Folder"),
            tr("QuickGlance previews individual files. Please select a file instead of a folder."),
            absolutePath
        );
        m_currentFilePath = absolutePath;
        setActiveViewer(std::move(viewer));
        m_statusLabel->setText(tr("Folders cannot be previewed directly"));
        updateWindowTitle();
        return false;
    }

    std::unique_ptr<IViewer> viewer = acquireViewerForFile(absolutePath);
    m_currentFilePath = absolutePath;
    m_lastOpenDirectory = info.absolutePath();

    const bool isUnsupported = viewer->viewerId() == QStringLiteral("unsupported");
    setActiveViewer(std::move(viewer));

    const LoadResult result = m_currentViewer->openFile(absolutePath);
    if (!result.ok) {
        m_statusLabel->setText(result.errorMessage.isEmpty() ? tr("Failed to open file") : result.errorMessage);
        updateWindowTitle();
        return false;
    }

    if (!isUnsupported) {
        addRecentFile(absolutePath);
    }
    updateEditActions();
    updateWindowTitle();
    return true;
}

void MainWindow::closeCurrentFile() {
    if (!confirmDiscardChangesIfNeeded()) {
        return;
    }

    releaseCurrentViewerToPool();

    m_currentFilePath.clear();
    m_stack->setCurrentWidget(m_welcomePage);
    m_closeFileAction->setEnabled(false);
    updateEditActions();
    m_statusLabel->setText(tr("Ready"));
    updateWindowTitle();
}

std::unique_ptr<IViewer> MainWindow::acquireViewerForFile(const QString& filePath) {
    if (const auto* entry = m_registry.findByFilePath(filePath)) {
        auto it = m_viewerPool.find(entry->id);
        if (it != m_viewerPool.end() && it->second) {
            std::unique_ptr<IViewer> reused = std::move(it->second);
            m_viewerPool.erase(it);
            return reused;
        }
    }
    return m_registry.createViewerForFile(filePath, m_stack);
}

void MainWindow::releaseCurrentViewerToPool() {
    disconnectUndoStack();
    for (const auto& conn : m_viewerConnections) {
        QObject::disconnect(conn);
    }
    m_viewerConnections.clear();

    if (m_viewerToolbarAction) {
        m_mainToolBar->removeAction(m_viewerToolbarAction);
        m_viewerToolbarAction->setVisible(false);
        m_viewerToolbarAction = nullptr;
    }

    if (!m_currentViewer) {
        return;
    }

    m_currentViewer->closeFile();
    const QString id = m_currentViewer->viewerId();
    m_stack->removeWidget(m_currentViewer.get());
    m_currentViewer->hide();

    // Keep heavy reusable viewers warm; discard transient error/unsupported cards.
    if (id != QLatin1String("unsupported") && id != QLatin1String("error")) {
        m_viewerPool.insert_or_assign(id, std::move(m_currentViewer));
    } else {
        m_currentViewer.reset();
    }
}

void MainWindow::setActiveViewer(std::unique_ptr<IViewer> viewer) {
    releaseCurrentViewerToPool();

    m_currentViewer = std::move(viewer);
    m_viewerConnections.append(connect(m_currentViewer.get(), &IViewer::statusMessageChanged,
                                       this, [this](const QString& msg) { m_statusLabel->setText(msg); }));
    m_viewerConnections.append(connect(m_currentViewer.get(), &IViewer::modificationChanged,
                                       this, [this](bool) {
                                           updateEditActions();
                                           updateWindowTitle();
                                       }));
    m_viewerConnections.append(connect(m_currentViewer.get(), &IViewer::filePathChanged,
                                       this, [this](const QString& newPath) {
                                           m_currentFilePath = newPath;
                                           addRecentFile(newPath);
                                           updateWindowTitle();
                                       }));

    m_stack->addWidget(m_currentViewer.get());
    m_stack->setCurrentWidget(m_currentViewer.get());
    m_currentViewer->show();

    if (QWidget* extraToolbar = m_currentViewer->toolbarWidget()) {
        const QString id = m_currentViewer->viewerId();
        if (auto it = m_viewerToolbarActions.find(id); it != m_viewerToolbarActions.end() && it.value()) {
            m_viewerToolbarAction = it.value();
            m_mainToolBar->addAction(m_viewerToolbarAction);
            m_viewerToolbarAction->setVisible(true);
        } else {
            m_viewerToolbarAction = m_mainToolBar->addWidget(extraToolbar);
            m_viewerToolbarActions.insert(id, m_viewerToolbarAction);
        }
        extraToolbar->show();
    }

    m_closeFileAction->setEnabled(true);
    connectUndoStack();
    updateEditActions();
}

void MainWindow::disconnectUndoStack() {
    for (const auto& conn : m_undoConnections) {
        QObject::disconnect(conn);
    }
    m_undoConnections.clear();
}

void MainWindow::connectUndoStack() {
    if (!m_currentViewer) {
        return;
    }
    QUndoStack* stack = m_currentViewer->undoStack();
    if (!stack) {
        return;
    }

    m_undoConnections.append(connect(stack, &QUndoStack::canUndoChanged, this, [this](bool) { updateEditActions(); }));
    m_undoConnections.append(connect(stack, &QUndoStack::canRedoChanged, this, [this](bool) { updateEditActions(); }));
    m_undoConnections.append(connect(stack, &QUndoStack::undoTextChanged, this, [this](const QString&) { updateEditActions(); }));
    m_undoConnections.append(connect(stack, &QUndoStack::redoTextChanged, this, [this](const QString&) { updateEditActions(); }));
}

void MainWindow::updateEditActions() {
    const bool hasViewer = m_currentViewer != nullptr;
    const bool writable = hasViewer && !m_currentViewer->isReadOnly();
    const bool modified = hasViewer && m_currentViewer->isModified();

    m_saveAction->setEnabled(writable && modified);
    m_saveAsAction->setEnabled(writable);

    QUndoStack* stack = hasViewer ? m_currentViewer->undoStack() : nullptr;
    if (stack) {
        m_undoAction->setEnabled(stack->canUndo());
        const QString undoTxt = stack->undoText();
        m_undoAction->setText(undoTxt.isEmpty() ? tr("&Undo") : tr("&Undo %1").arg(undoTxt));

        m_redoAction->setEnabled(stack->canRedo());
        const QString redoTxt = stack->redoText();
        m_redoAction->setText(redoTxt.isEmpty() ? tr("&Redo") : tr("&Redo %1").arg(redoTxt));
    } else {
        m_undoAction->setEnabled(false);
        m_undoAction->setText(tr("&Undo"));
        m_redoAction->setEnabled(false);
        m_redoAction->setText(tr("&Redo"));
    }
}

bool MainWindow::saveCurrentFile() {
    if (!m_currentViewer || m_currentViewer->isReadOnly() || !m_currentViewer->isModified()) {
        return false;
    }

    const QFileInfo info(m_currentFilePath);
    if (info.exists()) {
        QMessageBox confirm(this);
        confirm.setIcon(QMessageBox::Question);
        confirm.setWindowTitle(tr("Overwrite Original File?"));
        confirm.setText(tr("Do you want to overwrite \"%1\"?").arg(info.fileName()));
        confirm.setInformativeText(tr("QuickGlance never overwrites your original file without asking."));

        QPushButton* overwriteBtn = confirm.addButton(tr("Overwrite Original"), QMessageBox::DestructiveRole);
        QPushButton* saveAsCopyBtn = confirm.addButton(tr("Save As Copy…"), QMessageBox::AcceptRole);
        QPushButton* cancelBtn = confirm.addButton(QMessageBox::Cancel);
        confirm.setDefaultButton(saveAsCopyBtn);
        confirm.exec();

        if (confirm.clickedButton() == cancelBtn || !confirm.clickedButton()) {
            return false;
        }
        if (confirm.clickedButton() == saveAsCopyBtn) {
            return saveCurrentFileAs();
        }
        if (confirm.clickedButton() != overwriteBtn) {
            return false;
        }
    }

    if (!m_currentViewer->saveFile()) {
        const QString err = m_currentViewer->lastError();
        QMessageBox::critical(this, tr("Save Failed"),
                              err.isEmpty() ? tr("Could not save changes to the file.") : err);
        return false;
    }

    updateEditActions();
    updateWindowTitle();
    return true;
}

bool MainWindow::saveCurrentFileAs() {
    if (!m_currentViewer || m_currentViewer->isReadOnly()) {
        return false;
    }

    const QFileInfo info(m_currentFilePath);
    const QString suggestedName = info.completeBaseName() + QStringLiteral("_edited.") + info.suffix();
    const QString defaultPath = QDir(info.absolutePath()).filePath(suggestedName);
    const QString filter = m_currentViewer->saveFileFilter().isEmpty()
                               ? tr("All Files (*.*)")
                               : m_currentViewer->saveFileFilter();

    const QString destPath = QFileDialog::getSaveFileName(this, tr("Save As"), defaultPath, filter);
    if (destPath.isEmpty()) {
        return false;
    }

    if (!m_currentViewer->saveFileAs(destPath)) {
        const QString err = m_currentViewer->lastError();
        QMessageBox::critical(this, tr("Save Failed"),
                              err.isEmpty() ? tr("Could not save the file.") : err);
        return false;
    }

    updateEditActions();
    updateWindowTitle();
    return true;
}

void MainWindow::undo() {
    if (m_currentViewer && m_currentViewer->undoStack()) {
        m_currentViewer->undoStack()->undo();
    }
}

void MainWindow::redo() {
    if (m_currentViewer && m_currentViewer->undoStack()) {
        m_currentViewer->undoStack()->redo();
    }
}

void MainWindow::updateWindowTitle() {
    const QString appName = QString::fromLatin1(AppInfo::kAppDisplayName);
    if (m_currentFilePath.isEmpty()) {
        setWindowTitle(appName);
        return;
    }

    const QString fileName = QFileInfo(m_currentFilePath).fileName();
    const bool modified = m_currentViewer && m_currentViewer->isModified();
    setWindowTitle(modified
                       ? QStringLiteral("%1* — %2").arg(fileName, appName)
                       : QStringLiteral("%1 — %2").arg(fileName, appName));
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData() && event->mimeData()->hasUrls()) {
        for (const QUrl& url : event->mimeData()->urls()) {
            if (url.isLocalFile()) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    event->ignore();
}

void MainWindow::dropEvent(QDropEvent* event) {
    if (!event->mimeData() || !event->mimeData()->hasUrls()) {
        event->ignore();
        return;
    }

    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile()) {
            event->acceptProposedAction();
            openFile(url.toLocalFile());
            return;
        }
    }
    event->ignore();
}

void MainWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        if (m_currentViewer && m_currentViewer->handleEscape()) {
            event->accept();
            return;
        }
        if (m_previewMode && m_trayModeEnabled) {
            hideToTray();
            event->accept();
            return;
        }
    }
    QMainWindow::keyPressEvent(event);
}

void MainWindow::hideToTray() {
    // Close unmodified/read-only previews on hide so video audio stops and temp PowerPoint PDFs are deleted.
    if (m_currentViewer && !m_currentViewer->isModified()) {
        closeCurrentFile();
    }
    m_previewMode = false;
    hide();
}

void MainWindow::requestQuit() {
    if (!confirmDiscardChangesIfNeeded()) {
        return;
    }
    m_quitRequested = true;
    closeCurrentFile();
    QApplication::quit();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (m_trayModeEnabled && !m_quitRequested) {
        hideToTray();
        event->ignore();
        return;
    }
    if (!confirmDiscardChangesIfNeeded()) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::openFileDialog() {
    const QString startDir = m_lastOpenDirectory.isEmpty() ? QDir::homePath() : m_lastOpenDirectory;
    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("Open File"),
        startDir,
        m_registry.fileDialogFilter()
    );
    if (!path.isEmpty()) {
        openFile(path);
    }
}

void MainWindow::showSupportedFormats() {
    QStringList lines;
    for (const auto& entry : m_registry.entries()) {
        QStringList exts;
        for (const QString& ext : entry.extensions) {
            exts.append(QStringLiteral(".%1").arg(ext));
        }
        lines.append(QStringLiteral("• %1: %2").arg(entry.displayName, exts.join(QStringLiteral(", "))));
    }
    QMessageBox::information(
        this,
        tr("Supported Formats"),
        tr("QuickGlance supports:\n\n%1").arg(lines.join('\n'))
    );
}

void MainWindow::showAboutDialog() {
    QMessageBox::about(
        this,
        tr("About %1").arg(QString::fromLatin1(AppInfo::kAppDisplayName)),
        tr("<h3>%1 %2</h3>"
           "<p>A fast, lightweight, offline Windows desktop app for previewing everyday files "
           "and lightly editing PDFs and images.</p>"
           "<p>No telemetry. Never overwrites your original files without asking.</p>")
            .arg(QString::fromLatin1(AppInfo::kAppDisplayName),
                 QString::fromLatin1(AppInfo::kAppVersion))
    );
}

void MainWindow::loadRecentFiles() {
    QSettings settings;
    m_recentFiles = settings.value(QStringLiteral("recentFiles")).toStringList();
    m_lastOpenDirectory = settings.value(QStringLiteral("lastOpenDirectory")).toString();
}

void MainWindow::saveRecentFiles() const {
    QSettings settings;
    settings.setValue(QStringLiteral("recentFiles"), m_recentFiles);
    settings.setValue(QStringLiteral("lastOpenDirectory"), m_lastOpenDirectory);
}

void MainWindow::addRecentFile(const QString& filePath) {
    m_recentFiles.removeAll(filePath);
    m_recentFiles.prepend(filePath);
    while (m_recentFiles.size() > kMaxRecentFiles) {
        m_recentFiles.removeLast();
    }
    saveRecentFiles();
    rebuildRecentMenu();
}

void MainWindow::clearRecentFiles() {
    m_recentFiles.clear();
    saveRecentFiles();
    rebuildRecentMenu();
}

void MainWindow::rebuildRecentMenu() {
    if (!m_recentMenu) {
        return;
    }
    m_recentMenu->clear();

    if (m_recentFiles.isEmpty()) {
        auto* empty = m_recentMenu->addAction(tr("No Recent Files"));
        empty->setEnabled(false);
        return;
    }

    for (const QString& path : m_recentFiles) {
        const QString label = QFileInfo(path).fileName();
        auto* action = m_recentMenu->addAction(label, this, [this, path]() { openFile(path); });
        action->setToolTip(path);
        action->setStatusTip(path);
    }

    m_recentMenu->addSeparator();
    m_recentMenu->addAction(tr("Clear Recent Files"), this, &MainWindow::clearRecentFiles);
}

} // namespace QuickView
