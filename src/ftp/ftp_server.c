#if !defined(__PROSPERO__) && !defined(__FreeBSD__)
#define _GNU_SOURCE
#endif

#include "ftp_server.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "fs/fs_ops.h"
#include "platform/platform.h"

#define FTP_MAX_CLIENTS 16
#define FTP_LINE_MAX    (PATH_MAX + 512)
#define FTP_IO_CHUNK    (64 * 1024)

typedef struct ClientSlot {
    bool in_use;
    bool finished;
    bool thread_valid;
    pthread_t thread;
    int ctrl_fd;
    struct sockaddr_in addr;
    FtpServer *srv;
} ClientSlot;

struct FtpServer {
    uint16_t requested_port;
    uint16_t bound_port;
    char jail_root[PATH_MAX];
    bool has_jail;

    pthread_mutex_t mu;
    bool running;
    bool stopping;
    int listen_fd;
    pthread_t accept_thread;
    bool accept_thread_valid;

    ClientSlot clients[FTP_MAX_CLIENTS];

    char bind_ip[64];
    int active_clients;
    uint64_t total_connections;
    uint64_t bytes_sent;
    uint64_t bytes_received;
    uint64_t fs_mutation_seq;
    char last_error[128];

    FtpLogEntry logs[FTP_MAX_LOG_ENTRIES];
    size_t log_head;
    size_t log_count;
};

static void ftp_set_err(char *err, size_t err_sz, const char *fmt, ...) {
    if (!err || err_sz == 0) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, err_sz, fmt, ap);
    va_end(ap);
}

static void ftp_log(FtpServer *srv, const char *fmt, ...) {
    char msg[192];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char ts[16];
    strftime(ts, sizeof(ts), "%H:%M:%S", &tmv);

    pthread_mutex_lock(&srv->mu);
    size_t idx;
    if (srv->log_count < FTP_MAX_LOG_ENTRIES) {
        idx = (srv->log_head + srv->log_count) % FTP_MAX_LOG_ENTRIES;
        srv->log_count++;
    } else {
        idx = srv->log_head;
        srv->log_head = (srv->log_head + 1) % FTP_MAX_LOG_ENTRIES;
    }
    snprintf(srv->logs[idx].timestamp, sizeof(srv->logs[idx].timestamp), "%s", ts);
    snprintf(srv->logs[idx].message, sizeof(srv->logs[idx].message), "%s", msg);
    pthread_mutex_unlock(&srv->mu);
}

static bool is_stopping(FtpServer *srv) {
    pthread_mutex_lock(&srv->mu);
    bool stop = srv->stopping;
    pthread_mutex_unlock(&srv->mu);
    return stop;
}

static bool send_all(int fd, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        sent += (size_t)n;
    }
    return true;
}

static bool send_reply(int fd, const char *fmt, ...) {
    char buf[PATH_MAX + 512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return false;
    }
    if ((size_t)n >= sizeof(buf) - 2) {
        n = (int)(sizeof(buf) - 3);
    }
    buf[n++] = '\r';
    buf[n++] = '\n';
    return send_all(fd, buf, (size_t)n);
}

static bool resolve_ftp_path(FtpServer *srv,
                             const char *cwd,
                             const char *arg,
                             char *out_virtual,
                             size_t virt_sz,
                             char *out_real,
                             size_t real_sz) {
    char virt[PATH_MAX];
    if (!fs_path_normalize(cwd, arg ? arg : "", virt, sizeof(virt))) {
        return false;
    }
    if (out_virtual && virt_sz > 0) {
        snprintf(out_virtual, virt_sz, "%s", virt);
    }
    if (!out_real || real_sz == 0) {
        return true;
    }
    if (!srv->has_jail) {
        return snprintf(out_real, real_sz, "%s", virt) < (int)real_sz;
    }
    if (strcmp(virt, "/") == 0) {
        return snprintf(out_real, real_sz, "%s", srv->jail_root) < (int)real_sz;
    }
    return snprintf(out_real, real_sz, "%s%s", srv->jail_root, virt) < (int)real_sz;
}

typedef struct ClientSession {
    FtpServer *srv;
    int ctrl_fd;
    char client_ip[64];
    char cwd[PATH_MAX];
    int pasv_fd;
    bool has_port_addr;
    struct sockaddr_in port_addr;
    uint64_t restart_offset;
    char rename_from[PATH_MAX];
    bool has_rename_from;
    char recv_buf[FTP_LINE_MAX * 2];
    size_t recv_len;
} ClientSession;

static void close_data_setup(ClientSession *cs) {
    if (cs->pasv_fd >= 0) {
        close(cs->pasv_fd);
        cs->pasv_fd = -1;
    }
    cs->has_port_addr = false;
}

