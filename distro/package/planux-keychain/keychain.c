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
static long long boot_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_BOOTTIME, &now)) return -1;
    return now.tv_sec * 1000LL + now.tv_nsec / 1000000;
}
static int expired(void)
{
    long long now = boot_ms();
    return now < 0 || now >= deadline;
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

static int derive(int confirm)
{
    char password[512] = {0};
    int ok = !EVP_read_pw_string(password, sizeof(password), confirm ? "New keychain passphrase: " : "Keychain passphrase: ", confirm)
        && strlen(password) >= 12 && strlen(password) < sizeof(password)-1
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
    if (op == 'G') return -1;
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
    } else if (app && n > 0 && n <= (ssize_t)sizeof(request) && application(peer.pid) == app) {
        const int probe = request[0] == 'P';
        int count = operate(app, request, n);
        request[0] = count >= 0 ? '+' : '-';
        explicit_bzero(value, sizeof(value));
        const long long now = boot_ms();
        const int bytes = count > 0 ? count+1 : 1;
        if (now < 0 || now >= deadline) stopping = 1;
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

int main(int argc, char **argv)
{
    if (argc != 2 || (strcmp(argv[1], "init") && strcmp(argv[1], "unlock")
                      && strcmp(argv[1], "passwd") && strcmp(argv[1], "lock"))) {
        fputs("Usage: planux-keychain init|unlock|passwd|lock (foreground; Ctrl+C to lock)\n", stderr);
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
        || chdir(".planux-keychain") || flock(open(".", O_DIRECTORY | O_RDONLY), LOCK_EX | LOCK_NB)
        || mlock(key, sizeof(key)) || mlock(value, sizeof(value))) {
        fputs("Keychain unavailable or already running.\n", stderr);
        return 1;
    }
    int result = 1, server = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (server < 0 || !unlock(!strcmp(argv[1], "init"), change)) {
        fputs("Cannot open keychain. Check mode, passphrase (12+ bytes) and vault integrity.\n", stderr);
        goto done;
    }
    if (change) { result = 0; goto done; }
    struct sigaction action = {.sa_handler = stop};
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
    if (!lstat(addr.sun_path, &st) && S_ISSOCK(st.st_mode) && st.st_uid == getuid()) unlink(addr.sun_path);
    if (bind(server, (struct sockaddr *)&addr, sizeof(addr)) || listen(server, 8)) goto done;
    const long long start = boot_ms();
    if (start < 0) { unlink(addr.sun_path); goto done; }
    deadline = start + KEYCHAIN_IDLE_MS;
    fputs("Keychain unlocked. Ctrl+C to lock.\n", stderr);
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
