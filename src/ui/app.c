#if !defined(__PROSPERO__) && !defined(__FreeBSD__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "app.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const char *const kOskRow0[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "_", "."};
static const char *const kOskRow0S[] = {"!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "+", "=", "."};
static const char *const kOskRow1[] = {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "[", "]", "/"};
static const char *const kOskRow1S[] = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "{", "}", "_"};
static const char *const kOskRow2[] = {"a", "s", "d", "f", "g", "h", "j", "k", "l", ";", "'", ","};
static const char *const kOskRow2S[] = {"A", "S", "D", "F", "G", "H", "J", "K", "L", ":", "\"", ","};
static const char *const kOskRow3[] = {"z", "x", "c", "v", "b", "n", "m", ".", "_", "-", " "};
static const char *const kOskRow3S[] = {"Z", "X", "C", "V", "B", "N", "M", ".", "_", "-", " "};
static const char *const kOskRow4[] = {"Shift", "Space", "Backspace", "OK", "Cancel"};

int osk_row_count(void) {
    return 5;
}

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

static void clamp_pane_view(PaneState *p) {
    if (p->list.count == 0) {
        p->cursor = 0;
        p->scroll = 0;
        return;
    }
    if (p->cursor >= p->list.count) {
        p->cursor = p->list.count - 1;
    }
    if (p->cursor < p->scroll) {
        p->scroll = p->cursor;
    }
    if (p->cursor >= p->scroll + VISIBLE_ROWS) {
        p->scroll = p->cursor - VISIBLE_ROWS + 1;
    }
    if (p->list.count <= VISIBLE_ROWS) {
        p->scroll = 0;
    } else if (p->scroll + VISIBLE_ROWS > p->list.count) {
        p->scroll = p->list.count - VISIBLE_ROWS;
    }
}

