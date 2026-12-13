#pragma once
#include "../rendering/frame_deadline.h"
#include <QRect>
#include <QString>
#include <QVariant>
#include <vector>

// GUI thread only. A busy primary scene, a recording worker and a pending
// KMS flip each exclude only the head that owns that work.
class OutputSchedule {
public:
    struct Head {
        QString name;
        QRect logical;
        QSize pixels;
        int rotation = 0;
        FrameDeadline deadline;
        bool dirty = true, blocked = false, captured = false, vrr = false;
        quint64 renderingToken = 0, token = 0, generation = 0, submitted = 0, presented = 0;
        quint64 directQueued = 0, directPresented = 0, directRejected = 0;
        bool directPending = false, directActive = false;
        quint64 overlayQueued = 0, overlayPresented = 0, overlayRejected = 0, overlayBlocked = 0;
        bool overlayPending = false, overlayActive = false;
        quint64 nv12Presented = 0, p010Presented = 0;
        quint64 modifiedVideoPresented = 0;
        bool pendingModified = false;
        int pendingVideoBits = 0;
        unsigned queueIndex = 0;
        quint64 guiSyncs = 0, guiLastNs = 0, guiMaxNs = 0;
        int localWindows = 0;
        quint64 bindingUpdates = 0, coalescedChanges = 0;
        void observeGui(quint64 ns) {
            ++guiSyncs;
            guiLastNs = ns;
            guiMaxNs = qMax(guiMaxNs,ns);
        }
        qint64 latch = 0, submitNs = 0, inputNs = 0, lastKmsNs = 0;
        QSize upright() const { return rotation % 180 ? pixels.transposed() : pixels; }
    };
    std::vector<Head> heads;
    int cursor = 0;
    bool empty() const { return heads.empty(); }

    bool canScanOut(int index) const {
        const auto &h = heads[index];
        if (h.rotation || h.logical.isEmpty() || h.logical.size() != h.pixels) return false;
        for (const auto &other : heads)
            if (&other != &h && h.logical.intersects(other.logical)) return false;
        return true;
    }

    void configure(const QVariantList &outputs) {
        heads.clear();
        cursor = 0;
        for (const auto &value : outputs) {
            const auto item = value.toMap();
            Head h;
            h.name = item["name"].toString();
            h.logical = QRect(item["x"].toInt(), item["y"].toInt(), item["width"].toInt(), item["height"].toInt());
            h.pixels = QSize(item["pixelWidth"].toInt(), item["pixelHeight"].toInt());
            h.rotation = item["rotation"].toInt();
            h.vrr = item["vrrEnabled"].toBool();
            h.deadline.setRefreshMilliHz(qRound(item["refreshHz"].toDouble() * 1000));
            heads.push_back(h);
        }
    }
    void invalidate(const QRect &damage = {}) {
        for (auto &h : heads)
            if (damage.isEmpty() || damage.intersects(h.logical)) h.dirty = true;
    }
    void available() { for (auto &h : heads) h.blocked = false; }
    int next(qint64 now, bool pace, qint64 *delay = nullptr, bool primaryBusy = false) const {
        int chosen = -1;
        qint64 minimum = 0;
        for (int n = 0, count = int(heads.size()); n < count; ++n) {
            const int i = (cursor+n) % count;
            if (i == 0 && primaryBusy) continue;
            const auto &h = heads[i];
            if (!h.dirty || h.renderingToken || h.token || h.blocked) continue;
            // Variable refresh has no fixed next vblank to predict.
            const auto wait = pace && !h.vrr ? h.deadline.delayNs(now) : 0;
            if (chosen < 0 || wait < minimum) { minimum = wait; chosen = i; }
        }
        if (delay) *delay = minimum;
        return chosen;
    }
    void begin(int index) {
        heads[index].dirty = false;
        cursor = (index+1) % int(heads.size());
    }
    int complete(quint64 token, quint64 generation) {
        if (!token || !generation) return -1;
        for (int i = 0; i < int(heads.size()); ++i) {
            auto &h = heads[i];
            if (h.token == token && h.generation == generation) {
                h.token = h.generation = 0;
                h.directActive = h.directPending;
                h.directPending = false;
                if (h.directActive) ++h.directPresented;
                h.overlayActive = h.overlayPending;
                h.overlayPending = false;
                if (h.overlayActive) ++h.overlayPresented;
                if (h.overlayActive && h.pendingVideoBits == 8) ++h.nv12Presented;
                if (h.overlayActive && h.pendingVideoBits == 10) ++h.p010Presented;
                if (h.overlayActive && h.pendingModified) ++h.modifiedVideoPresented;
                h.pendingModified = false;
                h.pendingVideoBits = 0;
                ++h.presented;
                return i;
            }
        }
        return -1;
    }
};
