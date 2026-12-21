#include "PlanuxStorage.h"
#include "VolumePolicy.h"
#include <QCoreApplication>
#include <QDebug>
#include <QTimer>

#define CHECK(c) do { if (!(c)) qFatal("Storage check failed at %d: %s", __LINE__, #c); } while (0)

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    using namespace PlanuxStorage;
    CHECK(systemPartition("0x27", ""));
    CHECK(systemPartition("C12A7328-F81F-11D2-BA4B-00A0C93EC93B", ""));
    CHECK(systemPartition("", "/boot/efi"));
    CHECK(!systemPartition("", "/run/media/demo/data"));
    CHECK(!linuxRoot("0x07"));
    CHECK(kind("usb",{"flash_sd"},true,true,0) == "存储卡");
    CHECK(kind("ata",{},false,false,5400) == "内置机械硬盘");
    QVariantMap row{{"external",true},{"fileSystem","exfat"},{"hintAuto",true}};
    CHECK(eligible(row));
    row["system"] = true;
    CHECK(!eligible(row));
    row["system"] = false;
    row["hintAuto"] = false;
    CHECK(!eligible(row));
    StorageVolumes a, b;
    CHECK(!a.autoMount());
    a.setAutoMount(true);
    CHECK(b.autoMount());
    int phase = 0;
    QString original;
    QObject::connect(&b, &StorageVolumes::openRequested, &app, []{ qFatal("Wrong window"); });
    QObject::connect(&a, &StorageVolumes::openRequested, &app, [&](const QString &path) {
        CHECK(phase == 1 && path == "/run/media/demo/test");
        ++phase;
        QTimer::singleShot(0,&app,[&]{ a.ejectVolume(original); });
    });
    QObject::connect(&a, &StorageVolumes::changed, &app, [&] {
        CHECK(a.volumes() == b.volumes());
        if (!a.available() || !a.busyVolume().isEmpty()) return;
        if (phase == 0) {
            CHECK(a.volumes().size() == 1);
            const auto volume = a.volumes().first().toMap();
            original = volume["id"].toString();
            CHECK(!original.isEmpty() && volume["external"].toBool());
            ++phase;
            QTimer::singleShot(0,&app,[&]{ a.openVolume(original); });
        } else if (phase == 2 && !a.errorMessage().isEmpty()) {
            CHECK(a.errorMessage().contains("正在使用"));
            CHECK(b.errorMessage().isEmpty());
            ++phase;
            QTimer::singleShot(0,&app,[&]{ a.dismissError(); a.ejectVolume(original); });
        } else if (phase == 3 && a.volumes().isEmpty()) {
            ++phase;
        } else if (phase == 4 && !a.volumes().isEmpty()) {
            const auto volume = a.volumes().first().toMap();
            CHECK(volume["id"].toString() != original);
            if (!volume["mounted"].toBool()) return;
            ++phase;
            QTimer::singleShot(0,&app,[&] {
                a.openVolume(original);
                CHECK(a.errorMessage().contains("断开"));
                app.exit(0);
            });
        }
    });
    QTimer::singleShot(7000, &app, [&]{ qFatal("Storage timeout in phase %d", phase); });
    return app.exec();
}
