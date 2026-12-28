#if !defined(__PROSPERO__) && !defined(__FreeBSD__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "control_api.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <json-c/json.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#include "fs/fs_ops.h"

#define API_MAX_BODY (64 * 1024)
#define API_MAX_REQ  (80 * 1024)

struct ControlApi {
    uint16_t requested_port;
    uint16_t bound_port;
    char token[128];
    JobQueue *queue;
    ControlApiCallbacks cbs;

    pthread_mutex_t mu;
    bool running;
    bool stopping;
    int listen_fd;
    pthread_t thread;
    bool thread_valid;
};

static bool const_time_eq(const char *a, const char *b) {
    size_t la = strlen(a);
    size_t lb = strlen(b);
    if (la == 0 || la != lb) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < la; i++) {
        diff |= (unsigned char)(a[i] ^ b[i]);
    }
    return diff == 0;
}

static bool send_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += (size_t)n;
    }
    return true;
}

static void send_json(int fd, int status, const char *status_text, struct json_object *obj) {
    const char *body = obj ? json_object_to_json_string(obj) : "{}";
    size_t blen = strlen(body);
    char hdr[512];
    int hlen = snprintf(hdr, sizeof(hdr),
                        "HTTP/1.1 %d %s\r\n"
                        "Content-Type: application/json\r\n"
                        "Content-Length: %zu\r\n"
                        "Connection: close\r\n\r\n",
                        status, status_text, blen);
    if (hlen > 0) send_all(fd, hdr, (size_t)hlen);
    if (blen > 0) send_all(fd, body, blen);
    if (obj) json_object_put(obj);
}

static void send_error(int fd, int status, const char *status_text, const char *msg) {
    struct json_object *o = json_object_new_object();
    json_object_object_add(o, "ok", json_object_new_boolean(0));
    json_object_object_add(o, "error", json_object_new_string(msg));
    send_json(fd, status, status_text, o);
}

static bool check_auth(ControlApi *api, const char *headers) {
    char tok[128];
    pthread_mutex_lock(&api->mu);
    snprintf(tok, sizeof(tok), "%s", api->token);
    pthread_mutex_unlock(&api->mu);
    if (!tok[0]) return false;

    const char *p = headers;
    while (*p) {
        const char *eol = strstr(p, "\r\n");
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len > 21 && strncasecmp(p, "Authorization:", 14) == 0) {
            const char *v = p + 14;
            while (v < p + len && (*v == ' ' || *v == '\t')) v++;
            if ((size_t)(p + len - v) > 7 && strncasecmp(v, "Bearer ", 7) == 0) {
                char got[256];
                size_t gl = (size_t)(p + len - (v + 7));
                if (gl >= sizeof(got)) gl = sizeof(got) - 1;
                memcpy(got, v + 7, gl);
                got[gl] = '\0';
                while (gl > 0 && (got[gl - 1] == ' ' || got[gl - 1] == '\t')) got[--gl] = '\0';
                return const_time_eq(tok, got);
            }
        }
        if (!eol) break;
        p = eol + 2;
    }
    return false;
}

static bool sanitize_filename(const char *raw, char *out, size_t out_sz) {
    if (!raw || !raw[0] || !out || out_sz < 2) return false;
    const char *base = strrchr(raw, '/');
    base = base ? base + 1 : raw;
    if (!base[0] || strcmp(base, ".") == 0 || strcmp(base, "..") == 0) return false;
    if (strchr(base, '\\') != NULL) return false;
    size_t len = strlen(base);
    if (len >= out_sz) len = out_sz - 1;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)base[i];
        if (c < 32 || c == 127) return false;
        out[i] = (char)c;
    }
    out[len] = '\0';
    return true;
}

