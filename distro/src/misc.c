#include "common.h"
#include "power.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

static int stream_to_stdout(int fd)
{
    char buffer[65536];
    for (;;) {
        ssize_t size = read(fd, buffer, sizeof(buffer));
        if (size == 0) return 0;
        if (size < 0 && errno == EINTR) continue;
        if (size < 0 || write_all(STDOUT_FILENO, buffer, (size_t)size) < 0) {
            perror("cat");
            return 1;
        }
    }
}

int cmd_cat(int argc, char **argv)
{
    if (argc == 1) return stream_to_stdout(STDIN_FILENO);
    int status = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-") == 0) {
            status |= stream_to_stdout(STDIN_FILENO);
            continue;
        }
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0) {
            status |= report_errno(argv[i]);
            continue;
        }
        status |= stream_to_stdout(fd);
        if (close(fd) < 0) status |= report_errno(argv[i]);
    }
    return status;
}

static int mkdir_parents(const char *path)
{
    char *copy = strdup(path);
    if (!copy) return report_errno("mkdir: malloc");
    size_t length = strlen(copy);
    for (size_t i = 1; i <= length; i++) {
        if (copy[i] != '/' && copy[i] != '\0') continue;
        char saved = copy[i];
        copy[i] = '\0';
        if (copy[0] && mkdir(copy, 0777) < 0 && errno != EEXIST) {
            int status = report_errno(copy);
            free(copy);
            return status;
        }
        if (copy[0]) {
            struct stat st;
            if (stat(copy, &st) < 0 || !S_ISDIR(st.st_mode)) {
                fprintf(stderr, "mkdir: %s: not a directory\n", copy);
                free(copy);
                return 1;
            }
        }
        copy[i] = saved;
    }
    free(copy);
    return 0;
}

int cmd_mkdir(int argc, char **argv)
{
    int parents = 0, opt;
    opterr = 0;
    while ((opt = getopt(argc, argv, "p")) != -1) {
        if (opt == 'p') parents = 1;
        else {
            fprintf(stderr, "mkdir: usage: mkdir [-p] path...\n");
            return 2;
        }
    }
    if (optind == argc) {
        fprintf(stderr, "mkdir: missing path\n");
        return 2;
    }
    int status = 0;
    for (int i = optind; i < argc; i++) {
        if (parents) status |= mkdir_parents(argv[i]);
        else if (mkdir(argv[i], 0777) < 0) status |= report_errno(argv[i]);
    }
    return status;
}

int cmd_pwd(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        fprintf(stderr, "pwd: no arguments expected\n");
        return 2;
    }
    char *path = getcwd(NULL, 0);
    if (!path) return report_errno("pwd");
    puts(path);
    free(path);
    return 0;
}

static void emit_escape(const char **cursor, int *stop)
{
    const char *p = *cursor + 1;
    if (!*p) {
        putchar('\\');
        *cursor = p;
        return;
    }
    switch (*p) {
    case 'a': putchar('\a'); p++; break;
    case 'b': putchar('\b'); p++; break;
    case 'c': *stop = 1; p++; break;
    case 'e': putchar('\033'); p++; break;
    case 'f': putchar('\f'); p++; break;
    case 'n': putchar('\n'); p++; break;
    case 'r': putchar('\r'); p++; break;
    case 't': putchar('\t'); p++; break;
    case 'v': putchar('\v'); p++; break;
    case '\\': putchar('\\'); p++; break;
    case '0': {
        int value = 0, digits = 0;
        p++;
        while (digits < 3 && *p >= '0' && *p <= '7') {
            value = value * 8 + (*p++ - '0');
            digits++;
        }
        putchar(value & 255);
        break;
    }
    case 'x': {
        p++;
        if (!isxdigit((unsigned char)*p)) {
            fputs("\\x", stdout);
            break;
        }
        int value = 0, digits = 0;
        while (digits < 2 && isxdigit((unsigned char)*p)) {
            int digit = isdigit((unsigned char)*p) ? *p - '0' :
                        tolower((unsigned char)*p) - 'a' + 10;
            value = value * 16 + digit;
            p++;
            digits++;
        }
        putchar(value);
        break;
    }
    default:
        putchar('\\');
        putchar(*p++);
    }
    *cursor = p;
}

static void emit_escaped_text(const char *text, int *stop)
{
    const char *p = text;
    while (*p && !*stop) {
        if (*p == '\\') emit_escape(&p, stop);
        else putchar(*p++);
    }
}

int cmd_echo(int argc, char **argv)
{
    int newline = 1, escapes = 0, start = 1;
    while (start < argc && argv[start][0] == '-' && argv[start][1]) {
        if (strcmp(argv[start], "--") == 0) { start++; break; }
        const char *p = argv[start] + 1;
        while (*p && (*p == 'n' || *p == 'e' || *p == 'E')) p++;
        if (*p) break;
        for (p = argv[start] + 1; *p; p++) {
            if (*p == 'n') newline = 0;
            else escapes = *p == 'e';
        }
        start++;
    }
    int stop = 0;
    for (int i = start; i < argc; i++) {
        if (i > start) putchar(' ');
        if (escapes) emit_escaped_text(argv[i], &stop);
        else fputs(argv[i], stdout);
        if (stop) break;
    }
    if (newline && !stop) putchar('\n');
    return fflush(stdout) == 0 && !ferror(stdout) ? 0 : report_errno("echo");
}

