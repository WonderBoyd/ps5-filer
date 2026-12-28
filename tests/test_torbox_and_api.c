#define _GNU_SOURCE
#include <archive.h>
#include <archive_entry.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "api/control_api.h"
#include "fs/fs_ops.h"
#include "jobs/job_queue.h"
#include "torbox/torbox.h"

#define CHECK(expr)                                                                    \
    do {                                                                               \
        if (!(expr)) {                                                                 \
            fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #expr); \
            exit(1);                                                                   \
        }                                                                              \
    } while (0)

typedef struct MockSrv {
    int lfd;
    uint16_t port;
    volatile bool stop;
    pthread_t th;
    uint8_t *zip_bytes;
    size_t zip_len;
} MockSrv;

static void send_http_raw(int fd, const char *status, const char *ctype, const void *body, size_t blen, const char *extra_hdr) {
    char hdr[512];
    int hlen = snprintf(hdr, sizeof(hdr),
                        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n%sConnection: close\r\n\r\n",
                        status, ctype, blen, extra_hdr ? extra_hdr : "");
    ssize_t w = send(fd, hdr, (size_t)hlen, 0);
    (void)w;
    size_t off = 0;
    while (off < blen) {
        ssize_t n = send(fd, (const uint8_t *)body + off, blen - off, 0);
        if (n <= 0) break;
        off += (size_t)n;
    }
}

static void *mock_loop(void *arg) {
    MockSrv *m = (MockSrv *)arg;
    while (!m->stop) {
        struct pollfd pfd = {m->lfd, POLLIN, 0};
        if (poll(&pfd, 1, 100) <= 0) continue;
        int fd = accept(m->lfd, NULL, NULL);
        if (fd < 0) continue;
        char req[8192] = {0};
        ssize_t n = recv(fd, req, sizeof(req) - 1, 0);
        if (n > 0) {
            if (strncmp(req, "GET /v1/api/torrents/mylist", 27) == 0) {
                CHECK(strstr(req, "Bearer test-tb-key") != NULL);
                const char *j =
                    "{\"success\":true,\"data\":[{\"id\":42,\"name\":\"demo.zip\",\"size\":1024,"
                    "\"download_state\":\"cached\",\"progress\":1.0,\"download_finished\":true,\"cached\":true,"
                    "\"files\":[{\"id\":7,\"name\":\"demo/hello.txt\",\"short_name\":\"hello.txt\",\"size\":12}]}]}";
                send_http_raw(fd, "200 OK", "application/json", j, strlen(j), NULL);
            } else if (strncmp(req, "GET /v1/api/torrents/requestdl", 30) == 0) {
                char j[256];
                snprintf(j, sizeof(j), "{\"success\":true,\"data\":\"http://127.0.0.1:%u/dl/demo.zip\"}", m->port);
                send_http_raw(fd, "200 OK", "application/json", j, strlen(j), NULL);
            } else if (strncmp(req, "POST /v1/api/torrents/createtorrent", 35) == 0 ||
                       strncmp(req, "POST /v1/api/webdl/createwebdownload", 36) == 0) {
                const char *j = "{\"success\":true,\"data\":{\"torrent_id\":99}}";
                send_http_raw(fd, "200 OK", "application/json", j, strlen(j), NULL);
            } else if (strncmp(req, "GET /dl/demo.zip", 16) == 0) {
                const char *rng = strcasestr(req, "Range: bytes=");
                if (rng) {
                    size_t start = (size_t)strtoul(rng + 13, NULL, 10);
                    if (start < m->zip_len) {
                        char eh[128];
                        snprintf(eh, sizeof(eh), "Content-Range: bytes %zu-%zu/%zu\r\n",
                                 start, m->zip_len - 1, m->zip_len);
                        send_http_raw(fd, "206 Partial Content", "application/octet-stream",
                                      m->zip_bytes + start, m->zip_len - start, eh);
                    } else {
                        send_http_raw(fd, "416 Range Not Satisfiable", "text/plain", "", 0, NULL);
                    }
                } else {
                    send_http_raw(fd, "200 OK", "application/octet-stream",
                                  m->zip_bytes, m->zip_len, NULL);
                }
            } else {
                send_http_raw(fd, "404 Not Found", "text/plain", "nope", 4, NULL);
            }
        }
        close(fd);
    }
    return NULL;
}