static int open_data_conn(ClientSession *cs) {
    if (cs->pasv_fd >= 0) {
        int lfd = cs->pasv_fd;
        cs->pasv_fd = -1;

        for (int waited = 0; waited < 10000; waited += 150) {
            if (is_stopping(cs->srv)) {
                close(lfd);
                return -1;
            }
            struct pollfd pfd;
            pfd.fd = lfd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            int r = poll(&pfd, 1, 150);
            if (r < 0) {
                if (errno == EINTR) {
                    continue;
                }
                close(lfd);
                return -1;
            }
            if (r > 0) {
                struct sockaddr_in caddr;
                socklen_t clen = sizeof(caddr);
                int dfd = accept(lfd, (struct sockaddr *)&caddr, &clen);
                close(lfd);
                return dfd;
            }
        }
        close(lfd);
        return -1;
    }

    if (cs->has_port_addr) {
        cs->has_port_addr = false;
        int dfd = socket(AF_INET, SOCK_STREAM, 0);
        if (dfd < 0) {
            return -1;
        }
        if (connect(dfd, (struct sockaddr *)&cs->port_addr, sizeof(cs->port_addr)) != 0) {
            close(dfd);
            return -1;
        }
        return dfd;
    }

    return -1;
}

static void bump_mutation(FtpServer *srv) {
    pthread_mutex_lock(&srv->mu);
    srv->fs_mutation_seq++;
    pthread_mutex_unlock(&srv->mu);
}

static void add_tx(FtpServer *srv, uint64_t bytes) {
    pthread_mutex_lock(&srv->mu);
    srv->bytes_sent += bytes;
    pthread_mutex_unlock(&srv->mu);
}

static void add_rx(FtpServer *srv, uint64_t bytes) {
    pthread_mutex_lock(&srv->mu);
    srv->bytes_received += bytes;
    pthread_mutex_unlock(&srv->mu);
}

static void format_perms(mode_t m, char out[11]) {
    out[0] = S_ISDIR(m) ? 'd' : (S_ISLNK(m) ? 'l' : '-');
    out[1] = (m & S_IRUSR) ? 'r' : '-';
    out[2] = (m & S_IWUSR) ? 'w' : '-';
    out[3] = (m & S_IXUSR) ? 'x' : '-';
    out[4] = (m & S_IRGRP) ? 'r' : '-';
    out[5] = (m & S_IWGRP) ? 'w' : '-';
    out[6] = (m & S_IXGRP) ? 'x' : '-';
    out[7] = (m & S_IROTH) ? 'r' : '-';
    out[8] = (m & S_IWOTH) ? 'w' : '-';
    out[9] = (m & S_IXOTH) ? 'x' : '-';
    out[10] = '\0';
}

static void handle_list(ClientSession *cs, const char *arg, int mode) {
    // mode: 0 = LIST, 1 = NLST, 2 = MLSD
    const char *target_arg = arg;
    if (mode != 2 && target_arg && target_arg[0] == '-') {
        // Ignore common client flags like -a, -la
        const char *sp = strchr(target_arg, ' ');
        target_arg = sp ? (sp + 1) : "";
    }
    while (target_arg && *target_arg == ' ') {
        target_arg++;
    }

    char virt[PATH_MAX];
    char real[PATH_MAX];
    if (!resolve_ftp_path(cs->srv, cs->cwd,
                          (target_arg && target_arg[0]) ? target_arg : "",
                          virt, sizeof(virt), real, sizeof(real))) {
        send_reply(cs->ctrl_fd, "550 Invalid path.");
        return;
    }

    DIR *dp = opendir(real);
    if (!dp) {
        send_reply(cs->ctrl_fd, "550 Failed to open directory: %s", strerror(errno));
        return;
    }

    send_reply(cs->ctrl_fd, "150 Opening data connection for directory listing.");
    int dfd = open_data_conn(cs);
    if (dfd < 0) {
        closedir(dp);
        send_reply(cs->ctrl_fd, "425 Can't open data connection.");
        return;
    }

    uint64_t total_sent = 0;
    struct dirent *de;
    bool ok = true;
    while ((de = readdir(dp)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
            continue;
        }
        char line[PATH_MAX + 256];
        int len = 0;
        if (mode == 1) {
            len = snprintf(line, sizeof(line), "%s\r\n", de->d_name);
        } else {
            char child_real[PATH_MAX];
            struct stat st;
            memset(&st, 0, sizeof(st));
            if (snprintf(child_real, sizeof(child_real), "%s/%s", real, de->d_name) < (int)sizeof(child_real)) {
                lstat(child_real, &st);
            }
            if (mode == 2) {
                struct tm gmv;
                gmtime_r(&st.st_mtime, &gmv);
                char mtime[32];
                strftime(mtime, sizeof(mtime), "%Y%m%d%H%M%S", &gmv);
                const char *ftype = S_ISDIR(st.st_mode) ? "dir" : "file";
                unsigned long long sz = (unsigned long long)(st.st_size > 0 ? st.st_size : 0);
                if (S_ISDIR(st.st_mode)) {
                    len = snprintf(line, sizeof(line), "type=%s;modify=%s; %s\r\n",
                                   ftype, mtime, de->d_name);
                } else {
                    len = snprintf(line, sizeof(line), "type=%s;size=%llu;modify=%s; %s\r\n",
                                   ftype, sz, mtime, de->d_name);
                }
            } else {
                char perms[11];
                format_perms(st.st_mode, perms);
                struct tm tmv;
                localtime_r(&st.st_mtime, &tmv);
                char date_buf[32];
                strftime(date_buf, sizeof(date_buf), "%b %d %H:%M", &tmv);
                unsigned long long sz = (unsigned long long)(st.st_size > 0 ? st.st_size : 0);
                len = snprintf(line, sizeof(line), "%s 1 root root %12llu %s %s\r\n",
                               perms, sz, date_buf, de->d_name);
            }
        }
        if (len > 0) {
            if ((size_t)len >= sizeof(line)) {
                len = (int)sizeof(line) - 1;
            }
            if (!send_all(dfd, line, (size_t)len)) {
                ok = false;
                break;
            }
            total_sent += (uint64_t)len;
        }
    }

    closedir(dp);
    close(dfd);
    add_tx(cs->srv, total_sent);
    if (ok) {
        send_reply(cs->ctrl_fd, "226 Directory send OK.");
    } else {
        send_reply(cs->ctrl_fd, "426 Transfer aborted.");
    }
}

