#define main privileged_entry
#include "system-logs.cpp"
#undef main
#include <cassert>
#include <string>

int main() {
    assert(privileged_entry(2, nullptr) == 64);
    int dir = open(".", O_DIRECTORY | O_RDONLY);
    assert(dir >= 0);
    auto put = [dir](const char *name, const std::string &text) {
        int fd = openat(dir, name, O_WRONLY | O_CREAT | O_EXCL, 0600);
        assert(fd >= 0 && write(fd, text.data(), text.size()) == ssize_t(text.size()));
        close(fd);
    };
    put("planux-system.log.2", "older\n");
    put("planux-system.log", "now\n");
    put("planux-system.log.8", "ignored");
    put("planux-rdp.log", "private");
    put("planux-rdp.log.1", "test");
    FILE *out = tmpfile();
    assert(out && !snapshot(dir, getuid(), out));
    rewind(out);
    char buf[128];
    size_t n = fread(buf, 1, sizeof buf, out);
    assert(std::string(buf, n) == "10 11\nolder\nnow\n");
    assert(!symlink("planux-rdp.log", "planux-system.log.1"));
    assert(snapshot(dir, getuid(), out));
    assert(!unlink("planux-system.log.1"));
    assert(!link("planux-rdp.log", "planux-system.log.1"));
    assert(snapshot(dir, getuid(), out));
    assert(!unlink("planux-system.log.1"));
    put("planux-system.log.1", std::string(2097153, 'x'));
    assert(snapshot(dir, getuid(), out));
    fclose(out);
    close(dir);
}
