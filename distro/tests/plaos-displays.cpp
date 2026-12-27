#include "drm_output.h"
#include "idle_refresh.h"
#include "lock_crtc.h"
#include "lock_power.h"
#include "drm_scanout_blackout.h"
#include "public_login_frame.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cassert>
#include <drm_fourcc.h>
#include <sys/mman.h>
#include <xf86drm.h>

using namespace PlanuxDisplay;
namespace {
drmModeModeInfo mode(int w, int h, int hz = 60)
{
    drmModeModeInfo m{};
    m.hdisplay = w; m.vdisplay = h;
    m.htotal = w + 20; m.vtotal = h + 20;
    m.clock = 100000; m.vrefresh = hz;
    return m;
}

void testRouting()
{
    assert(stableProbe("dock", "dock", "a", "a", true));
    assert(stableProbe({}, {}, {}, {}, false));
    assert(!stableProbe("dock", "panel", {}, {}, true));
    assert(!stableProbe("dock", "dock", "a", "b", true));
    assert(!stableProbe("dock", "dock", {}, {}, false));
    assert(!stableProbe({}, {}, {}, {}, true));
    ProbeRetry retry;
    for (int delay : {150, 300, 600, 1200, 0, 0}) assert(retry.nextDelay() == delay);
    retry.reset();
    assert(retry.nextDelay() == 150);
    FlipRecovery recovery;
    assert(!recovery.allow(false, false));
    assert(recovery.allow(false, true));
    assert(!recovery.allow(false, true));
    assert(recovery.allow(true, false));
    Head panel, external, another;
    panel.card = "/dev/dri/card1";
    panel.internal = panel.render = true;
    panel.connector = 11;
    panel.choices = {{1,21,0}, {2,22,1}};
    panel.modes = {mode(2560,1600), mode(1920,1080)};
    external.card = panel.card;
    external.render = true;
    external.connector = 12;
    external.choices = {{1,21,0}};
    external.modes = {mode(1920,1080,144)};
    another = external;
    another.card = "/dev/dri/card2";
    another.boot = true;
    QVector<Head> group{external, another, panel};
    const QString headless = "/dev/dri/card3";
    assert(chooseRenderer(group, {headless, panel.card, another.card}, {}) == panel.card);
    assert(chooseRenderer(group, {headless, panel.card}, headless) == headless);
    assert(chooseRenderer(group, {headless}, {}) == headless);
    assert(chooseRenderer(group, {panel.card}, headless).isEmpty());
    QSize canvas;
    QString error;
    assert(layout(group, {}, true, false, &canvas, &error));
    assert(group[0].internal && group[0].pipe.crtc == 22);
    assert(group[1].pipe.crtc == 21 && group[2].pipe.crtc == 21);
    assert(canvas == QSize(6400,1600));
    assert(clamp({2910,1500}, {group[0].rect, group[1].rect}) == QPointF(2910,1079));
    assert(layout(group, another.card, true, true, &canvas, &error));
    assert(group[0].card == another.card && canvas == QSize(1920,1080));
    for (const auto &head : group) assert(head.rect == QRect(0,0,1920,1080));
    assert(!layout(group, "/dev/dri/card3", true, false, &canvas, &error));
    panel.modes = {mode(1280,800)};
    group = {panel, external};
    assert(!layout(group, {}, true, true, &canvas, &error));
    panel.choices = external.choices;
    group = {panel, external};
    assert(!layout(group, {}, true, false, &canvas, &error));
    panel.render = false;
    group = {panel};
    assert(!layout(group, {}, true, false, &canvas, &error));
    assert(layout(group, {}, false, false, &canvas, &error));
}

void testLiveLayout()
{
    QTemporaryDir sys;
    assert(sys.isValid());
    auto write = [&](const QString &name, const char *value) {
        QFile f(sys.filePath(name));
        assert(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(value);
    };
    assert(QDir(sys.path()).mkdir("card0-DP-1"));
    write("card0-DP-1/status", "disconnected\n");
    const auto empty = fingerprint(sys.path());
    write("card0-DP-1/status", "connected\n");
    write("card0-DP-1/edid", "screen-A");
    const auto first = fingerprint(sys.path());
    write("card0-DP-1/edid", "screen-B");
    const auto second = fingerprint(sys.path());
    assert(first != empty && second != first);
    Debounce settle;
    assert(!settle.sample(first, empty));
    assert(!settle.sample(second, empty));
    assert(settle.sample(second, empty));
    assert(!settle.sample(second, second));
    assert(!settle.sample(first, second) && !settle.sample(second, second));

    Head internal, external;
    internal.name = "card0-eDP-1";
    internal.mode = mode(2560,1600);
    external.name = "card0-DP-1";
    external.mode = mode(1920,1080);
    const QByteArray profile = R"({"outputs":{
        "card0-eDP-1":{"x":0,"y":0,"scale":2},
        "card0-DP-1":{"x":-864,"y":-100,"scale":1.25,"rotation":90,"primary":true}
    }})";
    QString error;
    QSize canvas, storage;
    QVector<Head> heads{internal,external};
    assert(arrange(heads, profile, false, &canvas, &storage, &error));
    assert(canvas == QSize(2144,1536) && storage == QSize(4480,1600));
    assert(heads.first().name == external.name && heads.first().rect == QRect(0,0,864,1536));
    assert(heads[1].rect == QRect(864,100,1280,800) && heads[1].scan == QRect(1920,0,2560,1600));
    assert(clamp({920,40}, {heads[0].rect,heads[1].rect}) == QPointF(920,100));
    // Dock removal and reconnection preserve the inactive monitor's profile.
    heads = {internal};
    assert(arrange(heads, profile, false, &canvas, &storage, &error));
    assert(canvas == QSize(1280,800) && storage == QSize(2560,1600));
    heads.append(external);
    assert(arrange(heads, profile, false, &canvas, &storage, &error));
    assert(heads.first().name == external.name);
    const auto previous = heads.first().rect;
    for (const auto &bad : {"{", R"({"outputs":{"card0-DP-1":{"rotation":30}}})",
          R"({"outputs":{"card0-DP-1":{"scale":0}}})", R"({"outputs":{"card0-DP-1":{"x":1}}})",
          R"({"outputs":{"card0-DP-1":{"x":0,"y":0},"card0-eDP-1":{"x":1,"y":1}}})"}) {
        assert(!arrange(heads, bad, false, &canvas, &storage, &error));
        assert(heads.first().rect == previous);
    }
    assert(arrange(heads, R"({"outputs":{"card0-eDP-1":{"x":0,"y":-1600},
             "card0-DP-1":{"x":0,"y":0}}})", false, &canvas, &storage, &error));
    assert(canvas == QSize(2560,2680));
    assert(clamp({600,1789}, {heads[0].rect, heads[1].rect}) == QPointF(600,1789));
    QImage image(3,2,QImage::Format_ARGB32);
    image.fill(Qt::black);
    image.setPixel(0,0,0xffabcdef);
    external.rect = image.rect();
    for (int r : {0,90,180,270}) {
        external.rotation = r;
        external.scan = QRect(0,0,r%180 ? 4 : 6,r%180 ? 6 : 4);
        const auto rotated = raster(image, external);
        assert(rotated.size() == external.scan.size());
        assert(rotated.pixel(r == 90 || r == 180 ? rotated.width()-1 : 0,
                             r >= 180 ? rotated.height()-1 : 0) == 0xffabcdef);
    }
}