static void handle_retr(ClientSession *cs, const char *arg) {
    uint64_t offset = cs->restart_offset;
    cs->restart_offset = 0;

    char virt[PATH_MAX], real[PATH_MAX];
    if (!arg || !arg[0] || !resolve_ftp_path(cs->srv, cs->cwd, arg, virt, sizeof(virt), real, sizeof(real))) {
        send_reply(cs->ctrl_fd, "550 Invalid filename.");
        return;
    }

    struct stat st;
    if (stat(real, &st) != 0 || S_ISDIR(st.st_mode)) {
        send_reply(cs->ctrl_fd, "550 File not available.");
        return;
    }

    int fd = open(real, O_RDONLY);
    if (fd < 0) {
        send_reply(cs->ctrl_fd, "550 Cannot open file: %s", strerror(errno));
        return;
    }
    if (offset > 0 && lseek(fd, (off_t)offset, SEEK_SET) < 0) {
        close(fd);
        send_reply(cs->ctrl_fd, "550 Cannot seek to offset.");
        return;
    }

    send_reply(cs->ctrl_fd, "150 Opening BINARY mode data connection for %s (%lld bytes).",
               virt, (long long)st.st_size);
    int dfd = open_data_conn(cs);
    if (dfd < 0) {
        close(fd);
        send_reply(cs->ctrl_fd, "425 Can't open data connection.");
        return;
    }

    uint8_t *buf = malloc(FTP_IO_CHUNK);
    if (!buf) {
        close(fd);
        close(dfd);
        send_reply(cs->ctrl_fd, "451 Out of memory.");
        return;
    }

    uint64_t total = 0;
    bool ok = true;
    for (;;) {
        if (is_stopping(cs->srv)) {
            ok = false;
            break;
        }
        ssize_t n = read(fd, buf, FTP_IO_CHUNK);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            ok = false;
            break;
        }
        if (n == 0) {
            break;
        }
        if (!send_all(dfd, buf, (size_t)n)) {
            ok = false;
            break;
        }
        total += (uint64_t)n;
    }

    free(buf);
    close(fd);
    close(dfd);
    add_tx(cs->srv, total);
    if (ok) {
        ftp_log(cs->srv, "%s RETR %s (%llu B)", cs->client_ip, virt, (unsigned long long)total);
        send_reply(cs->ctrl_fd, "226 Transfer complete.");
    } else {
        send_reply(cs->ctrl_fd, "426 Transfer aborted.");
    }
}

static void handle_store(ClientSession *cs, const char *arg, bool append) {
    uint64_t offset = cs->restart_offset;
    cs->restart_offset = 0;

    char virt[PATH_MAX], real[PATH_MAX];
    if (!arg || !arg[0] || !resolve_ftp_path(cs->srv, cs->cwd, arg, virt, sizeof(virt), real, sizeof(real))) {
        send_reply(cs->ctrl_fd, "550 Invalid filename.");
        return;
    }

    int flags = O_WRONLY | O_CREAT;
    if (append) {
        flags |= O_APPEND;
    } else if (offset == 0) {
        flags |= O_TRUNC;
    }
    int fd = open(real, flags, 0644);
    if (fd < 0) {
        send_reply(cs->ctrl_fd, "550 Cannot create file: %s", strerror(errno));
        return;
    }
    if (!append && offset > 0 && lseek(fd, (off_t)offset, SEEK_SET) < 0) {
        close(fd);
        send_reply(cs->ctrl_fd, "550 Cannot seek to offset.");
        return;
    }

    send_reply(cs->ctrl_fd, "150 Opening BINARY mode data connection for %s.", virt);
    int dfd = open_data_conn(cs);
    if (dfd < 0) {
        close(fd);
        send_reply(cs->ctrl_fd, "425 Can't open data connection.");
        return;
    }

    uint8_t *buf = malloc(FTP_IO_CHUNK);
    if (!buf) {
        close(fd);
        close(dfd);
        send_reply(cs->ctrl_fd, "451 Out of memory.");
        return;
    }

    uint64_t total = 0;
    bool ok = true;
    for (;;) {
        if (is_stopping(cs->srv)) {
            ok = false;
            break;
        }
        struct pollfd pfd;
        pfd.fd = dfd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 200);
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            ok = false;
            break;
        }
        if (pr == 0) {
            continue;
        }
        ssize_t n = recv(dfd, buf, FTP_IO_CHUNK, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            ok = false;
            break;
        }
        if (n == 0) {
            break;
        }
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = write(fd, buf + off, (size_t)(n - off));
            if (w < 0) {
                if (errno == EINTR) {
                    continue;
                }
                ok = false;
                break;
            }
            off += w;
        }
        if (!ok) {
            break;
        }
        total += (uint64_t)n;
    }

    free(buf);
    close(fd);
    close(dfd);
    add_rx(cs->srv, total);
    bump_mutation(cs->srv);
    if (ok) {
        ftp_log(cs->srv, "%s %s %s (%llu B)", cs->client_ip,
                append ? "APPE" : "STOR", virt, (unsigned long long)total);
        send_reply(cs->ctrl_fd, "226 Transfer complete.");
    } else {
        send_reply(cs->ctrl_fd, "426 Transfer aborted.");
    }
}

