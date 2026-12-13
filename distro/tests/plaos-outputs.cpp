// Real libwayland client/server round trips on a private socket, without KMS.
#include "native_outputs.h"
#include "fractional-scale-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include <QGuiApplication>
#include <QWindow>
#include <QWaylandCompositor>
#include <QWaylandOutput>
#include <QWaylandSurface>
#include <QTemporaryFile>
#include <wayland-client.h>
#include <wayland-server-core.h>
#include <sys/socket.h>
#include <poll.h>
#include <cassert>

namespace {
struct Output {
    uint32_t id;
    wl_output *handle;
    zxdg_output_v1 *xdg = nullptr;
    QString name;
    QRect rect;
    int scale = 0, transform = 0;
};
struct Client {
    wl_compositor *compositor = nullptr;
    wl_shm *shm = nullptr;
    wp_fractional_scale_manager_v1 *scales = nullptr;
    zxdg_output_manager_v1 *logical = nullptr;
    QHash<uint32_t,Output *> outputs;
    int scale = 0;
    int entered = 0, left = 0;
    wp_viewporter *viewport = nullptr;
};
const wl_registry_listener registryListener{
    [](void *data, wl_registry *r, uint32_t id, const char *type, uint32_t version) {
        auto &c = *static_cast<Client *>(data);
        auto bind = [&](const wl_interface *interface, int maximum) {
            return wl_registry_bind(r, id, interface, qMin(uint32_t(maximum), version));
        };
        if (!strcmp(type,"wl_output")) {
            auto *o = new Output{id, static_cast<wl_output *>(bind(&wl_output_interface,2))};
            c.outputs.insert(id, o);
            static const wl_output_listener listener{
                [](void *data, wl_output *, int, int, int, int, int, const char *, const char *, int t) {
                    static_cast<Output *>(data)->transform = t;
                }, [](void *,wl_output *,uint32_t,int,int,int){}, [](void *,wl_output *){},
                [](void *data,wl_output *,int scale){static_cast<Output *>(data)->scale = scale;}};
            wl_output_add_listener(o->handle, &listener, o);
        } else if (!strcmp(type,"wl_compositor")) c.compositor = static_cast<wl_compositor *>(bind(&wl_compositor_interface,4));
        else if (!strcmp(type,"wl_shm")) c.shm = static_cast<wl_shm *>(bind(&wl_shm_interface,1));
        else if (!strcmp(type,"wp_viewporter")) c.viewport = static_cast<wp_viewporter *>(bind(&wp_viewporter_interface,1));
        else if (!strcmp(type,"wp_fractional_scale_manager_v1"))
            c.scales = static_cast<wp_fractional_scale_manager_v1 *>(bind(&wp_fractional_scale_manager_v1_interface,1));
        else if (!strcmp(type,"zxdg_output_manager_v1"))
            c.logical = static_cast<zxdg_output_manager_v1 *>(bind(&zxdg_output_manager_v1_interface,3));
    },
    [](void *data, wl_registry *, uint32_t id) {
        if (auto *o = static_cast<Client *>(data)->outputs.take(id)) {
            if (o->xdg) zxdg_output_v1_destroy(o->xdg);
            wl_output_destroy(o->handle);
            delete o;
        }
    }
};
QVariantMap spec(QString name, int x, int width, double scale, int angle)
{
    return {{"name",name},{"primary",x == 0},{"x",x},{"y",0},{"width",width},{"height",1080},
            {"pixelWidth",angle ? 1620 : 1920},{"pixelHeight",1080},
            {"scale",scale},{"rotation",angle},{"refreshHz",60}};
}
}