static uint8_t *build_test_zip(size_t *out_len) {
    char tmp[] = "/tmp/ps5filer_mkzip_XXXXXX";
    int fd = mkstemp(tmp);
    CHECK(fd >= 0);
    close(fd);

    struct archive *a = archive_write_new();
    CHECK(archive_write_set_format_zip(a) == ARCHIVE_OK);
    CHECK(archive_write_open_filename(a, tmp) == ARCHIVE_OK);
    struct archive_entry *e = archive_entry_new();
    const char *payload = "Hello from TorBox auto-extract!";
    archive_entry_set_pathname(e, "pkg/payload.txt");
    archive_entry_set_size(e, (la_int64_t)strlen(payload));
    archive_entry_set_filetype(e, AE_IFREG);
    archive_entry_set_perm(e, 0644);
    CHECK(archive_write_header(a, e) == ARCHIVE_OK);
    CHECK(archive_write_data(a, payload, strlen(payload)) == (la_ssize_t)strlen(payload));
    archive_entry_free(e);
    CHECK(archive_write_close(a) == ARCHIVE_OK);
    archive_write_free(a);

    FILE *fp = fopen(tmp, "rb");
    CHECK(fp != NULL);
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)sz);
    CHECK(buf != NULL);
    CHECK(fread(buf, 1, (size_t)sz, fp) == (size_t)sz);
    fclose(fp);
    unlink(tmp);
    *out_len = (size_t)sz;
    return buf;
}

static volatile int g_reload_count = 0;

static void cb_status(void *ud, char *sys, size_t ssz, char *ip, size_t isz,
                      bool *ftp_on, uint16_t *ftp_p, char *dl, size_t dsz) {
    snprintf(sys, ssz, "Test Host");
    snprintf(ip, isz, "127.0.0.1");
    *ftp_on = true;
    *ftp_p = 2122;
    snprintf(dl, dsz, "%s", (const char *)ud);
}

static void cb_reload(void *ud) {
    (void)ud;
    g_reload_count++;
}

static int http_call(uint16_t port, const char *req, char *out, size_t out_sz) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(fd >= 0);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &sa.sin_addr);
    CHECK(connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0);
    CHECK(send(fd, req, strlen(req), 0) == (ssize_t)strlen(req));
    size_t got = 0;
    while (got + 1 < out_sz) {
        ssize_t n = recv(fd, out + got, out_sz - 1 - got, 0);
        if (n <= 0) break;
        got += (size_t)n;
    }
    out[got] = '\0';
    close(fd);
    int status = 0;
    sscanf(out, "HTTP/1.1 %d", &status);
    return status;
}

