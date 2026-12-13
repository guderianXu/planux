#include "native_outputs.h"
#include "fractional-scale-v1-server-protocol.h"
#include <QDynamicPropertyChangeEvent>
#include <QCoreApplication>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QWaylandClient>
#include <QWaylandCompositor>
#include <QWaylandOutput>
#include <QWaylandSurface>
#include <QWaylandViewporter>
#include <QWaylandXdgOutputV1>
#include <QWindow>
#include <QtWaylandCompositor/private/qwaylandoutput_p.h>
#include <QtWaylandCompositor/private/qwaylandsurface_p.h>
#include <wayland-server-core.h>
#include <cmath>

const void *NativeOutputs::binding(QWaylandOutput *output)
{
    return static_cast<QtWaylandServer::wl_output *>(QWaylandOutputPrivate::get(output));
}

// Qt Quick needs outputFor(window) for each view. These internal outputs
// must never add another connector to a client or to the Shell.
static QSet<const void *> sceneOutputs;

QWaylandOutput *NativeOutputs::createSceneOutput(QWaylandCompositor *compositor, QWindow *window)
{
    auto *out = new QWaylandOutput(compositor, window);
    const auto *key = binding(out);
    sceneOutputs.insert(key);
    QObject::connect(out, &QObject::destroyed, [key] { sceneOutputs.remove(key); });
    out->setSizeFollowsWindow(false);
    QCoreApplication::sendPostedEvents(out, QEvent::Polish);
    return out;
}

bool NativeOutputs::visible(const wl_client *client, const wl_global *global,
                            const void *canvas, qint64 shellPid)
{
    if (qstrcmp(wl_global_get_interface(global)->name, "wl_output")) return true;
    if (sceneOutputs.contains(wl_global_get_user_data(global))) return false;
    if (!canvas) return true;
    pid_t pid = 0;
    wl_client_get_credentials(const_cast<wl_client *>(client), &pid, nullptr, nullptr);
    return (wl_global_get_user_data(global) == canvas) == (pid > 0 && pid == shellPid);
}

struct NativeOutputs::State {
    struct Head {
        QWaylandOutput *output = nullptr;
        QWaylandXdgOutputV1 *xdg = nullptr;
        int scale120 = 120;
        int refresh = 0;
        ~Head() { delete xdg; delete output; }
    };
    struct Surface {
        wl_resource *fractional = nullptr;
        int sent = 0;
        QSet<Head *> entered;
        QPointer<QWaylandSurface> parent;
        QPoint offset;
        QString clock, latchedOn;
        qsizetype latched = 0;
        bool canvasEntered = false;
    };
    NativeOutputs *owner;
    QWaylandCompositor *compositor;
    QWaylandXdgOutputManagerV1 xdg;
    QWaylandViewporter viewport;
    QWaylandXdgOutputV1 canvas;
    Geometry geometry;
    QHash<QString, Head *> heads;
    QHash<QWaylandSurface *, Surface> surfaces;
    QSet<wl_resource *> managers;
    wl_global *global = nullptr;
    wl_protocol_logger *logger = nullptr;
    bool pending = false;
    int primaryScale = 120;
    QString primary;