void testSetups()
{
    QByteArray edid(128, 0);
    edid.replace(0,8,QByteArray::fromHex("00ffffffffffff00"));
    edid[127] = 6;
    const auto id = displayIdentity(edid, "card0-DP-1");
    assert(id == displayIdentity(edid, "card2-DP-4") && !id.startsWith("port-"));
    edid[16] = 1;
    assert(displayIdentity(edid,"DP-1") == "port-DP-1");
    Head a, b;
    a.name = "card0-eDP-1"; a.identity = "laptop";
    b.name = "card1-DP-1"; b.identity = id;
    auto slow = mode(1920,1080), fast = mode(1920,1080,144);
    slow.htotal = fast.htotal = 2000;
    slow.vtotal = fast.vtotal = 1100;
    slow.clock = 132000; fast.clock = 316800;
    a.mode = b.mode = fast;
    a.modes = b.modes = {slow,fast,fast,mode(1280,720)};
    assert(refreshChoices(a) == QJsonArray({60,144}));
    QVector<Head> dock{a,b}, solo{a}, twins{b,b};
    twins[1].name = "card1-DP-2";
    identify(twins,false);
    assert(twins[0].identity != twins[1].identity);
    identify(dock,false); identify(solo,false);
    assert(dock.first().setup != solo.first().setup);
    QJsonObject setups{
        {dock.first().setup, QJsonObject{{id,QJsonObject{{"vrr",true},{"refreshHz",60},{"primary",true}}}}},
        {solo.first().setup, QJsonObject{{"laptop",QJsonObject{{"scale",1.5}}}}}
    };
    const auto file = QJsonDocument(QJsonObject{{"outputs",QJsonObject{}},{"setups",setups}}).toJson();
    b.name = "card3-DP-9";
    QVector<Head> other{b,a};
    identify(other,false);
    assert(other.first().setup == dock.first().setup);
    QSize canvas, storage;
    QString error;
    assert(arrange(other,file,false,&canvas,&storage,&error));
    assert(other.first().identity == id && other.first().vrrRequested && modeHz(other[0].mode)==60);
    assert(!other[1].vrrRequested && modeHz(other[1].mode)==144);
    assert(arrange(solo,file,false,&canvas,&storage,&error) && solo.first().scale==1.5);
    assert(!arrange(solo,R"({"outputs":{"card0-eDP-1":{"vrr":"bad"}}})",false,&canvas,&storage,&error));
    assert(!arrange(solo,R"({"outputs":{"card0-eDP-1":{"refreshHz":-1}}})",false,&canvas,&storage,&error));
    QVector<Head> wide;
    QJsonObject profiles;
    for (int i = 0; i < 5; ++i) {
        Head screen;
        screen.name = QString("out-%1").arg(i);
        screen.mode = mode(3840,2160);
        wide.append(screen);
        profiles[screen.name] = QJsonObject{{"scale",2}};
    }
    assert(arrange(wide,QJsonDocument(QJsonObject{{"outputs",profiles}}).toJson(),false,&canvas,&storage,&error));
    assert(canvas.width()==9600 && storage.width()==19200);
}

struct Flip { int fd; uint32_t fb; void *cookie; };
QVector<Flip> flips;
int imports, removed, closedHandles;
int blanked;
bool rejectImport;
bool vrrState, rejectVrr, atomicAvailable;
int vrrDevice = -1;
int videoDevice = -1, planeTests = 0;
bool rejectPlaneTest, rejectPlaneFlip;
bool wrongEncoding, immutableFullRange;
bool offerModifiers, truncateBlob;
struct ModifierBlob {
    drm_format_modifier_blob header{};
    uint32_t formats[66]{};
    drm_format_modifier entries[3]{};
};
uint32_t videoPrimary = 42;
int rejectFlip;
int commits;
bool testingRate, rejectRate, needModeset, rejectReal;
int liveBlobs, rateChanges, testedRate;
int lockFd = -1;
bool lockVerified;
bool lockIsolated = true;
bool rejectLockMode = false;
int lockModes = 0, isolationAttempts = 0;
drmModeCrtc lockCrtc{};
drmModeEncoder lockEncoder{};
bool loginSwap, cropped, rejectReadback, rejectClose;
uint32_t loginTarget;
int loginChecks, loginCommits, loginCloses, loginModes;
unsigned loginRemoved;
}

// Card-wide isolation is tested against the real verifier in plaos-lock-drm.
// Here its result is controlled separately from the live CRTC and encoder.
bool DrmScanout::disableAll(int fd, QString *, const std::atomic_bool *)
{
    assert(fd == lockFd);
    ++isolationAttempts;
    return lockIsolated;
}

bool LockCrtc::verify(int fd, const std::vector<LockPlane> &expected)
{
    assert(fd == lockFd && expected.size() == 1);
    const auto &p = expected.front();
    assert(p.connector == 11 && p.crtc == 21 && p.fb == (loginSwap ? videoPrimary : 51u));
    return lockVerified;
}

extern "C" drmModeCrtcPtr __wrap_drmModeGetCrtc(int fd, uint32_t id)
{
    assert(fd == lockFd && id == 21);
    if (!lockCrtc.crtc_id) return nullptr;
    auto *c = static_cast<drmModeCrtcPtr>(malloc(sizeof(drmModeCrtc)));
    *c = lockCrtc;
    return c;
}

extern "C" drmModeEncoderPtr __wrap_drmModeGetEncoder(int fd, uint32_t id)
{
    assert(fd == lockFd && id == 31);
    if (!lockEncoder.encoder_id) return nullptr;
    auto *e = static_cast<drmModeEncoderPtr>(malloc(sizeof(drmModeEncoder)));
    *e = lockEncoder;
    return e;
}

