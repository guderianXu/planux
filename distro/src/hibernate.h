#ifndef PLANUX_HIBERNATE_H
#define PLANUX_HIBERNATE_H

#include "power.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/fiemap.h>
#include <linux/fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/swap.h>
#include <sys/sysmacros.h>
#include <unistd.h>

// The slot updater owns these paths on the physical ext4 root. A file's
// resume offset is a physical page index, not a byte offset or a file offset.
#define RESUME_FILE "/.planux-hibernate/swap"
#define RESUME_DEFAULT "/.planux-hibernate/confirmed"

struct resume_target {
    dev_t device;
    uint64_t offset;
    char slot[17];
};

static int power_parse_u64(const char *value, uint64_t *result)
{
    if (!*value || value[strspn(value, "0123456789")]) return 0;
    errno = 0;
    *result = strtoull(value, NULL, 10);
    return !errno;
}

static const char *resume_target(struct resume_target *target)
{
    char line[4096], *save;
    int configured = 0, offsets = 0;
    uint64_t boot_offset = 0;
    *target = (struct resume_target){0};
    if (power_read("/proc/cmdline", line, sizeof(line)) || strlen(line) == sizeof(line) - 1)
        return "cannot verify boot options";
    for (char *arg = strtok_r(line, " \t", &save); arg; arg = strtok_r(NULL, " \t", &save)) {
        if (!strcmp(arg, "--")) break;
        if (!strcmp(arg, "noresume") || !strcmp(arg, "hibernate=noresume") ||
            !strcmp(arg, "hibernate=no")) return "resume disabled at boot";
        if (!strncmp(arg, "resume=", 7) && arg[7]) ++configured;
        if (!strncmp(arg, "resume_offset=", 14)) {
            if (++offsets > 1 || !power_parse_u64(arg + 14, &boot_offset))
                return "invalid boot resume offset";
        }
        const char prefix[] = "init=/.planux-updates/";
        if (!strncmp(arg, prefix, sizeof(prefix) - 1)) {
            const char *id = arg + sizeof(prefix) - 1;
            if (strspn(id, "0123456789abcdef") == 16 && !strcmp(id + 16, "/boot"))
                memcpy(target->slot, id, 16);
        }
    }
    unsigned int major_id, minor_id;
    char extra;
    if (power_read("/sys/power/resume", line, sizeof(line)) ||
        sscanf(line, "%u:%u%c", &major_id, &minor_id, &extra) != 2 || !major_id)
        return "no kernel resume device";
    target->device = makedev(major_id, minor_id);
    if (power_read("/sys/power/resume_offset", line, sizeof(line)) ||
        !power_parse_u64(line, &target->offset) || boot_offset != target->offset)
        return "resume offset differs from boot";
    if (target->offset && (configured != 1 || !target->slot[0]))
        return "missing slot or file resume options";
    return NULL;
}

static int resume_file_identity(const struct stat *st, const struct resume_target *target)
{
    return S_ISREG(st->st_mode) && (st->st_mode & 07777) == 0600 &&
           !st->st_uid && st->st_nlink == 1 && st->st_dev == target->device &&
           st->st_size > 0;
}

static int file_header_matches(int fd, uint64_t offset)
{
    struct {
        struct fiemap map;
        struct fiemap_extent extent;
    } query = {0};
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0 || !offset) return 0;
    query.map.fm_length = (uint64_t)page;
    query.map.fm_extent_count = 1;
    if (ioctl(fd, FS_IOC_FIEMAP, &query.map) || query.map.fm_mapped_extents != 1)
        return 0;
    const struct fiemap_extent *extent = &query.extent;
    return !extent->fe_logical && extent->fe_length >= (uint64_t)page &&
           !(extent->fe_flags & ~FIEMAP_EXTENT_LAST) &&
           !(extent->fe_physical % page) && extent->fe_physical / page == offset;
}

static int verified_resume_file(const struct resume_target *target, struct stat *st)
{
    int fd = open(RESUME_FILE, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return 0;
    int valid = !fstat(fd, st) && resume_file_identity(st, target) &&
                file_header_matches(fd, target->offset);
    close(fd);
    return valid;
}

static const char *active_resume_swap(const struct resume_target *target)
{
    FILE *swaps = fopen("/proc/swaps", "r");
    if (!swaps) return "cannot read active swap list";
    char line[512], path[256], type[16];
    const char *reason = "no matching active swap";
    while (fgets(line, sizeof(line), swaps)) {
        struct stat st;
        uint64_t size, used;
        if (sscanf(line, "%255s %15s %" SCNu64 " %" SCNu64, path, type, &size, &used) != 4)
            continue;
        if (!target->offset) {
            if (strcmp(type, "partition") || stat(path, &st) ||
                !S_ISBLK(st.st_mode) || st.st_rdev != target->device) continue;
        } else {
            if (strcmp(type, "file") || strcmp(path, RESUME_FILE)) continue;
            // Only the privileged transition needs access to the swap header.
            // An unprivileged doctor can still verify the file's metadata.
            if (geteuid() == 0 ? !verified_resume_file(target, &st) :
                (lstat(path, &st) || !resume_file_identity(&st, target))) {
                reason = "swap file identity or physical offset changed";
                break;
            }
            char expected[160], actual[160];
            snprintf(expected, sizeof(expected), "%s %" PRIu64 " %ju %jd", target->slot,
                     target->offset, (uintmax_t)st.st_ino, (intmax_t)st.st_size);
            if (power_read(RESUME_DEFAULT, actual, sizeof(actual)) || strcmp(actual, expected)) {
                reason = "file resume awaits a confirmed default boot entry";
                break;
            }
        }
        reason = used < size ? NULL : "resume swap full";
        break;
    }
    fclose(swaps);
    return reason;
}

#endif
