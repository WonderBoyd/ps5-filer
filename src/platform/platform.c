#if !defined(__PROSPERO__) && !defined(__FreeBSD__)
#define _GNU_SOURCE
#endif

#include "platform.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__PROSPERO__) || defined(PS5FILER_PS5)
#include <ps5/kernel.h>

typedef struct ps5_notify_request {
    char useless1[45];
    char message[3075];
} ps5_notify_request_t;

int sceKernelSendNotificationRequest(int device, ps5_notify_request_t *req, size_t size, int blocking);
#endif

bool platform_is_ps5(void) {
#if defined(__PROSPERO__) || defined(PS5FILER_PS5)
    return true;
#else
    return false;
#endif
}

void platform_init(void) {
    signal(SIGPIPE, SIG_IGN);
#if defined(__PROSPERO__) || defined(PS5FILER_PS5)
    pid_t pid = getpid();
    if (kernel_set_ucred_authid(pid, 0x4801000000000013L) != 0) {
        fprintf(stderr, "[platform] warning: unable to elevate ucred authid\n");
    }
#endif
}

void platform_get_local_ip(char *buf, size_t len) {
    if (!buf || len == 0) {
        return;
    }
    snprintf(buf, len, "127.0.0.1");

    struct ifaddrs *ifaddr = NULL;
    if (getifaddrs(&ifaddr) != 0 || !ifaddr) {
        return;
    }

    char fallback_linklocal[64] = {0};
    for (struct ifaddrs *ifa = ifaddr; ifa != NULL; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) {
            continue;
        }
        if (!(ifa->ifa_flags & IFF_UP) || (ifa->ifa_flags & IFF_LOOPBACK)) {
            continue;
        }
        struct sockaddr_in *sa = (struct sockaddr_in *)ifa->ifa_addr;
        uint32_t addr = ntohl(sa->sin_addr.s_addr);
        if (addr == 0 || (addr >> 24) == 127) {
            continue;
        }
        char ip_str[INET_ADDRSTRLEN] = {0};
        if (!inet_ntop(AF_INET, &sa->sin_addr, ip_str, sizeof(ip_str))) {
            continue;
        }
        if ((addr >> 16) == 0xA9FE) {
            if (!fallback_linklocal[0]) {
                snprintf(fallback_linklocal, sizeof(fallback_linklocal), "%s", ip_str);
            }
            continue;
        }
        snprintf(buf, len, "%s", ip_str);
        freeifaddrs(ifaddr);
        return;
    }

    if (fallback_linklocal[0]) {
        snprintf(buf, len, "%s", fallback_linklocal);
    }
    freeifaddrs(ifaddr);
}

void platform_get_system_label(char *buf, size_t len) {
    if (!buf || len == 0) {
        return;
    }
#if defined(__PROSPERO__) || defined(PS5FILER_PS5)
    uint32_t fw = kernel_get_fw_version();
    snprintf(buf, len, "PS5 FW %x.%02x", (fw >> 24) & 0xffu, (fw >> 16) & 0xffu);
#else
    snprintf(buf, len, "Linux Desktop");
#endif
}

void platform_notify(const char *title, const char *msg) {
    char combined[512];
    if (title && title[0] && msg && msg[0]) {
        snprintf(combined, sizeof(combined), "%s: %s", title, msg);
    } else if (msg && msg[0]) {
        snprintf(combined, sizeof(combined), "%s", msg);
    } else if (title && title[0]) {
        snprintf(combined, sizeof(combined), "%s", title);
    } else {
        return;
    }

#if defined(__PROSPERO__) || defined(PS5FILER_PS5)
    ps5_notify_request_t req;
    memset(&req, 0, sizeof(req));
    snprintf(req.message, sizeof(req.message), "%s", combined);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
#else
    fprintf(stderr, "[notify] %s\n", combined);
#endif
}

size_t platform_get_bookmarks(PlatformBookmark *out, size_t max_count) {
    if (!out || max_count == 0) {
        return 0;
    }
#if defined(__PROSPERO__) || defined(PS5FILER_PS5)
    static const PlatformBookmark kBookmarks[] = {
        {"Root", "/"},
        {"Data", "/data"},
        {"Homebrew", "/data/homebrew"},
        {"USB 0", "/mnt/usb0"},
        {"USB 1", "/mnt/usb1"},
        {"Ext 0", "/mnt/ext0"},
        {"User", "/user"},
        {"System Ex", "/system_ex"},
    };
#else
    const char *home = getenv("HOME");
    static PlatformBookmark kBookmarks[5];
    kBookmarks[0].label = "Home";
    kBookmarks[0].path = (home && home[0]) ? home : "/";
    kBookmarks[1].label = "Root";
    kBookmarks[1].path = "/";
    kBookmarks[2].label = "Temp";
    kBookmarks[2].path = "/tmp";
    kBookmarks[3].label = "Mounts";
    kBookmarks[3].path = "/mnt";
    kBookmarks[4].label = "Media";
    kBookmarks[4].path = "/media";
#endif
    size_t total = sizeof(kBookmarks) / sizeof(kBookmarks[0]);
    if (total > max_count) {
        total = max_count;
    }
    for (size_t i = 0; i < total; i++) {
        out[i] = kBookmarks[i];
    }
    return total;
}

static bool dir_exists(const char *path) {
    if (!path || !path[0]) {
        return false;
    }
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

const char *platform_default_left_dir(const char *override_root) {
    if (override_root && dir_exists(override_root)) {
        return override_root;
    }
#if defined(__PROSPERO__) || defined(PS5FILER_PS5)
    return dir_exists("/data") ? "/data" : "/";
#else
    const char *home = getenv("HOME");
    if (home && dir_exists(home)) {
        return home;
    }
    return "/";
#endif
}

const char *platform_default_right_dir(const char *override_root) {
    if (override_root && dir_exists(override_root)) {
        return override_root;
    }
#if defined(__PROSPERO__) || defined(PS5FILER_PS5)
    return dir_exists("/mnt/usb0") ? "/mnt/usb0" : "/";
#else
    return dir_exists("/tmp") ? "/tmp" : "/";
#endif
}
