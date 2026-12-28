#if !defined(__PROSPERO__) && !defined(__FreeBSD__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "app.h"
#include "image.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "fs/archive.h"

static const char *const kOskRow0[]  = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "_", "."};
static const char *const kOskRow0S[] = {"!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "+", "=", "/"};
static const char *const kOskRow1[]  = {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "[", "]", "/"};
static const char *const kOskRow1S[] = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "{", "}", "_"};
static const char *const kOskRow2[]  = {"a", "s", "d", "f", "g", "h", "j", "k", "l", ";", "'", ","};
static const char *const kOskRow2S[] = {"A", "S", "D", "F", "G", "H", "J", "K", "L", ":", "\"", ","};
static const char *const kOskRow3[]  = {"z", "x", "c", "v", "b", "n", "m", ".", "_", "-", " "};
static const char *const kOskRow3S[] = {"Z", "X", "C", "V", "B", "N", "M", ".", "_", "-", " "};
static const char *const kOskRow4[]  = {"Shift", "Space", "Backspace", "OK", "Cancel"};

int osk_row_count(void) { return 5; }

int osk_col_count(int row) {
    switch (row) {
    case 0: return (int)(sizeof(kOskRow0) / sizeof(kOskRow0[0]));
    case 1: return (int)(sizeof(kOskRow1) / sizeof(kOskRow1[0]));
    case 2: return (int)(sizeof(kOskRow2) / sizeof(kOskRow2[0]));
    case 3: return (int)(sizeof(kOskRow3) / sizeof(kOskRow3[0]));
    case 4: return (int)(sizeof(kOskRow4) / sizeof(kOskRow4[0]));
    default: return 0;
    }
}

const char *osk_key_label(int row, int col, bool shift) {
    int max_c = osk_col_count(row);
    if (col < 0 || col >= max_c) return "";
    switch (row) {
    case 0: return shift ? kOskRow0S[col] : kOskRow0[col];
    case 1: return shift ? kOskRow1S[col] : kOskRow1[col];
    case 2: return shift ? kOskRow2S[col] : kOskRow2[col];
    case 3: return shift ? kOskRow3S[col] : kOskRow3[col];
    case 4: return kOskRow4[col];
    default: return "";
    }
}

void app_set_status(AppState *app, bool is_error, uint32_t now_ms, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(app->status_msg, sizeof(app->status_msg), fmt, ap);
    va_end(ap);
    app->status_is_error = is_error;
    app->status_expire_ms = now_ms + (is_error ? 8000u : 5000u);
}

static bool ci_strstr(const char *hay, const char *needle) {
    if (!needle || !needle[0]) return true;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        if (strncasecmp(p, needle, nl) == 0) return true;
    }
    return false;
}

static bool is_torrent_file(const char *name) {
    if (!name) return false;
    size_t l = strlen(name);
    return l > 8 && strcasecmp(name + l - 8, ".torrent") == 0;
}

static void clamp_pane_view(PaneState *p) {
    if (p->list.count == 0) {
        p->cursor = 0;
        p->scroll = 0;
        return;
    }
    if (p->cursor >= p->list.count) p->cursor = p->list.count - 1;
    if (p->cursor < p->scroll) p->scroll = p->cursor;
    if (p->cursor >= p->scroll + VISIBLE_ROWS) p->scroll = p->cursor - VISIBLE_ROWS + 1;
    if (p->list.count <= VISIBLE_ROWS) p->scroll = 0;
    else if (p->scroll + VISIBLE_ROWS > p->list.count) p->scroll = p->list.count - VISIBLE_ROWS;
}

static void apply_pane_filter(PaneState *p, const char *prev_name) {
    FsDirList filtered;
    memset(&filtered, 0, sizeof(filtered));
    snprintf(filtered.path, sizeof(filtered.path), "%s", p->raw_list.path);

    if (p->raw_list.count > 0) {
        filtered.items = calloc(p->raw_list.count, sizeof(FsEntry));
        if (filtered.items) {
            filtered.capacity = p->raw_list.count;
            for (size_t i = 0; i < p->raw_list.count; i++) {
                const FsEntry *e = &p->raw_list.items[i];
                if (e->is_parent || !p->filter[0] || ci_strstr(e->name, p->filter)) {
                    filtered.items[filtered.count++] = *e;
                }
            }
        }
    }
    fs_dir_free(&p->list);
    p->list = filtered;

    if (prev_name && prev_name[0]) {
        bool found = false;
        for (size_t i = 0; i < p->list.count; i++) {
            if (strcmp(p->list.items[i].name, prev_name) == 0) {
                p->cursor = i;
                found = true;
                break;
            }
        }
        if (!found && p->cursor >= p->list.count && p->list.count > 0) {
            p->cursor = p->list.count - 1;
        }
    } else {
        p->cursor = 0;
        p->scroll = 0;
    }
    clamp_pane_view(p);
}

void app_refresh_pane(AppState *app, int idx, bool preserve_cursor) {
    if (idx < 0 || idx > 1) return;
    PaneState *p = &app->panes[idx];
    char prev_name[256] = {0};
    if (preserve_cursor && p->cursor < p->list.count) {
        snprintf(prev_name, sizeof(prev_name), "%s", p->list.items[p->cursor].name);
    }

    char err[256] = {0};
    if (!fs_list_dir(p->cwd, app->sort_mode, app->show_hidden, &p->raw_list, err, sizeof(err))) {
        snprintf(p->last_error, sizeof(p->last_error), "%s", err);
    } else {
        p->last_error[0] = '\0';
        char resolved[PATH_MAX];
        snprintf(resolved, sizeof(resolved), "%s", p->raw_list.path);
        snprintf(p->cwd, sizeof(p->cwd), "%s", resolved);
    }

    fs_stat_disk(p->cwd, &p->disk);
    apply_pane_filter(p, preserve_cursor ? prev_name : NULL);
}

void app_refresh_bookmarks(AppState *app) {
    app->bookmark_count = platform_get_bookmarks(app->bookmarks, MAX_BOOKMARKS);
    for (size_t i = 0; i < app->bookmark_count; i++) {
        struct stat st;
        if (stat(app->bookmarks[i].path, &st) == 0 && S_ISDIR(st.st_mode)) {
            app->bookmark_ok[i] = true;
            fs_stat_disk(app->bookmarks[i].path, &app->bookmark_disks[i]);
        } else {
            app->bookmark_ok[i] = false;
            memset(&app->bookmark_disks[i], 0, sizeof(app->bookmark_disks[i]));
        }
    }
}

static void save_config_quiet(AppState *app) {
    app->config.sort_mode = (int)app->sort_mode;
    app->config.show_hidden = app->show_hidden;
    snprintf(app->config.last_left_dir, sizeof(app->config.last_left_dir), "%s", app->panes[0].cwd);
    snprintf(app->config.last_right_dir, sizeof(app->config.last_right_dir), "%s", app->panes[1].cwd);
    char err[256] = {0};
    config_save(&app->config, err, sizeof(err));
    if (app->jobs) {
        job_queue_set_torbox_config(app->jobs, NULL, app->config.torbox_api_key);
    }
    if (app->api) {
        control_api_set_token(app->api, app->config.control_api_token);
    }
}

static void api_get_status_cb(void *ud, char *sys, size_t ssz, char *ip, size_t isz,
                              bool *ftp_running, uint16_t *ftp_port, char *dl, size_t dsz) {
    AppState *app = (AppState *)ud;
    snprintf(sys, ssz, "%s", app->system_label);
    platform_get_local_ip(ip, isz);
    if (app->ftp) {
        FtpStats st;
        ftp_server_get_stats(app->ftp, &st);
        *ftp_running = st.running;
        *ftp_port = st.port;
    } else {
        *ftp_running = false;
        *ftp_port = 0;
    }
    snprintf(dl, dsz, "%s", app->config.default_download_dir);
}

static void api_reload_cb(void *ud) {
    AppState *app = (AppState *)ud;
    app->reload_config_flag = 1;
}

typedef struct TorboxFetchArg {
    AppState *app;
    TorboxKind kind;
    char api_key[128];
} TorboxFetchArg;

