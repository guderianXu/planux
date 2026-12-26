#include "platform_integration.h"
#include "platform_screen.h"
#include "idle_refresh.h"
#include "vulkan_output_platform.h"
#include <qpa/qwindowsysteminterface.h>
#include <QGuiApplication>
#include <QScreen>
#include <QScopedValueRollback>
#include <QTimer>
#include <QWindow>
#include <libudev.h>

void PlaosLinuxIntegration::publishDisplays()
{
    const auto rects = m_output->viewports();
    m_input->setViewports(rects);
    QVariantList displays;
    for (const auto &rect : rects) displays.append(rect);
    qApp->setProperty("planuxDisplays", displays);
    qApp->setProperty("planuxScanouts", m_output->scanoutMap());
    const auto outputs = m_output->outputStatus().toVariantList();
    qreal density = 1;
    for (const auto &entry : outputs)
        density = qMax(density, entry.toMap().value("scale").toDouble());
    qApp->setProperty("planuxDensity", density);
    qApp->setProperty("planuxOutputs", outputs);
    if (m_initializing) return;
    const auto area = m_output->geometry();
    if (auto *screen = m_screen->screen()) {
        QWindowSystemInterface::handleScreenGeometryChange(screen, area, area);
        QWindowSystemInterface::handleScreenRefreshRateChange(screen, m_output->pacingRate());
    }
    if (m_displayWindow) {
        m_displayWindow->resize(area.size());
        m_displayWindow->setProperty("planuxDisplays", displays);
        m_displayWindow->setProperty("planuxOutputs", outputs);
    }
}

void PlaosLinuxIntegration::queueResume()
{
    if (m_resumeQueued || m_failed || !m_callbackContext) return;
    m_resumeQueued = true;
    QTimer::singleShot(0, m_callbackContext.data(), [this] {
        m_resumeQueued = false;
        tryResumeDevices();
    });
}

bool PlaosLinuxIntegration::recoverFlip(bool transient)
{
    if (!m_lock || m_reloading || m_failed || m_output->paused() ||
        m_output->scanoutSealed() || m_lock->locked() || !m_logind->allDevicesAvailable())
        return false;
    if (!m_flipRecovery.allow(PlanuxDisplay::fingerprint() != m_displayState, transient))
        return false;
    // Replacing the pool invalidates the rejected token. Never replay a
    // partially submitted multi-head flip or count it as presented.
    if (reloadDisplays(false)) return true;
    if (m_failed || !m_probeTimer->isActive()) return false;
    // A failed flip cannot remain pending while a dock settles. Quiesce
    // the allocator before returning to the rejected queue callback.
    m_wakePending = true;
    m_lock->changingDisplays();
    m_output->beginChange();
    if (auto *gpu = dynamic_cast<PlaosLinuxVulkanNativeInterface *>(m_nativeInterface.data()))
        gpu->notifyPaused(false);
    if (!m_input->paused()) m_input->pause();
    qApp->setProperty("plaosNativeSessionActive", false);
    return !m_failed;
}

