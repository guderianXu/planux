#pragma once

#include "drm_mode_selection.h"
#include <QRect>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QSet>
#include <QImage>
#include <QTransform>
#include <QDir>
#include <QFile>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QVector>
#include <algorithm>
#include <iterator>
#include <utility>

namespace PlanuxDisplay {
inline QByteArray readProfile()
{
    // Only confirmed layouts belong in HOME. Expire a preview even if the
    // Shell exits or hangs before it can remove the temporary file.
    const auto runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!runtime.isEmpty()) {
        QFile preview(runtime + "/plaos/displays-preview.json");
        if (preview.open(QIODevice::ReadOnly)) {
            const auto age = QFileInfo(preview).lastModified().msecsTo(QDateTime::currentDateTime());
            if (age >= 0 && age < 20000) return preview.read(65537);
        }
    }
    QFile f(QDir::homePath() + "/.config/planux/displays.json");
    if (!f.open(QIODevice::ReadOnly)) return {};
    return f.read(65537);
}

inline QByteArray fingerprint(const QString &path = QStringLiteral("/sys/class/drm"))
{
    QDir sys(path);
    QByteArray state;
    for (const auto &name : sys.entryList({"card[0-9]*-*"}, QDir::Dirs)) {
        QFile status(sys.filePath(name + "/status"));
        if (!status.open(QIODevice::ReadOnly) || status.readLine().trimmed() != "connected") continue;
        state += name.toUtf8() + '\0';
        for (const auto &key : {"/modes", "/edid"}) {
            QFile f(sys.filePath(name + key));
            if (f.open(QIODevice::ReadOnly)) state += f.read(16384).toHex();
            state += '\0';
        }
    }
    return state;
}

struct Debounce {
    QByteArray pending;
    bool sample(const QByteArray &current, const QByteArray &applied) {
        if (current == applied) { pending = {}; return false; }
        if (current == pending && !pending.isNull()) return true;
        pending = current;
        return false;
    }
};

// A connector can change while DRM is being queried. Never retire the
// working group on the basis of a torn snapshot or incomplete inventory.
inline bool stableProbe(const QByteArray &before, const QByteArray &after,
                        const QByteArray &profile, const QByteArray &currentProfile,
                        bool hasHeads)
{
    return before == after && profile == currentProfile && hasHeads == !before.isEmpty();
}

struct ProbeRetry {
    // Resume may precede the panel or the dock. A normal hotplug retains
    // its own shorter budget. Neither path retries indefinitely.
    int nextDelay(bool waking = false) {
        if (resume != waking) {
            reset();
            resume = waking;
        }
        if (waking) {
            static constexpr int delays[] = {80, 160, 320, 640, 1200, 1600, 2000, 2000};
            return failures < std::size(delays) ? delays[failures++] : 0;
        }
        if (failures >= 4) return 0;
        return 150 << failures++;
    }
    // Preserve the last group during a short gap in enumeration, then let
    // the normal no-display state wait for a genuinely disconnected panel.
    int missingPanelDelay() {
        return resume && failures >= 3 ? 0 : nextDelay(true);
    }
    // Coalesce a burst of DRM notifications into one earlier probe. Never
    // postpone an already imminent probe or allow a flood to drain the budget.
    int afterHotplug(int remaining) {
        if (!resume || expedited || remaining <= 80) return 0;
        expedited = true;
        return 80;
    }
    void reset() { failures = 0; resume = expedited = false; }
private:
    unsigned failures = 0;
    bool resume = false;
    bool expedited = false;
};

class FlipRecovery {
public:
    bool allow(bool topologyChanged, bool transient) {
        if (topologyChanged) return true;
        if (!transient || (last.isValid() && last.elapsed() < 5000)) return false;
        last.start();
        return true;
    }
private:
    QElapsedTimer last;
};
struct Pipe {
    uint32_t encoder;
    uint32_t crtc;
    int index;
};
struct Head {
    QString card;
    uint32_t connector = 0;
    bool internal = false;
    bool boot = false;
    bool render = false;
    QVector<Pipe> choices;
    QVector<drmModeModeInfo> modes;
    Pipe pipe{};
    drmModeModeInfo mode{};
    QRect rect;
    QString name;
    QRect scan;
    int rotation = 0;
    double scale = 1;
    QString identity, setup;
    double requestedHz = 0;
    bool vrrCapable = false, vrrRequested = false;
    bool idleRefreshRejected = false; // cleared by a fresh display plan
};

