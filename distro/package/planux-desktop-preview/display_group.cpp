#include "drm_output.h"
#include "output_selection.h"
#include "idle_refresh.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <cstring>
#include <memory>
#include <xf86drm.h>
#include <drm_fourcc.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace {
bool fail(QString *error, const QString &message)
{
    if (error) *error = message;
    return false;
}

bool sysFlag(const QString &path, const QByteArray &expected)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.readLine().trimmed() == expected;
}

struct Property {
    uint32_t id = 0;
    uint64_t value = 0;
};

Property kmsProperty(int fd, uint32_t object, uint32_t type, const char *name)
{
    std::unique_ptr<drmModeObjectProperties, decltype(&drmModeFreeObjectProperties)> props(
        drmModeObjectGetProperties(fd, object, type), drmModeFreeObjectProperties);
    if (!props) return {};
    for (uint32_t i = 0; i < props->count_props; ++i) {
        std::unique_ptr<drmModePropertyRes, decltype(&drmModeFreeProperty)> p(
            drmModeGetProperty(fd, props->props[i]), drmModeFreeProperty);
        if (p && !strcmp(p->name, name)) return {p->prop_id, props->prop_values[i]};
    }
    return {};
}

bool setVrr(int fd, uint32_t crtc, uint32_t prop, bool enabled)
{
    std::unique_ptr<drmModeAtomicReq, decltype(&drmModeAtomicFree)> request(
        drmModeAtomicAlloc(), drmModeAtomicFree);
    return request && drmModeAtomicAddProperty(request.get(), crtc, prop, enabled) >= 0
        && !drmModeAtomicCommit(fd, request.get(), DRM_MODE_ATOMIC_TEST_ONLY, nullptr)
        && !drmModeAtomicCommit(fd, request.get(), 0, nullptr);
}

QString usableRenderNode(const QString &sys)
{
    const auto vendor = sys + "/device/vendor";
    const QString icd = sysFlag(vendor, "0x8086") ? "intel" :
                        sysFlag(vendor, "0x1002") ? "radeon" :
                        sysFlag(vendor, "0x10de") ? "nvidia" : "";
    if (!icd.isEmpty() && !QFileInfo::exists("/usr/share/vulkan/icd.d/" + icd + "_icd.json"))
        return {};
    const QDir nodes(sys + "/device/drm");
    for (const auto &name : nodes.entryList({"renderD[0-9]*"}, QDir::Dirs)) {
        const QString path = "/dev/dri/" + name;
        struct stat st{};
        if (!stat(path.toLocal8Bit().constData(), &st) && S_ISCHR(st.st_mode) &&
            access(path.toLocal8Bit().constData(), R_OK | W_OK) == 0) return path;
    }
    return {};
}

bool probe(const QString &path, const LogindDevice &device, QVector<PlanuxDisplay::Head> &heads)
{
    const int fd = device.fd;
    std::unique_ptr<drmModeRes, decltype(&drmModeFreeResources)> res(drmModeGetResources(fd), drmModeFreeResources);
    if (!res || res->count_crtcs > 32) return false;
    const QString sys = "/sys/class/drm/" + QFileInfo(path).fileName();
    char *render = drmGetRenderDeviceNameFromFd(fd);
    const bool usable = render && access(render, R_OK | W_OK) == 0;
    free(render);
    for (int i = 0; i < res->count_connectors; ++i) {
        std::unique_ptr<drmModeConnector, decltype(&drmModeFreeConnector)> c(
            drmModeGetConnector(fd, res->connectors[i]), drmModeFreeConnector);
        if (!c) return false;
        if (c->connection != DRM_MODE_CONNECTED) continue;
        PlanuxDisplay::Head h;
        h.card = path;
        h.connector = c->connector_id;
        h.name = QFileInfo(path).fileName() + "-" +
            QString::fromLatin1(drmModeGetConnectorTypeName(c->connector_type)) + "-" +
            QString::number(c->connector_type_id);
        QFile edid("/sys/class/drm/" + h.name + "/edid");
        h.identity = PlanuxDisplay::displayIdentity(edid.open(QIODevice::ReadOnly) ? edid.read(128) : QByteArray(), h.name);
        h.vrrCapable = kmsProperty(fd, h.connector, DRM_MODE_OBJECT_CONNECTOR, "vrr_capable").value == 1;
        h.internal = c->connector_type == DRM_MODE_CONNECTOR_eDP ||
                     c->connector_type == DRM_MODE_CONNECTOR_LVDS ||
                     c->connector_type == DRM_MODE_CONNECTOR_DSI;
        h.boot = sysFlag(sys + "/device/boot_vga", "1");
        h.render = usable;
        for (int j = 0; j < c->count_modes; ++j) h.modes.append(c->modes[j]);
        QVector<uint32_t> encoders;
        for (int j = 0; j < c->count_encoders; ++j) encoders.append(c->encoders[j]);
        for (auto id : OutputSelection::encoderCandidates(c->encoder_id, encoders)) {
            auto *encoder = drmModeGetEncoder(fd, id);
            if (!encoder) continue;
            for (int j = 0; j < res->count_crtcs; ++j) {
                if (!(encoder->possible_crtcs & (1u << j))) continue;
                PlanuxDisplay::Pipe pipe{id, res->crtcs[j], j};
                if (id == c->encoder_id && encoder->crtc_id == pipe.crtc) h.choices.prepend(pipe);
                else h.choices.append(pipe);
            }
            drmModeFreeEncoder(encoder);
        }
        heads.append(h);
    }
    return true;
}
}