void app_refresh_pane(AppState *app, int idx, bool preserve_cursor) {
    if (idx < 0 || idx > 1) return;
    PaneState *p = &app->panes[idx];
    char prev_name[256] = {0};
    if (preserve_cursor && p->cursor < p->list.count) {
        snprintf(prev_name, sizeof(prev_name), "%s", p->list.items[p->cursor].name);
    }

    char err[256] = {0};
    if (!fs_list_dir(p->cwd, app->sort_mode, app->show_hidden, &p->list, err, sizeof(err))) {
        snprintf(p->last_error, sizeof(p->last_error), "%s", err);
    } else {
        p->last_error[0] = '\0';
        char resolved[PATH_MAX];
        snprintf(resolved, sizeof(resolved), "%s", p->list.path);
        snprintf(p->cwd, sizeof(p->cwd), "%s", resolved);
    }

    fs_stat_disk(p->cwd, &p->disk);

    if (preserve_cursor && prev_name[0]) {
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

static size_t count_selected_real(const PaneState *p) {
    size_t n = 0;
    for (size_t i = 0; i < p->list.count; i++) {
        if (!p->list.items[i].is_parent && p->list.items[i].selected) {
            n++;
        }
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
            if (v->buf[i] == '\n') {
                lines++;
            }
        }
        v->total_lines = lines;
    }
}

static void open_viewer(AppState *app, const char *full_path, const char *name, uint32_t now_ms) {
    if (!app->viewer.buf) {
        app->viewer.buf = malloc(VIEWER_MAX_BYTES);
        if (!app->viewer.buf) {
            app_set_status(app, true, now_ms, "Out of memory opening viewer");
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

static void poll_ftp_state(AppState *app, uint32_t now_ms, bool force) {
    if (!app->ftp) return;
    if (!force && (uint32_t)(now_ms - app->last_ftp_poll_ms) < 250u) {
        return;
    }
    app->last_ftp_poll_ms = now_ms;
    ftp_server_get_stats(app->ftp, &app->ftp_stats);
    app->ftp_log_count = ftp_server_get_logs(app->ftp, app->ftp_logs, FTP_MAX_LOG_ENTRIES);
    if (app->ftp_stats.fs_mutation_seq != app->last_seen_mutation_seq) {
        app->last_seen_mutation_seq = app->ftp_stats.fs_mutation_seq;
        app_refresh_pane(app, 0, true);
        app_refresh_pane(app, 1, true);
    }
}

bool app_init(AppState *app,
              const char *override_root,
              uint16_t ftp_port,
              bool allow_port_fallback,
              bool start_ftp) {
    memset(app, 0, sizeof(*app));
    app->running = true;
    app->active_pane = 0;
    app->sort_mode = FS_SORT_NAME;
    app->show_hidden = false;
    app->confirm_cursor = 1; // Default Cancel for safety

    platform_get_system_label(app->system_label, sizeof(app->system_label));

    snprintf(app->panes[0].cwd, sizeof(app->panes[0].cwd), "%s",
             platform_default_left_dir(override_root));
    snprintf(app->panes[1].cwd, sizeof(app->panes[1].cwd), "%s",
             platform_default_right_dir(override_root));

    app_refresh_pane(app, 0, false);
    app_refresh_pane(app, 1, false);
    app_refresh_bookmarks(app);

    app->ftp = ftp_server_create(ftp_port, override_root);
    if (app->ftp && start_ftp) {
        char err[256] = {0};
        bool started = ftp_server_start(app->ftp, err, sizeof(err));
        bool used_fallback = false;
        if (!started && allow_port_fallback && ftp_port == 2121) {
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
                               "Port 2121 busy (nexHEN) - FTP running on ftp://%s:%u",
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
    } else if (app->ftp) {
        app_set_status(app, false, SDL_GetTicks(), "Ready (FTP stopped)");
    }

    poll_ftp_state(app, SDL_GetTicks(), true);
    return true;
}

void app_shutdown(AppState *app) {
    if (!app) return;
    if (app->ftp) {
        ftp_server_destroy(app->ftp);
        app->ftp = NULL;
    }
    fs_dir_free(&app->panes[0].list);
    fs_dir_free(&app->panes[1].list);
    free(app->viewer.buf);
    app->viewer.buf = NULL;
}

void app_update(AppState *app, uint32_t now_ms) {
    poll_ftp_state(app, now_ms, false);
    if (app->status_msg[0] && (int32_t)(now_ms - app->status_expire_ms) >= 0) {
        app->status_msg[0] = '\0';
        app->status_is_error = false;
    }
}

static void toggle_ftp_server(AppState *app, uint32_t now_ms) {
    if (!app->ftp) return;
    poll_ftp_state(app, now_ms, true);
    if (app->ftp_stats.running) {
        ftp_server_stop(app->ftp);
        poll_ftp_state(app, now_ms, true);
        app_set_status(app, false, now_ms, "FTP server stopped");
    } else {
        char err[256] = {0};
        if (ftp_server_start(app->ftp, err, sizeof(err))) {
            poll_ftp_state(app, now_ms, true);
            app_set_status(app, false, now_ms, "FTP listening on ftp://%s:%u",
                           app->ftp_stats.bind_ip, app->ftp_stats.port);
        } else {
            poll_ftp_state(app, now_ms, true);
            app_set_status(app, true, now_ms, "FTP start failed: %s", err);
        }
    }
}

static void do_transfer(AppState *app, bool is_move, uint32_t now_ms) {
    PaneState *src = &app->panes[app->active_pane];
    PaneState *dst = &app->panes[1 - app->active_pane];
    if (src->list.count == 0) {
        app_set_status(app, true, now_ms, "Nothing to %s", is_move ? "move" : "copy");
        return;
    }

    size_t sel = count_selected_real(src);
    size_t ok_count = 0;
    size_t fail_count = 0;
    char last_err[256] = {0};

    for (size_t i = 0; i < src->list.count; i++) {
        FsEntry *e = &src->list.items[i];
        if (e->is_parent) continue;
        bool use = (sel > 0) ? e->selected : (i == src->cursor);
        if (!use) continue;

        char sp[PATH_MAX], dp[PATH_MAX];
        if (!fs_path_join(src->cwd, e->name, sp, sizeof(sp)) ||
            !fs_path_join(dst->cwd, e->name, dp, sizeof(dp))) {
            fail_count++;
            snprintf(last_err, sizeof(last_err), "Path too long");
            continue;
        }
        char err[256] = {0};
        bool ok = is_move
            ? fs_move_recursive(sp, dp, NULL, NULL, err, sizeof(err))
            : fs_copy_recursive(sp, dp, NULL, NULL, err, sizeof(err));
        if (ok) {
            ok_count++;
            e->selected = false;
        } else {
            fail_count++;
            snprintf(last_err, sizeof(last_err), "%s", err);
        }
    }

    app_refresh_pane(app, 0, true);
    app_refresh_pane(app, 1, true);
    if (fail_count > 0) {
        app_set_status(app, true, now_ms, "%s: %zu ok, %zu failed (%s)",
                       is_move ? "Move" : "Copy", ok_count, fail_count, last_err);
    } else if (ok_count > 0) {
        app_set_status(app, false, now_ms, "%s %zu item(s) to %s",
                       is_move ? "Moved" : "Copied", ok_count, dst->cwd);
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
    app->confirm_cursor = 1; // Cancel default
    snprintf(app->confirm_title, sizeof(app->confirm_title), "Confirm Delete");
    if (sel > 0) {
        snprintf(app->confirm_body, sizeof(app->confirm_body),
                 "Permanently delete %zu selected item(s) from %s?", sel, p->cwd);
    } else {
        snprintf(app->confirm_body, sizeof(app->confirm_body),
                 "Permanently delete \"%.200s\"?", p->list.items[p->cursor].name);
    }
    app->modal = MODAL_CONFIRM;
}

static void execute_delete(AppState *app, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];
    size_t sel = count_selected_real(p);
    size_t ok_count = 0;
    size_t fail_count = 0;
    char last_err[256] = {0};

    for (size_t i = 0; i < p->list.count; i++) {
        FsEntry *e = &p->list.items[i];
        if (e->is_parent) continue;
        bool use = (sel > 0) ? e->selected : (i == p->cursor);
        if (!use) continue;

        char full[PATH_MAX];
        if (!fs_path_join(p->cwd, e->name, full, sizeof(full))) {
            fail_count++;
            snprintf(last_err, sizeof(last_err), "Path too long");
            continue;
        }
        char err[256] = {0};
        if (fs_delete_recursive(full, err, sizeof(err))) {
            ok_count++;
        } else {
            fail_count++;
            snprintf(last_err, sizeof(last_err), "%s", err);
        }
    }

    app_refresh_pane(app, 0, true);
    app_refresh_pane(app, 1, true);
    if (fail_count > 0) {
        app_set_status(app, true, now_ms, "Delete: %zu ok, %zu failed (%s)",
                       ok_count, fail_count, last_err);
    } else {
        app_set_status(app, false, now_ms, "Deleted %zu item(s)", ok_count);
    }
}

static void open_osk_rename(AppState *app, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];
    if (p->cursor >= p->list.count || p->list.items[p->cursor].is_parent) {
        app_set_status(app, true, now_ms, "Select a file or folder to rename");
        return;
    }
    const FsEntry *e = &p->list.items[p->cursor];
    memset(&app->osk, 0, sizeof(app->osk));
    app->osk.purpose = OSK_RENAME;
    snprintf(app->osk.title, sizeof(app->osk.title), "Rename Item");
    fs_path_join(p->cwd, e->name, app->osk.original_path, sizeof(app->osk.original_path));
    snprintf(app->osk.text, sizeof(app->osk.text), "%s", e->name);
    app->osk.row = 1;
    app->osk.col = 0;
    app->modal = MODAL_OSK;
}

static void open_osk_mkdir(AppState *app) {
    memset(&app->osk, 0, sizeof(app->osk));
    app->osk.purpose = OSK_MKDIR;
    snprintf(app->osk.title, sizeof(app->osk.title), "New Folder");
    snprintf(app->osk.text, sizeof(app->osk.text), "NewFolder");
    app->osk.row = 1;
    app->osk.col = 0;
    app->modal = MODAL_OSK;
}

static void accept_osk(AppState *app, uint32_t now_ms) {
    if (!app->osk.text[0]) {
        app_set_status(app, true, now_ms, "Name cannot be empty");
        return;
    }
    PaneState *p = &app->panes[app->active_pane];
    char target[PATH_MAX];
    if (!fs_path_join(p->cwd, app->osk.text, target, sizeof(target))) {
        app_set_status(app, true, now_ms, "Invalid name");
        return;
    }
    char err[256] = {0};
    bool ok = false;
    if (app->osk.purpose == OSK_MKDIR) {
        ok = fs_mkdir(target, err, sizeof(err));
        if (ok) app_set_status(app, false, now_ms, "Created folder %s", app->osk.text);
    } else {
        ok = fs_rename(app->osk.original_path, target, err, sizeof(err));
        if (ok) app_set_status(app, false, now_ms, "Renamed to %s", app->osk.text);
    }
    if (!ok) {
        app_set_status(app, true, now_ms, "%s", err);
    }
    app->modal = MODAL_NONE;
    app_refresh_pane(app, 0, true);
    app_refresh_pane(app, 1, true);
}

void app_handle_text_input(AppState *app, const char *text) {
    if (app->modal != MODAL_OSK || !text) return;
    size_t cur = strlen(app->osk.text);
    for (const char *p = text; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c >= 32 && c < 127 && c != '/' && cur + 1 < sizeof(app->osk.text)) {
            app->osk.text[cur++] = (char)c;
            app->osk.text[cur] = '\0';
        }
    }
}

void app_handle_osk_backspace(AppState *app) {
    if (app->modal != MODAL_OSK) return;
    size_t cur = strlen(app->osk.text);
    if (cur > 0) {
        app->osk.text[cur - 1] = '\0';
    }
}

static void execute_menu_item(AppState *app, int item, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];
    app->modal = MODAL_NONE;

    switch (item) {
    case MENU_COPY:
        do_transfer(app, false, now_ms);
        break;
    case MENU_MOVE:
        do_transfer(app, true, now_ms);
        break;
    case MENU_DELETE:
        start_delete_confirm(app, now_ms);
        break;
    case MENU_RENAME:
        open_osk_rename(app, now_ms);
        break;
    case MENU_MKDIR:
        open_osk_mkdir(app);
        break;
    case MENU_SELECT_ALL:
        for (size_t i = 0; i < p->list.count; i++) {
            if (!p->list.items[i].is_parent) p->list.items[i].selected = true;
        }
        app_set_status(app, false, now_ms, "Selected all items");
        break;
    case MENU_CLEAR_SEL:
        for (size_t i = 0; i < p->list.count; i++) {
            p->list.items[i].selected = false;
        }
        app_set_status(app, false, now_ms, "Cleared selection");
        break;
    case MENU_TOGGLE_HIDDEN:
        app->show_hidden = !app->show_hidden;
        app_refresh_pane(app, 0, true);
        app_refresh_pane(app, 1, true);
        app_set_status(app, false, now_ms, "Hidden files: %s", app->show_hidden ? "Shown" : "Hidden");
        break;
    case MENU_CYCLE_SORT:
        app->sort_mode = (FsSortMode)((app->sort_mode + 1) % 3);
        app_refresh_pane(app, 0, true);
        app_refresh_pane(app, 1, true);
        app_set_status(app, false, now_ms, "Sort order: %s", fs_sort_mode_label(app->sort_mode));
        break;
    case MENU_VIEW_FILE:
        if (p->cursor < p->list.count && !p->list.items[p->cursor].is_dir) {
            char full[PATH_MAX];
            if (fs_path_join(p->cwd, p->list.items[p->cursor].name, full, sizeof(full))) {
                open_viewer(app, full, p->list.items[p->cursor].name, now_ms);
            }
        } else {
            app_set_status(app, true, now_ms, "Select a regular file to view");
        }
        break;
    case MENU_REFRESH:
        app_refresh_pane(app, 0, true);
        app_refresh_pane(app, 1, true);
        app_refresh_bookmarks(app);
        app_set_status(app, false, now_ms, "Refreshed both panes");
        break;
    case MENU_FTP_PANEL:
        app_refresh_bookmarks(app);
        poll_ftp_state(app, now_ms, true);
        app->modal = MODAL_FTP_PLACES;
        break;
    case MENU_EXIT:
        app->confirm_kind = CONFIRM_EXIT;
        app->confirm_cursor = 1;
        snprintf(app->confirm_title, sizeof(app->confirm_title), "Exit PS5Filer");
        snprintf(app->confirm_body, sizeof(app->confirm_body),
                 "Stop the FTP server and exit PS5Filer?");
        app->modal = MODAL_CONFIRM;
        break;
    default:
        break;
    }
}

static void navigate_up(AppState *app, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];
    char parent[PATH_MAX];
    if (strcmp(p->cwd, "/") == 0) {
        return;
    }
    if (!fs_path_parent(p->cwd, parent, sizeof(parent))) {
        return;
    }
    snprintf(p->cwd, sizeof(p->cwd), "%s", parent);
    app_refresh_pane(app, app->active_pane, false);
    if (p->last_error[0]) {
        app_set_status(app, true, now_ms, "%s", p->last_error);
    }
}

static void handle_browser_action(AppState *app, UiAction act, uint32_t now_ms) {
    PaneState *p = &app->panes[app->active_pane];

    switch (act) {
    case ACT_UP:
        if (p->cursor > 0) {
            p->cursor--;
            clamp_pane_view(p);
        }
        break;
    case ACT_DOWN:
        if (p->list.count > 0 && p->cursor + 1 < p->list.count) {
            p->cursor++;
            clamp_pane_view(p);
        }
        break;
    case ACT_PAGE_UP:
        if (p->cursor > VISIBLE_ROWS) p->cursor -= VISIBLE_ROWS;
        else p->cursor = 0;
        clamp_pane_view(p);
        break;
    case ACT_PAGE_DOWN:
        if (p->list.count > 0) {
            p->cursor += VISIBLE_ROWS;
            if (p->cursor >= p->list.count) p->cursor = p->list.count - 1;
            clamp_pane_view(p);
        }
        break;
    case ACT_LEFT:
        app->active_pane = 0;
        break;
    case ACT_RIGHT:
        app->active_pane = 1;
        break;
    case ACT_SWITCH_PANE:
        app->active_pane = 1 - app->active_pane;
        break;
    case ACT_CONFIRM:
        if (p->cursor < p->list.count) {
            FsEntry *e = &p->list.items[p->cursor];
            if (e->is_parent) {
                navigate_up(app, now_ms);
            } else if (e->is_dir) {
                char next[PATH_MAX];
                if (fs_path_join(p->cwd, e->name, next, sizeof(next))) {
                    char prev[PATH_MAX];
                    snprintf(prev, sizeof(prev), "%s", p->cwd);
                    snprintf(p->cwd, sizeof(p->cwd), "%s", next);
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
                    open_viewer(app, full, e->name, now_ms);
                }
            }
        }
        break;
    case ACT_BACK:
        navigate_up(app, now_ms);
        break;
    case ACT_MARK:
        if (p->cursor < p->list.count && !p->list.items[p->cursor].is_parent) {
            p->list.items[p->cursor].selected = !p->list.items[p->cursor].selected;
            if (p->cursor + 1 < p->list.count) {
                p->cursor++;
                clamp_pane_view(p);
            }
        }
        break;
    case ACT_MENU:
        app->menu_cursor = 0;
        app->modal = MODAL_MENU;
        break;
    case ACT_OPTIONS:
        app_refresh_bookmarks(app);
        poll_ftp_state(app, now_ms, true);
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

void app_handle_action(AppState *app, UiAction act, uint32_t now_ms) {
    if (act == ACT_NONE) return;
    if (act == ACT_QUIT) {
        app->running = false;
        return;
    }

    switch (app->modal) {
    case MODAL_NONE:
        handle_browser_action(app, act, now_ms);
        break;

    case MODAL_MENU:
        if (act == ACT_UP) {
            app->menu_cursor = (app->menu_cursor + MENU_COUNT - 1) % MENU_COUNT;
        } else if (act == ACT_DOWN) {
            app->menu_cursor = (app->menu_cursor + 1) % MENU_COUNT;
        } else if (act == ACT_CONFIRM) {
            execute_menu_item(app, app->menu_cursor, now_ms);
        } else if (act == ACT_BACK || act == ACT_MENU) {
            app->modal = MODAL_NONE;
        }
        break;

    case MODAL_FTP_PLACES:
        if (act == ACT_LEFT || act == ACT_RIGHT || act == ACT_SWITCH_PANE) {
            app->ftp_panel_focus = 1 - app->ftp_panel_focus;
        } else if (act == ACT_MARK || act == ACT_TOGGLE_FTP) {
            toggle_ftp_server(app, now_ms);
        } else if (act == ACT_UP) {
            if (app->ftp_panel_focus == 0 && app->bookmark_count > 0) {
                app->bookmark_cursor = (app->bookmark_cursor + (int)app->bookmark_count - 1) % (int)app->bookmark_count;
            } else {
                app->ftp_ctrl_cursor = (app->ftp_ctrl_cursor + 2) % 3;
            }
        } else if (act == ACT_DOWN) {
            if (app->ftp_panel_focus == 0 && app->bookmark_count > 0) {
                app->bookmark_cursor = (app->bookmark_cursor + 1) % (int)app->bookmark_count;
            } else {
                app->ftp_ctrl_cursor = (app->ftp_ctrl_cursor + 1) % 3;
            }
        } else if (act == ACT_CONFIRM) {
            if (app->ftp_panel_focus == 0 && app->bookmark_cursor < (int)app->bookmark_count) {
                if (app->bookmark_ok[app->bookmark_cursor]) {
                    PaneState *p = &app->panes[app->active_pane];
                    snprintf(p->cwd, sizeof(p->cwd), "%s", app->bookmarks[app->bookmark_cursor].path);
                    app_refresh_pane(app, app->active_pane, false);
                    app->modal = MODAL_NONE;
                    app_set_status(app, false, now_ms, "Opened %s", p->cwd);
                } else {
                    app_set_status(app, true, now_ms, "Location not available: %s",
                                   app->bookmarks[app->bookmark_cursor].path);
                }
            } else {
                if (app->ftp_ctrl_cursor == 0) {
                    toggle_ftp_server(app, now_ms);
                } else if (app->ftp_ctrl_cursor == 1 && app->ftp) {
                    ftp_server_stop(app->ftp);
                    char err[256] = {0};
                    if (ftp_server_start(app->ftp, err, sizeof(err))) {
                        poll_ftp_state(app, now_ms, true);
                        app_set_status(app, false, now_ms, "FTP restarted on port %u", app->ftp_stats.port);
                    } else {
                        app_set_status(app, true, now_ms, "FTP restart failed: %s", err);
                    }
                } else {
                    app_refresh_bookmarks(app);
                    poll_ftp_state(app, now_ms, true);
                }
            }
        } else if (act == ACT_BACK || act == ACT_OPTIONS) {
            app->modal = MODAL_NONE;
        }
        break;

    case MODAL_CONFIRM:
        if (act == ACT_LEFT || act == ACT_RIGHT || act == ACT_SWITCH_PANE) {
            app->confirm_cursor = 1 - app->confirm_cursor;
        } else if (act == ACT_BACK) {
            app->modal = MODAL_NONE;
        } else if (act == ACT_CONFIRM) {
            if (app->confirm_cursor == 0) {
                app->modal = MODAL_NONE;
                if (app->confirm_kind == CONFIRM_DELETE) {
                    execute_delete(app, now_ms);
                } else if (app->confirm_kind == CONFIRM_EXIT) {
                    app->running = false;
                }
            } else {
                app->modal = MODAL_NONE;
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
        } else if (act == ACT_SWITCH_PANE) {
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
        if (act == ACT_BACK) {
            app->modal = MODAL_NONE;
        } else if (act == ACT_MARK) {
            app->viewer.hex_mode = !app->viewer.hex_mode;
            app->viewer.scroll_line = 0;
            viewer_recalc_lines(&app->viewer);
        } else if (act == ACT_UP) {
            if (app->viewer.scroll_line > 0) app->viewer.scroll_line--;
        } else if (act == ACT_DOWN) {
            if (app->viewer.scroll_line + 1 < app->viewer.total_lines) app->viewer.scroll_line++;
        } else if (act == ACT_PAGE_UP) {
            if (app->viewer.scroll_line > 20) app->viewer.scroll_line -= 20;
            else app->viewer.scroll_line = 0;
        } else if (act == ACT_PAGE_DOWN) {
            app->viewer.scroll_line += 20;
            if (app->viewer.scroll_line + 1 >= app->viewer.total_lines && app->viewer.total_lines > 0) {
                app->viewer.scroll_line = app->viewer.total_lines - 1;
            }
        }
        break;
    }
}

void app_setup_screenshot_scene(AppState *app, const char *scene, uint32_t now_ms) {
    if (!scene || strcmp(scene, "main") == 0) {
        app->modal = MODAL_NONE;
        // Mark one item if available so multi-select styling is visible
        if (app->panes[0].list.count > 2 && !app->panes[0].list.items[2].is_parent) {
            app->panes[0].list.items[2].selected = true;
            app->panes[0].cursor = 1;
        }
        app_set_status(app, false, now_ms, "Ready - Dual-pane browser active");
    } else if (strcmp(scene, "menu") == 0) {
        app->modal = MODAL_MENU;
        app->menu_cursor = 0;
    } else if (strcmp(scene, "ftp") == 0) {
        app_refresh_bookmarks(app);
        poll_ftp_state(app, now_ms, true);
        app->modal = MODAL_FTP_PLACES;
        app->ftp_panel_focus = 1;
        app->ftp_ctrl_cursor = 0;
    } else if (strcmp(scene, "osk") == 0) {
        open_osk_mkdir(app);
        app->osk.row = 1;
        app->osk.col = 3;
    } else if (strcmp(scene, "viewer") == 0) {
        if (!app->viewer.buf) {
            app->viewer.buf = malloc(VIEWER_MAX_BYTES);
        }
        const char *sample =
            "PS5Filer v0.1 - Built-in Text & Hex File Viewer\n"
            "===============================================\n"
            "\n"
            "Storage targets on jailbroken PS5:\n"
            "  /data/homebrew/PS5Filer/eboot.elf\n"
            "  /mnt/usb0/\n"
            "  /mnt/ext0/\n"
            "\n"
            "Controls:\n"
            "  Up/Down   Scroll line by line\n"
            "  L2/R2     Scroll page\n"
            "  Square    Toggle Text / Hex+ASCII view\n"
            "  Circle    Close viewer\n"
            "\n"
            "FTP Server:\n"
            "  Supports PASV, PORT, LIST, MLSD, RETR, STOR, APPE,\n"
            "  REST, SIZE, DELE, MKD, RMD, RNFR/RNTO, SITE CHMOD.\n";
        size_t slen = strlen(sample);
        memcpy(app->viewer.buf, sample, slen);
        snprintf(app->viewer.title, sizeof(app->viewer.title), "README_PREVIEW.txt");
        snprintf(app->viewer.full_path, sizeof(app->viewer.full_path), "/data/homebrew/PS5Filer/README_PREVIEW.txt");
        app->viewer.len = slen;
        app->viewer.total_size = slen;
        app->viewer.hex_mode = false;
        app->viewer.is_binary = false;
        app->viewer.scroll_line = 0;
        viewer_recalc_lines(&app->viewer);
        app->modal = MODAL_VIEWER;
    }
}