static void handle_pasv(ClientSession *cs) {
    close_data_setup(cs);

    struct sockaddr_in local_addr;
    socklen_t llen = sizeof(local_addr);
    if (getsockname(cs->ctrl_fd, (struct sockaddr *)&local_addr, &llen) != 0) {
        send_reply(cs->ctrl_fd, "425 Failed to inspect local address.");
        return;
    }

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        send_reply(cs->ctrl_fd, "425 Failed to create passive socket.");
        return;
    }
    int opt = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in bind_addr;
    memset(&bind_addr, 0, sizeof(bind_addr));
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_addr = local_addr.sin_addr;
    bind_addr.sin_port = 0;

    if (bind(lfd, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) != 0 ||
        listen(lfd, 1) != 0) {
        close(lfd);
        send_reply(cs->ctrl_fd, "425 Failed to bind passive socket.");
        return;
    }

    socklen_t blen = sizeof(bind_addr);
    if (getsockname(lfd, (struct sockaddr *)&bind_addr, &blen) != 0) {
        close(lfd);
        send_reply(cs->ctrl_fd, "425 Failed to get passive port.");
        return;
    }

    uint32_t ip = ntohl(bind_addr.sin_addr.s_addr);
    uint16_t port = ntohs(bind_addr.sin_port);
    cs->pasv_fd = lfd;
    send_reply(cs->ctrl_fd,
               "227 Entering Passive Mode (%u,%u,%u,%u,%u,%u).",
               (ip >> 24) & 0xffu, (ip >> 16) & 0xffu,
               (ip >> 8) & 0xffu, ip & 0xffu,
               (port >> 8) & 0xffu, port & 0xffu);
}

static void handle_port(ClientSession *cs, const char *arg) {
    close_data_setup(cs);
    unsigned int h1, h2, h3, h4, p1, p2;
    if (!arg || sscanf(arg, "%u,%u,%u,%u,%u,%u", &h1, &h2, &h3, &h4, &p1, &p2) != 6 ||
        h1 > 255 || h2 > 255 || h3 > 255 || h4 > 255 || p1 > 255 || p2 > 255) {
        send_reply(cs->ctrl_fd, "501 Invalid PORT argument.");
        return;
    }
    memset(&cs->port_addr, 0, sizeof(cs->port_addr));
    cs->port_addr.sin_family = AF_INET;
    cs->port_addr.sin_port = htons((uint16_t)((p1 << 8) | p2));
    uint32_t ip = (h1 << 24) | (h2 << 16) | (h3 << 8) | h4;
    cs->port_addr.sin_addr.s_addr = htonl(ip);
    cs->has_port_addr = true;
    send_reply(cs->ctrl_fd, "200 PORT command successful.");
}