DrmOutput::RateResult DrmOutput::adaptRefresh(bool idle)
{
    const auto *slow = PlanuxDisplay::idleTiming(m_route, outputCount(), m_vrrApplied);
    if (!slow || !hasCurrentDevice() || !m_modeSet || m_changing || m_paused ||
        m_quiescing || m_scanoutSealed || m_planuxLocked || m_localRendering)
        return RateResult::Inactive;
    const auto &target = idle ? *slow : m_route.mode;
    if (qAbs(PlanuxDisplay::modeHz(target) - refreshRate()) < .1)
        return RateResult::Unchanged;
    if (!canQueueFrame() || m_pendingFlipCookie || m_submitted || m_mailbox || !m_pendingHeads.isEmpty())
        return RateResult::Busy;

    // Change MODE_ID only. No framebuffer replacement, no seat handoff, and
    // no publication of the new clock until the kernel accepts the commit.
    const int fd = deviceFd();
    if (drmSetClientCap(fd, DRM_CLIENT_CAP_ATOMIC, 1)) return RateResult::Rejected;
    const auto property = kmsProperty(fd, m_crtc, DRM_MODE_OBJECT_CRTC, "MODE_ID");
    uint32_t blob = 0;
    if (!property.id || drmModeCreatePropertyBlob(fd, &target, sizeof(target), &blob))
        return RateResult::Rejected;
    std::unique_ptr<drmModeAtomicReq, decltype(&drmModeAtomicFree)> request(
        drmModeAtomicAlloc(), drmModeAtomicFree);
    const bool accepted = request &&
        drmModeAtomicAddProperty(request.get(), m_crtc, property.id, blob) >= 0 &&
        PlanuxDisplay::applyTiming([&](unsigned flags) {
            return drmModeAtomicCommit(fd, request.get(), flags, nullptr) == 0;
        });
    drmModeDestroyPropertyBlob(fd, blob);
    if (!accepted) {
        // A panel advertising two modes need not support seamless switching.
        // Keep the last committed timing and stop probing this route.
        m_route.idleRefreshRejected = true;
        return RateResult::Rejected;
    }
    m_mode = target;
    return RateResult::Changed;
}

void DrmOutput::configureVrr(bool restore)
{
    const int fd = deviceFd();
    if (!m_route.connector || !hasCurrentDevice() || m_scanoutSealed ||
        drmSetClientCap(fd, DRM_CLIENT_CAP_ATOMIC, 1)) return;
    auto property = kmsProperty(fd, m_crtc, DRM_MODE_OBJECT_CRTC, "VRR_ENABLED");
    if (!property.id) return;
    m_vrrAvailable = m_route.vrrCapable;
    if (m_vrrOriginal < 0) m_vrrOriginal = int(property.value != 0);
    const bool enabled = restore ? m_vrrOriginal != 0 : !m_planuxLocked && m_vrrAvailable && m_route.vrrRequested;
    if (property.value != uint64_t(enabled)) {
        if (!setVrr(fd, m_crtc, property.id, enabled))
            qWarning() << "VRR request rejected for" << m_route.name;
        property = kmsProperty(fd, m_crtc, DRM_MODE_OBJECT_CRTC, "VRR_ENABLED");
    }
    m_vrrApplied = property.id && property.value == 1;
}

