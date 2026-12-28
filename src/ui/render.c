#if !defined(__PROSPERO__) && !defined(__FreeBSD__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "app.h"
#include "font.h"
#include "theme.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static const char *const kMenuLabels[MENU_COUNT] = {
    "Copy to Other Pane",
    "Move to Other Pane",
    "Delete Selected",
    "Rename Item",
    "New Folder",
    "Extract Archive",
    "Send .torrent to TorBox",
    "File Properties & SHA-256",
    "Filter Current Pane",
    "View File (Image/Text/Hex)",
    "TorBox Cloud Library",
    "Transfers & Job Queue",
    "Settings & Theme",
    "FTP Server & Quick-Jump",
    "Toggle Hidden Files",
    "Cycle Sort Order",
    "Refresh Both Panes",
    "Exit PS5Filer",
};

static void set_color(SDL_Renderer *r, SDL_Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

static void fill_rect(SDL_Renderer *r, int x, int y, int w, int h, SDL_Color c) {
    set_color(r, c);
    SDL_Rect rc = {x, y, w, h};
    SDL_RenderFillRect(r, &rc);
}

static void draw_rect(SDL_Renderer *r, int x, int y, int w, int h, SDL_Color c) {
    set_color(r, c);
    SDL_Rect rc = {x, y, w, h};
    SDL_RenderDrawRect(r, &rc);
}

static void draw_border_thick(SDL_Renderer *r, int x, int y, int w, int h, int t, SDL_Color c) {
    for (int i = 0; i < t; i++) draw_rect(r, x + i, y + i, w - 2 * i, h - 2 * i, c);
}

static void fill_rounded(SDL_Renderer *r, int x, int y, int w, int h, int rad, SDL_Color c) {
    if (rad <= 0 || w < rad * 2 || h < rad * 2) {
        fill_rect(r, x, y, w, h, c);
        return;
    }
    set_color(r, c);
    SDL_Rect mid = {x + rad, y, w - 2 * rad, h};
    SDL_RenderFillRect(r, &mid);
    SDL_Rect left = {x, y + rad, rad, h - 2 * rad};
    SDL_RenderFillRect(r, &left);
    SDL_Rect right = {x + w - rad, y + rad, rad, h - 2 * rad};
    SDL_RenderFillRect(r, &right);
    for (int dy = 0; dy < rad; dy++) {
        int span = 0;
        while (span < rad && (rad - span) * (rad - span) + (rad - dy) * (rad - dy) > rad * rad) span++;
        int rx = rad - span;
        SDL_RenderDrawLine(r, x + rad - rx, y + dy, x + rad, y + dy);
        SDL_RenderDrawLine(r, x + w - rad - 1, y + dy, x + w - rad - 1 + rx, y + dy);
        SDL_RenderDrawLine(r, x + rad - rx, y + h - 1 - dy, x + rad, y + h - 1 - dy);
        SDL_RenderDrawLine(r, x + w - rad - 1, y + h - 1 - dy, x + w - rad - 1 + rx, y + h - 1 - dy);
    }
}

static void draw_circle_filled(SDL_Renderer *r, int cx, int cy, int rad, SDL_Color c) {
    set_color(r, c);
    for (int dy = -rad; dy <= rad; dy++) {
        int dx = 0;
        while ((dx + 1) * (dx + 1) + dy * dy <= rad * rad) dx++;
        SDL_RenderDrawLine(r, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

static bool has_ext_ci(const char *name, const char *ext) {
    size_t nl = strlen(name);
    size_t el = strlen(ext);
    return nl >= el && strcasecmp(name + nl - el, ext) == 0;
}

static void entry_badge(const FsEntry *e, const UiTheme *t, const char **tag, SDL_Color *col) {
    if (e->is_parent) {
        *tag = "UP";
        *col = (SDL_Color){72, 86, 120, 255};
    } else if (e->is_symlink) {
        *tag = "LNK";
        *col = (SDL_Color){132, 84, 188, 255};
    } else if (e->is_dir) {
        *tag = "DIR";
        *col = t->accent;
    } else if (has_ext_ci(e->name, ".elf") || has_ext_ci(e->name, ".bin") || has_ext_ci(e->name, ".self")) {
        *tag = has_ext_ci(e->name, ".elf") ? "ELF" : "BIN";
        *col = (SDL_Color){196, 108, 42, 255};
    } else if (has_ext_ci(e->name, ".pkg")) {
        *tag = "PKG";
        *col = (SDL_Color){42, 146, 106, 255};
    } else if (has_ext_ci(e->name, ".zip") || has_ext_ci(e->name, ".7z") ||
               has_ext_ci(e->name, ".rar") || has_ext_ci(e->name, ".tar") ||
               has_ext_ci(e->name, ".gz") || has_ext_ci(e->name, ".zst")) {
        *tag = "ARC";
        *col = (SDL_Color){158, 92, 178, 255};
    } else if (has_ext_ci(e->name, ".png") || has_ext_ci(e->name, ".jpg") || has_ext_ci(e->name, ".jpeg")) {
        *tag = "IMG";
        *col = (SDL_Color){36, 150, 168, 255};
    } else if (has_ext_ci(e->name, ".torrent")) {
        *tag = "TOR";
        *col = (SDL_Color){56, 168, 86, 255};
    } else if (has_ext_ci(e->name, ".txt") || has_ext_ci(e->name, ".md") ||
               has_ext_ci(e->name, ".json") || has_ext_ci(e->name, ".js") ||
               has_ext_ci(e->name, ".c") || has_ext_ci(e->name, ".h") ||
               has_ext_ci(e->name, ".py") || has_ext_ci(e->name, ".sh")) {
        *tag = "TXT";
        *col = (SDL_Color){74, 118, 156, 255};
    } else {
        *tag = "FILE";
        *col = (SDL_Color){56, 72, 98, 255};
    }
}

static int draw_key_badge(SDL_Renderer *r, int x, int y, const char *glyph, SDL_Color pill, const char *label, const UiTheme *t) {
    int gw = ui_font_measure(FONT_UI_18, glyph);
    int bw = gw + 18;
    if (bw < 30) bw = 30;
    fill_rounded(r, x, y + 3, bw, 28, 7, pill);
    int gx = x + (bw - gw) / 2;
    SDL_Color white = {255, 255, 255, 255};
    if (strcmp(glyph, "[]") == 0) {
        draw_border_thick(r, x + 8, y + 10, 14, 14, 2, white);
    } else if (strcmp(glyph, "/\\") == 0) {
        int cx = x + bw / 2;
        set_color(r, white);
        for (int th = 0; th < 2; th++) {
            SDL_RenderDrawLine(r, cx, y + 9 + th, cx - 8 + th, y + 23);
            SDL_RenderDrawLine(r, cx, y + 9 + th, cx + 8 - th, y + 23);
            SDL_RenderDrawLine(r, cx - 8, y + 23 - th, cx + 8, y + 23 - th);
        }
    } else {
        ui_font_draw(r, FONT_UI_18, gx, y + 6, glyph, white);
    }
    ui_font_draw(r, FONT_UI_18, x + bw + 8, y + 6, label, t->text_dim);
    return bw + 8 + ui_font_measure(FONT_UI_18, label) + 22;
}

static void draw_header(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw) {
    fill_rect(r, ox, oy, iw, 82, t->header);
    fill_rect(r, ox, oy + 80, iw, 2, t->border);

    fill_rounded(r, ox + 16, oy + 15, 50, 50, 12, t->accent);
    fill_rect(r, ox + 26, oy + 27, 20, 8, (SDL_Color){230, 242, 255, 255});
    fill_rect(r, ox + 26, oy + 33, 30, 19, (SDL_Color){230, 242, 255, 255});
    fill_rect(r, ox + 32, oy + 40, 18, 3, t->accent);
    fill_rect(r, ox + 32, oy + 46, 18, 3, t->accent);

    ui_font_draw(r, FONT_UI_32, ox + 80, oy + 15, "PS5Filer", t->text);
    char sub[96];
    snprintf(sub, sizeof(sub), "%s  |  v0.2.0", app->system_label);
    ui_font_draw(r, FONT_UI_18, ox + 82, oy + 49, sub, t->text_dim);

    // Status pills on right: TorBox / Jobs / FTP
    int rx = ox + iw - 16;

    char ftp_text[128];
    SDL_Color dot_col, pill_bg, pill_border;
    if (app->ftp_stats.running) {
        snprintf(ftp_text, sizeof(ftp_text), "FTP %s:%u (%d)",
                 app->ftp_stats.bind_ip, app->ftp_stats.port, app->ftp_stats.active_clients);
        dot_col = t->green;
        pill_bg = (SDL_Color){16, 40, 34, 255};
        pill_border = (SDL_Color){42, 130, 90, 255};
    } else {
        snprintf(ftp_text, sizeof(ftp_text), "FTP OFF");
        dot_col = t->amber;
        pill_bg = (SDL_Color){42, 34, 20, 255};
        pill_border = (SDL_Color){126, 94, 42, 255};
    }
    int fw = ui_font_measure(FONT_MONO_17, ftp_text) + 50;
    rx -= fw;
    fill_rounded(r, rx, oy + 20, fw, 42, 10, pill_border);
    fill_rounded(r, rx + 2, oy + 22, fw - 4, 38, 8, pill_bg);
    draw_circle_filled(r, rx + 20, oy + 41, 6, dot_col);
    ui_font_draw(r, FONT_MONO_17, rx + 34, oy + 32, ftp_text, t->text);
    rx -= 12;

    if (app->api) {
        char api_text[48];
        snprintf(api_text, sizeof(api_text), "API :%u", control_api_get_port(app->api));
        int aw = ui_font_measure(FONT_MONO_17, api_text) + 28;
        rx -= aw;
        fill_rounded(r, rx, oy + 20, aw, 42, 10, t->btn_bg);
        ui_font_draw(r, FONT_MONO_17, rx + 14, oy + 32, api_text, t->cyan);
        rx -= 12;
    }

    if (app->config.torbox_api_key[0]) {
        const char *tb_txt = "TorBox";
        int tbw = ui_font_measure(FONT_UI_18, tb_txt) + 40;
        rx -= tbw;
        fill_rounded(r, rx, oy + 20, tbw, 42, 10, (SDL_Color){22, 52, 40, 255});
        draw_circle_filled(r, rx + 16, oy + 41, 5, t->green);
        ui_font_draw(r, FONT_UI_18, rx + 28, oy + 31, tb_txt, t->text);
        rx -= 12;
    }

    if (app->jobs_active > 0 || app->jobs_queued > 0) {
        char jtxt[64];
        snprintf(jtxt, sizeof(jtxt), "Jobs: %d active, %d queued", app->jobs_active, app->jobs_queued);
        int jw = ui_font_measure(FONT_UI_18, jtxt) + 28;
        rx -= jw;
        fill_rounded(r, rx, oy + 20, jw, 42, 10, t->btn_active);
        ui_font_draw(r, FONT_UI_18, rx + 14, oy + 31, jtxt, t->text);
    }
}

static void draw_pane(SDL_Renderer *r, const AppState *app, const UiTheme *t, int idx, int x, int y, int w, int h) {
    const PaneState *p = &app->panes[idx];
    bool active = (idx == app->active_pane && app->modal == MODAL_NONE);

    fill_rect(r, x, y, w, h, t->panel);
    fill_rect(r, x, y, w, 90, t->panel_hdr);

    char badge[8];
    snprintf(badge, sizeof(badge), "%s", idx == 0 ? "L" : "R");
    fill_rounded(r, x + 14, y + 14, 30, 30, 7, idx == app->active_pane ? t->accent : t->btn_bg);
    int bdw = ui_font_measure(FONT_UI_18, badge);
    ui_font_draw(r, FONT_UI_18, x + 14 + (30 - bdw) / 2, y + 18, badge, t->text);

    char sort_pill[32];
    snprintf(sort_pill, sizeof(sort_pill), "Sort: %s", fs_sort_mode_label(app->sort_mode));
    int sw = ui_font_measure(FONT_UI_18, sort_pill) + 20;
    fill_rounded(r, x + w - 14 - sw, y + 14, sw, 30, 7, t->btn_bg);
    ui_font_draw(r, FONT_UI_18, x + w - 14 - sw + 10, y + 18, sort_pill, t->text_dim);

    int path_max = w - 82 - sw;
    if (p->filter[0]) {
        char fpill[80];
        snprintf(fpill, sizeof(fpill), "Filter: %.20s", p->filter);
        int fpw = ui_font_measure(FONT_UI_18, fpill) + 18;
        fill_rounded(r, x + w - 22 - sw - fpw, y + 14, fpw, 30, 7, t->row_sel);
        ui_font_draw(r, FONT_UI_18, x + w - 22 - sw - fpw + 9, y + 18, fpill, t->cyan);
        path_max -= (fpw + 8);
    }

    ui_font_draw_path_clipped(r, FONT_UI_22, x + 56, y + 16, path_max, p->cwd,
                              idx == app->active_pane ? t->text : t->text_dim);

    size_t sel_count = 0;
    for (size_t i = 0; i < p->list.count; i++) {
        if (!p->list.items[i].is_parent && p->list.items[i].selected) sel_count++;
    }
    char meta[160];
    if (p->disk.valid && p->disk.total_bytes > 0) {
        char free_s[32], total_s[32];
        fs_format_size(p->disk.avail_bytes, free_s, sizeof(free_s));
        fs_format_size(p->disk.total_bytes, total_s, sizeof(total_s));
        if (sel_count > 0)
            snprintf(meta, sizeof(meta), "%zu items (%zu sel)  Free: %s / %s", p->list.count, sel_count, free_s, total_s);
        else
            snprintf(meta, sizeof(meta), "%zu items  Free: %s / %s", p->list.count, free_s, total_s);
        double used = 1.0 - ((double)p->disk.avail_bytes / (double)p->disk.total_bytes);
        if (used < 0.0) used = 0.0;
        if (used > 1.0) used = 1.0;
        int bar_w = 190, bx = x + w - 14 - bar_w, by = y + 60;
        fill_rounded(r, bx, by, bar_w, 12, 5, t->btn_bg);
        SDL_Color bcol = used > 0.90 ? t->red : (used > 0.75 ? t->amber : t->accent);
        int fbw = (int)(used * (double)bar_w);
        if (fbw > 4) fill_rounded(r, bx, by, fbw, 12, 5, bcol);
    } else {
        snprintf(meta, sizeof(meta), "%zu items", p->list.count);
    }
    ui_font_draw_clipped(r, FONT_UI_18, x + 16, y + 55, w - 226, meta, t->text_dim);

    int col_y = y + 90;
    fill_rect(r, x, col_y, w, 34, t->header);
    fill_rect(r, x, col_y + 33, w, 1, t->border);
    int name_x = x + 88;
    int size_col_x = x + w - 250;
    int date_col_x = x + w - 140;
    ui_font_draw(r, FONT_UI_18, name_x, col_y + 7, "Name", t->text_dim);
    ui_font_draw(r, FONT_UI_18, size_col_x, col_y + 7, "Size", t->text_dim);
    ui_font_draw(r, FONT_UI_18, date_col_x, col_y + 7, "Modified", t->text_dim);

    int list_y = col_y + 34;
    int row_h = (h - 124) / VISIBLE_ROWS;
    if (row_h < 36) row_h = 36;

    if (p->last_error[0]) {
        ui_font_draw_clipped(r, FONT_UI_22, x + 24, list_y + 24, w - 48, p->last_error, t->red);
    } else if (p->list.count == 0) {
        ui_font_draw(r, FONT_UI_22, x + 24, list_y + 24,
                     p->filter[0] ? "(No matching items)" : "(Empty directory)", t->text_dim);
    } else {
        for (size_t r_idx = 0; r_idx < VISIBLE_ROWS; r_idx++) {
            size_t item_idx = p->scroll + r_idx;
            if (item_idx >= p->list.count) break;
            const FsEntry *e = &p->list.items[item_idx];
            int ry = list_y + (int)r_idx * row_h;
            bool is_cur = (item_idx == p->cursor);

            SDL_Color row_bg = t->panel;
            if (is_cur && e->selected && idx == app->active_pane) row_bg = t->row_sel_cur;
            else if (is_cur && idx == app->active_pane) row_bg = t->row_cursor;
            else if (e->selected) row_bg = t->row_sel;
            else if (is_cur) row_bg = t->row_cursor_inactive;
            else if (r_idx % 2 == 1) row_bg = t->row_alt;
            fill_rect(r, x + 2, ry, w - 12, row_h, row_bg);

            if (e->selected) {
                fill_rounded(r, x + 10, ry + (row_h - 20) / 2, 20, 20, 4, t->cyan);
                SDL_Color chk = {8, 22, 32, 255};
                set_color(r, chk);
                int cy = ry + row_h / 2;
                SDL_RenderDrawLine(r, x + 14, cy, x + 18, cy + 4);
                SDL_RenderDrawLine(r, x + 14, cy + 1, x + 18, cy + 5);
                SDL_RenderDrawLine(r, x + 18, cy + 4, x + 26, cy - 5);
                SDL_RenderDrawLine(r, x + 18, cy + 5, x + 26, cy - 4);
            }

            const char *tag = NULL;
            SDL_Color tag_col;
            entry_badge(e, t, &tag, &tag_col);
            int ty = ry + (row_h - 24) / 2;
            fill_rounded(r, x + 36, ty, 44, 24, 5, tag_col);
            int tw = ui_font_measure(FONT_MONO_17, tag);
            ui_font_draw(r, FONT_MONO_17, x + 36 + (44 - tw) / 2, ty + 3, tag, (SDL_Color){246, 250, 255, 255});

            ui_font_draw_clipped(r, FONT_UI_22, name_x, ry + (row_h - 24) / 2,
                                 size_col_x - name_x - 14, e->name, t->text);

            if (!e->is_dir) {
                char sz_buf[32];
                fs_format_size(e->size, sz_buf, sizeof(sz_buf));
                ui_font_draw(r, FONT_MONO_17, size_col_x, ry + (row_h - 18) / 2, sz_buf,
                             is_cur && idx == app->active_pane ? t->text : t->text_dim);
            } else {
                ui_font_draw(r, FONT_MONO_17, size_col_x, ry + (row_h - 18) / 2, "<DIR>",
                             is_cur && idx == app->active_pane ? t->text : t->text_dim);
            }
            if (!e->is_parent && e->mtime > 0) {
                struct tm tmv;
                localtime_r(&e->mtime, &tmv);
                char dbuf[32];
                strftime(dbuf, sizeof(dbuf), "%Y-%m-%d", &tmv);
                ui_font_draw(r, FONT_MONO_17, date_col_x, ry + (row_h - 18) / 2, dbuf,
                             is_cur && idx == app->active_pane ? t->text : t->text_dim);
            }
        }
        if (p->list.count > VISIBLE_ROWS) {
            int track_h = VISIBLE_ROWS * row_h;
            int tx = x + w - 9;
            fill_rect(r, tx, list_y + 2, 5, track_h - 4, t->btn_bg);
            int thumb_h = (int)(((double)VISIBLE_ROWS / (double)p->list.count) * track_h);
            if (thumb_h < 28) thumb_h = 28;
            int max_scroll = (int)(p->list.count - VISIBLE_ROWS);
            int thumb_y = list_y + 2 + (int)(((double)p->scroll / (double)max_scroll) * (track_h - 4 - thumb_h));
            fill_rounded(r, tx, thumb_y, 5, thumb_h, 2, t->accent);
        }
    }

    draw_border_thick(r, x, y, w, h, active ? 3 : 1, active ? t->border_active : t->border);
}

static void draw_footer(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    int fy = oy + ih - 90;
    fill_rect(r, ox, fy, iw, 90, t->header);
    fill_rect(r, ox, fy, iw, 2, t->border);

    // Upper bar: active job HUD OR toast message
    const JobInfo *active_job = NULL;
    for (size_t i = 0; i < app->job_count; i++) {
        if (app->job_items[i].state == JOB_RUNNING) {
            active_job = &app->job_items[i];
            break;
        }
    }
    if (active_job) {
        char sp[32] = {0}, eta[32] = {0}, line[256];
        fs_format_size((uint64_t)active_job->speed_bps, sp, sizeof(sp));
        if (active_job->eta_sec >= 0) snprintf(eta, sizeof(eta), "ETA %ds", active_job->eta_sec);
        else snprintf(eta, sizeof(eta), "Working...");
        double pct = active_job->bytes_total > 0 ? (double)active_job->bytes_done / (double)active_job->bytes_total : 0.0;
        if (pct > 1.0) pct = 1.0;
        snprintf(line, sizeof(line), "[%s] %s  (%.0f%%  %s/s  %s)",
                 job_type_label(active_job->type), active_job->label, pct * 100.0, sp, eta);
        ui_font_draw_clipped(r, FONT_UI_22, ox + 20, fy + 10, iw - 380, line, t->cyan);
        int bx = ox + iw - 340, by = fy + 15, bw = 316, bh = 16;
        fill_rounded(r, bx, by, bw, bh, 6, t->btn_bg);
        int fw = (int)(pct * bw);
        if (fw > 4) fill_rounded(r, bx, by, fw, bh, 6, t->accent);
    } else if (app->status_msg[0]) {
        draw_circle_filled(r, ox + 24, fy + 22, 6, app->status_is_error ? t->red : t->green);
        ui_font_draw_clipped(r, FONT_UI_22, ox + 40, fy + 10, iw - 64,
                             app->status_msg, app->status_is_error ? t->red : t->text);
    } else {
        ui_font_draw(r, FONT_UI_18, ox + 20, fy + 12,
                     "Ready  |  FTP & TorBox changes auto-refresh both panes", t->text_dim);
    }

    int lx = ox + 16, ly = fy + 48;
    lx += draw_key_badge(r, lx, ly, "X", (SDL_Color){42, 118, 214, 255}, "Open", t);
    lx += draw_key_badge(r, lx, ly, "O", (SDL_Color){210, 72, 86, 255}, "Up / Back", t);
    lx += draw_key_badge(r, lx, ly, "[]", (SDL_Color){168, 86, 178, 255}, "Select", t);
    lx += draw_key_badge(r, lx, ly, "/\\", (SDL_Color){44, 158, 126, 255}, "Actions & TorBox", t);
    lx += draw_key_badge(r, lx, ly, "L1/R1", t->btn_bg, "Switch Pane", t);
    lx += draw_key_badge(r, lx, ly, "L2/R2", t->btn_bg, "Page", t);
    lx += draw_key_badge(r, lx, ly, "OPT", t->btn_bg, "FTP & Places", t);
    (void)lx;
}

static void draw_backdrop(SDL_Renderer *r) {
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    fill_rect(r, 0, 0, LOGICAL_W, LOGICAL_H, (SDL_Color){4, 8, 16, 195});
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
}

static void draw_menu_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t) {
    draw_backdrop(r);
    int vis = 13;
    int mw = 580, mh = 80 + vis * 46 + 34;
    int mx = (LOGICAL_W - mw) / 2, my = (LOGICAL_H - mh) / 2;
    fill_rounded(r, mx, my, mw, mh, 16, t->modal_bg);
    draw_border_thick(r, mx, my, mw, mh, 2, t->border_active);
    ui_font_draw(r, FONT_UI_26, mx + 28, my + 22, "Actions", t->text);
    char cnt[32];
    snprintf(cnt, sizeof(cnt), "%d / %d", app->menu_cursor + 1, MENU_COUNT);
    int cw = ui_font_measure(FONT_MONO_17, cnt);
    ui_font_draw(r, FONT_MONO_17, mx + mw - 28 - cw, my + 28, cnt, t->text_dim);
    fill_rect(r, mx + 24, my + 60, mw - 48, 2, t->border);

    for (int i = 0; i < vis; i++) {
        int idx = app->menu_scroll + i;
        if (idx >= MENU_COUNT) break;
        int ry = my + 74 + i * 46;
        bool cur = (idx == app->menu_cursor);
        if (cur) fill_rounded(r, mx + 20, ry, mw - 40, 40, 8, t->btn_active);
        SDL_Color tc = (idx == MENU_EXIT) ? (cur ? t->text : t->red) : (cur ? t->text : t->text_dim);
        if (idx == MENU_DELETE && !cur) tc = t->amber;
        if (idx == MENU_TORBOX && !cur) tc = t->green;
        ui_font_draw(r, FONT_UI_22, mx + 38, ry + 8, kMenuLabels[idx], tc);
    }
}

static void draw_ftp_places_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t) {
    draw_backdrop(r);
    int mw = 1480, mh = 780;
    int mx = (LOGICAL_W - mw) / 2, my = (LOGICAL_H - mh) / 2;
    fill_rounded(r, mx, my, mw, mh, 16, t->modal_bg);
    draw_border_thick(r, mx, my, mw, mh, 2, t->border_active);

    ui_font_draw(r, FONT_UI_26, mx + 32, my + 24, "Storage Quick-Jump & FTP Server", t->text);
    const char *hint = "[L1/R1] Column   [Square] Toggle FTP   [O] Close";
    ui_font_draw(r, FONT_UI_18, mx + mw - 32 - ui_font_measure(FONT_UI_18, hint), my + 30, hint, t->text_dim);
    fill_rect(r, mx + 28, my + 68, mw - 56, 2, t->border);

    int lx = mx + 32, ly = my + 88, lw = 560, lh = mh - 122;
    fill_rounded(r, lx, ly, lw, lh, 12, t->panel);
    draw_border_thick(r, lx, ly, lw, lh, app->ftp_panel_focus == 0 ? 2 : 1,
                      app->ftp_panel_focus == 0 ? t->border_active : t->border);
    ui_font_draw(r, FONT_UI_22, lx + 20, ly + 16, "Locations", t->accent);

    for (size_t i = 0; i < app->bookmark_count; i++) {
        int ry = ly + 56 + (int)i * 64;
        bool cur = (app->ftp_panel_focus == 0 && (int)i == app->bookmark_cursor);
        fill_rounded(r, lx + 14, ry, lw - 28, 56, 8, cur ? t->btn_active : t->row_alt);
        ui_font_draw(r, FONT_UI_22, lx + 28, ry + 7, app->bookmarks[i].label,
                     app->bookmark_ok[i] ? t->text : t->text_dim);
        ui_font_draw_clipped(r, FONT_MONO_17, lx + 28, ry + 32, lw - 210, app->bookmarks[i].path, t->text_dim);
        if (app->bookmark_ok[i] && app->bookmark_disks[i].valid) {
            char fs_buf[32], lbl[48];
            fs_format_size(app->bookmark_disks[i].avail_bytes, fs_buf, sizeof(fs_buf));
            snprintf(lbl, sizeof(lbl), "%s free", fs_buf);
            ui_font_draw(r, FONT_MONO_17, lx + lw - 28 - ui_font_measure(FONT_MONO_17, lbl), ry + 20, lbl, t->green);
        } else {
            const char *na = "unmounted";
            ui_font_draw(r, FONT_MONO_17, lx + lw - 28 - ui_font_measure(FONT_MONO_17, na), ry + 20, na, t->text_dim);
        }
    }

    int rx = lx + lw + 28, rw = mw - 64 - lw - 28;
    fill_rounded(r, rx, ly, rw, lh, 12, t->panel);
    draw_border_thick(r, rx, ly, rw, lh, app->ftp_panel_focus == 1 ? 2 : 1,
                      app->ftp_panel_focus == 1 ? t->border_active : t->border);
    ui_font_draw(r, FONT_UI_22, rx + 24, ly + 16, "FTP Server", t->accent);

    fill_rounded(r, rx + 20, ly + 56, rw - 40, 128, 10, t->header);
    draw_circle_filled(r, rx + 46, ly + 88, 9, app->ftp_stats.running ? t->green : t->amber);
    char hdr[128];
    if (app->ftp_stats.running)
        snprintf(hdr, sizeof(hdr), "RUNNING  -  ftp://%s:%u", app->ftp_stats.bind_ip, app->ftp_stats.port);
    else
        snprintf(hdr, sizeof(hdr), "STOPPED  -  Port %u configured", app->ftp_stats.port);
    ui_font_draw_clipped(r, FONT_UI_26, rx + 68, ly + 73, rw - 110, hdr, t->text);

    char tx_s[32], rx_s[32], stats[160];
    fs_format_size(app->ftp_stats.bytes_sent, tx_s, sizeof(tx_s));
    fs_format_size(app->ftp_stats.bytes_received, rx_s, sizeof(rx_s));
    snprintf(stats, sizeof(stats), "Active: %d    Total: %llu    TX: %s    RX: %s",
             app->ftp_stats.active_clients, (unsigned long long)app->ftp_stats.total_connections, tx_s, rx_s);
    ui_font_draw_clipped(r, FONT_MONO_17, rx + 36, ly + 122, rw - 80, stats, t->text_dim);
    ui_font_draw(r, FONT_UI_18, rx + 36, ly + 150,
                 "Login: anonymous (any user/pass)  |  PASV / PORT / MLSD / REST", t->text_dim);

    const char *btns[3] = {app->ftp_stats.running ? "Stop FTP Server" : "Start FTP Server", "Restart FTP Server", "Refresh Status"};
    int bw = (rw - 40 - 24) / 3;
    for (int i = 0; i < 3; i++) {
        int bx = rx + 20 + i * (bw + 12), by = ly + 202;
        bool cur = (app->ftp_panel_focus == 1 && app->ftp_ctrl_cursor == i);
        fill_rounded(r, bx, by, bw, 48, 8, cur ? t->btn_active : t->btn_bg);
        ui_font_draw(r, FONT_UI_22, bx + (bw - ui_font_measure(FONT_UI_22, btns[i])) / 2, by + 11, btns[i], t->text);
    }

    int log_y = ly + 272, log_h = lh - 294;
    fill_rounded(r, rx + 20, log_y, rw - 40, log_h, 10, t->bg);
    draw_rect(r, rx + 20, log_y, rw - 40, log_h, t->border);
    ui_font_draw(r, FONT_UI_18, rx + 34, log_y + 12, "Activity Log", t->text_dim);
    fill_rect(r, rx + 28, log_y + 38, rw - 56, 1, t->border);

    int max_lines = (log_h - 52) / 24;
    if (app->ftp_log_count == 0) {
        ui_font_draw(r, FONT_MONO_17, rx + 34, log_y + 52, "No FTP events yet.", t->text_dim);
    } else {
        size_t start = app->ftp_log_count > (size_t)max_lines ? app->ftp_log_count - (size_t)max_lines : 0;
        for (size_t i = start; i < app->ftp_log_count; i++) {
            char line[256];
            snprintf(line, sizeof(line), "[%s] %s", app->ftp_logs[i].timestamp, app->ftp_logs[i].message);
            ui_font_draw_clipped(r, FONT_MONO_17, rx + 34, log_y + 48 + (int)(i - start) * 24, rw - 72, line, t->text);
        }
    }
}

static void draw_confirm_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t) {
    draw_backdrop(r);
    int mw = 700, mh = 270;
    int mx = (LOGICAL_W - mw) / 2, my = (LOGICAL_H - mh) / 2;
    fill_rounded(r, mx, my, mw, mh, 16, t->modal_bg);
    draw_border_thick(r, mx, my, mw, mh, 2, t->amber);
    ui_font_draw(r, FONT_UI_26, mx + 32, my + 28, app->confirm_title, t->amber);
    ui_font_draw_clipped(r, FONT_UI_22, mx + 32, my + 90, mw - 64, app->confirm_body, t->text);
    const char *btns[2] = {"Confirm", "Cancel"};
    for (int i = 0; i < 2; i++) {
        int bx = mx + 32 + i * 332, by = my + 186;
        bool cur = (app->confirm_cursor == i);
        fill_rounded(r, bx, by, 304, 52, 8, cur ? (i == 0 ? t->red : t->btn_active) : t->btn_bg);
        ui_font_draw(r, FONT_UI_22, bx + (304 - ui_font_measure(FONT_UI_22, btns[i])) / 2, by + 13, btns[i], t->text);
    }
}

static void draw_osk_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t) {
    draw_backdrop(r);
    int mw = 1120, mh = 540;
    int mx = (LOGICAL_W - mw) / 2, my = (LOGICAL_H - mh) / 2;
    fill_rounded(r, mx, my, mw, mh, 16, t->modal_bg);
    draw_border_thick(r, mx, my, mw, mh, 2, t->border_active);
    ui_font_draw(r, FONT_UI_26, mx + 32, my + 22, app->osk.title, t->text);
    const char *hint = "[L1] Shift   [Square] Backspace   [OPT] Done";
    ui_font_draw(r, FONT_UI_18, mx + mw - 32 - ui_font_measure(FONT_UI_18, hint), my + 28, hint, t->text_dim);

    fill_rounded(r, mx + 32, my + 68, mw - 64, 58, 10, t->bg);
    draw_border_thick(r, mx + 32, my + 68, mw - 64, 58, 2, t->accent);
    char shown[300];
    if (app->osk.purpose == OSK_TORBOX_KEY && app->osk.text[0]) {
        size_t l = strlen(app->osk.text);
        if (l > 4) snprintf(shown, sizeof(shown), "************%s_", app->osk.text + l - 4);
        else snprintf(shown, sizeof(shown), "%s_", app->osk.text);
    } else {
        snprintf(shown, sizeof(shown), "%s_", app->osk.text);
    }
    ui_font_draw_clipped(r, FONT_MONO_20, mx + 52, my + 86, mw - 104, shown, t->text);

    for (int row = 0; row < osk_row_count(); row++) {
        int cols = osk_col_count(row), gap = 10, row_w = mw - 64;
        int kw = (row_w - gap * (cols - 1)) / cols, ky = my + 150 + row * 70;
        for (int col = 0; col < cols; col++) {
            int kx = mx + 32 + col * (kw + gap);
            bool cur = (row == app->osk.row && col == app->osk.col);
            const char *lbl = osk_key_label(row, col, app->osk.shift);
            if (strcmp(lbl, " ") == 0) lbl = "SPC";
            SDL_Color bg = cur ? t->btn_active : t->btn_bg;
            if (row == 4 && strcmp(lbl, "OK") == 0 && !cur) bg = (SDL_Color){28, 112, 72, 255};
            fill_rounded(r, kx, ky, kw, 56, 8, bg);
            if (cur) draw_border_thick(r, kx, ky, kw, 56, 2, t->cyan);
            ui_font_draw(r, FONT_UI_22, kx + (kw - ui_font_measure(FONT_UI_22, lbl)) / 2, ky + 15, lbl, t->text);
        }
    }
}

