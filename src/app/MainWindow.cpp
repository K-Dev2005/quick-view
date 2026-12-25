#include "app/MainWindow.h"

#include "app/AppInfo.h"
#include "viewers/IViewer.h"
#include "viewers/StatusViewer.h"

#include <QAction>
#include <QApplication>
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
#include <QUrl>
#include <QVBoxLayout>

namespace QuickView {

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent) {
    setAcceptDrops(true);
    setMinimumSize(640, 440);
    resize(1040, 720);

    loadRecentFiles();
    setupUi();
    setupMenusAndToolbar();
    applyCleanTheme();
    updateWindowTitle();
}

MainWindow::~MainWindow() {
    if (m_currentViewer) {
        m_currentViewer->closeFile();
        m_currentViewer.reset();
    }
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
        tr("PDF  •  JPG, PNG, WEBP, BMP, TIFF  •  MP4, MKV, AVI, MOV  •  XLSX  •  PPT, PPTX"),
        card
    );
    formats->setObjectName(QStringLiteral("welcomeFormats"));
    formats->setAlignment(Qt::AlignCenter);
    formats->setWordWrap(true);
    cardLayout->addSpacing(8);
    cardLayout->addWidget(formats);

    auto* hint = new QLabel(tr("Shortcut: Ctrl+O to open  •  Ctrl+W to close"), card);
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

    m_closeFileAction = fileMenu->addAction(tr("&Close File"), this, &MainWindow::closeCurrentFile);
    m_closeFileAction->setShortcut(QKeySequence::Close);
    m_closeFileAction->setEnabled(false);

    fileMenu->addSeparator();
    auto* exitAction = fileMenu->addAction(tr("E&xit"), this, &QWidget::close);
    exitAction->setShortcut(QKeySequence::Quit);

    // Help menu
    auto* helpMenu = menuBar()->addMenu(tr("&Help"));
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

bool MainWindow::openFile(const QString& filePath) {
    if (filePath.trimmed().isEmpty()) {
        return false;
    }

    const QFileInfo info(filePath);
    const QString absolutePath = info.absoluteFilePath();

    // Check existence / directory / readability first for crisp error reporting.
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
            tr("QuickView previews individual files. Please select a file instead of a folder."),
            absolutePath
        );
        m_currentFilePath = absolutePath;
        setActiveViewer(std::move(viewer));
        m_statusLabel->setText(tr("Folders cannot be previewed directly"));
        updateWindowTitle();
        return false;
    }

    std::unique_ptr<IViewer> viewer = m_registry.createViewerForFile(absolutePath, m_stack);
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
    updateWindowTitle();
    return true;
}

void MainWindow::closeCurrentFile() {
    if (m_viewerToolbarAction) {
        m_mainToolBar->removeAction(m_viewerToolbarAction);
        m_viewerToolbarAction = nullptr;
    }

    if (m_currentViewer) {
        m_currentViewer->closeFile();
        m_stack->removeWidget(m_currentViewer.get());
        m_currentViewer.reset();
    }

    m_currentFilePath.clear();
    m_stack->setCurrentWidget(m_welcomePage);
    m_closeFileAction->setEnabled(false);
    m_statusLabel->setText(tr("Ready"));
    updateWindowTitle();
}

void MainWindow::setActiveViewer(std::unique_ptr<IViewer> viewer) {
    if (m_viewerToolbarAction) {
        m_mainToolBar->removeAction(m_viewerToolbarAction);
        m_viewerToolbarAction = nullptr;
    }

    if (m_currentViewer) {
        m_currentViewer->closeFile();
        m_stack->removeWidget(m_currentViewer.get());
        m_currentViewer.reset();
    }

    m_currentViewer = std::move(viewer);
    connect(m_currentViewer.get(), &IViewer::statusMessageChanged,
            this, [this](const QString& msg) { m_statusLabel->setText(msg); });
    connect(m_currentViewer.get(), &IViewer::modificationChanged,
            this, [this](bool) { updateWindowTitle(); });

    m_stack->addWidget(m_currentViewer.get());
    m_stack->setCurrentWidget(m_currentViewer.get());

    if (QWidget* extraToolbar = m_currentViewer->toolbarWidget()) {
        m_viewerToolbarAction = m_mainToolBar->addWidget(extraToolbar);
    }

    m_closeFileAction->setEnabled(true);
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
    if (event->key() == Qt::Key_Escape && m_currentViewer && m_currentViewer->handleEscape()) {
        event->accept();
        return;
    }
    QMainWindow::keyPressEvent(event);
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
        tr("QuickView is planned to support:\n\n%1\n\nStage 1 sets up the app shell, viewer interface, "
           "and safe file opening.").arg(lines.join('\n'))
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
