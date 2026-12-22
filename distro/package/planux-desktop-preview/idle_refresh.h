#pragma once
#include "display_layout.h"

namespace PlanuxDisplay {
constexpr int idleDelayMs = 30000;

// Keep the user's normal timing as the restore target. Never synthesize a
// mode or change an explicit display preference, topology, rotation or VRR.
inline const drmModeModeInfo *idleTiming(const Head &head, int outputs, bool vrr)
{
    if (head.idleRefreshRejected || outputs != 1 || !head.internal || !head.name.contains("-eDP-") ||
        head.requestedHz > 0 || head.vrrRequested || vrr ||
        qAbs(modeHz(head.mode) - 144.) > .75) return nullptr;
    for (const auto &mode : head.modes)
        if (compatible(mode, head.mode) && qAbs(modeHz(mode)-60.) < .5)
            return &mode;
    return nullptr;
}

template <class Commit>
bool applyTiming(Commit commit)
{
    // Never authorize a disruptive modeset for an idle transition. A driver
    // may reject the real commit even if the earlier test succeeded.
    return commit(DRM_MODE_ATOMIC_TEST_ONLY) && commit(0u);
}
}
