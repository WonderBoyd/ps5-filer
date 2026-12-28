#if !defined(__PROSPERO__) && !defined(__FreeBSD__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "config.h"

#include <errno.h>
#include <fcntl.h>
#include <json-c/json.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fs/fs_ops.h"
#include "platform/platform.h"

int config_clamp_overscan(int px) {
    static const int kAllowed[] = {0, 16, 24, 32, 48, 64};
    int best = 0;
    int best_diff = 10000;
    for (size_t i = 0; i < sizeof(kAllowed) / sizeof(kAllowed[0]); i++) {
        int d = px - kAllowed[i];
        if (d < 0) d = -d;
        if (d < best_diff) {
            best_diff = d;
            best = kAllowed[i];
        }
    }
    return best;
}

int config_clamp_theme(int id) {
    if (id < 0 || id > 2) return 0;
    return id;
}

void config_default_path(char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    if (platform_is_ps5()) {
        snprintf(out, out_sz, "/data/ps5filer/config.json");
        return;
    }
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0] == '/') {
        snprintf(out, out_sz, "%s/ps5filer/config.json", xdg);
        return;
    }
    const char *home = getenv("HOME");
    if (home && home[0]) {
        snprintf(out, out_sz, "%s/.config/ps5filer/config.json", home);
        return;
    }
    snprintf(out, out_sz, "/tmp/ps5filer/config.json");
}

void config_init_defaults(AppConfig *cfg, const char *path) {
    memset(cfg, 0, sizeof(*cfg));
    if (path && path[0]) {
        snprintf(cfg->config_path, sizeof(cfg->config_path), "%s", path);
    } else {
        config_default_path(cfg->config_path, sizeof(cfg->config_path));
    }
    cfg->control_api_port = 8131;
    cfg->ftp_port = 2121;
    if (platform_is_ps5()) {
        snprintf(cfg->default_download_dir, sizeof(cfg->default_download_dir), "/data/downloads");
        cfg->overscan_px = 24;
    } else {
        snprintf(cfg->default_download_dir, sizeof(cfg->default_download_dir), "/tmp/ps5filer-downloads");
        cfg->overscan_px = 0;
    }
    cfg->auto_extract = true;
    cfg->delete_archive_after_extract = true;
    cfg->theme_id = 0;
    cfg->sort_mode = FS_SORT_NAME;
    cfg->show_hidden = false;
}

static void copy_json_str(struct json_object *root, const char *key, char *dst, size_t dst_sz) {
    struct json_object *val = NULL;
    if (json_object_object_get_ex(root, key, &val) && json_object_is_type(val, json_type_string)) {
        const char *s = json_object_get_string(val);
        if (s) {
            snprintf(dst, dst_sz, "%s", s);
        }
    }
}

bool config_load(AppConfig *cfg, const char *path, char *err, size_t err_sz) {
    if (!cfg) return false;
    config_init_defaults(cfg, path);

    struct stat st;
    if (stat(cfg->config_path, &st) != 0) {
        if (errno == ENOENT) {
            return true; // missing config is normal on first launch
        }
        if (err && err_sz > 0) {
            snprintf(err, err_sz, "Cannot stat %s: %s", cfg->config_path, strerror(errno));
        }
        return false;
    }
    if (st.st_size <= 0 || st.st_size > 256 * 1024) {
        if (err && err_sz > 0) {
            snprintf(err, err_sz, "Config file invalid size");
        }
        return false;
    }

    FILE *fp = fopen(cfg->config_path, "rb");
    if (!fp) {
        if (err && err_sz > 0) {
            snprintf(err, err_sz, "Cannot open %s: %s", cfg->config_path, strerror(errno));
        }
        return false;
    }
    char *buf = malloc((size_t)st.st_size + 1);
    if (!buf) {
        fclose(fp);
        if (err && err_sz > 0) snprintf(err, err_sz, "Out of memory");
        return false;
    }
    size_t nread = fread(buf, 1, (size_t)st.st_size, fp);
    fclose(fp);
    buf[nread] = '\0';

    struct json_object *root = json_tokener_parse(buf);
    free(buf);
    if (!root || !json_object_is_type(root, json_type_object)) {
        if (root) json_object_put(root);
        if (err && err_sz > 0) snprintf(err, err_sz, "Invalid JSON in config file");
        return false;
    }

    copy_json_str(root, "torbox_api_key", cfg->torbox_api_key, sizeof(cfg->torbox_api_key));
    copy_json_str(root, "control_api_token", cfg->control_api_token, sizeof(cfg->control_api_token));
    copy_json_str(root, "default_download_dir", cfg->default_download_dir, sizeof(cfg->default_download_dir));
    copy_json_str(root, "last_left_dir", cfg->last_left_dir, sizeof(cfg->last_left_dir));
    copy_json_str(root, "last_right_dir", cfg->last_right_dir, sizeof(cfg->last_right_dir));

    struct json_object *v = NULL;
    if (json_object_object_get_ex(root, "control_api_port", &v) && json_object_is_type(v, json_type_int)) {
        int p = json_object_get_int(v);
        if (p >= 1 && p <= 65535) cfg->control_api_port = (uint16_t)p;
    }
    if (json_object_object_get_ex(root, "ftp_port", &v) && json_object_is_type(v, json_type_int)) {
        int p = json_object_get_int(v);
        if (p >= 1 && p <= 65535) cfg->ftp_port = (uint16_t)p;
    }
    if (json_object_object_get_ex(root, "auto_extract", &v) && json_object_is_type(v, json_type_boolean)) {
        cfg->auto_extract = json_object_get_boolean(v) ? true : false;
    }
    if (json_object_object_get_ex(root, "delete_archive_after_extract", &v) && json_object_is_type(v, json_type_boolean)) {
        cfg->delete_archive_after_extract = json_object_get_boolean(v) ? true : false;
    }
    if (json_object_object_get_ex(root, "theme_id", &v) && json_object_is_type(v, json_type_int)) {
        cfg->theme_id = config_clamp_theme(json_object_get_int(v));
    }
    if (json_object_object_get_ex(root, "overscan_px", &v) && json_object_is_type(v, json_type_int)) {
        cfg->overscan_px = config_clamp_overscan(json_object_get_int(v));
    }
    if (json_object_object_get_ex(root, "sort_mode", &v) && json_object_is_type(v, json_type_int)) {
        int sm = json_object_get_int(v);
        if (sm >= 0 && sm <= 2) cfg->sort_mode = sm;
    }
    if (json_object_object_get_ex(root, "show_hidden", &v) && json_object_is_type(v, json_type_boolean)) {
        cfg->show_hidden = json_object_get_boolean(v) ? true : false;
    }

    if (cfg->default_download_dir[0] != '/') {
        snprintf(cfg->default_download_dir, sizeof(cfg->default_download_dir),
                 "%s", platform_is_ps5() ? "/data/downloads" : "/tmp/ps5filer-downloads");
    }

    json_object_put(root);
    return true;
}

