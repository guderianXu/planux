#include "../Controller.h"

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
            stats["count"] = sessions.size();
            if (obj["memory"].toInteger() > 0)
                stats["memory"] = obj["memory"].toInteger();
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
