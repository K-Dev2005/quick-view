#include "shell/TrayController.h"

#include "app/AppInfo.h"
#include "app/MainWindow.h"
#include "shell/ExplorerSelection.h"
#include "shell/GlobalHotkey.h"
#include "shell/HotkeyDialog.h"
#include "viewers/office/OfficeDaemon.h"

#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QDateTime>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QScreen>
#include <QSettings>
#include <QTimer>

namespace QuickView::Shell {

TrayController::TrayController(MainWindow* mainWindow, QObject* parent)
    : QObject(parent)
    , m_mainWindow(mainWindow) {
    m_hotkey = new GlobalHotkey(this);
    connect(m_hotkey, &GlobalHotkey::activated, this, &TrayController::onHotkeyActivated);
}

TrayController::~TrayController() {
    if (m_trayIcon) {
        m_trayIcon->hide();
    }
}

QIcon TrayController::createAppIcon() {
    QIcon icon;
    for (int sz : {16, 24, 32, 48, 64}) {
        QPixmap pm(sz, sz);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);

        const qreal pad = sz * 0.06;
        const QRectF bg(pad, pad, sz - 2 * pad, sz - 2 * pad);
        p.setBrush(QColor(37, 99, 235));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(bg, sz * 0.24, sz * 0.24);

        // Crisp stylized eye glyph representing instant file preview
        const qreal cx = sz * 0.5;
        const qreal cy = sz * 0.5;
        const qreal rx = sz * 0.30;
        const qreal ry = sz * 0.20;
        QPainterPath eye;
        eye.moveTo(cx - rx, cy);
        eye.quadTo(cx, cy - ry * 1.45, cx + rx, cy);
        eye.quadTo(cx, cy + ry * 1.45, cx - rx, cy);
        p.setBrush(Qt::white);
        p.drawPath(eye);

        p.setBrush(QColor(37, 99, 235));
        p.drawEllipse(QPointF(cx, cy), sz * 0.10, sz * 0.10);

        p.setBrush(Qt::white);
        p.drawEllipse(QPointF(cx + sz * 0.03, cy - sz * 0.03), sz * 0.03, sz * 0.03);

        icon.addPixmap(pm);
    }
    return icon;
}

void TrayController::initialize() {
    const QIcon icon = createAppIcon();
    QApplication::setWindowIcon(icon);
    if (m_mainWindow) {
        m_mainWindow->setWindowIcon(icon);
    }

    m_menu = std::make_unique<QMenu>();
    m_menu->addAction(tr("Open %1").arg(QString::fromLatin1(AppInfo::kAppDisplayName)),
                      this, &TrayController::showMainWindow);

    m_previewAction = m_menu->addAction(tr("Preview Selected File"), this, &TrayController::onHotkeyActivated);
    m_menu->addSeparator();

    m_shortcutAction = m_menu->addAction(tr("Preview Shortcut…"), this, &TrayController::openShortcutDialog);

    m_autoStartAction = m_menu->addAction(tr("Start with Windows"));
    m_autoStartAction->setCheckable(true);
    m_autoStartAction->setChecked(ExplorerSelection::isAutoStartEnabled());
    connect(m_autoStartAction, &QAction::triggered, this, &TrayController::toggleAutoStart);

    m_menu->addSeparator();
    m_menu->addAction(tr("Quit"), this, &TrayController::quitApplication);

    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        m_trayIcon = new QSystemTrayIcon(icon, this);
        m_trayIcon->setContextMenu(m_menu.get());
        connect(m_trayIcon, &QSystemTrayIcon::activated, this, &TrayController::onTrayActivated);
        m_trayIcon->show();
    }

    loadAndRegisterHotkey();
    updateShortcutLabels();

    // Gently pre-warm selected Word/PowerPoint files in Explorer so Ctrl+Space opens instantly.
    m_prefetchTimer = new QTimer(this);
    m_prefetchTimer->setInterval(450);
    connect(m_prefetchTimer, &QTimer::timeout, this, &TrayController::onPrefetchPollTick);
    m_prefetchTimer->start();
}