int main(int argc,char **argv)
{
    QGuiApplication app(argc, argv);
    QWaylandCompositor server;
    server.setSocketName("plaos-test");
    server.create();
    QWaylandOutput canvas(&server, nullptr);
    canvas.setSizeFollowsWindow(false);
    struct Filter { const void *canvas; qint64 shell; };
    Filter filter{NativeOutputs::binding(&canvas), app.arguments().contains("--shell") ? app.applicationPid() : 0};
    wl_display_set_global_filter(server.display(), [](const wl_client *c,const wl_global *g,void *v) {
        auto *f = static_cast<Filter *>(v);
        return NativeOutputs::visible(c,g,f->canvas,f->shell);
    },&filter);
    QRect geometry(10,10,100,100);
    NativeOutputs outputs(&server,&canvas,nullptr,[&](QWaylandSurface *) { return geometry; });
    auto a = spec("card0-eDP-1",0,1920,1,0);
    auto b = spec("card1-DP-1",1920,720,1.5,90);
    outputs.apply({a,b});
    QWindow sceneWindow;
    auto *privateOutput = NativeOutputs::createSceneOutput(&server,&sceneWindow);
    assert(server.outputFor(&sceneWindow)==privateOutput);
    int fd[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,fd));
    assert(wl_client_create(server.display(),fd[0]));
    auto *client = wl_display_connect_to_fd(fd[1]);
    auto pump = [&] {
        for (int i=0;i<6;++i) {
            QCoreApplication::processEvents();
            wl_display_flush(client);
            wl_event_loop_dispatch(wl_display_get_event_loop(server.display()),0);
            wl_display_flush_clients(server.display());
            pollfd p{fd[1],POLLIN,0};
            if (poll(&p,1,0)>0) assert(wl_display_dispatch(client)>=0);
        }
    };
    Client c;
    auto *registry = wl_display_get_registry(client);
    wl_registry_add_listener(registry,&registryListener,&c);
    pump();
    assert(c.outputs.size()==(filter.shell ? 1 : 2) && c.logical && c.scales && c.viewport && c.shm && c.compositor);
    for (auto *o : c.outputs) {
        o->xdg = zxdg_output_manager_v1_get_xdg_output(c.logical, o->handle);
        static const zxdg_output_v1_listener listener{
            [](void *p,zxdg_output_v1 *,int x,int y){static_cast<Output *>(p)->rect.moveTo(x,y);},
            [](void *p,zxdg_output_v1 *,int w,int h){static_cast<Output *>(p)->rect.setSize({w,h});},
            [](void *,zxdg_output_v1 *){},
            [](void *p,zxdg_output_v1 *,const char *s){static_cast<Output *>(p)->name=s;},
            [](void *,zxdg_output_v1 *,const char *){}};
        zxdg_output_v1_add_listener(o->xdg,&listener,o);
    }
    pump();
    if (filter.shell) {
        const auto *only = c.outputs.constBegin().value();
        assert(only->name=="Planux-Desktop" && only->rect==QRect(0,0,2640,1080));
        outputs.apply({a}); pump();
        assert(c.outputs.size()==1 && only->rect==QRect(0,0,1920,1080));
        delete privateOutput;
        wl_display_disconnect(client);
        QCoreApplication::processEvents();
        qDeleteAll(c.outputs);
        qInfo("Owned Shell sees one resizing desktop canvas");
        return 0;
    }
    bool sawExternal = false;
    for (auto *o : c.outputs) if (o->name=="card1-DP-1") {
        assert(o->rect==QRect(1920,0,720,1080) && o->scale==2 && o->transform==WL_OUTPUT_TRANSFORM_270);
        sawExternal = true;
    }
    assert(sawExternal);
    auto *s = wl_compositor_create_surface(c.compositor);
    auto *fractional = wp_fractional_scale_manager_v1_get_fractional_scale(c.scales,s);
    static const wp_fractional_scale_v1_listener scaleListener{
        [](void *data,wp_fractional_scale_v1 *,uint32_t scale){static_cast<Client *>(data)->scale=scale;}};
    wp_fractional_scale_v1_add_listener(fractional,&scaleListener,&c);
    static const wl_surface_listener surfaceListener{
        [](void *p,wl_surface *,wl_output *){++static_cast<Client *>(p)->entered;},
        [](void *p,wl_surface *,wl_output *){++static_cast<Client *>(p)->left;}};
    wl_surface_add_listener(s,&surfaceListener,&c);
    QTemporaryFile file;
    assert(file.open() && file.resize(130000));
    auto *pool = wl_shm_create_pool(c.shm,file.handle(),130000);
    auto *buf = wl_shm_pool_create_buffer(pool,0,100,100,400,WL_SHM_FORMAT_ARGB8888);
    wl_surface_attach(s,buf,0,0);
    wl_surface_commit(s);
    pump();
    assert(c.scale==120 && c.entered==1);
    int completed = 0;
    auto requestFrame = [&] {
        static const wl_callback_listener done{
            [](void *p,wl_callback *cb,uint32_t){ ++*static_cast<int *>(p); wl_callback_destroy(cb); }};
        wl_callback_add_listener(wl_surface_frame(s), &done, &completed);
        wl_surface_commit(s); pump();
    };
    requestFrame();
    outputs.startFrame("card0-eDP-1");
    requestFrame();
    outputs.finishFrame("card1-DP-1"); pump();
    assert(!completed);
    outputs.finishFrame("card0-eDP-1"); pump();
    assert(completed==1);
    geometry.moveLeft(1900);
    outputs.updateSurfaces(); pump();
    assert(c.scale==180 && c.entered==2 && !c.left);
    geometry.moveLeft(2000);
    outputs.updateSurfaces(); pump();
    assert(c.left==1 && c.scale==180);
    outputs.startFrame("card1-DP-1");
    outputs.finishFrame("card1-DP-1"); pump();
    assert(completed==2);
    auto *viewport = wp_viewporter_get_viewport(c.viewport, s);
    auto *dense = wl_shm_pool_create_buffer(pool,40000,150,150,600,WL_SHM_FORMAT_ARGB8888);
    wp_viewport_set_destination(viewport,100,100);
    wl_surface_attach(s,dense,0,0);
    wl_surface_commit(s); pump();
    assert(server.surfaces().size()==1);
    auto *surface = server.surfaces().first();
    assert(surface->bufferSize()==QSize(150,150) && surface->destinationSize()==QSize(100,100));
    auto resized = b;
    resized["scale"] = 1.25;
    resized["width"] = 864;
    resized["height"] = 1296;
    outputs.apply({a,resized}); pump();
    assert(c.scale==150 && c.entered==2 && c.left==1);
    for (auto *o : c.outputs) if (o->name=="card1-DP-1")
        assert(o->rect==QRect(1920,0,864,1296));
    outputs.apply({a}); pump();
    assert(c.left==2 && c.scale==120 && c.outputs.size()==1);
    delete privateOutput;
    assert(!server.outputFor(&sceneWindow));
    pump();
    assert(c.outputs.size()==1);
    outputs.apply({a,b}); pump();
    assert(c.outputs.size()==2 && c.scale==180 && c.entered==3);
    wp_viewport_destroy(viewport);
    wl_buffer_destroy(dense);
    wl_surface_destroy(s); pump();
    wp_fractional_scale_v1_destroy(fractional);
    wl_buffer_destroy(buf);
    wl_shm_pool_destroy(pool);
    pump();
    wl_display_disconnect(client);
    QCoreApplication::processEvents();
    qDeleteAll(c.outputs);
    qInfo("Wayland per-head globals, names, position, transform, enter/leave, fractional scale and hotplug passed");
}
