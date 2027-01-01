#define _GNU_SOURCE
#include <errno.h>
#include <stddef.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <time.h>

#ifndef KEYCHAIN_IDLE_MS
#define KEYCHAIN_IDLE_MS (15 * 60 * 1000)
#endif
// Include suspend time. Do not serve queued requests on resume after expiry.
static long long deadline;
// Session launches receive one packet over an inherited private socket.
// A screen unlock also keeps the channel as a lease until the next lock.
static int session, leased;
#ifndef COMPOSITOR_PATH
#define COMPOSITOR_PATH "/usr/bin/plaos-desktop-compositor"
#endif
#ifndef SESSION_ATTACH_MS
#define SESSION_ATTACH_MS 60000
#endif
static long long boot_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_BOOTTIME, &now)) return -1;
    return now.tv_sec * 1000LL + now.tv_nsec / 1000000;
}
static int expired(void)
{
    long long now = boot_ms();
    if (leased) {
        struct pollfd peer = {STDIN_FILENO, POLLIN, 0};
        if (poll(&peer, 1, 0) != 0) return 1;
    }
    return now < 0 || (!leased && now >= deadline);
}

#ifndef AGENT_PATH
#define AGENT_PATH "/usr/libexec/plaagent"
#endif
#ifndef DESK_PATH
#define DESK_PATH "/usr/libexec/pladesk"
#endif
enum { AGENT = 1, DESK = 2, LIMIT = 16384, CAPACITY = 65536, NAME_MAX_BYTES = 255 };
#define FILE_NAME "cloud.v1"
// PK02 encrypts the entire collection including application and account IDs.
struct record {
    unsigned char magic[4], salt[16], nonce[12], tag[16], text[CAPACITY];
};
#define HEADER offsetof(struct record, text)
static struct record disk;
static unsigned char key[32], value[CAPACITY];
static int length;
static volatile sig_atomic_t stopping;
static void stop(int sig) { (void)sig; stopping = 1; }

static int transform(struct record *r, unsigned char *plain, int n, int encrypt)
{
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    unsigned char tail[EVP_MAX_BLOCK_LENGTH];
    int out, last;
    int ok = ctx && EVP_CipherInit_ex(ctx, EVP_aes_256_gcm(), NULL, key, r->nonce, encrypt)
        && EVP_CipherUpdate(ctx, NULL, &out, (unsigned char *)r, offsetof(struct record, nonce))
        && EVP_CipherUpdate(ctx, encrypt ? r->text : plain, &out, encrypt ? plain : r->text, n)
        && out == n && (encrypt || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, r->tag))
        && EVP_CipherFinal_ex(ctx, tail, &last) > 0 && !last
        && (!encrypt || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, r->tag));
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

static int save(unsigned char *data, int n)
{
    struct record next = { .magic = {'P','K','0','2'} };
    memcpy(next.salt, disk.salt, sizeof(next.salt));
    if (RAND_bytes(next.nonce, sizeof(next.nonce)) != 1 || !transform(&next, data, n, 1)) return 0;
    char tmp[] = ".new-XXXXXX";
    int fd = mkstemp(tmp);
    if (fd < 0) return 0;
    ssize_t size = HEADER + n;
    int ok = write(fd, &next, size) == size && !fsync(fd);
    if (close(fd) || !ok || rename(tmp, FILE_NAME)) {
        unlink(tmp);
        return 0;
    }
    disk = next;
    length = n;
    int dir = open(".", O_DIRECTORY | O_RDONLY);
    if (dir < 0) return 0;
    ok = !fsync(dir);
    close(dir);
    return ok;
}

