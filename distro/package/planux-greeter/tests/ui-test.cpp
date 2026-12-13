#define main greeter_main
#include "../main.cpp"
#undef main
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QMouseEvent>
#include <cassert>
#include <unistd.h>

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
        view.setSource(QUrl::fromLocalFile(QString::fromLocal8Bit(argv[1])));
        assert(view.status() == QQuickView::Ready);
        view.resize(1280, 720);
        view.show();
        app.processEvents();
        auto *root = view.rootObject();
        auto *wallpaper = root->findChild<QQuickItem *>("loginWallpaper");
        assert(wallpaper && wallpaper->property("status").toInt() == 1); // Image.Ready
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
}
