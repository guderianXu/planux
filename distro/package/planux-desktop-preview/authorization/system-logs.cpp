// No arguments or caller-supplied paths. Pin files across rotation, then emit
// two byte counts and the system records in chronological order.
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static int snapshot(int dir, uid_t owner, FILE *out)
{
    struct Part { int fd; off_t length; } parts[8];
    int count = 0;
    long long sizes[2]{};
    for (int rdp = 0; rdp < 2; ++rdp) {
        for (int i = 7; i >= 0; --i) {
            static constexpr const char *suffix[]{"", ".1", ".2", ".3", ".4", ".5", ".6", ".7"};
            char name[48];
            snprintf(name, sizeof name, "planux-%s.log%s", rdp ? "rdp" : "system",
                     suffix[i]);
            int fd = openat(dir, name, (rdp ? O_PATH : O_RDONLY) | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                if (errno == ENOENT) continue;
                return 1;
            }
            struct stat st{};
            if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != owner || st.st_nlink != 1
                || (st.st_mode & 0022) || (!rdp && st.st_size > 2097152)) return 1;
            sizes[rdp] += st.st_size;
            if (rdp) close(fd);
            else parts[count++] = {fd, st.st_size};
        }
    }
    fprintf(out, "%lld %lld\n", sizes[0], sizes[1]);
    for (int i = 0; i < count; ++i) {
        auto &part = parts[i];
        while (part.length) {
            char buf[16384];
            ssize_t n = read(part.fd, buf, std::min<off_t>(part.length, sizeof buf));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0 || fwrite(buf, 1, n, out) != size_t(n)) return 1;
            part.length -= n;
        }
        close(part.fd);
    }
    return fflush(out) != 0;
}

int main(int argc, char **)
{
    if (argc != 1) return 64;
    int dir = open("/var/log", O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_RDONLY);
    struct stat st{};
    if (dir < 0 || fstat(dir, &st) || st.st_uid || (st.st_mode & 0022)) return 1;
    return snapshot(dir, 0, stdout);
}