static bool process_command(ClientSession *cs, char *line) {
    // Trim trailing CR/LF
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) {
        line[--len] = '\0';
    }
    if (len == 0) {
        return true;
    }

    char cmd[32] = {0};
    const char *arg = "";
    size_t i = 0;
    while (i < len && !isspace((unsigned char)line[i]) && i < sizeof(cmd) - 1) {
        cmd[i] = (char)toupper((unsigned char)line[i]);
        i++;
    }
    cmd[i] = '\0';
    while (i < len && isspace((unsigned char)line[i])) {
        i++;
    }
    if (i < len) {
        arg = line + i;
    }

    if (strcmp(cmd, "USER") == 0) {
        send_reply(cs->ctrl_fd, "331 Anonymous login ok, send password (anything).");
    } else if (strcmp(cmd, "PASS") == 0) {
        send_reply(cs->ctrl_fd, "230 Logged in.");
    } else if (strcmp(cmd, "SYST") == 0) {
        send_reply(cs->ctrl_fd, "215 UNIX Type: L8");
    } else if (strcmp(cmd, "FEAT") == 0) {
        static const char kFeat[] =
            "211-Features:\r\n"
            " MLSD\r\n"
            " PASV\r\n"
            " REST STREAM\r\n"
            " SIZE\r\n"
            " UTF8\r\n"
            " TVFS\r\n"
            "211 End\r\n";
        send_all(cs->ctrl_fd, kFeat, sizeof(kFeat) - 1);
    } else if (strcmp(cmd, "OPTS") == 0) {
        send_reply(cs->ctrl_fd, "200 OK.");
    } else if (strcmp(cmd, "TYPE") == 0) {
        send_reply(cs->ctrl_fd, "200 Type set to %s.", (arg[0] ? arg : "I"));
    } else if (strcmp(cmd, "NOOP") == 0) {
        send_reply(cs->ctrl_fd, "200 OK.");
    } else if (strcmp(cmd, "PWD") == 0 || strcmp(cmd, "XPWD") == 0) {
        send_reply(cs->ctrl_fd, "257 \"%s\" is current directory.", cs->cwd);
    } else if (strcmp(cmd, "CWD") == 0) {
        char virt[PATH_MAX], real[PATH_MAX];
        struct stat st;
        if (resolve_ftp_path(cs->srv, cs->cwd, arg, virt, sizeof(virt), real, sizeof(real)) &&
            stat(real, &st) == 0 && S_ISDIR(st.st_mode)) {
            snprintf(cs->cwd, sizeof(cs->cwd), "%s", virt);
            send_reply(cs->ctrl_fd, "250 Directory changed to %s.", cs->cwd);
        } else {
            send_reply(cs->ctrl_fd, "550 Failed to change directory.");
        }
    } else if (strcmp(cmd, "CDUP") == 0 || strcmp(cmd, "XCUP") == 0) {
        char parent[PATH_MAX];
        if (fs_path_parent(cs->cwd, parent, sizeof(parent))) {
            snprintf(cs->cwd, sizeof(cs->cwd), "%s", parent);
        }
        send_reply(cs->ctrl_fd, "250 Directory changed to %s.", cs->cwd);
    } else if (strcmp(cmd, "PASV") == 0) {
        handle_pasv(cs);
    } else if (strcmp(cmd, "PORT") == 0) {
        handle_port(cs, arg);
    } else if (strcmp(cmd, "LIST") == 0) {
        handle_list(cs, arg, 0);
    } else if (strcmp(cmd, "NLST") == 0) {
        handle_list(cs, arg, 1);
    } else if (strcmp(cmd, "MLSD") == 0) {
        handle_list(cs, arg, 2);
    } else if (strcmp(cmd, "SIZE") == 0) {
        char virt[PATH_MAX], real[PATH_MAX];
        struct stat st;
        if (resolve_ftp_path(cs->srv, cs->cwd, arg, virt, sizeof(virt), real, sizeof(real)) &&
            stat(real, &st) == 0 && !S_ISDIR(st.st_mode)) {
            send_reply(cs->ctrl_fd, "213 %llu", (unsigned long long)(st.st_size > 0 ? st.st_size : 0));
        } else {
            send_reply(cs->ctrl_fd, "550 Could not get file size.");
        }
    } else if (strcmp(cmd, "REST") == 0) {
        char *endp = NULL;
        unsigned long long val = strtoull(arg, &endp, 10);
        if (endp == arg) {
            send_reply(cs->ctrl_fd, "501 Invalid REST offset.");
        } else {
            cs->restart_offset = (uint64_t)val;
            send_reply(cs->ctrl_fd, "350 Restart position accepted (%llu).", val);
        }
    } else if (strcmp(cmd, "RETR") == 0) {
        handle_retr(cs, arg);
    } else if (strcmp(cmd, "STOR") == 0) {
        handle_store(cs, arg, false);
    } else if (strcmp(cmd, "APPE") == 0) {
        handle_store(cs, arg, true);
    } else if (strcmp(cmd, "DELE") == 0) {
        char virt[PATH_MAX], real[PATH_MAX];
        if (resolve_ftp_path(cs->srv, cs->cwd, arg, virt, sizeof(virt), real, sizeof(real)) &&
            unlink(real) == 0) {
            bump_mutation(cs->srv);
            ftp_log(cs->srv, "%s DELE %s", cs->client_ip, virt);
            send_reply(cs->ctrl_fd, "250 Deleted.");
        } else {
            send_reply(cs->ctrl_fd, "550 Delete failed: %s", strerror(errno));
        }
    } else if (strcmp(cmd, "MKD") == 0 || strcmp(cmd, "XMKD") == 0) {
        char virt[PATH_MAX], real[PATH_MAX];
        if (resolve_ftp_path(cs->srv, cs->cwd, arg, virt, sizeof(virt), real, sizeof(real)) &&
            mkdir(real, 0755) == 0) {
            bump_mutation(cs->srv);
            ftp_log(cs->srv, "%s MKD %s", cs->client_ip, virt);
            send_reply(cs->ctrl_fd, "257 \"%s\" created.", virt);
        } else {
            send_reply(cs->ctrl_fd, "550 Create directory failed: %s", strerror(errno));
        }
    } else if (strcmp(cmd, "RMD") == 0 || strcmp(cmd, "XRMD") == 0) {
        char virt[PATH_MAX], real[PATH_MAX];
        if (resolve_ftp_path(cs->srv, cs->cwd, arg, virt, sizeof(virt), real, sizeof(real)) &&
            strcmp(virt, "/") != 0 && rmdir(real) == 0) {
            bump_mutation(cs->srv);
            ftp_log(cs->srv, "%s RMD %s", cs->client_ip, virt);
            send_reply(cs->ctrl_fd, "250 Directory removed.");
        } else {
            send_reply(cs->ctrl_fd, "550 Remove directory failed.");
        }
    } else if (strcmp(cmd, "RNFR") == 0) {
        char virt[PATH_MAX], real[PATH_MAX];
        struct stat st;
        if (resolve_ftp_path(cs->srv, cs->cwd, arg, virt, sizeof(virt), real, sizeof(real)) &&
            lstat(real, &st) == 0) {
            snprintf(cs->rename_from, sizeof(cs->rename_from), "%s", real);
            cs->has_rename_from = true;
            send_reply(cs->ctrl_fd, "350 Ready for RNTO.");
        } else {
            cs->has_rename_from = false;
            send_reply(cs->ctrl_fd, "550 File not found.");
        }
    } else if (strcmp(cmd, "RNTO") == 0) {
        char virt[PATH_MAX], real[PATH_MAX];
        if (!cs->has_rename_from) {
            send_reply(cs->ctrl_fd, "503 RNFR required first.");
        } else if (resolve_ftp_path(cs->srv, cs->cwd, arg, virt, sizeof(virt), real, sizeof(real)) &&
                   rename(cs->rename_from, real) == 0) {
            cs->has_rename_from = false;
            bump_mutation(cs->srv);
            ftp_log(cs->srv, "%s RNTO %s", cs->client_ip, virt);
            send_reply(cs->ctrl_fd, "250 Rename successful.");
        } else {
            cs->has_rename_from = false;
            send_reply(cs->ctrl_fd, "550 Rename failed: %s", strerror(errno));
        }
    } else if (strcmp(cmd, "SITE") == 0) {
        char sub[16] = {0};
        unsigned int mode_val = 0;
        const char *p = arg;
        size_t s = 0;
        while (*p && !isspace((unsigned char)*p) && s < sizeof(sub) - 1) {
            sub[s++] = (char)toupper((unsigned char)*p++);
        }
        while (*p && isspace((unsigned char)*p)) {
            p++;
        }
        if (strcmp(sub, "CHMOD") == 0 && sscanf(p, "%o", &mode_val) == 1) {
            while (*p && !isspace((unsigned char)*p)) {
                p++;
            }
            while (*p && isspace((unsigned char)*p)) {
                p++;
            }
            char virt[PATH_MAX], real[PATH_MAX];
            if (*p && resolve_ftp_path(cs->srv, cs->cwd, p, virt, sizeof(virt), real, sizeof(real)) &&
                chmod(real, (mode_t)(mode_val & 07777)) == 0) {
                bump_mutation(cs->srv);
                ftp_log(cs->srv, "%s CHMOD %o %s", cs->client_ip, mode_val, virt);
                send_reply(cs->ctrl_fd, "200 SITE CHMOD ok.");
            } else {
                send_reply(cs->ctrl_fd, "550 SITE CHMOD failed.");
            }
        } else {
            send_reply(cs->ctrl_fd, "502 SITE command not implemented.");
        }
    } else if (strcmp(cmd, "QUIT") == 0) {
        send_reply(cs->ctrl_fd, "221 Goodbye.");
        return false;
    } else {
        send_reply(cs->ctrl_fd, "502 Command not implemented.");
    }
    return true;
}

