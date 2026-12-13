#include "sway_window_backend.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>
#include <QtEndian>

namespace {
constexpr quint32 Command = 0, Subscribe = 2, Tree = 4;
constexpr quint32 Event = 1u << 31;
constexpr int Header = 14;
constexpr quint32 MaxPayload = 16 * 1024 * 1024;

QString desktopId(QString appId) {
    // Match the .desktop entries installed by Planux, including the alternate
    // Wayland IDs used by the browser profile and the Tauri application.
    if (appId == "firefox-default" || appId == "firefox-esr") appId = "firefox";
    if (appId == "io.github.clash-verge-rev.clash-verge-rev" || appId == "clash-verge-rev")
        appId = "clash-verge";
    if (!appId.isEmpty() && !appId.endsWith(".desktop")) appId += ".desktop";
    return appId;
}
}

SwayWindowBackend::SwayWindowBackend(QObject *parent) : QObject(parent) {
    retry.setSingleShot(true);
    deadline.setSingleShot(true);
    coalesce.setSingleShot(true);
    socket.setReadBufferSize(MaxPayload + Header);
    connect(&retry, &QTimer::timeout, this, &SwayWindowBackend::refresh);
    connect(&deadline, &QTimer::timeout, this, &SwayWindowBackend::reset);
    connect(&coalesce, &QTimer::timeout, this, &SwayWindowBackend::refresh);
    connect(&socket, &QLocalSocket::connected, this, [this] {
        send(Subscribe, R"(["window","workspace","output"])");
    });
    connect(&socket, &QLocalSocket::readyRead, this, &SwayWindowBackend::receive);
    connect(&socket, &QLocalSocket::disconnected, this, &SwayWindowBackend::reset);
    connect(&socket, &QLocalSocket::errorOccurred, this, &SwayWindowBackend::reset);
}

SwayWindowBackend::~SwayWindowBackend() {
    socket.disconnect(this);
}

void SwayWindowBackend::reset() {
    if (retry.isActive()) return;
    retry.start(1500);
    deadline.stop();
    coalesce.stop();
    subscribed = fetching = dirty = published = false;
    buffer.clear();
    windows.clear();
    builtins.clear();
    active = 0;
    socket.abort();
    if (commands) emit actionFailed(QStringLiteral("窗口管理器连接中断，操作未确认"));
    commands = 0;
    emit unavailable(QStringLiteral("正在重新连接 Sway 窗口管理器"));
}

bool SwayWindowBackend::send(quint32 type, const QByteArray &payload) {
    // i3 IPC has a six-byte magic followed by two native-endian uint32s.
    QByteArray frame("i3-ipc");
    const quint32 size = payload.size();
    frame.append(reinterpret_cast<const char *>(&size), sizeof(size));
    frame.append(reinterpret_cast<const char *>(&type), sizeof(type));
    frame.append(payload);
    if (socket.write(frame) != frame.size()) {
        reset();
        return false;
    }
    if (!deadline.isActive()) deadline.start(5000);
    return true;
}

void SwayWindowBackend::refresh() {
    if (retry.isActive()) return;
    if (socket.state() == QLocalSocket::UnconnectedState) {
        deadline.start(5000);
        socket.connectToServer(qEnvironmentVariable("SWAYSOCK"));
    } else if (subscribed) {
        if (fetching) { dirty = true; return; }
        coalesce.stop();
        dirty = false;
        fetching = true;
        send(Tree);
    }
}

void SwayWindowBackend::scheduleRefresh() {
    dirty = true;
    if (!fetching && !coalesce.isActive()) coalesce.start(16);
}

void SwayWindowBackend::receive() {
    buffer += socket.readAll();
    while (buffer.size() >= Header) {
        const auto size = qFromUnaligned<quint32>(buffer.constData() + 6);
        const auto type = qFromUnaligned<quint32>(buffer.constData() + 10);
        if (!buffer.startsWith("i3-ipc") || size > MaxPayload) return reset();
        if (buffer.size() < Header + size) return;
        const auto payload = buffer.mid(Header, size);
        buffer.remove(0, Header + size);
        if (type & Event) {
            scheduleRefresh();
            continue;
        }
        const auto doc = QJsonDocument::fromJson(payload);
        if (type == Subscribe && !subscribed && doc.object()["success"].toBool()) {
            subscribed = true;
            refresh();
        } else if (type == Tree && fetching && doc.object()["type"] == "root") {
            fetching = false;
            publish(doc.object());
            if (dirty) scheduleRefresh();
        } else if (type == Command && commands > 0 && !doc.array().isEmpty()) {
            --commands;
            for (const auto &reply : doc.array()) {
                if (!reply.toObject()["success"].toBool()) {
                    emit actionFailed(QStringLiteral("窗口操作失败，窗口可能已关闭"));
                    break;
                }
            }
            scheduleRefresh();
        } else {
            return reset();
        }
        if (!fetching && !commands) deadline.stop();
    }
}

