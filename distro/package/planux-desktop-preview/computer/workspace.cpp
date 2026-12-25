#include "workspace.h"
#include "guest_gpu.h"
#include "wayland_pointer_capture.h"
#include "client_keyboard.h"
#include "desktop_input_router.h"
#include <QBuffer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QJsonDocument>
#include <QKeySequence>
#include <QMimeData>
#include <QPainter>
#include <QQuickWindow>
#include <QThreadPool>
#include <QtWaylandCompositor/QWaylandOutput>
#include <QtWaylandCompositor/QWaylandSeat>
#include <QtWaylandCompositor/QWaylandXdgShell>
#include <fcntl.h>
#include <sys/prctl.h>
#include <csignal>
#include <unistd.h>

Workspace::Workspace()
{
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    setAntialiasing(true);
    const auto args = QCoreApplication::arguments();
    app = args.at(1) == "firefox" ? QStringLiteral("plafox") : args.at(1);
    if (app == "project") {
        const int binary = qEnvironmentVariableIntValue("PLAOS_GUEST_FD");
        if (binary < 3 || binary == args.at(2).toInt() || fcntl(binary, F_SETFD, FD_CLOEXEC) < 0)
            qFatal("Missing project executable");
    }
    const int fd = args.at(2).toInt();
    if (fd < 3 || fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 || !channel.setSocketDescriptor(fd))
        qFatal("Missing private control socket");
    connect(&channel, &QLocalSocket::readyRead, this, &Workspace::receive);
    connect(&channel, &QLocalSocket::disconnected, this, []{ QCoreApplication::quit(); });
    redraw.setSingleShot(true);
    redraw.setInterval(33);
    connect(&redraw, &QTimer::timeout, this, &Workspace::render);
    connect(&guest, &QProcess::errorOccurred, this, [this](auto) {
        fail(tr("应用启动失败或异常退出"));
    });
    connect(&guest, &QProcess::finished, this, [this] { stop(); });
}

Workspace::~Workspace()
{
    encoder.waitForDone();
    native.close();
    if (extension) {
        disconnect(extension, nullptr, this, nullptr);
        extension->abort();
        extension=nullptr;
    }
    disconnect(&guest, nullptr, this, nullptr);
    disconnect(&channel, nullptr, this, nullptr);
    if (guest.state() != QProcess::NotRunning) {
        guest.terminate();
        if (!guest.waitForFinished(1500)) {
            guest.kill();
            guest.waitForFinished(600);
        }
    }
    if (server) {
        pointerCapture.reset();
        keyboard.reset();
        disconnect(server, nullptr, this, nullptr);
        for (auto &l : layers) {
            if (l.view && l.view->surface()) disconnect(l.view->surface(), nullptr, this, nullptr);
            delete l.view.data();
        }
        delete server;
    }
}