static bool mkdir_p_private(const char *dir) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", dir);
    size_t len = strlen(tmp);
    while (len > 1 && tmp[len - 1] == '/') tmp[--len] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0700) != 0 && errno != EEXIST) {
                return false;
            }
            *p = '/';
        }
    }
    return (mkdir(tmp, 0700) == 0 || errno == EEXIST);
}

bool config_save(const AppConfig *cfg, char *err, size_t err_sz) {
    if (!cfg || !cfg->config_path[0]) {
        if (err && err_sz > 0) snprintf(err, err_sz, "Missing config path");
        return false;
    }

    char parent[PATH_MAX];
    if (!fs_path_parent(cfg->config_path, parent, sizeof(parent)) || !mkdir_p_private(parent)) {
        if (err && err_sz > 0) {
            snprintf(err, err_sz, "Cannot create config dir: %s", strerror(errno));
        }
        return false;
    }

    struct json_object *root = json_object_new_object();
    if (!root) {
        if (err && err_sz > 0) snprintf(err, err_sz, "Out of memory");
        return false;
    }
    json_object_object_add(root, "torbox_api_key", json_object_new_string(cfg->torbox_api_key));
    json_object_object_add(root, "control_api_token", json_object_new_string(cfg->control_api_token));
    json_object_object_add(root, "control_api_port", json_object_new_int((int)cfg->control_api_port));
    json_object_object_add(root, "ftp_port", json_object_new_int((int)cfg->ftp_port));
    json_object_object_add(root, "default_download_dir", json_object_new_string(cfg->default_download_dir));
    json_object_object_add(root, "auto_extract", json_object_new_boolean(cfg->auto_extract));
    json_object_object_add(root, "delete_archive_after_extract", json_object_new_boolean(cfg->delete_archive_after_extract));
    json_object_object_add(root, "theme_id", json_object_new_int(config_clamp_theme(cfg->theme_id)));
    json_object_object_add(root, "overscan_px", json_object_new_int(config_clamp_overscan(cfg->overscan_px)));
    json_object_object_add(root, "sort_mode", json_object_new_int(cfg->sort_mode));
    json_object_object_add(root, "show_hidden", json_object_new_boolean(cfg->show_hidden));
    json_object_object_add(root, "last_left_dir", json_object_new_string(cfg->last_left_dir));
    json_object_object_add(root, "last_right_dir", json_object_new_string(cfg->last_right_dir));

    const char *serialized = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PRETTY | JSON_C_TO_STRING_SPACED);
    char tmp_path[PATH_MAX];
    int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld", cfg->config_path, (long)getpid());
    if (tn <= 0 || (size_t)tn >= sizeof(tmp_path)) {
        json_object_put(root);
        if (err && err_sz > 0) snprintf(err, err_sz, "Config path too long");
        return false;
    }

    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        json_object_put(root);
        if (err && err_sz > 0) snprintf(err, err_sz, "Cannot write temp config: %s", strerror(errno));
        return false;
    }

    size_t total = strlen(serialized);
    size_t off = 0;
    bool ok = true;
    while (off < total) {
        ssize_t w = write(fd, serialized + off, total - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        off += (size_t)w;
    }
    if (ok && write(fd, "\n", 1) != 1) {
        ok = false;
    }
    close(fd);
    json_object_put(root);

    if (!ok) {
        unlink(tmp_path);
        if (err && err_sz > 0) snprintf(err, err_sz, "Write failed: %s", strerror(errno));
        return false;
    }
    chmod(tmp_path, 0600);
    if (rename(tmp_path, cfg->config_path) != 0) {
        unlink(tmp_path);
        if (err && err_sz > 0) snprintf(err, err_sz, "Rename failed: %s", strerror(errno));
        return false;
    }
    return true;
}