static void *torbox_fetch_thread(void *arg) {
    TorboxFetchArg *fa = (TorboxFetchArg *)arg;
    AppState *app = fa->app;
    TorboxList res = {0};
    char err[256] = {0};
    bool ok = torbox_list(NULL, fa->api_key, fa->kind, &res, err, sizeof(err));

    pthread_mutex_lock((pthread_mutex_t *)app->tb.fetch_mu);
    torbox_list_free(&app->tb.fetch_result);
    app->tb.fetch_kind = fa->kind;
    app->tb.fetch_result = res;
    app->tb.fetch_ok = ok;
    snprintf(app->tb.fetch_err, sizeof(app->tb.fetch_err), "%s", err);
    app->tb.fetch_done = true;
    pthread_mutex_unlock((pthread_mutex_t *)app->tb.fetch_mu);
    free(fa);
    return NULL;
}

static void start_torbox_fetch(AppState *app, TorboxKind kind, uint32_t now_ms) {
    if (!app->config.torbox_api_key[0]) {
        snprintf(app->tb.error, sizeof(app->tb.error), "No TorBox API key configured");
        return;
    }
    if (app->tb.loading) return;
    TorboxFetchArg *fa = calloc(1, sizeof(TorboxFetchArg));
    if (!fa) return;
    fa->app = app;
    fa->kind = kind;
    snprintf(fa->api_key, sizeof(fa->api_key), "%s", app->config.torbox_api_key);
    app->tb.loading = true;
    app->tb.error[0] = '\0';
    pthread_t th;
    if (pthread_create(&th, NULL, torbox_fetch_thread, fa) == 0) {
        pthread_detach(th);
        app_set_status(app, false, now_ms, "Refreshing TorBox %s...", torbox_kind_label(kind));
    } else {
        app->tb.loading = false;
        free(fa);
    }
}

static size_t count_selected_real(const PaneState *p) {
    size_t n = 0;
    for (size_t i = 0; i < p->list.count; i++) {
        if (!p->list.items[i].is_parent && p->list.items[i].selected) n++;
    }
    return n;
}

static void viewer_recalc_lines(ViewerState *v) {
    if (!v->buf || v->len == 0) {
        v->total_lines = 1;
        return;
    }
    if (v->hex_mode) {
        v->total_lines = (v->len + 15) / 16;
    } else {
        size_t lines = 1;
        for (size_t i = 0; i < v->len; i++) {
            if (v->buf[i] == '\n') lines++;
        }
        v->total_lines = lines;
    }
}

static void open_text_viewer(AppState *app, const char *full_path, const char *name, uint32_t now_ms) {
    if (!app->viewer.buf) {
        app->viewer.buf = malloc(VIEWER_MAX_BYTES);
        if (!app->viewer.buf) {
            app_set_status(app, true, now_ms, "Out of memory");
            return;
        }
    }
    char err[256] = {0};
    size_t got = 0;
    bool is_bin = false;
    uint64_t total_sz = 0;
    if (!fs_read_preview(full_path, app->viewer.buf, VIEWER_MAX_BYTES,
                         &got, &is_bin, &total_sz, err, sizeof(err))) {
        app_set_status(app, true, now_ms, "%s", err);
        return;
    }
    snprintf(app->viewer.title, sizeof(app->viewer.title), "%s", name);
    snprintf(app->viewer.full_path, sizeof(app->viewer.full_path), "%s", full_path);
    app->viewer.len = got;
    app->viewer.total_size = total_sz;
    app->viewer.is_binary = is_bin;
    app->viewer.hex_mode = is_bin;
    app->viewer.scroll_line = 0;
    viewer_recalc_lines(&app->viewer);
    app->modal = MODAL_VIEWER;
}

static void open_image_viewer(AppState *app, SDL_Renderer *renderer, const char *full_path, const char *name, uint32_t now_ms) {
    uint8_t *rgba = NULL;
    int w = 0, h = 0;
    char err[256] = {0};
    if (!image_load_rgba(full_path, &rgba, &w, &h, err, sizeof(err))) {
        app_set_status(app, true, now_ms, "Image error: %s", err);
        return;
    }
    if (app->img.tex) {
        SDL_DestroyTexture(app->img.tex);
        app->img.tex = NULL;
    }
    SDL_Texture *tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!tex) {
        free(rgba);
        app_set_status(app, true, now_ms, "Texture error: %s", SDL_GetError());
        return;
    }
    SDL_UpdateTexture(tex, NULL, rgba, w * 4);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    free(rgba);

    snprintf(app->img.title, sizeof(app->img.title), "%s", name);
    snprintf(app->img.full_path, sizeof(app->img.full_path), "%s", full_path);
    app->img.tex = tex;
    app->img.img_w = w;
    app->img.img_h = h;
    app->img.zoom_100 = false;
    app->img.pan_x = 0;
    app->img.pan_y = 0;
    app->modal = MODAL_IMAGE;
}

static void open_props(AppState *app, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];
    if (p->cursor >= p->list.count || p->list.items[p->cursor].is_parent) {
        app_set_status(app, true, now_ms, "Select a file or folder first");
        return;
    }
    const FsEntry *e = &p->list.items[p->cursor];
    char full[PATH_MAX];
    if (!fs_path_join(p->cwd, e->name, full, sizeof(full))) return;

    memset(&app->props, 0, sizeof(app->props));
    snprintf(app->props.name, sizeof(app->props.name), "%s", e->name);
    snprintf(app->props.full_path, sizeof(app->props.full_path), "%s", full);
    snprintf(app->props.type_label, sizeof(app->props.type_label), "%s",
             e->is_symlink ? "Symbolic Link" : (e->is_dir ? "Directory" : "Regular File"));

    mode_t m = e->mode;
    snprintf(app->props.perms, sizeof(app->props.perms), "%c%c%c%c%c%c%c%c%c%c",
             S_ISDIR(m) ? 'd' : (S_ISLNK(m) ? 'l' : '-'),
             (m & S_IRUSR) ? 'r' : '-', (m & S_IWUSR) ? 'w' : '-', (m & S_IXUSR) ? 'x' : '-',
             (m & S_IRGRP) ? 'r' : '-', (m & S_IWGRP) ? 'w' : '-', (m & S_IXGRP) ? 'x' : '-',
             (m & S_IROTH) ? 'r' : '-', (m & S_IWOTH) ? 'w' : '-', (m & S_IXOTH) ? 'x' : '-');
    snprintf(app->props.size_exact, sizeof(app->props.size_exact), "%llu bytes", (unsigned long long)e->size);
    fs_format_size(e->size, app->props.size_human, sizeof(app->props.size_human));
    if (e->mtime > 0) {
        struct tm tmv;
        localtime_r(&e->mtime, &tmv);
        strftime(app->props.modified, sizeof(app->props.modified), "%Y-%m-%d %H:%M:%S", &tmv);
    } else {
        snprintf(app->props.modified, sizeof(app->props.modified), "Unknown");
    }
    if (e->is_symlink) {
        ssize_t n = readlink(full, app->props.symlink_target, sizeof(app->props.symlink_target) - 1);
        if (n > 0) app->props.symlink_target[n] = '\0';
    }
    if (e->is_dir) {
        snprintf(app->props.sha256, sizeof(app->props.sha256), "(not applicable for directory)");
    } else {
        snprintf(app->props.sha256, sizeof(app->props.sha256), "Not computed yet");
    }
    app->modal = MODAL_PROPS;
}