static void handle_client(ControlApi *api, int fd) {
    char *req = calloc(1, API_MAX_REQ + 1);
    if (!req) {
        close(fd);
        return;
    }

    size_t got = 0;
    char *hdr_end = NULL;
    size_t content_len = 0;
    bool have_cl = false;

    for (;;) {
        struct pollfd pfd = {fd, POLLIN, 0};
        int pr = poll(&pfd, 1, 5000);
        if (pr <= 0) break;
        if (got >= API_MAX_REQ) break;
        ssize_t n = recv(fd, req + got, API_MAX_REQ - got, 0);
        if (n <= 0) break;
        got += (size_t)n;
        req[got] = '\0';
        if (!hdr_end) {
            hdr_end = strstr(req, "\r\n\r\n");
            if (hdr_end) {
                const char *p = req;
                while (p < hdr_end) {
                    const char *eol = strstr(p, "\r\n");
                    if (!eol || eol > hdr_end) eol = hdr_end;
                    if ((size_t)(eol - p) > 15 && strncasecmp(p, "Content-Length:", 15) == 0) {
                        content_len = (size_t)strtoul(p + 15, NULL, 10);
                        have_cl = true;
                        break;
                    }
                    p = eol + 2;
                }
                if (have_cl && content_len > API_MAX_BODY) {
                    send_error(fd, 413, "Payload Too Large", "Body exceeds 64 KiB limit");
                    free(req);
                    close(fd);
                    return;
                }
            }
        }
        if (hdr_end) {
            size_t body_have = got - (size_t)((hdr_end + 4) - req);
            if (!have_cl || body_have >= content_len) break;
        }
    }

    if (!hdr_end) {
        send_error(fd, 400, "Bad Request", "Incomplete HTTP request");
        free(req);
        close(fd);
        return;
    }

    *hdr_end = '\0';
    const char *body = hdr_end + 4;
    char *first_eol = strstr(req, "\r\n");
    if (!first_eol) {
        send_error(fd, 400, "Bad Request", "Malformed request line");
        free(req);
        close(fd);
        return;
    }
    char method[16] = {0};
    char path[256] = {0};
    if (sscanf(req, "%15s %255s", method, path) != 2) {
        send_error(fd, 400, "Bad Request", "Malformed request line");
        free(req);
        close(fd);
        return;
    }
    char *qmark = strchr(path, '?');
    if (qmark) *qmark = '\0';

    char sys_label[64] = {0}, local_ip[64] = {0}, dl_dir[PATH_MAX] = "/data/downloads";
    bool ftp_running = false;
    uint16_t ftp_port = 0;
    if (api->cbs.get_status) {
        api->cbs.get_status(api->cbs.userdata,
                            sys_label, sizeof(sys_label),
                            local_ip, sizeof(local_ip),
                            &ftp_running, &ftp_port,
                            dl_dir, sizeof(dl_dir));
    }

    // Unauthenticated liveness check
    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/ping") == 0) {
        pthread_mutex_lock(&api->mu);
        bool configured = (api->token[0] != '\0');
        pthread_mutex_unlock(&api->mu);
        struct json_object *o = json_object_new_object();
        json_object_object_add(o, "service", json_object_new_string("ps5filer"));
        json_object_object_add(o, "version", json_object_new_string("0.3.0"));
        json_object_object_add(o, "configured", json_object_new_boolean(configured));
        json_object_object_add(o, "ftp_running", json_object_new_boolean(ftp_running));
        json_object_object_add(o, "ftp_port", json_object_new_int((int)ftp_port));
        send_json(fd, 200, "OK", o);
        free(req);
        close(fd);
        return;
    }

    if (!check_auth(api, first_eol + 2)) {
        send_error(fd, 401, "Unauthorized", "Missing or invalid Bearer token");
        free(req);
        close(fd);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/status") == 0) {
        int active = 0, queued = 0;
        job_queue_get_snapshot(api->queue, NULL, 0, &active, &queued, NULL);
        FsDiskInfo di;
        fs_stat_disk(dl_dir, &di);

        struct json_object *o = json_object_new_object();
        json_object_object_add(o, "system_label", json_object_new_string(sys_label));
        json_object_object_add(o, "local_ip", json_object_new_string(local_ip));
        json_object_object_add(o, "ftp_running", json_object_new_boolean(ftp_running));
        json_object_object_add(o, "ftp_port", json_object_new_int((int)ftp_port));
        json_object_object_add(o, "active_jobs", json_object_new_int(active));
        json_object_object_add(o, "queued_jobs", json_object_new_int(queued));
        json_object_object_add(o, "default_download_dir", json_object_new_string(dl_dir));
        json_object_object_add(o, "disk_avail_bytes", json_object_new_int64((int64_t)di.avail_bytes));
        json_object_object_add(o, "disk_total_bytes", json_object_new_int64((int64_t)di.total_bytes));
        send_json(fd, 200, "OK", o);
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/queue") == 0) {
        JobInfo jobs[32];
        int active = 0, queued = 0;
        size_t n = job_queue_get_snapshot(api->queue, jobs, 32, &active, &queued, NULL);
        struct json_object *o = json_object_new_object();
        json_object_object_add(o, "active", json_object_new_int(active));
        json_object_object_add(o, "queued", json_object_new_int(queued));
        struct json_object *arr = json_object_new_array();
        for (size_t i = 0; i < n; i++) {
            struct json_object *j = json_object_new_object();
            json_object_object_add(j, "id", json_object_new_int64((int64_t)jobs[i].id));
            json_object_object_add(j, "type", json_object_new_string(job_type_label(jobs[i].type)));
            json_object_object_add(j, "state", json_object_new_string(job_state_label(jobs[i].state)));
            json_object_object_add(j, "label", json_object_new_string(jobs[i].label));
            json_object_object_add(j, "dst", json_object_new_string(jobs[i].dst));
            json_object_object_add(j, "detail", json_object_new_string(jobs[i].detail));
            json_object_object_add(j, "bytes_done", json_object_new_int64((int64_t)jobs[i].bytes_done));
            json_object_object_add(j, "bytes_total", json_object_new_int64((int64_t)jobs[i].bytes_total));
            json_object_object_add(j, "speed_bps", json_object_new_double(jobs[i].speed_bps));
            json_object_object_add(j, "eta_sec", json_object_new_int(jobs[i].eta_sec));
            json_object_array_add(arr, j);
        }
        json_object_object_add(o, "jobs", arr);
        send_json(fd, 200, "OK", o);
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/queue/torbox") == 0) {
        struct json_object *j = json_tokener_parse(body);
        if (!j || !json_object_is_type(j, json_type_object)) {
            if (j) json_object_put(j);
            send_error(fd, 400, "Bad Request", "Invalid JSON body");
        } else {
            TorboxJobParams p;
            memset(&p, 0, sizeof(p));
            p.file_id = -1;
            p.auto_extract = true;
            p.delete_after_extract = true;
            snprintf(p.dest_dir, sizeof(p.dest_dir), "%s", dl_dir);

            struct json_object *v = NULL;
            if (json_object_object_get_ex(j, "kind", &v) && json_object_is_type(v, json_type_string)) {
                const char *ks = json_object_get_string(v);
                if (strcasecmp(ks, "usenet") == 0) p.kind = TB_USENET;
                else if (strcasecmp(ks, "webdl") == 0) p.kind = TB_WEBDL;
                else p.kind = TB_TORRENT;
            }
            if (json_object_object_get_ex(j, "item_id", &v)) p.item_id = json_object_get_int64(v);
            if (json_object_object_get_ex(j, "file_id", &v) && !json_object_is_type(v, json_type_null)) {
                p.file_id = json_object_get_int64(v);
            }
            if (json_object_object_get_ex(j, "zip_link", &v)) p.zip_link = json_object_get_boolean(v) ? true : false;
            if (json_object_object_get_ex(j, "auto_extract", &v)) p.auto_extract = json_object_get_boolean(v) ? true : false;
            if (json_object_object_get_ex(j, "delete_after_extract", &v)) p.delete_after_extract = json_object_get_boolean(v) ? true : false;

            const char *raw_name = NULL;
            if (json_object_object_get_ex(j, "filename", &v) && json_object_is_type(v, json_type_string)) {
                raw_name = json_object_get_string(v);
            }
            if (json_object_object_get_ex(j, "dest_dir", &v) && json_object_is_type(v, json_type_string)) {
                const char *dd = json_object_get_string(v);
                if (dd && dd[0] == '/') {
                    fs_path_normalize("/", dd, p.dest_dir, sizeof(p.dest_dir));
                }
            }

            if (!sanitize_filename(raw_name, p.filename, sizeof(p.filename)) || p.item_id <= 0) {
                json_object_put(j);
                send_error(fd, 400, "Bad Request", "Valid item_id and filename required");
            } else {
                uint64_t jid = job_queue_enqueue_torbox(api->queue, &p);
                json_object_put(j);
                if (jid == 0) {
                    send_error(fd, 503, "Service Unavailable", "Transfer queue full");
                } else {
                    struct json_object *o = json_object_new_object();
                    json_object_object_add(o, "ok", json_object_new_boolean(1));
                    json_object_object_add(o, "job_id", json_object_new_int64((int64_t)jid));
                    send_json(fd, 202, "Accepted", o);
                }
            }
        }
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/queue/cancel") == 0) {
        struct json_object *j = json_tokener_parse(body);
        uint64_t jid = 0;
        if (j && json_object_is_type(j, json_type_object)) {
            struct json_object *v = NULL;
            if (json_object_object_get_ex(j, "job_id", &v)) jid = (uint64_t)json_object_get_int64(v);
        }
        if (j) json_object_put(j);
        if (jid == 0) {
            job_queue_cancel_active(api->queue);
        } else {
            job_queue_cancel(api->queue, jid);
        }
        struct json_object *o = json_object_new_object();
        json_object_object_add(o, "ok", json_object_new_boolean(1));
        send_json(fd, 200, "OK", o);
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/config/reload") == 0) {
        if (api->cbs.request_config_reload) {
            api->cbs.request_config_reload(api->cbs.userdata);
        }
        struct json_object *o = json_object_new_object();
        json_object_object_add(o, "ok", json_object_new_boolean(1));
        send_json(fd, 200, "OK", o);
    } else {
        send_error(fd, 404, "Not Found", "Unknown endpoint");
    }

    free(req);
    close(fd);
}

