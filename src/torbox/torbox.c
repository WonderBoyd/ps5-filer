#if !defined(__PROSPERO__) && !defined(__FreeBSD__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "torbox.h"

#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <json-c/json.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "embedded_cacert.h"
#include "fs/fs_ops.h"

#define TORBOX_DEFAULT_BASE "https://api.torbox.app"
#define TORBOX_MAX_JSON     (8 * 1024 * 1024)

const char *torbox_kind_api_seg(TorboxKind kind) {
    switch (kind) {
    case TB_USENET: return "usenet";
    case TB_WEBDL:  return "webdl";
    case TB_TORRENT:
    default:        return "torrents";
    }
}

const char *torbox_kind_id_param(TorboxKind kind) {
    switch (kind) {
    case TB_USENET: return "usenet_id";
    case TB_WEBDL:  return "web_id";
    case TB_TORRENT:
    default:        return "torrent_id";
    }
}

const char *torbox_kind_label(TorboxKind kind) {
    switch (kind) {
    case TB_USENET: return "Usenet";
    case TB_WEBDL:  return "WebDL";
    case TB_TORRENT:
    default:        return "Torrents";
    }
}

void torbox_list_free(TorboxList *list) {
    if (!list) return;
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].files);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
}

typedef struct MemBuf {
    char *data;
    size_t len;
    size_t cap;
} MemBuf;

static size_t mem_write_cb(void *ptr, size_t size, size_t nmemb, void *ud) {
    size_t n = size * nmemb;
    MemBuf *mb = (MemBuf *)ud;
    if (mb->len + n + 1 > TORBOX_MAX_JSON) {
        return 0;
    }
    if (mb->len + n + 1 > mb->cap) {
        size_t ncap = mb->cap ? mb->cap * 2 : 16384;
        while (ncap < mb->len + n + 1) ncap *= 2;
        if (ncap > TORBOX_MAX_JSON) ncap = TORBOX_MAX_JSON;
        char *tmp = realloc(mb->data, ncap);
        if (!tmp) return 0;
        mb->data = tmp;
        mb->cap = ncap;
    }
    memcpy(mb->data + mb->len, ptr, n);
    mb->len += n;
    mb->data[mb->len] = '\0';
    return n;
}

static void apply_curl_tls(CURL *curl, const char *url) {
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "PS5Filer/0.3.0");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    if (url && strncasecmp(url, "https://", 8) == 0) {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
#ifdef CURLOPT_CAINFO_BLOB
        struct curl_blob blob;
        blob.data = (void *)g_cacert_pem_data;
        blob.len = g_cacert_pem_data_len;
        blob.flags = CURL_BLOB_NOCOPY;
        curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob);
#endif
    }
}

static void set_err(char *err, size_t err_sz, const char *msg) {
    if (err && err_sz > 0) {
        snprintf(err, err_sz, "%s", msg ? msg : "Unknown error");
    }
}

static const char *effective_base(const char *base_url) {
    return (base_url && base_url[0]) ? base_url : TORBOX_DEFAULT_BASE;
}

static void parse_api_error(const char *json_str, long http_code, char *err, size_t err_sz) {
    if (json_str && json_str[0]) {
        struct json_object *root = json_tokener_parse(json_str);
        if (root && json_object_is_type(root, json_type_object)) {
            struct json_object *detail = NULL;
            if (json_object_object_get_ex(root, "detail", &detail) &&
                json_object_is_type(detail, json_type_string)) {
                snprintf(err, err_sz, "TorBox API (%ld): %s",
                         http_code, json_object_get_string(detail));
                json_object_put(root);
                return;
            }
            struct json_object *err_obj = NULL;
            if (json_object_object_get_ex(root, "error", &err_obj) &&
                json_object_is_type(err_obj, json_type_string)) {
                snprintf(err, err_sz, "TorBox API (%ld): %s",
                         http_code, json_object_get_string(err_obj));
                json_object_put(root);
                return;
            }
        }
        if (root) json_object_put(root);
    }
    if (err && err_sz > 0) {
        snprintf(err, err_sz, "TorBox HTTP %ld", http_code);
    }
}

