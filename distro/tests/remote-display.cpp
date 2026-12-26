// Run in a private user namespace. The real broker is UID 0 in the peer's namespace.
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <cassert>
#include "../package/planux-remote-desktop/display.cpp"

int main(int argc, char **argv)
{
    QTemporaryDir runtime;
    assert(runtime.isValid() && getuid() == 0);
    qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    QQuickWindow window;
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
        // The login compositor exits while the client is still attached.
        // Its socket must close without re-entering already destroyed input state.
        display.reset();
        if (peer.state() != QLocalSocket::UnconnectedState)
            peer.waitForDisconnected(1000);
        assert(peer.state() == QLocalSocket::UnconnectedState);
    }
    puts("RDP display shutdown with an attached client passed");
}
