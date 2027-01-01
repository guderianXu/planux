#define _GNU_SOURCE
#include "greeter-policy.h"
#include "desktop-account.h"
#include "sleep-peer.h"

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <shadow.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static char account[GREETER_NAME_MAX + 1];
static uid_t desktop_uid;
static const char greeter_user[] = "planux-greeter";
static const char marker[] = "/etc/planux-lock-enabled";
static const char runtime[] = "/run/planux-greeter-ui";

static int conversation(int count, const struct pam_message **messages,
                        struct pam_response **responses, void *context)
{
    if (count < 1 || count > PAM_MAX_NUM_MSG)
        return PAM_CONV_ERR;
    struct pam_response *reply = calloc((size_t)count, sizeof(*reply));
    if (!reply)
        return PAM_BUF_ERR;

    for (int i = 0; i < count; ++i) {
        switch (messages[i]->msg_style) {
        case PAM_PROMPT_ECHO_OFF:
            // A root passwd transaction asks for the chosen password twice.
            reply[i].resp = strdup(context);
            if (!reply[i].resp)
                goto fail;
            break;
        case PAM_ERROR_MSG:
        case PAM_TEXT_INFO:
            break;
        default:
            goto fail;
        }
    }
    *responses = reply;
    return PAM_SUCCESS;

fail:
    for (int i = 0; i < count; ++i) {
        if (reply[i].resp)
            explicit_bzero(reply[i].resp, strlen(reply[i].resp));
        free(reply[i].resp);
    }
    free(reply);
    return PAM_CONV_ERR;
}

static enum greeter_mode current_mode(void)
{
    const struct passwd *user = desktop_account();
    if (!user || (desktop_uid && desktop_uid != user->pw_uid) ||
        !greeter_name_valid(user->pw_name, strlen(user->pw_name)))
        return GREETER_DISABLED;
    desktop_uid = user->pw_uid;
    strcpy(account, user->pw_name);
    struct stat info;
    int setup_blocked = lstat(marker, &info) == 0 || errno != ENOENT;
    const struct spwd *entry = getspnam(account);
    return greeter_mode(entry ? entry->sp_pwdp : NULL, setup_blocked);
}

/* Rename only the inactive desktop account. Keep the UID, primary group,
 * home and supplementary memberships. A restart after the rename can still
 * find this account and resume setup while the password is unset. */
static enum greeter_result choose_name(const char *name)
{
    if (!strcmp(name, account))
        return GREETER_ACCEPTED;
    if (getpwnam(name))
        return GREETER_NAME_TAKEN;
    pid_t child = fork();
    if (child < 0)
        return GREETER_RENAME_FAILED;
    if (child == 0) {
        execl("/usr/sbin/usermod", "usermod", "-l", name, "--", account, (char *)NULL);
        _exit(127);
    }
    int status;
    pid_t result;
    do {
        result = waitpid(child, &status, 0);
    } while (result < 0 && errno == EINTR);
    if (result != child || !WIFEXITED(status) || WEXITSTATUS(status) ||
        current_mode() != GREETER_SETUP || strcmp(name, account))
        return GREETER_RENAME_FAILED;
    return GREETER_ACCEPTED;
}

static int pam_check(char *password, enum greeter_mode mode)
{
    const struct pam_conv conv = {conversation, password};
    pam_handle_t *pam = NULL;
    const char *service = mode == GREETER_SETUP ? "passwd" : "planux-lock";
    int result = pam_start(service, account, &conv, &pam);
    if (result != PAM_SUCCESS)
        return 0;
    if (mode == GREETER_SETUP) {
        result = pam_chauthtok(pam, 0);
    } else {
        result = pam_authenticate(pam, PAM_DISALLOW_NULL_AUTHTOK);
        if (result == PAM_SUCCESS)
            result = pam_acct_mgmt(pam, PAM_DISALLOW_NULL_AUTHTOK);
    }
    pam_end(pam, result);
    return result == PAM_SUCCESS;
}