int main(void) {
    char tmpl[] = "/tmp/ps5filer_test_tb_XXXXXX";
    char *root = mkdtemp(tmpl);
    CHECK(root != NULL);

    MockSrv mock;
    memset(&mock, 0, sizeof(mock));
    mock.zip_bytes = build_test_zip(&mock.zip_len);
    mock.lfd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(mock.lfd >= 0);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(bind(mock.lfd, (struct sockaddr *)&sa, sizeof(sa)) == 0);
    CHECK(listen(mock.lfd, 8) == 0);
    socklen_t sl = sizeof(sa);
    CHECK(getsockname(mock.lfd, (struct sockaddr *)&sa, &sl) == 0);
    mock.port = ntohs(sa.sin_port);
    CHECK(pthread_create(&mock.th, NULL, mock_loop, &mock) == 0);

    char base[128], err[256] = {0};
    snprintf(base, sizeof(base), "http://127.0.0.1:%u", mock.port);

    // 1. TorBox API calls
    TorboxList list = {0};
    CHECK(torbox_list(base, "test-tb-key", TB_TORRENT, &list, err, sizeof(err)));
    CHECK(list.count == 1 && list.items[0].id == 42 && list.items[0].file_count == 1);
    torbox_list_free(&list);

    char dl_url[512];
    CHECK(torbox_request_dl(base, "test-tb-key", TB_TORRENT, 42, 7, false, dl_url, sizeof(dl_url), err, sizeof(err)));
    CHECK(strstr(dl_url, "/dl/demo.zip") != NULL);

    CHECK(torbox_add_magnet(base, "test-tb-key", "magnet:?xt=urn:btih:0123", "demo", err, sizeof(err)));
    CHECK(torbox_add_webdl(base, "test-tb-key", "https://example.com/a.zip", "a", err, sizeof(err)));

    // 2. Partial .part resume download (HTTP 206)
    char resume_dst[PATH_MAX], resume_part[PATH_MAX + 16];
    CHECK(fs_path_join(root, "resumed.zip", resume_dst, sizeof(resume_dst)));
    snprintf(resume_part, sizeof(resume_part), "%s.part", resume_dst);
    FILE *pf = fopen(resume_part, "wb");
    CHECK(pf != NULL);
    CHECK(fwrite(mock.zip_bytes, 1, 20, pf) == 20);
    fclose(pf);
    CHECK(torbox_download_file(dl_url, resume_dst, NULL, NULL, NULL, err, sizeof(err)));
    struct stat st;
    CHECK(stat(resume_dst, &st) == 0 && (size_t)st.st_size == mock.zip_len);

    // 3. JobQueue + ControlApi end-to-end (ping, 401, queue torbox + auto-extract + delete archive, reload)
    JobQueue *q = job_queue_create();
    CHECK(q != NULL);
    job_queue_set_torbox_config(q, base, "test-tb-key");

    ControlApiCallbacks cbs = {root, cb_status, cb_reload};
    ControlApi *api = control_api_create(0, "secret-ctrl-tok", q, &cbs);
    CHECK(control_api_start(api, err, sizeof(err)));
    uint16_t aport = control_api_get_port(api);

    char resp[8192];
    CHECK(http_call(aport, "GET /api/ping HTTP/1.1\r\nHost: localhost\r\n\r\n", resp, sizeof(resp)) == 200);
    CHECK(strstr(resp, "\"ps5filer\"") != NULL);

    CHECK(http_call(aport, "GET /api/status HTTP/1.1\r\nHost: localhost\r\n\r\n", resp, sizeof(resp)) == 401);
    CHECK(http_call(aport, "GET /api/status HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer wrong\r\n\r\n", resp, sizeof(resp)) == 401);
    CHECK(http_call(aport, "GET /api/status HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer secret-ctrl-tok\r\n\r\n", resp, sizeof(resp)) == 200);

    char qreq[1024];
    const char *qbody = "{\"kind\":\"torrents\",\"item_id\":42,\"file_id\":7,\"filename\":\"demo.zip\",\"auto_extract\":true,\"delete_after_extract\":true}";
    snprintf(qreq, sizeof(qreq),
             "POST /api/queue/torbox HTTP/1.1\r\nHost: localhost\r\n"
             "Authorization: Bearer secret-ctrl-tok\r\nContent-Type: application/json\r\n"
             "Content-Length: %zu\r\n\r\n%s",
             strlen(qbody), qbody);
    CHECK(http_call(aport, qreq, resp, sizeof(resp)) == 202);

    // Wait for worker to download, extract, and delete demo.zip
    char extracted_txt[PATH_MAX], raw_zip[PATH_MAX];
    CHECK(fs_path_join(root, "demo/pkg/payload.txt", extracted_txt, sizeof(extracted_txt)));
    CHECK(fs_path_join(root, "demo.zip", raw_zip, sizeof(raw_zip)));
    bool done = false;
    for (int i = 0; i < 60; i++) {
        int act = 0, qd = 0;
        job_queue_get_snapshot(q, NULL, 0, &act, &qd, NULL);
        if (act == 0 && qd == 0) {
            done = true;
            break;
        }
        usleep(50000);
    }
    CHECK(done);
    CHECK(stat(extracted_txt, &st) == 0);
    CHECK(stat(raw_zip, &st) != 0); // auto-deleted after clean extract!

    CHECK(http_call(aport, "POST /api/config/reload HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer secret-ctrl-tok\r\nContent-Length: 0\r\n\r\n", resp, sizeof(resp)) == 200);
    CHECK(g_reload_count == 1);

    control_api_destroy(api);
    job_queue_destroy(q);

    mock.stop = true;
    shutdown(mock.lfd, SHUT_RDWR);
    close(mock.lfd);
    pthread_join(mock.th, NULL);
    free(mock.zip_bytes);

    CHECK(fs_delete_recursive(root, err, sizeof(err)));
    printf("test_torbox_and_api: all checks passed\n");
    return 0;
}
