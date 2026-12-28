#define _GNU_SOURCE
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "fs/fs_ops.h"
#include "ftp/ftp_server.h"

#define CHECK(expr)                                                                    \
    do {                                                                               \
        if (!(expr)) {                                                                 \
            fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #expr); \
            exit(1);                                                                   \
        }                                                                              \
    } while (0)

static int tcp_connect(uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(fd >= 0);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    CHECK(inet_pton(AF_INET, "127.0.0.1", &sa.sin_addr) == 1);
    CHECK(connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0);
    return fd;
}

static void send_line(int fd, const char *line) {
    size_t len = strlen(line);
    CHECK(send(fd, line, len, 0) == (ssize_t)len);
    CHECK(send(fd, "\r\n", 2, 0) == 2);
}

static int read_reply(int fd, char *out, size_t out_sz) {
    size_t pos = 0;
    int code = 0;
    bool multiline = false;
    while (pos + 1 < out_sz) {
        char c;
        ssize_t n = recv(fd, &c, 1, 0);
        CHECK(n == 1);
        out[pos++] = c;
        out[pos] = '\0';
        if (c == '\n') {
            // Find start of line we just ended
            size_t line_start = pos - 1;
            while (line_start > 0 && out[line_start - 1] != '\n') {
                line_start--;
            }
            const char *ln = out + line_start;
            if (!multiline && strlen(ln) >= 4 && ln[3] == '-') {
                multiline = true;
                code = atoi(ln);
            } else if (multiline && strlen(ln) >= 4 && atoi(ln) == code && ln[3] == ' ') {
                return code;
            } else if (!multiline && strlen(ln) >= 4 && ln[3] == ' ') {
                return atoi(ln);
            }
        }
    }
    return code;
}

static int open_pasv(int ctrl_fd) {
    char buf[512];
    send_line(ctrl_fd, "PASV");
    int code = read_reply(ctrl_fd, buf, sizeof(buf));
    CHECK(code == 227);
    const char *p = strchr(buf, '(');
    CHECK(p != NULL);
    unsigned int h1, h2, h3, h4, p1, p2;
    CHECK(sscanf(p + 1, "%u,%u,%u,%u,%u,%u", &h1, &h2, &h3, &h4, &p1, &p2) == 6);
    uint16_t port = (uint16_t)((p1 << 8) | p2);
    return tcp_connect(port);
}

static uint8_t *recv_all_alloc(int fd, size_t *out_len) {
    size_t cap = 4096;
    size_t len = 0;
    uint8_t *buf = malloc(cap);
    CHECK(buf != NULL);
    for (;;) {
        if (len == cap) {
            cap *= 2;
            buf = realloc(buf, cap);
            CHECK(buf != NULL);
        }
        ssize_t n = recv(fd, buf + len, cap - len, 0);
        CHECK(n >= 0);
        if (n == 0) {
            break;
        }
        len += (size_t)n;
    }
    *out_len = len;
    return buf;
}

static void send_all(int fd, const uint8_t *data, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, data + off, len - off, 0);
        CHECK(n > 0);
        off += (size_t)n;
    }
}

