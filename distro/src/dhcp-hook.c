#include <arpa/inet.h>
#include <ctype.h>
#include <fcntl.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define RESOLVER "/etc/resolv.conf"

static int valid_interface(const char *name)
{
    size_t length = strlen(name);
    if (length == 0 || length >= IFNAMSIZ) return 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++)
        if (!isalnum(*p) && *p != '-' && *p != '_' && *p != '.') return 0;
    return 1;
}

int main(void)
{
    const char *reason = getenv("reason");
    const char *iface = getenv("interface");
    if (!reason || !iface || !valid_interface(iface)) return 0;
    int add = !strcmp(reason, "BOUND") || !strcmp(reason, "RENEW") ||
              !strcmp(reason, "REBIND") || !strcmp(reason, "REBOOT");
    int remove = !strcmp(reason, "STOP") || !strcmp(reason, "RELEASE") ||
                 !strcmp(reason, "EXPIRE") || !strcmp(reason, "NAK") ||
                 !strcmp(reason, "DEPARTED");
    if (!add && !remove) return 0;

    int lock = open("/run/planux-wifi/dns.lock",
                    O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (lock < 0) return 1;
    if (flock(lock, LOCK_EX) < 0) { close(lock); return 1; }
    char owner[64];
    snprintf(owner, sizeof(owner), "# Planux DHCP on %s\n", iface);

    if (remove) {
        FILE *current = fopen(RESOLVER, "r");
        char line[64];
        if (current) {
            int owned = fgets(line, sizeof(line), current) && !strcmp(line, owner);
            fclose(current);
            if (owned) unlink(RESOLVER);
        }
        close(lock);
        return 0;
    }

    const char *servers = getenv("new_domain_name_servers");
    if (!servers || !*servers) { close(lock); return 0; }
    char *copy = strdup(servers);
    if (!copy) { close(lock); return 1; }
    char temp[] = RESOLVER ".XXXXXX";
    int fd = mkstemp(temp);
    if (fd < 0) { free(copy); close(lock); return 1; }
    FILE *file = fdopen(fd, "w");
    if (!file) {
        close(fd);
        unlink(temp);
        free(copy);
        close(lock);
        return 1;
    }
    fputs(owner, file);
    int count = 0;
    char *save;
    for (char *server = strtok_r(copy, " \t", &save); server && count < 3;
         server = strtok_r(NULL, " \t", &save)) {
        struct in_addr ip;
        if (inet_pton(AF_INET, server, &ip) != 1) continue;
        fprintf(file, "nameserver %s\n", server);
        count++;
    }
    free(copy);
    int ok = !ferror(file) && fchmod(fd, 0644) == 0;
    if (fclose(file) != 0) ok = 0;
    if (!ok || !count || rename(temp, RESOLVER) < 0) {
        unlink(temp);
        close(lock);
        return ok && !count ? 0 : 1;
    }
    close(lock);
    return 0;
}