bool DrmOutput::initializeGroup(const QString &preferred, QString *error)
{
    PlanuxDisplay::Plan plan;
    if (!planGroup(preferred, PlanuxDisplay::readProfile(), &plan, error)) return false;
    if (plan.heads.isEmpty()) return fail(error, "no connected displays");
    return installGroup(plan, error);
}

bool DrmOutput::planGroup(const QString &preferred, const QByteArray &profile,
                          PlanuxDisplay::Plan *plan, QString *error)
{
    auto &heads = plan->heads;
    QMap<QString, QString> renderers;
    const bool vulkan = qgetenv("PLAOS_DESKTOP_RENDER_MODE") == "vulkan";
    const QDir sys("/sys/class/drm");
    for (const auto &name : sys.entryList({"card[0-9]*"}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (name.contains('-') || !QFileInfo::exists(sys.filePath(name + "/dev"))) continue;
        const auto path = "/dev/dri/" + name;
        const auto driver = QFileInfo(sys.filePath(name + "/device/driver")).symLinkTarget();
        if (driver.endsWith("/simple-framebuffer") || driver.endsWith("/simpledrm")) continue;
        if (vulkan) {
            const auto node = usableRenderNode(sys.filePath(name));
            if (!node.isEmpty()) renderers.insert(path, node);
        }
        bool connected = false;
        for (const auto &port : sys.entryList({name + "-*"}, QDir::Dirs | QDir::NoDotAndDotDot))
            connected |= sysFlag(sys.filePath(port + "/status"), "connected");
        if (!connected) continue;
        struct stat st{};
        if (stat(path.toLocal8Bit().constData(), &st) || !S_ISCHR(st.st_mode))
            return fail(error, "missing KMS node for connected output: " + path);
        LogindDevice device;
        if (!m_bridge->acquireDevice(major(st.st_rdev), minor(st.st_rdev), false, &device, error))
            return false;
        const auto before = heads.size();
        const bool ok = probe(path, device, heads);
        m_bridge->releaseDevice(&device);
        if (!ok || before == heads.size()) return fail(error, "incomplete DRM inventory: " + path);
    }
    if (heads.isEmpty()) return true;
    const bool mirror = qgetenv("PLANUX_OUTPUT_MODE") == "mirror";
    PlanuxDisplay::identify(heads, mirror);
    QString firstCard = preferred;
    if (vulkan) {
        // A live QRhi device and all of its clients stay on the same GPU.
        const auto requested = !m_renderCard.isEmpty() ? m_renderCard :
            (qgetenv("PLANUX_GPU_EXPLICIT") == "1" ? preferred : QString());
        plan->renderCard = PlanuxDisplay::chooseRenderer(heads, renderers.keys(), requested);
        if (plan->renderCard.isEmpty()) return fail(error, "no usable Vulkan render node");
        plan->renderNode = renderers.value(plan->renderCard);
        if (!m_renderNode.isEmpty() && m_renderNode != plan->renderNode)
            return fail(error, "Vulkan render device changed");
        firstCard.clear();
        for (const auto &head : std::as_const(heads))
            if (head.card == plan->renderCard) firstCard = plan->renderCard;
    }
    if (!PlanuxDisplay::layout(heads, firstCard, vulkan && !firstCard.isEmpty(),
                               mirror, &plan->canvas, error)) return false;
    if (PlanuxDisplay::arrange(heads, profile, mirror, &plan->canvas, &plan->storage, error))
        return true;
    if (profile.isEmpty()) return false;
    plan->invalidProfile = true;
    qWarning() << "Ignoring invalid Planux display layout:" << (error ? *error : QString());
    return PlanuxDisplay::arrange(heads, {}, mirror, &plan->canvas, &plan->storage, error);
}

bool DrmOutput::installGroup(const PlanuxDisplay::Plan &plan, QString *error)
{
    const auto &heads = plan.heads;
    if (heads.isEmpty()) return false;
    m_renderCard = plan.renderCard;
    m_renderNode = plan.renderNode;
    m_storage = plan.storage;
    if (QCoreApplication::instance()) QCoreApplication::instance()->setProperty("planuxPrimeGpu", {});
    if (!m_renderCard.isEmpty() && m_renderCard != heads.first().card) {
        struct stat st{};
        if (stat(m_renderCard.toLocal8Bit().constData(), &st) || !S_ISCHR(st.st_mode))
            return fail(error, "invalid PRIME renderer card");
        if (!QCoreApplication::instance()) return fail(error, "missing PRIME application context");
        QCoreApplication::instance()->setProperty("planuxPrimeGpu",
            QVariantList{uint(major(st.st_rdev)), uint(minor(st.st_rdev))});
    }
    // Capture all original CRTC routes before changing any connector.
    for (const auto &route : std::as_const(heads)) {
        auto *head = route.card == heads.first().card && route.connector == heads.first().connector
            ? this : new DrmOutput(this);
        if (head != this) {
            head->m_follower = true;
            head->m_bridge = m_bridge;
            head->m_planuxLocked = m_planuxLocked;
            m_peers.append(head);
        }
        head->m_route = route;
        head->m_headFrames = head->m_superseded = 0;
        if (!head->selectAndAcquire(route.card, error)) return false;
    }
    m_geometry = QRect(QPoint(), plan.canvas);
    for (auto *head : group()) {
        if (!head->setMode(error)) return false;
    }
    watchGroup();
    m_presentedFrames = 0;
    m_changing = false;
    return true;
}

void DrmOutput::retireGroup()
{
    // Never restore the pre-login CRTC snapshot during a live topology change.
    QVector<LogindDevice> tickets;
    for (auto *head : group()) {
        head->m_modeSet = false;
        if (head->m_device.leaseInstance) tickets.append(head->m_device);
    }
    m_paused = true;
    destroyBuffers(true);
    qDeleteAll(m_peers);
    m_peers.clear();
    for (const auto &ticket : std::as_const(tickets))
        m_bridge->discardDevice(ticket);
    m_imageDirty = false;
    m_queuedFrame = {};
    m_route = {};
}

bool DrmOutput::blankForChange()
{
    for (auto *head : group())
        if (head->hasCurrentDevice() && !head->clearOverlay()) return false;
    invalidateFlipEvents();
    m_pendingBuffer = -1;
    m_externalPending = false;
    m_externalToken = 0;
    disableHardwareCursor();
    for (auto *head : group()) {
        if (head->hasCurrentDevice() && head->m_modeSet &&
            drmModeSetCrtc(head->deviceFd(), head->m_crtc, 0, 0, 0, nullptr, 0, nullptr)
            && errno != ENODEV && errno != ENOENT) return false;
        head->m_modeSet = false;
    }
    return true;
}

QVector<DrmOutput *> DrmOutput::group()
{
    auto heads = m_peers;
    heads.prepend(this);
    return heads;
}

QVector<QRect> DrmOutput::viewports() const
{
    QVector<QRect> rects{m_route.rect.isValid() ? m_route.rect : m_geometry};
    for (auto *head : m_peers) rects.append(head->m_route.rect);
    return rects;
}

QVariantList DrmOutput::scanoutMap()
{
    QVariantList views;
    bool transformed = false;
    QSet<QPoint> painted;
    for (auto *head : group()) {
        const auto &h = head->m_route;
        if (painted.contains(h.scan.topLeft())) continue;
        painted.insert(h.scan.topLeft());
        transformed |= h.rotation || h.rect != h.scan;
        views.append(QVariantMap{{"source", h.rect}, {"target", h.scan}, {"rotation", h.rotation}});
    }
    return transformed ? views : QVariantList();
}

QJsonArray DrmOutput::outputStatus()
{
    QJsonArray array;
    if (!m_route.connector && m_changing) return array;
    for (auto *head : group()) {
        const QRect rect = head->m_route.rect;
        array.append(QJsonObject{{"card", head->m_devicePath}, {"connector", head->m_connector},
            {"name", head->m_route.name}, {"rotation", head->m_route.rotation},
            {"displayId", head->m_route.identity}, {"setupId", head->m_route.setup},
            {"refreshRates", PlanuxDisplay::refreshChoices(head->m_route)},
            {"requestedHz", head->m_route.requestedHz}, {"vrrCapable", head->m_vrrAvailable},
            {"vrr", head->m_route.vrrRequested}, {"vrrEnabled", head->m_vrrApplied},
            {"scale", head->m_route.scale}, {"pixelWidth", head->m_route.scan.width()},
            {"pixelHeight", head->m_route.scan.height()},
            {"crtc", head->m_crtc}, {"primary", head == this}, {"x", rect.x()}, {"y", rect.y()},
            {"renderCard", m_renderCard}, {"renderNode", m_renderNode},
            {"width", rect.width()}, {"height", rect.height()}, {"refreshHz", head->refreshRate()},
            {"presentedFrames", qint64(head->m_headFrames)}, {"supersededFrames", qint64(head->m_superseded)},
            {"independent", m_localRendering || m_pool.size() >= 4},
            {"perOutputRendering", m_localRendering},
            {"pacing", m_localRendering || head == (m_pacer ? m_pacer : this)},
            {"active", head->m_modeSet && head->hasCurrentDevice()}});
    }
    return array;
}

bool DrmOutput::usesDevice(uint major, uint minor) const
{
    if (deviceMajor() == major && deviceMinor() == minor) return true;
    for (auto *head : m_peers)
        if (head->deviceMajor() == major && head->deviceMinor() == minor) return true;
    return false;
}

void DrmOutput::watchGroup()
{
    // Multiple borrows of one seatd lease share an event queue. Register a
    // single reader per card and always submit that card's flips on its fd.
    QHash<QString, int> readers;
    for (auto *head : group()) {
        if (!readers.contains(head->m_devicePath)) {
            const int fd = head->m_device.fd;
            readers.insert(head->m_devicePath, fd);
            head->destroyNotifier();
            head->m_notifier = new QSocketNotifier(fd, QSocketNotifier::Read, head);
            connect(head->m_notifier, &QSocketNotifier::activated, this, [this, fd] { drainCard(fd); });
        }
        head->m_eventFd = readers.value(head->m_devicePath);
    }
}

bool DrmOutput::refreshRoute(QString *error)
{
    QVector<PlanuxDisplay::Head> found;
    if (!probe(m_devicePath, m_device, found)) return fail(error, "cannot refresh DRM outputs");
    for (const auto &h : std::as_const(found)) {
        if (h.connector != m_route.connector) continue;
        for (const auto &p : h.choices) {
            if (p.crtc != m_route.pipe.crtc || p.encoder != m_route.pipe.encoder) continue;
            for (const auto &mode : h.modes) {
                if (mode.hdisplay == m_route.mode.hdisplay && mode.vdisplay == m_route.mode.vdisplay &&
                    mode.clock == m_route.mode.clock && mode.flags == m_route.mode.flags &&
                    mode.htotal == m_route.mode.htotal && mode.vtotal == m_route.mode.vtotal) {
                    m_route.pipe = p;
                    m_route.vrrCapable = h.vrrCapable;
                    m_route.mode = mode;
                    return true;
                }
            }
        }
    }
    return fail(error, "DRM routing changed while the seat was inactive");
}

// Vulkan images live on the primary GPU. For every other KMS file import the
// same DMA-BUF once, preserving its format, stride, offset and modifier. No
// GEM handle or framebuffer number is meaningful across two DRM files.
bool DrmOutput::shareFrame(uint32_t source, int dmaFd, uint32_t fourcc, uint32_t pitch,
                           uint32_t offset, uint64_t modifier)
{
    QHash<QString, uint32_t> fbs{{m_devicePath, source}};
    for (auto *head : m_peers) {
        const int fd = head->deviceFd();
        uint32_t handle = 0;
        if (!fbs.contains(head->m_devicePath)) {
            uint32_t pitches[4]{pitch}, offsets[4]{offset}, handles[4]{}, fb = 0;
            uint64_t modifiers[4]{modifier};
            if (!head->hasCurrentDevice() || drmPrimeFDToHandle(fd, dmaFd, &handles[0]) ||
                drmModeAddFB2WithModifiers(fd, storageSize().width(), storageSize().height(), fourcc,
                    handles, pitches, offsets, modifiers, &fb, DRM_MODE_FB_MODIFIERS)) {
                if (handles[0]) drmCloseBufferHandle(fd, handles[0]);
                unshareFrame(source, true);
                return false;
            }
            fbs.insert(head->m_devicePath, fb);
            handle = handles[0];
        }
        head->m_imports.insert(source, {fbs.value(head->m_devicePath), handle});
    }
    m_pool.insert(source);
    return true;
}

void DrmOutput::unshareFrame(uint32_t source, bool usable)
{
    m_pool.remove(source);
    for (auto *head : m_peers) {
        const auto item = head->m_imports.take(source);
        if (!usable || !item.handle || !head->hasCurrentDevice()) continue;
        drmModeRmFB(head->deviceFd(), item.fb);
        drmCloseBufferHandle(head->deviceFd(), item.handle);
    }
}

bool DrmOutput::copyPeers(const QImage &image, int index)
{
    for (auto *head : m_peers) {
        const auto rect = head->m_route.rect;
        if (!image.rect().contains(rect) || !head->m_map[index]) return false;
        if (head->m_route.rotation || (head->m_route.scan.isValid() && head->m_route.scan.size() != rect.size())) {
            const auto pixels = PlanuxDisplay::raster(image, head->m_route);
            if (pixels.isNull()) return false;
            for (int y = 0; y < pixels.height(); ++y)
                memcpy(static_cast<uchar *>(head->m_map[index]) + y * head->m_pitch[index],
                       pixels.constScanLine(y), size_t(pixels.width()) * 4);
            continue;
        }
        for (int y = 0; y < rect.height(); ++y)
            memcpy(static_cast<uchar *>(head->m_map[index]) + y * head->m_pitch[index],
                   image.constScanLine(rect.y() + y) + rect.x() * 4, size_t(rect.width()) * 4);
    }
    return true;
}

bool DrmOutput::routeCursor(const QImage &image, const QPoint &position,
                            const QPoint &hotspot, bool changed, QString *error)
{
    bool ok = true;
    for (auto *head : group()) {
        const auto rect = head->m_route.rect;
        const auto local = position - rect.topLeft();
        if (!QRect(position - hotspot, image.size()).intersects(rect)) head->hideLocalCursor();
        else {
            const auto &h = head->m_route;
            if (!h.rotation && rect.size() == h.scan.size()) {
                ok &= head->showLocalCursor(image, local, hotspot, changed, error);
                continue;
            }
            const QSize size = h.rotation % 180 ? h.scan.size().transposed() : h.scan.size();
            QTransform mapping;
            mapping.rotate(h.rotation);
            mapping.scale(double(size.width()) / rect.width(), double(size.height()) / rect.height());
            const auto at = QImage::trueMatrix(mapping, rect.width(), rect.height()).map(QPointF(local) + QPointF(.5,.5));
            // Keep the cursor visible even if the transformed sprite exceeds the KMS limit.
            QTransform shape;
            shape.rotate(h.rotation);
            const double scale = qMin(h.scale, qMin(double(head->m_cursorWidth) / qMax(image.width(),image.height()),
                                                     double(head->m_cursorHeight) / qMax(image.width(),image.height())));
            shape.scale(scale, scale);
            const auto hot = QImage::trueMatrix(shape, image.width(), image.height()).map(QPointF(hotspot) + QPointF(.5,.5));
            const auto sprite = changed || !head->m_cursorActive
                ? image.transformed(shape, Qt::SmoothTransformation) : image;
            ok &= head->showLocalCursor(sprite, QPoint(qFloor(at.x()), qFloor(at.y())),
                                        QPoint(qFloor(hot.x()), qFloor(hot.y())), changed, error);
        }
    }
    if (!ok) disableHardwareCursor();
    return ok;
}
