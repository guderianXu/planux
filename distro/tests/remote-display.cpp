// Run in a private user namespace. The real broker is UID 0 in the peer's namespace.
#include <QElapsedTimer>
#include <QQuickItem>
#include <QTemporaryDir>
#include <cassert>
#include "../package/planux-remote-desktop/display.cpp"

class ScrollTarget : public QQuickItem {
public:
    using QQuickItem::QQuickItem;
    QList<QPoint> deltas;
    void wheelEvent(QWheelEvent *event) override {
        assert(event->position() == QPointF(20, 30));
        deltas.append(event->angleDelta());
        event->accept();
    }
};

int main(int argc, char **argv)
{
    QTemporaryDir runtime;
    assert(runtime.isValid() && getuid() == 0);
    qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    QQuickWindow window;
    ScrollTarget target(window.contentItem());
    target.setPosition({100, 100});
    target.setSize({200, 200});
    QObject registry;
    registry.setProperty("ordinaryAccessAllowed", true);
    for (int i = 0; i < 3; ++i) {
        QLocalSocket peer;
        bool requested = false;
        auto display = std::make_unique<Display>(&window, &registry, [&](auto) {
            requested = true;
            return true;
        });
        peer.connectToServer(runtime.filePath("planux-rdp.sock"));
        assert(peer.waitForConnected(1000));
        peer.write("F 640 480\n");
        peer.flush();
        QElapsedTimer elapsed;
        elapsed.start();
        while (!requested && elapsed.elapsed() < 1500)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        assert(requested);
        // Move into the page, then scroll with unused RDP coordinates.
        target.deltas.clear();
        peer.write("M 2048 120 130\n"   // move
                   "M 632 0 0\n"        // vertical +120
                   "M 904 0 0\n"        // vertical -120
                   "M 1054 0 0\n");     // horizontal +30
        peer.flush();
        elapsed.restart();
        while (target.deltas.size() < 3 && elapsed.elapsed() < 1000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        assert((target.deltas == QList<QPoint>{{0,120}, {0,-120}, {30,0}}));
        // The login compositor exits while the client is still attached.
        // Its socket must close without re-entering already destroyed input state.
        display.reset();
        if (peer.state() != QLocalSocket::UnconnectedState)
            peer.waitForDisconnected(1000);
        assert(peer.state() == QLocalSocket::UnconnectedState);
    }
    puts("RDP wheel routing and display shutdown with an attached client passed");
}