inline QString displayIdentity(const QByteArray &edid, const QString &connector)
{
    if (edid.size() < 128 || !edid.startsWith(QByteArray::fromHex("00ffffffffffff00")))
        return "port-" + connector;
    unsigned checksum = 0;
    for (int i = 0; i < 128; ++i) checksum += uchar(edid[i]);
    if (checksum % 256) return "port-" + connector;
    // Hash the base block only. A dock may change the extension blocks.
    return QString::fromLatin1(QCryptographicHash::hash(edid.left(128), QCryptographicHash::Sha256).toHex());
}

inline void identify(QVector<Head> &heads, bool mirror)
{
    QHash<QString,int> counts;
    for (const auto &head : std::as_const(heads)) ++counts[head.identity];
    QStringList ids;
    for (auto &head : heads) {
        if (counts.value(head.identity) > 1) head.identity += "@" + head.name;
        ids.append(head.identity);
    }
    ids.sort();
    const auto key = QCryptographicHash::hash(ids.join('\n').toUtf8(), QCryptographicHash::Sha256).toHex();
    for (auto &head : heads) head.setup = (mirror ? "mirror-" : "extend-") + QString::fromLatin1(key);
}

inline double modeHz(const drmModeModeInfo &mode)
{
    if (!mode.clock || !mode.htotal || !mode.vtotal) return mode.vrefresh;
    const double hz = mode.clock * 1000.0 / (double(mode.htotal) * mode.vtotal * qMax(1, int(mode.vscan)));
    return qRound64(hz * 1000) / 1000.;
}

inline bool compatible(const drmModeModeInfo &candidate, const drmModeModeInfo &mode)
{
    return candidate.hdisplay == mode.hdisplay && candidate.vdisplay == mode.vdisplay
        && candidate.clock && candidate.htotal > candidate.hdisplay && candidate.vtotal > candidate.vdisplay
        && !(candidate.flags & (DRM_MODE_FLAG_INTERLACE | DRM_MODE_FLAG_DBLSCAN)) && candidate.vrefresh;
}

inline QJsonArray refreshChoices(const Head &head)
{
    QSet<double> rates;
    for (const auto &mode : head.modes)
        if (compatible(mode, head.mode)) rates.insert(modeHz(mode));
    auto values = rates.values();
    std::sort(values.begin(), values.end());
    QJsonArray result;
    for (double hz : values) result.append(hz);
    return result;
}

struct Plan {
    QVector<Head> heads;
    QSize canvas, storage;
    QString renderCard, renderNode;
    bool invalidProfile = false;
};

// A laptop's discrete GPU may have no physical connectors. In that case
// retain the internal panel as the first viewport and use PRIME for scanout.
inline QString chooseRenderer(const QVector<Head> &heads, const QStringList &available,
                              const QString &requested)
{
    if (!requested.isEmpty()) return available.contains(requested) ? requested : QString();
    const Head *best = nullptr;
    for (const auto &head : heads) {
        if (!available.contains(head.card)) continue;
        if (!best || (head.internal != best->internal ? head.internal :
            head.boot != best->boot ? head.boot : head.card < best->card)) best = &head;
    }
    return best ? best->card : available.value(0);
}

// Prefer existing routing, but move a flexible connector when a second one
// needs its only CRTC. Object IDs are local to one DRM card.
inline bool assign(QVector<Head> &heads, const QVector<int> &order, int index, int &budget)
{
    if (index == order.size()) return true;
    Head &head = heads[order[index]];
    for (const Pipe &candidate : std::as_const(head.choices)) {
        if (--budget < 0) return false;
        bool busy = false;
        for (int i = 0; i < index; ++i) {
            const Head &other = heads[order[i]];
            if (other.card == head.card && (candidate.encoder == other.pipe.encoder ||
                candidate.crtc == other.pipe.crtc)) { busy = true; break; }
        }
        if (busy) continue;
        head.pipe = candidate;
        if (assign(heads, order, index + 1, budget)) return true;
    }
    return false;
}

