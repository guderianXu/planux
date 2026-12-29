// Link the real lock controller with a deterministic test PAM service. No
// system PAM configuration or password database is used.
#include "native_lock.h"
#include "lock_power.h"
#include "lock_crtc.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <cassert>
#include <cstring>
#include <utility>
#include <security/pam_appl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static pam_conv conversation;
static bool accountAllowed = true;
static int attempts;

extern "C" int pam_start(const char *service, const char *user, const pam_conv *conv, pam_handle_t **out)
{
    assert(!strcmp(service, "planux-lock") && !strcmp(user, "planux"));
    conversation = *conv;
    *out = reinterpret_cast<pam_handle_t *>(&conversation);
    ++attempts;
    return PAM_SUCCESS;
}
extern "C" int pam_authenticate(pam_handle_t *, int flags)
{
    assert(flags == PAM_DISALLOW_NULL_AUTHTOK);
    pam_message prompt{PAM_PROMPT_ECHO_ON, "not permitted"};
    const pam_message *item = &prompt;
    pam_response *reply = nullptr;
    assert(conversation.conv(1, &item, &reply, conversation.appdata_ptr) == PAM_CONV_ERR);
    prompt.msg_style = PAM_PROMPT_ECHO_OFF;
    assert(conversation.conv(1, &item, &reply, conversation.appdata_ptr) == PAM_SUCCESS);
    const bool accepted = !strcmp(reply->resp, "example") || !strcmp(reply->resp, "x");
    free(reply->resp);
    free(reply);
    return accepted ? PAM_SUCCESS : PAM_AUTH_ERR;
}
extern "C" int pam_acct_mgmt(pam_handle_t *, int flags)
{
    assert(flags == PAM_DISALLOW_NULL_AUTHTOK);
    return accountAllowed ? PAM_SUCCESS : PAM_ACCT_EXPIRED;
}
extern "C" int pam_end(pam_handle_t *, int) { return PAM_SUCCESS; }

