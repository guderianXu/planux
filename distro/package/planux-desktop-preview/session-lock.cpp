#include "qwayland-ext-session-lock-v1.h"

#include <QDeadlineTimer>
#include <QGuiApplication>
#include <QSize>
#include <QtWaylandClient/private/qwaylanddisplay_p.h>
#include <QtWaylandClient/private/qwaylandscreen_p.h>
#include <QtWaylandClient/private/qwaylandshellintegration_p.h>
#include <QtWaylandClient/private/qwaylandshellintegrationplugin_p.h>
#include <QtWaylandClient/private/qwaylandshellsurface_p.h>
#include <QtWaylandClient/private/qwaylandwindow_p.h>

#include <cstdlib>
#include <cstring>
#include <pwd.h>
#include "../lock-pam.h"
#include <unistd.h>

namespace {

class LockSurface final : public QtWaylandClient::QWaylandShellSurface,
                          public QtWayland::ext_session_lock_surface_v1
{
public:
    LockSurface(QtWaylandClient::QWaylandWindow *window, struct ::ext_session_lock_surface_v1 *surface)
        : QWaylandShellSurface(window), ext_session_lock_surface_v1(surface)
    {
    }

    ~LockSurface() override { destroy(); }

    bool commitSurfaceRole() const override { return false; }
    bool isExposed() const override { return configured; }

    void applyConfigure() override
    {
        ack_configure(serial);
        resizeFromApplyConfigure(size);
        configured = true;
        window()->updateExposure();
    }

private:
    void ext_session_lock_surface_v1_configure(uint32_t value, uint32_t width, uint32_t height) override
    {
        serial = value;
        size = QSize(int(width), int(height));
        if (configured)
            window()->applyConfigureWhenPossible();
        else
            applyConfigure();
    }

    QSize size;
    uint32_t serial = 0;
    bool configured = false;
};

class SessionLock final
    : public QtWaylandClient::QWaylandShellIntegrationTemplate<SessionLock>,
      public QtWayland::ext_session_lock_manager_v1,
      private QtWayland::ext_session_lock_v1
{
    Q_OBJECT
public:
    SessionLock() : QWaylandShellIntegrationTemplate(1) {}
    using QtWayland::ext_session_lock_manager_v1::init;
    using QtWayland::ext_session_lock_manager_v1::interface;

    bool initialize(QtWaylandClient::QWaylandDisplay *connection) override
    {
        const auto *entry = getpwuid(getuid());
        if (!entry || getuid() == 0 || !QWaylandShellIntegrationTemplate::initialize(connection))
            return false;
        account = entry->pw_name;
        display = connection;
        ext_session_lock_v1::init(lock());
        qApp->setProperty("planuxSessionLock", QVariant::fromValue(static_cast<QObject *>(this)));
        return true;
    }

    QtWaylandClient::QWaylandShellSurface *createShellSurface(QtWaylandClient::QWaylandWindow *window) override
    {
        auto *screen = window->waylandScreen();
        if (!screen || !screen->output() || !ext_session_lock_v1::isInitialized())
            return nullptr;
        return new LockSurface(window, get_lock_surface(window->wlSurface(), screen->output()));
    }

    Q_INVOKABLE bool submit(const QString &password)
    {
        if (!locked || !retry.hasExpired())
            return false;
        QByteArray secret = password.toUtf8();
        const bool accepted = !secret.contains('\0') && PlanuxPam::authenticate(account, secret.data());
        explicit_bzero(secret.data(), size_t(secret.size()));
        if (!accepted) {
            retry.setRemainingTime(1000);
            return false;
        }
        locked = false;
        unlock_and_destroy();
        display->forceRoundTrip();
        QCoreApplication::quit();
        return true;
    }

private:
    void ext_session_lock_v1_locked() override { locked = true; }

    void ext_session_lock_v1_finished() override
    {
        if (locked)
            unlock_and_destroy();
        else
            ext_session_lock_v1::destroy();
        locked = false;
        QCoreApplication::exit(1);
    }

    QByteArray account;
    QDeadlineTimer retry;
    QtWaylandClient::QWaylandDisplay *display = nullptr;
    bool locked = false;
};

class Plugin final : public QtWaylandClient::QWaylandShellIntegrationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QWaylandShellIntegrationFactoryInterface_iid FILE "session-lock.json")

public:
    QtWaylandClient::QWaylandShellIntegration *create(const QString &, const QStringList &) override
    {
        return new SessionLock;
    }
};

} // namespace

#include "session-lock.moc"