static void *server_loop(void *arg) {
    ControlApi *api = (ControlApi *)arg;
    for (;;) {
        pthread_mutex_lock(&api->mu);
        bool stop = api->stopping;
        int lfd = api->listen_fd;
        pthread_mutex_unlock(&api->mu);
        if (stop || lfd < 0) break;

        struct pollfd pfd = {lfd, POLLIN, 0};
        int pr = poll(&pfd, 1, 150);
        if (pr <= 0) continue;

        struct sockaddr_in caddr;
        socklen_t clen = sizeof(caddr);
        int cfd = accept(lfd, (struct sockaddr *)&caddr, &clen);
        if (cfd < 0) continue;
        handle_client(api, cfd);
    }
    return NULL;
}

ControlApi *control_api_create(uint16_t port,
                               const char *bearer_token,
                               JobQueue *queue,
                               const ControlApiCallbacks *cbs) {
    ControlApi *api = calloc(1, sizeof(ControlApi));
    if (!api) return NULL;
    api->requested_port = port;
    api->listen_fd = -1;
    api->queue = queue;
    if (cbs) api->cbs = *cbs;
    if (bearer_token) snprintf(api->token, sizeof(api->token), "%s", bearer_token);
    pthread_mutex_init(&api->mu, NULL);
    return api;
}