static void draw_viewer_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t) {
    draw_backdrop(r);
    int mw = 1660, mh = 860;
    int mx = (LOGICAL_W - mw) / 2, my = (LOGICAL_H - mh) / 2;
    fill_rounded(r, mx, my, mw, mh, 16, t->modal_bg);
    draw_border_thick(r, mx, my, mw, mh, 2, t->border_active);

    char sz_s[32], hdr[360];
    fs_format_size(app->viewer.total_size, sz_s, sizeof(sz_s));
    snprintf(hdr, sizeof(hdr), "%s   (%s, %s mode%s)", app->viewer.title, sz_s,
             app->viewer.hex_mode ? "HEX" : "TEXT",
             app->viewer.total_size > VIEWER_MAX_BYTES ? ", preview 64 KB" : "");
    const char *vhint = "[Square] Hex/Text   [L2/R2] Page   [O] Close";
    int vhw = ui_font_measure(FONT_UI_18, vhint);
    ui_font_draw_clipped(r, FONT_UI_26, mx + 28, my + 20, mw - 84 - vhw, hdr, t->text);
    ui_font_draw(r, FONT_UI_18, mx + mw - 28 - vhw, my + 26, vhint, t->text_dim);
    fill_rect(r, mx + 24, my + 64, mw - 48, 2, t->border);

    int cx = mx + 28, cy = my + 82, cw = mw - 56, lh = 26, max_lines = (mh - 134) / lh;
    if (!app->viewer.buf || app->viewer.len == 0) {
        ui_font_draw(r, FONT_MONO_20, cx, cy, "(Empty file)", t->text_dim);
    } else if (app->viewer.hex_mode) {
        for (int row = 0; row < max_lines; row++) {
            size_t off = (app->viewer.scroll_line + (size_t)row) * 16;
            if (off >= app->viewer.len) break;
            char line[160];
            int pos = snprintf(line, sizeof(line), "%08zx  ", off);
            for (size_t b = 0; b < 16; b++) {
                if (off + b < app->viewer.len) pos += snprintf(line + pos, sizeof(line) - (size_t)pos, "%02x ", app->viewer.buf[off + b]);
                else pos += snprintf(line + pos, sizeof(line) - (size_t)pos, "   ");
                if (b == 7) pos += snprintf(line + pos, sizeof(line) - (size_t)pos, " ");
            }
            pos += snprintf(line + pos, sizeof(line) - (size_t)pos, " |");
            for (size_t b = 0; b < 16 && off + b < app->viewer.len; b++) {
                unsigned char ch = app->viewer.buf[off + b];
                line[pos++] = (ch >= 32 && ch < 127) ? (char)ch : '.';
            }
            line[pos++] = '|';
            line[pos] = '\0';
            ui_font_draw_clipped(r, FONT_MONO_20, cx, cy + row * lh, cw, line, t->text);
        }
    } else {
        size_t cur_line = 0, i = 0;
        int drawn = 0;
        while (i < app->viewer.len && drawn < max_lines) {
            size_t start = i;
            while (i < app->viewer.len && app->viewer.buf[i] != '\n') i++;
            if (cur_line >= app->viewer.scroll_line) {
                char line[512];
                size_t l = i - start, out_p = 0;
                if (l >= sizeof(line)) l = sizeof(line) - 1;
                for (size_t k = 0; k < l && out_p < sizeof(line) - 4; k++) {
                    unsigned char ch = app->viewer.buf[start + k];
                    if (ch == '\r') continue;
                    if (ch == '\t') {
                        for (int s = 0; s < 4 && out_p < sizeof(line) - 1; s++) line[out_p++] = ' ';
                    } else line[out_p++] = (ch >= 32 && ch < 127) ? (char)ch : '.';
                }
                line[out_p] = '\0';
                ui_font_draw_clipped(r, FONT_MONO_20, cx, cy + drawn * lh, cw, line, t->text);
                drawn++;
            }
            if (i < app->viewer.len && app->viewer.buf[i] == '\n') i++;
            cur_line++;
        }
    }
    char foot[96];
    snprintf(foot, sizeof(foot), "Line %zu / %zu",
             app->viewer.total_lines > 0 ? app->viewer.scroll_line + 1 : 0, app->viewer.total_lines);
    ui_font_draw(r, FONT_MONO_17, mx + 28, my + mh - 36, foot, t->text_dim);
}