extern "C" int __wrap_drmSetClientCap(int, uint64_t cap, uint64_t)
{
    return cap == DRM_CLIENT_CAP_ATOMIC && atomicAvailable ? 0 : -1;
}
extern "C" drmModePlaneResPtr __wrap_drmModeGetPlaneResources(int fd)
{
    assert(fd==videoDevice);
    auto *r = static_cast<drmModePlaneResPtr>(calloc(1,sizeof(drmModePlaneRes)));
    r->count_planes=3;
    r->planes=static_cast<uint32_t *>(calloc(3,sizeof(uint32_t)));
    for (unsigned i=0; i<3; ++i) r->planes[i]=100+i;
    return r;
}
extern "C" drmModePlanePtr __wrap_drmModeGetPlane(int fd, uint32_t id)
{
    assert(fd==videoDevice);
    auto *p = static_cast<drmModePlanePtr>(calloc(1,sizeof(drmModePlane)));
    p->plane_id=id;
    p->possible_crtcs=1;
    p->count_formats=id==101 ? 3 : 1;
    p->formats=static_cast<uint32_t *>(calloc(p->count_formats,sizeof(uint32_t)));
    p->formats[0]=DRM_FORMAT_XRGB8888;
    if (id==101) {
        p->formats[1]=DRM_FORMAT_NV12;
        p->formats[2]=DRM_FORMAT_P010;
    }
    return p;
}
extern "C" drmModeObjectPropertiesPtr __wrap_drmModeObjectGetProperties(int fd, uint32_t crtc, uint32_t type)
{
    if (type==DRM_MODE_OBJECT_PLANE) {
        using namespace VideoPlane;
        assert(fd==videoDevice && crtc>=100 && crtc<=102);
        auto *p = static_cast<drmModeObjectPropertiesPtr>(calloc(1,sizeof(drmModeObjectProperties)));
        p->count_props=Count+(crtc==101 ? (offerModifiers ? 3 : 2) : 0);
        p->props=static_cast<uint32_t *>(calloc(p->count_props,sizeof(uint32_t)));
        p->prop_values=static_cast<uint64_t *>(calloc(p->count_props,sizeof(uint64_t)));
        for (unsigned i=0; i<p->count_props; ++i) p->props[i]=200+i;
        p->prop_values[Type]=crtc==100 ? DRM_PLANE_TYPE_PRIMARY :
                             crtc==101 ? DRM_PLANE_TYPE_OVERLAY : DRM_PLANE_TYPE_CURSOR;
        p->prop_values[Z]=crtc-100;
        p->prop_values[Alpha]=0xffff;
        p->prop_values[Rotation]=DRM_MODE_ROTATE_0;
        if (crtc==101 && offerModifiers) p->prop_values[Count+2]=71;
        if (crtc==100) { p->prop_values[FB]=videoPrimary; p->prop_values[Crtc]=21; }
        if (loginSwap && crtc == 100) {
            p->prop_values[W] = 1920;
            p->prop_values[H] = 1080;
            p->prop_values[SrcW] = (cropped ? 1919u : 1920u) << 16;
            p->prop_values[SrcH] = 1080u << 16;
        }
        return p;
    }
    assert(type==DRM_MODE_OBJECT_CRTC);
    if (fd != vrrDevice || crtc != 21) return nullptr;
    auto *p = static_cast<drmModeObjectPropertiesPtr>(calloc(1,sizeof(drmModeObjectProperties)));
    p->count_props = 1;
    p->props = static_cast<uint32_t *>(calloc(1,sizeof(uint32_t)));
    p->prop_values = static_cast<uint64_t *>(calloc(1,sizeof(uint64_t)));
    p->props[0]=testingRate ? 55 : 54;
    p->prop_values[0]=vrrState;
    return p;
}
extern "C" drmModePropertyBlobPtr __wrap_drmModeGetPropertyBlob(int fd, uint32_t id)
{
    assert(fd==videoDevice && id==71);
    ModifierBlob blob;
    blob.header={FORMAT_BLOB_CURRENT,0,66,offsetof(ModifierBlob,formats),3,offsetof(ModifierBlob,entries)};
    blob.formats[64]=DRM_FORMAT_NV12;
    blob.formats[65]=DRM_FORMAT_P010;
    blob.entries[0]={1,64,0,I915_FORMAT_MOD_Y_TILED};
    blob.entries[1]={2,64,0,I915_FORMAT_MOD_Y_TILED_GEN12_MC_CCS};
    blob.entries[2]={3,64,0,DRM_FORMAT_MOD_LINEAR};
    auto *p=static_cast<drmModePropertyBlobPtr>(calloc(1,sizeof(drmModePropertyBlobRes)));
    p->id=id;
    p->length=sizeof(blob)-(truncateBlob ? 1 : 0);
    p->data=malloc(p->length);
    memcpy(p->data,&blob,p->length);
    return p;
}
extern "C" drmModePropertyPtr __wrap_drmModeGetProperty(int, uint32_t id)
{
    auto *p = static_cast<drmModePropertyPtr>(calloc(1,sizeof(drmModePropertyRes)));
    p->prop_id=id;
    constexpr const char *names[] = {"type","zpos","alpha","rotation","FB_ID","CRTC_ID",
        "CRTC_X","CRTC_Y","CRTC_W","CRTC_H","SRC_X","SRC_Y","SRC_W","SRC_H",
        "COLOR_ENCODING","COLOR_RANGE","IN_FORMATS"};
    strcpy(p->name,id==55 ? "MODE_ID" : id==54 ? "VRR_ENABLED" : names[id-200]);
    if (id==202+VideoPlane::Count) p->flags=DRM_MODE_PROP_BLOB;
    else if (id>=200+VideoPlane::Count) {
        const bool encoding=id==200+VideoPlane::Count;
        p->flags=DRM_MODE_PROP_ENUM;
        if (!encoding && immutableFullRange) p->flags |= DRM_MODE_PROP_IMMUTABLE;
        p->count_enums=1;
        p->enums=static_cast<drm_mode_property_enum *>(calloc(1,sizeof(*p->enums)));
        p->enums[0].value=encoding ? 7 : 9;
        strcpy(p->enums[0].name,encoding ? (wrongEncoding ? "ITU-R BT.601 YCbCr" :
              "ITU-R BT.709 YCbCr") : "YCbCr limited range");
    }
    return p;
}
extern "C" int __wrap_drmModeCreatePropertyBlob(int fd, const void *data, size_t size, uint32_t *id)
{
    assert(testingRate && fd == vrrDevice && size == sizeof(drmModeModeInfo));
    testedRate = qRound(modeHz(*static_cast<const drmModeModeInfo *>(data)));
    ++liveBlobs;
    *id = 18;
    return 0;
}
extern "C" int __wrap_drmModeDestroyPropertyBlob(int fd, uint32_t id)
{
    assert(fd == vrrDevice && id == 18 && liveBlobs == 1);
    --liveBlobs;
    return 0;
}
extern "C" int __real_drmModeAtomicAddProperty(drmModeAtomicReqPtr, uint32_t, uint32_t, uint64_t);
extern "C" int __wrap_drmModeAtomicAddProperty(drmModeAtomicReqPtr request, uint32_t object,
                                                uint32_t property, uint64_t value)
{
    if (loginSwap) {
        assert(object == 100 && property == 200 + VideoPlane::FB && (value == 51 || value == 52));
        loginTarget = uint32_t(value);
    }
    return __real_drmModeAtomicAddProperty(request, object, property, value);
}
extern "C" int __real_drmIoctl(int, unsigned long, void *);
extern "C" int __wrap_drmIoctl(int fd, unsigned long op, void *arg)
{
#ifdef DRM_IOCTL_MODE_CLOSEFB
    if (op == DRM_IOCTL_MODE_CLOSEFB) {
        assert(loginSwap && fd == lockFd && videoPrimary == 52);
        assert(static_cast<drm_mode_closefb *>(arg)->fb_id == 52);
        ++loginCloses;
        return rejectClose ? -1 : 0;
    }
#endif
    return __real_drmIoctl(fd, op, arg);
}
extern "C" int __wrap_drmModeAtomicCommit(int fd, drmModeAtomicReqPtr, uint32_t flags, void *cookie)
{
    if (loginSwap) {
        assert(fd == lockFd && !cookie && loginTarget && videoPrimary != loginTarget);
        if (flags == DRM_MODE_ATOMIC_TEST_ONLY) {
            ++loginChecks;
            return rejectPlaneTest ? -1 : 0;
        }
        assert(flags == 0 && loginChecks > loginCommits);
        if (rejectPlaneFlip) return -1;
        ++loginCommits;
        if (!rejectReadback) lockCrtc.buffer_id = videoPrimary = loginTarget;
        return 0;
    }
    if (testingRate) {
        assert(fd == vrrDevice && liveBlobs == 1 && !cookie);
        assert(flags == DRM_MODE_ATOMIC_TEST_ONLY || flags == 0);
        if (rejectRate || (needModeset && !(flags & DRM_MODE_ATOMIC_ALLOW_MODESET))) return -1;
        if (flags & DRM_MODE_ATOMIC_TEST_ONLY) return 0;
        if (rejectReal) return -1;
        ++rateChanges;
        return 0;
    }
    if (fd==videoDevice) {
        if (flags==DRM_MODE_ATOMIC_TEST_ONLY) {
            assert(!cookie);
            ++planeTests;
            return rejectPlaneTest ? -1 : 0;
        }
        assert(flags==(DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT) && cookie);
        if (rejectPlaneFlip) return -1;
        flips.append(Flip{fd,0,cookie});
        return 0;
    }
    if (rejectVrr) return -1;
    if (!(flags & DRM_MODE_ATOMIC_TEST_ONLY)) { ++commits; vrrState = !vrrState; }
    return 0;
}

extern "C" int __wrap_drmPrimeFDToHandle(int, int, uint32_t *handle)
{
    *handle = 81; ++imports; return 0;
}
extern "C" int __wrap_drmModeAddFB2WithModifiers(int, uint32_t width, uint32_t height,
    uint32_t, const uint32_t *handles, const uint32_t *pitches, const uint32_t *offsets,
    const uint64_t *modifiers, uint32_t *fb, uint32_t flags)
{
    assert(width == 5760 && height == 1080 && handles[0] == 81 && pitches[0] == 23040);
    assert(!offsets[0] && !modifiers[0] && flags == DRM_MODE_FB_MODIFIERS);
    if (rejectImport) return -1;
    *fb = 222;
    return 0;
}
extern "C" int __wrap_drmModeRmFB(int fd, uint32_t fb)
{
    if (loginSwap) {
        assert(fd == lockFd && (fb == 51 || fb == 52));
        const unsigned bit = 1u << (fb - 51);
        assert(!(loginRemoved & bit));
        loginRemoved |= bit;
    } else {
        assert(fb == 222);
        ++removed;
    }
    return 0;
}
extern "C" int __wrap_drmCloseBufferHandle(int, uint32_t h) { assert(h == 81); ++closedHandles; return 0; }
extern "C" int __wrap_drmModeSetCrtc(int fd, uint32_t crtc, uint32_t fb, uint32_t x, uint32_t y,
                                     uint32_t *, int count, drmModeModeInfoPtr)
{
    if (!count && !fb) { ++blanked; return 0; }
    if (loginSwap) {
        assert(fd == lockFd && count == 1 && fb == 51 && !x && !y && crtc == 21);
        ++loginModes;
        lockCrtc.buffer_id = videoPrimary = fb;
        return 0;
    }
    if (fd == lockFd) {
        assert(lockIsolated && count == 1 && !x && !y && crtc == 21 && fb == 51);
        ++lockModes;
        return rejectLockMode ? -1 : 0;
    }
    assert(count == 1 && y == 0 && fb == 222);
    assert((crtc == 21 && x == 1920) || (crtc == 22 && x == 3840));
    return 0;
}
extern "C" int __wrap_drmModePageFlip(int fd, uint32_t, uint32_t fb, uint32_t flags, void *cookie)
{
    assert(flags == DRM_MODE_PAGE_FLIP_EVENT);
    if (rejectFlip) { errno=rejectFlip; return -1; }
    flips.append({fd, fb, cookie});
    return 0;
}

