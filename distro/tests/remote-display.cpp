// Run in a private user namespace. The real broker is UID 0 in the peer's namespace.
#include <QElapsedTimer>
#include <QFileInfo>
#include <QQuickItem>
#include <QQuickPaintedItem>
#include <QPainter>
#include <QTemporaryDir>
#include <cassert>
#include "../package/planux-remote-desktop/display.cpp"
#include "../../3rdparty/plaos/linux-desktop/compositor/software_output_capture.h"
#include "../../3rdparty/plaos/linux-desktop/compositor/surface_damage.h"
#include "../../3rdparty/plaos/linux-desktop/compositor/remote_output_layout.h"
#include "../../3rdparty/plaos/linux-desktop/compositor/remote_session_runtime.h"

// Use real Linux socket nodes in the test's private XDG runtime. Closing a
// bound fd without unlinking it leaves the same files as a killed compositor.
static void remoteRestart(const QTemporaryDir &runtime)
{
    const QString control = runtime.filePath("control.sock");
    const QString display = runtime.filePath("planux-rdp.sock");
    auto leaveSocket = [](const QString &path) {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        const auto name = QFile::encodeName(path);
        assert(size_t(name.size()) < sizeof(address.sun_path));
        memcpy(address.sun_path, name.constData(), name.size());
        const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        assert(fd >= 0 && !bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)));
        assert(!listen(fd, 1));
        close(fd);
    };
    leaveSocket(control);
    {
        QLocalServer live;
        assert(live.listen(display));
        RemoteSessionRuntime refused;
        assert(!refused.acquire(control));
        assert(QFile::exists(control) && QFile::exists(display));
    }
    leaveSocket(display);
    {
        RemoteSessionRuntime owner, duplicate;
        assert(owner.acquire(control));
        assert(!QFile::exists(control) && !QFile::exists(display));
        assert(!duplicate.acquire(control));
        auto *stop = owner.terminationRequest();
        bool notified = false;
        QObject::connect(stop, &QSocketNotifier::activated, stop, [&] {
            stop->setEnabled(false);
            notified = true;
        });
        assert(!::raise(SIGTERM));
        QCoreApplication::processEvents();
        assert(notified);
    }
    for (const auto &name : {control, display}) {
        QFile marker(name);
        assert(marker.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        marker.close();
        assert(!RemoteSessionRuntime().acquire(control));
        assert(marker.remove());
        assert(QFile::link(runtime.filePath("absent"), name));
        assert(!RemoteSessionRuntime().acquire(control));
        assert(QFileInfo(name).isSymLink() && marker.remove());
    }
    leaveSocket(control);
    {
        RemoteSessionRuntime custom;
        assert(custom.acquire(runtime.filePath("other.sock")));
        assert(QFile::exists(control));
    }
    assert(RemoteSessionRuntime().acquire(control));
    assert(!QFile::exists(control));
    puts("RDP restart: stale pair, live listener, lease, SIGTERM, files, links and custom control passed");
}

