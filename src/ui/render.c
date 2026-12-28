#if !defined(__PROSPERO__) && !defined(__FreeBSD__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "app.h"
#include "font.h"
#include "glyphs.h"
#include "theme.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

static const char *const kMenuLabels[MENU_COUNT] = {
    // Column 0: File Operations (0..8)
    "Copy to Other Pane",
    "Move to Other Pane",
    "Delete Selected",
    "Rename Item",
    "New Folder",
    "Extract Archive",
    "Send .torrent to TorBox",
    "File Properties & SHA-256",
    "Filter Current Pane",
    // Column 1: Apps & System (9..17)
    "TorBox Cloud Library",
    "Transfers & Job Queue",
    "FTP Server & Places",
    "View File (Image/Text/Hex)",
    "Settings & Theme",
    "Hidden Files",
    "Sort Order",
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
    for (int i = 0; i < t; i++) {
        draw_rect(r, x + i, y + i, w - 2 * i, h - 2 * i, c);
    }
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

static void draw_focus_card(SDL_Renderer *r, int x, int y, int w, int h, int rad,
                            SDL_Color fill, SDL_Color accent_bar, SDL_Color ring) {
    fill_rounded(r, x, y, w, h, rad, ring);
    fill_rounded(r, x + 2, y + 2, w - 4, h - 4, rad > 2 ? rad - 2 : 0, fill);
    fill_rounded(r, x + 4, y + 8, 4, h - 16, 2, accent_bar);
}

static void draw_progress_bar(SDL_Renderer *r, int x, int y, int w, int h, double frac,
                              const UiTheme *t, SDL_Color fill_col) {
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    int rad = h / 2;
    fill_rounded(r, x, y, w, h, rad, t->border);
    fill_rounded(r, x + 1, y + 1, w - 2, h - 2, rad > 1 ? rad - 1 : 0, t->bar_track);
    int fw = (int)(frac * (double)(w - 4));
    if (fw >= 4) {
        fill_rounded(r, x + 2, y + 2, fw, h - 4, rad > 2 ? rad - 2 : 0, fill_col);
    }
}

static void clamp_modal_rect(int ox, int oy, int iw, int ih, int pref_w, int pref_h,
                             int *mx, int *my, int *mw, int *mh) {
    int max_w = iw - 48;
    int max_h = ih - 48;
    if (max_w < 400) max_w = iw;
    if (max_h < 300) max_h = ih;
    *mw = pref_w < max_w ? pref_w : max_w;
    *mh = pref_h < max_h ? pref_h : max_h;
    *mx = ox + (iw - *mw) / 2;
    *my = oy + (ih - *mh) / 2;
}

static void draw_backdrop(SDL_Renderer *r) {
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    fill_rect(r, 0, 0, LOGICAL_W, LOGICAL_H, (SDL_Color){3, 7, 15, 205});
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
}

static void draw_modal_shell(SDL_Renderer *r, const UiTheme *t, int mx, int my, int mw, int mh,
                             const char *title, const char *badge_text, SDL_Color badge_col,
                             const UiPromptItem *prompts, size_t prompt_count) {
    fill_rounded(r, mx - 2, my - 2, mw + 4, mh + 4, 18, t->border_active);
    fill_rounded(r, mx, my, mw, mh, 16, t->modal_bg);

    // Header (74px)
    ui_font_draw_clipped_vcenter(r, FONT_UI_32_BOLD, mx + 32, my + 37,
                                 badge_text ? mw - 220 : mw - 64, title, t->text);
    if (badge_text && badge_text[0]) {
        int bw = ui_font_measure(FONT_UI_18_BOLD, badge_text) + 26;
        int bx = mx + mw - 32 - bw;
        fill_rounded(r, bx, my + 20, bw, 34, 8, t->btn_bg);
        ui_font_draw_centered(r, FONT_UI_18_BOLD, bx + bw / 2, my + 37, badge_text, badge_col);
    }
    fill_rect(r, mx + 24, my + 72, mw - 48, 2, t->border);

    // Bottom prompt bar (64px)
    int py = my + mh - 64;
    fill_rect(r, mx + 24, py, mw - 48, 2, t->border);
    if (prompts && prompt_count > 0) {
        ui_prompt_draw_bar(r, mx + 28, py + 33, mw - 56, prompts, prompt_count, t->text_dim, true);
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

static void draw_header(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw) {
    fill_rect(r, ox, oy, iw, 88, t->header);
    fill_rect(r, ox, oy + 86, iw, 2, t->border);

    // Brand icon (54x54)
    fill_rounded(r, ox + 16, oy + 16, 54, 54, 12, t->accent);
    fill_rect(r, ox + 27, oy + 29, 22, 8, (SDL_Color){234, 244, 255, 255});
    fill_rect(r, ox + 27, oy + 36, 32, 20, (SDL_Color){234, 244, 255, 255});
    fill_rect(r, ox + 34, oy + 43, 18, 3, t->accent);
    fill_rect(r, ox + 34, oy + 49, 18, 3, t->accent);

    ui_font_draw_vcenter(r, FONT_UI_36_BOLD, ox + 84, oy + 32, "PS5Filer", t->text);
    char sub[96];
    snprintf(sub, sizeof(sub), "%s  |  v0.3.0", app->system_label);
    ui_font_draw_vcenter(r, FONT_UI_20, ox + 86, oy + 63, sub, t->text_dim);

    int min_rx = ox + 360;
    int rx = ox + iw - 16;
    int pill_y = oy + 20;
    int pill_h = 46;
    int pill_yc = pill_y + pill_h / 2;

    // FTP pill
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
    int fw = ui_font_measure(FONT_MONO_20, ftp_text) + 52;
    rx -= fw;
    fill_rounded(r, rx, pill_y, fw, pill_h, 11, pill_border);
    fill_rounded(r, rx + 2, pill_y + 2, fw - 4, pill_h - 4, 9, pill_bg);
    draw_circle_filled(r, rx + 20, pill_yc, 6, dot_col);
    ui_font_draw_vcenter(r, FONT_MONO_20, rx + 35, pill_yc, ftp_text, t->text);
    rx -= 12;

    // TorBox pill
    if (app->config.torbox_api_key[0]) {
        const char *tb_txt = "TorBox";
        int tbw = ui_font_measure(FONT_UI_22_BOLD, tb_txt) + 46;
        if (rx - tbw >= min_rx) {
            rx -= tbw;
            fill_rounded(r, rx, pill_y, tbw, pill_h, 11, (SDL_Color){42, 130, 90, 255});
            fill_rounded(r, rx + 2, pill_y + 2, tbw - 4, pill_h - 4, 9, (SDL_Color){20, 48, 38, 255});
            draw_circle_filled(r, rx + 18, pill_yc, 6, t->green);
            ui_font_draw_vcenter(r, FONT_UI_22_BOLD, rx + 31, pill_yc, tb_txt, t->text);
            rx -= 12;
        }
    }

    // Jobs pill
    if (app->jobs_active > 0 || app->jobs_queued > 0) {
        char jtxt[64];
        snprintf(jtxt, sizeof(jtxt), "Jobs: %d / %d", app->jobs_active, app->jobs_active + app->jobs_queued);
        int jw = ui_font_measure(FONT_UI_22_BOLD, jtxt) + 32;
        if (rx - jw >= min_rx) {
            rx -= jw;
            fill_rounded(r, rx, pill_y, jw, pill_h, 11, t->focus_ring);
            fill_rounded(r, rx + 2, pill_y + 2, jw - 4, pill_h - 4, 9, t->btn_active);
            ui_font_draw_centered(r, FONT_UI_22_BOLD, rx + jw / 2, pill_yc, jtxt, t->text);
            rx -= 12;
        }
    }

    // API pill (only when space allows)
    if (app->api) {
        char api_text[48];
        snprintf(api_text, sizeof(api_text), "API :%u", control_api_get_port(app->api));
        int aw = ui_font_measure(FONT_MONO_20, api_text) + 30;
        if (rx - aw >= min_rx) {
            rx -= aw;
            fill_rounded(r, rx, pill_y, aw, pill_h, 11, t->btn_bg);
            ui_font_draw_centered(r, FONT_MONO_20, rx + aw / 2, pill_yc, api_text, t->cyan);
        }
    }
}

static void draw_pane(SDL_Renderer *r, const AppState *app, const UiTheme *t, int idx, int x, int y, int w, int h) {
    const PaneState *p = &app->panes[idx];
    bool is_active_pane = (idx == app->active_pane);
    bool show_active = (is_active_pane && app->modal == MODAL_NONE);

    fill_rect(r, x, y, w, h, t->panel);
    fill_rect(r, x, y, w, 96, t->panel_hdr);

    // Row 1: L/R badge + path + Sort/Filter pills
    const char *lr = (idx == 0) ? "L" : "R";
    fill_rounded(r, x + 14, y + 13, 36, 34, 8, is_active_pane ? t->accent : t->btn_bg);
    ui_font_draw_centered(r, FONT_UI_22_BOLD, x + 32, y + 30, lr, is_active_pane ? t->text : t->text_dim);

    char sort_pill[32];
    snprintf(sort_pill, sizeof(sort_pill), "Sort: %s", fs_sort_mode_label(app->sort_mode));
    int sw = ui_font_measure(FONT_UI_18_BOLD, sort_pill) + 22;
    fill_rounded(r, x + w - 14 - sw, y + 15, sw, 30, 8, t->btn_bg);
    ui_font_draw_centered(r, FONT_UI_18_BOLD, x + w - 14 - sw / 2, y + 30, sort_pill, t->text_dim);

    int path_max = w - 82 - sw;
    if (p->filter[0]) {
        char fpill[80];
        snprintf(fpill, sizeof(fpill), "Filter: %.18s", p->filter);
        int fpw = ui_font_measure(FONT_UI_18_BOLD, fpill) + 20;
        fill_rounded(r, x + w - 22 - sw - fpw, y + 15, fpw, 30, 8, t->row_sel);
        ui_font_draw_centered(r, FONT_UI_18_BOLD, x + w - 22 - sw - fpw / 2, y + 30, fpill, t->cyan);
        path_max -= (fpw + 8);
    }

    ui_font_draw_path_clipped_vcenter(r, is_active_pane ? FONT_UI_26_BOLD : FONT_UI_26,
                                       x + 62, y + 30, path_max, p->cwd,
                                       is_active_pane ? t->text : t->text_dim);

    // Row 2: counts/free space + framed storage bar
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
            snprintf(meta, sizeof(meta), "%zu items (%zu selected)   Free: %s / %s", p->list.count, sel_count, free_s, total_s);
        else
            snprintf(meta, sizeof(meta), "%zu items   Free: %s / %s", p->list.count, free_s, total_s);
        double used = 1.0 - ((double)p->disk.avail_bytes / (double)p->disk.total_bytes);
        SDL_Color bcol = used > 0.90 ? t->red : (used > 0.75 ? t->amber : t->accent);
        draw_progress_bar(r, x + w - 14 - 200, y + 65, 200, 14, used, t, bcol);
    } else {
        snprintf(meta, sizeof(meta), "%zu items", p->list.count);
    }
    ui_font_draw_clipped_vcenter(r, FONT_UI_20, x + 16, y + 72, w - 242, meta,
                                 is_active_pane ? t->text_dim : t->text_muted);

    // Column headers (36px)
    int col_y = y + 96;
    fill_rect(r, x, col_y, w, 36, t->header);
    fill_rect(r, x, col_y + 35, w, 1, t->border);
    int name_x = x + 108;
    int size_right_x = x + w - 28;
    ui_font_draw_vcenter(r, FONT_UI_20, name_x, col_y + 18, "Name", t->text_dim);
    ui_font_draw_right_vcenter(r, FONT_UI_20, size_right_x, col_y + 18, "Size", t->text_dim);

    // 12 spacious TV rows
    int list_y = col_y + 36;
    int row_h = (h - 132) / VISIBLE_ROWS;
    if (row_h < 42) row_h = 42;

    if (p->last_error[0]) {
        ui_font_draw_clipped_vcenter(r, FONT_UI_26, x + 24, list_y + 34, w - 48, p->last_error, t->red);
    } else if (p->list.count == 0) {
        ui_font_draw_vcenter(r, FONT_UI_26, x + 24, list_y + 34,
                             p->filter[0] ? "(No matching items)" : "(Empty directory)", t->text_dim);
    } else {
        for (size_t r_idx = 0; r_idx < VISIBLE_ROWS; r_idx++) {
            size_t item_idx = p->scroll + r_idx;
            if (item_idx >= p->list.count) break;
            const FsEntry *e = &p->list.items[item_idx];
            int ry = list_y + (int)r_idx * row_h;
            int yc = ry + row_h / 2;
            bool is_cur = (item_idx == p->cursor);

            if (is_cur && is_active_pane) {
                SDL_Color fill = e->selected ? t->row_sel_cur : t->row_cursor;
                draw_focus_card(r, x + 6, ry + 3, w - 24, row_h - 6, 10, fill, t->focus_ring, t->focus_ring);
            } else {
                SDL_Color bg = t->panel;
                if (e->selected) bg = t->row_sel;
                else if (is_cur) bg = t->row_cursor_inactive;
                else if (r_idx % 2 == 1) bg = t->row_alt;
                fill_rect(r, x + 2, ry, w - 18, row_h, bg);
            }

            if (e->selected) {
                int cbx = x + 14, cby = yc - 12;
                fill_rounded(r, cbx, cby, 24, 24, 5, t->cyan);
                SDL_Color chk = {8, 22, 32, 255};
                set_color(r, chk);
                for (int th = 0; th < 2; th++) {
                    SDL_RenderDrawLine(r, cbx + 5, cby + 12 + th, cbx + 10, cby + 17 + th);
                    SDL_RenderDrawLine(r, cbx + 10, cby + 17 + th, cbx + 19, cby + 7 + th);
                }
            }

            const char *tag = NULL;
            SDL_Color tag_col;
            entry_badge(e, t, &tag, &tag_col);
            fill_rounded(r, x + 44, yc - 15, 54, 30, 7, tag_col);
            ui_font_draw_centered(r, FONT_UI_18_BOLD, x + 71, yc, tag, (SDL_Color){248, 252, 255, 255});

            bool bold_name = (is_cur && is_active_pane);
            SDL_Color name_col = is_active_pane ? (is_cur ? (SDL_Color){255, 255, 255, 255} : t->text) : t->text_dim;
            SDL_Color size_col = is_active_pane ? (is_cur ? t->text : t->text_dim) : t->text_muted;

            ui_font_draw_clipped_vcenter(r, bold_name ? FONT_UI_26_BOLD : FONT_UI_26,
                                         name_x, yc, size_right_x - name_x - 134, e->name, name_col);

            if (!e->is_dir) {
                char sz_buf[32];
                fs_format_size(e->size, sz_buf, sizeof(sz_buf));
                ui_font_draw_right_vcenter(r, FONT_MONO_20, size_right_x, yc, sz_buf, size_col);
            } else {
                ui_font_draw_right_vcenter(r, FONT_MONO_20, size_right_x, yc, "<DIR>", size_col);
            }
        }
        if (p->list.count > VISIBLE_ROWS) {
            int track_h = VISIBLE_ROWS * row_h;
            int tx = x + w - 13;
            fill_rounded(r, tx, list_y + 4, 8, track_h - 8, 4, t->bar_track);
            int thumb_h = (int)(((double)VISIBLE_ROWS / (double)p->list.count) * (track_h - 8));
            if (thumb_h < 34) thumb_h = 34;
            int max_scroll = (int)(p->list.count - VISIBLE_ROWS);
            int thumb_y = list_y + 4 + (int)(((double)p->scroll / (double)max_scroll) * (track_h - 8 - thumb_h));
            fill_rounded(r, tx, thumb_y, 8, thumb_h, 4, is_active_pane ? t->accent : t->border_active);
        }
    }

    draw_border_thick(r, x, y, w, h, show_active ? 3 : 1, show_active ? t->border_active : t->border);
}

static void format_mode_str(mode_t m, char *out, size_t out_sz) {
    snprintf(out, out_sz, "%c%c%c%c%c%c%c%c%c%c",
             S_ISDIR(m) ? 'd' : (S_ISLNK(m) ? 'l' : '-'),
             (m & S_IRUSR) ? 'r' : '-', (m & S_IWUSR) ? 'w' : '-', (m & S_IXUSR) ? 'x' : '-',
             (m & S_IRGRP) ? 'r' : '-', (m & S_IWGRP) ? 'w' : '-', (m & S_IXGRP) ? 'x' : '-',
             (m & S_IROTH) ? 'r' : '-', (m & S_IWOTH) ? 'w' : '-', (m & S_IXOTH) ? 'x' : '-');
}

static void draw_footer(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    int fy = oy + ih - 108;
    fill_rect(r, ox, fy, iw, 108, t->header);
    fill_rect(r, ox, fy, iw, 2, t->border);

    int upper_yc = fy + 24;
    const JobInfo *active_job = NULL;
    for (size_t i = 0; i < app->job_count; i++) {
        if (app->job_items[i].state == JOB_RUNNING) {
            active_job = &app->job_items[i];
            break;
        }
    }

    if (active_job) {
        const char *jtype = job_type_label(active_job->type);
        int jtw = ui_font_measure(FONT_UI_18_BOLD, jtype) + 20;
        fill_rounded(r, ox + 18, upper_yc - 13, jtw, 26, 6, t->btn_active);
        ui_font_draw_centered(r, FONT_UI_18_BOLD, ox + 18 + jtw / 2, upper_yc, jtype, t->text);

        char sp[32] = {0}, eta[32] = {0}, stats[128];
        fs_format_size((uint64_t)active_job->speed_bps, sp, sizeof(sp));
        if (active_job->eta_sec >= 0) snprintf(eta, sizeof(eta), "ETA %ds", active_job->eta_sec);
        else snprintf(eta, sizeof(eta), "Working...");
        double pct = active_job->bytes_total > 0 ? (double)active_job->bytes_done / (double)active_job->bytes_total : 0.0;
        if (pct > 1.0) pct = 1.0;
        snprintf(stats, sizeof(stats), "%.0f%%  %s/s  %s", pct * 100.0, sp, eta);

        int st_w = ui_font_measure(FONT_MONO_20, stats);
        int bar_w = 290;
        int bar_x = ox + iw - 20 - st_w - 18 - bar_w;
        ui_font_draw_clipped_vcenter(r, FONT_UI_22_BOLD, ox + 28 + jtw, upper_yc,
                                     bar_x - (ox + 44 + jtw), active_job->label, t->cyan);
        draw_progress_bar(r, bar_x, upper_yc - 9, bar_w, 18, pct, t, t->accent);
        ui_font_draw_right_vcenter(r, FONT_MONO_20, ox + iw - 20, upper_yc, stats, t->text);
    } else if (app->status_msg[0]) {
        draw_circle_filled(r, ox + 26, upper_yc, 6, app->status_is_error ? t->red : t->green);
        ui_font_draw_clipped_vcenter(r, FONT_UI_22_BOLD, ox + 42, upper_yc, iw - 64,
                                     app->status_msg, app->status_is_error ? t->red : t->text);
    } else {
        // Focused Item Inspector Strip
        const PaneState *ap = &app->panes[app->active_pane];
        if (ap->cursor < ap->list.count) {
            const FsEntry *e = &ap->list.items[ap->cursor];
            if (e->is_parent) {
                ui_font_draw_vcenter(r, FONT_UI_22, ox + 20, upper_yc,
                                     "Parent Directory  |  Press Circle to go up", t->text_dim);
            } else {
                char sz[32] = "Folder";
                char dt[32] = "--";
                char perms[16];
                if (!e->is_dir) fs_format_size(e->size, sz, sizeof(sz));
                if (e->mtime > 0) {
                    struct tm tmv;
                    localtime_r(&e->mtime, &tmv);
                    strftime(dt, sizeof(dt), "%Y-%m-%d %H:%M", &tmv);
                }
                format_mode_str(e->mode, perms, sizeof(perms));
                char meta[128];
                snprintf(meta, sizeof(meta), "%s   |   %s   |   %s", sz, dt, perms);
                int mw = ui_font_measure(FONT_MONO_20, meta);
                ui_font_draw_right_vcenter(r, FONT_MONO_20, ox + iw - 20, upper_yc, meta, t->text_dim);
                ui_font_draw_clipped_vcenter(r, FONT_UI_22_BOLD, ox + 20, upper_yc,
                                             iw - 60 - mw, e->name, t->text);
            }
        }
    }

    fill_rect(r, ox + 16, fy + 47, iw - 32, 1, t->border);

    static const UiPromptItem kMainPrompts[] = {
        {GLYPH_CROSS,    GLYPH_NONE, "Open"},
        {GLYPH_CIRCLE,   GLYPH_NONE, "Back"},
        {GLYPH_SQUARE,   GLYPH_NONE, "Select"},
        {GLYPH_TRIANGLE, GLYPH_NONE, "Actions"},
        {GLYPH_L1,       GLYPH_R1,   "Pane"},
        {GLYPH_L2,       GLYPH_R2,   "Page"},
        {GLYPH_OPTIONS,  GLYPH_NONE, "FTP & Places"},
    };
    ui_prompt_draw_bar(r, ox + 16, fy + 78, iw - 32,
                       kMainPrompts, sizeof(kMainPrompts) / sizeof(kMainPrompts[0]),
                       t->text_dim, true);
}

static void draw_menu_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    draw_backdrop(r);
    int mx, my, mw, mh;
    clamp_modal_rect(ox, oy, iw, ih, 1140, 804, &mx, &my, &mw, &mh);

    char cnt[32];
    snprintf(cnt, sizeof(cnt), "%d / %d", app->menu_cursor + 1, MENU_COUNT);
    static const UiPromptItem kMenuPrompts[] = {
        {GLYPH_DPAD,   GLYPH_NONE, "Navigate"},
        {GLYPH_L1,     GLYPH_R1,   "Column"},
        {GLYPH_CROSS,  GLYPH_NONE, "Run Action"},
        {GLYPH_CIRCLE, GLYPH_NONE, "Close"},
    };
    draw_modal_shell(r, t, mx, my, mw, mh, "Actions & Tools", cnt, t->cyan,
                     kMenuPrompts, sizeof(kMenuPrompts) / sizeof(kMenuPrompts[0]));

    int col_gap = 28;
    int col_w = (mw - 64 - col_gap) / 2;
    int grid_y = my + 88;
    int avail_h = mh - 88 - 64 - 44;
    int step_y = avail_h / 9;
    if (step_y < 46) step_y = 46;
    int card_h = step_y - 8;
    if (card_h > 56) card_h = 56;

    const char *col_titles[2] = {"FILE OPERATIONS", "APPS & SYSTEM"};
    for (int col = 0; col < 2; col++) {
        int cx = mx + 32 + col * (col_w + col_gap);
        ui_font_draw_vcenter(r, FONT_UI_18_BOLD, cx + 8, grid_y + 10, col_titles[col], t->accent);

        for (int row = 0; row < 9; row++) {
            int idx = col * 9 + row;
            int ry = grid_y + 28 + row * step_y;
            int yc = ry + card_h / 2;
            bool cur = (idx == app->menu_cursor);

            if (cur) {
                draw_focus_card(r, cx, ry, col_w, card_h, 10, t->btn_active, t->focus_ring, t->focus_ring);
            } else {
                fill_rounded(r, cx, ry, col_w, card_h, 10, t->panel);
            }

            SDL_Color tc = t->text;
            if (idx == MENU_EXIT) tc = cur ? (SDL_Color){255, 255, 255, 255} : t->red;
            else if (idx == MENU_DELETE && !cur) tc = t->amber;
            else if (idx == MENU_TORBOX && !cur) tc = t->green;
            else if (!cur) tc = t->text_dim;

            const char *pill = NULL;
            char pill_buf[32];
            SDL_Color pill_col = t->cyan;
            if (idx == MENU_TRANSFERS && (app->jobs_active > 0 || app->jobs_queued > 0)) {
                snprintf(pill_buf, sizeof(pill_buf), "%d active", app->jobs_active + app->jobs_queued);
                pill = pill_buf;
                pill_col = t->cyan;
            } else if (idx == MENU_TOGGLE_HIDDEN) {
                pill = app->show_hidden ? "SHOWN" : "HIDDEN";
                pill_col = app->show_hidden ? t->green : t->text_dim;
            } else if (idx == MENU_CYCLE_SORT) {
                pill = fs_sort_mode_label(app->sort_mode);
                pill_col = t->accent;
            }

            int pill_reserve = pill ? (ui_font_measure(FONT_UI_18_BOLD, pill) + 40) : 0;
            ui_font_draw_clipped_vcenter(r, cur ? FONT_UI_26_BOLD : FONT_UI_22_BOLD,
                                         cx + 22, yc, col_w - 36 - pill_reserve, kMenuLabels[idx], tc);

            if (pill) {
                int pw = ui_font_measure(FONT_UI_18_BOLD, pill) + 20;
                int px = cx + col_w - 14 - pw;
                fill_rounded(r, px, yc - 14, pw, 28, 7, cur ? t->header : t->btn_bg);
                ui_font_draw_centered(r, FONT_UI_18_BOLD, px + pw / 2, yc, pill, pill_col);
            }
        }
    }
}

static void draw_ftp_places_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    draw_backdrop(r);
    int mx, my, mw, mh;
    clamp_modal_rect(ox, oy, iw, ih, 1520, 810, &mx, &my, &mw, &mh);

    static const UiPromptItem kFtpPrompts[] = {
        {GLYPH_L1,     GLYPH_R1,   "Column"},
        {GLYPH_DPAD_UD, GLYPH_NONE, "Select"},
        {GLYPH_CROSS,  GLYPH_NONE, "Open / Run"},
        {GLYPH_SQUARE, GLYPH_NONE, "Toggle FTP"},
        {GLYPH_CIRCLE, GLYPH_NONE, "Close"},
    };
    draw_modal_shell(r, t, mx, my, mw, mh, "Storage Quick-Jump & FTP Server",
                     app->ftp_stats.running ? "FTP ONLINE" : "FTP STOPPED",
                     app->ftp_stats.running ? t->green : t->amber,
                     kFtpPrompts, sizeof(kFtpPrompts) / sizeof(kFtpPrompts[0]));

    int lx = mx + 32, ly = my + 90, lw = 570, lh = mh - 90 - 64 - 22;
    fill_rounded(r, lx, ly, lw, lh, 12, t->panel);
    draw_border_thick(r, lx, ly, lw, lh, app->ftp_panel_focus == 0 ? 2 : 1,
                      app->ftp_panel_focus == 0 ? t->border_active : t->border);
    ui_font_draw_vcenter(r, FONT_UI_22_BOLD, lx + 22, ly + 28, "LOCATIONS", t->accent);

    for (size_t i = 0; i < app->bookmark_count; i++) {
        int ry = ly + 52 + (int)i * 72;
        if (ry + 64 > ly + lh - 8) break;
        bool cur = (app->ftp_panel_focus == 0 && (int)i == app->bookmark_cursor);
        if (cur) draw_focus_card(r, lx + 14, ry, lw - 28, 64, 9, t->btn_active, t->focus_ring, t->focus_ring);
        else fill_rounded(r, lx + 14, ry, lw - 28, 64, 9, t->row_alt);

        ui_font_draw_clipped_vcenter(r, cur ? FONT_UI_22_BOLD : FONT_UI_22,
                                     lx + 28, ry + 21, lw - 220, app->bookmarks[i].label,
                                     app->bookmark_ok[i] ? t->text : t->text_muted);
        ui_font_draw_clipped_vcenter(r, FONT_MONO_20, lx + 28, ry + 46, lw - 220,
                                     app->bookmarks[i].path, cur ? t->text : t->text_dim);

        if (app->bookmark_ok[i] && app->bookmark_disks[i].valid && app->bookmark_disks[i].total_bytes > 0) {
            char fs_buf[32], lbl[48];
            fs_format_size(app->bookmark_disks[i].avail_bytes, fs_buf, sizeof(fs_buf));
            snprintf(lbl, sizeof(lbl), "%s free", fs_buf);
            ui_font_draw_right_vcenter(r, FONT_MONO_20, lx + lw - 26, ry + 22, lbl, cur ? t->text : t->green);
            double used = 1.0 - ((double)app->bookmark_disks[i].avail_bytes / (double)app->bookmark_disks[i].total_bytes);
            SDL_Color bcol = used > 0.90 ? t->red : (used > 0.75 ? t->amber : t->accent);
            draw_progress_bar(r, lx + lw - 166, ry + 40, 140, 10, used, t, bcol);
        } else {
            ui_font_draw_right_vcenter(r, FONT_MONO_20, lx + lw - 26, ry + 32, "unmounted", t->text_muted);
        }
    }

    int rx = lx + lw + 26, rw = mw - 64 - lw - 26;
    fill_rounded(r, rx, ly, rw, lh, 12, t->panel);
    draw_border_thick(r, rx, ly, rw, lh, app->ftp_panel_focus == 1 ? 2 : 1,
                      app->ftp_panel_focus == 1 ? t->border_active : t->border);
    ui_font_draw_vcenter(r, FONT_UI_22_BOLD, rx + 24, ly + 28, "FTP SERVER", t->accent);

    fill_rounded(r, rx + 20, ly + 52, rw - 40, 134, 11, t->header);
    draw_circle_filled(r, rx + 48, ly + 88, 10, app->ftp_stats.running ? t->green : t->amber);
    char hdr[128];
    if (app->ftp_stats.running)
        snprintf(hdr, sizeof(hdr), "ftp://%s:%u", app->ftp_stats.bind_ip, app->ftp_stats.port);
    else
        snprintf(hdr, sizeof(hdr), "Stopped (Port %u)", app->ftp_stats.port);
    ui_font_draw_clipped_vcenter(r, FONT_UI_32_BOLD, rx + 70, ly + 88, rw - 110, hdr, t->text);

    char tx_s[32], rx_s[32], stats[160];
    fs_format_size(app->ftp_stats.bytes_sent, tx_s, sizeof(tx_s));
    fs_format_size(app->ftp_stats.bytes_received, rx_s, sizeof(rx_s));
    snprintf(stats, sizeof(stats), "Active: %d   Total: %llu   TX: %s   RX: %s",
             app->ftp_stats.active_clients, (unsigned long long)app->ftp_stats.total_connections, tx_s, rx_s);
    ui_font_draw_clipped_vcenter(r, FONT_MONO_20, rx + 36, ly + 132, rw - 80, stats, t->text_dim);
    ui_font_draw_vcenter(r, FONT_UI_20, rx + 36, ly + 162,
                         "Anonymous login  |  PASV / PORT / MLSD / REST", t->text_muted);

    const char *btns[3] = {
        app->ftp_stats.running ? "Stop FTP" : "Start FTP",
        "Restart FTP",
        "Refresh",
    };
    int bw = (rw - 40 - 24) / 3;
    for (int i = 0; i < 3; i++) {
        int bx = rx + 20 + i * (bw + 12), by = ly + 206;
        bool cur = (app->ftp_panel_focus == 1 && app->ftp_ctrl_cursor == i);
        if (cur) draw_focus_card(r, bx, by, bw, 52, 10, t->btn_active, t->focus_ring, t->focus_ring);
        else fill_rounded(r, bx, by, bw, 52, 10, t->btn_bg);
        ui_font_draw_centered(r, cur ? FONT_UI_22_BOLD : FONT_UI_22, bx + bw / 2, by + 26, btns[i], t->text);
    }

    int log_y = ly + 278, log_h = lh - 298;
    fill_rounded(r, rx + 20, log_y, rw - 40, log_h, 10, t->bg);
    draw_rect(r, rx + 20, log_y, rw - 40, log_h, t->border);
    ui_font_draw_vcenter(r, FONT_UI_18_BOLD, rx + 36, log_y + 22, "ACTIVITY LOG", t->text_dim);
    fill_rect(r, rx + 28, log_y + 42, rw - 56, 1, t->border);

    int max_lines = (log_h - 56) / 28;
    if (app->ftp_log_count == 0) {
        ui_font_draw_vcenter(r, FONT_MONO_20, rx + 36, log_y + 68, "No FTP events yet.", t->text_muted);
    } else {
        size_t start = app->ftp_log_count > (size_t)max_lines ? app->ftp_log_count - (size_t)max_lines : 0;
        for (size_t i = start; i < app->ftp_log_count; i++) {
            char line[256];
            snprintf(line, sizeof(line), "[%s] %s", app->ftp_logs[i].timestamp, app->ftp_logs[i].message);
            ui_font_draw_clipped_vcenter(r, FONT_MONO_20, rx + 36, log_y + 64 + (int)(i - start) * 28,
                                         rw - 76, line, t->text);
        }
    }
}