static void draw_image_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t) {
    draw_backdrop(r);
    int mw = 1660, mh = 900;
    int mx = (LOGICAL_W - mw) / 2, my = (LOGICAL_H - mh) / 2;
    fill_rounded(r, mx, my, mw, mh, 16, t->modal_bg);
    draw_border_thick(r, mx, my, mw, mh, 2, t->border_active);

    char hdr[320];
    snprintf(hdr, sizeof(hdr), "%s   (%dx%d, %s)", app->img.title, app->img.img_w, app->img.img_h,
             app->img.zoom_100 ? "100%" : "Fit");
    const char *hint = "[Square] Fit / 100%   [D-Pad] Pan   [O] Close";
    ui_font_draw_clipped(r, FONT_UI_26, mx + 28, my + 20, mw - 84 - ui_font_measure(FONT_UI_18, hint), hdr, t->text);
    ui_font_draw(r, FONT_UI_18, mx + mw - 28 - ui_font_measure(FONT_UI_18, hint), my + 26, hint, t->text_dim);
    fill_rect(r, mx + 24, my + 64, mw - 48, 2, t->border);

    SDL_Rect vp = {mx + 28, my + 80, mw - 56, mh - 108};
    fill_rect(r, vp.x, vp.y, vp.w, vp.h, t->bg);
    if (app->img.tex && app->img.img_w > 0 && app->img.img_h > 0) {
        int dw = app->img.img_w, dh = app->img.img_h;
        if (!app->img.zoom_100) {
            double sx = (double)vp.w / (double)dw;
            double sy = (double)vp.h / (double)dh;
            double s = sx < sy ? sx : sy;
            if (s > 1.0) s = 1.0;
            dw = (int)(dw * s);
            dh = (int)(dh * s);
        }
        SDL_Rect dst = {
            vp.x + (vp.w - dw) / 2 + app->img.pan_x,
            vp.y + (vp.h - dh) / 2 + app->img.pan_y,
            dw, dh,
        };
        SDL_RenderSetClipRect(r, &vp);
        SDL_RenderCopy(r, app->img.tex, NULL, &dst);
        SDL_RenderSetClipRect(r, NULL);
    }
}