inline bool layout(QVector<Head> &heads, const QString &preferred, bool vulkan, bool mirror,
                   QSize *canvas, QString *error)
{
    auto reject = [error](const char *message) {
        if (error) *error = QString::fromLatin1(message);
        return false;
    };
    if (heads.isEmpty() || heads.size() > 64) return reject("invalid connected output count");
    std::sort(heads.begin(), heads.end(), [&](const Head &a, const Head &b) {
        if ((a.card == preferred) != (b.card == preferred)) return a.card == preferred;
        if (vulkan && a.render != b.render) return a.render;
        if (a.internal != b.internal) return a.internal;
        if (a.boot != b.boot) return a.boot;
        if (a.card != b.card) return a.card < b.card;
        return a.connector < b.connector;
    });
    if ((!preferred.isEmpty() && heads.first().card != preferred) || (vulkan && !heads.first().render))
        return reject("requested GPU lacks a connected output or render node");
    QVector<int> order;
    for (int i = 0; i < heads.size(); ++i) {
        order.append(i);
        if (!PlaosLinuxDrm::selectNativeProgressiveMode(heads[i].modes, &heads[i].mode))
            return reject("no progressive mode on a connected output");
    }
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return heads[a].choices.size() < heads[b].choices.size();
    });
    int budget = 65536;
    if (!assign(heads, order, 0, budget)) return reject("no independent encoder/CRTC assignment");
    if (mirror && heads.size() > 1) {
        // Match dimensions, not timings. Each monitor retains its own refresh.
        auto candidates = heads.first().modes;
        std::stable_sort(candidates.begin(), candidates.end(), [](const auto &a, const auto &b) {
            return qint64(a.hdisplay) * a.vdisplay > qint64(b.hdisplay) * b.vdisplay;
        });
        candidates.prepend(heads.first().mode);
        bool common = false;
        for (const auto &candidate : std::as_const(candidates)) {
            common = true;
            for (auto &head : heads) {
                QVector<drmModeModeInfo> matching;
                for (auto mode : std::as_const(head.modes))
                    if (mode.hdisplay == candidate.hdisplay && mode.vdisplay == candidate.vdisplay)
                        matching.append(mode);
                if (!PlaosLinuxDrm::selectNativeProgressiveMode(matching, &head.mode)) {
                    common = false;
                    break;
                }
            }
            if (common) break;
        }
        if (!common) return reject("no common progressive mirror mode");
    }
    QRect bounds;
    for (auto &head : heads) {
        head.rect = QRect(mirror ? 0 : bounds.width(), 0, head.mode.hdisplay, head.mode.vdisplay);
        bounds |= head.rect;
    }
    // This is the unscaled, provisional arrangement. Check the logical
    // desktop only after loading the user's positions and scale factors.
    for (const auto &head : std::as_const(heads))
        if (head.mode.hdisplay > 16384 || head.mode.vdisplay > 16384)
            return reject("display mode too large");
    *canvas = bounds.size();
    return true;
}