static int enable_lock(void)
{
    int fd = open(marker, O_CREAT | O_NOFOLLOW | O_CLOEXEC | O_WRONLY, 0644);
    if (fd < 0)
        return -1;
    return close(fd);
}

static enum greeter_result attempt(char *packet, size_t size, enum greeter_mode mode)
{
    // Setup sends name, NUL, password. Normal login accepts only a password.
    char *password = packet;
    if (mode == GREETER_SETUP) {
        char *separator = memchr(packet, 0, size);
        if (!separator || !greeter_name_valid(packet, separator - packet))
            return GREETER_REJECTED;
        password = separator + 1;
    }
    if (!greeter_secret_valid(password, size - (password - packet), mode) ||
        current_mode() != mode)
        return GREETER_REJECTED;
    if (mode == GREETER_SETUP) {
        enum greeter_result result = choose_name(packet);
        if (result != GREETER_ACCEPTED)
            return result;
        if (!pam_check(password, GREETER_SETUP) || current_mode() != GREETER_LOGIN)
            return GREETER_REJECTED;
    }
    return pam_check(password, GREETER_LOGIN) ? GREETER_ACCEPTED : GREETER_REJECTED;
}

/* Only the installed login broker may represent an idle login screen.
 * No leases are granted during the installer, account setup or PAM work.
 * /run is root-owned. A crashed broker can leave a dead socket there. */
static int sleep_listener(void)
{
    const struct sockaddr_un address = {
        .sun_family = AF_UNIX, .sun_path = GREETER_SLEEP_SOCKET
    };
    struct stat st;
    if (!lstat(GREETER_SLEEP_SOCKET, &st)) {
        if (!S_ISSOCK(st.st_mode) || st.st_uid || (st.st_mode & 077)) {
            errno = EACCES;
            return -1;
        }
        int probe = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (probe < 0) return -1;
        int stale = connect(probe, (const struct sockaddr *)&address, sizeof(address)) < 0 &&
                    errno == ECONNREFUSED;
        close(probe);
        if (!stale) {
            errno = EADDRINUSE;
            return -1;
        }
        if (unlink(GREETER_SLEEP_SOCKET) < 0) return -1;
    } else if (errno != ENOENT) {
        return -1;
    }
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    mode_t mask = umask(0177);
    int result = bind(fd, (const struct sockaddr *)&address, sizeof(address));
    int error = errno;
    umask(mask);
    if (!result) {
        if (listen(fd, 1) == 0) return fd;
        error = errno;
        unlink(GREETER_SLEEP_SOCKET);
    }
    close(fd);
    errno = error;
    return -1;
}

/* Do not carry a login submission across a sleep boundary. Before granting
 * the lease an already pending login wins. Once granted, reject requests
 * until powerd releases it, without entering PAM or starting the desktop. */
static int wait_for_login(int auth, int listener)
{
    int lease = -1;
    for (;;) {
        struct pollfd fds[] = {{auth, POLLIN, 0}, {lease < 0 ? listener : lease, POLLIN, 0}};
        int ready = poll(fds, 2, -1);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0 || (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL))) break;
        if (lease >= 0) {
            if (fds[0].revents) {
                const char denied = GREETER_REJECTED;
                if (recv(auth, NULL, 0, MSG_TRUNC | MSG_DONTWAIT) <= 0 ||
                    send(auth, &denied, 1, MSG_NOSIGNAL | MSG_DONTWAIT) != 1)
                    break;
            }
            if (fds[1].revents) {
                close(lease);
                lease = -1;
            }
            continue;
        }
        if (fds[0].revents) return 0;
        if (fds[1].revents != POLLIN) break;
        int peer = accept4(listener, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (peer < 0) {
            if (errno == EAGAIN || errno == EINTR || errno == ECONNABORTED) continue;
            break;
        }
        if (sleep_peer_is(peer, 0, POWER_DAEMON) && send(peer, "L", 1, MSG_NOSIGNAL) == 1)
            lease = peer;
        else
            close(peer);
    }
    if (lease >= 0) close(lease);
    return -1;
}