static void draw_torbox_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t) {
    draw_backdrop(r);
    int mw = 1580, mh = 840;
    int mx = (LOGICAL_W - mw) / 2, my = (LOGICAL_H - mh) / 2;
    fill_rounded(r, mx, my, mw, mh, 16, t->modal_bg);
    draw_border_thick(r, mx, my, mw, mh, 2, t->border_active);

    ui_font_draw(r, FONT_UI_26, mx + 32, my + 22, "TorBox Cloud Library", t->text);
    const char *hint = "[L1/R1] Tab   [X] Download   [Square] Zip   [/\\] Refresh   [O] Back";
    ui_font_draw(r, FONT_UI_18, mx + mw - 32 - ui_font_measure(FONT_UI_18, hint), my + 28, hint, t->text_dim);
    fill_rect(r, mx + 28, my + 66, mw - 56, 2, t->border);

    // Tabs
    const char *tabs[3] = {"Torrents", "Usenet", "WebDL"};
    for (int i = 0; i < 3; i++) {
        int bx = mx + 32 + i * 190, by = my + 82;
        bool act = ((int)app->tb.kind == i);
        fill_rounded(r, bx, by, 174, 42, 8, act ? t->btn_active : t->btn_bg);
        ui_font_draw(r, FONT_UI_22, bx + (174 - ui_font_measure(FONT_UI_22, tabs[i])) / 2, by + 9, tabs[i], t->text);
    }

    char dest_note[280];
    snprintf(dest_note, sizeof(dest_note), "Target: %.180s   (auto-extract: %s)",
             app->panes[app->active_pane].cwd, app->config.auto_extract ? "ON" : "OFF");
    ui_font_draw_clipped(r, FONT_MONO_17, mx + 620, my + 94, mw - 652, dest_note, t->text_dim);

    int ly = my + 142, lh = mh - 180;
    fill_rounded(r, mx + 32, ly, mw - 64, lh, 12, t->panel);
    draw_rect(r, mx + 32, ly, mw - 64, lh, t->border);

    if (!app->config.torbox_api_key[0]) {
        ui_font_draw(r, FONT_UI_26, mx + 72, ly + 80, "TorBox API Key Not Configured", t->amber);
        ui_font_draw(r, FONT_UI_22, mx + 72, ly + 132,
                     "Easiest setup: open ps5-init on your phone/Pi -> TorBox tab -> paste API key -> Sync to PS5.", t->text);
        ui_font_draw(r, FONT_UI_22, mx + 72, ly + 174,
                     "Or enter it manually in PS5Filer: Actions -> Settings & Theme -> TorBox API Key.", t->text_dim);
        return;
    }
    if (app->tb.loading) {
        ui_font_draw(r, FONT_UI_22, mx + 64, ly + 40, "Loading from TorBox HTTPS API...", t->cyan);
        return;
    }
    if (app->tb.error[0]) {
        ui_font_draw_clipped(r, FONT_UI_22, mx + 64, ly + 40, mw - 140, app->tb.error, t->red);
        return;
    }

    const TorboxList *list = &app->tb.lists[app->tb.kind];
    if (list->count == 0) {
        ui_font_draw(r, FONT_UI_22, mx + 64, ly + 40, "(No items found — press Triangle to refresh)", t->text_dim);
        return;
    }

    if (app->tb.picking_file && app->tb.item_cursor < list->count) {
        const TorboxItem *it = &list->items[app->tb.item_cursor];
        char hdr[320];
        snprintf(hdr, sizeof(hdr), "Pick file from: %.220s", it->name);
        ui_font_draw_clipped(r, FONT_UI_22, mx + 52, ly + 18, mw - 110, hdr, t->cyan);
        for (size_t i = 0; i < 11 && app->tb.file_scroll + i < it->file_count; i++) {
            size_t idx = app->tb.file_scroll + i;
            const TorboxFile *f = &it->files[idx];
            int ry = ly + 58 + (int)i * 52;
            bool cur = (idx == app->tb.file_cursor);
            fill_rounded(r, mx + 48, ry, mw - 96, 46, 8, cur ? t->btn_active : t->row_alt);
            ui_font_draw_clipped(r, FONT_UI_22, mx + 64, ry + 11, mw - 300, f->short_name[0] ? f->short_name : f->name, t->text);
            char fsz[32];
            fs_format_size(f->size, fsz, sizeof(fsz));
            ui_font_draw(r, FONT_MONO_17, mx + mw - 64 - ui_font_measure(FONT_MONO_17, fsz), ry + 14, fsz, t->text_dim);
        }
    } else {
        for (size_t i = 0; i < 11 && app->tb.item_scroll + i < list->count; i++) {
            size_t idx = app->tb.item_scroll + i;
            const TorboxItem *it = &list->items[idx];
            int ry = ly + 18 + (int)i * 56;
            bool cur = (idx == app->tb.item_cursor);
            fill_rounded(r, mx + 48, ry, mw - 96, 50, 8, cur ? t->btn_active : t->row_alt);
            ui_font_draw_clipped(r, FONT_UI_22, mx + 64, ry + 13, mw - 540, it->name, t->text);

            char st_lbl[48];
            SDL_Color st_col = it->cached || it->download_finished ? t->green : t->amber;
            if (it->download_finished) snprintf(st_lbl, sizeof(st_lbl), "READY");
            else if (it->cached) snprintf(st_lbl, sizeof(st_lbl), "CACHED");
            else snprintf(st_lbl, sizeof(st_lbl), "%.0f%% %.12s", it->progress * 100.0, it->state[0] ? it->state : "");
            fill_rounded(r, mx + mw - 440, ry + 12, 160, 26, 6, t->header);
            ui_font_draw_clipped(r, FONT_MONO_17, mx + mw - 440 + (160 - ui_font_measure(FONT_MONO_17, st_lbl)) / 2, ry + 16, 152, st_lbl, st_col);

            char info[64];
            char sz[32];
            fs_format_size(it->size, sz, sizeof(sz));
            if (it->file_count > 1) snprintf(info, sizeof(info), "%s  (%zu files)", sz, it->file_count);
            else snprintf(info, sizeof(info), "%s", sz);
            ui_font_draw(r, FONT_MONO_17, mx + mw - 64 - ui_font_measure(FONT_MONO_17, info), ry + 16, info, t->text_dim);
        }
    }
}