static void poll_state(AppState *app, uint32_t now_ms, bool force) {
    if (app->reload_config_flag) {
        app->reload_config_flag = 0;
        char err[256] = {0};
        if (config_load(&app->config, app->config.config_path, err, sizeof(err))) {
            if (app->jobs) job_queue_set_torbox_config(app->jobs, NULL, app->config.torbox_api_key);
            if (app->api) control_api_set_token(app->api, app->config.control_api_token);
            app_set_status(app, false, now_ms, "Config reloaded from ps5-init");
        }
    }

    // Check TorBox async fetch completion
    if (app->tb.fetch_mu) {
        pthread_mutex_lock((pthread_mutex_t *)app->tb.fetch_mu);
        if (app->tb.fetch_done) {
            app->tb.fetch_done = false;
            app->tb.loading = false;
            TorboxKind k = app->tb.fetch_kind;
            if (app->tb.fetch_ok) {
                torbox_list_free(&app->tb.lists[k]);
                app->tb.lists[k] = app->tb.fetch_result;
                memset(&app->tb.fetch_result, 0, sizeof(app->tb.fetch_result));
                app->tb.loaded[k] = true;
                app->tb.error[0] = '\0';
                app_set_status(app, false, now_ms, "Loaded %zu %s item(s) from TorBox",
                               app->tb.lists[k].count, torbox_kind_label(k));
            } else {
                torbox_list_free(&app->tb.fetch_result);
                snprintf(app->tb.error, sizeof(app->tb.error), "%s", app->tb.fetch_err);
                app_set_status(app, true, now_ms, "%s", app->tb.fetch_err);
            }
        }
        pthread_mutex_unlock((pthread_mutex_t *)app->tb.fetch_mu);
    }

    if (!force && (uint32_t)(now_ms - app->last_poll_ms) < 200u) return;
    app->last_poll_ms = now_ms;

    bool refresh_panes = false;
    if (app->ftp) {
        ftp_server_get_stats(app->ftp, &app->ftp_stats);
        app->ftp_log_count = ftp_server_get_logs(app->ftp, app->ftp_logs, FTP_MAX_LOG_ENTRIES);
        if (app->ftp_stats.fs_mutation_seq != app->last_seen_ftp_mut) {
            app->last_seen_ftp_mut = app->ftp_stats.fs_mutation_seq;
            refresh_panes = true;
        }
    }

    if (app->jobs) {
        uint64_t jmut = 0;
        app->job_count = job_queue_get_snapshot(app->jobs, app->job_items, MAX_JOBS_VIEW,
                                                &app->jobs_active, &app->jobs_queued, &jmut);
        if (jmut != app->last_seen_job_mut) {
            app->last_seen_job_mut = jmut;
            refresh_panes = true;
        }
        // Check if a pending SHA-256 job completed for MODAL_PROPS
        if (app->props.hash_job_id > 0) {
            for (size_t i = 0; i < app->job_count; i++) {
                if (app->job_items[i].id == app->props.hash_job_id) {
                    if (app->job_items[i].state == JOB_DONE) {
                        snprintf(app->props.sha256, sizeof(app->props.sha256), "%s", app->job_items[i].result);
                        app->props.hash_job_id = 0;
                    } else if (app->job_items[i].state == JOB_FAILED || app->job_items[i].state == JOB_CANCELLED) {
                        snprintf(app->props.sha256, sizeof(app->props.sha256), "Error: %.60s", app->job_items[i].detail);
                        app->props.hash_job_id = 0;
                    }
                    break;
                }
            }
        }
    }

    if (refresh_panes) {
        app_refresh_pane(app, 0, true);
        app_refresh_pane(app, 1, true);
    }
}

bool app_init(AppState *app,
              SDL_Renderer *renderer,
              const char *override_root,
              const char *config_path,
              uint16_t ftp_port,
              bool allow_port_fallback,
              bool start_ftp,
              uint16_t control_port,
              bool start_control_api) {
    (void)renderer;
    memset(app, 0, sizeof(*app));
    app->running = true;
    app->confirm_cursor = 1;
    app->tb.fetch_mu = malloc(sizeof(pthread_mutex_t));
    if (app->tb.fetch_mu) pthread_mutex_init((pthread_mutex_t *)app->tb.fetch_mu, NULL);

    char cfg_err[256] = {0};
    config_load(&app->config, config_path, cfg_err, sizeof(cfg_err));
    app->sort_mode = (FsSortMode)app->config.sort_mode;
    app->show_hidden = app->config.show_hidden;

    if (override_root && override_root[0]) {
        app->has_override_root = true;
        snprintf(app->override_root, sizeof(app->override_root), "%s", override_root);
    }
    app->no_control_api = !start_control_api;

    platform_get_system_label(app->system_label, sizeof(app->system_label));

    const char *def_l = platform_default_left_dir(override_root);
    const char *def_r = platform_default_right_dir(override_root);
    struct stat st;
    if (!override_root && app->config.last_left_dir[0] == '/' &&
        stat(app->config.last_left_dir, &st) == 0 && S_ISDIR(st.st_mode)) {
        def_l = app->config.last_left_dir;
    }
    if (!override_root && app->config.last_right_dir[0] == '/' &&
        stat(app->config.last_right_dir, &st) == 0 && S_ISDIR(st.st_mode)) {
        def_r = app->config.last_right_dir;
    }
    snprintf(app->panes[0].cwd, sizeof(app->panes[0].cwd), "%s", def_l);
    snprintf(app->panes[1].cwd, sizeof(app->panes[1].cwd), "%s", def_r);

    app_refresh_pane(app, 0, false);
    app_refresh_pane(app, 1, false);
    app_refresh_bookmarks(app);

    app->jobs = job_queue_create();
    if (app->jobs) {
        job_queue_set_torbox_config(app->jobs, NULL, app->config.torbox_api_key);
    }

    uint16_t use_ftp_port = ftp_port;
    app->ftp = ftp_server_create(use_ftp_port, override_root);
    if (app->ftp && start_ftp) {
        char err[256] = {0};
        bool started = ftp_server_start(app->ftp, err, sizeof(err));
        bool used_fallback = false;
        if (!started && allow_port_fallback && use_ftp_port == 2121) {
            if (ftp_server_set_port(app->ftp, 2122)) {
                err[0] = '\0';
                started = ftp_server_start(app->ftp, err, sizeof(err));
                used_fallback = started;
            }
        }
        if (started) {
            ftp_server_get_stats(app->ftp, &app->ftp_stats);
            if (used_fallback) {
                app_set_status(app, false, SDL_GetTicks(),
                               "Port 2121 busy (nexHEN) - FTP on ftp://%s:%u",
                               app->ftp_stats.bind_ip, app->ftp_stats.port);
            } else {
                app_set_status(app, false, SDL_GetTicks(),
                               "FTP started on ftp://%s:%u",
                               app->ftp_stats.bind_ip, app->ftp_stats.port);
            }
            if (platform_is_ps5()) {
                char nmsg[128];
                snprintf(nmsg, sizeof(nmsg), "FTP ready at %s:%u",
                         app->ftp_stats.bind_ip, app->ftp_stats.port);
                platform_notify("PS5Filer", nmsg);
            }
        } else {
            app_set_status(app, true, SDL_GetTicks(), "FTP failed: %s", err);
        }
    }

    if (start_control_api && app->jobs) {
        uint16_t cp = control_port > 0 ? control_port : app->config.control_api_port;
        ControlApiCallbacks cbs = {app, api_get_status_cb, api_reload_cb};
        app->api = control_api_create(cp, app->config.control_api_token, app->jobs, &cbs);
        char api_err[256] = {0};
        if (app->api && !control_api_start(app->api, api_err, sizeof(api_err))) {
            fprintf(stderr, "[control_api] warning: %s\n", api_err);
        }
    }

    poll_state(app, SDL_GetTicks(), true);
    return true;
}

void app_shutdown(AppState *app) {
    if (!app) return;
    if (app->api) {
        control_api_destroy(app->api);
        app->api = NULL;
    }
    if (app->jobs) {
        job_queue_destroy(app->jobs);
        app->jobs = NULL;
    }
    if (app->ftp) {
        ftp_server_destroy(app->ftp);
        app->ftp = NULL;
    }
    if (app->img.tex) {
        SDL_DestroyTexture(app->img.tex);
        app->img.tex = NULL;
    }
    for (int i = 0; i < 3; i++) {
        torbox_list_free(&app->tb.lists[i]);
    }
    torbox_list_free(&app->tb.fetch_result);
    if (app->tb.fetch_mu) {
        pthread_mutex_destroy((pthread_mutex_t *)app->tb.fetch_mu);
        free(app->tb.fetch_mu);
        app->tb.fetch_mu = NULL;
    }
    fs_dir_free(&app->panes[0].raw_list);
    fs_dir_free(&app->panes[0].list);
    fs_dir_free(&app->panes[1].raw_list);
    fs_dir_free(&app->panes[1].list);
    free(app->viewer.buf);
    app->viewer.buf = NULL;
}