static void draw_confirm_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    draw_backdrop(r);
    int mx, my, mw, mh;
    clamp_modal_rect(ox, oy, iw, ih, 760, 340, &mx, &my, &mw, &mh);

    static const UiPromptItem kConfPrompts[] = {
        {GLYPH_DPAD_LR, GLYPH_NONE, "Choose"},
        {GLYPH_CROSS,   GLYPH_NONE, "Confirm"},
        {GLYPH_CIRCLE,  GLYPH_NONE, "Cancel"},
    };
    draw_modal_shell(r, t, mx, my, mw, mh, app->confirm_title, NULL, t->amber,
                     kConfPrompts, sizeof(kConfPrompts) / sizeof(kConfPrompts[0]));

    ui_font_draw_clipped_vcenter(r, FONT_UI_26, mx + 36, my + 122, mw - 72, app->confirm_body, t->text);

    const char *btns[2] = {"Confirm", "Cancel"};
    int bw = (mw - 72 - 24) / 2;
    for (int i = 0; i < 2; i++) {
        int bx = mx + 36 + i * (bw + 24), by = my + mh - 64 - 84;
        bool cur = (app->confirm_cursor == i);
        if (cur) {
            draw_focus_card(r, bx, by, bw, 58, 10, i == 0 ? t->red : t->btn_active, t->focus_ring, t->focus_ring);
        } else {
            fill_rounded(r, bx, by, bw, 58, 10, t->btn_bg);
        }
        ui_font_draw_centered(r, FONT_UI_26_BOLD, bx + bw / 2, by + 29, btns[i], t->text);
    }
}

