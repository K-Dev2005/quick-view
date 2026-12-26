#pragma once

#include "viewers/ViewerRegistry.h"

#include <QHash>
#include <QMainWindow>
#include <QMetaObject>
#include <QStringList>
#include <functional>
#include <map>
#include <memory>

class QAction;
class QCloseEvent;
class QDragEnterEvent;
class QDropEvent;
class QLabel;
class QMenu;
class QStackedWidget;
class QToolBar;
class QWidget;

namespace QuickView {

class IViewer;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    bool openFile(const QString& filePath);
    void closeCurrentFile();
    void setTrayModeEnabled(bool enabled) { m_trayModeEnabled = enabled; }
    void setPreviewMode(bool enabled) { m_previewMode = enabled; }
    [[nodiscard]] bool isPreviewMode() const { return m_previewMode; }
    void hideToTray();
    void requestQuit();
    void setHotkeySettingsHandler(std::function<void()> handler) { m_hotkeySettingsHandler = std::move(handler); }

    [[nodiscard]] const ViewerRegistry& registry() const { return m_registry; }
    [[nodiscard]] IViewer* currentViewer() const { return m_currentViewer.get(); }
    [[nodiscard]] QString currentFilePath() const { return m_currentFilePath; }

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private slots:
    void openFileDialog();
    bool saveCurrentFile();
    bool saveCurrentFileAs();
    void undo();
    void redo();
    void showSupportedFormats();
    void showAboutDialog();
    void clearRecentFiles();

private:
    void setupUi();
    void setupMenusAndToolbar();
    void applyCleanTheme();
    void rebuildRecentMenu();
    void addRecentFile(const QString& filePath);
    void loadRecentFiles();
    void saveRecentFiles() const;
    void setActiveViewer(std::unique_ptr<IViewer> viewer);
    void releaseCurrentViewerToPool();
    std::unique_ptr<IViewer> acquireViewerForFile(const QString& filePath);
    void disconnectUndoStack();
    void connectUndoStack();
    void updateEditActions();
    void updateWindowTitle();
    bool confirmDiscardChangesIfNeeded();

    ViewerRegistry m_registry;

    QStackedWidget* m_stack = nullptr;
    QWidget* m_welcomePage = nullptr;
    QToolBar* m_mainToolBar = nullptr;
    QAction* m_saveAction = nullptr;
    QAction* m_saveAsAction = nullptr;
    QAction* m_closeFileAction = nullptr;
    QAction* m_undoAction = nullptr;
    QAction* m_redoAction = nullptr;
    QAction* m_viewerToolbarAction = nullptr;
    QMenu* m_recentMenu = nullptr;
    QLabel* m_statusLabel = nullptr;

    QList<QMetaObject::Connection> m_undoConnections;
    QList<QMetaObject::Connection> m_viewerConnections;

    // Warm viewer pool keeps heavy viewers (MuPDF worker, FFmpeg QMediaPlayer, OfficeViewer)
    // alive across Esc + Ctrl+Space cycles for near-instant subsequent previews.
    std::map<QString, std::unique_ptr<IViewer>> m_viewerPool;
    QHash<QString, QAction*> m_viewerToolbarActions;
    std::unique_ptr<IViewer> m_currentViewer;
    QString m_currentFilePath;
    QStringList m_recentFiles;
    QString m_lastOpenDirectory;
    bool m_trayModeEnabled = false;
    bool m_previewMode = false;
    bool m_quitRequested = false;
    std::function<void()> m_hotkeySettingsHandler;

    static constexpr int kMaxRecentFiles = 10;
};

} // namespace QuickView
