/* Exercise both ends of the real sleep protocol in a private /run. No PAM,
 * real user input, sleep syscalls or changes to the installed programs. */
#define main broker_main
#include "../package/planux-greeter/greeter-broker.c"
#undef main
#define main daemon_main
#include "../src/powerd.c"
#undef main
#include "../src/power.c"
#include <assert.h>

static int bound_socket(const char *name)
{
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    assert(fd >= 0 && strlen(name) < sizeof(address.sun_path));
    strcpy(address.sun_path, name);
    assert(!bind(fd, (struct sockaddr *)&address, sizeof(address)));
    return fd;
}

static void joined(pid_t pid)
{
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status));
}

static void foreign_request(void)
{
    const struct sockaddr_un address = {
        .sun_family = AF_UNIX, .sun_path = GREETER_SLEEP_SOCKET
    };
    int fd = socket(AF_UNIX, SOCK_SEQPACKET, 0);
    assert(fd >= 0 && !connect(fd, (const struct sockaddr *)&address, sizeof(address)));
    char ack;
    assert(recv(fd, &ack, 1, 0) == 0);
    close(fd);
}

int main(int argc, char **argv)
{
    if (getuid() || access("/run/planux-test-only", F_OK)) return 1;
    if (argc == 2 && !strcmp(argv[1], "--foreign")) {
        foreign_request();
        return 0;
    }
    umask(0177);
    struct lid_watch lid = {.fd = -1};
    int greeter = -1;
    assert(request_lock(&lid, &greeter) < 0);
    int sentinel = open(GREETER_SLEEP_SOCKET, O_WRONLY | O_CREAT | O_EXCL, 0600);
    assert(sentinel >= 0 && sleep_listener() < 0 && errno == EACCES);
    close(sentinel);
    assert(!unlink(GREETER_SLEEP_SOCKET));
    close(bound_socket(GREETER_SLEEP_SOCKET));  /* stale broker after a crash */
    int server = sleep_listener();
    struct stat st;
    assert(server >= 0 && !lstat(GREETER_SLEEP_SOCKET, &st));
    assert(S_ISSOCK(st.st_mode) && !st.st_uid && (st.st_mode & 0777) == 0600);
    assert(sleep_listener() < 0 && errno == EADDRINUSE);
    assert(request_lock(NULL, &greeter) < 0 && !greeter);
    umask(0077);
    assert(!mkdir("/run/planux-session", 0700));
    int desktop = bound_socket(DESKTOP_LOCK_SOCKET);
    assert(!listen(desktop, 1));
    assert(request_lock(&lid, &greeter) < 0 && errno == EACCES && !greeter);
    close(desktop);  /* refused desktop connection must allow the real greeter */
    int auth[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, auth));
    /* Both are ready now. The outstanding login packet must be handled
     * before even accepting a new sleep request. */
    const struct sockaddr_un target = {
        .sun_family = AF_UNIX, .sun_path = GREETER_SLEEP_SOCKET
    };
    int pending = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0);
    assert(pending >= 0 && !connect(pending, (const struct sockaddr *)&target, sizeof(target)));
    assert(send(auth[0], "B", 1, MSG_NOSIGNAL) == 1);
    assert(!wait_for_login(auth[1], server));
    char first;
    assert(recv(auth[1], &first, 1, 0) == 1 && first == 'B');
    assert(recv(pending, &first, 1, 0) < 0 && errno == EAGAIN);
    close(pending);
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        close(auth[0]);
        assert(!wait_for_login(auth[1], server));
        char data;
        assert(recv(auth[1], &data, 1, MSG_TRUNC) == 1 && data == 'A');
        close(server);
        assert(send(auth[1], "Y", 1, MSG_NOSIGNAL) == 1);
        _exit(0);
    }
    close(auth[1]);
    close(server);
    pid_t foreign = fork();
    assert(foreign >= 0);
    if (!foreign) {
        execl("./foreign", "foreign", "--foreign", (char *)NULL);
        _exit(127);
    }
    joined(foreign);
    for (int i = 0; i < 128; ++i) {
        int fd = request_lock(&lid, &greeter);
        assert(fd >= 0 && greeter);
        power_set_sleep_lease(fd);
        assert(lease_valid());
        assert(send(auth[0], "pending", 7, MSG_NOSIGNAL) == 7);
        char response;
        assert(recv(auth[0], &response, 1, 0) == 1 && response == GREETER_REJECTED);
        assert(lease_valid());
        power_set_sleep_lease(-1);
        close(fd);
        if (!i) assert(!unlink(DESKTOP_LOCK_SOCKET));
    }
    /* If release and submission arrive together, the old attempt is denied.
     * A fresh request must always reach the login loop. */
    char response = 0;
    for (int attempt = 0; attempt < 2 && response != 'Y'; ++attempt) {
        assert(send(auth[0], "A", 1, MSG_NOSIGNAL) == 1);
        assert(recv(auth[0], &response, 1, 0) == 1);
        assert(response == 'Y' || response == GREETER_REJECTED);
    }
    assert(response == 'Y');
    joined(child);
    close(auth[0]);
    assert(request_lock(&lid, &greeter) < 0);
    puts("128 pre-login lid leases, concurrent login denial, stale sockets and peer checks passed");
    return 0;
}
