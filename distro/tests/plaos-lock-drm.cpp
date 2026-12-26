#include "fake_drm_card.h"
#include "lock_crtc.h"
#include <cassert>

static bool verifyLock(int fd, unsigned output, unsigned crtc, unsigned fb)
{
    return LockCrtc::verify(fd, {{output, crtc, fb}});
}

int main()
{
    // A restore retry can wait only behind a freshly verified, card-wide
    // blank. A successful atomic commit alone is insufficient.
    reset();
    assert(DrmScanout::disableAll(cardFd));
    assert(card.propertyReadsAfterCommit && !card.objects.at(21).properties.at(active));
    assert(!card.objects.at(34).properties.at(fbId));
    assert(!verifyLock(cardFd, 11, 21, 51));
    reset();
    card.staleReadback = true;
    assert(!DrmScanout::disableAll(cardFd));
    reset();
    card.loseMasterOnCommit = true;
    assert(!DrmScanout::disableAll(cardFd));
    reset();
    card.failCommit = true;
    assert(!DrmScanout::disableAll(cardFd));
    reset();
    assert(!verifyLock(cardFd, 11, 21, 51));
    assert(DrmScanout::disableAll(cardFd));
    assert(!verifyLock(cardFd, 11, 21, 51));
    card.objects.at(11).properties[crtcId] = 21;
    card.objects.at(21).properties = {{active, 1}, {modeId, 40}};
    card.objects.at(31).properties = {{crtcId, 21}, {fbId, 51}};
    assert(verifyLock(cardFd, 11, 21, 51));
    const std::vector<LockCrtc::LockPlane> pair{{11,21,51}, {13,22,52}};
    assert(!LockCrtc::verify(cardFd, pair));
    card.objects.at(13).properties[crtcId] = 22;
    card.objects.at(22).properties = {{active, 1}, {modeId, 41}};
    card.objects.at(32).properties = {{crtcId, 22}, {fbId, 52}};
    assert(LockCrtc::verify(cardFd, pair));
    const LockCrtc::Outputs screens{{cardFd, {21, 22}}};
    card.updates.clear();
    assert(LockCrtc::setPower(screens, false, LockCrtc::commit));
    assert(!card.objects.at(21).properties.at(active) && !card.objects.at(22).properties.at(active));
    assert(card.objects.at(31).properties.at(fbId) == 51 && card.objects.at(32).properties.at(fbId) == 52);
    card.updates.clear();
    assert(LockCrtc::setPower(screens, true, LockCrtc::commit));
    assert(LockCrtc::verify(cardFd, pair));
    assert(!verifyLock(cardFd, 11, 21, 51));
    card.objects.at(32).properties[fbId] = 53;
    assert(!LockCrtc::verify(cardFd, pair));
    card.objects.at(13).properties[crtcId] = 0;
    card.objects.at(22).properties = {{active, 0}, {modeId, 0}};
    card.objects.at(32).properties = {{crtcId, 0}, {fbId, 0}};
    assert(!verifyLock(cardFd, 11, 21, 52));
    card.objects.at(34).properties = {{crtcId, 21}, {fbId, 55}};
    assert(!verifyLock(cardFd, 11, 21, 51));
    card.objects.at(34).properties = {{crtcId, 0}, {fbId, 0}};
    card.objects.at(12).properties[crtcId] = 21;
    assert(!verifyLock(cardFd, 11, 21, 51));
    card.objects.at(12).properties[crtcId] = 0;
    card.hasActiveLessee = true;
    assert(!verifyLock(cardFd, 11, 21, 51));
    card.hasActiveLessee = false;
    card.master = false;
    assert(!verifyLock(cardFd, 11, 21, 51));
}
