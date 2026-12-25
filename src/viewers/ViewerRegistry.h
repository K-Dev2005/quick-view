#pragma once

#include "viewers/IViewer.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>
#include <vector>

namespace QuickView {

class ViewerRegistry {
public:
    using ViewerFactory = std::function<std::unique_ptr<IViewer>(QWidget* parent)>;

    struct Entry {
        QString id;
        QString displayName;
        QStringList extensions;
        ViewerFactory factory;
    };

    ViewerRegistry();

    void registerViewer(Entry entry);

    [[nodiscard]] const Entry* findByExtension(const QString& extension) const;
    [[nodiscard]] const Entry* findByFilePath(const QString& filePath) const;

    [[nodiscard]] std::unique_ptr<IViewer> createViewerForFile(const QString& filePath, QWidget* parent) const;
    [[nodiscard]] std::unique_ptr<IViewer> createUnsupportedViewer(const QString& filePath, QWidget* parent) const;
    [[nodiscard]] std::unique_ptr<IViewer> createErrorViewer(QWidget* parent) const;

    [[nodiscard]] QString fileDialogFilter() const;
    [[nodiscard]] QStringList allSupportedExtensions() const;
    [[nodiscard]] const std::vector<Entry>& entries() const { return m_entries; }

    [[nodiscard]] static QString normalizeExtension(const QString& extension);

private:
    std::vector<Entry> m_entries;
    QHash<QString, size_t> m_extensionIndex;
};

} // namespace QuickView