static void draw_osk_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    draw_backdrop(r);
    int mx, my, mw, mh;
    clamp_modal_rect(ox, oy, iw, ih, 1220, 620, &mx, &my, &mw, &mh);

    static const UiPromptItem kOskPrompts[] = {
        {GLYPH_CROSS,   GLYPH_NONE, "Type"},
        {GLYPH_SQUARE,  GLYPH_NONE, "Backspace"},
        {GLYPH_L1,      GLYPH_NONE, "Shift"},
        {GLYPH_OPTIONS, GLYPH_NONE, "Done"},
        {GLYPH_CIRCLE,  GLYPH_NONE, "Cancel"},
    };
    draw_modal_shell(r, t, mx, my, mw, mh, app->osk.title,
                     app->osk.shift ? "SHIFT ON" : "shift off",
                     app->osk.shift ? t->cyan : t->text_dim,
                     kOskPrompts, sizeof(kOskPrompts) / sizeof(kOskPrompts[0]));

    fill_rounded(r, mx + 32, my + 90, mw - 64, 62, 10, t->bar_track);
    draw_border_thick(r, mx + 32, my + 90, mw - 64, 62, 2, t->accent);
    char shown[300];
    if (app->osk.purpose == OSK_TORBOX_KEY && app->osk.text[0]) {
        size_t l = strlen(app->osk.text);
        if (l > 4) snprintf(shown, sizeof(shown), "************%s_", app->osk.text + l - 4);
        else snprintf(shown, sizeof(shown), "%s_", app->osk.text);
    } else {
        snprintf(shown, sizeof(shown), "%s_", app->osk.text);
    }
    ui_font_draw_clipped_vcenter(r, FONT_MONO_22, mx + 52, my + 121, mw - 104, shown, t->text);

    for (int row = 0; row < osk_row_count(); row++) {
        int cols = osk_col_count(row), gap = 10, row_w = mw - 64;
        int kw = (row_w - gap * (cols - 1)) / cols;
        int ky = my + 174 + row * 72;
        for (int col = 0; col < cols; col++) {
            int kx = mx + 32 + col * (kw + gap);
            bool cur = (row == app->osk.row && col == app->osk.col);
            const char *lbl = osk_key_label(row, col, app->osk.shift);
            if (strcmp(lbl, " ") == 0) lbl = "SPC";
            SDL_Color bg = cur ? t->btn_active : t->btn_bg;
            if (row == 4 && strcmp(lbl, "OK") == 0 && !cur) bg = (SDL_Color){28, 118, 76, 255};
            if (cur) draw_focus_card(r, kx, ky, kw, 60, 9, bg, t->focus_ring, t->focus_ring);
            else fill_rounded(r, kx, ky, kw, 60, 9, bg);
            ui_font_draw_centered(r, row == 4 ? FONT_UI_22_BOLD : FONT_UI_26_BOLD,
                                  kx + kw / 2, ky + 30, lbl, t->text);
        }
    }
}