static void *client_thread_main(void *arg) {
    ClientSlot *slot = (ClientSlot *)arg;
    FtpServer *srv = slot->srv;

    ClientSession cs;
    memset(&cs, 0, sizeof(cs));
    cs.srv = srv;
    cs.ctrl_fd = slot->ctrl_fd;
    cs.pasv_fd = -1;
    snprintf(cs.cwd, sizeof(cs.cwd), "/");
    inet_ntop(AF_INET, &slot->addr.sin_addr, cs.client_ip, sizeof(cs.client_ip));
    if (!cs.client_ip[0]) {
        snprintf(cs.client_ip, sizeof(cs.client_ip), "unknown");
    }

    ftp_log(srv, "%s connected", cs.client_ip);
    send_reply(cs.ctrl_fd, "220 PS5Filer FTP Server Ready");

    bool keep_open = true;
    while (keep_open && !is_stopping(srv)) {
        struct pollfd pfd;
        pfd.fd = cs.ctrl_fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 200);
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (pr == 0) {
            continue;
        }
        size_t avail = sizeof(cs.recv_buf) - 1 - cs.recv_len;
        if (avail == 0) {
            cs.recv_len = 0;
            avail = sizeof(cs.recv_buf) - 1;
        }
        ssize_t n = recv(cs.ctrl_fd, cs.recv_buf + cs.recv_len, avail, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) {
                continue;
            }
            break;
        }
        cs.recv_len += (size_t)n;
        cs.recv_buf[cs.recv_len] = '\0';

        char *start = cs.recv_buf;
        char *nl;
        while (keep_open && (nl = memchr(start, '\n', (size_t)(cs.recv_buf + cs.recv_len - start))) != NULL) {
            *nl = '\0';
            keep_open = process_command(&cs, start);
            start = nl + 1;
        }
        size_t rem = (size_t)(cs.recv_buf + cs.recv_len - start);
        if (rem > 0 && start != cs.recv_buf) {
            memmove(cs.recv_buf, start, rem);
        }
        cs.recv_len = rem;
    }

    close_data_setup(&cs);
    close(cs.ctrl_fd);
    ftp_log(srv, "%s disconnected", cs.client_ip);

    pthread_mutex_lock(&srv->mu);
    slot->ctrl_fd = -1;
    slot->finished = true;
    if (srv->active_clients > 0) {
        srv->active_clients--;
    }
    pthread_mutex_unlock(&srv->mu);
    return NULL;
}

