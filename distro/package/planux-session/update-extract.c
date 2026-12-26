/* Read an authenticated, private copy of the Planux ext4 partition without
 * loop devices or mounting the installer. Destination must be empty/private. */
#define _GNU_SOURCE
#include <errno.h>
#include <err.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <ext2fs/ext2fs.h>

static ext2_filsys fs;
static int preview;
static char **links;

static void check(errcode_t rc, const char *where)
{
    if (rc) errx(1, "%s: ext2fs error %ld", where, (long)rc);
}

static int attribute(char *name, char *value, size_t len, void *path)
{
    if (lsetxattr(path, name, value, len, 0)) err(1, "%s: %s", (char *)path, name);
    return 0;
}

static void read_file(ext2_ino_t ino, unsigned long long size, int fd, char *link)
{
    ext2_file_t file;
    check(ext2fs_file_open(fs, ino, 0, &file), "open inode");
    char buf[65536];
    while (size) {
        unsigned n;
        check(ext2fs_file_read(file, buf, size < sizeof buf ? size : sizeof buf, &n), "read inode");
        if (!n || n > size) errx(1, "invalid inode length");
        if (link) {
            memcpy(link, buf, n);
            link += n;
        } else {
            for (unsigned i = 0; i < n;) {
                ssize_t w = write(fd, buf + i, n - i);
                if (w <= 0) err(1, "write");
                i += w;
            }
        }
        size -= n;
    }
    check(ext2fs_file_close(file), "close inode");
}

static int visit(ext2_ino_t parent, int entry, struct ext2_dir_entry *de,
                 int off, int blocksize, char *buf, void *data)
{
    (void)parent; (void)entry; (void)off; (void)blocksize; (void)buf;
    const char *prefix = data;
    int n = ext2fs_dirent_name_len(de);
    if (n <= 0 || n > NAME_MAX || memchr(de->name, '/', n) || memchr(de->name, 0, n))
        errx(1, "invalid name");
    char name[NAME_MAX + 1], path[PATH_MAX];
    memcpy(name, de->name, n);
    name[n] = 0;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 0;
    if (!*prefix && strcmp(name, "usr") && strcmp(name, "bin") && strcmp(name, "lib")
            && strcmp(name, "sbin") && strcmp(name, "libexec") && strcmp(name, "etc")
            && strcmp(name, "var") && strcmp(name, "opt")) return 0;
    int len = snprintf(path, sizeof path, "%s%s%s", prefix, *prefix ? "/" : "", name);
    if (len < 0 || len >= (int)sizeof path) errx(1, "path too long");
    ext2_ino_t ino = de->inode;
    if (!ino || ino > fs->super->s_inodes_count) errx(1, "bad inode");
    struct ext2_inode inode;
    check(ext2fs_read_inode(fs, ino, &inode), path);
    mode_t mode = inode.i_mode;
    if (S_ISDIR(mode)) {
        if (mkdir(path, 0700)) err(1, "%s", path);
        check(ext2fs_dir_iterate2(fs, ino, 0, NULL, visit, path), path);
    } else if (S_ISREG(mode)) {
        if (links[ino]) {
            if (link(links[ino], path)) err(1, "%s", path);
            return 0;
        }
        if (inode.i_links_count > 1 && !(links[ino] = strdup(path))) err(1, "strdup");
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (fd < 0) err(1, "%s", path);
        read_file(ino, EXT2_I_SIZE(&inode), fd, NULL);
        if (close(fd)) err(1, "%s", path);
    } else if (S_ISLNK(mode)) {
        char target[PATH_MAX];
        if (!inode.i_size || inode.i_size >= sizeof target) errx(1, "bad symlink");
        if (ext2fs_is_fast_symlink(&inode))
            memcpy(target, inode.i_block, inode.i_size);
        else read_file(ino, inode.i_size, -1, target);
        target[inode.i_size] = 0;
        if (strlen(target) != inode.i_size || symlink(target, path)) err(1, "%s", path);
    } else errx(1, "unexpected special file: %s", path);

    if (!preview && lchown(path, inode_uid(inode), inode_gid(inode))) err(1, "%s", path);
    if (!S_ISLNK(mode) && chmod(path, mode & (preview ? 0777 : 07777))) err(1, "%s", path);
    if (!preview) {
        struct ext2_xattr_handle *x;
        check(ext2fs_xattrs_open(fs, ino, &x), path);
        check(ext2fs_xattrs_read(x), path);
        check(ext2fs_xattrs_iterate(x, attribute, path), path);
        check(ext2fs_xattrs_close(&x), path);
    }
    struct timespec ts[2] = {{inode.i_atime, 0}, {inode.i_mtime, 0}};
    if (utimensat(AT_FDCWD, path, ts, AT_SYMLINK_NOFOLLOW)) err(1, "%s", path);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 4 || (strcmp(argv[3], "--preview") && strcmp(argv[3], "--system")))
        errx(2, "usage: planux-update-extract IMAGE NEW_DIRECTORY --preview|--system");
    preview = !strcmp(argv[3], "--preview");
    if (!preview && geteuid()) errx(1, "root required");
    umask(077);
    /* Fixed GPT layout from build-uefi.sh, checked by the caller. */
    check(ext2fs_open2(argv[1], "offset=68157440", EXT2_FLAG_64BITS, 0, 0, unix_io_manager, &fs), "open image");
    if (fs->super->s_inodes_count > 4000000) errx(1, "too many inodes");
    links = calloc(fs->super->s_inodes_count + 1, sizeof *links);
    if (!links) err(1, "calloc");
    if (mkdir(argv[2], 0700) || chdir(argv[2])) err(1, "destination");
    check(ext2fs_dir_iterate2(fs, EXT2_ROOT_INO, 0, NULL, visit, ""), "root");
    check(ext2fs_close(fs), "close");
    return 0;
}
