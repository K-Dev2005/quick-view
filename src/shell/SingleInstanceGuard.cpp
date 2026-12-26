#include "shell/SingleInstanceGuard.h"

#include <QByteArray>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>

namespace QuickView::Shell {

SingleInstanceGuard::SingleInstanceGuard(const QString& serverName, QObject* parent)
    : QObject(parent)
    , m_serverName(serverName) {}

SingleInstanceGuard::~SingleInstanceGuard() {
    if (m_server) {
        m_server->close();
    }
}

QString SingleInstanceGuard::defaultServerName() {
    QString user = qEnvironmentVariable("USERNAME");
    if (user.isEmpty()) {
        user = qEnvironmentVariable("USER");
    }
    if (user.isEmpty()) {
        user = QStringLiteral("default");
    }
    QString safe;
    safe.reserve(user.size());
    for (QChar ch : user) {
        if (ch.isLetterOrNumber() || ch == '_' || ch == '-') {
            safe.append(ch);
        }
    }
    if (safe.isEmpty()) {
        safe = QStringLiteral("user");
    }
    return QStringLiteral("QuickGlance_SingleInstance_%1").arg(safe);
}

bool SingleInstanceGuard::tryStartPrimary(const QString& fileToOpen) {
    if (forwardToExisting(fileToOpen)) {
        m_isPrimary = false;
        return false;
    }

    QLocalServer::removeServer(m_serverName);

    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_server, &QLocalServer::newConnection, this, &SingleInstanceGuard::onNewConnection);

    if (!m_server->listen(m_serverName)) {
        if (forwardToExisting(fileToOpen)) {
            m_isPrimary = false;
            return false;
        }
        return false;
    }

    m_isPrimary = true;
    return true;
}

bool SingleInstanceGuard::forwardToExisting(const QString& fileToOpen) const {
    QLocalSocket socket;
    // Open ReadWrite so Windows named-pipe flushing + ACK handshake work reliably.
    socket.connectToServer(m_serverName, QIODevice::ReadWrite);
    if (!socket.waitForConnected(250)) {
        return false;
    }

    QJsonObject payload;
    if (!fileToOpen.isEmpty()) {
        payload.insert(QStringLiteral("cmd"), QStringLiteral("open"));
        payload.insert(QStringLiteral("path"), QDir::fromNativeSeparators(fileToOpen));
    } else {
        payload.insert(QStringLiteral("cmd"), QStringLiteral("activate"));
    }

    const QByteArray bytes = QJsonDocument(payload).toJson(QJsonDocument::Compact) + '\n';
    socket.write(bytes);
    socket.flush();

    // Wait for the primary instance's ACK so we never drop the command on process exit.
    socket.waitForReadyRead(1000);
    socket.disconnectFromServer();
    return true;
}

void SingleInstanceGuard::onNewConnection() {
    while (m_server && m_server->hasPendingConnections()) {
        QLocalSocket* client = m_server->nextPendingConnection();
        if (!client) {
            continue;
        }

        auto pendingBuf = std::make_shared<QByteArray>();
        auto drain = [this, client, pendingBuf]() {
            pendingBuf->append(client->readAll());
            bool processed = false;
            while (true) {
                const int nl = pendingBuf->indexOf('\n');
                if (nl < 0) {
                    break;
                }
                const QByteArray line = pendingBuf->left(nl).trimmed();
                pendingBuf->remove(0, nl + 1);
                if (line.isEmpty()) {
                    continue;
                }
                const QJsonDocument doc = QJsonDocument::fromJson(line);
                if (!doc.isObject()) {
                    continue;
                }
                const QJsonObject obj = doc.object();
                const QString cmd = obj.value(QStringLiteral("cmd")).toString();
                if (cmd == QLatin1String("open")) {
                    const QString path = obj.value(QStringLiteral("path")).toString();
                    if (!path.isEmpty()) {
                        emit openFileRequested(path);
                    } else {
                        emit activateRequested();
                    }
                    processed = true;
                } else if (cmd == QLatin1String("activate")) {
                    emit activateRequested();
                    processed = true;
                }
            }
            if (processed && client->state() == QLocalSocket::ConnectedState) {
                client->write("OK\n");
                client->flush();
            }
        };

        connect(client, &QLocalSocket::readyRead, this, drain);
        connect(client, &QLocalSocket::disconnected, this, [drain, client]() {
            drain();
            client->deleteLater();
        });
        drain();
    }
}

} // namespace QuickView::Shell