// The system prompt has a private, inherited channel. Never pass a secret
// through argv, environment, desktop IPC or the requesting application.
#ifndef PROMPT_PATH
#define PROMPT_PATH "/usr/libexec/planux-keychain-prompt"
#endif
static int prompt = -1, listener = -1;
static int graphical_password(char *password, size_t capacity, int create)
{
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair)) return 0;
    signal(SIGCHLD, SIG_IGN);
    pid_t pid = fork();
    if (pid == 0) {
        close(pair[0]);
        if (dup2(pair[1], 3) < 0 || fcntl(3, F_SETFD, 0)) _exit(1);
        execl(PROMPT_PATH, "planux-keychain-prompt", create ? "init" : "unlock", (char *)NULL);
        _exit(1);
    }
    close(pair[1]);
    prompt = pair[0];
    long long start = boot_ms();
    if (pid < 0 || start < 0) return 0;
    for (;;) {
        long long now = boot_ms();
        if (now < 0 || now - start >= 120000) return 0;
        struct pollfd fds[] = {{listener, POLLIN, 0}, {prompt, POLLIN, 0}};
        int ready = poll(fds, 2, 500);
        if (ready < 0) return 0;
        if (fds[0].revents) {
            // A screen lock during the prompt cancels the pending unlock.
            int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (fd < 0) return 0;
            struct pollfd wait = {fd, POLLIN, 0};
            char op = 0;
            if (poll(&wait, 1, 500) == 1 && recv(fd, &op, 1, MSG_TRUNC) == 1 && op == 'L') {
                send(fd, "+", 1, MSG_NOSIGNAL);
                close(fd);
                return 0;
            }
            close(fd);
            continue;
        }
        if (fds[1].revents) {
            ssize_t n = recv(prompt, password, capacity, MSG_TRUNC);
            return n > 0 && n < (ssize_t)capacity && !memchr(password, 0, n);
        }
    }
}

static int session_password(char *password, size_t size)
{
    int type;
    socklen_t len = sizeof(type);
    if (getsockopt(STDIN_FILENO, SOL_SOCKET, SO_TYPE, &type, &len) || type != SOCK_SEQPACKET) return 0;
    ssize_t n = recv(STDIN_FILENO, password, size, MSG_TRUNC | MSG_DONTWAIT);
    // Keep fd 0 reserved for the desktop lifetime socket.
    return n > 0 && n < (ssize_t)size && !memchr(password, 0, n);
}

static int derive(int confirm)
{
    char password[512] = {0};
    int read_ok = session ? session_password(password, sizeof(password))
        : listener >= 0 ? graphical_password(password, sizeof(password), confirm)
        : !EVP_read_pw_string(password, sizeof(password), confirm ? "New keychain passphrase: " : "Keychain passphrase: ", confirm);
    int ok = read_ok
        && strlen(password) >= (confirm && !session ? 12u : 1u)
        && strlen(password) < sizeof(password) - (confirm && !session ? 1u : 0u)
        && EVP_PBE_scrypt(password, strlen(password), disk.salt, sizeof(disk.salt),
                          65536, 8, 1, 96UL << 20, key, sizeof(key)) == 1;
    explicit_bzero(password, sizeof(password));
    return ok;
}

// Entries: application byte, account length, big-endian value length, account, value.
static void header(unsigned char *p, int app, int namesize, int size)
{
    p[0] = app;
    p[1] = namesize;
    p[2] = size >> 8;
    p[3] = size & 255;
}

static int unlock(int create, int change)
{
    int fd = open(FILE_NAME, O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0) {
        if (!create || errno != ENOENT || RAND_bytes(disk.salt, sizeof(disk.salt)) != 1) return 0;
    } else {
        struct stat st;
        int ok = !create && !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == getuid()
            && !(st.st_mode & 077) && st.st_size >= (off_t)HEADER && st.st_size <= (off_t)sizeof(disk)
            && read(fd, &disk, sizeof(disk)) == st.st_size && (!memcmp(disk.magic, "PK02", 4) ||
                (!memcmp(disk.magic, "PK01", 4) && st.st_size <= (off_t)(HEADER + LIMIT)));
        close(fd);
        if (!ok) return 0;
        length = st.st_size - HEADER;
    }
    if (!derive(create)) return 0;
    if (create) return save(value, 0);
    int ok = transform(&disk, value, length, 0);
    int legacy = !memcmp(disk.magic, "PK01", 4);
    if (ok && legacy && length) {
        memmove(value + 4, value, length);
        header(value, AGENT, 0, length);
        length += 4;
    }
    if (ok && change)
        ok = RAND_bytes(disk.salt, sizeof(disk.salt)) == 1 && derive(1);
    if (ok && (change || legacy)) ok = save(value, length);
    explicit_bzero(value, sizeof(value));
    return ok;
}

