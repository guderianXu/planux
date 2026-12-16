#include "PlanuxAppMenu.h"
#include "PlanuxFileDialogs.h"
#include "PlanuxFinder.h"
#include "player.h"
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <clocale>

int main(int argc, char **argv) {
    PlanuxFileDialogs::configure();
    QGuiApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C");
    app.setOrganizationName("Planux");
    app.setApplicationName("planux-player");
    app.setApplicationDisplayName("视频播放器");
    app.setDesktopFileName("planux-player");
    app.setWindowIcon(QIcon(":/planux-player.svg"));
    qmlRegisterType<Player>("Planux.Video", 1, 0, "VideoSurface");
    PlanuxFinder finder;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("planuxFinder", &finder);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty()) return 1;
    Planux::attachAppMenu(engine.rootObjects().first());
    auto *player = engine.rootObjects().first()->findChild<Player *>();
    if (!player) return 1;
    QList<QUrl> urls;
    for (const auto &argument : app.arguments().mid(1))
        urls << QUrl::fromLocalFile(QFileInfo(argument).absoluteFilePath());
    if (!urls.isEmpty()) player->open(urls, false);
    return app.exec();
}