void Workspace::approve()
{
    if (mode != "pending") return;
    if (!directory.isValid()) return fail(tr("无法创建独立工作区"));
    transition("running");
    // The preview owns a dedicated process. Only its nested compositor uses
    // this integration. Do not change the desktop session or guest display.
    if (app=="project") {
        auto reader=std::make_unique<GuestGpu>();
        if (reader->initialize()) {
            gpu=std::move(reader);
            qputenv("QT_WAYLAND_HARDWARE_INTEGRATION","linux-dmabuf-v1");
        }
    }
    server = new QWaylandCompositor(this);
    const auto socket = directory.filePath("wayland-0");
    server->setSocketName(socket.toUtf8());
    server->setUseHardwareIntegrationExtension(false);
    auto *output = new QWaylandOutput(server, nullptr);
    output->setParent(server);
    output->setSizeFollowsWindow(false);
    QWaylandOutputMode video({W,H}, 30000);
    output->addMode(video, true);
    output->setCurrentMode(video);
    auto *shell = new QWaylandXdgShell(server);
    connect(server, &QWaylandCompositor::surfaceCreated, this, &Workspace::attach);
    connect(shell, &QWaylandXdgShell::toplevelCreated, this,
            [this](QWaylandXdgToplevel *top, QWaylandXdgSurface *xdg) {
        if (auto *l = layer(xdg->surface())) l->xdg = xdg;
        top->sendMaximized({W,H});
        connect(top, &QWaylandXdgToplevel::setMaximized, top, [this,top]{ top->sendMaximized({W,H}); });
        connect(top, &QWaylandXdgToplevel::setFullscreen, top, [this,top]{ top->sendFullscreen({W,H}); });
        connect(top, &QWaylandXdgToplevel::unsetFullscreen, top, [this,top]{ top->sendMaximized({W,H}); });
    });
    connect(shell, &QWaylandXdgShell::popupCreated, this,
            [this](QWaylandXdgPopup *popup, QWaylandXdgSurface *xdg) {
        if (auto *l = layer(xdg->surface())) {
            l->xdg = xdg;
            l->popup = popup;
            l->parent = popup->parentXdgSurface()->surface();
            popup->sendConfigure(QRect(popup->unconstrainedPosition(), popup->positionerSize()));
        }
    });
    server->create();
    if (app == "project") {
        // Bind only the nested seat. Never install a filter on the host window.
        pointerCapture = std::make_unique<WaylandPointerCapture>(*server, [this](bool locked) {
            pointerLocked = locked;
            update();
        });
        if (!pointerCapture->isValid()) return fail(tr("无法初始化工作区相对鼠标协议"));
    }
    // Plafox and GTK both bind wl_keyboard for the same client. Match the
    // main compositor's routing so both receive focus and modifier state.
    keyboard = std::make_unique<ClientKeyboard>(server->display());

    // Do not give guests a route back to the host display, clipboard or session bus.
    QProcessEnvironment env;
    for (const char *name : {"PATH","HOME","USER","LANG","LC_ALL","XDG_DATA_DIRS","XDG_CONFIG_DIRS",
                             "FONTCONFIG_PATH","QT_PLUGIN_PATH","QML_IMPORT_PATH"})
        if (qEnvironmentVariableIsSet(name)) env.insert(name, qEnvironmentVariable(name));
    env.insert("XDG_RUNTIME_DIR", directory.path());
    env.insert("WAYLAND_DISPLAY", "wayland-0");
    env.insert("QT_QPA_PLATFORM", "wayland");
    env.insert("GDK_BACKEND", "wayland");
    env.insert("MOZ_ENABLE_WAYLAND", "1");
    if (!gpu) {
        env.insert("QT_WAYLAND_CLIENT_BUFFER_INTEGRATION", "shm");
        env.insert("LIBGL_ALWAYS_SOFTWARE", "1");
    }
    guest.setProcessEnvironment(env);
    guest.setStandardInputFile(QProcess::nullDevice());
    guest.setStandardOutputFile(QProcess::nullDevice());
    guest.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    guest.setChildProcessModifier([parent = getpid()]{
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent) _exit(1);
    });
    if (app == "project") {
        const QString root = qEnvironmentVariable("PLAOS_GUEST_ROOT");
        const QString binary = QStringLiteral("/proc/self/fd/%1").arg(qEnvironmentVariableIntValue("PLAOS_GUEST_FD"));
        const QFileInfo exe(binary);
        if (root.isEmpty() || root == "/" || QFileInfo(root).canonicalFilePath() != root
            || !exe.canonicalFilePath().startsWith(root + '/') || !exe.isFile() || !exe.isExecutable())
            return fail(tr("项目或程序已变化，请重新选择"));
        env.insert("HOME", directory.path());
        if (!gpu) {
            env.insert("QT_QUICK_BACKEND", "software");
            env.insert("GSK_RENDERER", "cairo");
        }
        guest.setProcessEnvironment(env);
        guest.setWorkingDirectory(root);
        guest.start(binary, QStringList{});
    } else if (app == "plafox") {
        connectBrowser();
        if (mode=="failed") return;
        const QString policy=profileMode();
        QString home=directory.path();
        if (policy!="temporary") {
            const auto key=qEnvironmentVariable("PLANUX_PROJECT");
            if (policy!="personal" && (policy!="project" ||
                !QRegularExpression("^[a-f0-9]{64}$").match(key).hasMatch())) return fail(tr("配置无效"));
            home=QDir::homePath()+"/.local/share/planux-codex/browser/"+(policy=="personal" ? policy : key);
            if (!QDir().mkpath(home) || QFileInfo(home).isSymLink() ||
                !QFile::setPermissions(home,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner))
                return fail(tr("无法创建浏览器配置"));
        }
        const auto profile=home+"/profile";
        env.insert("PLANUX_PLAAGENT_BROWSER","1");
        env.insert("HOME", home);
        guest.setProcessEnvironment(env);
        QFile prefs(":/computer/plafox-prefs.js");
        QSaveFile out(profile+"/user.js");
        if (!QDir().mkpath(profile) || QFileInfo(profile).isSymLink() ||
            !prefs.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly) ||
            out.write(prefs.readAll())!=prefs.size() || !out.commit())
            return fail(tr("无法创建浏览器临时配置"));
        guest.start(QStringLiteral("/usr/bin/plafox"), {"-no-remote", "-profile", profile, "about:blank"});
    } else {
        guest.start(QCoreApplication::applicationFilePath(), {"--notes"});
    }
    QTimer::singleShot(30000, this, [this]{
        if (!ready() && mode != "failed") fail(tr("未收到可显示的应用画面"));
    });
}