int cmd_printf(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "printf: usage: printf format [argument ...]\n");
        return 2;
    }
    int arg = 2, status = 0, stop = 0;
    do {
        int conversions = 0;
        const char *p = argv[1];
        while (*p && !stop) {
            if (*p == '\\') {
                emit_escape(&p, &stop);
                continue;
            }
            if (*p != '%') {
                putchar(*p++);
                continue;
            }
            p++;
            if (*p == '%') { putchar('%'); p++; continue; }
            char specifier = *p++;
            if (specifier != 's' && specifier != 'd' &&
                specifier != 'c' && specifier != 'b') {
                fprintf(stderr, "printf: unsupported format: %%%c\n",
                        specifier ? specifier : '%');
                return 2;
            }
            conversions++;
            const char *value = arg < argc ? argv[arg++] : "";
            if (specifier == 's') fputs(value, stdout);
            else if (specifier == 'c') {
                if (*value) putchar(*value);
            } else if (specifier == 'b') {
                emit_escaped_text(value, &stop);
            } else {
                char *end;
                errno = 0;
                long long number = *value ? strtoll(value, &end, 0) : 0;
                if (errno || (*value && *end)) {
                    fprintf(stderr, "printf: invalid number: %s\n", value);
                    status = 1;
                    number = 0;
                }
                printf("%lld", number);
            }
        }
        if (!conversions) break;
    } while (arg < argc && !stop);
    if (fflush(stdout) != 0 || ferror(stdout)) return report_errno("printf");
    return status;
}

int cmd_touch(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "touch: missing path\n");
        return 2;
    }
    int status = 0;
    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], O_WRONLY | O_CREAT, 0666);
        if (fd < 0) {
            status |= report_errno(argv[i]);
            continue;
        }
        if (close(fd) < 0 || utimensat(AT_FDCWD, argv[i], NULL, 0) < 0)
            status |= report_errno(argv[i]);
    }
    return status;
}

int cmd_uname(int argc, char **argv)
{
    struct utsname info;
    if (uname(&info) < 0) return report_errno("uname");
    const char *flag = argc == 1 ? "-s" : argv[1];
    if (argc > 2) {
        fprintf(stderr, "uname: usage: uname [-s|-r|-m|-a]\n");
        return 2;
    }
    if (strcmp(flag, "-s") == 0) puts(info.sysname);
    else if (strcmp(flag, "-r") == 0) puts(info.release);
    else if (strcmp(flag, "-m") == 0) puts(info.machine);
    else if (strcmp(flag, "-a") == 0)
        printf("%s %s %s %s %s\n", info.sysname, info.nodename,
               info.release, info.version, info.machine);
    else {
        fprintf(stderr, "uname: usage: uname [-s|-r|-m|-a]\n");
        return 2;
    }
    return 0;
}

int cmd_sleep(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "sleep: usage: sleep seconds\n");
        return 2;
    }
    char *end;
    errno = 0;
    double seconds = strtod(argv[1], &end);
    if (errno || end == argv[1] || *end || !isfinite(seconds) || seconds < 0 || seconds > 1000000000.0) {
        fprintf(stderr, "sleep: invalid duration: %s\n", argv[1]);
        return 2;
    }
    struct timespec remain = {(time_t)seconds,
                              (long)((seconds - (time_t)seconds) * 1000000000)};
    while (nanosleep(&remain, &remain) < 0) {
        if (errno != EINTR) return report_errno("sleep");
    }
    return 0;
}

int cmd_suspend(int argc, char **argv)
{
    int later = argc == 2 && strcmp(argv[1], "--then-hibernate") == 0;
    if (argc != 1 && !later) {
        fprintf(stderr, "suspend: usage: suspend [--then-hibernate]\n");
        return 2;
    }
    const char *blocker = later ? power_hibernate_blocker() : NULL;
    if (blocker) {
        fprintf(stderr, "suspend: %s\n", blocker);
        return 1;
    }
    int result = later ? power_suspend_later(NULL, NULL) : power_suspend();
    return result < 0 ? report_errno("suspend") : 0;
}

int cmd_hibernate(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        fprintf(stderr, "hibernate: usage: hibernate\n");
        return 2;
    }
    const char *blocker = power_hibernate_blocker();
    if (blocker) {
        fprintf(stderr, "hibernate: %s\n", blocker);
        return 1;
    }
    return power_hibernate() < 0 ? report_errno("hibernate") : 0;
}

int cmd_power(int argc, char **argv)
{
    if (argc != 1) {
        fprintf(stderr, "%s: no arguments expected\n", argv[0]);
        return 2;
    }
    int rebooting = strstr(argv[0], "reboot") != NULL;
    if (kill(1, rebooting ? SIGUSR2 : SIGUSR1) < 0)
        return report_errno(argv[0]);
    return 0;
}