void TrayController::onPrefetchPollTick() {
    if (!m_mainWindow || m_mainWindow->isVisible()) {
        return;
    }
    if (!ExplorerSelection::isExplorerOrDesktopForeground()) {
        m_lastPrefetchCandidate.clear();
        return;
    }
    const SelectionQueryResult sel = ExplorerSelection::queryForegroundSelection();
    if (sel.isTypingOrRenaming || sel.selectedFilePath.isEmpty()) {
        m_lastPrefetchCandidate.clear();
        return;
    }
    if (!Office::OfficeDaemon::isOfficeExtension(sel.selectedFilePath)) {
        m_lastPrefetchCandidate.clear();
        return;
    }

    const QString path = QFileInfo(sel.selectedFilePath).absoluteFilePath();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (path != m_lastPrefetchCandidate) {
        m_lastPrefetchCandidate = path;
        m_lastPrefetchSeenMs = now;
        return; // Wait one poll tick (~300-450 ms) so rapid arrow-key scrolling doesn't spam conversions.
    }
    if (now - m_lastPrefetchSeenMs >= 300) {
        Office::OfficeDaemon::instance().prefetch(path);
    }
}

bool TrayController::isTrayAvailable() const {
    return m_trayIcon && m_trayIcon->isVisible();
}

QKeySequence TrayController::currentHotkey() const {
    return m_hotkey ? m_hotkey->currentShortcut() : GlobalHotkey::defaultShortcut();
}

void TrayController::loadAndRegisterHotkey() {
    QSettings settings;
    const QString saved = settings.value(QStringLiteral("shell/hotkey")).toString();
    QKeySequence seq = saved.isEmpty() ? GlobalHotkey::defaultShortcut() : QKeySequence(saved);

    QString err;
    if (!m_hotkey->registerShortcut(seq, &err)) {
        // Fall back to default if saved custom shortcut failed
        if (seq != GlobalHotkey::defaultShortcut()) {
            QString fallbackErr;
            if (m_hotkey->registerShortcut(GlobalHotkey::defaultShortcut(), &fallbackErr)) {
                err += QStringLiteral("\n") + tr("Reverted to default shortcut.");
            }
        }
        if (m_trayIcon) {
            m_trayIcon->showMessage(
                QString::fromLatin1(AppInfo::kAppDisplayName),
                err,
                QSystemTrayIcon::Warning,
                5000
            );
        }
    }
}

void TrayController::updateShortcutLabels() {
    const QString label = m_hotkey->currentShortcut().toString(QKeySequence::NativeText);
    if (m_previewAction) {
        m_previewAction->setText(label.isEmpty()
                                     ? tr("Preview Selected File")
                                     : tr("Preview Selected File (%1)").arg(label));
    }
    if (m_shortcutAction) {
        m_shortcutAction->setText(label.isEmpty()
                                      ? tr("Preview Shortcut…")
                                      : tr("Preview Shortcut (%1)…").arg(label));
    }
    if (m_trayIcon) {
        m_trayIcon->setToolTip(
            label.isEmpty()
                ? QString::fromLatin1(AppInfo::kAppDisplayName)
                : tr("%1 — Press %2 in Explorer to preview")
                      .arg(QString::fromLatin1(AppInfo::kAppDisplayName), label)
        );
    }
}

