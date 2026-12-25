#pragma once

#include "viewers/ViewerRegistry.h"

#include <QMainWindow>
#include <QStringList>
#include <memory>

class QAction;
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

    [[nodiscard]] const ViewerRegistry& registry() const { return m_registry; }
    [[nodiscard]] IViewer* currentViewer() const { return m_currentViewer.get(); }
    [[nodiscard]] QString currentFilePath() const { return m_currentFilePath; }

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private slots:
    void openFileDialog();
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
    void updateWindowTitle();

    ViewerRegistry m_registry;

    QStackedWidget* m_stack = nullptr;
    QWidget* m_welcomePage = nullptr;
    QWidget* m_viewerContainer = nullptr;
    QToolBar* m_mainToolBar = nullptr;
    QAction* m_closeFileAction = nullptr;
    QAction* m_viewerToolbarAction = nullptr;
    QMenu* m_recentMenu = nullptr;
    QLabel* m_statusLabel = nullptr;

    std::unique_ptr<IViewer> m_currentViewer;
    QString m_currentFilePath;
    QStringList m_recentFiles;
    QString m_lastOpenDirectory;

    static constexpr int kMaxRecentFiles = 10;
};

} // namespace QuickView