    State(NativeOutputs *owner, QWaylandCompositor *server, QWaylandOutput *scene, Geometry get)
        : owner(owner), compositor(server), xdg(server), viewport(server), canvas(scene, &xdg),
          geometry(std::move(get))
    {
        xdg.initialize();
        viewport.initialize();
        canvas.setName("Planux-Desktop");
        canvas.setDescription("Plaos desktop");
        global = wl_global_create(server->display(), &wp_fractional_scale_manager_v1_interface, 1, this, bind);
        logger = wl_display_add_protocol_logger(server->display(), [](void *data, wl_protocol_logger_type kind,
                                               const wl_protocol_logger_message *message) {
            if (kind == WL_PROTOCOL_LOGGER_REQUEST && !qstrcmp(message->message->name, "bind"))
                static_cast<State *>(data)->owner->schedule();
        }, this);
    }
    ~State() {
        if (logger) wl_protocol_logger_destroy(logger);
        if (global) wl_global_destroy(global);
        for (const auto &surface : std::as_const(surfaces))
            if (surface.fractional) wl_resource_set_user_data(surface.fractional, nullptr);
        for (auto *manager : std::as_const(managers)) wl_resource_set_user_data(manager, nullptr);
        qDeleteAll(heads);
    }
    static void destroy(wl_client *, wl_resource *resource) { wl_resource_destroy(resource); }
    static State *state(wl_resource *r) { return static_cast<State *>(wl_resource_get_user_data(r)); }
    static void bind(wl_client *client, void *data, uint32_t, uint32_t id) {
        auto *r = wl_resource_create(client, &wp_fractional_scale_manager_v1_interface, 1, id);
        if (!r) { wl_client_post_no_memory(client); return; }
        static const struct wp_fractional_scale_manager_v1_interface impl{destroy, create};
        static_cast<State *>(data)->managers.insert(r);
        wl_resource_set_implementation(r, &impl, data, [](wl_resource *resource) {
            if (auto *s = state(resource)) s->managers.remove(resource);
        });
    }
    static void create(wl_client *client, wl_resource *manager, uint32_t id, wl_resource *resource) {
        auto *s = state(manager);
        auto *surface = QWaylandSurface::fromResource(resource);
        if (!s || !surface) return;
        s->track(surface);
        auto &item = s->surfaces[surface];
        if (item.fractional) {
            wl_resource_post_error(manager, WP_FRACTIONAL_SCALE_MANAGER_V1_ERROR_FRACTIONAL_SCALE_EXISTS,
                                   "surface already has a fractional scale");
            return;
        }
        item.fractional = wl_resource_create(client, &wp_fractional_scale_v1_interface, 1, id);
        if (!item.fractional) { wl_client_post_no_memory(client); return; }
        static const struct wp_fractional_scale_v1_interface impl{destroy};
        wl_resource_set_implementation(item.fractional, &impl, s, [](wl_resource *r) {
            if (auto *s = state(r)) {
                for (auto &entry : s->surfaces) if (entry.fractional == r) {
                    entry.fractional = nullptr;
                    entry.sent = 0;
                    break;
                }
            }
        });
        s->owner->updateSurfaces();
    }
    void track(QWaylandSurface *surface) {
        if (surfaces.contains(surface)) return;
        surfaces.insert(surface, {});
        QObject::connect(surface, &QWaylandSurface::surfaceDestroyed, owner, [this, surface] {
            const auto old = surfaces.take(surface);
            if (old.fractional) wl_resource_set_user_data(old.fractional, nullptr);
        });
        QObject::connect(surface, &QWaylandSurface::hasContentChanged, owner, &NativeOutputs::schedule);
        QObject::connect(surface, &QWaylandSurface::parentChanged, owner, [this, surface](QWaylandSurface *parent) {
            surfaces[surface].parent = parent;
            owner->schedule();
        });
        QObject::connect(surface, &QWaylandSurface::subsurfacePositionChanged, owner, [this, surface](QPoint pos) {
            surfaces[surface].offset = pos;
            owner->schedule();
        });
        QObject::connect(surface, &QWaylandSurface::destinationSizeChanged, owner, &NativeOutputs::schedule);
    }
};

NativeOutputs::NativeOutputs(QWaylandCompositor *compositor, QWaylandOutput *canvas,
                             QWindow *window, Geometry geometry)
    : d(std::make_unique<State>(this, compositor, canvas, std::move(geometry)))
{
    connect(compositor, &QWaylandCompositor::surfaceCreated, this, [this](QWaylandSurface *s) { d->track(s); });
    for (auto *s : compositor->surfaces()) d->track(s);
    if (window) window->installEventFilter(this);
}
NativeOutputs::~NativeOutputs() = default;

bool NativeOutputs::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::DynamicPropertyChange &&
        static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName() == "planuxOutputs")
        apply(watched->property("planuxOutputs").toList());
    return false;
}

void NativeOutputs::apply(const QVariantList &outputs)
{
    d->primary.clear();
    for (auto &s : d->surfaces) {
        s.latched = 0;
        s.latchedOn.clear();
    }
    QSet<QString> active;
    QRect bounds;
    for (const auto &entry : outputs) {
        const auto spec = entry.toMap();
        const auto name = spec["name"].toString();
        if (name.isEmpty()) continue;
        active.insert(name);
        auto *&head = d->heads[name];
        if (!head) {
            head = new State::Head;
            auto *output = head->output = new QWaylandOutput(d->compositor, nullptr);
            output->setSizeFollowsWindow(false);
            output->setManufacturer("Planux");
            output->setModel(name);
            head->xdg = new QWaylandXdgOutputV1(output, &d->xdg);
            head->xdg->setName(name);
            head->xdg->setDescription(name);
        }
        const QRect rect(spec["x"].toInt(),spec["y"].toInt(),spec["width"].toInt(),spec["height"].toInt());
        bounds |= rect;
        head->scale120 = qBound(60, qRound(spec["scale"].toDouble() * 120), 480);
        if (spec["primary"].toBool()) {
            d->primary = name;
            d->primaryScale = head->scale120;
        }
        head->refresh = qRound(spec["refreshHz"].toDouble() * 1000);
        auto *out = head->output;
        const QWaylandOutputMode mode(QSize(spec["pixelWidth"].toInt(), spec["pixelHeight"].toInt()),
                                      qMax(1, qRound(spec["refreshHz"].toDouble() * 1000)));
        if (!out->modes().contains(mode)) out->addMode(mode, true);
        out->setCurrentMode(mode);
        out->setPosition(rect.topLeft());
        out->setScaleFactor((head->scale120 + 119) / 120);
        out->setTransform(QWaylandOutput::Transform((4 - spec["rotation"].toInt()/90) % 4));
        head->xdg->setLogicalPosition(rect.topLeft());
        head->xdg->setLogicalSize(rect.size());
    }
    if (bounds.isValid()) d->canvas.setLogicalSize(bounds.size());
    for (const auto &name : d->heads.keys()) {
        if (active.contains(name)) continue;
        auto *head = d->heads.take(name);
        for (auto it = d->surfaces.begin(); it != d->surfaces.end(); ++it)
            if (it->entered.remove(head)) head->output->surfaceLeave(it.key());
        delete head;
    }
    updateSurfaces();
}

