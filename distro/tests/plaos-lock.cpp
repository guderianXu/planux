// Link the real lock controller with a deterministic test PAM service. No
// system PAM configuration or password database is used.
#include "native_lock.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <cassert>
#include <cstring>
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
    static void run()
    {
        bool protectedOutput = false, blocked = false, valid = true, failed = false;
        int receipts = 0;
        PlanuxNativeLock lock({
            [&](bool value) { assert(blocked); protectedOutput = value; },
            [&](int dots, const QString &, bool verify) {
                assert(protectedOutput && blocked && dots >= 0);
                if (verify) ++receipts;
                return valid;
            },
            [&] { failed = true; }
        });
        lock.m_account = "planux";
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
        assert(shortcut() && lock.locked() && blocked && protectedOutput);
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
        key(Qt::Key_A, "a");
        key(Qt::Key_Backspace);
        enter("example");
        finish();
        assert(!lock.locked() && !blocked && !protectedOutput && !failed);
        // Exercise the same script and local SOCK_SEQPACKET client as the menu.
        QProcess menu;
        menu.start("/bin/dash", {"linux-desktop/native-session/lock-session"});
        assert(menu.waitForStarted());
        wait([&] { return menu.state() == QProcess::NotRunning; });
        assert(menu.exitCode() == 0 && lock.locked() && lock.m_lease == -1);
        enter("x");
        finish();
        assert(!lock.locked());
        assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, ends));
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
}
