#pragma once
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <sys/socket.h>
#include <unistd.h>

// Electron on native Wayland has no XID for the canonical AppMenu registrar.
// Only the compositor's foreground peer can publish its current command tree.
class PlacodeMenu final : public QObject {
public:
    explicit PlacodeMenu(QObject *parent) : QObject(parent) {
        const auto runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
        const auto display = qEnvironmentVariable("WAYLAND_DISPLAY");
        if (runtime.isEmpty() || display.isEmpty() || display.contains('/')) return;
        server.setSocketOptions(QLocalServer::UserAccessOption);
        connect(&server, &QLocalServer::newConnection, this, [this] {
            while (auto *socket = server.nextPendingConnection()) accept(socket);
        });
        server.listen(runtime + "/placode-menu-" + display);
    }

    std::function<void(const QVariantList &)> publish;
    bool active() const { return peer && revision > 0; }

    void focus(const QVariantMap &window) {
        pid = 0;
        if (!window.value("applicationMenu").toMap().isEmpty()) return;
        const auto id = window.value("appId").toString().toLower();
        if (id != "placode" && id != "placode.desktop") return;
        pid = window.value("clientPid", window.value("pid")).toLongLong();
        if (auto *socket = clients.value(pid)) socket->write("refresh\n");
    }

    void reset() {
        pid = 0;
        peer.clear();
        revision = 0;
    }

    void trigger(int id) {
        if (active()) peer->write("click " + QByteArray::number(revision) + " " + QByteArray::number(id) + "\n");
    }

private:
    void accept(QLocalSocket *socket) {
        struct ucred cred{};
        socklen_t size = sizeof(cred);
        if (getsockopt(socket->socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &cred, &size)
            || cred.uid != getuid() || cred.pid <= 0 || clients.contains(cred.pid)) {
            socket->deleteLater();
            return;
        }
        const auto key = cred.pid;
        clients.insert(key, socket);
        connect(socket, &QLocalSocket::disconnected, this, [this,socket,key] {
            clients.remove(key);
            if (peer == socket) {
                peer.clear();
                revision = 0;
                publish({});
            }
            socket->deleteLater();
        });
        constexpr int limit = 1024 * 1024;
        socket->setReadBufferSize(limit);
        connect(socket, &QLocalSocket::readyRead, this, [this,socket,key] {
            while (socket->canReadLine()) {
                const auto line = socket->readLine();
                if (pid != key) continue;
                const auto packet = QJsonDocument::fromJson(line).object();
                const auto rows = packet.value("rows").toVariant().toList();
                const auto serial = packet.value("revision").toInteger();
                if (rows.isEmpty() || rows.size() > 32 || serial <= 0) continue;
                peer = socket;
                revision = serial;
                publish(rows);
                socket->write("shown " + QByteArray::number(serial) + "\n");
            }
            if (socket->bytesAvailable() >= limit) socket->abort();
        });
        if (pid == key) socket->write("refresh\n");
    }

    QLocalServer server;
    QHash<qint64, QLocalSocket *> clients;
    QPointer<QLocalSocket> peer;
    qint64 pid = 0, revision = 0;
};