static void reap_finished_clients_locked(FtpServer *srv) {
    for (int i = 0; i < FTP_MAX_CLIENTS; i++) {
        if (srv->clients[i].in_use && srv->clients[i].finished) {
            pthread_t th = srv->clients[i].thread;
            bool valid = srv->clients[i].thread_valid;
            srv->clients[i].in_use = false;
            srv->clients[i].finished = false;
            srv->clients[i].thread_valid = false;
            if (valid) {
                pthread_mutex_unlock(&srv->mu);
                pthread_join(th, NULL);
                pthread_mutex_lock(&srv->mu);
            }
        }
    }
}

static void *accept_thread_main(void *arg) {
    FtpServer *srv = (FtpServer *)arg;
    while (!is_stopping(srv)) {
        pthread_mutex_lock(&srv->mu);
        reap_finished_clients_locked(srv);
        int lfd = srv->listen_fd;
        pthread_mutex_unlock(&srv->mu);

        if (lfd < 0) {
            break;
        }

        struct pollfd pfd;
        pfd.fd = lfd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 150);
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (pr == 0) {
            continue;
        }

        struct sockaddr_in caddr;
        socklen_t clen = sizeof(caddr);
        int cfd = accept(lfd, (struct sockaddr *)&caddr, &clen);
        if (cfd < 0) {
            if (errno == EINTR || errno == EAGAIN) {
                continue;
            }
            if (is_stopping(srv)) {
                break;
            }
            continue;
        }

        pthread_mutex_lock(&srv->mu);
        reap_finished_clients_locked(srv);
        int free_idx = -1;
        for (int i = 0; i < FTP_MAX_CLIENTS; i++) {
            if (!srv->clients[i].in_use) {
                free_idx = i;
                break;
            }
        }
        if (free_idx < 0 || srv->stopping) {
            pthread_mutex_unlock(&srv->mu);
            send_reply(cfd, "421 Too many connections.");
            close(cfd);
            continue;
        }

        ClientSlot *slot = &srv->clients[free_idx];
        slot->in_use = true;
        slot->finished = false;
        slot->thread_valid = false;
        slot->ctrl_fd = cfd;
        slot->addr = caddr;
        slot->srv = srv;
        srv->active_clients++;
        srv->total_connections++;

        if (pthread_create(&slot->thread, NULL, client_thread_main, slot) != 0) {
            slot->in_use = false;
            slot->ctrl_fd = -1;
            srv->active_clients--;
            pthread_mutex_unlock(&srv->mu);
            send_reply(cfd, "421 Server busy.");
            close(cfd);
            continue;
        }
        slot->thread_valid = true;
        pthread_mutex_unlock(&srv->mu);
    }
    return NULL;
}

FtpServer *ftp_server_create(uint16_t port, const char *jail_root) {
    FtpServer *srv = calloc(1, sizeof(FtpServer));
    if (!srv) {
        return NULL;
    }
    srv->requested_port = port;
    srv->listen_fd = -1;
    for (int i = 0; i < FTP_MAX_CLIENTS; i++) {
        srv->clients[i].ctrl_fd = -1;
    }
    pthread_mutex_init(&srv->mu, NULL);
    platform_get_local_ip(srv->bind_ip, sizeof(srv->bind_ip));

    if (jail_root && jail_root[0] && strcmp(jail_root, "/") != 0) {
        if (fs_path_normalize("/", jail_root, srv->jail_root, sizeof(srv->jail_root))) {
            srv->has_jail = true;
        }
    }
    return srv;
}

bool ftp_server_set_port(FtpServer *srv, uint16_t port) {
    if (!srv) {
        return false;
    }
    pthread_mutex_lock(&srv->mu);
    if (srv->running) {
        pthread_mutex_unlock(&srv->mu);
        return false;
    }
    srv->requested_port = port;
    srv->bound_port = 0;
    pthread_mutex_unlock(&srv->mu);
    return true;
}