// Exercise the compositor/bridge boundary with real offscreen backing pixels
// and the same sealed one-slot transport as a private software session.
static void softwareFrames()
{
    QQuickWindow window;
    window.setColor(QColor(24,25,26));
    window.resize(800,600);
    std::optional<QRect> damage;
    SoftwareOutputCapture output(&window,[&]{return damage;});
    assert(output.snapshot().isNull());
    int paints=0;
    QObject::connect(&window,&QQuickWindow::beforeRendering,[&]{++paints;});
    auto waitForPaint=[&](int previous) {
        QElapsedTimer timer;
        timer.start();
        while (previous==paints && timer.elapsed()<1500)
            QCoreApplication::processEvents(QEventLoop::AllEvents,10);
        assert(previous<paints);
    };
    window.show();
    waitForPaint(0);
    const int initial=paints;
    QImage first=output.snapshot();
    assert(first.size()==window.size() && first.pixelColor(0,0)==window.color());
    assert(output.snapshot().cacheKey()==first.cacheKey() && paints==initial);
    int transport[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,transport));
    Media media(nullptr,false,[]{return true;});
    assert(media.start(transport[0],true,false,false));
    char tag=0;
    iovec io{&tag,1};
    alignas(cmsghdr) char control[CMSG_SPACE(2*sizeof(int))];
    msghdr msg{};
    msg.msg_iov=&io; msg.msg_iovlen=1;
    msg.msg_control=control; msg.msg_controllen=sizeof control;
    assert(recvmsg(transport[1],&msg,0)==1 && tag=='B');
    auto *header=CMSG_FIRSTHDR(&msg);
    assert(header && header->cmsg_type==SCM_RIGHTS && header->cmsg_len==CMSG_LEN(2*sizeof(int)));
    int fds[2];
    memcpy(fds,CMSG_DATA(header),sizeof fds);
    auto verify=[&](const QImage &frame) {
        assert(media.stage(frame)=='B');
        auto packed=frame.copy();
        QByteArray pixels(packed.sizeInBytes(),Qt::Uninitialized);
        assert(pread(fds[1],pixels.data(),pixels.size(),0)==pixels.size());
        assert(!memcmp(pixels.constData(),packed.constBits(),pixels.size()));
    };
    verify(first);
    verify(output.snapshot());
    auto caret=first;
    caret.setPixelColor(63,63,Qt::white);
    caret.setPixelColor(63,64,Qt::white);
    verify(caret);
    verify(first);
    // Two repaints before the next poll must update both locations without
    // modifying a single pixel outside the accumulated damage.
    class Caret final : public QQuickPaintedItem {
    public:
        using QQuickPaintedItem::QQuickPaintedItem;
        void paint(QPainter *p) override { p->fillRect(boundingRect(),Qt::white); }
    } cursor(window.contentItem()), other(window.contentItem());
    auto original=first.copy();
    const auto key=first.cacheKey();
    const auto *address=first.constBits();
    first={};
    damage=QRect(62,60,4,9);
    cursor.setPosition(damage->topLeft());
    cursor.setSize(damage->size());
    waitForPaint(initial);
    int last=paints;
    damage=QRect(62,71,4,9);
    other.setPosition(damage->topLeft());
    other.setSize(damage->size());
    waitForPaint(last);
    auto partial=output.snapshot();
    assert(partial.constBits()==address && partial.cacheKey()!=key);
    assert(partial.pixelColor(63,63)==Qt::white && partial.pixelColor(63,79)==Qt::white);
    auto expected=original.copy();
    {
        QPainter paint(&expected);
        paint.fillRect(QRect(62,60,4,9),Qt::white);
        paint.fillRect(QRect(62,71,4,9),Qt::white);
    }
    assert(partial==expected);
    verify(partial);
    // Holding a snapshot forces a fresh allocation. The old pixels must stay valid.
    last=paints;
    damage=QRect(62,60,4,20);
    cursor.setVisible(false);
    other.setVisible(false);
    waitForPaint(last);
    assert(output.snapshot()==original && partial.pixelColor(63,63)==Qt::white);
    verify(output.snapshot());
    damage.reset();
    last=paints;
    window.setColor(Qt::darkBlue);
    waitForPaint(last);
    auto changed=output.snapshot();
    assert(changed.cacheKey()!=first.cacheKey() && changed.pixelColor(0,0)==window.color());
    assert(changed==window.grabWindow());
    verify(changed);
    const int beforeResize=paints;
    window.resize(641,481);
    waitForPaint(beforeResize);
    auto resized=output.snapshot();
    assert(resized.size()==window.size() && resized==window.grabWindow());
    verify(resized);
    // Use a controlled RGB store with real Qt swap notifications. Only an
    // exact predecessor can consume partial-copy hints; never keep the image
    // alive past delivery and force a deep copy at the next paint.
    QImage store=resized.copy();
    std::optional<QRegion> painted;
    int reads=0;
    SoftwareOutputCapture borrowed(&window,[&]{return painted;},[&]{++reads; return store;});
    planux_remote_changes_v1([&](qint64 a,qint64 b){return borrowed.changes(a,b);});
    auto present=[&](std::optional<QRegion> pixels) {
        painted=std::move(pixels);
        const int prior=paints;
        window.update();
        waitForPaint(prior);
    };
    present(store.rect());
    const auto baseline=store.cacheKey();
    verify(borrowed.snapshot());
    assert(reads==1 && store.isDetached());
    const QRect a(1,1,3,6), b(636,475,5,6);
    // Separate commits can touch opposite corners before one Qt paint.
    // Apply filtering per rectangle, not over the intervening clean pixels.
    OutputDamage::Pending commits;
    commits.add(a,true,true);
    assert(commits.takeRegion().isEmpty()); // no old pixels on first attach
    commits.add(a,true,true);
    commits.add(b,true,true);
    const auto parts=commits.takeRegion();
    assert(parts==QRegion(a)+b);
    const auto mapped=OutputDamage::rasterFootprint(parts,store.size(),QTransform::fromTranslate(.5,.5));
    assert(mapped==QRegion(QRect(0,0,6,9))+QRect(635,474,8,9));
    assert(!mapped.contains(store.rect().center()));
    assert(OutputDamage::rasterFootprint(parts,store.size(),QTransform::fromScale(2,2)).isEmpty());
    commits.add(a,true,true);
    commits.add(b,false,true);
    assert(commits.takeRegion().isEmpty());
    for (int i=0;i<40;++i) commits.add(QRect(3*i,i,1,1),true,true);
    assert(commits.takeRegion()==QRegion(QRect(0,0,118,40)));
    commits.add(parts,true); // GPU consumers still take a single bounding box
    assert(commits.take()==parts.boundingRect());
    auto change=[&](QRect rect,Qt::GlobalColor color) {
        QPainter painter(&store);
        painter.fillRect(rect,color);
        painter.end();
        present(rect);
    };
    change(a,Qt::red);
    change(b,Qt::blue);
    auto latest=borrowed.snapshot();
    assert(latest.constBits()==store.constBits());
    assert(borrowed.changes(baseline,latest.cacheKey())==parts);
    verify(latest);
    verify(borrowed.snapshot());
    change(a,Qt::green);
    auto missed=borrowed.snapshot();
    change(b,Qt::green);
    auto next=borrowed.snapshot();
    assert(latest.pixelColor(1,1)==Qt::red && next.pixelColor(1,1)==Qt::green);
    assert(borrowed.changes(latest.cacheKey(),next.cacheKey()).isEmpty());
    assert(borrowed.changes(missed.cacheKey(),next.cacheKey())==QRegion(b));
    verify(next); // must include both changes even with a skipped frame
    store.fill(Qt::yellow);
    present(std::nullopt);
    change(a,Qt::red);
    auto unknown=borrowed.snapshot();
    assert(borrowed.changes(next.cacheKey(),unknown.cacheKey()).isEmpty());
    verify(unknown);
    borrowed.reset();
    assert(borrowed.changes(missed.cacheKey(),next.cacheKey()).isEmpty());
    planux_remote_changes_v1({});
    QImage padded(original.constBits(),641,481,original.bytesPerLine(),original.format());
    verify(padded);
    using namespace RemoteOutputLayout;
    assert(logical({2560,1600},125)==QSize(2048,1280));
    assert(logical({2560,1600},150)==QSize(1707,1067));
    assert(logical({2560,1600},200)==QSize(1280,800));
    assert(options({800,600})==QVariantList{100});
    assert(!logical({1920,1080},200).isValid());
    assert(!logical({1920,1080},0).isValid());
    assert(!logical({1920,1080},111).isValid());
    // Compare the scaled SHM slot against independent full redraws including
    // bilinear neighbours. Use both a non-integral ratio and a mode switch.
    QImage pattern(811,609,QImage::Format_RGB32);
    for (int y=0;y<pattern.height();++y) for (int x=0;x<pattern.width();++x)
        pattern.setPixel(x,y,qRgb(x%256,y%256,(x+y)%256));
    auto checkScaled=[&](QSize wire) {
        QImage reference(wire,QImage::Format_RGB32);
        QPainter painter(&reference);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.drawImage(reference.rect(),pattern);
        painter.end();
        assert(media.stageScaled(pattern,wire));
        QByteArray pixels(reference.sizeInBytes(),Qt::Uninitialized);
        assert(pread(fds[1],pixels.data(),pixels.size(),0)==pixels.size());
        assert(!memcmp(pixels.constData(),reference.constBits(),pixels.size()));
    };
    checkScaled({1217,914});
    const auto old=pattern.cacheKey();
    pattern.setPixel(331,201,qRgb(255,255,255));
    pattern.setPixel(810,608,qRgb(0,0,0));
    planux_remote_changes_v1([&](qint64 from,qint64 to) {
        assert(from==old && to==pattern.cacheKey());
        return QRegion(QRect(331,201,1,1))+QRect(810,608,1,1);
    });
    checkScaled({1217,914});
    checkScaled({1217,914});
    checkScaled({1622,1218});
    planux_remote_changes_v1({});
    verify(pattern);
    puts("RDP scale options, fractional damage, mode change and native restore passed");
    output.reset();
    assert(output.snapshot().cacheKey()!=resized.cacheKey());
    for (int fd : {fds[0],fds[1],transport[0],transport[1]}) close(fd);
    puts("RDP idle sampling without redraw, RGB, caret, resize, borrowed frames, disjoint damage and padded rows passed");
}

