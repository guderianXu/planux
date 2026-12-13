// Read-only aggregate sizes. No caller-controlled paths, filenames or subprocesses.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

struct Usage {
    std::set<std::pair<dev_t, ino_t>> visited;
    unsigned long long bytes = 0;
    bool partial = false;
    void walk(int fd, dev_t device, unsigned depth) {
        DIR *dir = fdopendir(fd);
        if (!dir) { close(fd); partial = true; return; }
        for (;;) {
            errno = 0;
            auto *entry = readdir(dir);
            if (!entry) { if (errno) partial = true; break; }
            const char *name = entry->d_name;
            if (name[0]=='.' && (!name[1] || (name[1]=='.' && !name[2]))) continue;
            struct stat st{};
            if (fstatat(fd,name,&st,AT_SYMLINK_NOFOLLOW)) { partial = true; continue; }
            if (st.st_dev != device || !(S_ISREG(st.st_mode) || S_ISDIR(st.st_mode))) continue;
            if ((S_ISDIR(st.st_mode) || st.st_nlink>1) && !visited.emplace(st.st_dev,st.st_ino).second) continue;
            if (S_ISREG(st.st_mode)) { bytes += st.st_blocks * 512ULL; continue; }
            if (depth>=64) { partial = true; continue; }
            int child = openat(fd,name,O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
            struct stat check{};
            if (child<0 || fstat(child,&check) || check.st_dev!=device || check.st_ino!=st.st_ino) {
                if (child>=0) close(child);
                partial = true;
                continue;
            }
            walk(child,device,depth+1);
        }
        closedir(dir);
    }
    long long measure(const char *path) {
        bytes = 0;
        int fd = open(path,O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
        if (fd<0) { if (errno!=ENOENT) partial=true; return -1; }
        struct stat root{};
        if (fstat(fd,&root)) { close(fd); partial=true; return -1; }
        visited.emplace(root.st_dev,root.st_ino);
        walk(fd,root.st_dev,0);
        return static_cast<long long>(bytes);
    }
};
int main(int argc, char **) {
    if (argc!=1 || geteuid()!=0) return 1;
    alarm(30);
    Usage usage;
    const auto logs=usage.measure("/var/log");
    const auto cache=usage.measure("/var/cache");
    std::printf("{\"logs\":%lld,\"cache\":%lld,\"partial\":%s}\n",logs,cache,usage.partial?"true":"false");
}