void PlaosLinuxIntegration::watchDisplays()
{
    m_displayState = PlanuxDisplay::fingerprint();
    m_displayProfile = PlanuxDisplay::readProfile();
    auto *context = m_callbackContext.data();
    m_probeTimer = new QTimer(context);
    m_probeTimer->setSingleShot(true);
    QObject::connect(m_probeTimer, &QTimer::timeout, context, [this] {
        if (m_failed || !m_logind->allDevicesAvailable() || m_output->scanoutSealed()) return;
        if (m_wakePending || m_output->paused()) queueResume();
        else reloadDisplays(false);
    });
    // Input arrives on the platform thread before Qt dispatch. Do not do
    // a blocking KMS operation inside libinput, or poll once per mouse move.
    if (qEnvironmentVariable("PLANUX_IDLE_REFRESH") != "0") {
        auto *rate = new QTimer(context);
        rate->setSingleShot(true);
        rate->setTimerType(Qt::PreciseTimer);
        auto last = std::make_shared<QElapsedTimer>();
        last->start();
        QObject::connect(m_input.data(), &InputBackend::userActivity, context, [last, rate] {
            const bool wake = last->elapsed() >= PlanuxDisplay::idleDelayMs;
            last->restart();
            if (wake || !rate->isActive()) {
                qApp->setProperty("planuxBatchIdleFrames", false);
                rate->start(0);
            }
        });
        QObject::connect(rate, &QTimer::timeout, context, [this, last, rate, retries=0]() mutable {
            if (m_failed || m_destroying || !m_output || !m_input) return;
            if (m_initializing || m_reloading || m_wakePending || m_waitingDisplays ||
                m_output->paused() || m_output->scanoutSealed() || m_lock->locked() ||
                !m_logind->allDevicesAvailable() || m_probeTimer->isActive()) {
                qApp->setProperty("planuxBatchIdleFrames", false);
                rate->start(1000);
                return;
            }
            const auto elapsed = last->elapsed();
            const bool idle = elapsed >= PlanuxDisplay::idleDelayMs;
            using Result = DrmOutput::RateResult;
            const auto result = m_output->adaptRefresh(idle);
            if (result == Result::Busy) {
                // Prefer the next vblank to interrupting an in-flight page flip.
                rate->start(++retries <= 8 ? 18 : 1000);
                return;
            }
            retries = 0;
            if (result == Result::Rejected) {
                qWarning() << "Planux: refresh change rejected, keeping" << m_output->refreshRate();
                qApp->setProperty("planuxBatchIdleFrames", false);
                return;
            }
            if (result == Result::Changed) {
                const auto outputs = m_output->outputStatus().toVariantList();
                qApp->setProperty("planuxOutputs", outputs);
                if (m_displayWindow) m_displayWindow->setProperty("planuxOutputs", outputs);
                if (auto *screen = m_screen->screen())
                    QWindowSystemInterface::handleScreenRefreshRateChange(screen, m_output->pacingRate());
                writeState(m_lastState);
            }
            qApp->setProperty("planuxBatchIdleFrames", idle && result != Result::Inactive);
            if (!idle) rate->start(int(PlanuxDisplay::idleDelayMs - elapsed));
        });
        rate->start(PlanuxDisplay::idleDelayMs);
    }
    auto *settle = new QTimer(context);
    settle->setInterval(240);
    QObject::connect(settle, &QTimer::timeout, context, [this, settle, debounce = PlanuxDisplay::Debounce{}]() mutable {
        if (m_initializing || m_failed || !m_output || m_output->scanoutSealed()) {
            settle->stop();
            return;
        }
        if (m_reloading || m_probeTimer->isActive() || m_wakePending ||
            !m_logind->allDevicesAvailable() || (m_output->paused() && !m_waitingDisplays)) {
            settle->stop();
            debounce.pending = {};
            return;
        }
        const auto current = PlanuxDisplay::fingerprint() + '\n' + PlanuxDisplay::readProfile();
        const auto applied = m_displayState + '\n' + m_displayProfile;
        if (current == applied) { settle->stop(); debounce.pending = {}; return; }
        if (!debounce.sample(current, applied)) return;
        settle->stop();
        debounce.pending = {};
        reloadDisplays(false);
    });
    // A dock can emit a succession of MST removals, changes and additions.
    // Re-probe only after a stable pair of readings, never inside a udev callback.
    auto *udev = udev_new();
    auto *monitor = udev ? udev_monitor_new_from_netlink(udev, "udev") : nullptr;
    if (udev) udev_unref(udev);
    if (monitor) {
        if (udev_monitor_filter_add_match_subsystem_devtype(monitor, "drm", nullptr) >= 0 &&
            udev_monitor_enable_receiving(monitor) >= 0) {
            auto *events = new QSocketNotifier(udev_monitor_get_fd(monitor), QSocketNotifier::Read, context);
            QObject::connect(events, &QSocketNotifier::activated, context, [this, monitor, settle] {
                while (auto *device = udev_monitor_receive_device(monitor)) udev_device_unref(device);
                if (m_probeTimer->isActive()) {
                    if (const int delay = m_probeRetry.afterHotplug(m_probeTimer->remainingTime())) {
                        m_probeTimer->start(delay);
                        return;
                    }
                }
                settle->start();
            });
            QObject::connect(events, &QObject::destroyed, [monitor] { udev_monitor_unref(monitor); });
        } else udev_monitor_unref(monitor);
    }
    // Also handle atomic config-file replacement, missed notifications and
    // drivers that only update connector state via polling.
    auto *poll = new QTimer(context);
    QObject::connect(poll, &QTimer::timeout, context, [this, settle, ticks=0]() mutable {
        if (m_failed || m_reloading || settle->isActive() || m_probeTimer->isActive() ||
            m_wakePending || !m_logind->allDevicesAvailable() || m_output->scanoutSealed()) return;
        if (m_displayProfile != PlanuxDisplay::readProfile() ||
            ((++ticks % 5 == 0 || m_waitingDisplays) && m_displayState != PlanuxDisplay::fingerprint()))
            settle->start();
    });
    poll->start(1000);
}