static bool curl_json_get(const char *url,
                          const char *bearer_key,
                          MemBuf *resp,
                          long *out_code,
                          char *err,
                          size_t err_sz) {
    memset(resp, 0, sizeof(*resp));
    CURL *curl = curl_easy_init();
    if (!curl) {
        set_err(err, err_sz, "curl_easy_init failed");
        return false;
    }

    struct curl_slist *headers = NULL;
    char auth_hdr[256];
    if (bearer_key && bearer_key[0]) {
        snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", bearer_key);
        headers = curl_slist_append(headers, auth_hdr);
    }
    headers = curl_slist_append(headers, "Accept: application/json");

    apply_curl_tls(curl, url);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, resp);

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    if (out_code) *out_code = code;

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        free(resp->data);
        memset(resp, 0, sizeof(*resp));
        if (err && err_sz > 0) {
            snprintf(err, err_sz, "Network error: %s", curl_easy_strerror(res));
        }
        return false;
    }
    return true;
}

static void json_copy_str(struct json_object *obj, const char *key, char *dst, size_t dst_sz) {
    struct json_object *v = NULL;
    if (json_object_object_get_ex(obj, key, &v) && json_object_is_type(v, json_type_string)) {
        const char *s = json_object_get_string(v);
        if (s) snprintf(dst, dst_sz, "%s", s);
    }
}

bool torbox_list(const char *base_url,
                 const char *api_key,
                 TorboxKind kind,
                 TorboxList *out,
                 char *err,
                 size_t err_sz) {
    if (!out) {
        set_err(err, err_sz, "Invalid output list");
        return false;
    }
    if (!api_key || !api_key[0]) {
        set_err(err, err_sz, "TorBox API key is not configured");
        return false;
    }

    char url[512];
    snprintf(url, sizeof(url), "%s/v1/api/%s/mylist?bypass_cache=true",
             effective_base(base_url), torbox_kind_api_seg(kind));

    MemBuf resp;
    long code = 0;
    if (!curl_json_get(url, api_key, &resp, &code, err, err_sz)) {
        return false;
    }
    if (code < 200 || code >= 300) {
        parse_api_error(resp.data, code, err, err_sz);
        free(resp.data);
        return false;
    }

    struct json_object *root = resp.data ? json_tokener_parse(resp.data) : NULL;
    free(resp.data);
    if (!root || !json_object_is_type(root, json_type_object)) {
        if (root) json_object_put(root);
        set_err(err, err_sz, "Invalid JSON from TorBox mylist");
        return false;
    }

    struct json_object *succ = NULL;
    if (json_object_object_get_ex(root, "success", &succ) && !json_object_get_boolean(succ)) {
        parse_api_error(json_object_to_json_string(root), code, err, err_sz);
        json_object_put(root);
        return false;
    }

    struct json_object *data = NULL;
    TorboxList list = {0};
    if (json_object_object_get_ex(root, "data", &data) && json_object_is_type(data, json_type_array)) {
        size_t n = json_object_array_length(data);
        if (n > 0) {
            list.items = calloc(n, sizeof(TorboxItem));
            if (!list.items) {
                json_object_put(root);
                set_err(err, err_sz, "Out of memory");
                return false;
            }
            list.count = n;
        }
        for (size_t i = 0; i < n; i++) {
            struct json_object *it = json_object_array_get_idx(data, i);
            if (!it || !json_object_is_type(it, json_type_object)) continue;
            TorboxItem *dst = &list.items[i];
            dst->kind = kind;

            struct json_object *v = NULL;
            if (json_object_object_get_ex(it, "id", &v)) dst->id = json_object_get_int64(v);
            json_copy_str(it, "name", dst->name, sizeof(dst->name));
            json_copy_str(it, "download_state", dst->state, sizeof(dst->state));
            if (json_object_object_get_ex(it, "size", &v)) {
                int64_t sz = json_object_get_int64(v);
                dst->size = sz > 0 ? (uint64_t)sz : 0;
            }
            if (json_object_object_get_ex(it, "progress", &v)) {
                dst->progress = json_object_get_double(v);
            }
            if (json_object_object_get_ex(it, "download_finished", &v)) {
                dst->download_finished = json_object_get_boolean(v) ? true : false;
            }
            if (json_object_object_get_ex(it, "cached", &v)) {
                dst->cached = json_object_get_boolean(v) ? true : false;
            }

            struct json_object *files = NULL;
            if (json_object_object_get_ex(it, "files", &files) && json_object_is_type(files, json_type_array)) {
                size_t fn = json_object_array_length(files);
                if (fn > 0) {
                    dst->files = calloc(fn, sizeof(TorboxFile));
                    if (dst->files) {
                        dst->file_count = fn;
                        for (size_t j = 0; j < fn; j++) {
                            struct json_object *fj = json_object_array_get_idx(files, j);
                            if (!fj || !json_object_is_type(fj, json_type_object)) continue;
                            TorboxFile *tf = &dst->files[j];
                            if (json_object_object_get_ex(fj, "id", &v)) tf->id = json_object_get_int64(v);
                            json_copy_str(fj, "name", tf->name, sizeof(tf->name));
                            json_copy_str(fj, "short_name", tf->short_name, sizeof(tf->short_name));
                            if (!tf->short_name[0] && tf->name[0]) {
                                const char *slash = strrchr(tf->name, '/');
                                snprintf(tf->short_name, sizeof(tf->short_name), "%s", slash ? slash + 1 : tf->name);
                            }
                            if (json_object_object_get_ex(fj, "size", &v)) {
                                int64_t fsz = json_object_get_int64(v);
                                tf->size = fsz > 0 ? (uint64_t)fsz : 0;
                            }
                        }
                    }
                }
            }
        }
    }

    json_object_put(root);
    torbox_list_free(out);
    *out = list;
    return true;
}