static int compositor(pid_t pid)
{
    char path[64];
    struct stat expected, actual;
    snprintf(path, sizeof(path), "/proc/%d/exe", pid);
    return !stat(path, &actual) && !stat(COMPOSITOR_PATH, &expected) &&
        actual.st_dev == expected.st_dev && actual.st_ino == expected.st_ino;
}

static int application(pid_t pid)
{
    const char *paths[] = {NULL, AGENT_PATH, DESK_PATH};
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/exe", pid);
    struct stat app, actual;
    if (stat(path, &actual)) return 0;
    for (int i = AGENT; i <= DESK; ++i)
        if (!stat(paths[i], &app) && app.st_dev == actual.st_dev && app.st_ino == actual.st_ino)
            return i;
    return 0;
}

// -1 failure, 0 success, positive length for reads. Never trust a caller-supplied app ID.
static int operate(int app, unsigned char *packet, int n)
{
    int op = packet[0], namesize = 0, offset = 1;
    if (op == 'P') return n == 1 ? 0 : -1;
    if (op == 'g' || op == 's' || op == 'd') {
        if (n < 2 || !packet[1]) return -1;
        namesize = packet[1];
        offset = 2;
        op -= 'a' - 'A';
    }
    int size = n - offset - namesize;
    if ((op != 'G' && op != 'D' && op != 'S') ||
        (op == 'S' ? size <= 0 || size > LIMIT : size != 0)) return -1;
    if (!transform(&disk, value, length, 0)) return -1;
    int used = length;
    for (int i = 0; i < length;) {
        unsigned char *entry = value + i;
        if (length - i < 4) return -1;
        int bytes = entry[2] * 256 + entry[3], span = 4 + entry[1] + bytes;
        if (!bytes || bytes > LIMIT || span > length - i) return -1;
        if (entry[0] == app && entry[1] == namesize && !memcmp(entry+4, packet+offset, namesize)) {
            if (op == 'G') {
                memcpy(packet+1, entry+4+namesize, bytes);
                return bytes;
            }
            memmove(entry, entry+span, length-i-span);
            used -= span;
            break;
        }
        i += span;
    }
    if (op == 'G') return -2; // Authenticated collection, absent entry.
    if (op == 'S') {
        if (used + 4 + namesize + size > CAPACITY) return -1;
        header(value + used, app, namesize, size);
        memcpy(value + used + 4, packet + offset, namesize + size);
        used += 4 + namesize + size;
    }
    return save(value, used) ? 0 : -1;
}

static void handle(int fd)
{
    unsigned char request[LIMIT + NAME_MAX_BYTES + 2];
    struct pollfd p = {fd, POLLIN, 0};
    struct ucred peer;
    socklen_t size = sizeof(peer);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) || peer.uid != getuid()) return;
    int app = application(peer.pid);
    if (poll(&p, 1, 500) != 1 || stopping) return;
    ssize_t n = recv(fd, request, sizeof(request), MSG_TRUNC | MSG_DONTWAIT);
    if (expired()) {
        stopping = 1;
    } else if (n == 1 && request[0] == 'L') {
        // Any same-user client may revoke access, never unlock.
        stopping = 1;
        explicit_bzero(key, sizeof(key));
        send(fd, "+", 1, MSG_NOSIGNAL);
    } else if (session && !leased) {
        // Login is not usable until the native compositor takes ownership.
        // Its exit or a failed startup must not leave an unlocked collection.
        if (n == 1 && request[0] == 'T' && compositor(peer.pid) &&
            dup3(fd, STDIN_FILENO, O_CLOEXEC) == STDIN_FILENO) leased = 1;
    } else if (app && n > 0 && n <= (ssize_t)sizeof(request) && application(peer.pid) == app) {
        const int probe = request[0] == 'P';
        int count = operate(app, request, n);
        request[0] = count >= 0 ? '+' : count == -2 && app == DESK ? '?' : '-';
        explicit_bzero(value, sizeof(value));
        const long long now = boot_ms();
        const int bytes = count > 0 ? count+1 : 1;
        if (expired() || now < 0) stopping = 1;
        else if (send(fd, request, bytes, MSG_NOSIGNAL) == bytes && count >= 0 && !probe)
            deadline = now + KEYCHAIN_IDLE_MS;
    }
    explicit_bzero(request, sizeof(request));
}

