#include "drm_output.h"
#include "drm_scanout_blackout.h"

#include <QPainter>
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
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(frame.width() / 2., frame.height() / 2.);
    painter.rotate(m_route.rotation);
    painter.scale(m_route.scale, m_route.scale);
    const int width = qMin((m_route.rect.isValid() ? m_route.rect.width() : frame.width()) - 32, 320);
    const QRect field(-width / 2, -14, width, 46);
    const QColor background(20, 26, 41);
    if (verify) {
        painter.save();
        painter.resetTransform();
        painter.fillRect(frame.rect(), background);
        painter.restore();
        painter.setPen(Qt::white);
        QFont title(QStringLiteral("Inter"));
        title.setPixelSize(28);
        title.setBold(true);
        painter.setFont(title);
        const auto *account = getpwuid(getuid());
        const auto name = account ? QString::fromLocal8Bit(account->pw_name) : QString();
        painter.drawText(QRect(-width / 2, -86, width, 52), Qt::AlignCenter,
                         painter.fontMetrics().elidedText(name, Qt::ElideRight, width));
    }
    painter.fillRect(QRect(-width / 2 - 2, -16, width + 4, 115), background);
    painter.setPen(QColor(111, 131, 163));
    painter.setBrush(QColor(43, 54, 75));
    painter.drawRoundedRect(field, 12, 12);
    QFont body(QStringLiteral("Inter"));
    body.setPixelSize(16);
    painter.setFont(body);
    painter.setPen(Qt::white);
    painter.drawText(field, Qt::AlignCenter,
                     dots ? QString(qMin(dots, 18), QChar(0x2022)) : QStringLiteral("输入密码"));
    painter.setPen(QColor(198, 209, 231));
    painter.drawText(field.translated(0, 50), Qt::AlignCenter,
                     message.isEmpty() ? QStringLiteral("按回车键解锁") : message);
    painter.end();
    if (!verify) {
        drmModeDirtyFB(m_device.fd, m_fb[0], nullptr, 0);
        return true;
    }
    // The group verifies the complete card after all blocking modesets.
    return hasCurrentDevice() && generation == openFileGeneration() && setMode(nullptr)
        && hasCurrentDevice() && generation == openFileGeneration();
}