Workspace::Layer *Workspace::layer(QWaylandSurface *surface)
{
    for (auto &l : layers)
        if (l.view && l.view->surface() == surface) return &l;
    return nullptr;
}

void Workspace::attach(QWaylandSurface *surface)
{
    auto *view = new QWaylandView(this, this);
    view->setSurface(surface);
    view->setOutput(server->defaultOutput());
    layers.append(Layer{view});
    connect(surface, &QWaylandSurface::parentChanged, this, [this,surface](QWaylandSurface *p){
        if (auto *l = layer(surface)) l->parent = p;
    });
    connect(surface, &QWaylandSurface::subsurfacePositionChanged, this, [this,surface](QPoint pos){
        if (auto *l = layer(surface)) l->offset = pos;
    });
    connect(surface, &QWaylandSurface::redraw, this, [this]{
        if (!redraw.isActive()) redraw.start();
    });
    connect(surface, &QWaylandSurface::surfaceDestroyed, this, [this, view]{
        layers.removeIf([view](const Layer &l){ return l.view == view; });
        view->deleteLater();
        ++generation;
        redraw.start();
    });
}

// Compose only guest buffers. The host display and approval buttons are never
// in this image. Resolve popups in their parent's window geometry.
void Workspace::render()
{
    const bool hadFrame = ready();
    QImage image(W, H, QImage::Format_RGB32);
    image.fill(QColor("#20232a"));
    QPainter p(&image);
    QWaylandSurface *focus = nullptr;
    for (auto &l : layers) {
        l.bounds = {};
        auto *s = l.view->surface();
        if (!s) continue;
        s->frameStarted();
        l.view->advance();
        auto buffer = l.view->currentBuffer();
        s->sendFrameCallbacks();
        if (!s->hasContent() || s->isCursorSurface() || (!l.xdg && !l.parent)) continue;
        if (buffer.hasProtectedContent()) return fail(tr("无法预览受保护的画面"));
        const auto size = s->destinationSize();
        QPoint pos;
        if (l.parent) {
            auto *base = layer(l.parent);
            if (!base || base->bounds.isEmpty()) continue;
            pos = base->bounds.topLeft() + l.offset;
            if (l.popup) {
                pos += l.popup->configuredGeometry().topLeft()
                       + l.popup->parentXdgSurface()->windowGeometry().topLeft()
                       - l.xdg->windowGeometry().topLeft();
            }
        } else {
            focus = s;
            const auto rect = l.xdg->windowGeometry();
            pos = QPoint((W-rect.width())/2, (H-rect.height())/2) - rect.topLeft();
        }
        l.bounds = QRect(pos, size);
        const auto pixels=buffer.isSharedMemory() ? buffer.image()
                        : gpu ? gpu->read(buffer,{W,H}) : QImage{};
        if (pixels.isNull())
            return fail(gpu ? tr("无法读取应用提交的显卡画面，请检查驱动和缓冲格式")
                            : tr("当前预览无法导入显卡画面，仅支持共享内存"));
        p.drawImage(l.bounds, pixels);
    }
    p.end();
    auto *seat = server->defaultSeat();
    if (seat->keyboardFocus() != focus) {
        releaseInput();
        seat->setKeyboardFocus(focus);
        ++generation;
    }
    if (focus && frame!=image) ++frameId;
    frame = focus ? image : QImage();
    // Direct-to-game launches may request a lock before any click. Seed
    // pointer focus once, without sending a spurious relative movement.
    if (!hadFrame && ready() && pointerCapture && mode == "running")
        point({W / 2, H / 2});
    if (hadFrame != ready()) emit stateChanged();
    update();
}