static int lock_service(struct sockaddr_un *addr)
{
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return 1;
    if (connect(fd, (struct sockaddr *)addr, sizeof(*addr))) return errno != ENOENT && errno != ECONNREFUSED;
    struct pollfd p = {fd, POLLIN, 0};
    char ack;
    return send(fd, "L", 1, MSG_NOSIGNAL) != 1 || poll(&p, 1, 1200) != 1 ||
        recv(fd, &ack, 1, 0) != 1 || ack != '+';
}

static int listen_local(int server, struct sockaddr_un *addr)
{
    struct stat st;
    if (!lstat(addr->sun_path, &st) && S_ISSOCK(st.st_mode) && st.st_uid == getuid())
        unlink(addr->sun_path);
    if (bind(server, (struct sockaddr *)addr, sizeof(*addr))) return 0;
    if (!listen(server, 8)) return 1;
    unlink(addr->sun_path);
    return 0;
}

int main(int argc, char **argv)
{
    int gui = argc == 2 && !strcmp(argv[1], "open");
    leased = argc == 2 && !strcmp(argv[1], "resume");
    session = leased || (argc == 2 && !strcmp(argv[1], "login"));
    if (argc != 2 || (!gui && !session && strcmp(argv[1], "init") && strcmp(argv[1], "unlock")
                      && strcmp(argv[1], "passwd") && strcmp(argv[1], "lock"))) {
        fputs("Usage: planux-keychain open|init|unlock|passwd|lock (foreground; Ctrl+C to lock)\n", stderr);
        return 1;
    }
    umask(077);
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    const char *runtime = getenv("XDG_RUNTIME_DIR"), *home = getenv("HOME");
    struct stat st;
    if (!getuid() || prctl(PR_SET_DUMPABLE, 0) || !runtime || *runtime != '/' || !home || *home != '/'
        || lstat(runtime, &st) || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 077)
        || snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/planux-keychain.sock", runtime) >= (int)sizeof(addr.sun_path)) return 1;
    if (!strcmp(argv[1], "lock")) return lock_service(&addr);
    int change = !strcmp(argv[1], "passwd");
    if (chdir(home) || (mkdir(".planux-keychain", 0700) && errno != EEXIST)
        || lstat(".planux-keychain", &st) || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 077)
        || chdir(".planux-keychain") || flock(open(".", O_DIRECTORY | O_RDONLY | O_CLOEXEC), LOCK_EX | LOCK_NB)
        || mlock(key, sizeof(key)) || mlock(value, sizeof(value))) {
        fputs("Keychain unavailable or already running.\n", stderr);
        return 1;
    }
    int result = 1, server = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (server < 0) goto done;
    int create = !strcmp(argv[1], "init");
    if (gui || session) {
        create = lstat(FILE_NAME, &st) && errno == ENOENT;
        if (!listen_local(server, &addr)) goto done;
        if (gui) listener = server;
    }
    if (!unlock(create, change)) {
        if (gui || session) unlink(addr.sun_path);
        fputs("Cannot open keychain. Check mode, passphrase and vault integrity.\n", stderr);
        goto done;
    }
    if (change) { result = 0; goto done; }
    struct sigaction action = {.sa_handler = stop};
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
    if (!gui && !session && !listen_local(server, &addr)) goto done;
    const long long start = boot_ms();
    if (start < 0) { unlink(addr.sun_path); goto done; }
    deadline = start + (session ? SESSION_ATTACH_MS : KEYCHAIN_IDLE_MS);
    if (gui) {
        if (send(prompt, "+", 1, MSG_NOSIGNAL) != 1) { unlink(addr.sun_path); goto done; }
        close(prompt);
    }
    if (!session) fputs("Keychain unlocked. Ctrl+C to lock.\n", stderr);
    while (!stopping) {
        if (expired()) { stopping = 1; break; }
        struct pollfd p = {server, POLLIN, 0};
        if (poll(&p, 1, 500) <= 0) continue;
        int fd = accept(server, NULL, NULL);
        if (fd < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (fd < 0) break;
        handle(fd);
        close(fd);
    }
    unlink(addr.sun_path);
    result = !stopping;
done:
    explicit_bzero(key, sizeof(key));
    explicit_bzero(value, sizeof(value));
    return result;
}