static int prepare_runtime(const char *runtime, uid_t uid, gid_t gid)
{
    if (mkdir(runtime, 0700) < 0 && errno != EEXIST)
        return -1;
    int fd = open(runtime, O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return -1;
    int result = fchmod(fd, 0700);
    if (result == 0)
        result = fchown(fd, uid, gid);
    int error = errno;
    close(fd);
    errno = error;
    return result;
}

// Best effort, only after PAM, account checks and the greeter handoff succeed.
// Do not inherit the UI channels, privileged groups or renderer environment.
static void start_keychain(const char *password)
{
    const struct passwd *user = desktop_account();
    if (!user || user->pw_uid != desktop_uid || strcmp(user->pw_name, account) ||
        access("/usr/bin/planux-keychain", X_OK) ||
        prepare_runtime("/run/planux-session", desktop_uid, user->pw_gid)) return;
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair)) return;
    size_t size = strlen(password);
    if (send(pair[0], password, size, MSG_NOSIGNAL) == (ssize_t)size && fork() == 0) {
        gid_t gid = user->pw_gid;
        if (dup2(pair[1], STDIN_FILENO) < 0 || close_range(3, ~0U, 0) ||
            setgroups(0, NULL) || setresgid(gid, gid, gid) ||
            setresuid(desktop_uid, desktop_uid, desktop_uid) ||
            prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(1);
        char *env[] = {"HOME=/home/planux", "XDG_RUNTIME_DIR=/run/planux-session", NULL};
        execle("/usr/bin/planux-keychain", "planux-keychain", "login", (char *)NULL, env);
        _exit(1);
    }
    close(pair[0]);
    close(pair[1]);
}

static int serve(int fd, enum greeter_mode mode, int listener)
{
    for (;;) {
        if (listener >= 0 && wait_for_login(fd, listener) < 0) return 1;
        char packet[GREETER_NAME_MAX + 1 + GREETER_SECRET_MAX + 1];
        ssize_t size = recv(fd, packet, sizeof(packet) - 1, MSG_TRUNC);
        if (size <= 0 || (size_t)size >= sizeof(packet)) {
            explicit_bzero(packet, sizeof(packet));
            return 1;
        }

        packet[size] = '\0';
        char response = attempt(packet, (size_t)size, mode);
        if (response == GREETER_ACCEPTED) {
            int ok = !enable_lock() && send(fd, &response, sizeof(response), MSG_NOSIGNAL) == sizeof(response);
            if (ok) start_keychain(mode == GREETER_SETUP ? packet + strlen(packet) + 1 : packet);
            explicit_bzero(packet, sizeof(packet));
            return ok ? 0 : 1;
        }
        explicit_bzero(packet, sizeof(packet));

        // A committed password must never be overwritten by a setup retry.
        if (current_mode() != mode)
            return 1;
        struct timespec delay = {.tv_sec = 1};
        nanosleep(&delay, NULL);
        if (send(fd, &response, sizeof(response), MSG_NOSIGNAL) != sizeof(response))
            return 1;
    }
}