void Workspace::paint(QPainter *p)
{
    if (!ready()) return;
    p->setRenderHint(QPainter::SmoothPixmapTransform);
    p->drawImage(boundingRect(), frame);
    if (mode == "running" && !pointerLocked && cursor.x() >= 0) {
        p->translate(cursor.x()*width()/W, cursor.y()*height()/H);
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(QPen(Qt::white, 1.6));
        p->setBrush(QColor("#1475ec"));
        p->drawPolygon(QPolygonF{{0,0},{4,17},{8,11},{16,10}});
    }
}

void Workspace::transition(const QString &next)
{
    releaseInput();
    mode = next;
    if (pointerCapture) pointerCapture->setInputAllowed(mode == "running" || mode == "manual");
    ++generation;
    emit stateChanged();
    update();
}

void Workspace::fail(const QString &why)
{
    failure = why;
    transition("failed");
}

void Workspace::pause() { if (mode == "running" || mode == "manual") transition("paused"); }

void Workspace::takeover()
{
    if (mode == "running" || mode == "paused") transition("manual");
    if (mode == "manual") forceActiveFocus();
}

void Workspace::resume()
{
    if (mode == "manual" || mode == "paused") transition("running");
}

void Workspace::stop()
{
    if (mode == "closed") return;
    transition("closed");
    QCoreApplication::quit();
}

QPoint Workspace::guestPoint(QPointF p) const
{
    return {qFloor(p.x()*W/width()), qFloor(p.y()*H/height())};
}

void Workspace::motion(const Layer &target, QPointF pos, QPointF delta)
{
    const QPointF origin = target.bounds.topLeft();
    if (pointerCapture) {
        const auto local = pointerCapture->sendSurfaceMotion(target.view, pos - origin, pos, delta);
        cursor = (origin + local).toPoint();
    } else {
        server->defaultSeat()->sendMouseMoveEvent(target.view, pos - origin, pos);
        cursor = pos.toPoint();
    }
    lastSample = pos;
    update();
}

bool Workspace::point(QPoint pos, bool relativeMove)
{
    if (!frame.rect().contains(pos)) return false;
    QPointF delta = lastSample.x() < 0 ? QPointF() : QPointF(pos) - lastSample;
    if (pointerLocked) {
        auto *view = server->defaultSeat()->mouseFocus();
        auto *target = view ? layer(view->surface()) : nullptr;
        if (!target || target->bounds.isEmpty()) return false;
        // Each model move is a fresh stroke from the canvas center. Repeating
        // a stroke can turn indefinitely. Clicks and wheel events don't turn.
        if (mode == "running")
            delta = relativeMove ? pos - QPoint(W / 2, H / 2) : QPoint();
        motion(*target, pos, delta);
        return true;
    }
    for (auto it = layers.crbegin(); it != layers.crend(); ++it) {
        auto *s = it->view->surface();
        if (!s || !it->bounds.contains(pos)) continue;
        const QPoint local = pos - it->bounds.topLeft();
        if (!s->inputRegionContains(local)) continue;
        motion(*it, pos, delta);
        return true;
    }
    return false;
}

void Workspace::releaseInput()
{
    if (!server || !server->defaultSeat()) return;
    auto *seat = server->defaultSeat();
    if (held != Qt::NoButton) seat->sendMouseReleaseEvent(held);
    held = Qt::NoButton;
    for (int k : std::as_const(heldKeys)) seat->sendKeyEvent(k, false);
    heldKeys.clear();
    seat->setMouseFocus(nullptr);
    lastSample = {-1, -1};
}

void Workspace::mousePressEvent(QMouseEvent *e)
{
    DesktopInputRouter router;
    if (!router.isPrimaryButton(e->button()) && !router.isContextButton(e->button())) return;
    takeover();
    if (mode != "manual" || held != Qt::NoButton || !point(guestPoint(e->position()))) return;
    held = e->button();
    server->defaultSeat()->sendMousePressEvent(held);
}

void Workspace::mouseMoveEvent(QMouseEvent *e)
{
    if (mode == "manual") point(guestPoint(e->position()));
}

void Workspace::hoverMoveEvent(QHoverEvent *e)
{
    if (mode == "manual") point(guestPoint(e->position()));
}

void Workspace::mouseReleaseEvent(QMouseEvent *e)
{
    if (mode == "manual" && held == e->button()) {
        server->defaultSeat()->sendMouseReleaseEvent(held);
        held = Qt::NoButton;
    }
}