class NativeLockTest {
public:
    static void resume()
    {
        bool blocked = false, isolated = false, canBlank = true;
        int probes = 0, failures = 0, blanks = 0, missing = 0, frames = 0;
        std::function<void()> duringPaint;
        PlanuxNativeLock lock({
            [&](bool value) { isolated = value; },
            [&](int dots, const QString &, bool verify) {
                assert(blocked && isolated);
                if (duringPaint) std::exchange(duringPaint, {})();
                if (dots == LockPower::On) return false;
                if (dots == LockPower::Off) return true;
                if (dots == LockPower::Quiesce) {
                    assert(verify);
                    ++blanks;
                    return canBlank;
                }
                assert(!dots && verify);
                ++frames;
                if (!missing) return true;
                --missing;
                return false;
            },
            [&] { ++failures; },
            [&] { ++probes; }
        });
        lock.m_access = [&](bool value) { blocked = value; };
        auto wait = [](auto done) {
            QElapsedTimer timer;
            timer.start();
            while (!done() && timer.elapsed() < 2000) {
                QCoreApplication::processEvents();
                QThread::msleep(1);
            }
            assert(done());
        };
        auto cycle = [&] {
            int peer[2];
            assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, peer));
            assert(lock.request(peer[0]));
            char ack;
            assert(recv(peer[1], &ack, 1, 0) == 1 && ack == 'L');
            const int before = probes;
            assert(!shutdown(peer[1], SHUT_RDWR));
            close(peer[1]);
            wait([&] { return lock.m_lease < 0; });
            assert(probes == before + 1 && !lock.m_active && !lock.m_confirmed);
            assert(lock.locked() && blocked && isolated && !lock.m_idle.isActive());
        };
        for (int i = 0; i < 64; ++i) {
            cycle();
            lock.seatRestored();
            lock.seatRestored(); // A duplicate seat event cannot re-paint or unlock.
            assert(lock.m_confirmed && !failures && frames == (i + 1) * 2);
            assert(lock.m_idle.isActive() && lock.m_idle.interval() == 30000);
        }
        // The peer gets a receipt only after KMS verification. A retained
        // route that fails once must re-probe without allowing route reuse.
        for (int mode = 0; mode < 3; ++mode) {
            int peer[2];
            assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, peer));
            assert(lock.request(peer[0]));
            char result;
            assert(recv(peer[1], &result, 1, 0) == 1 && result == 'L');
            assert(send(peer[1], mode == 1 ? "R" : "W", 1, 0) == 1);
            wait([&] { return lock.m_lease < 0; });
            assert(lock.forceRebuild() == (mode == 1));
            if (mode == 2) {
                lock.retainedPanel();
                missing = 1;
                const int previous = probes;
                lock.seatRestored();
                assert(lock.forceRebuild() && !lock.m_confirmed && !lock.m_active);
                assert(probes == previous + 1 && blocked && isolated && !lock.m_restore.isActive());
                assert(recv(peer[1], &result, 1, 0) == 1 && result == 'A');
                blanks = 0;
            }
            assert(recv(peer[1], &result, 1, 0) < 0 && errno == EAGAIN);
            lock.seatRestored();
            assert(recv(peer[1], &result, 1, 0) == 1 && result == (mode ? 'B' : 'K'));
            assert(lock.locked() && lock.m_confirmed && !lock.forceRebuild());
            close(peer[1]);
        }
        // A successful frame on a retired display cannot acknowledge a new
        // sleep request, nor should a late blank hide the restored frame.
        int stale[2];
        assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, stale));
        duringPaint = [&] { lock.changingDisplays(); };
        assert(!lock.request(stale[0]) && lock.m_lease < 0 && !lock.m_confirmed);
        char ack;
        assert(recv(stale[1], &ack, 1, 0) < 0 && errno == EAGAIN);
        close(stale[0]);
        close(stale[1]);
        lock.seatRestored();
        lock.m_delays.blank = 1;
        duringPaint = [&] { lock.changingDisplays(); };
        lock.schedule();
        wait([&] { return !lock.m_active; });
        assert(!lock.m_blank && !lock.m_active && !lock.m_confirmed);
        lock.seatRestored();
        lock.m_blank = true;
        duringPaint = [&] { lock.changingDisplays(); };
        const int oldProbes = probes;
        lock.activity();
        assert(probes == oldProbes && !lock.m_active && !lock.m_confirmed);
        lock.seatRestored();
        cycle();
        missing = 2;
        lock.seatRestored();
        assert(!failures && blanks == 1 && lock.m_restore.isActive());
        assert(!lock.m_confirmed && !lock.m_idle.isActive() && !lock.request(-1));
        assert(lock.filterKey(Qt::Key_X, Qt::NoModifier, true, "x"));
        assert(lock.m_secret.isEmpty() && !lock.m_worker && blocked && isolated);
        wait([&] { return lock.m_confirmed; });
        assert(!failures && blanks == 2 && !lock.m_restore.isActive() && lock.locked());

        // A failed ACTIVE commit on a blank screen triggers a full re-probe.
        lock.m_blank = true;
        const int before = probes;
        lock.activity();
        lock.activity();
        assert(probes == before + 1 && !lock.m_active && !lock.m_confirmed && blocked);
        lock.seatRestored();
        assert(lock.m_confirmed && lock.locked());

        // A pending retry must not present onto a replaced seat or consume
        // the new frame's confirmation. Simulate a topology change in paint.
        cycle();
        missing = 1;
        lock.seatRestored();
        assert(lock.m_restore.isActive());
        lock.seatLost();
        assert(!lock.m_restore.isActive() && !lock.m_confirmed);
        duringPaint = [&] { lock.changingDisplays(); };
        lock.seatRestored();
        assert(!lock.m_confirmed && !lock.m_active && !lock.m_restore.isActive());
        lock.seatRestored();
        const int verified = frames;
        bool elapsed = false;
        QTimer::singleShot(150, &lock, [&] { elapsed = true; });
        wait([&] { return elapsed; });
        assert(frames == verified && lock.m_confirmed && !failures);

        cycle();
        missing = 1;
        canBlank = false;
        lock.seatRestored();
        assert(failures == 1 && !lock.m_confirmed && !lock.m_restore.isActive());
        assert(lock.locked() && blocked && isolated);
        lock.seatLost();
        canBlank = true;
        missing = 10;
        lock.seatRestored();
        for (int delay : {80, 200, 500, 1000}) {
            assert(lock.m_restore.isActive() && lock.m_restore.interval() == delay);
            lock.m_restore.stop();
            lock.restoreFrame();
        }
        assert(failures == 2 && !lock.m_confirmed && !lock.m_restore.isActive());
        assert(blocked && isolated && lock.locked());
    }

    static void run()
    {
        bool protectedOutput = false, blocked = false, valid = true, failed = false;
        int receipts = 0, blanks = 0, wakes = 0;
        bool rejectPower = false, rejectRepaint = false;
        PlanuxNativeLock lock({
            [&](bool value) { assert(blocked); protectedOutput = value; },
            [&](int dots, const QString &, bool verify) {
                assert(protectedOutput && blocked);
                if (dots == LockPower::Off) { ++blanks; return !rejectPower; }
                if (dots == LockPower::On) { ++wakes; return !rejectPower; }
                assert(dots >= 0);
                if (!verify && rejectRepaint) return false;
                if (verify) ++receipts;
                return valid;
            },
            [&] { failed = true; }
        });
        lock.m_account = "planux";
        lock.m_runtime = qgetenv("XDG_RUNTIME_DIR");
        lock.m_enabled = "enabled";
        assert(lock.attach([&](bool value) { blocked = value; }));
        auto wait = [](auto done) {
            QElapsedTimer timer;
            timer.start();
            while (!done() && timer.elapsed() < 3000) {
                QCoreApplication::processEvents();
                QThread::msleep(1);
            }
            assert(done());
        };
        auto finish = [&] { wait([&] { return !lock.m_worker; }); };
        auto key = [&](int code, const char *text = "") {
            assert(lock.filterKey(code, Qt::NoModifier, true, text));
        };
        auto enter = [&](const char *text) { key(Qt::Key_E, text); key(Qt::Key_Return); };
        assert(!lock.filterKey(Qt::Key_E, Qt::NoModifier, true, "e"));
        auto shortcut = [&] { return lock.filterKey(Qt::Key_L, Qt::MetaModifier, true, "l"); };
        assert(!shortcut());
        QFile enabled("enabled");
        assert(enabled.open(QIODevice::WriteOnly));
        enabled.close();
        assert(!shortcut());
        QFile status("run/renderer.status");
        assert(status.open(QIODevice::WriteOnly));
        status.write("desktop=plaos\nreason=native-ready\n");
        status.close();
        int vault = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        strcpy(addr.sun_path, "run/planux-keychain.sock");
        assert(vault >= 0 && bind(vault, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0);
        assert(listen(vault, 1) == 0);
        QProcess lifetime;
        lifetime.start("/bin/cat", QStringList{});
        assert(lifetime.waitForStarted());
        lock.m_admin = &lifetime;
        assert(shortcut() && lock.locked() && blocked && protectedOutput);
        assert(!lock.m_admin && lifetime.waitForFinished(2000) && lifetime.exitCode()==0);
        int peer = accept(vault, nullptr, nullptr);
        char message[2];
        assert(peer >= 0 && recv(peer, message, sizeof(message), MSG_DONTWAIT) == 1 && message[0] == 'L');
        close(peer);
        close(vault);
        unlink(addr.sun_path);
        key(Qt::Key_Return);
        assert(!lock.m_worker && !attempts);
        enter("incorrect");
        finish();
        assert(lock.locked() && attempts == 1 && !lock.m_retry.hasExpired());
        enter("example");
        assert(!lock.m_worker);
        lock.m_retry.setRemainingTime(0);
        accountAllowed = false;
        enter("example");
        finish();
        assert(lock.locked() && attempts == 2);
        accountAllowed = true;
        lock.m_retry.setRemainingTime(0);
        enter("example");
        key(Qt::Key_Escape);
        finish();
        assert(lock.locked());
        enter("example");
        lock.seatLost();
        lock.seatRestored();
        finish();
        assert(lock.locked() && receipts == 2);
        enter("example");
        int ends[2];
        assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, ends));
        assert(lock.request(ends[0]));
        char ack;
        assert(recv(ends[1], &ack, 1, 0) == 1 && ack == 'L');
        assert(!lock.request(-1));
        finish();
        assert(lock.locked() && receipts == 3);
        lock.changingDisplays();
        assert(!lock.m_confirmed && lock.m_lease == ends[0]);
        lock.seatRestored();
        assert(lock.locked() && lock.m_confirmed && receipts == 4);
        enter("example");
        assert(!lock.m_worker && lock.m_secret.isEmpty());
        bool wake = false;
        lock.m_display.wake = [&] { wake = true; };
        close(ends[1]);
        wait([&] { return lock.m_lease == -1; });
        assert(wake && !lock.m_active && !lock.m_confirmed && lock.locked());
        enter("example");
        assert(!lock.m_worker && lock.m_secret.isEmpty() && receipts == 4);
        lock.seatRestored();
        assert(receipts == 5 && lock.locked() && protectedOutput && blocked);
        lock.m_display.wake = {};
        key(Qt::Key_A, "a");
        key(Qt::Key_Backspace);
        enter("example");
        finish();
        assert(!lock.locked() && !blocked && !protectedOutput && !failed);
        int menu = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0);
        strcpy(addr.sun_path, "run/sleep-lock.sock");
        assert(menu >= 0 && connect(menu, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0);
        wait([&] { return lock.locked(); });
        assert(recv(menu, &ack, 1, 0) == 1 && ack == 'L' && lock.m_lease == -1);
        close(menu);
        enter("x");
        finish();
        assert(!lock.locked());
        assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, ends));
        assert(lock.m_delays.idle == 0 && lock.m_delays.blank == 30);
        // QSettings replaces the file on sync. Both updates must arrive
        // without restarting the seat, including the first file creation.
        auto setDelay = [&](const QString &name, int seconds) {
            QSettings prefs(LockPreferences::path(), QSettings::IniFormat);
            prefs.setValue(name, seconds);
            prefs.sync();
            assert(prefs.status() == QSettings::NoError);
        };
        setDelay("idleSeconds", 120);
        wait([&] { return lock.m_idle.isActive() && lock.m_idle.interval() == 120000; });
        setDelay("blankSeconds", 0);
        wait([&] { return lock.m_delays.blank == 0; });
        setDelay("blankSeconds", -1);
        wait([&] { return lock.m_delays.blank == 30; });
        setDelay("idleSeconds", 0);
        setDelay("blankSeconds", 5);
        wait([&] { return !lock.m_idle.isActive() && lock.m_delays.blank == 5; });
        QProcess background;
        background.start("/bin/sh", {"-c", "while :; do echo tick; sleep 0.1; done"});
        assert(background.waitForStarted());
        const auto pid = background.processId();
        assert(shortcut() && lock.m_idle.interval() == 5000);
        key(Qt::Key_X, "x");
        QThread::msleep(200);
        LockActivity::notify(LIBINPUT_EVENT_POINTER_MOTION);
        lock.idleExpired();
        assert(lock.locked() && !lock.m_blank && !blanks);
        QElapsedTimer timeout;
        timeout.start();
        while (!lock.m_blank && timeout.elapsed() < 7000) {
            QCoreApplication::processEvents();
            QThread::msleep(5);
        }
        assert(lock.m_blank && timeout.elapsed() >= 4900);
        assert(blanks == 1 && lock.m_secret.isEmpty() && blocked);
        assert(background.readAllStandardOutput().count("tick") > 10);
        QThread::msleep(350);
        assert(background.waitForReadyRead(1000));
        assert(background.processId() == pid && !background.readAllStandardOutput().isEmpty());
        background.terminate();
        assert(background.waitForFinished(2000));
        LockActivity::notify(LIBINPUT_EVENT_DEVICE_ADDED);
        LockActivity::notify(LIBINPUT_EVENT_KEYBOARD_KEY);
        assert(lock.m_blank && !wakes);
        key(Qt::Key_X, "x");
        assert(wakes == 1 && lock.m_secret.isEmpty() && lock.locked());
        lock.m_delays.blank = 1;
        lock.schedule();
        wait([&] { return lock.m_blank; });
        rejectPower = true;
        lock.activity();
        assert(lock.m_blank && blocked && !failed);
        rejectPower = false;
        LockActivity::notify(LIBINPUT_EVENT_POINTER_MOTION);
        assert(!lock.m_blank && lock.locked() && blocked);
        rejectPower = true;
        wait([&] { return blanks == 3; });
        assert(!lock.m_blank && blocked && !failed);
        rejectPower = false;
        key(Qt::Key_X, "x");
        rejectRepaint = true;
        wait([&] { return !lock.m_idle.isActive(); });
        assert(lock.m_secret.isEmpty() && lock.locked() && blocked && !failed && blanks == 3);
        rejectRepaint = false;
        enter("x");
        finish();
        assert(!lock.locked());
        lock.m_delays = {1, 0};
        lock.schedule();
        wait([&] { return lock.locked(); });
        assert(!lock.m_idle.isActive() && blocked);
        enter("x");
        finish();
        assert(!lock.locked());
        const LockCrtc::Outputs heads{{7, {1, 2}}, {9, {1}}};
        int tests = 0, restored = 0;
        assert(!LockCrtc::setPower(heads, false, [&](int fd, const auto &, bool on, bool test) {
            if (test) ++tests;
            if (on) ++restored;
            return test || on || fd != 9;
        }));
        assert(tests == 2 && restored == 2);
        valid = false;
        assert(!lock.request(ends[0]) && failed && blocked && lock.locked());
        assert(recv(ends[1], &ack, 1, 0) == -1 && errno == EAGAIN);
        close(ends[0]);
        close(ends[1]);
    }
};

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    NativeLockTest::run();
    NativeLockTest::resume();
}