void app_update(AppState *app, SDL_Renderer *renderer, uint32_t now_ms) {
    (void)renderer;
    poll_state(app, now_ms, false);
    if (app->status_msg[0] && (int32_t)(now_ms - app->status_expire_ms) >= 0) {
        app->status_msg[0] = '\0';
        app->status_is_error = false;
    }
}

static void toggle_ftp_server(AppState *app, uint32_t now_ms) {
    if (!app->ftp) return;
    poll_state(app, now_ms, true);
    if (app->ftp_stats.running) {
        ftp_server_stop(app->ftp);
        poll_state(app, now_ms, true);
        app_set_status(app, false, now_ms, "FTP server stopped");
    } else {
        char err[256] = {0};
        if (ftp_server_start(app->ftp, err, sizeof(err))) {
            poll_state(app, now_ms, true);
            app_set_status(app, false, now_ms, "FTP listening on ftp://%s:%u",
                           app->ftp_stats.bind_ip, app->ftp_stats.port);
        } else {
            poll_state(app, now_ms, true);
            app_set_status(app, true, now_ms, "FTP start failed: %s", err);
        }
    }
}

static void queue_transfer(AppState *app, bool is_move, uint32_t now_ms) {
    PaneState *src = &app->panes[app->active_pane];
    PaneState *dst = &app->panes[1 - app->active_pane];
    size_t sel = count_selected_real(src);
    size_t queued = 0;

    for (size_t i = 0; i < src->list.count; i++) {
        FsEntry *e = &src->list.items[i];
        if (e->is_parent) continue;
        bool use = (sel > 0) ? e->selected : (i == src->cursor);
        if (!use) continue;

        char sp[PATH_MAX], dp[PATH_MAX];
        if (!fs_path_join(src->cwd, e->name, sp, sizeof(sp)) ||
            !fs_path_join(dst->cwd, e->name, dp, sizeof(dp))) continue;
        char lbl[192];
        snprintf(lbl, sizeof(lbl), "%s %.160s", is_move ? "Move" : "Copy", e->name);
        if (job_queue_enqueue_fs(app->jobs, is_move ? JOB_MOVE : JOB_COPY, lbl, sp, dp) > 0) {
            queued++;
            e->selected = false;
        }
    }
    if (queued > 0) {
        poll_state(app, now_ms, true);
        app_set_status(app, false, now_ms, "Queued %zu %s job(s)", queued, is_move ? "move" : "copy");
    } else {
        app_set_status(app, true, now_ms, "Select a file or folder first");
    }
}

static void start_delete_confirm(AppState *app, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];
    size_t sel = count_selected_real(p);
    if (sel == 0 && (p->cursor >= p->list.count || p->list.items[p->cursor].is_parent)) {
        app_set_status(app, true, now_ms, "Select a file or folder to delete");
        return;
    }
    app->confirm_kind = CONFIRM_DELETE;
    app->confirm_cursor = 1;
    snprintf(app->confirm_title, sizeof(app->confirm_title), "Confirm Delete");
    if (sel > 0) {
        snprintf(app->confirm_body, sizeof(app->confirm_body),
                 "Permanently delete %zu selected item(s)?", sel);
    } else {
        snprintf(app->confirm_body, sizeof(app->confirm_body),
                 "Permanently delete \"%.190s\"?", p->list.items[p->cursor].name);
    }
    app->modal = MODAL_CONFIRM;
}

static void execute_delete_queued(AppState *app, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];
    size_t sel = count_selected_real(p);
    size_t queued = 0;

    for (size_t i = 0; i < p->list.count; i++) {
        FsEntry *e = &p->list.items[i];
        if (e->is_parent) continue;
        bool use = (sel > 0) ? e->selected : (i == p->cursor);
        if (!use) continue;
        char full[PATH_MAX];
        if (!fs_path_join(p->cwd, e->name, full, sizeof(full))) continue;
        char lbl[192];
        snprintf(lbl, sizeof(lbl), "Delete %.160s", e->name);
        if (job_queue_enqueue_fs(app->jobs, JOB_DELETE, lbl, full, NULL) > 0) {
            queued++;
            e->selected = false;
        }
    }
    poll_state(app, now_ms, true);
    app_set_status(app, false, now_ms, "Queued delete for %zu item(s)", queued);
}

static void open_osk(AppState *app, OskPurpose purpose, const char *title, const char *initial) {
    memset(&app->osk, 0, sizeof(app->osk));
    app->osk.purpose = purpose;
    snprintf(app->osk.title, sizeof(app->osk.title), "%s", title);
    if (initial) snprintf(app->osk.text, sizeof(app->osk.text), "%.255s", initial);
    app->osk.row = 1;
    app->osk.col = 0;
    app->modal = MODAL_OSK;
}

static void accept_osk(AppState *app, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];
    if (app->osk.purpose == OSK_FILTER) {
        snprintf(p->filter, sizeof(p->filter), "%.63s", app->osk.text);
        apply_pane_filter(p, NULL);
        app->modal = MODAL_NONE;
        if (p->filter[0]) app_set_status(app, false, now_ms, "Filter: \"%s\" (%zu shown)", p->filter, p->list.count);
        else app_set_status(app, false, now_ms, "Filter cleared");
        return;
    }
    if (app->osk.purpose == OSK_TORBOX_KEY) {
        snprintf(app->config.torbox_api_key, sizeof(app->config.torbox_api_key), "%.127s", app->osk.text);
        save_config_quiet(app);
        app->modal = MODAL_SETTINGS;
        app_set_status(app, false, now_ms, "TorBox API key saved");
        return;
    }
    if (app->osk.purpose == OSK_DL_DIR) {
        if (app->osk.text[0] == '/') {
            fs_path_normalize("/", app->osk.text, app->config.default_download_dir, sizeof(app->config.default_download_dir));
            save_config_quiet(app);
            app_set_status(app, false, now_ms, "Download folder set to %s", app->config.default_download_dir);
        } else {
            app_set_status(app, true, now_ms, "Download folder must start with /");
        }
        app->modal = MODAL_SETTINGS;
        return;
    }
    if (!app->osk.text[0]) {
        app_set_status(app, true, now_ms, "Name cannot be empty");
        return;
    }
    char target[PATH_MAX];
    if (!fs_path_join(p->cwd, app->osk.text, target, sizeof(target))) {
        app_set_status(app, true, now_ms, "Invalid name");
        return;
    }
    char err[256] = {0};
    bool ok = (app->osk.purpose == OSK_MKDIR)
        ? fs_mkdir(target, err, sizeof(err))
        : fs_rename(app->osk.original_path, target, err, sizeof(err));
    if (ok) {
        app_set_status(app, false, now_ms, "%s %s",
                       app->osk.purpose == OSK_MKDIR ? "Created folder" : "Renamed to",
                       app->osk.text);
    } else {
        app_set_status(app, true, now_ms, "%s", err);
    }
    app->modal = MODAL_NONE;
    app_refresh_pane(app, 0, true);
    app_refresh_pane(app, 1, true);
}

void app_handle_text_input(AppState *app, const char *text) {
    if (app->modal != MODAL_OSK || !text) return;
    bool allow_slash = (app->osk.purpose == OSK_DL_DIR);
    size_t cur = strlen(app->osk.text);
    for (const char *p = text; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c >= 32 && c < 127 && (allow_slash || c != '/') && cur + 1 < sizeof(app->osk.text)) {
            app->osk.text[cur++] = (char)c;
            app->osk.text[cur] = '\0';
        }
    }
}

void app_handle_osk_backspace(AppState *app) {
    if (app->modal != MODAL_OSK) return;
    size_t cur = strlen(app->osk.text);
    if (cur > 0) app->osk.text[cur - 1] = '\0';
}