void Workspace::wheelEvent(QWheelEvent *e)
{
    takeover();
    if (mode == "manual" && point(guestPoint(e->position())))
        server->defaultSeat()->sendMouseWheelEvent(Qt::Vertical, e->angleDelta().y());
}

void Workspace::keyPressEvent(QKeyEvent *e)
{
    if (mode == "manual" && ready() && !e->isAutoRepeat()) {
        heldKeys.insert(e->key());
        server->defaultSeat()->sendFullKeyEvent(e);
    }
}

void Workspace::keyReleaseEvent(QKeyEvent *e)
{
    if (mode == "manual" && ready() && !e->isAutoRepeat() && heldKeys.remove(e->key()))
        server->defaultSeat()->sendFullKeyEvent(e);
}

void Workspace::focusOutEvent(QFocusEvent *e)
{
    releaseInput();
    QQuickPaintedItem::focusOutEvent(e);
}

void Workspace::sendKey(int key, Qt::KeyboardModifiers modifiers)
{
    QKeyEvent down(QEvent::KeyPress, key, modifiers), up(QEvent::KeyRelease, key, modifiers);
    server->defaultSeat()->sendFullKeyEvent(&down);
    server->defaultSeat()->sendFullKeyEvent(&up);
}

void Workspace::connectBrowser()
{
    native.setSocketOptions(QLocalServer::UserAccessOption);
    if (!native.listen(directory.filePath("browser.sock"))) return fail(tr("无法建立浏览器通道"));
    connect(&native,&QLocalServer::newConnection,this,[this] {
        auto *s=native.nextPendingConnection();
        if (extension) { s->deleteLater(); return; }
        extension=s;
        s->setReadBufferSize(1024*1024+1);
        connect(s,&QLocalSocket::disconnected,this,[this,s] {
            if (extension==s) extension=nullptr;
            s->deleteLater();
        });
        connect(s,&QLocalSocket::readyRead,this,[this,s] {
            while (s->canReadLine()) {
                const auto msg=QJsonDocument::fromJson(s->readLine()).object();
                if (!waiting || msg["seq"].toInt()!=requestNumber) continue;
                waiting=false;
                if (controlEpoch!=generation || mode!="running") reply({{"error","Control changed"}});
                else if (msg.contains("error")) reply({{"error",msg["error"]}});
                else if (msg["data"].toObject()["manual"].toBool()) {
                    takeover();
                    reply({{"error","敏感操作未执行，请在主机预览中检查并手动完成"}});
                } else reply({{"browser",msg["data"]}});
            }
        });
    });
}

void Workspace::sendBrowser(QJsonObject r)
{
    if (!extension) return reply({{"error","Plafox bridge starting"}});
    if (waiting) return reply({{"error","Plafox busy"}});
    waiting=true;
    controlEpoch=generation;
    r["seq"]=++requestNumber;
    extension->write(QJsonDocument(r).toJson(QJsonDocument::Compact)+'\n');
    QTimer::singleShot(5600,this,[this,n=requestNumber] {
        if (!waiting || n!=requestNumber) return;
        waiting=false;
        reply({{"error","Plafox response timed out"}});
    });
}

void Workspace::receive()
{
    while (channel.canReadLine()) {
        const auto request = QJsonDocument::fromJson(channel.readLine()).object();
        handle(request);
    }
    if (channel.bytesAvailable() > 65536) stop();
}

void Workspace::reply(QJsonObject result)
{
    result.insert("state", mode);
    result.insert("ready", ready());
    if (pointerCapture) result.insert("pointerLocked", pointerLocked);
    result.insert("native",bool(extension));
    result.insert("width",W); result.insert("height",H);
    result.insert("profile",profileMode());
    result.insert("generation", generation);
    if (!failure.isEmpty()) result.insert("error", failure);
    channel.write(QJsonDocument(result).toJson(QJsonDocument::Compact) + '\n');
}

