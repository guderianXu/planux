#include "power.h"
#include "proxy.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define PROXY_SEED "/run/planux-proxy-seed"
#define PROXY_DATA "/data/.planux-proxy"
#define PROXY_RUN "/run/planux-mihomo"
#define PROXY_PORT 17890

static const char *profile_directory(void)
{
    char args[4096], *save;
    if (power_read("/proc/cmdline", args, sizeof(args)) == 0) {
        for (char *arg = strtok_r(args, " ", &save); arg;
             arg = strtok_r(NULL, " ", &save)) {
            if (strcmp(arg, "planux.proxy_seed=1") != 0) continue;
            if (mkdir(PROXY_SEED, 0700) < 0 && errno != EEXIST) return NULL;
            if (mount("/dev/vdc", PROXY_SEED, "ext4",
                      MS_RDONLY | MS_NOSUID | MS_NODEV, NULL) < 0)
                return NULL;
            return PROXY_SEED;
        }
    }
    return PROXY_DATA;
}

static unsigned int bootstrap_port(void)
{
    const char *value = getenv("HTTPS_PROXY");
    unsigned int port;
    char extra;
    if (!value || sscanf(value, "http://10.0.2.2:%u%c", &port, &extra) != 1 ||
        port == 0 || port > 65535)
        return 0;
    return port;
}

static int valid_subscription(const char *url)
{
    if (strncmp(url, "https://", 8) != 0 || !url[8]) return 0;
    for (const unsigned char *p = (const unsigned char *)url; *p; p++)
        if (*p <= 0x20 || *p >= 0x7f || *p == '"' || *p == '\\') return 0;
    return 1;
}

static int write_configuration(const char *url, unsigned int upstream)
{
    if (mkdir(PROXY_RUN, 0700) < 0 && errno != EEXIST) return -1;
    int fd = open(PROXY_RUN "/config.yaml",
                  O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return -1;
    FILE *file = fdopen(fd, "w");
    if (!file) { close(fd); return -1; }

    fprintf(file, "mixed-port: %d\nallow-lan: false\nbind-address: 127.0.0.1\n"
                  "mode: rule\nlog-level: silent\nipv6: false\n", PROXY_PORT);
    if (upstream) {
        fprintf(file, "proxies:\n"
                      "  - {name: planux-bootstrap, type: http, server: 10.0.2.2, port: %u}\n",
                upstream);
    }
    fprintf(file, "proxy-providers:\n"
                  "  planux-subscription:\n"
                  "    type: http\n"
                  "    url: \"%s\"\n"
                  "    path: providers/planux.yaml\n"
                  "    proxy: %s\n"
                  "    interval: 300\n"
                  "    size-limit: 2097152\n"
                  "    health-check: {enable: true, url: 'https://cp.cloudflare.com/generate_204', interval: 300, lazy: true}\n"
                  "proxy-groups:\n"
                  "  - name: Planux-Proxies\n"
                  "    type: fallback\n"
                  "    use: [planux-subscription]\n"
                  "    empty-fallback: %s\n"
                  "    url: https://cp.cloudflare.com/generate_204\n"
                  "    interval: 300\n"
                  "rules:\n"
                  "  - MATCH,Planux-Proxies\n",
            url, upstream ? "planux-bootstrap" : "DIRECT",
            upstream ? "planux-bootstrap" : "REJECT");
    int status = ferror(file) ? -1 : 0;
    if (fclose(file) != 0) status = -1;
    return status;
}

static int seed_provider(unsigned int upstream)
{
    if (mkdir(PROXY_RUN "/providers", 0700) < 0 && errno != EEXIST) return -1;
    int fd = open(PROXY_RUN "/providers/planux.yaml",
                  O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return -1;
    FILE *file = fdopen(fd, "w");
    if (!file) { close(fd); return -1; }
    if (upstream) {
        fprintf(file, "proxies:\n"
                      "  - {name: planux-startup, type: http, server: 10.0.2.2, port: %u}\n",
                upstream);
    } else {
        fputs("proxies:\n  - {name: planux-startup, type: reject}\n", file);
    }
    // A valid, expired cache lets Mihomo refresh asynchronously at boot.
    struct timespec expired[2] = {{0, 0}, {0, 0}};
    int status = fflush(file) == 0 && futimens(fd, expired) == 0 ? 0 : -1;
    if (fclose(file) != 0) status = -1;
    return status;
}

static int enable_loopback(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    if (fd < 0) return -1;
    struct ifreq req = {.ifr_name = "lo"};
    int status = ioctl(fd, SIOCGIFFLAGS, &req);
    if (status == 0 && !(req.ifr_flags & IFF_UP)) {
        req.ifr_flags |= IFF_UP;
        status = ioctl(fd, SIOCSIFFLAGS, &req);
    }
    close(fd);
    return status;
}

static int listener_ready(void)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(PROXY_PORT),
                              .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    int ready = connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0;
    close(fd);
    return ready;
}

pid_t start_default_proxy(void)
{
    if (enable_loopback() < 0) {
        perror("Planux: enable loopback");
        return -1;
    }

    const char *directory = profile_directory();
    if (!directory) {
        fprintf(stderr, "Planux: could not mount private proxy settings\n");
        return -1;
    }
    char binary[80], settings[80], url[2049];
    snprintf(binary, sizeof(binary), "%s/mihomo", directory);
    snprintf(settings, sizeof(settings), "%s/subscription.url", directory);
    if (access(binary, X_OK) < 0 && access(settings, F_OK) < 0) return -1;
    unsigned int upstream = bootstrap_port();
    if (access(binary, X_OK) < 0 ||
        power_read(settings, url, sizeof(url)) < 0 ||
        strlen(url) >= sizeof(url) - 1 ||
        !valid_subscription(url) ||
        write_configuration(url, upstream) < 0 || seed_provider(upstream) < 0) {
        fprintf(stderr, "Planux: local proxy settings unavailable or invalid\n");
        return -1;
    }

    pid_t child = fork();
    if (!child) {
        umask(077);
        int silence = open("/dev/null", O_RDWR);
        if (silence < 0) _exit(126);
        for (int fd = 0; fd < 3; fd++)
            if (dup2(silence, fd) < 0) _exit(126);
        if (silence > 2) close(silence);
        execl(binary, "mihomo", "-d", PROXY_RUN, "-f", PROXY_RUN "/config.yaml",
              (char *)NULL);
        _exit(127);
    }
    if (child < 0) {
        perror("Planux: start local proxy");
        return -1;
    }
    for (int i = 0; i < 45; i++) {
        if (waitpid(child, NULL, WNOHANG) == child) {
            fprintf(stderr, "Planux: local proxy exited during startup\n");
            return -1;
        }
        if (listener_ready()) {
            char address[40];
            snprintf(address, sizeof(address), "http://127.0.0.1:%d", PROXY_PORT);
            setenv("HTTPS_PROXY", address, 1);
            setenv("HTTP_PROXY", address, 1);
            setenv("https_proxy", address, 1);
            setenv("http_proxy", address, 1);
            setenv("NO_PROXY", "localhost,127.0.0.1,::1", 1);
            puts("Planux: local subscription proxy is ready");
            return child;
        }
        usleep(100000);
    }
    fprintf(stderr, "Planux: local proxy listener not ready at boot\n");
    return child;
}
