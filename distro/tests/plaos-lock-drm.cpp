// Include the pinned Plaos DRM simulator, extracted by plaos-lock.sh.
#include "fake-card.h"
#include <cassert>

int main()
{
    reset();
    assert(!DrmScanout::verifyLock(cardFd, 11, 21, 51));
    assert(DrmScanout::disableAll(cardFd));
    assert(!DrmScanout::verifyLock(cardFd, 11, 21, 51));
    card.objects.at(11).properties[crtcId] = 21;
    card.objects.at(21).properties = {{active, 1}, {modeId, 40}};
    card.objects.at(31).properties = {{crtcId, 21}, {fbId, 51}};
    assert(DrmScanout::verifyLock(cardFd, 11, 21, 51));
    const std::vector<DrmScanout::LockPlane> pair{{11,21,51}, {13,22,52}};
    assert(!DrmScanout::verifyLocks(cardFd, pair));
    card.objects.at(13).properties[crtcId] = 22;
    card.objects.at(22).properties = {{active, 1}, {modeId, 41}};
    card.objects.at(32).properties = {{crtcId, 22}, {fbId, 52}};
    assert(DrmScanout::verifyLocks(cardFd, pair));
    assert(!DrmScanout::verifyLock(cardFd, 11, 21, 51));
    card.objects.at(32).properties[fbId] = 53;
    assert(!DrmScanout::verifyLocks(cardFd, pair));
    card.objects.at(13).properties[crtcId] = 0;
    card.objects.at(22).properties = {{active, 0}, {modeId, 0}};
    card.objects.at(32).properties = {{crtcId, 0}, {fbId, 0}};
    assert(!DrmScanout::verifyLock(cardFd, 11, 21, 52));
    card.objects.at(34).properties = {{crtcId, 21}, {fbId, 55}};
    assert(!DrmScanout::verifyLock(cardFd, 11, 21, 51));
    card.objects.at(34).properties = {{crtcId, 0}, {fbId, 0}};
    card.objects.at(12).properties[crtcId] = 21;
    assert(!DrmScanout::verifyLock(cardFd, 11, 21, 51));
    card.objects.at(12).properties[crtcId] = 0;
    card.hasActiveLessee = true;
    assert(!DrmScanout::verifyLock(cardFd, 11, 21, 51));
    card.hasActiveLessee = false;
    card.master = false;
    assert(!DrmScanout::verifyLock(cardFd, 11, 21, 51));
}
