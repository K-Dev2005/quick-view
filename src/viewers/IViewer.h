#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>

class QUndoStack;

namespace QuickView {

struct LoadResult {
    bool ok = false;
    QString errorMessage;

    static LoadResult success() { return {true, {}}; }
    static LoadResult failure(QString message) { return {false, std::move(message)}; }
};

class IViewer : public QWidget {
    Q_OBJECT

public:
    explicit IViewer(QWidget* parent = nullptr) : QWidget(parent) {}
    ~IViewer() override = default;

    [[nodiscard]] virtual QString viewerId() const = 0;
    [[nodiscard]] virtual QString displayName() const = 0;
    [[nodiscard]] virtual QStringList supportedExtensions() const = 0;

    [[nodiscard]] virtual LoadResult openFile(const QString& filePath) = 0;
    virtual void closeFile() = 0;
    [[nodiscard]] virtual QString currentFilePath() const = 0;

    [[nodiscard]] virtual bool isReadOnly() const { return true; }
    [[nodiscard]] virtual bool isModified() const { return false; }
    [[nodiscard]] virtual bool saveFile() { return false; }
    [[nodiscard]] virtual bool saveFileAs(const QString& /*destinationPath*/) { return false; }
    [[nodiscard]] virtual QString saveFileFilter() const { return {}; }
    [[nodiscard]] virtual QString lastError() const { return {}; }

    [[nodiscard]] virtual QUndoStack* undoStack() const { return nullptr; }
    [[nodiscard]] virtual QWidget* toolbarWidget() { return nullptr; }
    virtual bool handleEscape() { return false; }

signals:
    void fileLoaded(const QString& filePath);
    void loadFailed(const QString& filePath, const QString& errorMessage);
    void statusMessageChanged(const QString& message);
    void modificationChanged(bool modified);
    void filePathChanged(const QString& filePath);
};

} // namespace QuickView
