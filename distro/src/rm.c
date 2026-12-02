#include "common.h"

#include <dirent.h>
#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int remove_path(const char *path, int recursive, int force)
{
    struct stat st;
    if (lstat(path, &st) < 0) {
        if (force && errno == ENOENT) return 0;
        return report_errno(path);
    }
    if (!S_ISDIR(st.st_mode))
        return unlink(path) < 0 ? report_errno(path) : 0;
    if (!recursive) {
        fprintf(stderr, "rm: %s: is a directory (use -r)\n", path);
        return 1;
    }
    char *resolved = realpath(path, NULL);
    if (resolved && strcmp(resolved, "/") == 0) {
        fprintf(stderr, "rm: refusing to remove /\n");
        free(resolved);
        return 1;
    }
    free(resolved);
    DIR *dir = opendir(path);
    if (!dir) return report_errno(path);
    int status = 0;
    struct dirent *entry;
    errno = 0;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0) continue;
        char *child = join_path(path, entry->d_name);
        if (!child) {
            perror("rm: malloc");
            status = 1;
        } else {
            status |= remove_path(child, recursive, force);
            free(child);
        }
        errno = 0;
    }
    if (errno != 0) status |= report_errno(path);
    if (closedir(dir) < 0) status |= report_errno(path);
    if (rmdir(path) < 0) status |= report_errno(path);
    return status;
}

int cmd_rm(int argc, char **argv)
{
    int recursive = 0, force = 0, opt;
    opterr = 0;
    while ((opt = getopt(argc, argv, "rRf")) != -1) {
        if (opt == 'r' || opt == 'R') recursive = 1;
        else if (opt == 'f') force = 1;
        else {
            fprintf(stderr, "rm: usage: rm [-rf] path...\n");
            return 2;
        }
    }
    if (optind == argc && !force) {
        fprintf(stderr, "rm: missing path\n");
        return 2;
    }
    int status = 0;
    for (int i = optind; i < argc; i++)
        status |= remove_path(argv[i], recursive, force);
    return status;
}