static void execute_menu_item(AppState *app, SDL_Renderer *renderer, int item, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];
    app->modal = MODAL_NONE;

    switch (item) {
    case MENU_COPY:  queue_transfer(app, false, now_ms); break;
    case MENU_MOVE:  queue_transfer(app, true, now_ms);  break;
    case MENU_DELETE: start_delete_confirm(app, now_ms); break;
    case MENU_RENAME:
        if (p->cursor < p->list.count && !p->list.items[p->cursor].is_parent) {
            const FsEntry *e = &p->list.items[p->cursor];
            open_osk(app, OSK_RENAME, "Rename Item", e->name);
            fs_path_join(p->cwd, e->name, app->osk.original_path, sizeof(app->osk.original_path));
        }
        break;
    case MENU_MKDIR:
        open_osk(app, OSK_MKDIR, "New Folder", "NewFolder");
        break;
    case MENU_EXTRACT:
        if (p->cursor < p->list.count && !p->list.items[p->cursor].is_dir &&
            archive_is_supported(p->list.items[p->cursor].name)) {
            char src[PATH_MAX], stem[256], dst[PATH_MAX], lbl[192];
            fs_path_join(p->cwd, p->list.items[p->cursor].name, src, sizeof(src));
            archive_stem_name(src, stem, sizeof(stem));
            fs_path_join(p->cwd, stem, dst, sizeof(dst));
            snprintf(lbl, sizeof(lbl), "Extract %.160s", p->list.items[p->cursor].name);
            job_queue_enqueue_fs(app->jobs, JOB_EXTRACT, lbl, src, dst);
            poll_state(app, now_ms, true);
            app_set_status(app, false, now_ms, "Queued extraction to %s/", stem);
        } else {
            app_set_status(app, true, now_ms, "Select a supported archive (.zip/.7z/.rar/.tar)");
        }
        break;
    case MENU_SEND_TORRENT:
        if (!app->config.torbox_api_key[0]) {
            app_set_status(app, true, now_ms, "Set TorBox API key in Settings or ps5-init first");
        } else if (p->cursor < p->list.count && is_torrent_file(p->list.items[p->cursor].name)) {
            char full[PATH_MAX], err[256] = {0};
            fs_path_join(p->cwd, p->list.items[p->cursor].name, full, sizeof(full));
            if (torbox_add_torrent_file(NULL, app->config.torbox_api_key, full, err, sizeof(err))) {
                app_set_status(app, false, now_ms, "Added %s to TorBox", p->list.items[p->cursor].name);
            } else {
                app_set_status(app, true, now_ms, "%s", err);
            }
        } else {
            app_set_status(app, true, now_ms, "Select a .torrent file to send to TorBox");
        }
        break;
    case MENU_PROPS:
        open_props(app, now_ms);
        break;
    case MENU_FILTER:
        open_osk(app, OSK_FILTER, "Filter Current Pane (empty to clear)", p->filter);
        break;
    case MENU_VIEW_FILE:
        if (p->cursor < p->list.count && !p->list.items[p->cursor].is_dir) {
            char full[PATH_MAX];
            if (fs_path_join(p->cwd, p->list.items[p->cursor].name, full, sizeof(full))) {
                if (image_is_supported(full)) {
                    open_image_viewer(app, renderer, full, p->list.items[p->cursor].name, now_ms);
                } else {
                    open_text_viewer(app, full, p->list.items[p->cursor].name, now_ms);
                }
            }
        } else {
            app_set_status(app, true, now_ms, "Select a regular file to view");
        }
        break;
    case MENU_TORBOX:
        app->modal = MODAL_TORBOX;
        if (!app->tb.loaded[app->tb.kind] && app->config.torbox_api_key[0]) {
            start_torbox_fetch(app, app->tb.kind, now_ms);
        }
        break;
    case MENU_TRANSFERS:
        poll_state(app, now_ms, true);
        app->transfers_cursor = 0;
        app->transfers_scroll = 0;
        app->modal = MODAL_TRANSFERS;
        break;
    case MENU_SETTINGS:
        app->settings_cursor = 0;
        app->modal = MODAL_SETTINGS;
        break;
    case MENU_FTP_PANEL:
        app_refresh_bookmarks(app);
        poll_state(app, now_ms, true);
        app->modal = MODAL_FTP_PLACES;
        break;
    case MENU_TOGGLE_HIDDEN:
        app->show_hidden = !app->show_hidden;
        save_config_quiet(app);
        app_refresh_pane(app, 0, true);
        app_refresh_pane(app, 1, true);
        app_set_status(app, false, now_ms, "Hidden files: %s", app->show_hidden ? "Shown" : "Hidden");
        break;
    case MENU_CYCLE_SORT:
        app->sort_mode = (FsSortMode)((app->sort_mode + 1) % 3);
        save_config_quiet(app);
        app_refresh_pane(app, 0, true);
        app_refresh_pane(app, 1, true);
        app_set_status(app, false, now_ms, "Sort order: %s", fs_sort_mode_label(app->sort_mode));
        break;
    case MENU_REFRESH:
        app_refresh_pane(app, 0, true);
        app_refresh_pane(app, 1, true);
        app_refresh_bookmarks(app);
        app_set_status(app, false, now_ms, "Refreshed both panes");
        break;
    case MENU_EXIT:
        app->confirm_kind = CONFIRM_EXIT;
        app->confirm_cursor = 1;
        snprintf(app->confirm_title, sizeof(app->confirm_title), "Exit PS5Filer");
        snprintf(app->confirm_body, sizeof(app->confirm_body), "Stop background services and exit PS5Filer?");
        app->modal = MODAL_CONFIRM;
        break;
    default:
        break;
    }
}

static void navigate_up(AppState *app, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];
    char parent[PATH_MAX];
    if (strcmp(p->cwd, "/") == 0) return;
    if (!fs_path_parent(p->cwd, parent, sizeof(parent))) return;
    snprintf(p->cwd, sizeof(p->cwd), "%s", parent);
    p->filter[0] = '\0';
    app_refresh_pane(app, app->active_pane, false);
    if (p->last_error[0]) app_set_status(app, true, now_ms, "%s", p->last_error);
}

static void handle_browser_action(AppState *app, SDL_Renderer *renderer, UiAction act, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];
    switch (act) {
    case ACT_UP:
        if (p->cursor > 0) { p->cursor--; clamp_pane_view(p); }
        break;
    case ACT_DOWN:
        if (p->list.count > 0 && p->cursor + 1 < p->list.count) { p->cursor++; clamp_pane_view(p); }
        break;
    case ACT_PAGE_UP:
        if (p->cursor > VISIBLE_ROWS) p->cursor -= VISIBLE_ROWS; else p->cursor = 0;
        clamp_pane_view(p);
        break;
    case ACT_PAGE_DOWN:
        if (p->list.count > 0) {
            p->cursor += VISIBLE_ROWS;
            if (p->cursor >= p->list.count) p->cursor = p->list.count - 1;
            clamp_pane_view(p);
        }
        break;
    case ACT_LEFT: app->active_pane = 0; break;
    case ACT_RIGHT: app->active_pane = 1; break;
    case ACT_L1: app->active_pane = 0; break;
    case ACT_R1: app->active_pane = 1; break;
    case ACT_SWITCH_PANE: app->active_pane = 1 - app->active_pane; break;
    case ACT_CONFIRM:
        if (p->cursor < p->list.count) {
            FsEntry *e = &p->list.items[p->cursor];
            if (e->is_parent) {
                navigate_up(app, now_ms);
            } else if (e->is_dir) {
                char next[PATH_MAX], prev[PATH_MAX];
                if (fs_path_join(p->cwd, e->name, next, sizeof(next))) {
                    snprintf(prev, sizeof(prev), "%s", p->cwd);
                    snprintf(p->cwd, sizeof(p->cwd), "%s", next);
                    p->filter[0] = '\0';
                    app_refresh_pane(app, app->active_pane, false);
                    if (p->last_error[0]) {
                        app_set_status(app, true, now_ms, "%s", p->last_error);
                        snprintf(p->cwd, sizeof(p->cwd), "%s", prev);
                        app_refresh_pane(app, app->active_pane, false);
                    }
                }
            } else {
                char full[PATH_MAX];
                if (fs_path_join(p->cwd, e->name, full, sizeof(full))) {
                    if (image_is_supported(full)) open_image_viewer(app, renderer, full, e->name, now_ms);
                    else open_text_viewer(app, full, e->name, now_ms);
                }
            }
        }
        break;
    case ACT_BACK: navigate_up(app, now_ms); break;
    case ACT_MARK:
        if (p->cursor < p->list.count && !p->list.items[p->cursor].is_parent) {
            p->list.items[p->cursor].selected = !p->list.items[p->cursor].selected;
            if (p->cursor + 1 < p->list.count) { p->cursor++; clamp_pane_view(p); }
        }
        break;
    case ACT_MENU:
        app->menu_cursor = 0;
        app->menu_scroll = 0;
        app->modal = MODAL_MENU;
        break;
    case ACT_OPTIONS:
        app_refresh_bookmarks(app);
        poll_state(app, now_ms, true);
        app->modal = MODAL_FTP_PLACES;
        break;
    case ACT_TOGGLE_FTP:
        toggle_ftp_server(app, now_ms);
        break;
    case ACT_QUIT:
        app->running = false;
        break;
    default:
        break;
    }
}