bool torbox_request_dl(const char *base_url,
                       const char *api_key,
                       TorboxKind kind,
                       int64_t item_id,
                       int64_t file_id,
                       bool zip_link,
                       char *out_url,
                       size_t out_sz,
                       char *err,
                       size_t err_sz) {
    if (!api_key || !api_key[0] || !out_url || out_sz == 0) {
        set_err(err, err_sz, "Missing TorBox API key or output buffer");
        return false;
    }

    CURL *esc = curl_easy_init();
    if (!esc) {
        set_err(err, err_sz, "curl_easy_init failed");
        return false;
    }
    char *tok_enc = curl_easy_escape(esc, api_key, (int)strlen(api_key));
    curl_easy_cleanup(esc);
    if (!tok_enc) {
        set_err(err, err_sz, "Out of memory");
        return false;
    }

    char url[1024];
    int n = snprintf(url, sizeof(url), "%s/v1/api/%s/requestdl?token=%s&%s=%lld",
                     effective_base(base_url),
                     torbox_kind_api_seg(kind),
                     tok_enc,
                     torbox_kind_id_param(kind),
                     (long long)item_id);
    curl_free(tok_enc);
    if (n <= 0 || (size_t)n >= sizeof(url)) {
        set_err(err, err_sz, "Request URL too long");
        return false;
    }
    if (zip_link) {
        strncat(url, "&zip_link=true", sizeof(url) - strlen(url) - 1);
    } else if (file_id >= 0) {
        char fbuf[48];
        snprintf(fbuf, sizeof(fbuf), "&file_id=%lld", (long long)file_id);
        strncat(url, fbuf, sizeof(url) - strlen(url) - 1);
    }

    MemBuf resp;
    long code = 0;
    if (!curl_json_get(url, NULL, &resp, &code, err, err_sz)) {
        return false;
    }
    if (code < 200 || code >= 300) {
        parse_api_error(resp.data, code, err, err_sz);
        free(resp.data);
        return false;
    }

    struct json_object *root = resp.data ? json_tokener_parse(resp.data) : NULL;
    free(resp.data);
    if (!root || !json_object_is_type(root, json_type_object)) {
        if (root) json_object_put(root);
        set_err(err, err_sz, "Invalid JSON from TorBox requestdl");
        return false;
    }

    struct json_object *data = NULL;
    if (!json_object_object_get_ex(root, "data", &data) || !json_object_is_type(data, json_type_string)) {
        parse_api_error(json_object_to_json_string(root), code, err, err_sz);
        json_object_put(root);
        return false;
    }

    const char *dl = json_object_get_string(data);
    if (!dl || !dl[0]) {
        json_object_put(root);
        set_err(err, err_sz, "Empty download URL from TorBox");
        return false;
    }
    snprintf(out_url, out_sz, "%s", dl);
    json_object_put(root);
    return true;
}