bool PlaosLinuxIntegration::reloadDisplays(bool waking)
{
    if (m_reloading || !m_output || m_output->scanoutSealed() || m_failed) return false;
    QScopedValueRollback<bool> busy(m_reloading, true);
    const auto state = PlanuxDisplay::fingerprint();
    const auto profile = PlanuxDisplay::readProfile();
    QString error;
    const auto retry = [&](bool needsRestore) {
        const int delay = m_probeRetry.nextDelay(needsRestore);
        if (delay) {
            m_probeTimer->start(delay);
        } else {
            m_probeRetry.reset();
            if (needsRestore || m_lock->locked()) failSession(error);
        }
        return false;
    };
    PlanuxDisplay::Plan plan;
    const bool planned = m_output->planGroup({}, profile, &plan, &error);
    if (!m_logind->allDevicesAvailable() || m_output->scanoutSealed() || m_failed) return false;
    if (!planned || !PlanuxDisplay::stableProbe(state, PlanuxDisplay::fingerprint(),
            profile, PlanuxDisplay::readProfile(), !plan.heads.isEmpty())) {
        if (planned) error = QStringLiteral("DRM topology or profile changed during probe");
        qWarning() << "Cannot plan DRM outputs:" << error;
        return retry(waking);
    }
    if (waking && plan.heads.isEmpty() && !m_displayState.isEmpty()) {
        if (const int delay = m_probeRetry.missingPanelDelay()) {
            m_probeTimer->start(delay);
            return false;
        }
    }
    m_probeTimer->stop();
    if (!waking && plan.invalidProfile && state == m_displayState) {
        // A partial or malformed edit should not interrupt an active session.
        m_probeRetry.reset();
        m_displayProfile = profile;
        return false;
    }
    m_lock->changingDisplays();
    m_output->beginChange();
    auto *gpu = dynamic_cast<PlaosLinuxVulkanNativeInterface *>(m_nativeInterface.data());
    if (gpu) gpu->notifyPaused(false);
    if (m_failed) return false;
    if (!m_output->blankForChange()) {
        failSession(QStringLiteral("could not retire previous DRM routes"));
        return false;
    }
    m_output->retireGroup();
    m_displayState = state;
    m_displayProfile = profile;
    m_wakePending = false;
    m_waitingDisplays = plan.heads.isEmpty();
    if (m_waitingDisplays) {
        m_probeRetry.reset();
        if (!m_input->paused()) m_input->pause();
        qApp->setProperty("plaosNativeSessionActive", false);
        qApp->setProperty("planuxOutputs", QVariantList());
        qApp->setProperty("planuxScanouts", QVariantList());
        if (m_displayWindow) m_displayWindow->setProperty("planuxOutputs", QVariantList());
        writeState(QStringLiteral("waiting-for-display"));
        return true;
    }
    const bool installed = m_output->installGroup(plan, &error);
    if (m_failed || m_output->scanoutSealed() || !m_logind->allDevicesAvailable()) return false;
    if (!installed || !PlanuxDisplay::stableProbe(state, PlanuxDisplay::fingerprint(),
            profile, PlanuxDisplay::readProfile(), true)) {
        // A connector may disappear between the probe and the last modeset.
        // Quiesce every partially installed head before another attempt.
        if (installed) error = QStringLiteral("DRM topology or profile changed during modeset");
        m_output->beginChange();
        if (!m_output->blankForChange()) {
            failSession(QStringLiteral("could not retire partially installed DRM routes"));
            return false;
        }
        m_output->retireGroup();
        if (!m_input->paused()) m_input->pause();
        qApp->setProperty("plaosNativeSessionActive", false);
        m_wakePending = true;
        qWarning() << "Cannot install DRM outputs:" << error;
        return retry(true);
    }
    m_probeRetry.reset();
    publishDisplays();
    if (waking || m_input->paused()) {
        queueResume();
        return true;
    }
    m_lock->seatRestored();
    if (m_failed) return false;
    if (!m_lock->locked()) {
        m_screen->invalidateOutputState();
        if (gpu) gpu->notifyResumed();
    }
    writeState(QStringLiteral("displays-changed"));
    return true;
}