// Keep the logical desktop independent of the physical framebuffer. KMS
// sees one unscaled slice per head, even on planes without rotation support.
inline bool arrange(QVector<Head> &heads, const QByteArray &config, bool mirror,
                    QSize *canvas, QSize *storage, QString *error)
{
    auto reject = [&](const char *message) {
        if (error) *error = QString::fromLatin1(message);
        return false;
    };
    if (heads.isEmpty()) return reject("no displays");
    const auto doc = QJsonDocument::fromJson(config);
    if (config.size() > 65536 || (!config.isEmpty() && (!doc.isObject() || !doc.object()["outputs"].isObject())))
        return reject("expected a JSON object with outputs");
    const auto root = doc.object();
    const auto setups = root["setups"].toObject();
    const auto key = heads.first().setup;
    const bool remembered = !key.isEmpty() && !setups.isEmpty();
    bool current = key == root["activeSetup"].toString();
    for (const auto &head : std::as_const(heads))
        current &= root["outputIds"].toObject().value(head.name).toString() == head.identity;
    // The latest connector map stays editable by hand. Older combinations
    // match by identity so moving a monitor to another port keeps its layout.
    const bool byIdentity = remembered && !current;
    const auto profiles = byIdentity ? setups.value(key).toObject() : root["outputs"].toObject();
    QVector<Head> next = heads;
    QRect bounds;
    QVector<int> automatic;
    int primary = -1;
    for (int i = 0; i < next.size(); ++i) {
        auto &head = next[i];
        const auto value = profiles.value(byIdentity ? head.identity : head.name);
        if (!value.isUndefined() && !value.isObject()) return reject("invalid output profile");
        const auto profile = value.toObject();
        if (profile.contains("vrr") && !profile["vrr"].isBool()) return reject("vrr must be a boolean");
        head.vrrRequested = profile["vrr"].toBool();
        const double requested = profile.contains("refreshHz") ? profile["refreshHz"].toDouble(-1) : 0;
        if (requested < 0 || requested > 2000) return reject("invalid refresh rate");
        head.requestedHz = 0;
        double best = 0.5;
        for (const auto &mode : std::as_const(head.modes)) {
            if (!compatible(mode, head.mode)) continue;
            if (!requested && modeHz(mode) > modeHz(head.mode)) head.mode = mode;
            const auto delta = qAbs(modeHz(mode) - requested);
            if (requested > 0 && delta < best) {
                best = delta;
                head.mode = mode;
                head.requestedHz = modeHz(mode);
            }
        }
        if (profile.contains("primary") && !profile["primary"].isBool())
            return reject("primary must be a boolean");
        head.scale = profile.contains("scale") ? profile["scale"].toDouble(-1) : 1;
        head.rotation = profile.contains("rotation") ? profile["rotation"].toInt(-1) : 0;
        if (head.scale < 0.5 || head.scale > 4 || head.rotation < 0 ||
            head.rotation > 270 || head.rotation % 90) return reject("invalid scale or rotation");
        if (profile.value("primary").toBool()) {
            if (primary >= 0) return reject("multiple primary displays");
            primary = i;
        }
        QSize size(head.mode.hdisplay, head.mode.vdisplay);
        if (head.rotation % 180) size.transpose();
        size = size / head.scale;
        if (size.width() < 320 || size.height() < 320) return reject("logical display too small");
        head.rect = QRect(QPoint(), size);
        if (mirror) continue;
        if (!profile.contains("x") && !profile.contains("y")) {
            automatic.append(i);
            continue;
        }
        int x = profile["x"].toInt(65536), y = profile["y"].toInt(65536);
        if (x < -32768 || x > 32768 || y < -32768 || y > 32768)
            return reject("expected integer x and y");
        head.rect.moveTo(x, y);
        for (int j = 0; j < i; ++j)
            if (!automatic.contains(j) && head.rect.intersects(next[j].rect))
                return reject("overlapping displays");
        bounds |= head.rect;
    }
    if (primary > 0 && mirror) next.move(primary, 0);
    if (mirror) {
        bounds = next.first().rect;
        for (auto &head : next) head.rect = bounds;
    } else {
        for (int i : std::as_const(automatic)) {
            next[i].rect.moveTo(bounds.isEmpty() ? 0 : bounds.right()+1, bounds.top());
            bounds |= next[i].rect;
        }
        if (primary > 0) next.move(primary, 0);
    }
    QRect packed;
    for (auto &head : next) {
        head.rect.translate(-bounds.topLeft());
        // Identical mirror views can share their scanout pixels.
        head.scan = QRect(mirror && head.rotation == next.first().rotation ? 0 : packed.width(),
                          0, head.mode.hdisplay, head.mode.vdisplay);
        packed |= head.scan;
    }
    if (bounds.width() > 16384 || bounds.height() > 16384)
        return reject("logical canvas exceeds 16384");
    *canvas = bounds.size();
    *storage = packed.size();
    heads = next;
    return true;
}

inline QImage raster(const QImage &canvas, const Head &head)
{
    QImage image = canvas.copy(head.rect);
    if (head.rotation) image = image.transformed(QTransform().rotate(head.rotation));
    if (head.scan.isValid() && image.size() != head.scan.size())
        image = image.scaled(head.scan.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return image;
}

inline QPointF clamp(QPointF point, const QVector<QRect> &outputs)
{
    QPointF nearest = point;
    double best = 1e30;
    bool column = false;
    for (const auto &rect : outputs) {
        if (!rect.isValid()) continue;
        const QPointF p(std::clamp(point.x(), double(rect.left()), double(rect.right())),
                        std::clamp(point.y(), double(rect.top()), double(rect.bottom())));
        const auto delta = point - p;
        const double distance = QPointF::dotProduct(delta, delta);
        const bool aligned = point.x() >= rect.left() && point.x() < rect.right() + 1;
        if ((aligned && !column) || (aligned == column && distance < best)) {
            column = aligned;
            best = distance;
            nearest = p;
        }
    }
    return nearest;
}
} // namespace PlanuxDisplay