void Workspace::handle(const QJsonObject &r)
{
    const auto op = r["op"].toString();
    if (op == "status") return reply({});
    // Private lifecycle message from the launcher, never a model tool. Check
    // ownership and close in the same GUI event, even before the first frame.
    if (op == "finish_turn") {
        if (shared() || (mode != "running" && mode != "failed")) return reply({});
        transition("closed");
        reply({});
        channel.flush();
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        return;
    }
    if (mode != "running" || !ready() || !server->defaultSeat()->keyboardFocus())
        return reply({{"error","Wait for local approval, resume and a visible guest window."}});
    if (op=="browser_pause") { pause(); return reply({}); }
    if (op=="browser_resize") {
        W=qBound(720,r["width"].toInt(),1440);
        H=qBound(480,r["height"].toInt(),960);
        for (const auto &l: layers)
            if (l.xdg && l.xdg->toplevel()) l.xdg->toplevel()->sendMaximized({W,H});
        emit stateChanged();
        ++generation;
        return reply({});
    }
    if (op.startsWith("browser_") && op!="browser_view") return sendBrowser(r);
    if (op == "close") {
        if (r["generation"].toInt(-1) != generation) return reply({{"error","Take a new screenshot first"}});
        transition("closed");
        reply({});
        channel.flush();
        QTimer::singleShot(100,qApp,&QCoreApplication::quit);
        return;
    }
    if (op == "screenshot" || op=="browser_view") {
        if (op=="browser_view" && r["frame"].toInt(-1)==frameId && r["generation"].toInt(-1)==generation)
            return reply({{"frame",frameId}});
        if (encoding) return reply({{"error","Busy"}});
        encoding = true;
        // The worker owns a snapshot. Only the GUI thread may release a reply,
        // and a pause, a focus change or a takeover invalidates it.
        encoder.start([this, snapshot = frame, epoch = generation, number=frameId] {
            QByteArray png;
            QBuffer out(&png);
            out.open(QIODevice::WriteOnly);
            snapshot.save(&out,"PNG");
            const QByteArray data = png.toBase64();
            QMetaObject::invokeMethod(this, [this, epoch, data,number]{
                encoding = false;
                if (epoch != generation || data.isEmpty()) reply({{"error","Frame invalidated"}});
                else reply({{"frame",number},{"image",QString::fromLatin1(data)}});
            }, Qt::QueuedConnection);
        });
        return;
    }
    if (r["generation"].toInt(-1) != generation)
        return reply({{"error","Control changed. Take a new screenshot before acting."}});
    if (op == "click" || op == "move" || op == "scroll" || op == "drag") {
        const QPoint start(r["x"].toInt(-1), r["y"].toInt(-1));
        if (!point(start, op == "move"))
            return reply({{"error","Outside the guest window"}});
        auto *seat = server->defaultSeat();
        if (op == "click") {
            const auto button = r["button"] == "right" ? Qt::RightButton : Qt::LeftButton;
            seat->sendMousePressEvent(button);
            seat->sendMouseReleaseEvent(button);
        } else if (op == "drag") {
            const QPoint end(r["to_x"].toInt(-1), r["to_y"].toInt(-1));
            auto *view = seat->mouseFocus();
            auto *target = view ? layer(view->surface()) : nullptr;
            if (!target || !frame.rect().contains(end) || !target->bounds.contains(end))
                return reply({{"error","Drag must stay on one surface"}});
            seat->sendMousePressEvent(Qt::LeftButton);
            for (int i = 1; i <= 12; ++i) {
                const QPointF pos = start + QPointF(end - start) * (i / 12.0);
                motion(*target, pos, pos - lastSample);
            }
            seat->sendMouseReleaseEvent(Qt::LeftButton);
        } else if (op == "scroll") {
            seat->sendMouseWheelEvent(Qt::Vertical, qBound(-10, r["steps"].toInt(), 10) * 120);
        }
    } else if (op == "type") {
        const auto text = r["text"].toString();
        if (text.isEmpty() || text.size() > 4096) return reply({{"error","Invalid text length"}});
        QMimeData selection;
        selection.setText(text);
        selection.setData("text/plain;charset=utf-8", text.toUtf8());
        server->overrideSelection(&selection);
        sendKey(Qt::Key_V, Qt::ControlModifier);
    } else if (op == "key") {
        const auto keys = QKeySequence::fromString(r["key"].toString(), QKeySequence::PortableText);
        if (keys.count() != 1 || !server->defaultSeat()->keyboard()->keyToScanCode(keys[0].key()))
            return reply({{"error","Unknown key"}});
        sendKey(keys[0].key(), keys[0].keyboardModifiers());
    } else return reply({{"error","Unknown action"}});
    reply({{"sent",true}});
}
