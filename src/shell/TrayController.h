#pragma once

#include <QIcon>
#include <QKeySequence>
#include <QObject>
#include <QSystemTrayIcon>
#include <memory>

class QAction;
class QMenu;
class QTimer;

namespace QuickView {
class MainWindow;
}

namespace QuickView::Shell {

class GlobalHotkey;

class TrayController final : public QObject {
    Q_OBJECT

public:
    explicit TrayController(MainWindow* mainWindow, QObject* parent = nullptr);
    ~TrayController() override;

    void initialize();
    [[nodiscard]] bool isTrayAvailable() const;
    [[nodiscard]] static QIcon createAppIcon();

    [[nodiscard]] QKeySequence currentHotkey() const;

public slots:
    void openShortcutDialog();

private slots:
    void onHotkeyActivated();
    void onPrefetchPollTick();
    void onTrayActivated(QSystemTrayIcon::ActivationReason reason);
    void toggleAutoStart(bool checked);
    void showMainWindow();
    void quitApplication();

private:
    void loadAndRegisterHotkey();
    void updateShortcutLabels();
    void showPreviewForFile(const QString& filePath);

    MainWindow* m_mainWindow = nullptr;
    QSystemTrayIcon* m_trayIcon = nullptr;
    std::unique_ptr<QMenu> m_menu;
    QAction* m_previewAction = nullptr;
    QAction* m_shortcutAction = nullptr;
    QAction* m_autoStartAction = nullptr;
    GlobalHotkey* m_hotkey = nullptr;
    QTimer* m_prefetchTimer = nullptr;
    QString m_lastPrefetchCandidate;
    qint64 m_lastPrefetchSeenMs = 0;
};

} // namespace QuickView::Shell