void SwayWindowBackend::publish(const QJsonObject &tree) {
    QHash<qulonglong, QVariantMap> next;
    builtins.clear();
    QVariantList records;
    qulonglong focused = 0;
    auto visit = [&](auto &&self, const QJsonObject &node, bool hidden) -> void {
        // A view on a different workspace is not minimized. Shown scratchpad
        // views also retain their scratchpad membership in Sway.
        if (node["type"] == "workspace") hidden = node["name"] == "__i3_scratch";
        const auto id = node["id"].toInteger();
        const auto pid = node["pid"].toInteger();
        if (id > 0 && pid == QCoreApplication::applicationPid()) {
            // Built-ins already have their own Dock model. Never turn Shell
            // surfaces into external apps or guess between duplicate titles.
            const auto title = node["name"].toString();
            if (!title.isEmpty() && title != "MacOS Desktop")
                builtins.insert(title, builtins.contains(title) ? 0 : id);
        } else if (id > 0 && pid > 0
            && (node["type"] == "con" || node["type"] == "floating_con")) {
            const QString app = node["app_id"].toString();
            const auto old = windows.value(id);
            const bool same = old["pid"].toLongLong() == pid && old["appId"] == app;
            const bool current = !hidden && node["focused"].toBool();
            if (current) focused = id;
            const auto token = same ? old["token"].toString() : QUuid::createUuid().toString();
            auto mru = same ? old["mru"].toULongLong() : 0;
            if (current && (!same || !old["active"].toBool())) mru = ++sequence;
            QVariantMap row{
                {"window", id}, {"token", token}, {"pid", pid}, {"clientPid", pid},
                {"appId", app}, {"wmClass", app}, {"desktopId", desktopId(app)},
                {"title", node["name"].toString()}, {"active", current}, {"mru", mru},
                {"mapped", true}, {"managedToplevel", true}, {"role", "toplevel"},
                {"minimized", hidden}, {"canClose", true}, {"canMinimize", true},
                {"fullscreen", node["fullscreen_mode"].toInt() != 0}
            };
            next.insert(id, row);
            records.append(row);
        }
        for (const auto key : {"nodes", "floating_nodes"})
            for (const auto &child : node[key].toArray()) self(self, child.toObject(), hidden);
    };
    visit(visit, tree, false);
    if (published && next == windows && focused == active) return;
    published = true;
    windows.swap(next);
    active = focused;
    emit snapshot(records, active);
}

QVariantMap SwayWindowBackend::recordFor(const QVariantMap &record) const {
    const auto live = windows.value(record["window"].toULongLong());
    return !live.isEmpty() && live["token"] == record["token"] ? live : QVariantMap{};
}

bool SwayWindowBackend::request(qulonglong id, Action action) {
    if (!subscribed || !windows.contains(id) || commands >= 128) {
        emit actionFailed(QStringLiteral("窗口已失效或窗口管理器忙"));
        return false;
    }
    // Focus also reveals exactly this hidden scratchpad view. "scratchpad show"
    // is a toggle and could hide it again on a repeated click.
    QByteArray command = "[con_id=" + QByteArray::number(id) + "] ";
    switch (action) {
    case Action::Focus: command += "focus"; break;
    case Action::Minimize: command += "move scratchpad"; break;
    case Action::Close: command += "kill"; break; // Sway sends xdg_toplevel.close
    }
    ++commands;
    return send(Command, command);
}

bool SwayWindowBackend::focusBuiltin(const QString &title) {
    const auto id = builtins.value(title);
    if (!subscribed || !id || commands >= 128) return false;
    ++commands;
    return send(Command, "[con_id=" + QByteArray::number(id) + "] focus");
}

bool SwayWindowBackend::closeWindows(const QVariantList &records) {
    if (records.isEmpty() || records.size() + commands > 128) return false;
    for (const auto &row : records)
        if (recordFor(row.toMap()).isEmpty()) {
            emit actionFailed(QStringLiteral("窗口记录已失效"));
            return false;
        }
    for (const auto &row : records)
        if (!request(row.toMap()["window"].toULongLong(), Action::Close)) return false;
    return true;
}