static bool perform_create_mime(const char *url,
                                const char *api_key,
                                const char *magnet,
                                const char *torrent_path,
                                const char *name,
                                char *err,
                                size_t err_sz) {
    CURL *curl = curl_easy_init();
    if (!curl) {
        set_err(err, err_sz, "curl_easy_init failed");
        return false;
    }

    curl_mime *mime = curl_mime_init(curl);
    if (magnet && magnet[0]) {
        curl_mimepart *p = curl_mime_addpart(mime);
        curl_mime_name(p, "magnet");
        curl_mime_data(p, magnet, CURL_ZERO_TERMINATED);
    }
    if (torrent_path && torrent_path[0]) {
        curl_mimepart *p = curl_mime_addpart(mime);
        curl_mime_name(p, "file");
        curl_mime_filedata(p, torrent_path);
    }
    if (name && name[0]) {
        curl_mimepart *p = curl_mime_addpart(mime);
        curl_mime_name(p, "name");
        curl_mime_data(p, name, CURL_ZERO_TERMINATED);
    }

    struct curl_slist *headers = NULL;
    char auth_hdr[256];
    snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", api_key);
    headers = curl_slist_append(headers, auth_hdr);

    MemBuf resp = {0};
    apply_curl_tls(curl, url);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 45L);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_MIMEPOST, mime);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp);

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);

    curl_mime_free(mime);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        free(resp.data);
        if (err && err_sz > 0) snprintf(err, err_sz, "Network error: %s", curl_easy_strerror(res));
        return false;
    }
    bool ok = (code >= 200 && code < 300);
    if (!ok) {
        parse_api_error(resp.data, code, err, err_sz);
    }
    free(resp.data);
    return ok;
}

bool torbox_add_magnet(const char *base_url,
                       const char *api_key,
                       const char *magnet,
                       const char *name,
                       char *err,
                       size_t err_sz) {
    if (!api_key || !api_key[0] || !magnet || !magnet[0]) {
        set_err(err, err_sz, "Missing API key or magnet link");
        return false;
    }
    char url[512];
    snprintf(url, sizeof(url), "%s/v1/api/torrents/createtorrent", effective_base(base_url));
    return perform_create_mime(url, api_key, magnet, NULL, name, err, err_sz);
}

bool torbox_add_torrent_file(const char *base_url,
                             const char *api_key,
                             const char *torrent_path,
                             char *err,
                             size_t err_sz) {
    if (!api_key || !api_key[0] || !torrent_path || !torrent_path[0]) {
        set_err(err, err_sz, "Missing API key or .torrent path");
        return false;
    }
    char url[512];
    snprintf(url, sizeof(url), "%s/v1/api/torrents/createtorrent", effective_base(base_url));
    return perform_create_mime(url, api_key, NULL, torrent_path, NULL, err, err_sz);
}

bool torbox_add_webdl(const char *base_url,
                      const char *api_key,
                      const char *link,
                      const char *name,
                      char *err,
                      size_t err_sz) {
    if (!api_key || !api_key[0] || !link || !link[0]) {
        set_err(err, err_sz, "Missing API key or URL");
        return false;
    }
    CURL *curl = curl_easy_init();
    if (!curl) {
        set_err(err, err_sz, "curl_easy_init failed");
        return false;
    }
    char *link_enc = curl_easy_escape(curl, link, (int)strlen(link));
    char *name_enc = (name && name[0]) ? curl_easy_escape(curl, name, (int)strlen(name)) : NULL;
    char body[4096];
    if (name_enc) {
        snprintf(body, sizeof(body), "link=%s&name=%s", link_enc ? link_enc : "", name_enc);
    } else {
        snprintf(body, sizeof(body), "link=%s", link_enc ? link_enc : "");
    }
    if (link_enc) curl_free(link_enc);
    if (name_enc) curl_free(name_enc);

    char url[512];
    snprintf(url, sizeof(url), "%s/v1/api/webdl/createwebdownload", effective_base(base_url));

    struct curl_slist *headers = NULL;
    char auth_hdr[256];
    snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", api_key);
    headers = curl_slist_append(headers, auth_hdr);
    headers = curl_slist_append(headers, "Content-Type: application/x-www-form-urlencoded");

    MemBuf resp = {0};
    apply_curl_tls(curl, url);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 45L);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp);

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        free(resp.data);
        if (err && err_sz > 0) snprintf(err, err_sz, "Network error: %s", curl_easy_strerror(res));
        return false;
    }
    bool ok = (code >= 200 && code < 300);
    if (!ok) parse_api_error(resp.data, code, err, err_sz);
    free(resp.data);
    return ok;
}

typedef struct DlCtx {
    CURL *curl;
    const char *part_path;
    const char *dest_path;
    char dest_dir[PATH_MAX];
    FILE *fp;
    uint64_t resume_from;
    uint64_t base_offset;
    bool disk_checked;
    bool disk_full;
    FsProgressCb cb;
    const volatile bool *cancel_flag;
    void *ud;
} DlCtx;

