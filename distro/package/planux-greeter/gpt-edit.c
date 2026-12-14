/* Stage the reviewed removals and both new entries before writing GPT once.
 * The installer passes an already opened device as stdin, never a UI path. */
#include <libfdisk/libfdisk.h>
#include <linux/fs.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define ESP_TYPE "c12a7328-f81f-11d2-ba4b-00a0c93ec93b"
#define ROOT_TYPE "0fc63daf-8483-4772-8e79-3d69d8477de4"

static uint64_t number(const char *s)
{
    char *end = NULL;
    errno = 0;
    unsigned long long n = strtoull(s, &end, 10);
    if (errno || !*s || *s == '-' || *end || !n)
        exit(2);
    return n;
}

static int matches(struct fdisk_context *ctx, size_t slot, const char *id,
                   uint64_t start, uint64_t size)
{
    struct fdisk_partition *p = NULL;
    if (fdisk_get_partition(ctx, slot, &p))
        return 0;
    const char *uuid = fdisk_partition_get_uuid(p);
    int ok = uuid && !strcasecmp(uuid, id) && fdisk_partition_get_start(p) == start
             && fdisk_partition_get_size(p) == size;
    fdisk_unref_partition(p);
    return ok;
}

static int add(struct fdisk_context *ctx, const char *kind, const char *name,
               const char *id, uint64_t start, uint64_t size)
{
    struct fdisk_partition *p = fdisk_new_partition();
    struct fdisk_parttype *type = fdisk_label_parse_parttype(fdisk_get_label(ctx, NULL), kind);
    size_t slot;
    int ok = p && type && !fdisk_partition_partno_follow_default(p, 1)
        && !fdisk_partition_set_start(p, start) && !fdisk_partition_set_size(p, size)
        && !fdisk_partition_size_explicit(p, 1) && !fdisk_partition_set_type(p, type)
        && !fdisk_partition_set_name(p, name) && !fdisk_partition_set_uuid(p, id)
        && !fdisk_add_partition(ctx, p, &slot) && matches(ctx, slot, id, start, size);
    fdisk_unref_parttype(type);
    fdisk_unref_partition(p);
    return ok;
}

static int stage(struct fdisk_context *ctx, int argc, char **argv)
{
    /* mode, diskseq, sector size, disk UUID, start, root length, new UUIDs,
     * then one (1-based partition number, UUID, start, length) per removal. */
    uint64_t sector = number(argv[3]), start = number(argv[5]), length = number(argv[6]);
    if (!fdisk_is_label(ctx, GPT) || (sector != 512 && sector != 4096)
        || fdisk_get_sector_size(ctx) != sector || fdisk_verify_disklabel(ctx))
        return 0;
    char *id = NULL;
    int same = !fdisk_get_disklabel_id(ctx, &id) && id && !strcasecmp(id, argv[4]);
    free(id);
    if (!same)
        return 0;
    for (int i = 9; i < argc; i += 4) {
        size_t slot = number(argv[i]) - 1;
        if (slot >= fdisk_get_npartitions(ctx) ||
            !matches(ctx, slot, argv[i+1], number(argv[i+2]), number(argv[i+3])) ||
            fdisk_delete_partition(ctx, slot))
            return 0;
    }
    uint64_t esp = 512ULL * 1024 * 1024 / sector;
    return start <= UINT64_MAX - esp &&
           add(ctx, ESP_TYPE, "Planux-EFI", argv[7], start, esp) &&
           add(ctx, ROOT_TYPE, "Planux-Root", argv[8], start + esp, length) &&
           !fdisk_verify_disklabel(ctx);
}

int main(int argc, char **argv)
{
    if (argc < 13 || (argc - 9) % 4)
        return 2;
    int apply = !strcmp(argv[1], "--apply");
    struct stat st;
    uint64_t seq;
    if ((!apply && strcmp(argv[1], "--check")) || fstat(STDIN_FILENO, &st) ||
        (apply && !S_ISBLK(st.st_mode)) || flock(STDIN_FILENO, LOCK_EX | LOCK_NB))
        return 1;
    if (S_ISBLK(st.st_mode) && (ioctl(STDIN_FILENO, BLKGETDISKSEQ, &seq) || seq != number(argv[2])))
        return 1;
    struct fdisk_context *ctx = fdisk_new_context();
    if (!ctx)
        return 1;
    fdisk_disable_dialogs(ctx, 1);
    fdisk_enable_wipe(ctx, 0);
    int ok = !fdisk_assign_device_by_fd(ctx, STDIN_FILENO, "/proc/self/fd/0", !apply)
             && stage(ctx, argc, argv);
    if (ok && apply)
        ok = !fdisk_write_disklabel(ctx) && !fsync(STDIN_FILENO) && !fdisk_reread_partition_table(ctx);
    fdisk_unref_context(ctx);
    return ok ? 0 : 1;
}
