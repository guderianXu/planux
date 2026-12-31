// Loaded by the compositor only when the administrator enables remote desktop.
#include <QLocalServer>
#include <QLocalSocket>
#include <QQuickWindow>
#include <QGuiApplication>
#include <QPointer>
#include <QTimer>
#include <QKeyEvent>
#include <QImage>
#include <QCoreApplication>
#include <QFile>
#include <xkbcommon/xkbcommon.h>
#include <sys/socket.h>
#include <functional>
#include <unistd.h>
#include <memory>
#include "media.h"

using Capture = std::function<bool(std::function<void(QImage)>)>;
using Output = std::function<bool(QSize)>;

static struct {
    QPointer<QObject> owner;
    std::function<bool(std::function<void()>)> begin;
    std::function<void()> end;
} seat;

extern "C" Q_DECL_EXPORT void planux_remote_seat_v1(QObject *owner,
        std::function<bool(std::function<void()>)> begin, std::function<void()> end) {
    seat={owner,std::move(begin),std::move(end)};
}

// This hook exists only in the physical QPA process. Never sample the
// ordinary scene while the lock owns the display.
static struct {
    QPointer<QObject> owner;
    std::function<bool()> locked;
    std::function<QImage(QSize)> render;
    std::function<void(const QKeyEvent &)> input;
    std::function<void()> activity;
} lockScreen;

extern "C" Q_DECL_EXPORT void planux_remote_lock_v2(QObject *owner, std::function<bool()> locked,
        std::function<QImage(QSize)> render, std::function<void(const QKeyEvent &)> input,
        std::function<void()> activity) {
    lockScreen={owner,std::move(locked),std::move(render),std::move(input),std::move(activity)};
}

// Optional compositor layout policy. Called on the GUI thread only for the
// private offscreen desktop, never for the greeter or physical-seat takeover.
static std::function<QSize(QSize)> remoteLayout;
extern "C" Q_DECL_EXPORT void planux_remote_layout_v1(decltype(remoteLayout) layout)
{
    remoteLayout=std::move(layout);
}