static size_t dl_write_cb(void *ptr, size_t size, size_t nmemb, void *ud) {
    DlCtx *ctx = (DlCtx *)ud;
    if (ctx->cancel_flag && *ctx->cancel_flag) {
        return 0;
    }
    if (!ctx->fp) {
        long http_code = 0;
        curl_easy_getinfo(ctx->curl, CURLINFO_RESPONSE_CODE, &http_code);
        if (http_code == 206 && ctx->resume_from > 0) {
            ctx->fp = fopen(ctx->part_path, "ab");
            ctx->base_offset = ctx->resume_from;
        } else if (http_code >= 200 && http_code < 300) {
            ctx->fp = fopen(ctx->part_path, "wb");
            ctx->base_offset = 0;
        } else {
            // Do not write HTTP error body to .part
            return size * nmemb;
        }
        if (!ctx->fp) {
            return 0;
        }
    }
    return fwrite(ptr, size, nmemb, ctx->fp);
}

static int dl_xfer_cb(void *ud, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    (void)ultotal;
    (void)ulnow;
    DlCtx *ctx = (DlCtx *)ud;
    if (ctx->cancel_flag && *ctx->cancel_flag) {
        return 1;
    }
    if (!ctx->disk_checked && dltotal > 0) {
        ctx->disk_checked = true;
        FsDiskInfo di;
        if (fs_stat_disk(ctx->dest_dir, &di) && di.valid) {
            uint64_t need = (uint64_t)dltotal;
            if (di.avail_bytes > 0 && di.avail_bytes < need + (16ULL * 1024 * 1024)) {
                ctx->disk_full = true;
                return 1;
            }
        }
    }
    if (ctx->cb) {
        uint64_t done = ctx->base_offset + (dlnow > 0 ? (uint64_t)dlnow : 0);
        uint64_t total = dltotal > 0 ? (ctx->base_offset + (uint64_t)dltotal) : 0;
        ctx->cb(ctx->dest_path, done, total, ctx->ud);
    }
    return 0;
}

bool torbox_download_file(const char *url,
                          const char *dest_path,
                          FsProgressCb cb,
                          const volatile bool *cancel_flag,
                          void *ud,
                          char *err,
                          size_t err_sz) {
    if (!url || !url[0] || !dest_path || !dest_path[0]) {
        set_err(err, err_sz, "Invalid download arguments");
        return false;
    }

    char part_path[PATH_MAX];
    int pn = snprintf(part_path, sizeof(part_path), "%s.part", dest_path);
    if (pn <= 0 || (size_t)pn >= sizeof(part_path)) {
        set_err(err, err_sz, "Destination path too long");
        return false;
    }

    DlCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.part_path = part_path;
    ctx.dest_path = dest_path;
    ctx.cb = cb;
    ctx.cancel_flag = cancel_flag;
    ctx.ud = ud;
    if (!fs_path_parent(dest_path, ctx.dest_dir, sizeof(ctx.dest_dir))) {
        snprintf(ctx.dest_dir, sizeof(ctx.dest_dir), "/");
    }

    struct stat pst;
    if (stat(part_path, &pst) == 0 && pst.st_size > 0) {
        ctx.resume_from = (uint64_t)pst.st_size;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        set_err(err, err_sz, "curl_easy_init failed");
        return false;
    }
    ctx.curl = curl;

    apply_curl_tls(curl, url);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, dl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, dl_xfer_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);
    if (ctx.resume_from > 0) {
        curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, (curl_off_t)ctx.resume_from);
    }

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);

    if (ctx.fp) {
        fclose(ctx.fp);
        ctx.fp = NULL;
    }

    if (cancel_flag && *cancel_flag) {
        set_err(err, err_sz, "Cancelled (partial file saved for resume)");
        return false;
    }
    if (ctx.disk_full) {
        set_err(err, err_sz, "Insufficient free disk space for download");
        return false;
    }
    if (res != CURLE_OK) {
        if (err && err_sz > 0) {
            snprintf(err, err_sz, "Download failed: %s", curl_easy_strerror(res));
        }
        return false;
    }
    if (code < 200 || code >= 300) {
        if (err && err_sz > 0) {
            snprintf(err, err_sz, "Download returned HTTP %ld", code);
        }
        return false;
    }

    // Handle zero-byte valid responses where dl_write_cb was never invoked
    struct stat chk;
    if (stat(part_path, &chk) != 0) {
        int zfd = open(part_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (zfd >= 0) close(zfd);
    }

    if (rename(part_path, dest_path) != 0) {
        if (err && err_sz > 0) {
            snprintf(err, err_sz, "Finalize rename failed: %s", strerror(errno));
        }
        return false;
    }
    return true;
}
