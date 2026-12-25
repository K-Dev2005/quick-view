#pragma once

#include "viewers/IViewer.h"

#include <QString>
#include <QStringList>

class QLabel;
class QPushButton;

namespace QuickView {

class StatusViewer final : public IViewer {
    Q_OBJECT

public:
    enum class Mode {
        Planned,
        Unsupported,
        Error
    };

    explicit StatusViewer(
        QString id,
        QString name,
        QStringList extensions,
        Mode mode,
        QString detailMessage,
        QWidget* parent = nullptr
    );
    ~StatusViewer() override = default;

    [[nodiscard]] QString viewerId() const override { return m_id; }
    [[nodiscard]] QString displayName() const override { return m_displayName; }
    [[nodiscard]] QStringList supportedExtensions() const override { return m_extensions; }

    [[nodiscard]] LoadResult openFile(const QString& filePath) override;
    void closeFile() override;
    [[nodiscard]] QString currentFilePath() const override { return m_currentFilePath; }

    void showMessage(const QString& title, const QString& message, const QString& filePath = {});

private:
    static QString formatFileSize(qint64 bytes);

    QString m_id;
    QString m_displayName;
    QStringList m_extensions;
    Mode m_mode;
    QString m_detailMessage;
    QString m_currentFilePath;

    QLabel* m_badgeLabel = nullptr;
    QLabel* m_titleLabel = nullptr;
    QLabel* m_messageLabel = nullptr;
    QLabel* m_metaLabel = nullptr;
    QPushButton* m_revealButton = nullptr;
};

} // namespace QuickView
