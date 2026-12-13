#pragma once
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <QUrl>

// One asynchronous request per window. FileManager1 acknowledges admission,
// not completion of the Finder model's directory load or selection.
class PlanuxFinder final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool pending READ pending NOTIFY changed)
    Q_PROPERTY(QString notice READ notice NOTIFY changed)
public:
    explicit PlanuxFinder(QObject *parent = nullptr) : QObject(parent) {}
    bool pending() const { return pending_; }
    QString notice() const { return notice_; }

    // Only raw, absolute Linux paths are accepted. Never route file operations
    // through a desktop URL handler, even when the session bus is unavailable.
    Q_INVOKABLE void reveal(const QString &path) { request(path, false); }
    Q_INVOKABLE void openFolder(const QString &path) { request(path, true); }
    Q_INVOKABLE void dismiss() { notice_.clear(); emit changed(); }
signals:
    void changed();
    void finished(bool accepted, bool folderOnly);
private:
    void request(const QString &path, bool openFolder) {
        if (pending_) return;
        if (!path.startsWith('/') || path.contains(QChar::Null)) {
            finish(false, false, tr("无法定位，请使用绝对路径"));
            return;
        }
        pending_ = true;
        notice_.clear();
        emit changed();
        const auto target = QDir::cleanPath(path);
        send(target, openFolder || target == "/");
    }
    bool pending_ = false;
    QString notice_;

    void finish(bool accepted, bool folderOnly, const QString &message) {
        pending_ = false;
        notice_ = message;
        emit changed();
        emit finished(accepted, folderOnly);
    }

    void send(const QString &path, bool folder, const QString &firstError = {}) {
        // Plaos owns this name even when another program owns FileManager1.
        auto request = QDBusMessage::createMethodCall("org.macoslinux.Finder",
            "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1",
            folder ? "ShowFolders" : "ShowItems");
        request.setAutoStartService(false);
        request << QStringList{QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded)} << QString();
        auto *watcher = new QDBusPendingCallWatcher(
            QDBusConnection::sessionBus().asyncCall(request, 3000), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this,
                [this, watcher, path, folder, firstError] {
            const auto error = watcher->error();
            watcher->deleteLater();
            if (!error.isValid()) {
                finish(true, folder, firstError.isEmpty() ? QString()
                    : tr("未能选中项目，已请求访达打开父目录"));
                return;
            }
            const QString detail = error.message().isEmpty() ? error.name() : error.message();
            if (!folder) {
                send(QFileInfo(path).absolutePath(), true, detail);
                return;
            }
            const QString reason = firstError.isEmpty() || firstError == detail
                ? detail : firstError + " / " + detail;
            finish(false, false, tr("访达定位失败（%1）").arg(reason));
        });
    }
};
