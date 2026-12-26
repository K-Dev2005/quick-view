#pragma once

#include "viewers/IViewer.h"
#include "viewers/sheet/SheetModel.h"

#include <atomic>
#include <cstdint>
#include <memory>

class QLabel;
class QLineEdit;
class QStackedWidget;
class QTabWidget;
class QTableView;
class QToolButton;

namespace QuickView::Sheet {

class SheetViewer final : public IViewer {
    Q_OBJECT

public:
    explicit SheetViewer(QWidget* parent = nullptr);
    ~SheetViewer() override;

    [[nodiscard]] QString viewerId() const override { return QStringLiteral("sheet"); }
    [[nodiscard]] QString displayName() const override { return QStringLiteral("Spreadsheet"); }
    [[nodiscard]] QStringList supportedExtensions() const override {
        return {QStringLiteral("xlsx"), QStringLiteral("csv")};
    }

    [[nodiscard]] LoadResult openFile(const QString& filePath) override;
    void closeFile() override;
    [[nodiscard]] QString currentFilePath() const override { return m_currentFilePath; }
    [[nodiscard]] bool isReadOnly() const override { return true; }
    [[nodiscard]] QWidget* toolbarWidget() override { return m_toolbar; }
    [[nodiscard]] QString lastError() const override { return m_lastError; }

    // Programmatic & test helpers
    [[nodiscard]] bool isLoaded() const { return m_loaded; }
    [[nodiscard]] int sheetCount() const;
    [[nodiscard]] QStringList sheetNames() const;
    [[nodiscard]] int currentSheetIndex() const;
    void setCurrentSheetIndex(int index);
    [[nodiscard]] SheetModel* sheetModel(int index) const;
    static void clearCache();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void copySelectionToClipboard();
    void autoFitCurrentColumns();
    void onCurrentSheetChanged(int index);

private:
    void buildToolbar();
    void buildUi();
    void onWorkbookLoaded(uint64_t generation, WorkbookData workbook);
    void updateFormulaBarForTable(QTableView* table);
    void updateStatusForCurrentSheet();
    void showErrorState(const QString& title, const QString& message);
    static WorkbookData loadWorkbookBlocking(const QString& filePath);
    static WorkbookData loadCsvBlocking(const QString& filePath);

    QString m_currentFilePath;
    QString m_lastError;
    bool m_loaded = false;
    std::shared_ptr<std::atomic<uint64_t>> m_loadGeneration;

    QWidget* m_toolbar = nullptr;
    QLabel* m_sheetCountLabel = nullptr;
    QToolButton* m_copyBtn = nullptr;
    QToolButton* m_fitColsBtn = nullptr;

    QStackedWidget* m_contentStack = nullptr;
    QWidget* m_workbookPage = nullptr;
    QLabel* m_cellRefLabel = nullptr;
    QLineEdit* m_formulaReadout = nullptr;
    QTabWidget* m_tabWidget = nullptr;

    QWidget* m_messagePage = nullptr;
    QLabel* m_messageTitle = nullptr;
    QLabel* m_messageBody = nullptr;
};

} // namespace QuickView::Sheet
