#include "common.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char *base_name(const char *path)
{
    size_t end = strlen(path);
    while (end > 1 && path[end - 1] == '/') end--;
    size_t start = end;
    while (start > 0 && path[start - 1] != '/') start--;
    if (start == end) return strdup("/");
    return strndup(path + start, end - start);
}

static int copy_file(const char *source, const char *target, mode_t mode)
{
    struct stat src, dst;
    if (stat(source, &src) < 0)
        return report_errno(source);
    if (stat(target, &dst) == 0 && src.st_dev == dst.st_dev &&
        src.st_ino == dst.st_ino) {
        fprintf(stderr, "cp: %s and %s are the same file\n", source, target);
        return 1;
    }
    int input = open(source, O_RDONLY);
    if (input < 0) return report_errno(source);
    int output = open(target, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW,
                      mode & 0777);
    if (output < 0) {
        int status = report_errno(target);
        close(input);
        return status;
    }
    char buffer[65536];
    int status = 0;
    for (;;) {
        ssize_t count = read(input, buffer, sizeof(buffer));
        if (count == 0) break;
        if (count < 0 && errno == EINTR) continue;
        if (count < 0 || write_all(output, buffer, (size_t)count) < 0) {
            perror("cp: transfer");
            status = 1;
            break;
        }
    }
    if (fchmod(output, mode & 0777) < 0) {
        perror(target);
        status = 1;
    }
    if (close(output) < 0) {
        perror(target);
        status = 1;
    }
    if (close(input) < 0) {
        perror(source);
        status = 1;
    }
    return status;
}

static int copy_path(const char *source, const char *target, int recursive)
{
    struct stat st, existing;
    if (lstat(source, &st) < 0)
        return report_errno(source);
    if (S_ISLNK(st.st_mode)) {
        char link[PATH_MAX + 1];
        ssize_t size = readlink(source, link, PATH_MAX);
        if (size < 0) return report_errno(source);
        link[size] = '\0';
        if (lstat(target, &existing) == 0) {
            if (S_ISDIR(existing.st_mode)) {
                fprintf(stderr, "cp: cannot replace directory %s\n", target);
                return 1;
            }
            if (unlink(target) < 0) return report_errno(target);
        }
        if (symlink(link, target) < 0) return report_errno(target);
        return 0;
    }
    if (S_ISREG(st.st_mode))
        return copy_file(source, target, st.st_mode);
    if (!S_ISDIR(st.st_mode) || !recursive) {
        fprintf(stderr, "cp: %s: unsupported file or directory (use -r)\n",
                source);
        return 1;
    }
    if (lstat(target, &existing) == 0) {
        if (!S_ISDIR(existing.st_mode)) {
            fprintf(stderr, "cp: %s: not a directory\n", target);
            return 1;
        }
    } else if (mkdir(target, st.st_mode & 0777) < 0) {
        return report_errno(target);
    }
    DIR *dir = opendir(source);
    if (!dir) return report_errno(source);
    int status = 0;
    struct dirent *entry;
    errno = 0;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0) continue;
        char *from = join_path(source, entry->d_name);
        char *to = join_path(target, entry->d_name);
        if (!from || !to) {
            perror("cp: malloc");
            status = 1;
        } else {
            status |= copy_path(from, to, recursive);
        }
        free(from);
        free(to);
        errno = 0;
    }
    if (errno != 0) status |= report_errno(source);
    if (closedir(dir) < 0) status |= report_errno(source);
    return status;
}

static int target_within_source(const char *source, const char *target)
{
    char *from = realpath(source, NULL);
    if (!from) return 0;
    char *to = realpath(target, NULL);
    if (!to) {
        char *copy = strdup(target);
        if (copy) {
            char *slash = strrchr(copy, '/');
            if (slash) {
                if (slash == copy) slash[1] = '\0';
                else *slash = '\0';
            } else {
                strcpy(copy, ".");
            }
            to = realpath(copy, NULL);
            free(copy);
        }
    }
    int inside = 0;
    if (to) {
        size_t length = strlen(from);
        inside = strcmp(from, "/") == 0 || strcmp(from, to) == 0 ||
                 (strncmp(from, to, length) == 0 && to[length] == '/');
    }
    free(from);
    free(to);
    return inside;
}

int cmd_cp(int argc, char **argv)
{
    int recursive = 0, opt;
    opterr = 0;
    while ((opt = getopt(argc, argv, "rR")) != -1) {
        if (opt == 'r' || opt == 'R') recursive = 1;
        else {
            fprintf(stderr, "cp: usage: cp [-r] source... target\n");
            return 2;
        }
    }
    if (argc - optind < 2) {
        fprintf(stderr, "cp: usage: cp [-r] source... target\n");
        return 2;
    }
    const char *destination = argv[argc - 1];
    struct stat dst;
    int dst_is_dir = stat(destination, &dst) == 0 && S_ISDIR(dst.st_mode);
    if (argc - optind > 2 && !dst_is_dir) {
        fprintf(stderr, "cp: target must be a directory\n");
        return 1;
    }
    int status = 0;
    for (int i = optind; i < argc - 1; i++) {
        char *name = dst_is_dir ? base_name(argv[i]) : NULL;
        char *target = dst_is_dir ? join_path(destination, name ? name : "") :
                                    strdup(destination);
        free(name);
        if (!target) {
            perror("cp: malloc");
            status = 1;
            continue;
        }
        struct stat st;
        if (recursive && lstat(argv[i], &st) == 0 && S_ISDIR(st.st_mode) &&
            target_within_source(argv[i], target)) {
            fprintf(stderr, "cp: cannot copy %s into itself\n", argv[i]);
            status = 1;
        } else {
            status |= copy_path(argv[i], target, recursive);
        }
        free(target);
    }
    return status;
}