void control_api_set_token(ControlApi *api, const char *bearer_token) {
    if (!api) return;
    pthread_mutex_lock(&api->mu);
    snprintf(api->token, sizeof(api->token), "%s", bearer_token ? bearer_token : "");
    pthread_mutex_unlock(&api->mu);
}

bool control_api_start(ControlApi *api, char *err, size_t err_sz) {
    if (!api) return false;
    pthread_mutex_lock(&api->mu);
    if (api->running) {
        pthread_mutex_unlock(&api->mu);
        return true;
    }
    api->stopping = false;
    pthread_mutex_unlock(&api->mu);

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        if (err && err_sz > 0) snprintf(err, err_sz, "socket failed: %s", strerror(errno));
        return false;
    }
    int opt = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(api->requested_port);
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(lfd, 8) != 0) {
        if (err && err_sz > 0) snprintf(err, err_sz, "bind/listen %u failed: %s", api->requested_port, strerror(errno));
        close(lfd);
        return false;
    }
    socklen_t alen = sizeof(addr);
    uint16_t bound = api->requested_port;
    if (getsockname(lfd, (struct sockaddr *)&addr, &alen) == 0) bound = ntohs(addr.sin_port);

    pthread_mutex_lock(&api->mu);
    api->listen_fd = lfd;
    api->bound_port = bound;
    api->running = true;
    if (pthread_create(&api->thread, NULL, server_loop, api) != 0) {
        api->running = false;
        api->listen_fd = -1;
        pthread_mutex_unlock(&api->mu);
        close(lfd);
        if (err && err_sz > 0) snprintf(err, err_sz, "pthread_create failed");
        return false;
    }
    api->thread_valid = true;
    pthread_mutex_unlock(&api->mu);
    return true;
}

void control_api_stop(ControlApi *api) {
    if (!api) return;
    pthread_mutex_lock(&api->mu);
    api->stopping = true;
    int lfd = api->listen_fd;
    api->listen_fd = -1;
    pthread_t th = api->thread;
    bool valid = api->thread_valid;
    api->thread_valid = false;
    pthread_mutex_unlock(&api->mu);

    if (lfd >= 0) {
        shutdown(lfd, SHUT_RDWR);
        close(lfd);
    }
    if (valid) pthread_join(th, NULL);

    pthread_mutex_lock(&api->mu);
    api->running = false;
    api->stopping = false;
    pthread_mutex_unlock(&api->mu);
}

void control_api_destroy(ControlApi *api) {
    if (!api) return;
    control_api_stop(api);
    pthread_mutex_destroy(&api->mu);
    free(api);
}

uint16_t control_api_get_port(ControlApi *api) {
    if (!api) return 0;
    pthread_mutex_lock(&api->mu);
    uint16_t p = api->bound_port ? api->bound_port : api->requested_port;
    pthread_mutex_unlock(&api->mu);
    return p;
}