void TrayController::onHotkeyActivated() {
    if (!m_mainWindow) {
        return;
    }

    // If QuickGlance's preview window itself is currently active, pressing the same shortcut closes it.
    if (m_mainWindow->isVisible() && m_mainWindow->isActiveWindow()) {
        m_mainWindow->hideToTray();
        return;
    }

    const SelectionQueryResult sel = ExplorerSelection::queryForegroundSelection();
    if (sel.context == ForegroundContext::OtherApp) {
        return; // Ignore hotkey outside File Explorer / Desktop / QuickGlance
    }
    if (sel.isTypingOrRenaming) {
        return; // Never interrupt inline rename or text-box typing
    }
    if (sel.selectedFilePath.isEmpty()) {
        return;
    }

    // Toggle closed if already showing this exact file visibly.
    const QString normalizedSelected = QFileInfo(sel.selectedFilePath).absoluteFilePath();
    const QString normalizedCurrent = m_mainWindow->currentFilePath().isEmpty()
                                          ? QString()
                                          : QFileInfo(m_mainWindow->currentFilePath()).absoluteFilePath();
    if (m_mainWindow->isVisible() &&
        !normalizedCurrent.isEmpty() &&
        normalizedSelected.compare(normalizedCurrent, Qt::CaseInsensitive) == 0) {
        m_mainWindow->hideToTray();
        return;
    }

    showPreviewForFile(normalizedSelected);
}

void TrayController::showPreviewForFile(const QString& filePath) {
    if (!m_mainWindow) {
        return;
    }

    if (!m_mainWindow->openFile(filePath)) {
        // Still bring the window forward so the user sees the clear error card (missing/damaged/etc.).
        if (m_mainWindow->currentFilePath().isEmpty()) {
            return;
        }
    }

    // Center nicely on the active screen for crisp Quick Look feel.
    if (!m_mainWindow->isVisible()) {
        if (QScreen* screen = QGuiApplication::screenAt(QCursor::pos())) {
            const QRect avail = screen->availableGeometry();
            const QSize target(qMin(1120, avail.width() - 80), qMin(780, avail.height() - 80));
            m_mainWindow->resize(target);
            m_mainWindow->move(avail.center() - QPoint(target.width() / 2, target.height() / 2));
        }
    }

    m_mainWindow->setPreviewMode(true);
    m_mainWindow->showNormal();
    m_mainWindow->raise();
    m_mainWindow->activateWindow();
}

void TrayController::onTrayActivated(QSystemTrayIcon::ActivationReason reason) {
    if (reason == QSystemTrayIcon::DoubleClick || reason == QSystemTrayIcon::Trigger) {
        showMainWindow();
    }
}

void TrayController::openShortcutDialog() {
    HotkeyDialog dlg(currentHotkey(), m_mainWindow && m_mainWindow->isVisible() ? m_mainWindow : nullptr);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    const QKeySequence newSeq = dlg.selectedShortcut();
    QString err;
    if (!m_hotkey->registerShortcut(newSeq, &err)) {
        QMessageBox::warning(
            m_mainWindow && m_mainWindow->isVisible() ? m_mainWindow : nullptr,
            tr("Shortcut Conflict"),
            err
        );
        return;
    }

    QSettings settings;
    settings.setValue(QStringLiteral("shell/hotkey"), newSeq.toString(QKeySequence::PortableText));
    updateShortcutLabels();
}

void TrayController::toggleAutoStart(bool checked) {
    QString err;
    if (!ExplorerSelection::setAutoStartEnabled(checked, &err)) {
        if (m_autoStartAction) {
            m_autoStartAction->setChecked(!checked);
        }
        QMessageBox::warning(
            m_mainWindow && m_mainWindow->isVisible() ? m_mainWindow : nullptr,
            tr("Startup Setting Failed"),
            err
        );
    }
}

void TrayController::showMainWindow() {
    if (!m_mainWindow) {
        return;
    }
    m_mainWindow->setPreviewMode(false);
    m_mainWindow->showNormal();
    m_mainWindow->raise();
    m_mainWindow->activateWindow();
}

void TrayController::quitApplication() {
    if (m_mainWindow) {
        m_mainWindow->requestQuit();
    } else {
        QApplication::quit();
    }
}

} // namespace QuickView::Shell