void NativeOutputs::schedule()
{
    if (d->pending) return;
    d->pending = true;
    QTimer::singleShot(0, this, [this] { d->pending = false; updateSurfaces(); });
}

void NativeOutputs::updateSurfaces()
{
    for (auto it = d->surfaces.begin(); it != d->surfaces.end(); ++it) {
        auto *surface = it.key();
        if (!surface->client()) continue;
        QRect rect = d->geometry(surface);
        auto *ancestor = surface;
        QPoint offset;
        for (int depth = 0; !rect.isValid() && depth < 32; ++depth) {
            const auto parent = d->surfaces.constFind(ancestor);
            if (parent == d->surfaces.cend() || !parent->parent) break;
            offset += parent->offset;
            ancestor = parent->parent;
            rect = d->geometry(ancestor);
            if (rect.isValid()) rect = QRect(rect.topLeft() + offset, surface->destinationSize());
        }
        int preferred = 0, fastest = 0;
        it->clock = d->primary;
        auto *canvas = d->canvas.output();
        if (d->heads.size() > 1 && surface->hasContent() && !it->canvasEntered &&
            canvas && canvas->resourceForClient(surface->client())) {
            canvas->surfaceEnter(surface);
            it->canvasEntered = true;
        }
        for (auto *head : std::as_const(d->heads)) {
            const bool overlaps = rect.intersects(head->xdg->logicalGeometry());
            if (overlaps && (head->refresh > fastest ||
                (head->refresh == fastest && head->xdg->name() == d->primary))) {
                fastest = head->refresh;
                it->clock = head->xdg->name();
            }
            if (overlaps) preferred = qMax(preferred, head->scale120);
            const bool visible = overlaps && surface->hasContent() && head->output->resourceForClient(surface->client());
            if (visible && !it->entered.contains(head)) {
                head->output->surfaceEnter(surface);
                it->entered.insert(head);
            } else if (!visible && it->entered.remove(head)) head->output->surfaceLeave(surface);
        }
        if (!preferred) preferred = d->primaryScale;
        if (it->fractional && it->sent != preferred) {
            wp_fractional_scale_v1_send_preferred_scale(it->fractional, preferred);
            it->sent = preferred;
        }
    }
}

void NativeOutputs::startFrame(const QString &name)
{
    updateSurfaces();
    for (auto it = d->surfaces.begin(); it != d->surfaces.end(); ++it) {
        auto *surface = it.key();
        if (it->clock != name || !surface->hasContent()) continue;
        if (it->latchedOn != name) surface->setProperty("planuxFrameOutput", name);
        surface->frameStarted();
        it->latchedOn = name;
        it->latched = QWaylandSurfacePrivate::get(surface)->frameCallbacks.size();
    }
}

void NativeOutputs::finishFrame(const QString &name)
{
    for (auto it = d->surfaces.begin(); it != d->surfaces.end(); ++it) {
        if (it->latchedOn != name || !it->latched) continue;
        // Qt's sendFrameCallbacks drains the entire list. Keep callbacks
        // committed after this output latched its scene for a later frame.
        auto &callbacks = QWaylandSurfacePrivate::get(it.key())->frameCallbacks;
        const auto count = qMin(it->latched, callbacks.size());
        const auto later = callbacks.mid(count);
        callbacks.resize(count);
        it->latched = 0;
        it.key()->sendFrameCallbacks();
        callbacks.append(later);
    }
    wl_display_flush_clients(d->compositor->display());
}