class ScrollTarget : public QQuickItem {
public:
    using QQuickItem::QQuickItem;
    QList<QPoint> deltas;
    QList<int> presses;
    QList<bool> pointerAlt;
    QString typed;
    void mousePressEvent(QMouseEvent *event) override {
        pointerAlt.append(event->modifiers().testFlag(Qt::AltModifier));
        event->accept();
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        pointerAlt.append(event->modifiers().testFlag(Qt::AltModifier));
        event->accept();
    }
    void keyPressEvent(QKeyEvent *event) override {
        presses.append(event->key());
        typed += event->text();
        event->accept();
    }
    void wheelEvent(QWheelEvent *event) override {
        assert(event->position() == QPointF(20, 30));
        deltas.append(event->angleDelta());
        event->accept();
    }
};

int main(int argc, char **argv)
{
    QTemporaryDir runtime;
    assert(runtime.isValid());
#ifdef PLANUX_RDP_USER_SESSION
    assert(getuid() != 0);
#else
    assert(getuid() == 0);
#endif
    qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QUICK_BACKEND", "software");
    qputenv("QSG_RENDER_LOOP", "basic");
    qputenv("QT_SCALE_FACTOR", "1");
    QGuiApplication app(argc, argv);
    remoteRestart(runtime);
    softwareFrames();
    QQuickWindow window;
    ScrollTarget target(window.contentItem());
    target.setPosition({100, 100});
    target.setSize({200, 200});
    QObject registry;
    registry.setProperty("ordinaryAccessAllowed", true);
    for (int i = 0; i < 3; ++i) {
        QLocalSocket peer;
        // An offscreen desktop changes logical size without changing RDP mode.
        if (i==1) planux_remote_layout_v1([](QSize pixels) {
            return RemoteOutputLayout::logical(pixels, 150);
        });
        else planux_remote_layout_v1({});
        bool requested = false;
        auto display = std::make_unique<RemoteDisplay>(&window, &registry, [&](auto) {
            requested = true;
            return true;
        });
        peer.connectToServer(runtime.filePath("planux-rdp.sock"));
        assert(peer.waitForConnected(1000));
        peer.write(i==1 ? "F 1536 960\n" : "F 640 480\n");
        peer.flush();
        QElapsedTimer elapsed;
        elapsed.start();
        while (!requested && elapsed.elapsed() < 1500)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        assert(requested);
        // Move into the page, then scroll with unused RDP coordinates.
        target.deltas.clear();
        assert(window.size()==(i==1 ? QSize(1024,640) : QSize(640,480)));
        peer.write(i==1 ? "M 2048 180 195\n" : "M 2048 120 130\n");
        peer.write("M 632 0 0\n"        // vertical +120
                   "M 904 0 0\n"        // vertical -120
                   "M 1054 0 0\n");     // horizontal +30
        peer.flush();
        elapsed.restart();
        while (target.deltas.size() < 3 && elapsed.elapsed() < 1000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        assert((target.deltas == QList<QPoint>{{0,120}, {0,-120}, {30,0}}));
        target.forceActiveFocus();
        target.presses.clear();
        target.typed.clear();
        peer.write("K 0 58 0\nK 32768 58 0\n"  // Caps switches input source
                   "K 0 30 0\nK 32768 30 0\n"  // a remains lowercase
                   "K 0 42 0\nK 0 30 0\nK 32768 30 0\nK 32768 42 0\n");
        peer.flush();
        elapsed.restart();
        while (target.presses.size() < 4 && elapsed.elapsed() < 1000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        assert((target.presses == QList<int>{Qt::Key_CapsLock, Qt::Key_A, Qt::Key_Shift, Qt::Key_A}));
        assert(target.typed == QStringLiteral("aA"));
        // RDP mouse packets don't contain Alt. Preserve the keyboard state at
        // button-down even when the user releases Alt before the mouse button.
        target.setAcceptedMouseButtons(Qt::LeftButton);
        target.pointerAlt.clear();
        const QByteArray xy = i == 1 ? "180 195\n" : "120 130\n";
        const QByteArray down = "M 36864 " + xy, up = "M 4096 " + xy;
        peer.write("K 0 56 0\n" + down + up + down + "K 32768 56 0\n" + up + down + up);
        peer.flush();
        elapsed.restart();
        while (target.pointerAlt.size() < 6 && elapsed.elapsed() < 1000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        assert((target.pointerAlt == QList<bool>{true, true, true, false, false, false}));
        // The login compositor exits while the client is still attached.
        // Its socket must close without re-entering already destroyed input state.
        display.reset();
        if (peer.state() != QLocalSocket::UnconnectedState)
            peer.waitForDisconnected(1000);
        assert(peer.state() == QLocalSocket::UnconnectedState);
    }
    puts("RDP wheel routing and display shutdown with an attached client passed");
}