static void draw_viewer_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    draw_backdrop(r);
    int mx, my, mw, mh;
    clamp_modal_rect(ox, oy, iw, ih, 1700, 900, &mx, &my, &mw, &mh);

    char sz_s[32], hdr[360];
    fs_format_size(app->viewer.total_size, sz_s, sizeof(sz_s));
    snprintf(hdr, sizeof(hdr), "%.180s   (%s%s)", app->viewer.title, sz_s,
             app->viewer.total_size > VIEWER_MAX_BYTES ? ", 64 KB preview" : "");
    char line_badge[64];
    snprintf(line_badge, sizeof(line_badge), "%s  |  Line %zu / %zu",
             app->viewer.hex_mode ? "HEX" : "TEXT",
             app->viewer.total_lines > 0 ? app->viewer.scroll_line + 1 : 0,
             app->viewer.total_lines);

    static const UiPromptItem kViewPrompts[] = {
        {GLYPH_DPAD_UD, GLYPH_NONE, "Scroll"},
        {GLYPH_L2,      GLYPH_R2,   "Page"},
        {GLYPH_SQUARE,  GLYPH_NONE, "Hex / Text"},
        {GLYPH_CIRCLE,  GLYPH_NONE, "Close"},
    };
    draw_modal_shell(r, t, mx, my, mw, mh, hdr, line_badge, t->cyan,
                     kViewPrompts, sizeof(kViewPrompts) / sizeof(kViewPrompts[0]));

    int cx = mx + 32, cy = my + 90, cw = mw - 64, lh = 30;
    int max_lines = (mh - 90 - 64 - 16) / lh;
    if (!app->viewer.buf || app->viewer.len == 0) {
        ui_font_draw_vcenter(r, FONT_MONO_22, cx, cy + 16, "(Empty file)", t->text_dim);
    } else if (app->viewer.hex_mode) {
        for (int row = 0; row < max_lines; row++) {
            size_t off = (app->viewer.scroll_line + (size_t)row) * 16;
            if (off >= app->viewer.len) break;
            char line[160];
            int pos = snprintf(line, sizeof(line), "%08zx  ", off);
            for (size_t b = 0; b < 16; b++) {
                if (off + b < app->viewer.len)
                    pos += snprintf(line + pos, sizeof(line) - (size_t)pos, "%02x ", app->viewer.buf[off + b]);
                else
                    pos += snprintf(line + pos, sizeof(line) - (size_t)pos, "   ");
                if (b == 7) pos += snprintf(line + pos, sizeof(line) - (size_t)pos, " ");
            }
            pos += snprintf(line + pos, sizeof(line) - (size_t)pos, " |");
            for (size_t b = 0; b < 16 && off + b < app->viewer.len; b++) {
                unsigned char ch = app->viewer.buf[off + b];
                line[pos++] = (ch >= 32 && ch < 127) ? (char)ch : '.';
            }
            line[pos++] = '|';
            line[pos] = '\0';
            ui_font_draw_clipped_vcenter(r, FONT_MONO_22, cx, cy + row * lh + lh / 2, cw, line, t->text);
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
                    } else {
                        line[out_p++] = (ch >= 32 && ch < 127) ? (char)ch : '.';
                    }
                }
                line[out_p] = '\0';
                ui_font_draw_clipped_vcenter(r, FONT_MONO_22, cx, cy + drawn * lh + lh / 2, cw, line, t->text);
                drawn++;
            }
            if (i < app->viewer.len && app->viewer.buf[i] == '\n') i++;
            cur_line++;
        }
    }
}