void app_handle_action(AppState *app, SDL_Renderer *renderer, UiAction act, uint32_t now_ms) {
    if (act == ACT_NONE) return;
    if (act == ACT_QUIT) { app->running = false; return; }

    switch (app->modal) {
    case MODAL_NONE:
        handle_browser_action(app, renderer, act, now_ms);
        break;

    case MODAL_MENU: {
        int col = app->menu_cursor / 9;
        int row = app->menu_cursor % 9;
        if (act == ACT_UP) {
            row = (row + 8) % 9;
            app->menu_cursor = col * 9 + row;
        } else if (act == ACT_DOWN) {
            row = (row + 1) % 9;
            app->menu_cursor = col * 9 + row;
        } else if (act == ACT_LEFT || act == ACT_L1) {
            app->menu_cursor = row;
        } else if (act == ACT_RIGHT || act == ACT_R1) {
            app->menu_cursor = 9 + row;
        } else if (act == ACT_SWITCH_PANE) {
            app->menu_cursor = (col == 0) ? (9 + row) : row;
        } else if (act == ACT_CONFIRM) {
            execute_menu_item(app, renderer, app->menu_cursor, now_ms);
        } else if (act == ACT_BACK || act == ACT_MENU) {
            app->modal = MODAL_NONE;
        }
        break;
    }

    case MODAL_FTP_PLACES:
        if (act == ACT_L1) app->ftp_panel_focus = 0;
        else if (act == ACT_R1) app->ftp_panel_focus = 1;
        else if (act == ACT_LEFT || act == ACT_RIGHT || act == ACT_SWITCH_PANE) app->ftp_panel_focus = 1 - app->ftp_panel_focus;
        else if (act == ACT_MARK || act == ACT_TOGGLE_FTP) toggle_ftp_server(app, now_ms);
        else if (act == ACT_UP) {
            if (app->ftp_panel_focus == 0 && app->bookmark_count > 0)
                app->bookmark_cursor = (app->bookmark_cursor + (int)app->bookmark_count - 1) % (int)app->bookmark_count;
            else app->ftp_ctrl_cursor = (app->ftp_ctrl_cursor + 2) % 3;
        } else if (act == ACT_DOWN) {
            if (app->ftp_panel_focus == 0 && app->bookmark_count > 0)
                app->bookmark_cursor = (app->bookmark_cursor + 1) % (int)app->bookmark_count;
            else app->ftp_ctrl_cursor = (app->ftp_ctrl_cursor + 1) % 3;
        } else if (act == ACT_CONFIRM) {
            if (app->ftp_panel_focus == 0 && app->bookmark_cursor < (int)app->bookmark_count) {
                if (app->bookmark_ok[app->bookmark_cursor]) {
                    PaneState *p = &app->panes[app->active_pane];
                    snprintf(p->cwd, sizeof(p->cwd), "%s", app->bookmarks[app->bookmark_cursor].path);
                    p->filter[0] = '\0';
                    app_refresh_pane(app, app->active_pane, false);
                    app->modal = MODAL_NONE;
                    app_set_status(app, false, now_ms, "Opened %s", p->cwd);
                } else {
                    app_set_status(app, true, now_ms, "Not mounted: %s", app->bookmarks[app->bookmark_cursor].path);
                }
            } else {
                if (app->ftp_ctrl_cursor == 0) toggle_ftp_server(app, now_ms);
                else if (app->ftp_ctrl_cursor == 1 && app->ftp) {
                    ftp_server_stop(app->ftp);
                    char err[256] = {0};
                    if (ftp_server_start(app->ftp, err, sizeof(err))) {
                        poll_state(app, now_ms, true);
                        app_set_status(app, false, now_ms, "FTP restarted on port %u", app->ftp_stats.port);
                    } else {
                        app_set_status(app, true, now_ms, "FTP restart failed: %s", err);
                    }
                } else {
                    app_refresh_bookmarks(app);
                    poll_state(app, now_ms, true);
                }
            }
        } else if (act == ACT_BACK || act == ACT_OPTIONS) app->modal = MODAL_NONE;
        break;

    case MODAL_CONFIRM:
        if (act == ACT_LEFT || act == ACT_RIGHT || act == ACT_SWITCH_PANE || act == ACT_L1 || act == ACT_R1) app->confirm_cursor = 1 - app->confirm_cursor;
        else if (act == ACT_BACK) app->modal = MODAL_NONE;
        else if (act == ACT_CONFIRM) {
            app->modal = MODAL_NONE;
            if (app->confirm_cursor == 0) {
                if (app->confirm_kind == CONFIRM_DELETE) execute_delete_queued(app, now_ms);
                else if (app->confirm_kind == CONFIRM_EXIT) app->running = false;
            }
        }
        break;

    case MODAL_OSK:
        if (act == ACT_UP) {
            app->osk.row = (app->osk.row + osk_row_count() - 1) % osk_row_count();
            int cols = osk_col_count(app->osk.row);
            if (app->osk.col >= cols) app->osk.col = cols - 1;
        } else if (act == ACT_DOWN) {
            app->osk.row = (app->osk.row + 1) % osk_row_count();
            int cols = osk_col_count(app->osk.row);
            if (app->osk.col >= cols) app->osk.col = cols - 1;
        } else if (act == ACT_LEFT) {
            int cols = osk_col_count(app->osk.row);
            app->osk.col = (app->osk.col + cols - 1) % cols;
        } else if (act == ACT_RIGHT) {
            int cols = osk_col_count(app->osk.row);
            app->osk.col = (app->osk.col + 1) % cols;
        } else if (act == ACT_SWITCH_PANE || act == ACT_L1 || act == ACT_R1) {
            app->osk.shift = !app->osk.shift;
        } else if (act == ACT_MARK) {
            app_handle_osk_backspace(app);
        } else if (act == ACT_OPTIONS) {
            accept_osk(app, now_ms);
        } else if (act == ACT_BACK) {
            app->modal = MODAL_NONE;
        } else if (act == ACT_CONFIRM) {
            const char *lbl = osk_key_label(app->osk.row, app->osk.col, app->osk.shift);
            if (app->osk.row == 4) {
                if (strcmp(lbl, "Shift") == 0) app->osk.shift = !app->osk.shift;
                else if (strcmp(lbl, "Space") == 0) app_handle_text_input(app, " ");
                else if (strcmp(lbl, "Backspace") == 0) app_handle_osk_backspace(app);
                else if (strcmp(lbl, "OK") == 0) accept_osk(app, now_ms);
                else if (strcmp(lbl, "Cancel") == 0) app->modal = MODAL_NONE;
            } else {
                app_handle_text_input(app, lbl);
            }
        }
        break;

    case MODAL_VIEWER:
        if (act == ACT_BACK) app->modal = MODAL_NONE;
        else if (act == ACT_MARK) { app->viewer.hex_mode = !app->viewer.hex_mode; app->viewer.scroll_line = 0; viewer_recalc_lines(&app->viewer); }
        else if (act == ACT_UP && app->viewer.scroll_line > 0) app->viewer.scroll_line--;
        else if (act == ACT_DOWN && app->viewer.scroll_line + 1 < app->viewer.total_lines) app->viewer.scroll_line++;
        else if (act == ACT_PAGE_UP) app->viewer.scroll_line = (app->viewer.scroll_line > 20) ? app->viewer.scroll_line - 20 : 0;
        else if (act == ACT_PAGE_DOWN && app->viewer.total_lines > 0) {
            app->viewer.scroll_line += 20;
            if (app->viewer.scroll_line >= app->viewer.total_lines) app->viewer.scroll_line = app->viewer.total_lines - 1;
        }
        break;

    case MODAL_IMAGE:
        if (act == ACT_BACK) {
            if (app->img.tex) { SDL_DestroyTexture(app->img.tex); app->img.tex = NULL; }
            app->modal = MODAL_NONE;
        } else if (act == ACT_MARK) {
            app->img.zoom_100 = !app->img.zoom_100;
            app->img.pan_x = 0;
            app->img.pan_y = 0;
        } else if (app->img.zoom_100) {
            if (act == ACT_LEFT) app->img.pan_x += 80;
            else if (act == ACT_RIGHT) app->img.pan_x -= 80;
            else if (act == ACT_UP) app->img.pan_y += 80;
            else if (act == ACT_DOWN) app->img.pan_y -= 80;
        }
        break;

    case MODAL_TORBOX: {
        TorboxList *cur = &app->tb.lists[app->tb.kind];
        if (act == ACT_BACK) {
            if (app->tb.picking_file) app->tb.picking_file = false;
            else app->modal = MODAL_NONE;
        } else if (act == ACT_SWITCH_PANE || act == ACT_LEFT || act == ACT_RIGHT || act == ACT_L1 || act == ACT_R1) {
            if (!app->tb.picking_file) {
                int dir = (act == ACT_LEFT || act == ACT_L1) ? -1 : 1;
                app->tb.kind = (TorboxKind)(((int)app->tb.kind + 3 + dir) % 3);
                app->tb.item_cursor = 0;
                app->tb.item_scroll = 0;
                if (!app->tb.loaded[app->tb.kind] && app->config.torbox_api_key[0]) {
                    start_torbox_fetch(app, app->tb.kind, now_ms);
                }
            }
        } else if (act == ACT_MENU) {
            start_torbox_fetch(app, app->tb.kind, now_ms);
        } else if (act == ACT_UP) {
            if (app->tb.picking_file) {
                if (app->tb.file_cursor > 0) app->tb.file_cursor--;
                if (app->tb.file_cursor < app->tb.file_scroll) app->tb.file_scroll = app->tb.file_cursor;
            } else {
                if (app->tb.item_cursor > 0) app->tb.item_cursor--;
                if (app->tb.item_cursor < app->tb.item_scroll) app->tb.item_scroll = app->tb.item_cursor;
            }
        } else if (act == ACT_DOWN) {
            if (app->tb.picking_file && app->tb.item_cursor < cur->count) {
                TorboxItem *it = &cur->items[app->tb.item_cursor];
                if (app->tb.file_cursor + 1 < it->file_count) app->tb.file_cursor++;
                if (app->tb.file_cursor >= app->tb.file_scroll + 7) app->tb.file_scroll = app->tb.file_cursor - 6;
            } else if (app->tb.item_cursor + 1 < cur->count) {
                app->tb.item_cursor++;
                if (app->tb.item_cursor >= app->tb.item_scroll + 8) app->tb.item_scroll = app->tb.item_cursor - 7;
            }
        } else if (act == ACT_MARK && !app->tb.picking_file && app->tb.item_cursor < cur->count) {
            // Queue full item as ZIP
            TorboxItem *it = &cur->items[app->tb.item_cursor];
            TorboxJobParams tp;
            memset(&tp, 0, sizeof(tp));
            tp.kind = it->kind;
            tp.item_id = it->id;
            tp.file_id = -1;
            tp.zip_link = true;
            snprintf(tp.filename, sizeof(tp.filename), "%.240s.zip", it->name[0] ? it->name : "torbox_bundle");
            snprintf(tp.dest_dir, sizeof(tp.dest_dir), "%s", app->panes[app->active_pane].cwd);
            tp.auto_extract = app->config.auto_extract;
            tp.delete_after_extract = app->config.delete_archive_after_extract;
            job_queue_enqueue_torbox(app->jobs, &tp);
            poll_state(app, now_ms, true);
            app_set_status(app, false, now_ms, "Queued ZIP download: %s", tp.filename);
        } else if (act == ACT_CONFIRM && app->tb.item_cursor < cur->count) {
            TorboxItem *it = &cur->items[app->tb.item_cursor];
            if (!app->tb.picking_file && it->file_count > 1) {
                app->tb.picking_file = true;
                app->tb.file_cursor = 0;
                app->tb.file_scroll = 0;
            } else {
                TorboxJobParams tp;
                memset(&tp, 0, sizeof(tp));
                tp.kind = it->kind;
                tp.item_id = it->id;
                if (it->file_count > 0) {
                    size_t fidx = app->tb.picking_file ? app->tb.file_cursor : 0;
                    if (fidx >= it->file_count) fidx = 0;
                    tp.file_id = it->files[fidx].id;
                    snprintf(tp.filename, sizeof(tp.filename), "%s",
                             it->files[fidx].short_name[0] ? it->files[fidx].short_name : it->name);
                } else {
                    tp.file_id = -1;
                    tp.zip_link = (it->kind != TB_WEBDL);
                    snprintf(tp.filename, sizeof(tp.filename), "%s", it->name[0] ? it->name : "download.bin");
                }
                snprintf(tp.dest_dir, sizeof(tp.dest_dir), "%s", app->panes[app->active_pane].cwd);
                tp.auto_extract = app->config.auto_extract;
                tp.delete_after_extract = app->config.delete_archive_after_extract;
                job_queue_enqueue_torbox(app->jobs, &tp);
                poll_state(app, now_ms, true);
                app->tb.picking_file = false;
                app_set_status(app, false, now_ms, "Queued TorBox download: %s", tp.filename);
            }
        }
        break;
    }

    case MODAL_TRANSFERS:
        if (act == ACT_BACK) app->modal = MODAL_NONE;
        else if (act == ACT_UP && app->transfers_cursor > 0) {
            app->transfers_cursor--;
            if (app->transfers_cursor < app->transfers_scroll) app->transfers_scroll = app->transfers_cursor;
        } else if (act == ACT_DOWN && app->transfers_cursor + 1 < app->job_count) {
            app->transfers_cursor++;
            if (app->transfers_cursor >= app->transfers_scroll + 6) app->transfers_scroll = app->transfers_cursor - 5;
        } else if (act == ACT_MARK && app->transfers_cursor < app->job_count) {
            job_queue_cancel(app->jobs, app->job_items[app->transfers_cursor].id);
            poll_state(app, now_ms, true);
        } else if (act == ACT_MENU) {
            job_queue_clear_finished(app->jobs);
            app->transfers_cursor = 0;
            app->transfers_scroll = 0;
            poll_state(app, now_ms, true);
        }
        break;

    case MODAL_PROPS:
        if (act == ACT_BACK) app->modal = MODAL_NONE;
        else if (act == ACT_CONFIRM && app->props.hash_job_id == 0 && strcmp(app->props.type_label, "Directory") != 0) {
            snprintf(app->props.sha256, sizeof(app->props.sha256), "Computing SHA-256 in background...");
            char lbl[192];
            snprintf(lbl, sizeof(lbl), "SHA-256 %.160s", app->props.name);
            app->props.hash_job_id = job_queue_enqueue_fs(app->jobs, JOB_SHA256, lbl, app->props.full_path, NULL);
            poll_state(app, now_ms, true);
        }
        break;

    case MODAL_SETTINGS: {
        static const int kOverscans[] = {0, 16, 24, 32, 48, 64};
        const int kRows = 6;
        if (act == ACT_BACK) app->modal = MODAL_NONE;
        else if (act == ACT_UP) app->settings_cursor = (app->settings_cursor + kRows - 1) % kRows;
        else if (act == ACT_DOWN) app->settings_cursor = (app->settings_cursor + 1) % kRows;
        else if (act == ACT_CONFIRM || act == ACT_LEFT || act == ACT_RIGHT) {
            int dir = (act == ACT_LEFT) ? -1 : 1;
            switch (app->settings_cursor) {
            case 0: // Theme
                app->config.theme_id = (app->config.theme_id + 3 + dir) % 3;
                save_config_quiet(app);
                break;
            case 1: { // Overscan
                int cur_i = 0;
                for (int i = 0; i < 6; i++) if (kOverscans[i] == app->config.overscan_px) cur_i = i;
                app->config.overscan_px = kOverscans[(cur_i + 6 + dir) % 6];
                save_config_quiet(app);
                break;
            }
            case 2: // Auto extract
                app->config.auto_extract = !app->config.auto_extract;
                save_config_quiet(app);
                break;
            case 3: // Delete archive after extract
                app->config.delete_archive_after_extract = !app->config.delete_archive_after_extract;
                save_config_quiet(app);
                break;
            case 4: // Default download dir
                if (act == ACT_CONFIRM) open_osk(app, OSK_DL_DIR, "Default Download Folder", app->config.default_download_dir);
                break;
            case 5: // TorBox API key
                if (act == ACT_CONFIRM) open_osk(app, OSK_TORBOX_KEY, "TorBox API Key", app->config.torbox_api_key);
                break;
            }
        }
        break;
    }
    }
}

