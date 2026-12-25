#include "viewers/ViewerRegistry.h"

#include "viewers/StatusViewer.h"

#include <QFileInfo>

namespace QuickView {

ViewerRegistry::ViewerRegistry() {
    registerViewer({
        QStringLiteral("pdf"),
        QStringLiteral("PDF Document"),
        {QStringLiteral("pdf")},
        [](QWidget* parent) {
            return std::make_unique<StatusViewer>(
                QStringLiteral("pdf"),
                QStringLiteral("PDF Document"),
                QStringList{QStringLiteral("pdf")},
                StatusViewer::Mode::Planned,
                QObject::tr("PDF viewing (MuPDF page-by-page rendering, zoom, thumbnails, and text search) "
                            "will be enabled in Stage 2. Editing and undo/redo follow in Stage 4."),
                parent
            );
        }
    });

    registerViewer({
        QStringLiteral("image"),
        QStringLiteral("Image"),
        {QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"),
         QStringLiteral("webp"), QStringLiteral("bmp"), QStringLiteral("tif"),
         QStringLiteral("tiff")},
        [](QWidget* parent) {
            return std::make_unique<StatusViewer>(
                QStringLiteral("image"),
                QStringLiteral("Image"),
                QStringList{QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"),
                            QStringLiteral("webp"), QStringLiteral("bmp"), QStringLiteral("tif"),
                            QStringLiteral("tiff")},
                StatusViewer::Mode::Planned,
                QObject::tr("Image viewing and light editing (zoom, rotate, crop, resize, format conversion) "
                            "will be enabled in Stage 3."),
                parent
            );
        }
    });

    registerViewer({
        QStringLiteral("video"),
        QStringLiteral("Video"),
        {QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("avi"),
         QStringLiteral("mov")},
        [](QWidget* parent) {
            return std::make_unique<StatusViewer>(
                QStringLiteral("video"),
                QStringLiteral("Video"),
                QStringList{QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("avi"),
                            QStringLiteral("mov")},
                StatusViewer::Mode::Planned,
                QObject::tr("Read-only video playback (play, pause, seek, volume, fullscreen) "
                            "will be enabled in Stage 5."),
                parent
            );
        }
    });

    registerViewer({
        QStringLiteral("sheet"),
        QStringLiteral("Excel Spreadsheet"),
        {QStringLiteral("xlsx")},
        [](QWidget* parent) {
            return std::make_unique<StatusViewer>(
                QStringLiteral("sheet"),
                QStringLiteral("Excel Spreadsheet"),
                QStringList{QStringLiteral("xlsx")},
                StatusViewer::Mode::Planned,
                QObject::tr("Read-only Excel spreadsheet viewing (one tab per sheet via QXlsx) "
                            "will be enabled in Stage 6."),
                parent
            );
        }
    });

    registerViewer({
        QStringLiteral("office"),
        QStringLiteral("PowerPoint Presentation"),
        {QStringLiteral("ppt"), QStringLiteral("pptx")},
        [](QWidget* parent) {
            return std::make_unique<StatusViewer>(
                QStringLiteral("office"),
                QStringLiteral("PowerPoint Presentation"),
                QStringList{QStringLiteral("ppt"), QStringLiteral("pptx")},
                StatusViewer::Mode::Planned,
                QObject::tr("Read-only PowerPoint preview via headless LibreOffice PDF conversion "
                            "will be enabled in Stage 7."),
                parent
            );
        }
    });
}

void ViewerRegistry::registerViewer(Entry entry) {
    QStringList normalized;
    normalized.reserve(entry.extensions.size());

    const size_t index = m_entries.size();
    for (const QString& ext : entry.extensions) {
        const QString clean = normalizeExtension(ext);
        if (clean.isEmpty()) {
            continue;
        }
        normalized.append(clean);
        m_extensionIndex.insert(clean, index);
    }

    entry.extensions = std::move(normalized);
    m_entries.push_back(std::move(entry));
}

QString ViewerRegistry::normalizeExtension(const QString& extension) {
    QString clean = extension.trimmed().toLower();
    while (clean.startsWith('.')) {
        clean.remove(0, 1);
    }
    return clean;
}

const ViewerRegistry::Entry* ViewerRegistry::findByExtension(const QString& extension) const {
    const auto it = m_extensionIndex.constFind(normalizeExtension(extension));
    if (it == m_extensionIndex.constEnd()) {
        return nullptr;
    }
    return &m_entries.at(it.value());
}

const ViewerRegistry::Entry* ViewerRegistry::findByFilePath(const QString& filePath) const {
    return findByExtension(QFileInfo(filePath).suffix());
}

std::unique_ptr<IViewer> ViewerRegistry::createViewerForFile(const QString& filePath, QWidget* parent) const {
    const Entry* entry = findByFilePath(filePath);
    if (entry && entry->factory) {
        return entry->factory(parent);
    }
    return createUnsupportedViewer(filePath, parent);
}

std::unique_ptr<IViewer> ViewerRegistry::createUnsupportedViewer(const QString& filePath, QWidget* parent) const {
    const QString ext = normalizeExtension(QFileInfo(filePath).suffix());
    const QString message = ext.isEmpty()
                                ? QObject::tr("This file has no extension and cannot be matched to a built-in viewer.")
                                : QObject::tr("QuickView does not support \".%1\" files. Supported types include "
                                              "PDF, JPG, PNG, WEBP, BMP, TIFF, MP4, MKV, AVI, MOV, XLSX, PPT, and PPTX.")
                                      .arg(ext);

    return std::make_unique<StatusViewer>(
        QStringLiteral("unsupported"),
        QStringLiteral("Unsupported File"),
        QStringList{},
        StatusViewer::Mode::Unsupported,
        message,
        parent
    );
}

std::unique_ptr<IViewer> ViewerRegistry::createErrorViewer(QWidget* parent) const {
    return std::make_unique<StatusViewer>(
        QStringLiteral("error"),
        QStringLiteral("Error"),
        QStringList{},
        StatusViewer::Mode::Error,
        QString{},
        parent
    );
}

QStringList ViewerRegistry::allSupportedExtensions() const {
    QStringList result;
    for (const auto& entry : m_entries) {
        for (const QString& ext : entry.extensions) {
            if (!result.contains(ext)) {
                result.append(ext);
            }
        }
    }
    return result;
}

QString ViewerRegistry::fileDialogFilter() const {
    QStringList allPatterns;
    for (const QString& ext : allSupportedExtensions()) {
        allPatterns.append(QStringLiteral("*.%1").arg(ext));
    }

    QStringList filters;
    filters.append(QObject::tr("All Supported Files (%1)").arg(allPatterns.join(' ')));

    for (const auto& entry : m_entries) {
        QStringList patterns;
        for (const QString& ext : entry.extensions) {
            patterns.append(QStringLiteral("*.%1").arg(ext));
        }
        filters.append(QStringLiteral("%1 (%2)").arg(entry.displayName, patterns.join(' ')));
    }

    filters.append(QObject::tr("All Files (*.*)"));
    return filters.join(QStringLiteral(";;"));
}

} // namespace QuickView