static void draw_image_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    draw_backdrop(r);
    int mx, my, mw, mh;
    clamp_modal_rect(ox, oy, iw, ih, 1700, 920, &mx, &my, &mw, &mh);

    char dims[64];
    snprintf(dims, sizeof(dims), "%dx%d  |  %s", app->img.img_w, app->img.img_h,
             app->img.zoom_100 ? "100%" : "Fit");
    static const UiPromptItem kImgPrompts[] = {
        {GLYPH_SQUARE, GLYPH_NONE, "Fit / 100%"},
        {GLYPH_DPAD,   GLYPH_NONE, "Pan (100%)"},
        {GLYPH_CIRCLE, GLYPH_NONE, "Close"},
    };
    draw_modal_shell(r, t, mx, my, mw, mh, app->img.title, dims, t->cyan,
                     kImgPrompts, sizeof(kImgPrompts) / sizeof(kImgPrompts[0]));

    SDL_Rect vp = {mx + 28, my + 86, mw - 56, mh - 86 - 64 - 16};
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

static void draw_torbox_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    draw_backdrop(r);
    int mx, my, mw, mh;
    clamp_modal_rect(ox, oy, iw, ih, 1600, 840, &mx, &my, &mw, &mh);

    static const UiPromptItem kTbPrompts[] = {
        {GLYPH_L1,       GLYPH_R1,   "Tab"},
        {GLYPH_CROSS,    GLYPH_NONE, "Download / Files"},
        {GLYPH_SQUARE,   GLYPH_NONE, "Download ZIP"},
        {GLYPH_TRIANGLE, GLYPH_NONE, "Refresh"},
        {GLYPH_CIRCLE,   GLYPH_NONE, "Close"},
    };
    draw_modal_shell(r, t, mx, my, mw, mh, "TorBox Cloud Library",
                     app->config.auto_extract ? "AUTO-EXTRACT ON" : "AUTO-EXTRACT OFF",
                     app->config.auto_extract ? t->green : t->text_dim,
                     kTbPrompts, sizeof(kTbPrompts) / sizeof(kTbPrompts[0]));

    // Tab row with flanking L1 / R1 DualSense glyphs
    int tab_yc = my + 112;
    int tx = mx + 32;
    ui_glyph_draw(r, GLYPH_L1, tx, tab_yc);
    tx += ui_glyph_width(GLYPH_L1) + 12;

    const char *tabs[3] = {"Torrents", "Usenet", "WebDL"};
    for (int i = 0; i < 3; i++) {
        bool act = ((int)app->tb.kind == i);
        int tw = 166;
        if (act) draw_focus_card(r, tx, tab_yc - 22, tw, 44, 10, t->btn_active, t->focus_ring, t->focus_ring);
        else fill_rounded(r, tx, tab_yc - 22, tw, 44, 10, t->btn_bg);
        ui_font_draw_centered(r, act ? FONT_UI_22_BOLD : FONT_UI_22, tx + tw / 2, tab_yc, tabs[i],
                              act ? t->text : t->text_dim);
        tx += tw + 12;
    }
    ui_glyph_draw(r, GLYPH_R1, tx, tab_yc);
    tx += ui_glyph_width(GLYPH_R1) + 24;

    char dest_note[280];
    snprintf(dest_note, sizeof(dest_note), "Target: %.180s", app->panes[app->active_pane].cwd);
    ui_font_draw_path_clipped_vcenter(r, FONT_MONO_20, tx, tab_yc, (mx + mw - 32) - tx, dest_note, t->text_dim);

    int ly = my + 148, lh = mh - 148 - 64 - 20;
    fill_rounded(r, mx + 32, ly, mw - 64, lh, 12, t->panel);
    draw_rect(r, mx + 32, ly, mw - 64, lh, t->border);

    if (!app->config.torbox_api_key[0]) {
        ui_font_draw_vcenter(r, FONT_UI_32_BOLD, mx + 72, ly + 100, "TorBox API Key Not Configured", t->amber);
        ui_font_draw_vcenter(r, FONT_UI_26, mx + 72, ly + 158,
                             "Easiest setup: open ps5-init -> TorBox tab -> paste API key -> Sync to PS5.", t->text);
        ui_font_draw_vcenter(r, FONT_UI_22, mx + 72, ly + 206,
                             "Or enter it manually in Settings & Theme -> TorBox API Key.", t->text_dim);
        return;
    }
    if (app->tb.loading) {
        ui_font_draw_vcenter(r, FONT_UI_26, mx + 64, ly + 56, "Loading from TorBox HTTPS API...", t->cyan);
        return;
    }
    if (app->tb.error[0]) {
        ui_font_draw_clipped_vcenter(r, FONT_UI_26, mx + 64, ly + 56, mw - 140, app->tb.error, t->red);
        return;
    }

    const TorboxList *list = &app->tb.lists[app->tb.kind];
    if (list->count == 0) {
        ui_font_draw_vcenter(r, FONT_UI_26, mx + 64, ly + 56,
                             "(No items found)", t->text_dim);
        return;
    }

    if (app->tb.picking_file && app->tb.item_cursor < list->count) {
        const TorboxItem *it = &list->items[app->tb.item_cursor];
        char hdr[320];
        snprintf(hdr, sizeof(hdr), "Pick file from: %.200s", it->name);
        ui_font_draw_clipped_vcenter(r, FONT_UI_22_BOLD, mx + 52, ly + 28, mw - 110, hdr, t->cyan);
        for (size_t i = 0; i < 7 && app->tb.file_scroll + i < it->file_count; i++) {
            size_t idx = app->tb.file_scroll + i;
            const TorboxFile *f = &it->files[idx];
            int ry = ly + 56 + (int)i * 64;
            if (ry + 56 > ly + lh - 10) break;
            bool cur = (idx == app->tb.file_cursor);
            if (cur) draw_focus_card(r, mx + 48, ry, mw - 96, 56, 10, t->btn_active, t->focus_ring, t->focus_ring);
            else fill_rounded(r, mx + 48, ry, mw - 96, 56, 10, t->row_alt);
            char fsz[32];
            fs_format_size(f->size, fsz, sizeof(fsz));
            ui_font_draw_right_vcenter(r, FONT_MONO_20, mx + mw - 72, ry + 28, fsz, cur ? t->text : t->text_dim);
            ui_font_draw_clipped_vcenter(r, cur ? FONT_UI_26_BOLD : FONT_UI_26,
                                         mx + 68, ry + 28, mw - 280,
                                         f->short_name[0] ? f->short_name : f->name, t->text);
        }
    } else {
        for (size_t i = 0; i < 8 && app->tb.item_scroll + i < list->count; i++) {
            size_t idx = app->tb.item_scroll + i;
            const TorboxItem *it = &list->items[idx];
            int ry = ly + 18 + (int)i * 66;
            if (ry + 58 > ly + lh - 8) break;
            bool cur = (idx == app->tb.item_cursor);
            if (cur) draw_focus_card(r, mx + 48, ry, mw - 96, 58, 10, t->btn_active, t->focus_ring, t->focus_ring);
            else fill_rounded(r, mx + 48, ry, mw - 96, 58, 10, t->row_alt);

            char info[64], sz[32];
            fs_format_size(it->size, sz, sizeof(sz));
            if (it->file_count > 1) snprintf(info, sizeof(info), "%s  (%zu files)", sz, it->file_count);
            else snprintf(info, sizeof(info), "%s", sz);
            ui_font_draw_right_vcenter(r, FONT_MONO_20, mx + mw - 72, ry + 29, info, cur ? t->text : t->text_dim);

            char st_lbl[64];
            SDL_Color st_col = it->cached || it->download_finished ? t->green : t->amber;
            if (it->download_finished) snprintf(st_lbl, sizeof(st_lbl), "READY");
            else if (it->cached) snprintf(st_lbl, sizeof(st_lbl), "CACHED");
            else snprintf(st_lbl, sizeof(st_lbl), "%.0f%% %.14s", it->progress * 100.0, it->state[0] ? it->state : "active");
            int sbx = mx + mw - 506;
            fill_rounded(r, sbx, ry + 14, 206, 30, 7, t->header);
            ui_font_draw_centered(r, FONT_UI_18_BOLD, sbx + 103, ry + 29, st_lbl, st_col);

            ui_font_draw_clipped_vcenter(r, cur ? FONT_UI_26_BOLD : FONT_UI_26,
                                         mx + 68, ry + 29, sbx - (mx + 92), it->name, t->text);
        }
    }
}