class RemoteDisplay : public QObject {
    std::unique_ptr<Media> media;
    QPointer<QQuickWindow> window;
    QObject *registry;
    Capture capture;
    Output greeterLayout;
    Output redirect;
    bool exclusive = false;
    QVariant physicalDisplays, physicalOutputs;
    QSize original;
    void setLayout(const QVariant &displays,const QVariant &outputs) {
        qApp->setProperty("planuxDisplays", displays);
        qApp->setProperty("planuxOutputs", outputs);
        window->setProperty("planuxDisplays", displays);
        window->setProperty("planuxOutputs", outputs);
    }
    void restore() {
        if (!exclusive) return;
        exclusive=false;
        if (window) {
            qApp->setProperty("planuxDisplays", physicalDisplays);
            qApp->setProperty("planuxOutputs", physicalOutputs);
            redirect({});
            if (window->size()!=original) window->resize(original);
            setLayout(physicalDisplays,physicalOutputs);
        }
        if (stream && stream->state()==QLocalSocket::ConnectedState) stream->abort();
    }
    bool takeover(QLocalSocket *s, QSize requested) {
        if (!seat.owner || !window || exclusive || !redirect) return false;
        original=window->size();
        physicalDisplays=qApp->property("planuxDisplays");
        physicalOutputs=qApp->property("planuxOutputs");
        QPointer<RemoteDisplay> self(this);
        if (!seat.begin([self]{ if (self) self->restore(); })) return false;
        exclusive=true;
        if (!resizeOutput(requested)) { seat.end(); return false; }
        return s->write("OK\n",3)==3;
    }
    bool resizeOutput(QSize requested) {
        if (size.isValid() && qEnvironmentVariable("PLAOS_DESKTOP_RENDER_MODE")!="software-raster")
            redirect({});
        size=requested;
        auto output=physicalOutputs.toList().value(0).toMap();
        if(output.value("name").toString().isEmpty()) output["name"]="RDP";
        output["x"]=0; output["y"]=0; output["scale"]=1.; output["primary"]=true;
        output["width"]=output["pixelWidth"]=size.width();
        output["height"]=output["pixelHeight"]=size.height();
        output["rotation"]=0; output["refreshHz"]=60.;
        const QVariantList displays{QRect(QPoint(),size)};
        const QVariantList outputs{output};
        qApp->setProperty("planuxDisplays",displays);
        qApp->setProperty("planuxOutputs",outputs);
        if (qEnvironmentVariable("PLAOS_DESKTOP_RENDER_MODE")=="software-raster")
            window->resize(size);
        else if (!redirect(size)) return false;
        setLayout(displays,outputs);
        return allowed() && window->size()==size;
    }
    QLocalServer server;
    QPointer<QLocalSocket> stream;
    QTimer watchdog;
    Qt::MouseButtons buttons;
    QPointF pos;
    QPoint wirePos;
    bool hasPointerPosition = false;
    QSize size;
    bool waiting = false;
    xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    xkb_keymap *map = ctx ? xkb_keymap_new_from_names(ctx,nullptr,XKB_KEYMAP_COMPILE_NO_FLAGS) : nullptr;
    xkb_state *keys = nullptr;
    QSet<unsigned> held;
    bool login = false, locked = false;
    bool isLocked() const { return lockScreen.owner && lockScreen.locked(); }
    bool allowed() const {
        if (redirect) return window && seat.owner && exclusive && registry->property("ordinaryAccessAllowed").toBool();
        if (!window || !registry || locked != isLocked()) return false;
        if (locked || login) return access("/etc/planux-rdp/console",F_OK)==0;
        return registry->property("ordinaryAccessAllowed").toBool();
    }
    void sendKey(QKeyEvent &e) {
        if(!allowed()) return;
        if(locked) lockScreen.input(e);
        else QCoreApplication::sendEvent(window,&e);
    }
    Qt::KeyboardModifiers mods() const {
        Qt::KeyboardModifiers result;
        if (xkb_state_mod_name_is_active(keys,"Shift",XKB_STATE_MODS_EFFECTIVE)>0) result |= Qt::ShiftModifier;
        if (xkb_state_mod_name_is_active(keys,"Control",XKB_STATE_MODS_EFFECTIVE)>0) result |= Qt::ControlModifier;
        if (xkb_state_mod_name_is_active(keys,"Mod1",XKB_STATE_MODS_EFFECTIVE)>0) result |= Qt::AltModifier;
        if (xkb_state_mod_name_is_active(keys,"Mod4",XKB_STATE_MODS_EFFECTIVE)>0) result |= Qt::MetaModifier;
        return result;
    }
    void keyboard(unsigned code, bool down) {
        bool repeat = down && held.contains(code);
        if (!down && !held.contains(code)) return;
        if (down) held.insert(code); else held.remove(code);
        // Plaos uses Caps Lock to switch input sources. Match the native
        // keyboard backend so the RDP keymap cannot also latch uppercase.
        const bool caps = xkb_state_key_get_one_sym(keys,code) == XKB_KEY_Caps_Lock;
        if (!repeat && !caps) xkb_state_update_key(keys,code, down ? XKB_KEY_DOWN : XKB_KEY_UP);
        unsigned sym = xkb_state_key_get_one_sym(keys,code);
        char text[64]{};
        if (!caps) xkb_state_key_get_utf8(keys,code,text,sizeof text);
        static const QHash<unsigned,int> special{
            {XKB_KEY_Caps_Lock,Qt::Key_CapsLock},
            {XKB_KEY_BackSpace,Qt::Key_Backspace},{XKB_KEY_Tab,Qt::Key_Tab},{XKB_KEY_Return,Qt::Key_Return},
            {XKB_KEY_Escape,Qt::Key_Escape},{XKB_KEY_Delete,Qt::Key_Delete},{XKB_KEY_Insert,Qt::Key_Insert},
            {XKB_KEY_Left,Qt::Key_Left},{XKB_KEY_Right,Qt::Key_Right},{XKB_KEY_Up,Qt::Key_Up},
            {XKB_KEY_Down,Qt::Key_Down},{XKB_KEY_Home,Qt::Key_Home},{XKB_KEY_End,Qt::Key_End},
            {XKB_KEY_Page_Up,Qt::Key_PageUp},{XKB_KEY_Page_Down,Qt::Key_PageDown},
            {XKB_KEY_Shift_L,Qt::Key_Shift},{XKB_KEY_Shift_R,Qt::Key_Shift},{XKB_KEY_Control_L,Qt::Key_Control},
            {XKB_KEY_Control_R,Qt::Key_Control},{XKB_KEY_Alt_L,Qt::Key_Alt},{XKB_KEY_Alt_R,Qt::Key_Alt},
            {XKB_KEY_Super_L,Qt::Key_Meta},{XKB_KEY_Super_R,Qt::Key_Meta}};
        int key = special.value(sym,xkb_keysym_to_utf32(xkb_keysym_to_upper(sym)));
        if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F12) key = Qt::Key_F1 + sym - XKB_KEY_F1;
        QKeyEvent e(down?QEvent::KeyPress:QEvent::KeyRelease,key,mods(),code,sym,
                    xkb_state_serialize_mods(keys,XKB_STATE_MODS_EFFECTIVE),QString::fromUtf8(text),repeat);
        sendKey(e);
    }
    void mouse(Qt::MouseButton button, bool down) {
        if(locked || !allowed()) return;
        if (down) buttons |= button; else buttons &= ~button;
        QMouseEvent e(!button ? QEvent::MouseMove : down ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease,
                      pos,window->mapToGlobal(pos),button,buttons,mods());
        QCoreApplication::sendEvent(window,&e);
    }
    void frame(QLocalSocket *s) {
        if (locked) {
            auto image=lockScreen.render(size);
            waiting=false;
            if (image.isNull() || s->write(reinterpret_cast<const char*>(image.constBits()),
                    image.sizeInBytes())!=image.sizeInBytes()) s->abort();
            return;
        }
        QPointer<QLocalSocket> guard(s);
        QPointer<RemoteDisplay> self(this);
        auto complete=[self,guard](QImage image) {
            if (!self || !guard || guard != self->stream) return;
            self->waiting = false;
            if (self->locked || !self->allowed() || image.isNull()) { guard->abort(); return; }
            if (self->exclusive && image.size()!=self->size) { guard->abort(); return; }
            if (image.size()!=self->size) {
                if (remoteLayout && !self->login && self->media && self->media->stageScaled(image,self->size)) {
                    if (guard->write("B",1)!=1) guard->abort();
                    return;
                }
                image=image.scaled(self->size,Qt::IgnoreAspectRatio,
                    remoteLayout && !self->login ? Qt::SmoothTransformation : Qt::FastTransformation);
            }
            const char marker=self->media ? self->media->stage(image) : 0;
            if (marker) {
                if (guard->write(&marker,1)!=1) guard->abort();
                return;
            }
            image=image.convertToFormat(QImage::Format_RGB32);
            // Wayland SHM rows may carry alignment padding. The peer reads
            // exactly width * height * 4 bytes before asking for a new frame.
            if (image.bytesPerLine()!=image.width()*4) image=image.copy();
            if (image.isNull() || image.sizeInBytes()!=qsizetype(self->size.width())*self->size.height()*4) {
                guard->abort();
                return;
            }
            if (guard->write(reinterpret_cast<const char*>(image.constBits()),image.sizeInBytes()) != image.sizeInBytes())
                guard->abort();
        };
        auto target=media ? media->target(size) : QImage();
        if (!target.isNull() && directCapture(std::move(target),[self,guard,complete](QImage image){
            if (image.isNull() && self && guard && guard==self->stream && self->media &&
                    !self->locked && self->allowed()) {
                self->media->disableDirect();
                self->frame(guard);
                return;
            }
            complete(std::move(image));
        })) return;
        if (!capture(complete)) {
            QTimer::singleShot(35,s,[this,guard]{
                if (guard && guard==stream && allowed()) frame(guard);
            });
        }
    }
    bool command(QLocalSocket *s, const QByteArray &line) {
        unsigned f,x,y;
        if(redirect && !exclusive)
            return sscanf(line.constData(),"T %u %u",&x,&y)==2 && x>=640 && y>=480 &&
                x<=4096 && y<=2160 && takeover(s,QSize(x,y));
        if(!allowed()) return false;
        const bool files=line=="S\n" || line=="T\n";
        if ((files || line=="V\n" || line=="B\n" || line=="P\n") && !media && !waiting) {
            if (login || locked) return s->write("N",1)==1;
            media=std::make_unique<Media>(this,exclusive,[this]{
                return stream && !login && !locked && allowed();
            });
            return media->start(int(s->socketDescriptor()),line!="V\n",line=="P\n" || line=="S\n",files);
        }
        if (sscanf(line.constData(),"F %u %u",&x,&y)==2) {
            if(waiting || s->bytesToWrite() || x<640 || y<480 || x>4096 || y>2160) return false;
            if(exclusive && size!=QSize(x,y) && !resizeOutput(QSize(x,y))) return false;
            if(login && greeterLayout && size!=QSize(x,y)) greeterLayout(QSize(x,y));
            size=QSize(x,y);
            if (!login && !exclusive && !locked && QGuiApplication::platformName()==QStringLiteral("offscreen")) {
                const QSize logical=remoteLayout ? remoteLayout(size) : size;
                if (logical.isEmpty()) return false;
                if (window->size()!=logical) window->resize(logical);
            }
            waiting=true;
            frame(s);
            return true;
        }
        char kind;
        if(sscanf(line.constData(),"%c %u %u %u",&kind,&f,&x,&y)!=4 || f>65535 || x>65535 || y>65535) return false;
        // Frame polling and keepalives must never reset the physical idle timer.
        if(lockScreen.owner && !locked && !exclusive && (kind=='M' || kind=='K' || kind=='U')) lockScreen.activity();
        if(kind=='K') {
            static const QHash<unsigned,unsigned> extended{{28,96},{29,97},{53,98},{55,99},{56,100},
                {71,102},{72,103},{73,104},{75,105},{77,106},{79,107},{80,108},{81,109},
                {82,110},{83,111},{91,125},{92,126},{93,127}};
            unsigned key = f & 0x100 ? extended.value(x) : x;
            if (key && key<128) keyboard(key+8,!(f & 0x8000));
        } else if(kind=='U') {
            QKeyEvent e(f&0x8000?QEvent::KeyRelease:QEvent::KeyPress,0,mods(),QString(QChar(ushort(x))));
            sendKey(e);
        } else if(kind=='M' && !locked && size.isValid()) {
            const bool wheel = f & 0x600;
            // RDP wheel packets need not carry pointer coordinates. Route them
            // to the last move/button position, not to the packet's dummy (0,0).
            if (!wheel || !hasPointerPosition) {
                wirePos=QPoint(int(x),int(y));
                hasPointerPosition = !wheel;
            }
            // Reproject even a stationary pointer when the desktop scale changes.
            pos=QPointF(qMin(wirePos.x(),size.width()-1)*double(window->width())/size.width(),
                        qMin(wirePos.y(),size.height()-1)*double(window->height())/size.height());
            if (wheel) {
                int d=int(f&511)-(f&256?512:0);
                QWheelEvent e(pos,window->mapToGlobal(pos),{},f&1024?QPoint(d,0):QPoint(0,d),buttons,mods(),Qt::NoScrollPhase,false);
                QCoreApplication::sendEvent(window,&e);
            } else mouse(f&4096?Qt::LeftButton:f&8192?Qt::RightButton:f&16384?Qt::MiddleButton:Qt::NoButton,f&32768);
        }
        return true;
    }