int main(void) {
    char tmpl[] = "/tmp/ps5filer_test_ftp_XXXXXX";
    char *root = mkdtemp(tmpl);
    CHECK(root != NULL);

    FtpServer *srv = ftp_server_create(0, root);
    CHECK(srv != NULL);

    char err[256] = {0};
    CHECK(ftp_server_start(srv, err, sizeof(err)));
    uint16_t port = ftp_server_get_port(srv);
    CHECK(port > 0);

    char rep[2048];
    int c1 = tcp_connect(port);
    CHECK(read_reply(c1, rep, sizeof(rep)) == 220);

    // Concurrent second client
    int c2 = tcp_connect(port);
    CHECK(read_reply(c2, rep, sizeof(rep)) == 220);
    send_line(c2, "USER anon");
    CHECK(read_reply(c2, rep, sizeof(rep)) == 331);
    send_line(c2, "PASS anon");
    CHECK(read_reply(c2, rep, sizeof(rep)) == 230);
    send_line(c2, "NOOP");
    CHECK(read_reply(c2, rep, sizeof(rep)) == 200);

    // Exercise commands on client 1
    send_line(c1, "USER anonymous");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 331);
    send_line(c1, "PASS guest");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 230);
    send_line(c1, "SYST");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 215);
    send_line(c1, "FEAT");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 211);
    send_line(c1, "TYPE I");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 200);
    send_line(c1, "PWD");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 257);
    CHECK(strstr(rep, "\"/\"") != NULL);

    // MKD / CWD / CDUP
    send_line(c1, "MKD sub");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 257);
    send_line(c1, "CWD sub");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 250);
    send_line(c1, "PWD");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 257);
    CHECK(strstr(rep, "\"/sub\"") != NULL);

    // Binary STOR (>200KB containing all byte values 0..255)
    const size_t payload_sz = 220 * 1024 + 37;
    uint8_t *payload = malloc(payload_sz);
    CHECK(payload != NULL);
    for (size_t i = 0; i < payload_sz; i++) {
        payload[i] = (uint8_t)(i & 0xffu);
    }

    int dfd = open_pasv(c1);
    send_line(c1, "STOR test.bin");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 150);
    send_all(dfd, payload, payload_sz);
    close(dfd);
    CHECK(read_reply(c1, rep, sizeof(rep)) == 226);

    // SIZE check
    send_line(c1, "SIZE test.bin");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 213);
    CHECK(strstr(rep, "225317") != NULL);

    // Full RETR byte-for-byte check
    dfd = open_pasv(c1);
    send_line(c1, "RETR test.bin");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 150);
    size_t got_len = 0;
    uint8_t *got = recv_all_alloc(dfd, &got_len);
    close(dfd);
    CHECK(read_reply(c1, rep, sizeof(rep)) == 226);
    CHECK(got_len == payload_sz);
    CHECK(memcmp(got, payload, payload_sz) == 0);
    free(got);

    // REST + RETR partial resume
    const size_t skip = 10000;
    char rest_cmd[64];
    snprintf(rest_cmd, sizeof(rest_cmd), "REST %zu", skip);
    send_line(c1, rest_cmd);
    CHECK(read_reply(c1, rep, sizeof(rep)) == 350);
    dfd = open_pasv(c1);
    send_line(c1, "RETR test.bin");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 150);
    got = recv_all_alloc(dfd, &got_len);
    close(dfd);
    CHECK(read_reply(c1, rep, sizeof(rep)) == 226);
    CHECK(got_len == payload_sz - skip);
    CHECK(memcmp(got, payload + skip, payload_sz - skip) == 0);
    free(got);
    free(payload);

    // APPE
    dfd = open_pasv(c1);
    send_line(c1, "STOR note.txt");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 150);
    send_all(dfd, (const uint8_t *)"hello ", 6);
    close(dfd);
    CHECK(read_reply(c1, rep, sizeof(rep)) == 226);

    dfd = open_pasv(c1);
    send_line(c1, "APPE note.txt");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 150);
    send_all(dfd, (const uint8_t *)"ps5", 3);
    close(dfd);
    CHECK(read_reply(c1, rep, sizeof(rep)) == 226);

    dfd = open_pasv(c1);
    send_line(c1, "RETR note.txt");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 150);
    got = recv_all_alloc(dfd, &got_len);
    close(dfd);
    CHECK(read_reply(c1, rep, sizeof(rep)) == 226);
    CHECK(got_len == 9 && memcmp(got, "hello ps5", 9) == 0);
    free(got);

    // LIST & MLSD
    dfd = open_pasv(c1);
    send_line(c1, "LIST");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 150);
    got = recv_all_alloc(dfd, &got_len);
    close(dfd);
    CHECK(read_reply(c1, rep, sizeof(rep)) == 226);
    got = realloc(got, got_len + 1);
    got[got_len] = '\0';
    CHECK(strstr((char *)got, "test.bin") != NULL);
    CHECK(strstr((char *)got, "note.txt") != NULL);
    free(got);

    dfd = open_pasv(c1);
    send_line(c1, "MLSD");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 150);
    got = recv_all_alloc(dfd, &got_len);
    close(dfd);
    CHECK(read_reply(c1, rep, sizeof(rep)) == 226);
    got = realloc(got, got_len + 1);
    got[got_len] = '\0';
    CHECK(strstr((char *)got, "type=file;") != NULL);
    free(got);

    // RNFR / RNTO / DELE / CDUP / RMD
    send_line(c1, "RNFR note.txt");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 350);
    send_line(c1, "RNTO note2.txt");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 250);
    send_line(c1, "DELE note2.txt");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 250);
    send_line(c1, "DELE test.bin");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 250);
    send_line(c1, "CDUP");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 250);
    send_line(c1, "RMD sub");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 250);

    // Stats & logs check before QUIT
    FtpStats stats;
    ftp_server_get_stats(srv, &stats);
    CHECK(stats.running);
    CHECK(stats.total_connections >= 2);
    CHECK(stats.bytes_sent > payload_sz);
    CHECK(stats.bytes_received > payload_sz);
    CHECK(stats.fs_mutation_seq >= 7);

    FtpLogEntry logs[FTP_MAX_LOG_ENTRIES];
    size_t nlogs = ftp_server_get_logs(srv, logs, FTP_MAX_LOG_ENTRIES);
    CHECK(nlogs >= 4);

    send_line(c1, "QUIT");
    CHECK(read_reply(c1, rep, sizeof(rep)) == 221);
    close(c1);

    send_line(c2, "QUIT");
    CHECK(read_reply(c2, rep, sizeof(rep)) == 221);
    close(c2);

    // Stop, test set_port guard and occupied-port fallback, and restart cleanly
    CHECK(!ftp_server_set_port(srv, 0));
    ftp_server_stop(srv);
    ftp_server_get_stats(srv, &stats);
    CHECK(!stats.running);

    // Occupy an ephemeral port to verify start failure and set_port recovery
    int blocker = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(blocker >= 0);
    struct sockaddr_in baddr;
    memset(&baddr, 0, sizeof(baddr));
    baddr.sin_family = AF_INET;
    baddr.sin_addr.s_addr = htonl(INADDR_ANY);
    baddr.sin_port = 0;
    CHECK(bind(blocker, (struct sockaddr *)&baddr, sizeof(baddr)) == 0);
    CHECK(listen(blocker, 1) == 0);
    socklen_t blen = sizeof(baddr);
    CHECK(getsockname(blocker, (struct sockaddr *)&baddr, &blen) == 0);
    uint16_t busy_port = ntohs(baddr.sin_port);
    CHECK(busy_port > 0);

    CHECK(ftp_server_set_port(srv, busy_port));
    CHECK(!ftp_server_start(srv, err, sizeof(err)));
    CHECK(ftp_server_set_port(srv, 0));
    CHECK(ftp_server_start(srv, err, sizeof(err)));
    close(blocker);

    uint16_t port2 = ftp_server_get_port(srv);
    CHECK(port2 > 0);
    int c3 = tcp_connect(port2);
    CHECK(read_reply(c3, rep, sizeof(rep)) == 220);
    send_line(c3, "QUIT");
    CHECK(read_reply(c3, rep, sizeof(rep)) == 221);
    close(c3);

    ftp_server_destroy(srv);
    CHECK(fs_delete_recursive(root, err, sizeof(err)));

    printf("test_ftp_server: all checks passed\n");
    return 0;
}
