#include "common.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int write_all(int fd, const void *data, size_t size)
{
    const char *bytes = data;
    while (size > 0) {
        ssize_t written = write(fd, bytes, size);
        if (written < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        bytes += written;
        size -= (size_t)written;
    }
    return 0;
}

char *join_path(const char *left, const char *right)
{
    size_t a = strlen(left);
    size_t b = strlen(right);
    int slash = a > 0 && left[a - 1] != '/';
    char *path = malloc(a + (size_t)slash + b + 1);
    if (!path)
        return NULL;
    memcpy(path, left, a);
    if (slash)
        path[a++] = '/';
    memcpy(path + a, right, b + 1);
    return path;
}

int report_errno(const char *path)
{
    fprintf(stderr, "%s: %s\n", path, strerror(errno));
    return 1;
}
