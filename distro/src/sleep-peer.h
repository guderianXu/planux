#ifndef PLANUX_SLEEP_PEER_H
#define PLANUX_SLEEP_PEER_H

#include <stdio.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>

#define GREETER_SLEEP_SOCKET "/run/planux-greeter-sleep.sock"
#define GREETER_BROKER "/usr/libexec/planux-greeter-broker"
#define POWER_DAEMON "/sbin/planux-powerd"

/* Only a connected peer with the expected uid and the installed, protected
 * executable may grant or hold a sleep lease. A socket path is not proof. */
static inline int sleep_peer_is(int fd, uid_t uid, const char *executable)
{
    struct ucred peer;
    socklen_t size = sizeof(peer);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) < 0 ||
        size != sizeof(peer) || peer.uid != uid || peer.pid <= 0)
        return 0;
    char path[64];
    snprintf(path, sizeof(path), "/proc/%ld/exe", (long)peer.pid);
    struct stat running, installed;
    return !stat(path, &running) && !stat(executable, &installed) &&
        S_ISREG(installed.st_mode) && installed.st_uid == 0 && !(installed.st_mode & 022) &&
        running.st_dev == installed.st_dev && running.st_ino == installed.st_ino;
}

#endif