static void draw_transfers_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t) {
    draw_backdrop(r);
    int mw = 1480, mh = 760;
    int mx = (LOGICAL_W - mw) / 2, my = (LOGICAL_H - mh) / 2;
    fill_rounded(r, mx, my, mw, mh, 16, t->modal_bg);
    draw_border_thick(r, mx, my, mw, mh, 2, t->border_active);

    ui_font_draw(r, FONT_UI_26, mx + 32, my + 24, "Transfers & Background Job Queue", t->text);
    const char *hint = "[Square] Cancel Selected   [/\\] Clear Finished   [O] Close";
    ui_font_draw(r, FONT_UI_18, mx + mw - 32 - ui_font_measure(FONT_UI_18, hint), my + 30, hint, t->text_dim);
    fill_rect(r, mx + 28, my + 68, mw - 56, 2, t->border);

    if (app->job_count == 0) {
        ui_font_draw(r, FONT_UI_22, mx + 52, my + 120, "No transfers or background jobs yet.", t->text_dim);
        return;
    }

    for (size_t i = 0; i < app->job_count && i < 8; i++) {
        const JobInfo *j = &app->job_items[i];
        int ry = my + 90 + (int)i * 80;
        bool cur = (i == app->transfers_cursor);
        fill_rounded(r, mx + 32, ry, mw - 64, 70, 10, cur ? t->row_cursor_inactive : t->panel);
        if (cur) draw_border_thick(r, mx + 32, ry, mw - 64, 70, 2, t->border_active);

        SDL_Color sc = t->text_dim;
        if (j->state == JOB_RUNNING) sc = t->cyan;
        else if (j->state == JOB_DONE) sc = t->green;
        else if (j->state == JOB_FAILED) sc = t->red;
        else if (j->state == JOB_CANCELLED) sc = t->amber;

        char top[256];
        snprintf(top, sizeof(top), "[%s]  %s", job_type_label(j->type), j->label);
        ui_font_draw_clipped(r, FONT_UI_22, mx + 52, ry + 10, mw - 420, top, t->text);
        const char *st_s = job_state_label(j->state);
        ui_font_draw(r, FONT_MONO_17, mx + mw - 56 - ui_font_measure(FONT_MONO_17, st_s), ry + 13, st_s, sc);

        ui_font_draw_clipped(r, FONT_MONO_17, mx + 52, ry + 40, mw - 560, j->detail, t->text_dim);

        if (j->state == JOB_RUNNING && j->bytes_total > 0) {
            double pct = (double)j->bytes_done / (double)j->bytes_total;
            if (pct > 1.0) pct = 1.0;
            int bx = mx + mw - 490, by = ry + 42, bw = 240, bh = 14;
            fill_rounded(r, bx, by, bw, bh, 5, t->btn_bg);
            int fw = (int)(pct * bw);
            if (fw > 4) fill_rounded(r, bx, by, fw, bh, 5, t->accent);
            char sp[48];
            fs_format_size((uint64_t)j->speed_bps, sp, sizeof(sp));
            char spd[64];
            snprintf(spd, sizeof(spd), "%.0f%%  %s/s", pct * 100.0, sp);
            ui_font_draw(r, FONT_MONO_17, mx + mw - 56 - ui_font_measure(FONT_MONO_17, spd), ry + 39, spd, t->cyan);
        }
    }
}

