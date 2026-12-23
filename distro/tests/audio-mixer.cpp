#include "audio_mixer.h"
#include <QDir>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QTest>

#define CHECK(expr) do { if (!(expr)) qFatal("Failed at line %d: %s", __LINE__, #expr); } while (0)
#define WAIT(expr) CHECK(QTest::qWaitFor([&] { return (expr); }, 5000))

static QQuickItem *item(QQuickItem *parent, const QString &name)
{
    if (parent->objectName() == name) return parent;
    for (auto *child : parent->childItems())
        if (auto *found = item(child, name)) return found;
    return nullptr;
}

static QByteArray pactl(const QStringList &args)
{
    QProcess command;
    command.start("pactl", args);
    CHECK(command.waitForFinished(3000) && command.exitCode() == 0);
    return command.readAllStandardOutput().trimmed();
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    CHECK(qgetenv("PULSE_SERVER") == "unix:" + QDir::currentPath().toUtf8() + "/native");
    qmlRegisterType<AudioMixer>("Planux.Audio", 1, 0, "AudioMixer");
    QQuickView view;
    view.engine()->addImportPath(QDir::currentPath());
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(430, 580);
    view.setSource(QUrl::fromLocalFile(QDir::current().filePath("AudioMixerPane.qml")));
    CHECK(view.status() == QQuickView::Ready);
    view.show();
    auto *root = view.rootObject();
    auto *mixer = root->findChild<AudioMixer *>();
    CHECK(mixer);
    WAIT(mixer->ready());
    CHECK(mixer->inputs().size() == 2 && mixer->applications().isEmpty());
    CHECK(!item(root, "inputDevice-test_out.monitor"));
    auto click = [&](const QString &name, double fraction = 0.5) {
        WAIT(item(root, name) && item(root, name)->isVisible() && item(root, name)->isEnabled()
             && item(root, name)->width() > 0);
        auto *control = item(root, name);
        auto point = control->mapToScene({control->width() * fraction, control->height() / 2});
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, point.toPoint());
    };
    click("inputDevice-usb_mic");
    WAIT(mixer->defaultInput() == "usb_mic");
    CHECK(pactl({"get-default-source"}) == "usb_mic");
    const auto module = pactl({"load-module", "module-null-source", "source_name=hotplug"});
    WAIT(mixer->inputs().size() == 3);
    const auto key = mixer->inputs().last().toMap().value("key").toString();
    pactl({"unload-module", QString::fromLatin1(module)});
    WAIT(mixer->inputs().size() == 2);
    mixer->selectInput(key);
    CHECK(pactl({"get-default-source"}) == "usb_mic");
    qInfo("Default microphone selection, hotplug, stale input and monitor exclusion passed");

    QProcess first, second, other;
    auto play = [](QProcess &p, const QString &name) {
        p.start("pacat", {"-n", name, "--property=application.id=" + name, "/dev/zero"});
        CHECK(p.waitForStarted());
    };
    play(first, "Player");
    play(second, "Player");
    play(other, "Browser");
    auto level = [&] { return mixer->levels().value("id:Player").toMap(); };
    WAIT(mixer->applications().size() == 2 && level().value("count").toInt() == 2);
    click("appVolume-id:Player", 0.35);
    WAIT(level().value("volume").toInt() >= 33 && level().value("volume").toInt() <= 37);
    click("appMute-id:Player");
    WAIT(level().value("muted").toBool());
    const auto list = QJsonDocument::fromJson(pactl({"--format=json", "list", "sink-inputs"})).array();
    CHECK(list.size() == 3);
    for (const auto &entry : list) {
        const auto stream = entry.toObject();
        const bool player = stream["properties"].toObject()["application.id"].toString() == "Player";
        CHECK(stream["mute"].toBool() == player);
        const auto value = stream["volume"].toObject()["front-left"].toObject()["value"].toInt();
        CHECK(player ? value > 21000 && value < 25000 : value == 65536);
    }
    click("appMute-id:Player");
    WAIT(!level().value("muted").toBool());
    for (const auto &entry : list) {
        const auto stream = entry.toObject();
        if (stream["properties"].toObject()["application.id"].toString() != "Browser") continue;
        pactl({"set-sink-input-volume", QString::number(stream["index"].toInt()), "61%"});
    }
    WAIT(mixer->levels().value("id:Browser").toMap().value("volume").toInt() == 61);
    CHECK(level().value("volume").toInt() <= 37);
    mixer->setVolume("id:Player", 0);
    WAIT(level().value("volume").toInt() == 0 && mixer->applications().size() == 2);
    mixer->setVolume("id:Player", 145);
    WAIT(level().value("volume").toInt() == 100);
    qInfo("Playback grouping, slider, mute, zero recovery and app isolation passed");
    for (auto *p : {&first, &second, &other}) {
        p->terminate();
        CHECK(p->waitForFinished(3000));
    }
    WAIT(mixer->applications().isEmpty());
    mixer->setVolume("id:Player", 80);
    root->setVisible(false);
    WAIT(!mixer->active() && !mixer->ready());
    root->setVisible(true);
    WAIT(mixer->ready() && mixer->inputs().size() == 2);
    pactl({"exit"});
    WAIT(!mixer->ready() && mixer->inputs().isEmpty() && !mixer->error().isEmpty());
    qInfo("Stream removal, page re-entry and server disconnect passed");
}