bool ftp_server_start(FtpServer *srv, char *err, size_t err_sz) {
    if (!srv) {
        ftp_set_err(err, err_sz, "Server is NULL");
        return false;
    }

    pthread_mutex_lock(&srv->mu);
    if (srv->running) {
        pthread_mutex_unlock(&srv->mu);
        return true;
    }
    srv->stopping = false;
    srv->last_error[0] = '\0';
    pthread_mutex_unlock(&srv->mu);

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        ftp_set_err(err, err_sz, "socket failed: %s", strerror(errno));
        pthread_mutex_lock(&srv->mu);
        snprintf(srv->last_error, sizeof(srv->last_error), "%s", err ? err : "socket failed");
        pthread_mutex_unlock(&srv->mu);
        return false;
    }

    int opt = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(srv->requested_port);

    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        char msg[128];
        snprintf(msg, sizeof(msg), "bind port %u failed: %s", srv->requested_port, strerror(errno));
        close(lfd);
        ftp_set_err(err, err_sz, "%s", msg);
        pthread_mutex_lock(&srv->mu);
        snprintf(srv->last_error, sizeof(srv->last_error), "%s", msg);
        pthread_mutex_unlock(&srv->mu);
        return false;
    }

    if (listen(lfd, 16) != 0) {
        char msg[128];
        snprintf(msg, sizeof(msg), "listen failed: %s", strerror(errno));
        close(lfd);
        ftp_set_err(err, err_sz, "%s", msg);
        pthread_mutex_lock(&srv->mu);
        snprintf(srv->last_error, sizeof(srv->last_error), "%s", msg);
        pthread_mutex_unlock(&srv->mu);
        return false;
    }

    socklen_t alen = sizeof(addr);
    uint16_t bound = srv->requested_port;
    if (getsockname(lfd, (struct sockaddr *)&addr, &alen) == 0) {
        bound = ntohs(addr.sin_port);
    }

    char ip[64];
    platform_get_local_ip(ip, sizeof(ip));

    pthread_mutex_lock(&srv->mu);
    srv->listen_fd = lfd;
    srv->bound_port = bound;
    srv->running = true;
    snprintf(srv->bind_ip, sizeof(srv->bind_ip), "%s", ip);
    if (pthread_create(&srv->accept_thread, NULL, accept_thread_main, srv) != 0) {
        srv->running = false;
        srv->listen_fd = -1;
        snprintf(srv->last_error, sizeof(srv->last_error), "Failed to spawn accept thread");
        pthread_mutex_unlock(&srv->mu);
        close(lfd);
        ftp_set_err(err, err_sz, "Failed to spawn accept thread");
        return false;
    }
    srv->accept_thread_valid = true;
    pthread_mutex_unlock(&srv->mu);

    ftp_log(srv, "FTP listening on %s:%u", ip, bound);
    return true;
}

void ftp_server_stop(FtpServer *srv) {
    if (!srv) {
        return;
    }

    pthread_mutex_lock(&srv->mu);
    if (!srv->running && !srv->accept_thread_valid) {
        pthread_mutex_unlock(&srv->mu);
        return;
    }
    srv->stopping = true;
    int lfd = srv->listen_fd;
    srv->listen_fd = -1;
    pthread_t ath = srv->accept_thread;
    bool ath_valid = srv->accept_thread_valid;
    srv->accept_thread_valid = false;
    pthread_mutex_unlock(&srv->mu);

    if (lfd >= 0) {
        shutdown(lfd, SHUT_RDWR);
        close(lfd);
    }
    if (ath_valid) {
        pthread_join(ath, NULL);
    }

    // Join all active client threads cleanly
    for (int i = 0; i < FTP_MAX_CLIENTS; i++) {
        pthread_mutex_lock(&srv->mu);
        bool join_it = srv->clients[i].in_use && srv->clients[i].thread_valid;
        pthread_t cth = srv->clients[i].thread;
        if (join_it) {
            srv->clients[i].thread_valid = false;
        }
        pthread_mutex_unlock(&srv->mu);

        if (join_it) {
            pthread_join(cth, NULL);
            pthread_mutex_lock(&srv->mu);
            srv->clients[i].in_use = false;
            srv->clients[i].finished = false;
            pthread_mutex_unlock(&srv->mu);
        }
    }

    pthread_mutex_lock(&srv->mu);
    srv->running = false;
    srv->stopping = false;
    srv->active_clients = 0;
    pthread_mutex_unlock(&srv->mu);

    ftp_log(srv, "FTP server stopped");
}

void ftp_server_destroy(FtpServer *srv) {
    if (!srv) {
        return;
    }
    ftp_server_stop(srv);
    pthread_mutex_destroy(&srv->mu);
    free(srv);
}

void ftp_server_get_stats(FtpServer *srv, FtpStats *out) {
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (!srv) {
        return;
    }
    pthread_mutex_lock(&srv->mu);
    out->running = srv->running;
    out->port = srv->bound_port ? srv->bound_port : srv->requested_port;
    snprintf(out->bind_ip, sizeof(out->bind_ip), "%s", srv->bind_ip);
    out->active_clients = srv->active_clients;
    out->total_connections = srv->total_connections;
    out->bytes_sent = srv->bytes_sent;
    out->bytes_received = srv->bytes_received;
    out->fs_mutation_seq = srv->fs_mutation_seq;
    snprintf(out->last_error, sizeof(out->last_error), "%s", srv->last_error);
    pthread_mutex_unlock(&srv->mu);
}

size_t ftp_server_get_logs(FtpServer *srv, FtpLogEntry *out, size_t max_entries) {
    if (!srv || !out || max_entries == 0) {
        return 0;
    }
    pthread_mutex_lock(&srv->mu);
    size_t n = srv->log_count < max_entries ? srv->log_count : max_entries;
    for (size_t i = 0; i < n; i++) {
        size_t idx = (srv->log_head + i) % FTP_MAX_LOG_ENTRIES;
        out[i] = srv->logs[idx];
    }
    pthread_mutex_unlock(&srv->mu);
    return n;
}

uint16_t ftp_server_get_port(FtpServer *srv) {
    if (!srv) {
        return 0;
    }
    pthread_mutex_lock(&srv->mu);
    uint16_t p = srv->bound_port ? srv->bound_port : srv->requested_port;
    pthread_mutex_unlock(&srv->mu);
    return p;
}
