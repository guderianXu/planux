// Exercise the real seat transport with a deterministic libinput inventory.
// No display, real input devices or logged-in user's settings are accessed.
#include "native_input_transport.h"
#include "../src/input/native_input_preferences.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <libudev.h>
#include <sys/stat.h>
#include <cassert>
#include <cstring>
#include <deque>

struct udev_device {
    const char *name;
    bool mouse = false;
    bool proxy = false;
};
struct libinput_device {
    udev_device metadata;
    int refs = 0, writes = 0, fingers = 3;
    bool tap = false, reject = false;
};
struct libinput_event { libinput_event_type type; libinput_device *device; };
struct libinput { std::deque<libinput_event> queue; };

libinput_event_type libinput_next_event_type(libinput *ctx)
{ return ctx->queue.empty() ? LIBINPUT_EVENT_NONE : ctx->queue.front().type; }
libinput_event *libinput_get_event(libinput *ctx)
{
    if (ctx->queue.empty()) return nullptr;
    auto *e = new libinput_event(ctx->queue.front());
    ctx->queue.pop_front();
    return e;
}
void libinput_event_destroy(libinput_event *e) { delete e; }
libinput_device *libinput_event_get_device(libinput_event *e) { return e->device; }
libinput_device *libinput_device_ref(libinput_device *d) { ++d->refs; return d; }
libinput_device *libinput_device_unref(libinput_device *d) { assert(d->refs > 0); --d->refs; return nullptr; }
const char *libinput_device_get_sysname(libinput_device *d) { return d->metadata.name; }
const char *libinput_device_get_name(libinput_device *d) { return d->metadata.name; }
udev_device *libinput_device_get_udev_device(libinput_device *d) { return &d->metadata; }
int libinput_device_has_capability(libinput_device *, libinput_device_capability cap)
{ return cap == LIBINPUT_DEVICE_CAP_POINTER; }
udev_device *udev_device_unref(udev_device *) { return nullptr; }
const char *udev_device_get_sysname(udev_device *d) { return d->name; }
const char *udev_device_get_devnode(udev_device *) { return "/dev/input/fixture"; }
const char *udev_device_get_syspath(udev_device *d)
{ return d->proxy ? "/devices/virtual/input/fixture" : "/devices/plaos-test/fixture"; }
const char *udev_device_get_sysattr_value(udev_device *d, const char *key)
{
    if (!strcmp(key, "id/vendor")) return "2808";
    if (!strcmp(key, "id/product")) return "0202";
    if (!strcmp(key, "phys") && d->proxy) return "linux-3-finger-drag/proxy";
    return nullptr;
}
udev_device *udev_device_get_parent(udev_device *) { return nullptr; }
const char *udev_device_get_property_value(udev_device *d, const char *key)
{
    if (!strcmp(key, "ID_INPUT_TOUCHPAD")) return "1";
    return d->mouse && !strcmp(key, "ID_INPUT_MOUSE") ? "1" : nullptr;
}
int libinput_device_config_tap_get_finger_count(libinput_device *d) { return d->fingers; }
libinput_config_tap_state libinput_device_config_tap_get_enabled(libinput_device *d)
{ return d->tap ? LIBINPUT_CONFIG_TAP_ENABLED : LIBINPUT_CONFIG_TAP_DISABLED; }
libinput_config_status libinput_device_config_tap_set_enabled(libinput_device *d, libinput_config_tap_state state)
{
    ++d->writes;
    if (d->reject) return LIBINPUT_CONFIG_STATUS_UNSUPPORTED;
    d->tap = state == LIBINPUT_CONFIG_TAP_ENABLED;
    return LIBINPUT_CONFIG_STATUS_SUCCESS;
}
libinput_config_drag_state libinput_device_config_tap_get_drag_enabled(libinput_device *)
{ return LIBINPUT_CONFIG_DRAG_ENABLED; }
int libinput_device_config_accel_is_available(libinput_device *) { return 0; }
int libinput_device_config_scroll_has_natural_scroll(libinput_device *) { return 0; }
uint32_t libinput_device_config_click_get_methods(libinput_device *) { return 0; }
// Link only the C ABI double. A tap must never reconfigure scrolling, speed,
// button areas or drag on this device or any other pointer.
double libinput_device_config_accel_get_speed(libinput_device *) { std::abort(); }
int libinput_device_config_scroll_get_natural_scroll_enabled(libinput_device *) { std::abort(); }
libinput_config_click_method libinput_device_config_click_get_method(libinput_device *) { std::abort(); }
libinput_config_status libinput_device_config_accel_set_speed(libinput_device *, double) { std::abort(); }
libinput_config_status libinput_device_config_scroll_set_natural_scroll_enabled(libinput_device *, int) { std::abort(); }
libinput_config_status libinput_device_config_click_set_method(libinput_device *, libinput_config_click_method)
{ std::abort(); }
libinput_config_status libinput_device_config_tap_set_drag_enabled(libinput_device *, libinput_config_drag_state)
{ std::abort(); }

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir home;
    assert(home.isValid());
    qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
    qputenv("XDG_RUNTIME_DIR", home.path().toUtf8());
    const auto config = NativeInputPreferences::path();
    assert(config == home.filePath("plaos-linux-input.json"));
    const auto save = [&](const QByteArray &bytes) {
        QFile file(config);
        assert(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        assert(file.write(bytes) == bytes.size());
    };
    libinput_device pad{{"event8"}}, mouse{{"event9", true}}, replacement{{"event8"}};
    NativeInputTransport transport;
    QString error;
    assert(transport.initialize(true, &error));
    const auto state = [&] {
        QFile file(transport.stateDirectory() + "/state.json");
        assert(file.open(QIODevice::ReadOnly));
        const auto doc = QJsonDocument::fromJson(file.readAll());
        assert(doc.isObject());
        return doc.object();
    };
    const auto readback = [&] { return state()["values"].toObject()["tap"].toBool(); };
    // No motion, timer or Shell request has occurred. Preserve the first action.
    libinput ctx{{{LIBINPUT_EVENT_DEVICE_ADDED, &pad}, {LIBINPUT_EVENT_DEVICE_ADDED, &mouse},
                  {LIBINPUT_EVENT_POINTER_BUTTON, &pad}}};
    transport.primeDevices(&ctx);
    assert(pad.tap && pad.writes == 1 && mouse.writes == 0 && readback());
    assert(transport.lastInputMonotonicMs() == 0 && ctx.queue.size() == 1);
    assert(libinput_next_event_type(&ctx) == LIBINPUT_EVENT_POINTER_BUTTON);
    assert(!QFile::exists(transport.stateDirectory() + "/ack.json"));
    ctx.queue.clear();
    // Exercise the activity tracker only; physical edges are decoded by InputBackend.
    for (int i = 0; i < 20000; ++i) {
        const auto previous = transport.lastInputMonotonicMs();
        transport.observeEvent(LIBINPUT_EVENT_POINTER_BUTTON);
        assert(transport.lastInputMonotonicMs() >= previous);
    }
    assert(transport.lastInputMonotonicMs() > 0 && pad.writes == 1 && readback());
    transport.deviceRemoved(&mouse);
    transport.deviceAdded(&mouse);
    assert(pad.writes == 1 && mouse.writes == 0);
    transport.setPaused(true);
    assert(!pad.refs && !mouse.refs && !state()["writable"].toBool());
    save(R"({"trackpad.tapToClick":false})");
    replacement.tap = true;
    ctx.queue.push_back({LIBINPUT_EVENT_DEVICE_ADDED, &replacement});
    transport.primeDevices(&ctx);
    assert(!replacement.tap && replacement.writes == 1 && !state()["writable"].toBool());
    transport.setPaused(false);
    transport.deviceRemoved(&pad); // stale remove for a recycled sysname
    assert(replacement.refs == 1 && state()["writable"].toBool() && !readback());
    transport.deviceRemoved(&replacement);
    save(R"({"trackpad.tapToClick":true})");
    libinput_device second{{"event10"}}, proxy{{"event11", false, true}};
    for (auto *other : {&second, &proxy}) {
        ctx.queue = {{LIBINPUT_EVENT_DEVICE_ADDED, &replacement}, {LIBINPUT_EVENT_DEVICE_ADDED, other}};
        transport.primeDevices(&ctx);
        assert(other->writes == 0 && replacement.writes == 1);
        assert(other == &proxy ? state()["proxy"].toBool() : !state()["available"].toBool());
        ctx.queue = {{LIBINPUT_EVENT_DEVICE_REMOVED, &replacement}, {LIBINPUT_EVENT_DEVICE_REMOVED, other}};
        transport.primeDevices(&ctx);
        assert(!other->refs && !replacement.refs);
    }
    second.fingers = 0;
    transport.deviceAdded(&second);
    assert(!second.writes && !state()["capabilities"].toObject()["tap"].toBool());
    transport.deviceRemoved(&second);
    second.fingers = 3;
    for (const auto &bad : {QByteArray("{"), QByteArray(R"({"trackpad.tapToClick":"false"})"),
                            QByteArray(65537, ' ')}) {
        save(bad);
        transport.deviceAdded(&second);
        assert(!second.writes);
        transport.deviceRemoved(&second);
    }
    assert(QFile::remove(config));
    assert(mkfifo(QFile::encodeName(config).constData(), 0600) == 0);
    transport.deviceAdded(&second);
    assert(!second.writes);
    transport.deviceRemoved(&second);
    assert(QFile::remove(config));
    second.reject = true;
    transport.deviceAdded(&second);
    assert(second.writes == 1 && !readback());
    transport.deviceRemoved(&second);
    second.reject = false;
    for (int i = 0; i < 40; ++i) {
        transport.setPaused(true);
        second.tap = false;
        ctx.queue.push_back({LIBINPUT_EVENT_DEVICE_ADDED, &second});
        transport.primeDevices(&ctx);
        transport.setPaused(false);
        assert(second.refs == 1 && readback());
    }
    transport.stop();
    assert(!second.refs && !pad.refs && !mouse.refs && !replacement.refs);
}
