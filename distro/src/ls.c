#include "common.h"

#include <dirent.h>
#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void mode_text(mode_t mode, char out[11])
{
    out[0] = S_ISDIR(mode) ? 'd' : S_ISLNK(mode) ? 'l' :
             S_ISCHR(mode) ? 'c' : S_ISBLK(mode) ? 'b' :
             S_ISFIFO(mode) ? 'p' : S_ISSOCK(mode) ? 's' : '-';
    const mode_t bits[] = {S_IRUSR, S_IWUSR, S_IXUSR, S_IRGRP, S_IWGRP,
                           S_IXGRP, S_IROTH, S_IWOTH, S_IXOTH};
    const char chars[] = "rwxrwxrwx";
    for (int i = 0; i < 9; i++)
        out[i + 1] = (mode & bits[i]) ? chars[i] : '-';
    out[10] = '\0';
}

static const char *entry_color(mode_t mode)
{
    if (S_ISDIR(mode)) return "\033[1;34m";
    if (S_ISLNK(mode)) return "\033[1;36m";
    if (S_ISREG(mode) && (mode & 0111)) return "\033[1;32m";
    if (S_ISCHR(mode) || S_ISBLK(mode) || S_ISFIFO(mode))
        return "\033[1;33m";
    if (S_ISSOCK(mode)) return "\033[1;35m";
    return NULL;
}

static int print_entry(const char *path, const char *name, int detailed,
                       int color)
{
    struct stat st;
    if (lstat(path, &st) < 0)
        return report_errno(path);
    if (detailed) {
        char mode[11], when[32] = "?";
        struct tm tm;
        mode_text(st.st_mode, mode);
        if (localtime_r(&st.st_mtime, &tm))
            strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &tm);
        printf("%s %3lu %5lu %5lu %10lld %s ", mode,
               (unsigned long)st.st_nlink, (unsigned long)st.st_uid,
               (unsigned long)st.st_gid, (long long)st.st_size, when);
    }
    const char *escape = color ? entry_color(st.st_mode) : NULL;
    if (escape) fputs(escape, stdout);
    fputs(name, stdout);
    if (escape) fputs("\033[0m", stdout);
    if (detailed && S_ISLNK(st.st_mode)) {
        char target[PATH_MAX + 1];
        ssize_t size = readlink(path, target, PATH_MAX);
        if (size >= 0) {
            target[size] = '\0';
            printf(" -> %s", target);
        }
    }
    putchar('\n');
    return 0;
}

static int list_path(const char *path, int all, int detailed, int color)
{
    struct stat st;
    if (lstat(path, &st) < 0)
        return report_errno(path);
    if (!S_ISDIR(st.st_mode))
        return print_entry(path, path, detailed, color);

    struct dirent **entries = NULL;
    int count = scandir(path, &entries, NULL, alphasort);
    if (count < 0)
        return report_errno(path);
    int status = 0;
    for (int i = 0; i < count; i++) {
        const char *name = entries[i]->d_name;
        if (all || name[0] != '.') {
            char *child = join_path(path, name);
            if (!child) {
                perror("ls: malloc");
                status = 1;
            } else {
                status |= print_entry(child, name, detailed, color);
                free(child);
            }
        }
        free(entries[i]);
    }
    free(entries);
    return status;
}

int cmd_ls(int argc, char **argv)
{
    static const struct option options[] = {
        {"color", optional_argument, NULL, 'C'},
        {NULL, 0, NULL, 0}
    };
    int all = 0, detailed = 0, color_mode = 1, opt;
    opterr = 0;
    while ((opt = getopt_long(argc, argv, "al1", options, NULL)) != -1) {
        if (opt == 'a') all = 1;
        else if (opt == 'l') detailed = 1;
        else if (opt == 'C') {
            if (!optarg || strcmp(optarg, "always") == 0) color_mode = 2;
            else if (strcmp(optarg, "auto") == 0) color_mode = 1;
            else if (strcmp(optarg, "never") == 0) color_mode = 0;
            else {
                fprintf(stderr, "ls: color must be auto, always, or never\n");
                return 2;
            }
        } else if (opt != '1') {
            fprintf(stderr, "ls: usage: ls [-al1] [--color[=auto|always|never]] [path ...]\n");
            return 2;
        }
    }
    const char *term = getenv("TERM");
    int color = color_mode == 2 ||
        (color_mode == 1 && isatty(STDOUT_FILENO) && !getenv("NO_COLOR") &&
         (!term || strcmp(term, "dumb") != 0));
    if (optind == argc)
        return list_path(".", all, detailed, color);
    int status = 0;
    for (int i = optind; i < argc; i++) {
        if (argc - optind > 1)
            printf("%s:\n", argv[i]);
        status |= list_path(argv[i], all, detailed, color);
        if (i + 1 < argc)
            putchar('\n');
    }
    return status;
}