static void draw_props_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t) {
    draw_backdrop(r);
    int mw = 1120, mh = 520;
    int mx = (LOGICAL_W - mw) / 2, my = (LOGICAL_H - mh) / 2;
    fill_rounded(r, mx, my, mw, mh, 16, t->modal_bg);
    draw_border_thick(r, mx, my, mw, mh, 2, t->border_active);
    ui_font_draw(r, FONT_UI_26, mx + 32, my + 24, "File Properties & SHA-256", t->text);
    const char *hint = "[X] Compute SHA-256   [O] Close";
    ui_font_draw(r, FONT_UI_18, mx + mw - 32 - ui_font_measure(FONT_UI_18, hint), my + 30, hint, t->text_dim);
    fill_rect(r, mx + 28, my + 68, mw - 56, 2, t->border);

    const struct { const char *k; const char *v; } rows[] = {
        {"Name", app->props.name},
        {"Path", app->props.full_path},
        {"Type", app->props.type_label},
        {"Permissions", app->props.perms},
        {"Size", app->props.size_human},
        {"Exact Bytes", app->props.size_exact},
        {"Modified", app->props.modified},
        {"SHA-256", app->props.sha256},
    };
    for (int i = 0; i < 8; i++) {
        int ry = my + 90 + i * 48;
        ui_font_draw(r, FONT_UI_22, mx + 40, ry, rows[i].k, t->text_dim);
        ui_font_draw_clipped(r, FONT_MONO_17, mx + 230, ry + 4, mw - 270, rows[i].v,
                             i == 7 ? t->cyan : t->text);
    }
}

