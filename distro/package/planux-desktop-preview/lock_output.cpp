#include "drm_output.h"
#include "drm_scanout_blackout.h"

#include "lock_visual.h"
#include <cstring>
#include <pwd.h>
#include <unistd.h>

// Paint into a QPA-owned dumb buffer. The desktop scene, shell and GPU
// clients cannot supply either the lock image or the presentation receipt.
bool DrmOutput::paintLock(int dots, const QString &message, bool verify)
{
    const auto heads = group();
    if (!verify) {
        for (auto *head : heads)
            if (!head->paintLocalLock(dots, message, false)) return false;
        return true;
    }
    disableHardwareCursor();
    m_imageDirty = false;
    m_queuedFrame = {};
    QString error;
    if (!completePendingFlip(&error)) return false;
    QHash<QString, int> cards;
    QHash<QString, std::vector<DrmScanout::LockPlane>> expected;
    for (auto *head : heads) {
        if (!head->hasCurrentDevice() || !head->m_planuxLocked) return false;
        cards.insert(head->m_devicePath, head->deviceFd());
        expected[head->m_devicePath].push_back({uint32_t(head->m_connector),
                                               uint32_t(head->m_crtc), head->m_fb[0]});
    }
    // Quiesce every card before enabling any lock plane. One card can
    // drive several heads, and their object IDs may repeat on another GPU.
    bool isolated = true;
    for (int fd : std::as_const(cards))
        isolated &= DrmScanout::disableAll(fd, &error);
    if (!isolated) return false;
    for (auto *head : heads)
        if (!head->paintLocalLock(dots, message, true)) return false;
    for (auto it = cards.cbegin(); it != cards.cend(); ++it)
        if (!DrmScanout::verifyLocks(it.value(), expected.value(it.key()))) return false;
    for (auto *head : heads)
        if (!head->hasCurrentDevice()) return false;
    return true;
}

bool DrmOutput::paintLocalLock(int dots, const QString &message, bool verify)
{
    if (!m_planuxLocked || m_scanoutSealed || m_paused || !m_modeSet || !hasCurrentDevice())
        return false;
    const auto generation = openFileGeneration();
    if (verify) {
        m_damageJournal.reset();
        for (int i = 0; i < 2; ++i) {
            if (!m_map[i] || !m_fb[i]) return false;
            memset(m_map[i], 0, m_size[i]);
            m_bufferShadow[i] = {};
        }
    }
    QImage frame(static_cast<uchar *>(m_map[0]), m_mode.hdisplay, m_mode.vdisplay,
                 m_pitch[0], QImage::Format_RGB32);
    if (frame.isNull()) return false;
    QPainter painter(&frame);
    if (!painter.isActive()) return false;
    // Decode only the packaged asset, never a desktop-supplied file or frame.
    static const QImage moon(QStringLiteral("/usr/share/planux/wallpapers/tide-moon.png"), "PNG");
    QString name;
    if (verify) {
        const auto *account = getpwuid(getuid());
        if (account) name = QString::fromLocal8Bit(account->pw_name);
    }
    PlanuxLock::paint(painter, frame.rect(), m_route.rotation, m_route.scale, moon,
                      name, dots, message, verify);
    painter.end();
    if (!verify) {
        drmModeDirtyFB(m_device.fd, m_fb[0], nullptr, 0);
        return true;
    }
    // The group verifies the complete card after all blocking modesets.
    return hasCurrentDevice() && generation == openFileGeneration() && setMode(nullptr)
        && hasCurrentDevice() && generation == openFileGeneration();
}
