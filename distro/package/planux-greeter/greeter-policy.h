#ifndef PLANUX_GREETER_POLICY_H
#define PLANUX_GREETER_POLICY_H

#include <stddef.h>
#include <string.h>

/* Match the native lock and leave room for the terminating NUL in libxcrypt. */
#define GREETER_SECRET_MAX 511
#define GREETER_NAME_MAX 32
#define GREETER_AUTH_FD 3
#define GREETER_WAYLAND_FD 4

enum greeter_mode {
    GREETER_DISABLED,
    GREETER_SETUP,
    GREETER_LOGIN
};

enum greeter_result {
    GREETER_REJECTED,
    GREETER_ACCEPTED,
    GREETER_NAME_TAKEN,
    GREETER_RENAME_FAILED
};

static inline int greeter_name_valid(const char *name, size_t length)
{
    if (!length || length > GREETER_NAME_MAX || name[0] < 'a' || name[0] > 'z')
        return 0;
    for (size_t i = 1; i < length; ++i) {
        char c = name[i];
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '_' && c != '-')
            return 0;
    }
    return 1;
}

/* Buildroot uses "*" for a new account. A locked hash never permits setup. */
static inline enum greeter_mode greeter_mode(const char *hash, int setup_blocked)
{
    if (!hash)
        return GREETER_DISABLED;
    if (*hash == '$')
        return GREETER_LOGIN;
    if (!setup_blocked && strcmp(hash, "*") == 0)
        return GREETER_SETUP;
    return GREETER_DISABLED;
}

static inline int greeter_secret_valid(const char *secret, size_t length, enum greeter_mode mode)
{
    if (length == 0 || length > GREETER_SECRET_MAX || mode == GREETER_DISABLED)
        return 0;

    for (size_t i = 0; i < length; ++i) {
        unsigned char byte = (unsigned char)secret[i];
        if (byte < 0x20 || byte == 0x7f)
            return 0;
    }
    return 1;
}

#endif
