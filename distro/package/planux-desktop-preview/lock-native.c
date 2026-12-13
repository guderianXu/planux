// A local user can request a lock, never unlock or hold the sleep lease.
#include <poll.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int main(void)
{
    struct sockaddr_un address = {.sun_family = AF_UNIX,
                                  .sun_path = "/run/planux-session/sleep-lock.sock"};
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (getuid() == 0 || fd < 0 || connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0)
        return 1;
    struct pollfd pending = {.fd = fd, .events = POLLIN};
    char ack[2];
    if (poll(&pending, 1, 8000) > 0 && recv(fd, ack, sizeof(ack), 0) == 1 && ack[0] == 'L')
        return 0;
    fputs("Planux: native lock was not confirmed\n", stderr);
    return 1;
}
