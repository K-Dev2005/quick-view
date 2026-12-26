#pragma once

#include <QObject>
#include <QString>
#include <memory>

class QLocalServer;

namespace QuickView::Shell {

class SingleInstanceGuard final : public QObject {
    Q_OBJECT

public:
    explicit SingleInstanceGuard(const QString& serverName = defaultServerName(), QObject* parent = nullptr);
    ~SingleInstanceGuard() override;

    // Returns true if this process became the primary instance.
    // Returns false if another instance is already running (and forwards command to it).
    bool tryStartPrimary(const QString& fileToOpen = {});

    [[nodiscard]] bool isPrimary() const { return m_isPrimary; }
    [[nodiscard]] QString serverName() const { return m_serverName; }
    [[nodiscard]] static QString defaultServerName();

signals:
    void openFileRequested(const QString& filePath);
    void activateRequested();

private slots:
    void onNewConnection();

private:
    bool forwardToExisting(const QString& fileToOpen) const;

    QString m_serverName;
    bool m_isPrimary = false;
    QLocalServer* m_server = nullptr;
};

} // namespace QuickView::Shell