class DrmOutputTestAccess {
public:
    static void checkLoginFrame()
    {
        // Reproduce the installed launcher's inherited environment, then
        // verify that leaking either flag alone cannot replace a user lock.
        const auto desktop = qgetenv("PLANUX_DESKTOP");
        const auto greeter = qgetenv("PLANUX_GREETER_DISPLAY");
        const auto runtime = qgetenv("XDG_RUNTIME_DIR");
        qputenv("PLANUX_DESKTOP", "plaos");
        qputenv("PLANUX_GREETER_DISPLAY", "1");
        qputenv("XDG_RUNTIME_DIR", "/run/planux-greeter-compositor");
        const auto login = PlanuxLoginFrame::session();
        assert(login.grouped && login.greeter && !login.needsDesktopLock());
        qputenv("XDG_RUNTIME_DIR", "/run/planux-session");
        const auto user = PlanuxLoginFrame::session();
        assert(user.grouped && !user.greeter && user.needsDesktopLock());
        qunsetenv("PLANUX_GREETER_DISPLAY");
        qputenv("XDG_RUNTIME_DIR", "/run/planux-greeter-compositor");
        assert(!PlanuxLoginFrame::session().greeter && PlanuxLoginFrame::session().needsDesktopLock());
        qunsetenv("PLANUX_DESKTOP");
        qputenv("PLANUX_GREETER_DISPLAY", "1");
        const auto separate = PlanuxLoginFrame::session();
        assert(!separate.grouped && separate.greeter && !separate.needsDesktopLock());
        const auto restore = [](const char *key, const QByteArray &value) {
            if (value.isNull()) qunsetenv(key);
            else qputenv(key, value);
        };
        restore("PLANUX_DESKTOP", desktop);
        restore("PLANUX_GREETER_DISPLAY", greeter);
        restore("XDG_RUNTIME_DIR", runtime);
        constexpr uint32_t pitch = 24;
        QByteArray storage(64, char(0x6d));
        const auto untouched = storage;
        using PlanuxLoginFrame::paint;
        assert(!paint(nullptr, 64, pitch, {4, 2}, {}));
        assert(!paint(storage.data(), 47, pitch, {4, 2}, {}));
        assert(!paint(storage.data(), 64, 12, {4, 2}, {}));
        assert(!paint(storage.data(), 64, pitch, {-1, 2}, {}));
        assert(!paint(storage.data(), UINT64_MAX, UINT32_MAX, {4, 2}, {}));
        assert(storage == untouched);
        PlanuxLoginFrame::Decode late;
        late.image = QImage(8, 2, QImage::Format_RGB32);
        late.image.fill(Qt::red);
        for (int x = 2; x < 6; ++x)
            for (int y = 0; y < 2; ++y) late.image.setPixel(x, y, 0xff258aff);
        assert(paint(storage.data(), 64, pitch, {4, 2}, late.snapshot()));
        const auto check = [&](QRgb expected) {
            for (int row : {0, 1}) {
                const auto pixels = reinterpret_cast<const QRgb *>(storage.constData() + pitch * row);
                for (int x = 0; x < 4; ++x) assert(pixels[x] == expected);
                assert(storage.mid(pitch * row + 16, 8) == QByteArray(8, 0));
            }
            assert(storage.mid(48) == QByteArray(16, 0));
        };
        check(0xff0b1c38);
        late.done.store(true);
        assert(paint(storage.data(), 64, pitch, {4, 2}, late.snapshot()));
        check(0xff258aff); // Centre crop, no pixels or padding from the old allocation.
    }

#ifdef DRM_IOCTL_MODE_CLOSEFB
    static void checkGreeterTeardown(DrmOutput &panel, bool armed, bool accepted)
    {
        // Exercise the actual pause -> destroyBuffers path. A direct call to
        // handoffGreeterFrame cannot catch a misplaced saved-route condition.
        DrmOutput output;
        output.m_bridge = panel.m_bridge;
        assert(output.m_bridge->duplicateDevice(panel.m_device, &output.m_device, nullptr));
        const int previousFd = lockFd;
        lockFd = videoDevice = output.deviceFd();
        output.m_devicePath = panel.m_devicePath;
        output.m_route = panel.m_route;
        output.m_connector = panel.m_connector;
        output.m_crtc = panel.m_crtc;
        output.m_mode = panel.m_mode;
        output.m_modeSet = true;
        output.m_restoreSavedRoute = false;
        output.m_greeterFrame = panel.m_greeterFrame;
        output.m_greeterPipe = 0;
        output.m_savedCrtc = drmModeGetCrtc(lockFd, output.m_crtc);
        assert(output.m_savedCrtc);
        output.m_savedCrtc->buffer_id = 71;
        output.m_savedConnectors = {11};
        for (int i : {0, 1}) {
            output.m_fb[i] = 51 + i;
            output.m_size[i] = panel.m_size[i];
            output.m_pitch[i] = panel.m_pitch[i];
            output.m_map[i] = mmap(nullptr, output.m_size[i], PROT_READ | PROT_WRITE,
                                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            assert(output.m_map[i] != MAP_FAILED);
        }
        const int modes = loginModes, closes = loginCloses;
        lockCrtc.buffer_id = videoPrimary = 51;
        loginRemoved = 0;
        rejectClose = !accepted;
        if (armed) {
            output.finishGreeterHandoff();
            // An input closer may still be blocked when the launcher's
            // grace period ends. The operation must already be complete
            // before input teardown or destruction of the integration.
            assert(output.paused() && !output.m_modeSet && output.deviceFd() < 0);
            assert(loginCloses == closes + 1);
            assert(output.m_bridge->deviceLeaseAvailable(panel.m_device.major, panel.m_device.minor));
            output.finishGreeterHandoff();
        }
        assert(output.pause(nullptr));
        rejectClose = false;
        assert(loginModes == modes && loginCloses == closes + int(armed));
        assert(loginRemoved == (armed && accepted ? 1u : 3u));
        assert(!output.m_handoffRequested && output.m_greeterPipe < 0);
        assert(!output.m_savedCrtc && !output.m_modeSet && output.deviceFd() < 0);
        lockFd = videoDevice = previousFd;
    }
#endif

    static void checkLoginPlane(DrmOutput &panel, QByteArray &front, QByteArray &back)
    {
        const bool atomicBefore = atomicAvailable;
        const auto original = videoPrimary;
        loginSwap = atomicAvailable = true;
        videoDevice = lockFd;
        drmModeCrtc saved = lockCrtc;
        saved.buffer_id = 71;
        panel.m_savedCrtc = &saved;
        panel.m_savedConnectors = {11};
        const auto acquire = [&](bool fast) {
            const int before = loginModes;
            lockCrtc.buffer_id = videoPrimary = saved.buffer_id;
            panel.m_modeSet = false;
            assert(panel.setMode(nullptr, true));
            assert(panel.initialPanelReused() == fast);
            assert(panel.initialCommitMs() >= 0 && !panel.m_restoreSavedRoute);
            assert(loginModes == before + (fast ? 0 : 1));
            assert(videoPrimary == 51 && lockCrtc.buffer_id == 51);
        };
        acquire(true);
        assert(panel.initialPanelResult() == "reused");
        assert(panel.initialActiveHz() == modeHz(saved.mode));
        assert(loginChecks == 1 && loginCommits == 1 && !loginModes);
        const std::pair<bool *, const char *> failures[] = {
            {&rejectPlaneTest, "test"}, {&rejectPlaneFlip, "commit"},
            {&rejectReadback, "readback"}, {&cropped, "geometry"}
        };
        for (const auto &[failure, stage] : failures) {
            *failure = true;
            acquire(false);
            assert(panel.initialPanelResult() == QLatin1String(stage));
            *failure = false;
        }
        saved.mode_valid = 0;
        acquire(false);
        assert(panel.initialPanelResult() == "inactive" && panel.initialActiveHz() == 0);
        saved.mode_valid = 1;
        panel.m_savedConnectors.append(12);
        acquire(false);
        assert(panel.initialPanelResult() == "routing");
        panel.m_savedConnectors.removeLast();
        ++lockCrtc.mode.hsync_start;
        acquire(false);
        assert(panel.initialPanelResult() == "timing");
        --lockCrtc.mode.hsync_start;
        lockVerified = false;
        acquire(false);
        assert(panel.initialPanelResult() == "current-scanout");
        lockVerified = true;
        atomicAvailable = false;
        acquire(false);
        assert(panel.initialPanelResult() == "plane-query");
        atomicAvailable = true;
        panel.m_savedCrtc = nullptr;
        panel.m_restoreSavedRoute = true;
        panel.m_savedConnectors.clear();
        panel.finishGreeterHandoff();
        assert(!panel.m_handoffRequested && panel.m_modeSet && !panel.paused());
#ifdef DRM_IOCTL_MODE_CLOSEFB
        const auto route = panel.m_route;
        panel.m_route = {};
        panel.m_greeterPipe = 0;
        panel.m_greeterFrame = std::make_shared<PlanuxLoginFrame::Decode>();
        const auto leave = [&](bool armed) {
            lockCrtc.buffer_id = videoPrimary = 51;
            panel.m_quiescing = panel.m_paused = false;
            if (armed) panel.requestGreeterHandoff();
            panel.m_quiescing = panel.m_paused = true;
            return panel.handoffGreeterFrame();
        };
        assert(!leave(false) && !leave(true) && !loginCloses);
        panel.m_greeterFrame->image = QImage(16, 9, QImage::Format_RGB32);
        panel.m_greeterFrame->image.fill(0xff163478);
        panel.m_greeterFrame->done.store(true);
        const QByteArray previous(front.constData(), front.size());
        rejectReadback = true;
        assert(!leave(true) && !loginCloses && panel.m_fb[1] == 52);
        rejectReadback = false;
        rejectClose = true;
        assert(!leave(true) && loginCloses == 1 && panel.m_fb[1] == 52);
        rejectClose = false;
        assert(leave(true) && loginCloses == 2 && panel.m_fb[1] == 0);
        assert(!panel.handoffGreeterFrame() && front == previous && panel.m_fb[0] == 51);
        // The installed launcher exports PLANUX_DESKTOP=plaos before running
        // the greeter. Its single eDP is therefore a real group route, even
        // though there is no logged-in desktop. Never rebind its saved FB.
        panel.m_route = route;
        panel.m_restoreSavedRoute = false;
        panel.m_fb[1] = 52;
        panel.m_route.internal = false;
        assert(!leave(true) && loginCloses == 2);
        panel.m_route = route;
        panel.m_route.rotation = 90;
        assert(!leave(true) && loginCloses == 2);
        panel.m_route = route;
        panel.m_route.pipe.crtc = 22;
        assert(!leave(true) && loginCloses == 2);
        panel.m_route = route;
        panel.m_route.scan.translate(1, 0);
        assert(!leave(true) && loginCloses == 2);
        panel.m_route = route;
        panel.m_planuxLocked = true;
        assert(!leave(true) && loginCloses == 2);
        panel.m_planuxLocked = false;
        assert(leave(true) && loginCloses == 3 && panel.m_fb[1] == 0);
        assert(!panel.handoffGreeterFrame() && front == previous && !panel.m_restoreSavedRoute);
        checkGreeterTeardown(panel, false, true);
        checkGreeterTeardown(panel, true, false);
        checkGreeterTeardown(panel, true, true);
        panel.m_restoreSavedRoute = true;
        for (int y = 0; y < 1080; ++y) {
            const char *row = back.constData() + y * panel.m_pitch[1];
            const auto *pixels = reinterpret_cast<const QRgb *>(row);
            for (int x = 0; x < 1920; ++x) assert(pixels[x] == 0xff163478);
            for (unsigned i = 1920 * 4; i < panel.m_pitch[1]; ++i) assert(row[i] == 0);
        }
        panel.m_greeterFrame.reset();
        panel.m_greeterPipe = -1;
        panel.m_fb[1] = 52;
        panel.m_route = route;
        panel.m_paused = panel.m_quiescing = false;
#else
        Q_UNUSED(front);
        Q_UNUSED(back);
#endif
        panel.m_modeSet = false;
        lockCrtc.buffer_id = 51;
        videoPrimary = original;
        atomicAvailable = atomicBefore;
        videoDevice = -1;
        loginSwap = false;
        qInfo("Verified initial login swap, full mode fallback and isolated public greeter frame");
    }

    static void checkDirectLock(DrmOutput &panel, Plan &plan)
    {
        constexpr int pitch = 1920 * 4 + 16;
        QByteArray front(pitch * 1080, char(0x6d)), back(pitch * 1080, char(0x6d));
        panel.m_map[0] = front.data();
        panel.m_map[1] = back.data();
        for (int i : {0, 1}) {
            panel.m_pitch[i] = pitch;
            panel.m_size[i] = front.size();
        }
        PlanuxLoginFrame::Decode login;
        assert(!panel.deferLockMode(plan) && !panel.prepareLoginScanout(plan, login));
        panel.m_modeSet = false;
        assert(!panel.prepareLoginScanout(plan, login)); // A locked route never paints the public backdrop.
        assert(panel.initialPanelBackground() == QStringLiteral("none"));
        panel.setPlanuxLocked(false);
        assert(panel.prepareLoginScanout(plan, login));
        assert(panel.initialPanelBackground() == QStringLiteral("base"));
        assert(*reinterpret_cast<const QRgb *>(front.constData()) == 0xff0b1c38);
        login.image = QImage(16, 9, QImage::Format_RGB32);
        login.image.fill(0xff173ea4);
        login.done.store(true);
        assert(panel.prepareLoginScanout(plan, login));
        assert(panel.initialPanelBackground() == QStringLiteral("wallpaper"));
        assert(*reinterpret_cast<const QRgb *>(front.constData()) == 0xff173ea4);
        assert(back == QByteArray(back.size(), char(0x6d)));
        checkLoginPlane(panel, front, back);
        panel.m_changing = true;
        assert(!panel.prepareLoginScanout(plan, login) && !panel.deferLockMode(plan));
        panel.setPlanuxLocked(true);
        assert(panel.deferLockMode(plan));
        const auto reject = [&](auto &field, auto invalid) {
            const auto saved = field;
            field = invalid;
            assert(!panel.deferLockMode(plan));
            field = saved;
        };
        reject(panel.m_planuxLocked, false);
        reject(panel.m_changing, false);
        reject(panel.m_paused, true);
        reject(panel.m_modeSet, true);
        reject(panel.m_scanoutSealed, true);
        reject(panel.m_externalPending, true);
        reject(panel.m_fb[0], 0u);
        reject(panel.m_pendingBuffer, 1);
        reject(plan.invalidProfile, true);
        reject(plan.heads[0].internal, false);
        reject(plan.heads[0].pipe.crtc, 22u);
        reject(plan.heads[0].identity, QString("port-card1-eDP-1"));
        plan.heads.append(panel.m_route);
        assert(!panel.deferLockMode(plan));
        plan.heads.removeLast();
        assert(panel.activateGroup(plan, nullptr, nullptr, true));
        assert(lockModes == 0 && !panel.m_modeSet);
        panel.m_changing = false;
        assert(panel.awaitingLockMode() && !panel.canQueueFrame());
        assert(!panel.paintLock(1, {}, false) && !panel.paintLock(LockPower::On, {}, false));
        lockIsolated = false;
        assert(!panel.paintLock(0, {}, true) && !panel.m_modeSet && lockModes == 0);
        lockIsolated = true;
        rejectLockMode = true;
        assert(!panel.paintLock(0, {}, true) && !panel.m_modeSet && lockModes == 1);
        assert(panel.paintLock(LockPower::Quiesce, {}, true));
        assert(panel.awaitingLockMode() && !panel.canQueueFrame());
        rejectLockMode = false;
        lockVerified = false;
        assert(!panel.paintLock(0, {}, true) && panel.awaitingLockMode());
        assert(!panel.outputStatus().first().toObject()["active"].toBool());
        assert(!panel.paintLock(LockPower::On, {}, true));
        assert(!panel.paintLock(LockPower::Off, {}, true));
        assert(!panel.paintLock(1, {}, false));
        assert(panel.paintLock(LockPower::Quiesce, {}, true));
        lockVerified = true;
        const auto before = lockModes;
        assert(panel.paintLock(0, {}, true) && !panel.awaitingLockMode());
        assert(panel.outputStatus().first().toObject()["active"].toBool());
        assert(panel.m_modeSet && !panel.canQueueFrame());
        assert(lockModes == before + 1 && isolationAttempts == 6);
        assert(back == QByteArray(back.size(), 0));
        assert(front != back);
        panel.m_modeSet = false;
        panel.m_changing = true;
        assert(panel.activateGroup(plan, nullptr, nullptr, false));
        assert(panel.m_modeSet && !panel.awaitingLockMode() && lockModes == before + 2);
        panel.m_modeSet = false;
        assert(panel.activateGroup(plan, nullptr, nullptr, true));
        assert(panel.awaitingLockMode());
        qInfo("Single-panel wake, isolated lock retry and public first-frame tests passed");
        panel.m_map[0] = panel.m_map[1] = nullptr;
    }

    static void checkLockedPanel(LogindBridge &bridge, const LogindDevice &device)
    {
        DrmOutput panel;
        panel.m_bridge = &bridge;
        assert(bridge.duplicateDevice(device, &panel.m_device, nullptr));
        lockFd = panel.deviceFd();
        auto &h = panel.m_route;
        h.name = "card1-eDP-1";
        h.card = panel.m_devicePath = panel.m_renderCard = "/dev/dri/card1";
        h.internal = true;
        h.identity = QString(64, 'a');
        h.setup = "extend-panel";
        h.connector = panel.m_connector = 11;
        panel.m_crtc = 21;
        h.pipe = {31, 21, 0};
        h.mode = panel.m_mode = mode(1920, 1080, 144);
        h.mode.clock = panel.m_mode.clock = 307296;
        auto idle = mode(1920, 1080, 60);
        idle.clock = 128040;
        h.modes = {h.mode, idle};
        h.rect = h.scan = panel.m_geometry = QRect(0, 0, 1920, 1080);
        panel.m_storage = h.scan.size();
        panel.m_modeSet = true;
        panel.m_fb[0] = 51;
        panel.m_fb[1] = 52;
        char maps[2]{};
        panel.m_map[0] = &maps[0];
        panel.m_map[1] = &maps[1];
        lockCrtc.crtc_id = 21;
        lockCrtc.mode_valid = 1;
        lockCrtc.mode = h.mode;
        lockCrtc.buffer_id = 51;
        lockEncoder.encoder_id = 31;
        lockEncoder.crtc_id = 21;
        Plan plan;
        plan.heads = {h};
        plan.storage = plan.canvas = h.scan.size();
        plan.renderCard = h.card;
        const auto reusable = [&] { return panel.canRetainLockedPanel(plan); };
        lockVerified = true;
        assert(!reusable()); // A desktop coincidentally using the same FB is not a lock.
        panel.setPlanuxLocked(true);
        assert(reusable());
        const auto reject = [&](auto &property, auto invalid) {
            const auto saved = property;
            property = invalid;
            assert(!reusable());
            property = saved;
        };
        reject(lockVerified, false);
        reject(lockCrtc.crtc_id, 0u);
        reject(lockCrtc.mode_valid, 0);
        reject(lockCrtc.buffer_id, 52u);
        reject(lockCrtc.mode.hsync_start, 1);
        reject(lockEncoder.encoder_id, 0u);
        reject(lockEncoder.crtc_id, 19u);
        reject(panel.m_paused, true);
        reject(panel.m_scanoutSealed, true);
        reject(panel.m_externalPending, true);
        reject(panel.m_pendingBuffer, 1);
        reject(panel.m_externalScanout, true);
        reject(panel.m_cursorActive, true);
        reject(panel.m_overlay.overlay.id, 93u);
        reject(panel.m_front, 1);
        reject(panel.m_fb[1], 0u);
        reject(plan.invalidProfile, true);
        reject(plan.renderNode, QString("/dev/dri/renderD129"));
        reject(plan.heads[0].identity, QString("port-card1-eDP-1"));
        reject(plan.heads[0].internal, false);
        reject(plan.heads[0].rotation, 180);
        reject(plan.heads[0].pipe.encoder, 37u);
        reject(plan.heads[0].mode.clock, 90000u);
        reject(plan.heads[0].pipe.crtc, 24u);
        reject(plan.heads[0].scale, 1.5);
        lockCrtc.mode = panel.m_mode = idle;
        assert(reusable());
        reject(plan.heads[0].modes[1].vsync_end, 1);
        reject(panel.m_vrrApplied, true);
        reject(panel.m_route.idleRefreshRejected, true);
        lockCrtc.mode = panel.m_mode = h.mode;
        plan.heads.append(h);
        assert(!reusable());
        plan.heads.removeLast();
        assert(reusable() && !panel.canQueueFrame() && blanked == 0);
        checkDirectLock(panel, plan);
        panel.m_map[0] = panel.m_map[1] = nullptr;
        panel.m_fb[0] = panel.m_fb[1] = 0;
        panel.forcePause();
        assert(!panel.awaitingLockMode());
        assert(!reusable());
        lockFd = -1;
    }

    static void check(LogindBridge &bridge, const LogindDevice &device)
    {
        DrmOutput root;
        root.m_peers = {new DrmOutput(&root), new DrmOutput(&root)};
        int i = 0;
        for (auto *head : root.group()) {
            head->m_bridge = &bridge;
            assert(bridge.duplicateDevice(device, &head->m_device, nullptr));
            head->m_devicePath = i ? "card2" : "card1";
            head->m_route.connector = head->m_connector = 11 + i;
            head->m_crtc = i == 2 ? 22 : 21;
            head->m_route.rect = QRect(i * 1920, 0, 1920, 1080);
            head->m_modeSet = true;
            ++i;
        }
        root.m_geometry = QRect(0,0,5760,1080);
        // The software override must crop each viewport, including the
        // last row, without painting across scanline padding.
        QImage canvas(5760, 1080, QImage::Format_ARGB32);
        canvas.fill(Qt::black);
        canvas.setPixel(1920, 0, 0xff008800);
        canvas.setPixel(5759, 1079, 0xff884422);
        QImage left(1924, 1080, QImage::Format_ARGB32);
        QImage right(1924, 1080, QImage::Format_ARGB32);
        left.fill(Qt::white);
        right.fill(Qt::white);
        root.m_peers[0]->m_map[1] = left.bits();
        root.m_peers[1]->m_map[1] = right.bits();
        for (auto *head : root.m_peers) head->m_pitch[1] = left.bytesPerLine();
        assert(root.copyPeers(canvas, 1));
        assert(left.pixel(0, 0) == 0xff008800 && right.pixel(1919, 1079) == 0xff884422);
        assert(left.pixel(1920, 0) == 0xffffffff && right.pixel(1920, 1079) == 0xffffffff);
        for (auto *head : root.m_peers) head->m_map[1] = nullptr;
        root.watchGroup();
        vrrDevice = root.deviceFd();
        root.m_route.name = "mock-eDP-1";
        {
            using R = DrmOutput::RateResult;
            testingRate = atomicAvailable = true;
            auto peers = root.m_peers;
            auto saved = root.m_route;
            auto fast = mode(1920,1080,144), slow = mode(1920,1080,60);
            fast.clock = 307296;
            slow.clock = 128040;
            root.m_route.internal = true;
            root.m_route.mode = root.m_mode = fast;
            root.m_route.modes = {fast,slow};
            assert(root.adaptRefresh(true) == R::Inactive);
            root.m_peers.clear();
            root.m_route.requestedHz = 144;
            assert(root.adaptRefresh(true) == R::Inactive);
            root.m_route.requestedHz = 0;
            root.m_externalPending = true;
            assert(root.adaptRefresh(true) == R::Busy);
            root.m_externalPending = false;
            const auto fresh = root.m_route;
            needModeset = true;
            assert(root.adaptRefresh(true) == R::Rejected && root.refreshRate() == 144);
            assert(!liveBlobs && !rateChanges);
            needModeset = false;
            assert(root.adaptRefresh(true) == R::Inactive);
            root.m_route = fresh;
            rejectRate = true;
            assert(root.adaptRefresh(true) == R::Rejected && root.refreshRate() == 144);
            rejectRate = false;
            root.m_route = fresh;
            rejectReal = true;
            assert(root.adaptRefresh(true) == R::Rejected && root.refreshRate() == 144);
            rejectReal = false;
            assert(root.adaptRefresh(true) == R::Inactive && !liveBlobs && !rateChanges);
            root.m_route = fresh;
            for (int i = 0; i < 100; ++i) {
                assert(root.adaptRefresh(true) == R::Changed && testedRate == 60);
                assert(root.adaptRefresh(true) == R::Unchanged && root.refreshRate() == 60);
                assert(root.adaptRefresh(false) == R::Changed && testedRate == 144);
                assert(root.refreshRate() == 144 && !liveBlobs);
            }
            assert(rateChanges == 200);
            assert(root.adaptRefresh(true) == R::Changed);
            needModeset = true;
            assert(root.adaptRefresh(false) == R::Rejected && root.refreshRate() == 60);
            assert(!liveBlobs && rateChanges == 201);
            needModeset = false;
            root.m_peers = peers;
            root.m_route = saved;
            root.m_mode = {};
            testingRate = atomicAvailable = false;
        }
        root.m_route.vrrRequested = true;
        root.configureVrr();
        assert(!root.m_vrrAvailable && !commits);
        atomicAvailable = true;
        root.configureVrr();
        assert(!root.m_vrrAvailable && !commits);
        root.m_route.vrrCapable = true;
        rejectVrr = true;
        root.configureVrr();
        assert(root.m_vrrAvailable && !root.m_vrrApplied && !commits);
        rejectVrr = false;
        root.configureVrr();
        assert(root.m_vrrApplied && commits==1);
        root.setPlanuxLocked(true);
        root.configureVrr();
        assert(!root.m_vrrApplied && commits==2);
        root.setPlanuxLocked(false);
        assert(root.m_vrrApplied && commits==3);
        root.configureVrr(true);
        assert(!root.m_vrrApplied && commits==4);
        atomicAvailable = false;
        assert(root.m_peers[0]->m_eventFd == root.m_peers[1]->m_eventFd);
        assert(root.m_eventFd != root.m_peers[0]->m_eventFd);
        auto share = [&] { return root.shareFrame(111, 42, DRM_FORMAT_XRGB8888, 23040, 0, 0); };
        rejectImport = true;
        assert(!share() && closedHandles == 1);
        rejectImport = false;
        assert(share() && imports == 2);
        // Two cards can both have a local FB 41. A slow CRTC must not
        // prevent another screen acquiring and presenting its next image.
        root.setLocalRendering(true);
        QVector<quint64> receipts;
        auto connection = QObject::connect(&root, &DrmOutput::externalFramePresented,
            [&](quint64 token, const auto &) { receipts.append(token); });
        const auto local = [](int index, int n) { return (quint64(index+1)<<56) | n; };
        assert(root.queueLocalFramebuffer(0,41,local(0,1),nullptr));
        assert(root.queueLocalFramebuffer(1,41,local(1,1),nullptr));
        assert(root.queueLocalFramebuffer(2,51,local(2,1),nullptr));
        assert(flips.size()==3 && flips[0].fd!=flips[1].fd && flips[1].fd==flips[2].fd);
        auto flipAt = [&](int n) { DrmOutput::pageFlipHandler(flips[n].fd,1,1,1,flips[n].cookie); };
        flipAt(1); flipAt(1);
        assert(receipts.size()==1 && receipts[0]==local(1,1));
        assert(!root.queueLocalFramebuffer(0,42,local(0,2),nullptr));
        assert(!root.queueLocalFramebuffer(1,41,local(1,2),nullptr));
        assert(root.queueLocalFramebuffer(1,42,local(1,2),nullptr));
        flipAt(3);
        assert(root.externalFramePending() && receipts.last()==local(1,2));
        flipAt(2); flipAt(0);
        assert(receipts.size()==4 && !root.externalFramePending());
        auto *video = root.outputAt(1);
        video->m_mode = mode(1920,1080);
        video->m_cursorSupported = true;
        video->m_route.pipe.index = 0;
        videoDevice = video->m_eventFd;
        const QRect rect(100,120,1280,720);
        const auto offer = [&] { return root.queueVideoOverlay(1,42,91,rect,local(1,3)); };
        assert(!offer()); // cross-card
        root.m_renderCard = "card2";
        assert(!offer()); // no atomic support
        atomicAvailable = true;
        rejectPlaneTest = true;
        assert(!offer() && planeTests==1 && !video->m_overlay && !root.externalFramePending());
        rejectPlaneTest = false;
        rejectPlaneFlip = true;
        assert(!offer() && planeTests==2 && !video->m_overlay && flips.size()==4);
        rejectPlaneFlip = false;
        assert(offer() && planeTests==3 && !offer() && root.externalFramePending());
        flipAt(4);
        assert(video->m_scanning==42 && video->m_overlay && receipts.last()==local(1,3));
        assert(root.queueVideoOverlay(1,42,92,rect,local(1,4)) && planeTests==3);
        flipAt(4);
        assert(root.externalFramePending() && video->m_scanning==42);
        flipAt(5);
        assert(!root.queueVideoOverlay(1,42,93,rect.translated(1,0),local(1,5)));
        assert(root.queueLocalFramebuffer(1,43,local(1,5),nullptr));
        assert(video->m_overlay && video->m_scanning==42);
        flipAt(6);
        assert(!video->m_overlay && video->m_scanning==43 && receipts.last()==local(1,5));
        videoPrimary=43;
        int serial=6;
        for (auto format : {DRM_FORMAT_NV12, DRM_FORMAT_P010}) {
            const auto testCount=planeTests;
            auto submit=[&](uint32_t fmt) {
                return root.queueVideoOverlay(1,videoPrimary,94,rect,local(1,serial),fmt);
            };
            wrongEncoding=true;
            assert(!submit(format) && planeTests==testCount);
            wrongEncoding=false;
            immutableFullRange=true;
            assert(!submit(format) && planeTests==testCount);
            immutableFullRange=false;
            assert(submit(format) && planeTests==testCount+1);
            flipAt(flips.size()-1);
            assert(video->m_overlay.format==format && receipts.last()==local(1,serial));
            ++serial;
            assert(!submit(format==DRM_FORMAT_NV12 ? DRM_FORMAT_P010 : DRM_FORMAT_NV12));
            assert(root.queueLocalFramebuffer(1,videoPrimary+1,local(1,serial),nullptr));
            flipAt(flips.size()-1);
            ++videoPrimary;
            ++serial;
            assert(!video->m_overlay && video->m_scanning==videoPrimary);
        }
        const auto tiled=I915_FORMAT_MOD_Y_TILED;
        const auto compressed=I915_FORMAT_MOD_Y_TILED_GEN12_MC_CCS;
        auto modified=[&](uint32_t fmt,uint64_t mod) {
            return root.queueVideoOverlay(1,videoPrimary,95,rect,local(1,serial),fmt,mod);
        };
        assert(!modified(DRM_FORMAT_NV12,tiled)); // legacy list is not modifier support
        offerModifiers=true;
        truncateBlob=true;
        assert(!modified(DRM_FORMAT_NV12,tiled));
        truncateBlob=false;
        std::vector<VideoPlane::Pair> pairs;
        root.videoModifiers([](void *ctx,uint32_t f,uint64_t m) {
            static_cast<std::vector<VideoPlane::Pair> *>(ctx)->emplace_back(f,m);
        },&pairs);
        assert(pairs.size()==4 && pairs[0]==VideoPlane::Pair(DRM_FORMAT_NV12,tiled)
               && pairs[1]==VideoPlane::Pair(DRM_FORMAT_P010,compressed));
        for (auto fmt : {DRM_FORMAT_NV12,DRM_FORMAT_P010}) {
            int before=planeTests;
            auto mod=fmt==DRM_FORMAT_NV12 ? tiled : compressed;
            assert(!modified(fmt,fmt==DRM_FORMAT_NV12 ? compressed : tiled) && planeTests==before);
            assert(modified(fmt,mod) && planeTests==before+1);
            flipAt(flips.size()-1);
            assert(video->m_overlay.modifier==mod);
            ++serial;
            assert(modified(fmt,mod) && planeTests==before+1);
            flipAt(flips.size()-1);
            ++serial;
            rejectPlaneTest=true;
            assert(!modified(fmt,DRM_FORMAT_MOD_LINEAR) && planeTests==before+2);
            assert(video->m_overlay.modifier==mod && !root.externalFramePending());
            rejectPlaneTest=false;
            assert(modified(fmt,DRM_FORMAT_MOD_LINEAR) && planeTests==before+3);
            flipAt(flips.size()-1);
            assert(video->m_overlay.modifier==DRM_FORMAT_MOD_LINEAR);
            ++serial;
            assert(modified(fmt,mod) && planeTests==before+4);
            flipAt(flips.size()-1);
            assert(video->m_overlay.modifier==mod);
            assert(root.queueLocalFramebuffer(1,videoPrimary+1,local(1,++serial),nullptr));
            flipAt(flips.size()-1);
            ++videoPrimary;
            ++serial;
        }
        offerModifiers=false;
        qInfo("DRM IN_FORMATS offset masks, truncated blobs, tiled NV12, compressed P010 and modifier changes passed");
        flips.resize(4);
        receipts.resize(4);
        videoDevice = -1;
        atomicAvailable = false;
        root.m_renderCard.clear();
        video->m_mode = {};
        video->m_cursorSupported = false;
        qInfo("DRM overlay discovery, NV12/P010 color checks, test-only rejection, event routing and atomic fallback passed");
        rejectFlip = EBUSY;
        assert(!root.queueLocalFramebuffer(0,42,local(0,2),nullptr) && root.transientFlipFailure());
        rejectFlip = 0;
        assert(root.queueLocalFramebuffer(0,42,local(0,2),nullptr));
        root.invalidateFlipEvents();
        flipAt(4);
        assert(receipts.size()==4 && !root.externalFramePending());
        QObject::disconnect(connection);
        flips.clear();
        root.setLocalRendering(false);
        int frames = 0;
        QObject::connect(&root, &DrmOutput::externalFramePresented, [&](uint64_t token, const auto &) {
            assert(token == uint64_t(++frames));
        });
        auto deliver = [](const Flip &flip) {
            DrmOutput::pageFlipHandler(flip.fd, 1, 1, 1, flip.cookie);
        };
        QString error;
        rejectFlip = EBUSY;
        assert(!root.queueExternalFramebuffer(111, 1, &error));
        assert(root.transientFlipFailure() && flips.isEmpty() && !frames);
        rejectFlip = EIO;
        assert(!root.queueExternalFramebuffer(111, 1, &error));
        assert(!root.transientFlipFailure() && flips.isEmpty() && !frames);
        rejectFlip = 0;
        for (auto *head : root.m_peers) head->m_externalScanout = false;
        if (!root.queueExternalFramebuffer(111, 1, &error)) qFatal("%s", qPrintable(error));
        assert(flips.size() == 1 && flips[0].fb == 111);
        deliver(flips[0]);
        assert(frames == 1);
        flips.clear();
        assert(root.queueExternalFramebuffer(111, 2));
        assert(flips.size() == 3 && flips[0].fb == 222 && flips[1].fb == 222 && flips[2].fb == 111);
        deliver(flips[2]); deliver(flips[2]);
        deliver({flips[2].fd, 0, flips[0].cookie});
        deliver(flips[1]);
        assert(frames == 1 && root.externalFramePending());
        deliver(flips[0]);
        assert(frames == 2 && !root.externalFramePending());
        root.unshareFrame(111, true);
        assert(removed == 1 && closedHandles == 2);
        assert(share());
        for (uint32_t id = 112; id <= 116; ++id)
            assert(root.shareFrame(id,42,DRM_FORMAT_XRGB8888,23040,0,0));
        root.m_mode.vrefresh = 60;
        root.m_peers[0]->m_mode.vrefresh = 144;
        root.m_peers[1]->m_mode.vrefresh = 75;
        assert(root.pacingRate() == 144);
        for (auto *head : root.m_peers) head->m_externalScanout = false;
        flips.clear();
        assert(root.queueExternalFramebuffer(111, 3));
        assert(flips.size()==1);
        deliver(flips[0]);
        assert(frames==3 && root.scanoutBusy(111));
        assert(!root.queueExternalFramebuffer(111, 4));
        flips.clear();
        assert(root.queueExternalFramebuffer(112, 4));
        assert(flips.size()==3);
        const Flip slow = flips[2], medium = flips[1];
        deliver(flips[0]);
        assert(frames==4 && !root.externalFramePending() && root.scanoutBusy(111));
        assert(root.queueExternalFramebuffer(113, 5) && flips.size()==4);
        deliver(flips[3]);
        assert(frames==5 && root.m_mailbox==113);
        assert(root.queueExternalFramebuffer(114, 6) && flips.size()==5);
        deliver(flips[4]);
        assert(frames==6 && root.m_mailbox==114 && root.m_superseded==1);
        assert(!root.scanoutBusy(113) && root.scanoutBusy(112) && root.scanoutBusy(114));
        deliver(slow);
        assert(flips.size()==6 && flips.last().fb==114 && root.scanoutBusy(111));
        deliver(medium);
        assert(flips.size()==7 && !root.scanoutBusy(111));
        deliver(medium);
        assert(frames==6 && flips.size()==7);
        assert(root.queueExternalFramebuffer(111, 7));
        int failures = 0;
        QObject::connect(&root, &DrmOutput::deferredFlipFailed, [&](const QString &) { ++failures; });
        rejectFlip = ENODEV;
        deliver(flips[5]);
        assert(!failures);
        QCoreApplication::processEvents();
        assert(failures==1);
        rejectFlip = 0;
        root.beginChange();
        assert(root.blankForChange() && blanked == 3);
        assert(!root.canQueueFrame());
        for (const auto &flip : std::as_const(flips)) deliver(flip);
        assert(frames == 6 && !root.externalFramePending() && !root.scanoutBusy(111));
        root.forcePause();
        for (const auto &flip : std::as_const(flips)) deliver(flip);
        assert(frames == 6);
        root.retireGroup();
        assert(root.paused() && root.m_peers.isEmpty() && root.outputStatus().isEmpty());
        assert(!root.canQueueFrame() && !root.hasCurrentDevice());
    }
};

void exerciseDisplays(LogindBridge &bridge, const LogindDevice &device)
{
    DrmOutputTestAccess::checkLoginFrame();
    testRouting();
    testLiveLayout();
    testSetups();
    DrmOutputTestAccess::checkLockedPanel(bridge, device);
    DrmOutputTestAccess::check(bridge, device);
}