void app_setup_screenshot_scene(AppState *app, SDL_Renderer *renderer, const char *scene, uint32_t now_ms) {
    if (!scene || strcmp(scene, "main") == 0) {
        app->modal = MODAL_NONE;
        if (app->panes[0].list.count > 2 && !app->panes[0].list.items[2].is_parent) {
            app->panes[0].list.items[2].selected = true;
            app->panes[0].cursor = 1;
        }
        app_set_status(app, false, now_ms, "PS5Filer v0.3.0 ready - TorBox & Control API :%u online",
                       app->api ? control_api_get_port(app->api) : 8131);
    } else if (strcmp(scene, "oled") == 0) {
        app->config.theme_id = 1;
        app->config.overscan_px = 24;
        app->modal = MODAL_NONE;
        if (app->panes[0].list.count > 2) app->panes[0].list.items[2].selected = true;
        app_set_status(app, false, now_ms, "OLED Pure Black theme with 24px TV overscan safe-zone");
    } else if (strcmp(scene, "menu") == 0) {
        app->modal = MODAL_MENU;
        app->menu_cursor = 0;
    } else if (strcmp(scene, "ftp") == 0) {
        app_refresh_bookmarks(app);
        poll_state(app, now_ms, true);
        app->modal = MODAL_FTP_PLACES;
        app->ftp_panel_focus = 1;
    } else if (strcmp(scene, "osk") == 0) {
        open_osk(app, OSK_MKDIR, "New Folder", "HomebrewBackups");
    } else if (strcmp(scene, "settings") == 0) {
        app->modal = MODAL_SETTINGS;
        app->settings_cursor = 0;
    } else if (strcmp(scene, "props") == 0) {
        snprintf(app->props.name, sizeof(app->props.name), "ps5filer.elf");
        snprintf(app->props.full_path, sizeof(app->props.full_path), "/data/homebrew/PS5Filer/ps5filer.elf");
        snprintf(app->props.type_label, sizeof(app->props.type_label), "Regular File");
        snprintf(app->props.perms, sizeof(app->props.perms), "-rwxr-xr-x");
        snprintf(app->props.size_exact, sizeof(app->props.size_exact), "6918856 bytes");
        snprintf(app->props.size_human, sizeof(app->props.size_human), "6.60 MB");
        snprintf(app->props.modified, sizeof(app->props.modified), "2026-12-28 22:17:52");
        snprintf(app->props.sha256, sizeof(app->props.sha256), "463556de4683bad68c308b73b715e6bec3714ae1f7a52eed41419a9c68bdbbd7");
        app->modal = MODAL_PROPS;
    } else if (strcmp(scene, "transfers") == 0) {
        app->job_count = 3;
        app->jobs_active = 1;
        app->jobs_queued = 1;
        memset(app->job_items, 0, sizeof(app->job_items));
        app->job_items[0].id = 12;
        app->job_items[0].type = JOB_TORBOX_DOWNLOAD;
        app->job_items[0].state = JOB_RUNNING;
        snprintf(app->job_items[0].label, sizeof(app->job_items[0].label), "HomebrewPack-v2.zip");
        snprintf(app->job_items[0].detail, sizeof(app->job_items[0].detail), "Downloading to /data/downloads...");
        app->job_items[0].bytes_done = 640ULL * 1024 * 1024;
        app->job_items[0].bytes_total = 1024ULL * 1024 * 1024;
        app->job_items[0].speed_bps = 48.5 * 1024 * 1024;
        app->job_items[0].eta_sec = 8;

        app->job_items[1].id = 13;
        app->job_items[1].type = JOB_EXTRACT;
        app->job_items[1].state = JOB_QUEUED;
        snprintf(app->job_items[1].label, sizeof(app->job_items[1].label), "Extract RetroPack.7z");
        snprintf(app->job_items[1].detail, sizeof(app->job_items[1].detail), "Waiting in queue...");

        app->job_items[2].id = 11;
        app->job_items[2].type = JOB_SHA256;
        app->job_items[2].state = JOB_DONE;
        snprintf(app->job_items[2].label, sizeof(app->job_items[2].label), "SHA-256 ps5filer.elf");
        snprintf(app->job_items[2].detail, sizeof(app->job_items[2].detail), "463556de4683bad68c308b73...");
        app->modal = MODAL_TRANSFERS;
    } else if (strcmp(scene, "torbox") == 0) {
        TorboxList *l = &app->tb.lists[TB_TORRENT];
        torbox_list_free(l);
        l->count = 3;
        l->items = calloc(3, sizeof(TorboxItem));
        l->items[0].id = 101; l->items[0].kind = TB_TORRENT; l->items[0].size = 4200ULL * 1024 * 1024;
        snprintf(l->items[0].name, sizeof(l->items[0].name), "OpenSource-Homebrew-Bundle-v2.zip");
        snprintf(l->items[0].state, sizeof(l->items[0].state), "cached");
        l->items[0].cached = true; l->items[0].download_finished = true; l->items[0].file_count = 1;

        l->items[1].id = 102; l->items[1].kind = TB_TORRENT; l->items[1].size = 1850ULL * 1024 * 1024;
        snprintf(l->items[1].name, sizeof(l->items[1].name), "Indies-Archive-Collection");
        snprintf(l->items[1].state, sizeof(l->items[1].state), "cached");
        l->items[1].cached = true; l->items[1].download_finished = true; l->items[1].file_count = 6;

        l->items[2].id = 103; l->items[2].kind = TB_TORRENT; l->items[2].size = 310ULL * 1024 * 1024;
        snprintf(l->items[2].name, sizeof(l->items[2].name), "PS5-Test-Assets.tar.zst");
        snprintf(l->items[2].state, sizeof(l->items[2].state), "downloading");
        l->items[2].progress = 0.62;
        app->tb.loaded[TB_TORRENT] = true;
        snprintf(app->config.torbox_api_key, sizeof(app->config.torbox_api_key), "demo-key");
        app->modal = MODAL_TORBOX;
    } else if (strcmp(scene, "image") == 0) {
        char icon_path[PATH_MAX];
        if (app->has_override_root && fs_path_join(app->override_root, "assets/icon0.png", icon_path, sizeof(icon_path))) {
            open_image_viewer(app, renderer, icon_path, "icon0.png", now_ms);
        }
    } else if (strcmp(scene, "viewer") == 0) {
        if (!app->viewer.buf) app->viewer.buf = malloc(VIEWER_MAX_BYTES);
        const char *sample = "PS5Filer v0.3.0 - Text/Hex/Image Viewer\n\nTorBox, Libarchive, SHA-256, Themes, Overscan!\n";
        size_t slen = strlen(sample);
        memcpy(app->viewer.buf, sample, slen);
        snprintf(app->viewer.title, sizeof(app->viewer.title), "README_PREVIEW.txt");
        app->viewer.len = slen;
        app->viewer.total_size = slen;
        app->viewer.hex_mode = false;
        viewer_recalc_lines(&app->viewer);
        app->modal = MODAL_VIEWER;
    }
}