static void draw_settings_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t) {
    draw_backdrop(r);
    int mw = 1040, mh = 560;
    int mx = (LOGICAL_W - mw) / 2, my = (LOGICAL_H - mh) / 2;
    fill_rounded(r, mx, my, mw, mh, 16, t->modal_bg);
    draw_border_thick(r, mx, my, mw, mh, 2, t->border_active);
    ui_font_draw(r, FONT_UI_26, mx + 32, my + 24, "Settings & Theme", t->text);
    const char *hint = "[Left/Right/X] Change   [O] Close";
    ui_font_draw(r, FONT_UI_18, mx + mw - 32 - ui_font_measure(FONT_UI_18, hint), my + 30, hint, t->text_dim);
    fill_rect(r, mx + 28, my + 68, mw - 56, 2, t->border);

    char ov[32], tb[64];
    snprintf(ov, sizeof(ov), "%d px", app->config.overscan_px);
    if (app->config.torbox_api_key[0]) {
        size_t l = strlen(app->config.torbox_api_key);
        snprintf(tb, sizeof(tb), "Configured (...%.4s)", l > 4 ? app->config.torbox_api_key + l - 4 : app->config.torbox_api_key);
    } else {
        snprintf(tb, sizeof(tb), "Not set (press X or sync via ps5-init)");
    }

    const struct { const char *k; const char *v; } rows[6] = {
        {"Color Theme", t->name},
        {"TV Overscan Safe-Zone", ov},
        {"Auto-Extract Archives", app->config.auto_extract ? "ON" : "OFF"},
        {"Delete Archive After Extract", app->config.delete_archive_after_extract ? "ON" : "OFF"},
        {"Default Download Folder", app->config.default_download_dir},
        {"TorBox API Key", tb},
    };
    for (int i = 0; i < 6; i++) {
        int ry = my + 90 + i * 64;
        bool cur = (i == app->settings_cursor);
        fill_rounded(r, mx + 28, ry, mw - 56, 54, 10, cur ? t->btn_active : t->panel);
        ui_font_draw(r, FONT_UI_22, mx + 48, ry + 15, rows[i].k, t->text);
        ui_font_draw_clipped(r, FONT_MONO_17, mx + 430, ry + 18, mw - 480, rows[i].v,
                             cur ? t->text : t->cyan);
    }

    char foot[160];
    snprintf(foot, sizeof(foot), "Config: %.80s  |  Control API :%u (%s)",
             app->config.config_path,
             app->api ? control_api_get_port(app->api) : app->config.control_api_port,
             app->config.control_api_token[0] ? "token active" : "no token");
    ui_font_draw_clipped(r, FONT_MONO_17, mx + 36, my + mh - 40, mw - 72, foot, t->text_dim);
}

