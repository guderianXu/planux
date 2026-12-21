#define main greeter_main
#include "../main.cpp"
#undef main
#include <QJsonArray>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QMouseEvent>
#include <cassert>
#include <unistd.h>
#include <QDir>

// Drive the real screen over an isolated socket. Never start the disk worker.
static void installerScreen(QGuiApplication &app, int peer, const QString &qml, const QString &output)
{
    Installer installer;
    QQuickView view;
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.rootContext()->setContextProperty("installer", &installer);
    view.setSource(QUrl::fromLocalFile(QFileInfo(qml).dir().filePath("Installer.qml")));
    assert(view.status() == QQuickView::Ready);
    view.resize(1280, 720);
    view.show();
    GreeterPointer pointer(view);
    app.processEvents();
    auto *root = view.rootObject();
    assert(QGuiApplication::overrideCursor()->shape() == Qt::BlankCursor);
    assert(pointer.isVisible() && !pointer.isEnabled());
    QEvent leave(QEvent::Leave);
    QCoreApplication::sendEvent(&view, &leave);
    assert(!pointer.isVisible());
    QMouseEvent move(QEvent::MouseMove, QPointF(54, 60), QPointF(54, 60),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&view, &move);
    app.processEvents();
    assert(pointer.isVisible() && pointer.position() == QPointF(51, 57));
    const QImage frame = view.grabWindow();
    assert(!frame.isNull() && frame.pixelColor(58, 70) == QColor(18, 26, 39));
    if (!output.isEmpty()) assert(frame.save(output + "/install-pointer.png"));
    auto item = [&](const QString &name) {
        QList<QQuickItem *> items{root};
        while (!items.isEmpty()) {
            auto *child = items.takeLast();
            if (child->objectName() == name)
                return child;
            items.append(child->childItems());
        }
        qFatal("Missing installer item %s", qPrintable(name));
    };
    auto click = [&](const QString &name) {
        auto *button = item(name);
        assert(button->isVisible() && button->isEnabled());
        assert(QMetaObject::invokeMethod(button, "click"));
        app.processEvents();
    };
    auto capture = [&](const QString &page, const QString &suffix = QString()) {
        app.processEvents();
        assert(root->property("page").toString() == page);
        if (output.isEmpty()) return;
        const auto grab = root->grabToImage();
        QEventLoop loop;
        QObject::connect(grab.data(), &QQuickItemGrabResult::ready, &loop, &QEventLoop::quit);
        loop.exec();
        assert(grab->image().save(output + "/install-" + page + suffix + ".png"));
    };
    auto request = [&](const QString &action) {
        char data[4096];
        const auto size = recv(peer, data, sizeof(data), MSG_DONTWAIT);
        assert(size > 0);
        auto body = QJsonDocument::fromJson(QByteArray(data, size)).object();
        assert(body.value("action").toString() == action);
        return body;
    };
    auto respond = [&](QByteArray data) {
        assert(send(peer, data.constData(), data.size(), 0) == data.size());
        app.processEvents();
        app.processEvents();
    };
    capture("welcome");
    assert(item("installStartIcon")->property("status").toInt() == 1);
    assert(item("tryDesktopIcon")->property("status").toInt() == 1);
    assert(item("welcomeTextSize")->property("text").toString().isEmpty());
    click("welcomeTextSize");
    assert(root->property("largeText").toBool());
    view.resize(540, 660);
    capture("welcome", "-narrow");
    click("welcomeTextSize");
    view.resize(1280, 720);
    app.processEvents();
    click("installStart");
    request("scan");
    respond(R"({"event":"disks","disks":[]})");
    assert(!item("diskNext")->isEnabled());
    capture("disk", "-empty");
    click("diskBack");
    click("installStart");
    request("scan");
    respond(R"({"event":"disks","disks":[{"name":"sda","model":"Disk","capacity":"64 GiB","serial":"","scheme":"未识别分区表","layout":[],"blank":true,"spaces":[{"start":1,"size":65534,"text":"新建 GPT 分区表"}]}]})");
    click("select-sda");
    click("diskNext");
    assert(!item("alongside")->isEnabled() && item("custom")->isEnabled());
    click("erase");
    click("methodNext");
    assert(request("plan")["mode"] == "erase" && !item("custom")->isEnabled());
    respond(R"({"event":"review","name":"sda","mode":"erase","initialize":true,"root":"63.5 GiB","esp":"512 MiB","start":"1 MiB","token":"discard"})");
    assert(root->property("initialize").toBool());
    click("acknowledge");
    item("confirmDisk")->setProperty("text", "sda");
    click("reviewBack");
    click("methodBack");
    click("diskBack");
    click("installStart");
    request("scan");
    respond(R"({"event":"disks","disks":[
        {"name":"nvme0n1","model":"NVMe SSD","capacity":"476.94 GiB","serial":"DEMO-001","scheme":"gpt",
         "layout":[{"name":"nvme0n1p1","fs":"NTFS","size":"476.93 GiB","label":"Archive","role":"NTFS 分区","detail":"未发现系统文件，用途未确认","family":"","system":""}],"spaces":[]},
        {"name":"nvme1n1","model":"NVMe SSD","capacity":"476.94 GiB","serial":"DEMO-002","scheme":"gpt","mib":488387,
         "layout":[
           {"name":"nvme1n1p1","start":1,"mib":260,"fs":"VFAT","size":"260 MiB","label":"ESP","role":"EFI 启动分区","detail":"多系统可共用启动文件","family":"","system":"","boot":true},
           {"name":"nvme1n1p2","start":261,"mib":16,"fs":"未识别格式","size":"16 MiB","label":"","role":"Microsoft 保留分区","detail":"Windows 磁盘管理（MSR）","family":"","system":""},
           {"name":"nvme1n1p3","start":277,"mib":225280,"fs":"NTFS","size":"220.00 GiB","label":"OS","role":"Windows 系统分区","detail":"Windows 系统文件","family":"Windows","system":"Windows"},
           {"name":"nvme1n1p4","start":225557,"mib":768,"fs":"NTFS","size":"768 MiB","label":"Recovery","role":"Windows 恢复分区","detail":"系统修复（WinRE）","family":"","system":""},
           {"name":"nvme1n1p5","start":226325,"mib":93431,"fs":"EXT4","size":"91.24 GiB","label":"Ubuntu","role":"Linux 系统分区","detail":"Ubuntu 24.04 LTS  ·  根目录 /","family":"Linux","system":"Ubuntu 24.04 LTS"},
           {"name":"nvme1n1p6","start":319756,"mib":8192,"fs":"SWAP","size":"8.00 GiB","label":"","role":"Linux 交换分区","detail":"虚拟内存与休眠","family":"","system":""}],
         "spaces":[{"start":327940,"size":159744,"text":"从 320.25 GiB 开始 · 可用 156 GiB"}]}
    ]})");
    assert(!item("diskNext")->isEnabled());
    click("select-nvme0n1");
    click("diskNext");
    assert(!item("custom")->isEnabled());
    click("methodBack");
    click("select-nvme1n1");
    assert(!item("select-nvme0n1")->property("chosen").toBool());
    assert(item("select-nvme1n1")->property("chosen").toBool());
    assert(item("role-nvme1n1p3")->property("text") == "Windows 系统分区");
    assert(item("role-nvme1n1p5")->property("text") == "Linux 系统分区");
    click("togglePartitions");
    click("togglePartitions");
    capture("disk");
    assert(item("capacityMap")->isVisible());
    assert(qAbs(item("free-327940")->width() / item("capacityMap")->width() - 159744.0 / 488387) < .001);
    const auto roleSize = item("role-nvme1n1p3")->property("font").value<QFont>().pixelSize();
    click("wizardTextSize");
    assert(item("role-nvme1n1p3")->property("font").value<QFont>().pixelSize() > roleSize);
    assert(item("select-nvme1n1")->property("chosen").toBool());
    view.resize(1440, 900);
    capture("disk", "-large");
    assert(item("capacity-nvme1n1p3")->property("lineCount").toInt() == 1);
    click("wizardTextSize");
    for (auto size : {QSize(1024, 600), QSize(540, 660), QSize(1920, 1080)}) {
        view.resize(size);
        app.processEvents();
        auto *advance = item("diskNext");
        auto bottom = advance->mapToItem(root, QPointF(0, advance->height())).y();
        assert(bottom <= size.height() && bottom > advance->height());
        capture("disk", "-" + QString::number(size.width()));
    }
    view.resize(1280, 720);
    app.processEvents();
    click("remove-nvme1n1p5");
    assert(request("layout")["remove"].toArray().at(0) == "nvme1n1p5");
    respond(R"({"event":"layout","name":"nvme1n1","remove":["nvme1n1p5"],"spaces":[{"start":226325,"size":93431,"text":"可用 91.24 GiB"},{"start":327948,"size":159744,"text":"可用 156 GiB"}]})");
    assert(item("remove-nvme1n1p5")->property("text") == "撤销");
    capture("disk", "-remove");
    click("remove-nvme1n1p1");
    assert(request("layout")["remove"].toArray().size() == 2);
    respond(R"({"event":"layout","name":"nvme1n1","remove":["nvme1n1p5","nvme1n1p1"],"spaces":[{"start":226325,"size":93431,"text":"可用 91.24 GiB"}]})");
    assert(root->property("deletionSummary").toString().contains("无法启动"));
    click("remove-nvme1n1p1");
    assert(request("layout")["remove"].toArray().size() == 1);
    respond(R"({"event":"layout","name":"nvme1n1","remove":["nvme1n1p5"],"spaces":[{"start":226325,"size":93431,"text":"可用 91.24 GiB"},{"start":327948,"size":159744,"text":"可用 156 GiB"}]})");
    click("diskNext");
    assert(!item("erase")->isVisible() && !item("alongside")->isVisible());
    item("rootSize")->setProperty("text", "64");
    click("methodNext");
    assert(request("plan")["remove"].toArray().at(0) == "nvme1n1p5");
    respond(R"({"event":"review","name":"nvme1n1","mode":"custom","remove":["nvme1n1p5"],"root":"64 GiB","esp":"512 MiB","start":"221.02 GiB","remaining":"26.74 GiB","token":"deletion"})");
    assert(item("partitionImpact")->property("text").toString().contains("Ubuntu 24.04 LTS"));
    assert(!item("reviewNext")->isEnabled() && item("reviewNext")->property("danger").toBool());
    capture("review", "-remove");
    click("reviewBack");
    click("methodBack");
    click("undoRemovals");
    assert(request("layout")["remove"].toArray().isEmpty());
    respond(R"({"event":"layout","name":"nvme1n1","remove":[],"spaces":[{"start":327940,"size":159744,"text":"从 320.25 GiB 开始 · 可用 156 GiB"}]})");
    assert(!root->property("deleting").toBool());
    click("remove-nvme1n1p1");
    assert(request("layout")["remove"].toArray().at(0) == "nvme1n1p1");
    respond(R"({"event":"layout","name":"nvme1n1","remove":["nvme1n1p1"],"spaces":[]})");
    assert(!item("diskNext")->isEnabled());
    click("select-nvme0n1");
    assert(!root->property("deleting").toBool());
    click("select-nvme1n1");
    assert(item("remove-nvme1n1p1")->property("text") == "删除");
    assert(root->property("spaces").toBool());
    click("diskNext");
    assert(!item("methodNext")->isEnabled());
    click("erase");
    click("methodNext");
    assert(request("plan")["mode"] == "erase");
    respond(R"({"event":"review","name":"nvme1n1","mode":"erase","initialize":true,"root":"476.44 GiB","esp":"512 MiB","start":"1 MiB","token":"discard"})");
    auto warning = item("partitionImpact")->property("text").toString();
    capture("review", "-erase");
    assert(warning.contains("将删除 Windows、Ubuntu 24.04 LTS") && warning.contains("nvme1n1p6"));
    click("reviewBack");
    click("custom");
    item("rootSize")->setProperty("text", "64");
    click("wizardTextSize");
    assert(item("rootSize")->property("text").toString() == "64");
    click("wizardTextSize");
    capture("method");
    click("methodNext");
    auto plan = request("plan");
    assert(plan["disk"] == "nvme1n1" && plan["mode"] == "custom" && plan["gib"].toInt() == 64);
    respond(R"({"event":"review","name":"nvme1n1","mode":"custom","root":"64 GiB","esp":"512 MiB","start":"320.25 GiB","remaining":"91.5 GiB","token":"once"})");
    capture("review");
    assert(item("partitionImpact")->property("text").toString().contains("将保留 Windows、Ubuntu 24.04 LTS"));
    assert(!item("reviewNext")->isEnabled());
    click("acknowledge");
    item("confirmDisk")->setProperty("text", "nvme0n1");
    assert(!item("reviewNext")->isEnabled());
    click("wizardTextSize");
    assert(item("confirmDisk")->property("text").toString() == "nvme0n1");
    assert(!item("reviewNext")->isEnabled());
    click("wizardTextSize");
    item("confirmDisk")->setProperty("text", "nvme1n1");
    click("reviewNext");
    auto apply = request("apply");
    assert(apply["token"] == "once" && apply["confirm"] == "nvme1n1" && apply["acknowledged"].toBool());
    respond(R"({"event":"progress","percent":54,"message":"正在复制系统文件"})");
    capture("progress");
    respond(R"({"event":"done"})");
    capture("done");
    click("reboot");
    request("reboot");
}