static void draw_transfers_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    draw_backdrop(r);
    int mx, my, mw, mh;
    clamp_modal_rect(ox, oy, iw, ih, 1520, 780, &mx, &my, &mw, &mh);

    char jbadge[48];
    snprintf(jbadge, sizeof(jbadge), "%d active  |  %d queued", app->jobs_active, app->jobs_queued);
    static const UiPromptItem kTrPrompts[] = {
        {GLYPH_DPAD_UD,  GLYPH_NONE, "Select"},
        {GLYPH_SQUARE,   GLYPH_NONE, "Cancel Job"},
        {GLYPH_TRIANGLE, GLYPH_NONE, "Clear Finished"},
        {GLYPH_CIRCLE,   GLYPH_NONE, "Close"},
    };
    draw_modal_shell(r, t, mx, my, mw, mh, "Transfers & Background Job Queue", jbadge,
                     app->jobs_active > 0 ? t->cyan : t->text_dim,
                     kTrPrompts, sizeof(kTrPrompts) / sizeof(kTrPrompts[0]));

    if (app->job_count == 0) {
        ui_font_draw_vcenter(r, FONT_UI_26, mx + 52, my + 140,
                             "No transfers or background jobs yet.", t->text_dim);
        return;
    }

    for (size_t i = 0; i < 6 && app->transfers_scroll + i < app->job_count; i++) {
        size_t idx = app->transfers_scroll + i;
        const JobInfo *j = &app->job_items[idx];
        int ry = my + 90 + (int)i * 92;
        if (ry + 82 > my + mh - 64 - 8) break;
        bool cur = (idx == app->transfers_cursor);
        if (cur) draw_focus_card(r, mx + 32, ry, mw - 64, 82, 11, t->row_cursor_inactive, t->focus_ring, t->focus_ring);
        else fill_rounded(r, mx + 32, ry, mw - 64, 82, 11, t->panel);

        SDL_Color sc = t->text_dim;
        if (j->state == JOB_RUNNING) sc = t->cyan;
        else if (j->state == JOB_DONE) sc = t->green;
        else if (j->state == JOB_FAILED) sc = t->red;
        else if (j->state == JOB_CANCELLED) sc = t->amber;

        const char *jtype = job_type_label(j->type);
        int tw = ui_font_measure(FONT_UI_18_BOLD, jtype) + 22;
        fill_rounded(r, mx + 54, ry + 14, tw, 28, 7, t->btn_bg);
        ui_font_draw_centered(r, FONT_UI_18_BOLD, mx + 54 + tw / 2, ry + 28, jtype, t->text);

        const char *st_s = job_state_label(j->state);
        ui_font_draw_right_vcenter(r, FONT_UI_22_BOLD, mx + mw - 58, ry + 28, st_s, sc);
        ui_font_draw_clipped_vcenter(r, cur ? FONT_UI_26_BOLD : FONT_UI_26,
                                     mx + 68 + tw, ry + 28, mw - 280 - tw, j->label, t->text);

        if (j->state == JOB_RUNNING && j->bytes_total > 0) {
            double pct = (double)j->bytes_done / (double)j->bytes_total;
            char sp[32], spd[64];
            fs_format_size((uint64_t)j->speed_bps, sp, sizeof(sp));
            if (j->eta_sec >= 0) snprintf(spd, sizeof(spd), "%.0f%%  %s/s  ETA %ds", pct * 100.0, sp, j->eta_sec);
            else snprintf(spd, sizeof(spd), "%.0f%%  %s/s", pct * 100.0, sp);
            int spw = ui_font_measure(FONT_MONO_20, spd);
            int bar_w = 320;
            int bx = mx + mw - 58 - spw - 18 - bar_w;
            draw_progress_bar(r, bx, ry + 51, bar_w, 18, pct, t, t->accent);
            ui_font_draw_right_vcenter(r, FONT_MONO_20, mx + mw - 58, ry + 60, spd, t->cyan);
            ui_font_draw_clipped_vcenter(r, FONT_MONO_20, mx + 54, ry + 60, bx - (mx + 74), j->detail, t->text_dim);
        } else {
            ui_font_draw_clipped_vcenter(r, FONT_MONO_20, mx + 54, ry + 60, mw - 120, j->detail, t->text_dim);
        }
    }
}