static int connect_wayland(void)
{
    const struct sockaddr_un address = {
        .sun_family = AF_UNIX,
        .sun_path = "/run/planux-greeter-compositor/wayland-0"
    };
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    if (connect(fd, (const struct sockaddr *)&address, sizeof(address)) < 0) {
        int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

static void run_ui(int auth, int wayland, uid_t uid, gid_t gid, const char *page)
{
    // Move across temporary descriptors so neither source is overwritten.
    int auth_copy = fcntl(auth, F_DUPFD_CLOEXEC, 10);
    int wayland_copy = fcntl(wayland, F_DUPFD_CLOEXEC, 10);
    if (auth_copy < 0 || wayland_copy < 0 || dup2(auth_copy, GREETER_AUTH_FD) < 0 ||
        dup2(wayland_copy, GREETER_WAYLAND_FD) < 0 ||
        initgroups(greeter_user, gid) < 0 || setresgid(gid, gid, gid) < 0 ||
        setresuid(uid, uid, uid) < 0 || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0)
        _exit(1);

    char socket_number[16];
    snprintf(socket_number, sizeof(socket_number), "%d", GREETER_WAYLAND_FD);
    if (chdir(runtime) < 0 || setenv("XDG_RUNTIME_DIR", runtime, 1) < 0 ||
        setenv("HOME", runtime, 1) < 0 || setenv("WAYLAND_SOCKET", socket_number, 1) < 0 ||
        setenv("QT_QPA_PLATFORM", "wayland", 1) < 0 ||
        unsetenv("QT_WAYLAND_SHELL_INTEGRATION") < 0)
        _exit(1);
    execl("/usr/libexec/planux-qt-run", "planux-qt-run", "/usr/libexec/planux-greeter-ui",
          page, account, (char *)NULL);
    _exit(1);
}

static int install_session(int fd)
{
    pid_t worker = fork();
    if (worker < 0)
        return 1;
    if (!worker) {
        if (dup2(fd, GREETER_AUTH_FD) < 0 || fcntl(GREETER_AUTH_FD, F_SETFD, 0) < 0)
            _exit(1);
        execl("/usr/bin/python3", "python3", "-I", "-B", "/usr/libexec/planux-installer", (char *)NULL);
        _exit(1);
    }
    int status;
    pid_t done;
    do {
        done = waitpid(worker, &status, 0);
    } while (done < 0 && errno == EINTR);
    // EOF, worker crashes and installation completion never enter a session.
    return done == worker && WIFEXITED(status) && WEXITSTATUS(status) == 20 ? 0 : 1;
}

int main(void)
{
    if (getuid() != 0 || geteuid() != 0)
        return 1;
    enum greeter_mode mode = current_mode();
    const int media = access("/usr/share/planux/install-kernel.efi", F_OK) == 0;
    if (media && (mode != GREETER_SETUP || strcmp(account, "planux")))
        return 1;
    if (mode == GREETER_DISABLED) {
        fprintf(stderr, "Planux: desktop account unavailable for graphical login\n");
        return 1;
    }

    const struct passwd *user = getpwnam(greeter_user);
    if (!user || user->pw_uid == 0 || user->pw_gid == 0)
        return 1;
    uid_t uid = user->pw_uid;
    gid_t gid = user->pw_gid;
    if (prepare_runtime(runtime, uid, gid) < 0) {
        perror("Planux: prepare graphical login runtime");
        return 1;
    }
    int wayland = connect_wayland();
    int auth[2];
    if (wayland < 0 || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, auth) < 0) {
        perror("Planux: connect graphical login");
        return 1;
    }
    pid_t child = fork();
    if (child < 0) {
        perror("Planux: start graphical login");
        return 1;
    }
    if (child == 0) {
        close(auth[0]);
        run_ui(auth[1], wayland, uid, gid, media ? "--install" :
               mode == GREETER_SETUP ? "--setup" : "--login");
    }
    close(wayland);
    close(auth[1]);
    int listener = -1;
    if (!media && mode == GREETER_LOGIN) {
        listener = sleep_listener();
        if (listener < 0) perror("Planux: login sleep unavailable");
    }
    int result = media ? install_session(auth[0]) : serve(auth[0], mode, listener);
    if (listener >= 0) {
        close(listener);
        unlink(GREETER_SLEEP_SOCKET);
    }
    close(auth[0]);
    // No unprivileged process can delay transfer to the next compositor.
    kill(child, SIGKILL);
    while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {}
    return result;
}
