#pragma once

#include <QHash>
#include <QLocalSocket>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class QJsonObject;

// GUI-thread adapter for the Planux Sway session. No synchronous process or
// socket waits. Only tree snapshots, never command replies, change Dock state.
class SwayWindowBackend final : public QObject {
    Q_OBJECT
public:
    enum class Action { Focus, Minimize, Close };

    explicit SwayWindowBackend(QObject *parent);
    ~SwayWindowBackend() override;
    // Begin listening, or coalesce an explicit refresh with pending events.
    void refresh();
    // Reject obsolete records before dispatch. True means queued, not applied.
    bool request(qulonglong id, Action action);
    bool closeWindows(const QVariantList &records);
    // Only the Shell's own uniquely titled windows may use this shortcut.
    bool focusBuiltin(const QString &title);
    // Retrieve the live version of a record retained by an open Dock menu.
    QVariantMap recordFor(const QVariantMap &record) const;

signals:
    void snapshot(const QVariantList &records, qulonglong active);
    void unavailable(const QString &reason);
    void actionFailed(const QString &reason);

private:
    void reset();
    void receive();
    bool send(quint32 type, const QByteArray &payload = {});
    void publish(const QJsonObject &tree);
    void scheduleRefresh();

    QLocalSocket socket;
    QTimer retry, deadline, coalesce;
    QByteArray buffer;
    bool subscribed = false;
    bool published = false;
    bool fetching = false;
    bool dirty = false;
    int commands = 0;
    quint64 sequence = 0;
    qulonglong active = 0;
    QHash<qulonglong, QVariantMap> windows;
    QHash<QString, qulonglong> builtins;
};