public:
    RemoteDisplay(QQuickWindow *w,QObject *r,Capture cb,bool greeter=false,Output out={},Output layout={}):QObject(r),window(w),registry(r),capture(std::move(cb)),greeterLayout(std::move(layout)),redirect(std::move(out)),login(greeter) {
        if(!map) return;
        connect(&watchdog,&QTimer::timeout,this,[this]{ if(stream && (!redirect || exclusive) && !allowed()) stream->abort(); });
        connect(&server,&QLocalServer::newConnection,this,[this]{
            while(auto *s=server.nextPendingConnection()) {
                if (!stream) locked=!redirect && isLocked();
                // Only the dedicated unprivileged build serves a private desktop.
                // System, greeter and takeover sockets still require the root broker.
                uid_t brokerUid = 0;
#ifdef PLANUX_RDP_USER_SESSION
                if (getuid() == 0 || redirect || login || locked) {
                    s->abort();
                    s->deleteLater();
                    continue;
                }
                brokerUid = getuid();
#endif
                ucred peer{};
                socklen_t len=sizeof peer;
                if (stream || (!redirect && !allowed()) || getsockopt(s->socketDescriptor(),SOL_SOCKET,SO_PEERCRED,&peer,&len) ||
                    peer.uid!=brokerUid || !(keys=xkb_state_new(map))) { s->abort(); s->deleteLater(); continue; }
                stream=s;
                s->setReadBufferSize(16384);
                watchdog.start(50);
                connect(s,&QLocalSocket::disconnected,this,[this,s]{
                    watchdog.stop();
                    if(allowed() && !locked) {
                        const auto pressed=held;
                        for(auto code:pressed) keyboard(code,false);
                        for(auto btn:{Qt::LeftButton,Qt::MiddleButton,Qt::RightButton}) if(buttons & btn) mouse(btn,false);
                    }
                    if (login && greeterLayout && size.isValid()) greeterLayout({});
                    hasPointerPosition = false;
                    buttons={}; held.clear(); size={}; waiting=false;
                    xkb_state_unref(keys); keys=nullptr;
                    stream=nullptr; s->deleteLater();
                    media.reset();
                    if (exclusive && seat.owner) seat.end();
                });
                auto processCommands=[this,s]{
                    while(stream==s && s->canReadLine()) {
                        if(!command(s,s->readLine(80))) { s->abort(); return; }
                    }
                    if(s->bytesAvailable()>80) s->abort();
                };
                connect(s,&QLocalSocket::readyRead,this,processCommands);
                if (s->bytesAvailable()) processCommands();
            }
        });
        const auto path=qEnvironmentVariable("XDG_RUNTIME_DIR")+
            (redirect ? "/planux-takeover.sock" : "/planux-rdp.sock");
        const bool independent = !login && !redirect
            && QGuiApplication::platformName()==QStringLiteral("offscreen");
        if (independent) {
            // The private compositor already holds the runtime lease and
            // verified stale sockets. Bind directly: Qt's UserAccessOption
            // publishes by rename, which could replace a competing listener.
            if (!server.listen(path) || !QFile::setPermissions(path, QFile::ReadOwner
                    | QFile::WriteOwner | QFile::ExeOwner)) {
                qCritical()<<"Cannot publish private RDP display:"<<server.errorString();
                server.close();
                // Do not leave the broker waiting for a live but unreachable desktop.
                QTimer::singleShot(0, this, [] { QCoreApplication::exit(4); });
            }
        } else {
            server.setSocketOptions(QLocalServer::UserAccessOption);
            QLocalServer::removeServer(path);
            if (!server.listen(path)) qWarning()<<"Remote display:"<<server.errorString();
        }
    }
    ~RemoteDisplay() override {
        // Accepted sockets are children of server. Its destructor can emit
        // disconnected after the keyboard state and watchdog are gone.
        // A retiring compositor must not dispatch synthetic input or layout
        // callbacks into its partially destroyed window.
        server.close();
        if (stream) {
            QObject::disconnect(stream, nullptr, this, nullptr);
            stream->abort();
        }
        if(keys) xkb_state_unref(keys);
        if(map) xkb_keymap_unref(map);
        if(ctx) xkb_context_unref(ctx);
    }
};
extern "C" Q_DECL_EXPORT void planux_remote_attach_v2(QQuickWindow *w,QObject *r,Capture cb,Output out) {
    new RemoteDisplay(w,r,cb);
    if (seat.owner) new RemoteDisplay(w,r,std::move(cb),false,std::move(out));
}

// V2 uses the single greeter surface before it is scaled to the panel.
// An empty layout releases the remote size on disconnect.
extern "C" Q_DECL_EXPORT void planux_remote_greeter_v2(QQuickWindow *w,Capture capture,Output layout) {
    new RemoteDisplay(w,w,std::move(capture),true,{},std::move(layout));
}
extern "C" Q_DECL_EXPORT void planux_remote_greeter_v1(QQuickWindow *w) {
    new RemoteDisplay(w,w,[w](auto done) {
        done(w->grabWindow());
        return true;
    },true);
}
