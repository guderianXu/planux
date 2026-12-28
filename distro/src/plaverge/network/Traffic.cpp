#include "../Controller.h"

#ifdef Q_OS_LINUX
#undef signals
#include <gio/gio.h>
#endif

void Controller::watchMotionPreference() {
#ifdef Q_OS_LINUX
    // Match the session preference used by Plaos, including its local fallback.
    auto *source = g_settings_schema_source_get_default();
    auto *schema = source ? g_settings_schema_source_lookup(source, "org.gnome.desktop.interface", true) : nullptr;
    if (schema && g_settings_schema_has_key(schema, "enable-animations")) {
        auto *settings = g_settings_new_full(schema, nullptr, nullptr);
        auto update = +[](GSettings *settings, const gchar *, gpointer data) {
            auto *self = static_cast<Controller *>(data);
            self->sessionReducedMotion = !g_settings_get_boolean(settings, "enable-animations");
            emit self->motionChanged();
        };
        const auto handler = g_signal_connect(settings, "changed::enable-animations", G_CALLBACK(update), this);
        connect(this, &QObject::destroyed, [settings, handler] {
            g_signal_handler_disconnect(settings, handler);
            g_object_unref(settings);
        });
        update(settings, nullptr, this);
    } else {
        sessionReducedMotion = QSettings("Plaos", "DesktopDock").value("reduceMotion", false).toBool();
    }
    if (schema) g_settings_schema_unref(schema);
#endif
}

void Controller::measure() {
    if (!windowVisible || sample || !running())
        return;
    QNetworkRequest req(QUrl(endpoint + "connections"));
    req.setRawHeader("Authorization", "Bearer " + secret.toUtf8());
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(2500);
    auto *r = net.get(req);
    sample = r;
    connect(r, &QNetworkReply::finished, this, [this, r] {
        r->deleteLater();
        if (sample != r)
            return;
        sample = nullptr;
        const auto obj = QJsonDocument::fromJson(r->readAll()).object();
        auto up = obj["uploadTotal"].toInteger(-1), down = obj["downloadTotal"].toInteger(-1);
        stats.clear();
        sessions = {};
        stats["uptime"] = uptime.elapsed() / 1000;
        if (!r->error() && up >= 0 && down >= 0) {
            sessions = obj["connections"].toArray();
            stats["sampleInterval"] = meter.interval();
            stats["count"] = sessions.size();

            const auto ms = elapsed.isValid() ? elapsed.elapsed() : 0;
            if (lastUp >= 0 && ms > 0 && up >= lastUp && down >= lastDown) {
                stats["up"] = (up - lastUp) * 1000.0 / ms;
                stats["down"] = (down - lastDown) * 1000.0 / ms;
            }
            lastUp = up;
            lastDown = down;
            elapsed.start();
        } else
            lastUp = -1;
        auto memory = obj["memory"].toInteger();
#ifdef Q_OS_LINUX
        // Some cores omit memory or report zero in /connections.
        if (memory <= 0 && core.processId() > 0) {
            QFile statusFile(QStringLiteral("/proc/%1/status").arg(core.processId()));
            if (statusFile.open(QIODevice::ReadOnly)) {
                for (const auto &line : statusFile.readAll().split('\n')) {
                    if (line.startsWith("VmRSS:")) {
                        memory = line.simplified().split(' ').value(1).toLongLong() * 1024;
                        stats["rss"] = true;
                        break;
                    }
                }
            }
        }
#endif
        if (memory > 0)
            stats["memory"] = memory;
        emit statsChanged();
    });
}

void Controller::setWindowVisible(bool visible) {
    if (windowVisible == visible)
        return;
    windowVisible = visible;
    if (!visible) {
        meter.stop();
        lastUp = -1;
        if (auto *r = sample.data()) {
            sample = nullptr;
            r->abort();
        }
        cancelProbe();
        sessions = {};
        stats.clear();
        emit statsChanged();
    } else if (running()) {
        meter.start(lite ? 5000 : 1000);
        measure();
    }
}