static void draw_props_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    draw_backdrop(r);
    int mx, my, mw, mh;
    clamp_modal_rect(ox, oy, iw, ih, 1180, 580, &mx, &my, &mw, &mh);

    static const UiPromptItem kPropPrompts[] = {
        {GLYPH_CROSS,  GLYPH_NONE, "Compute SHA-256"},
        {GLYPH_CIRCLE, GLYPH_NONE, "Close"},
    };
    draw_modal_shell(r, t, mx, my, mw, mh, "File Properties & SHA-256", app->props.type_label, t->cyan,
                     kPropPrompts, sizeof(kPropPrompts) / sizeof(kPropPrompts[0]));

    const struct { const char *k; const char *v; } rows[8] = {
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
        int ry = my + 90 + i * 50;
        if (i % 2 == 0) fill_rounded(r, mx + 28, ry, mw - 56, 44, 8, t->panel);
        ui_font_draw_vcenter(r, FONT_UI_22_BOLD, mx + 46, ry + 22, rows[i].k, t->text_dim);
        ui_font_draw_clipped_vcenter(r, FONT_MONO_20, mx + 236, ry + 22, mw - 284, rows[i].v,
                                     i == 7 ? t->cyan : t->text);
    }
}

static void draw_settings_modal(SDL_Renderer *r, const AppState *app, const UiTheme *t, int ox, int oy, int iw, int ih) {
    draw_backdrop(r);
    int mx, my, mw, mh;
    clamp_modal_rect(ox, oy, iw, ih, 1140, 640, &mx, &my, &mw, &mh);

    static const UiPromptItem kSetPrompts[] = {
        {GLYPH_DPAD_LR, GLYPH_NONE, "Adjust Value"},
        {GLYPH_CROSS,   GLYPH_NONE, "Toggle / Edit"},
        {GLYPH_CIRCLE,  GLYPH_NONE, "Close"},
    };
    draw_modal_shell(r, t, mx, my, mw, mh, "Settings & Theme",
                     app->config.control_api_token[0] ? "API TOKEN ACTIVE" : "NO API TOKEN",
                     app->config.control_api_token[0] ? t->green : t->amber,
                     kSetPrompts, sizeof(kSetPrompts) / sizeof(kSetPrompts[0]));

    char ov[32], theme_val[64], tb[64];
    snprintf(theme_val, sizeof(theme_val), "<  %s  >", t->name);
    snprintf(ov, sizeof(ov), "<  %d px  >", app->config.overscan_px);
    if (app->config.torbox_api_key[0]) {
        size_t l = strlen(app->config.torbox_api_key);
        snprintf(tb, sizeof(tb), "Configured (...%.4s)", l > 4 ? app->config.torbox_api_key + l - 4 : app->config.torbox_api_key);
    } else {
        snprintf(tb, sizeof(tb), "Not set (sync via ps5-init)");
    }

    const struct { const char *k; const char *v; bool is_toggle; bool on; } rows[6] = {
        {"Color Theme",                  theme_val,                        false, false},
        {"TV Overscan Safe-Zone",        ov,                               false, false},
        {"Auto-Extract Archives",        NULL,                             true,  app->config.auto_extract},
        {"Delete Archive After Extract", NULL,                             true,  app->config.delete_archive_after_extract},
        {"Default Download Folder",      app->config.default_download_dir, false, false},
        {"TorBox API Key",               tb,                               false, false},
    };
    for (int i = 0; i < 6; i++) {
        int ry = my + 90 + i * 74;
        int yc = ry + 32;
        bool cur = (i == app->settings_cursor);
        if (cur) draw_focus_card(r, mx + 30, ry, mw - 60, 64, 11, t->btn_active, t->focus_ring, t->focus_ring);
        else fill_rounded(r, mx + 30, ry, mw - 60, 64, 11, t->panel);

        ui_font_draw_vcenter(r, cur ? FONT_UI_26_BOLD : FONT_UI_26, mx + 54, yc, rows[i].k, t->text);
        if (rows[i].is_toggle) {
            const char *tv = rows[i].on ? "ON" : "OFF";
            int pw = 96, px = mx + mw - 56 - pw;
            fill_rounded(r, px, yc - 17, pw, 34, 17, rows[i].on ? (SDL_Color){34, 148, 92, 255} : t->header);
            ui_font_draw_centered(r, FONT_UI_18_BOLD, px + pw / 2, yc, tv,
                                  rows[i].on ? (SDL_Color){248, 255, 250, 255} : t->text_dim);
        } else {
            ui_font_draw_clipped_vcenter(r, FONT_MONO_20, mx + 460, yc, mw - 516, rows[i].v,
                                         cur ? t->text : t->cyan);
        }
    }

    char foot[160];
    snprintf(foot, sizeof(foot), "Config: %.80s   |   Control API :%u",
             app->config.config_path,
             app->api ? control_api_get_port(app->api) : app->config.control_api_port);
    ui_font_draw_clipped_vcenter(r, FONT_MONO_20, mx + 38, my + mh - 64 - 22, mw - 76, foot, t->text_muted);
}

