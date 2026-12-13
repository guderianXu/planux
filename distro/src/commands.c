#include "common.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifdef PLANUX_COREUTILS
static int extended_options(const char *name, int argc, char **argv)
{
    const char *basic = NULL;
    if (strcmp(name, "ls") == 0) basic = "al1";
    else if (strcmp(name, "cp") == 0) basic = "rR";
    else if (strcmp(name, "rm") == 0) basic = "rRf";
    else if (strcmp(name, "cat") == 0 || strcmp(name, "touch") == 0) basic = "";
    else if (strcmp(name, "sleep") == 0)
        return argc > 2 || (argc == 2 && strpbrk(argv[1], "smhd") != NULL);
    else if (strcmp(name, "printf") == 0 && argc > 1) {
        for (const char *format = argv[1]; *format; ++format) {
            if (*format != '%') continue;
            ++format;
            if (!*format || !strchr("sdcb%", *format)) return 1;
        }
    }
    if (!basic) return 0;
    for (int index = 1; index < argc; ++index) {
        const char *arg = argv[index];
        if (arg[0] != '-' || !arg[1]) continue;
        if (strcmp(arg, "--") == 0) return !*basic;
        if (strcmp(name, "ls") == 0 && (strcmp(arg, "--color") == 0 ||
            strncmp(arg, "--color=", 8) == 0)) continue;
        if (arg[1 + strspn(arg + 1, basic)]) return 1;
    }
    return 0;
}
#endif

int main(int argc, char **argv)
{
    const char *name = strrchr(argv[0], '/');
    name = name ? name + 1 : argv[0];
#ifdef PLANUX_COREUTILS
    if (extended_options(name, argc, argv)) {
        execv("/usr/bin/coreutils", argv);
        perror("/usr/bin/coreutils");
        return 126;
    }
#endif
    if (strcmp(name, "ls") == 0) return cmd_ls(argc, argv);
    if (strcmp(name, "cp") == 0) return cmd_cp(argc, argv);
    if (strcmp(name, "rm") == 0) return cmd_rm(argc, argv);
    if (strcmp(name, "cat") == 0) return cmd_cat(argc, argv);
    if (strcmp(name, "mkdir") == 0) return cmd_mkdir(argc, argv);
    if (strcmp(name, "pwd") == 0) return cmd_pwd(argc, argv);
    if (strcmp(name, "echo") == 0) return cmd_echo(argc, argv);
    if (strcmp(name, "printf") == 0) return cmd_printf(argc, argv);
    if (strcmp(name, "touch") == 0) return cmd_touch(argc, argv);
    if (strcmp(name, "uname") == 0) return cmd_uname(argc, argv);
    if (strcmp(name, "sleep") == 0) return cmd_sleep(argc, argv);
    if (strcmp(name, "suspend") == 0) return cmd_suspend(argc, argv);
    if (strcmp(name, "hibernate") == 0) return cmd_hibernate(argc, argv);
    if (strcmp(name, "doctor") == 0) return cmd_doctor(argc, argv);
    if (strcmp(name, "poweroff") == 0 || strcmp(name, "reboot") == 0)
        return cmd_power(argc, argv);
    if (strcmp(name, "true") == 0) return 0;
    if (strcmp(name, "false") == 0) return 1;
    fprintf(stderr, "unknown Planux command: %s\n", name);
    return 127;
}