int main(int argc, char **argv)
{
    int channel[2];
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, channel) == 0);
    assert(dup2(channel[0], GREETER_AUTH_FD) == GREETER_AUTH_FD);
    QGuiApplication app(argc, argv);
    PlanuxFrame::configureTypography();
    for (bool setup : {true, false}) {
        Login login(setup, setup ? "planux" : "alice");
        QQuickView view;
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.rootContext()->setContextProperty("login", &login);
        const auto moon = QUrl::fromLocalFile(QFileInfo(QString::fromLocal8Bit(argv[1])).dir().filePath("tide-moon.png"));
        view.setInitialProperties({{"wallpaperSource", moon}});
        view.setSource(QUrl::fromLocalFile(QString::fromLocal8Bit(argv[1])));
        assert(view.status() == QQuickView::Ready);
        view.resize(1280, 720);
        view.show();
        GreeterPointer pointer(view);
        app.processEvents();
        auto *root = view.rootObject();
        auto *wallpaper = root->findChild<QQuickItem *>("loginWallpaper");
        assert(wallpaper && wallpaper->property("status").toInt() == 1); // Image.Ready
        assert(wallpaper->property("source").toUrl() == moon);
        auto *name = root->findChild<QQuickItem *>("loginUsername");
        auto *password = root->findChild<QQuickItem *>("loginPassword");
        auto *confirm = root->findChild<QQuickItem *>("loginConfirmation");
        auto *submit = root->findChild<QQuickItem *>("loginSubmit");
        assert(name && password && confirm && submit);
        assert(name->isVisible() == setup && confirm->isVisible() == setup);
        assert(password->isVisible() && submit->isVisible());
        assert((setup ? name : password)->hasActiveFocus());
        auto snapshot = [&](const QString &file) {
            if (argc <= 2)
                return;
            app.processEvents();
            const auto grab = root->grabToImage();
            assert(grab);
            QEventLoop loop;
            QObject::connect(grab.data(), &QQuickItemGrabResult::ready, &loop, &QEventLoop::quit);
            loop.exec();
            assert(grab->image().save(QString::fromLocal8Bit(argv[2]) + "/" + file + ".png"));
        };
        snapshot(setup ? "setup" : "login");
        auto checkReveal = [&](QQuickItem *field) {
            auto *button = field->findChild<QQuickItem *>(field->objectName() + "Reveal");
            assert(button && button->isVisible() && button->isEnabled());
            auto center = button->mapToScene(button->boundingRect().center());
            auto mouse = [&](QEvent::Type type, Qt::MouseButtons buttons) {
                QMouseEvent event(type, center, view.mapToGlobal(center.toPoint()), Qt::LeftButton,
                                  buttons, Qt::NoModifier);
                QCoreApplication::sendEvent(&view, &event);
                app.processEvents();
            };
            auto masked = [&] { return field->property("displayText") != field->property("text"); };
            assert(masked());
            mouse(QEvent::MouseButtonPress, Qt::LeftButton);
            assert(pointer.position() == center - QPointF(3, 3));
            assert(!masked());
            mouse(QEvent::MouseButtonRelease, Qt::NoButton);
            assert(masked());
        };
        auto enter = [](QQuickItem *item) { assert(QMetaObject::invokeMethod(item, "accepted")); };
        if (setup) {
            assert(name->property("placeholderText").toString().endsWith("planux"));
            const auto buttonPosition = submit->mapToScene({0, 0});
            enter(confirm);
            assert(!login.busy() && login.nameError() && name->property("invalid").toBool());
            assert(login.error() == QStringLiteral("请输入用户名。"));
            name->setProperty("text", "1alice");
            enter(confirm);
            assert(login.nameError() && login.error().contains(QStringLiteral("开头")));
            name->setProperty("text", "alice");
            assert(QMetaObject::invokeMethod(name, "textEdited"));
            assert(!name->property("invalid").toBool());
            enter(name);
            assert(password->hasActiveFocus());
            enter(confirm);
            assert(!login.busy() && password->hasActiveFocus() && !login.error().isEmpty());
            password->setProperty("text", "x");
            checkReveal(password);
            enter(password);
            assert(confirm->hasActiveFocus());
            confirm->setProperty("text", "y");
            checkReveal(confirm);
            enter(confirm);
            assert(!login.busy() && !login.error().isEmpty() && !login.nameError());
            assert(confirm->property("invalid").toBool() && confirm->hasActiveFocus());
            snapshot("mismatch");
            assert(submit->mapToScene({0, 0}) == buttonPosition);
            const QString oversized(256, QChar(0x00e9));
            password->setProperty("text", oversized);
            confirm->setProperty("text", oversized);
            enter(confirm);
            assert(!login.busy() && password->hasActiveFocus() && login.error().contains("511"));
            snapshot("length");
            view.resize(360, 480);
            root->setSize({360, 480});
            app.processEvents();
            assert(submit->mapToScene({0, submit->height()}).y() <= root->height());
            confirm->setProperty("text", "x");
            password->setProperty("text", "x");
            assert(QMetaObject::invokeMethod(password, "textEdited"));
            snapshot("compact");
        }
        password->setProperty("text", "x");
        if (!setup)
            checkReveal(password);
        enter(setup ? confirm : password);
        assert(login.busy() && !submit->isEnabled());
        assert(password->property("text").toString().isEmpty());
        assert(confirm->property("text").toString().isEmpty());
        char packet[GREETER_NAME_MAX + 1 + GREETER_SECRET_MAX];
        const auto size = recv(channel[1], packet, sizeof(packet), MSG_DONTWAIT);
        assert(size > 0);
        assert(QByteArray(packet, size) == (setup ? QByteArray("alice\0x", 7) : QByteArray("x")));
        char result = setup ? GREETER_NAME_TAKEN : GREETER_REJECTED;
        assert(send(channel[1], &result, 1, 0) == 1);
        app.processEvents();
        assert(!login.busy() && !login.error().isEmpty() && login.nameError() == setup);
        assert((setup ? name : password)->hasActiveFocus());
    }
    installerScreen(app, channel[1], app.arguments().at(1), app.arguments().value(2));
}