void app_render(SDL_Renderer *r, const AppState *app) {
    const UiTheme *t = ui_get_theme(app->config.theme_id);
    int ov = config_clamp_overscan(app->config.overscan_px);
    int ox = ov, oy = ov, iw = LOGICAL_W - 2 * ov, ih = LOGICAL_H - 2 * ov;

    fill_rect(r, 0, 0, LOGICAL_W, LOGICAL_H, t->bg);
    draw_header(r, app, t, ox, oy, iw);

    int pad_x = 16, gutter = 16;
    int pane_w = (iw - 2 * pad_x - gutter) / 2;
    int pane_y = oy + 100;
    int pane_h = ih - 108 - 100 - 12;

    draw_pane(r, app, t, 0, ox + pad_x, pane_y, pane_w, pane_h);
    draw_pane(r, app, t, 1, ox + pad_x + pane_w + gutter, pane_y, pane_w, pane_h);
    draw_footer(r, app, t, ox, oy, iw, ih);

    switch (app->modal) {
    case MODAL_MENU:       draw_menu_modal(r, app, t, ox, oy, iw, ih); break;
    case MODAL_FTP_PLACES: draw_ftp_places_modal(r, app, t, ox, oy, iw, ih); break;
    case MODAL_CONFIRM:    draw_confirm_modal(r, app, t, ox, oy, iw, ih); break;
    case MODAL_OSK:        draw_osk_modal(r, app, t, ox, oy, iw, ih); break;
    case MODAL_VIEWER:     draw_viewer_modal(r, app, t, ox, oy, iw, ih); break;
    case MODAL_IMAGE:      draw_image_modal(r, app, t, ox, oy, iw, ih); break;
    case MODAL_TORBOX:     draw_torbox_modal(r, app, t, ox, oy, iw, ih); break;
    case MODAL_TRANSFERS:  draw_transfers_modal(r, app, t, ox, oy, iw, ih); break;
    case MODAL_PROPS:      draw_props_modal(r, app, t, ox, oy, iw, ih); break;
    case MODAL_SETTINGS:   draw_settings_modal(r, app, t, ox, oy, iw, ih); break;
    case MODAL_NONE:
    default: break;
    }
}