void app_render(SDL_Renderer *r, const AppState *app) {
    const UiTheme *t = ui_get_theme(app->config.theme_id);
    int ov = config_clamp_overscan(app->config.overscan_px);
    int ox = ov, oy = ov, iw = LOGICAL_W - 2 * ov, ih = LOGICAL_H - 2 * ov;

    fill_rect(r, 0, 0, LOGICAL_W, LOGICAL_H, t->bg);
    draw_header(r, app, t, ox, oy, iw);

    int pad_x = 16, gutter = 16;
    int pane_w = (iw - 2 * pad_x - gutter) / 2;
    int pane_y = oy + 96;
    int pane_h = ih - 90 - 96 - 12;

    draw_pane(r, app, t, 0, ox + pad_x, pane_y, pane_w, pane_h);
    draw_pane(r, app, t, 1, ox + pad_x + pane_w + gutter, pane_y, pane_w, pane_h);
    draw_footer(r, app, t, ox, oy, iw, ih);

    switch (app->modal) {
    case MODAL_MENU:       draw_menu_modal(r, app, t); break;
    case MODAL_FTP_PLACES: draw_ftp_places_modal(r, app, t); break;
    case MODAL_CONFIRM:    draw_confirm_modal(r, app, t); break;
    case MODAL_OSK:        draw_osk_modal(r, app, t); break;
    case MODAL_VIEWER:     draw_viewer_modal(r, app, t); break;
    case MODAL_IMAGE:      draw_image_modal(r, app, t); break;
    case MODAL_TORBOX:     draw_torbox_modal(r, app, t); break;
    case MODAL_TRANSFERS:  draw_transfers_modal(r, app, t); break;
    case MODAL_PROPS:      draw_props_modal(r, app, t); break;
    case MODAL_SETTINGS:   draw_settings_modal(r, app, t); break;
    case MODAL_NONE:
    default: break;
    }
}
