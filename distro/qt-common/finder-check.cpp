#include "PlanuxFinder.h"
#include <QCoreApplication>
#include <QDBusContext>
#include <QEventLoop>
#include <QTimer>

class FakeFinder final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.FileManager1")
public:
    QStringList calls;
    bool rejectItem = false, rejectFolder = false, timeout = false;
public slots:
    void ShowItems(const QStringList &uris, const QString &) {
        calls << "item " + uris.value(0);
        if (timeout) setDelayedReply(true);
        else if (rejectItem) sendErrorReply(QDBusError::Failed, "item rejected");
    }
    void ShowFolders(const QStringList &uris, const QString &) {
        calls << "folder " + uris.value(0);
        if (rejectFolder) sendErrorReply(QDBusError::Failed, "folder rejected");
    }
};

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    PlanuxFinder finder;
    if (argc == 2) {
        // Explicit manual probe of the real Finder; no mock service is registered.
        QObject::connect(&finder, &PlanuxFinder::finished, &app, [&](bool ok, bool folder) {
            qInfo() << "accepted" << ok << "folder only" << folder << finder.notice();
            app.exit(ok && !folder ? 0 : 1);
        });
        QTimer::singleShot(0, &app, [&] { finder.reveal(app.arguments().at(1)); });
        QTimer::singleShot(8000, &app, [&] { app.exit(2); });
        return app.exec();
    }
    FakeFinder service;
    auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, "mock-finder");
    if (!bus.registerObject("/org/freedesktop/FileManager1", &service, QDBusConnection::ExportAllSlots)
        || !bus.registerService("org.macoslinux.Finder")) return 2;
    bool accepted = false, folder = false;
    int replies = 0;
    QEventLoop loop;
    QObject::connect(&finder, &PlanuxFinder::finished, &loop, [&](bool ok, bool only) {
        accepted = ok; folder = only; ++replies; loop.quit();
    });
    auto run = [&](QString path, bool openFolder = false) {
        replies = 0;
        service.calls.clear();
        if (openFolder) finder.openFolder(path);
        else finder.reveal(path);
        if (finder.pending()) {
            finder.reveal("/must-not-open");
            loop.exec();
        }
        if (replies != 1 || finder.pending()) qFatal("wrong completion count");
    };
    const QString path = "/tmp/A B/中文 %20#?.txt";
    const QString item = "item file:///tmp/A%20B/%E4%B8%AD%E6%96%87%20%2520%23%3F.txt";
    const QString parent = "folder file:///tmp/A%20B";
    run("/tmp/A B/中文 %20#?", true);
    if (!accepted || !folder || service.calls != QStringList{"folder file:///tmp/A%20B/%E4%B8%AD%E6%96%87%20%2520%23%3F"}) return 10;
    service.rejectFolder = true;
    run("/tmp/A B", true);
    if (accepted || finder.notice().isEmpty() || service.calls != QStringList{parent}) return 11;
    service.rejectFolder = false;
    run(path);
    if (!accepted || folder || service.calls != QStringList{item}) return 3;
    service.rejectItem = true;
    run(path);
    if (!accepted || !folder || service.calls != QStringList{item,parent}) return 4;
    service.rejectFolder = true;
    run(path);
    if (accepted || !finder.notice().contains("folder rejected") || service.calls != QStringList{item,parent}) return 5;
    service.rejectFolder = false;
    service.timeout = true;
    run(path);
    if (!accepted || !folder || service.calls != QStringList{item,parent}) return 6;
    run("relative/path");
    if (accepted || !service.calls.isEmpty()) return 7;
    run("/");
    if (!accepted || !folder || service.calls != QStringList{"folder file:///"}) return 8;
    bus.unregisterService("org.macoslinux.Finder");
    run(path);
    if (accepted || finder.notice().isEmpty() || !service.calls.isEmpty()) return 9;
    qInfo() << "Finder checks passed";
}
#include "finder-check.moc"
