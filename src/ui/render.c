#if !defined(__PROSPERO__) && !defined(__FreeBSD__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "app.h"
#include "font.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

// PS5 dark navy palette
static const SDL_Color COL_BG          = {11, 16, 28, 255};
static const SDL_Color COL_HEADER      = {16, 23, 39, 255};
static const SDL_Color COL_PANEL       = {18, 25, 42, 255};
static const SDL_Color COL_PANEL_HDR   = {23, 33, 54, 255};
static const SDL_Color COL_ROW_ALT     = {22, 31, 50, 255};
static const SDL_Color COL_ROW_CURSOR  = {35, 92, 186, 255};
static const SDL_Color COL_ROW_SEL     = {18, 66, 92, 255};
static const SDL_Color COL_ROW_SEL_CUR = {28, 114, 152, 255};
static const SDL_Color COL_BORDER      = {41, 56, 82, 255};
static const SDL_Color COL_BORDER_ACT  = {58, 140, 255, 255};
static const SDL_Color COL_TEXT        = {234, 241, 252, 255};
static const SDL_Color COL_TEXT_DIM    = {146, 164, 194, 255};
static const SDL_Color COL_ACCENT      = {66, 153, 255, 255};
static const SDL_Color COL_CYAN        = {62, 212, 224, 255};
static const SDL_Color COL_GREEN       = {66, 211, 132, 255};
static const SDL_Color COL_AMBER       = {244, 180, 68, 255};
static const SDL_Color COL_RED         = {240, 88, 96, 255};
static const SDL_Color COL_MODAL_BG    = {17, 24, 40, 255};
static const SDL_Color COL_BTN_BG      = {32, 46, 72, 255};
static const SDL_Color COL_BTN_ACT     = {42, 108, 214, 255};

static const char *const kMenuLabels[MENU_COUNT] = {
    "Copy to Other Pane",
    "Move to Other Pane",
    "Delete Selected",
    "Rename Item",
    "New Folder",
    "Select All Items",
    "Clear Selection",
    "Toggle Hidden Files",
    "Cycle Sort Order",
    "View File (Text / Hex)",
    "Refresh Both Panes",
    "FTP Server & Quick-Jump",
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
        while (span < rad && (rad - span) * (rad - span) + (rad - dy) * (rad - dy) > rad * rad) {
            span++;
        }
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
        while ((dx + 1) * (dx + 1) + dy * dy <= rad * rad) {
            dx++;
        }
        SDL_RenderDrawLine(r, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

static int draw_key_badge(SDL_Renderer *r, int x, int y, const char *glyph, SDL_Color pill, const char *label) {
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
        for (int t = 0; t < 2; t++) {
            SDL_RenderDrawLine(r, cx, y + 9 + t, cx - 8 + t, y + 23);
            SDL_RenderDrawLine(r, cx, y + 9 + t, cx + 8 - t, y + 23);
            SDL_RenderDrawLine(r, cx - 8, y + 23 - t, cx + 8, y + 23 - t);
        }
    } else {
        ui_font_draw(r, FONT_UI_18, gx, y + 6, glyph, white);
    }
    ui_font_draw(r, FONT_UI_18, x + bw + 8, y + 6, label, COL_TEXT_DIM);
    return bw + 8 + ui_font_measure(FONT_UI_18, label) + 26;
}

static void draw_header(SDL_Renderer *r, const AppState *app) {
    fill_rect(r, 0, 0, LOGICAL_W, 88, COL_HEADER);
    fill_rect(r, 0, 86, LOGICAL_W, 2, COL_BORDER);

    // Logo badge
    fill_rounded(r, 24, 18, 52, 52, 12, COL_ACCENT);
    fill_rect(r, 34, 31, 20, 8, (SDL_Color){230, 242, 255, 255});
    fill_rect(r, 34, 37, 32, 20, (SDL_Color){230, 242, 255, 255});
    fill_rect(r, 40, 44, 20, 3, COL_ACCENT);
    fill_rect(r, 40, 50, 20, 3, COL_ACCENT);

    ui_font_draw(r, FONT_UI_32, 90, 18, "PS5Filer", COL_TEXT);
    ui_font_draw(r, FONT_UI_18, 92, 52, app->system_label, COL_TEXT_DIM);

    // Live FTP status pill on the right
    char ftp_text[160];
    SDL_Color dot_col;
    SDL_Color pill_bg;
    SDL_Color pill_border;
    if (app->ftp_stats.running) {
        snprintf(ftp_text, sizeof(ftp_text),
                 "FTP ON   ftp://%s:%u   |   %d client%s",
                 app->ftp_stats.bind_ip,
                 app->ftp_stats.port,
                 app->ftp_stats.active_clients,
                 app->ftp_stats.active_clients == 1 ? "" : "s");
        dot_col = COL_GREEN;
        pill_bg = (SDL_Color){16, 40, 34, 255};
        pill_border = (SDL_Color){42, 130, 90, 255};
    } else {
        snprintf(ftp_text, sizeof(ftp_text), "FTP OFF   (Press Options to configure)");
        dot_col = COL_AMBER;
        pill_bg = (SDL_Color){42, 34, 20, 255};
        pill_border = (SDL_Color){126, 94, 42, 255};
    }

    int tw = ui_font_measure(FONT_MONO_20, ftp_text);
    int pill_w = tw + 60;
    if (pill_w < 320) pill_w = 320;
    if (pill_w > 760) pill_w = 760;
    int px = LOGICAL_W - 24 - pill_w;
    fill_rounded(r, px, 20, pill_w, 48, 12, pill_border);
    fill_rounded(r, px + 2, 22, pill_w - 4, 44, 10, pill_bg);
    draw_circle_filled(r, px + 24, 44, 7, dot_col);
    ui_font_draw_clipped(r, FONT_MONO_20, px + 42, 32, pill_w - 56, ftp_text, COL_TEXT);
}

static void draw_pane(SDL_Renderer *r, const AppState *app, int idx, int x, int y, int w, int h) {
    const PaneState *p = &app->panes[idx];
    bool active = (idx == app->active_pane && app->modal == MODAL_NONE);

    fill_rect(r, x, y, w, h, COL_PANEL);
    fill_rect(r, x, y, w, 92, COL_PANEL_HDR);

    // Path header
    SDL_Color path_col = (idx == app->active_pane) ? COL_TEXT : COL_TEXT_DIM;
    char badge[16];
    snprintf(badge, sizeof(badge), "%s", idx == 0 ? "L" : "R");
    fill_rounded(r, x + 14, y + 14, 30, 30, 7,
                 idx == app->active_pane ? COL_ACCENT : COL_BTN_BG);
    int bw = ui_font_measure(FONT_UI_18, badge);
    ui_font_draw(r, FONT_UI_18, x + 14 + (30 - bw) / 2, y + 18, badge, COL_TEXT);

    char sort_pill[32];
    snprintf(sort_pill, sizeof(sort_pill), "Sort: %s", fs_sort_mode_label(app->sort_mode));
    int sw = ui_font_measure(FONT_UI_18, sort_pill) + 20;
    fill_rounded(r, x + w - 14 - sw, y + 14, sw, 30, 7, COL_BTN_BG);
    ui_font_draw(r, FONT_UI_18, x + w - 14 - sw + 10, y + 18, sort_pill, COL_TEXT_DIM);

    ui_font_draw_path_clipped(r, FONT_UI_22, x + 56, y + 16, w - 82 - sw, p->cwd, path_col);

    // Disk usage bar & metadata line
    size_t sel_count = 0;
    for (size_t i = 0; i < p->list.count; i++) {
        if (!p->list.items[i].is_parent && p->list.items[i].selected) sel_count++;
    }
    char meta[160];
    if (p->disk.valid && p->disk.total_bytes > 0) {
        char free_s[32], total_s[32];
        fs_format_size(p->disk.avail_bytes, free_s, sizeof(free_s));
        fs_format_size(p->disk.total_bytes, total_s, sizeof(total_s));
        if (sel_count > 0) {
            snprintf(meta, sizeof(meta), "%zu items  (%zu selected)   Free: %s / %s",
                     p->list.count, sel_count, free_s, total_s);
        } else {
            snprintf(meta, sizeof(meta), "%zu items   Free: %s / %s",
                     p->list.count, free_s, total_s);
        }
        double used = 1.0 - ((double)p->disk.avail_bytes / (double)p->disk.total_bytes);
        if (used < 0.0) used = 0.0;
        if (used > 1.0) used = 1.0;
        int bar_w = 210;
        int bx = x + w - 14 - bar_w;
        int by = y + 62;
        fill_rounded(r, bx, by, bar_w, 12, 5, (SDL_Color){30, 42, 64, 255});
        SDL_Color bar_col = used > 0.90 ? COL_RED : (used > 0.75 ? COL_AMBER : COL_ACCENT);
        int fw = (int)(used * (double)bar_w);
        if (fw > 4) fill_rounded(r, bx, by, fw, 12, 5, bar_col);
    } else {
        snprintf(meta, sizeof(meta), "%zu items", p->list.count);
    }
    ui_font_draw_clipped(r, FONT_UI_18, x + 16, y + 57, w - 250, meta, COL_TEXT_DIM);

    // Column header row
    int col_y = y + 92;
    fill_rect(r, x, col_y, w, 34, (SDL_Color){15, 22, 36, 255});
    fill_rect(r, x, col_y + 33, w, 1, COL_BORDER);
    int name_x = x + 84;
    int size_col_x = x + w - 255;
    int date_col_x = x + w - 145;
    ui_font_draw(r, FONT_UI_18, name_x, col_y + 7, "Name", COL_TEXT_DIM);
    ui_font_draw(r, FONT_UI_18, size_col_x, col_y + 7, "Size", COL_TEXT_DIM);
    ui_font_draw(r, FONT_UI_18, date_col_x, col_y + 7, "Modified", COL_TEXT_DIM);

    int list_y = col_y + 34;
    int row_h = 44;

    if (p->last_error[0]) {
        ui_font_draw_clipped(r, FONT_UI_22, x + 24, list_y + 24, w - 48, p->last_error, COL_RED);
    } else if (p->list.count == 0) {
        ui_font_draw(r, FONT_UI_22, x + 24, list_y + 24, "(Empty directory)", COL_TEXT_DIM);
    } else {
        for (size_t r_idx = 0; r_idx < VISIBLE_ROWS; r_idx++) {
            size_t item_idx = p->scroll + r_idx;
            if (item_idx >= p->list.count) break;

            const FsEntry *e = &p->list.items[item_idx];
            int ry = list_y + (int)r_idx * row_h;
            bool is_cur = (item_idx == p->cursor);

            SDL_Color row_bg;
            if (is_cur && e->selected && idx == app->active_pane) row_bg = COL_ROW_SEL_CUR;
            else if (is_cur && idx == app->active_pane) row_bg = COL_ROW_CURSOR;
            else if (e->selected) row_bg = COL_ROW_SEL;
            else if (is_cur) row_bg = (SDL_Color){28, 44, 72, 255};
            else if (r_idx % 2 == 1) row_bg = COL_ROW_ALT;
            else row_bg = COL_PANEL;

            fill_rect(r, x + 2, ry, w - 12, row_h, row_bg);

            // Selection marker
            if (e->selected) {
                fill_rounded(r, x + 10, ry + 11, 20, 22, 4, COL_CYAN);
                SDL_Color chk = {8, 22, 32, 255};
                set_color(r, chk);
                SDL_RenderDrawLine(r, x + 14, ry + 22, x + 18, ry + 26);
                SDL_RenderDrawLine(r, x + 14, ry + 23, x + 18, ry + 27);
                SDL_RenderDrawLine(r, x + 18, ry + 26, x + 26, ry + 17);
                SDL_RenderDrawLine(r, x + 18, ry + 27, x + 26, ry + 18);
            }

            // Type badge
            const char *tag = "FILE";
            SDL_Color tag_col = (SDL_Color){56, 72, 98, 255};
            if (e->is_parent) {
                tag = "UP";
                tag_col = (SDL_Color){72, 86, 120, 255};
            } else if (e->is_symlink) {
                tag = "LNK";
                tag_col = (SDL_Color){132, 84, 188, 255};
            } else if (e->is_dir) {
                tag = "DIR";
                tag_col = (SDL_Color){42, 118, 212, 255};
            }
            fill_rounded(r, x + 36, ry + 10, 40, 24, 5, tag_col);
            int tag_w = ui_font_measure(FONT_MONO_17, tag);
            ui_font_draw(r, FONT_MONO_17, x + 36 + (40 - tag_w) / 2, ry + 13, tag,
                         (SDL_Color){245, 249, 255, 255});

            // Name
            int max_name_w = size_col_x - name_x - 14;
            SDL_Color name_col = e->is_dir ? (SDL_Color){236, 244, 255, 255} : COL_TEXT;
            ui_font_draw_clipped(r, FONT_UI_22, name_x, ry + 10, max_name_w, e->name, name_col);

            // Size
            if (!e->is_dir) {
                char sz_buf[32];
                fs_format_size(e->size, sz_buf, sizeof(sz_buf));
                ui_font_draw(r, FONT_MONO_17, size_col_x, ry + 13, sz_buf,
                             is_cur && idx == app->active_pane ? COL_TEXT : COL_TEXT_DIM);
            } else {
                ui_font_draw(r, FONT_MONO_17, size_col_x, ry + 13, "<DIR>",
                             is_cur && idx == app->active_pane ? COL_TEXT : COL_TEXT_DIM);
            }

            // Date
            if (!e->is_parent && e->mtime > 0) {
                struct tm tmv;
                localtime_r(&e->mtime, &tmv);
                char dbuf[32];
                strftime(dbuf, sizeof(dbuf), "%Y-%m-%d", &tmv);
                ui_font_draw(r, FONT_MONO_17, date_col_x, ry + 13, dbuf,
                             is_cur && idx == app->active_pane ? COL_TEXT : COL_TEXT_DIM);
            }
        }

        // Scrollbar
        if (p->list.count > VISIBLE_ROWS) {
            int track_h = VISIBLE_ROWS * row_h;
            int tx = x + w - 9;
            fill_rect(r, tx, list_y + 2, 5, track_h - 4, (SDL_Color){28, 38, 58, 255});
            int thumb_h = (int)(((double)VISIBLE_ROWS / (double)p->list.count) * track_h);
            if (thumb_h < 28) thumb_h = 28;
            int max_scroll = (int)(p->list.count - VISIBLE_ROWS);
            int thumb_y = list_y + 2 + (int)(((double)p->scroll / (double)max_scroll) * (track_h - 4 - thumb_h));
            fill_rounded(r, tx, thumb_y, 5, thumb_h, 2, COL_ACCENT);
        }
    }

    draw_border_thick(r, x, y, w, h, active ? 3 : 1, active ? COL_BORDER_ACT : COL_BORDER);
}

static void draw_footer(SDL_Renderer *r, const AppState *app) {
    int fy = LOGICAL_H - 90;
    fill_rect(r, 0, fy, LOGICAL_W, 90, COL_HEADER);
    fill_rect(r, 0, fy, LOGICAL_W, 2, COL_BORDER);

    // Upper status line
    if (app->status_msg[0]) {
        SDL_Color scol = app->status_is_error ? COL_RED : COL_GREEN;
        draw_circle_filled(r, 34, fy + 22, 6, scol);
        ui_font_draw_clipped(r, FONT_UI_22, 50, fy + 10, LOGICAL_W - 80,
                             app->status_msg, app->status_is_error ? COL_RED : COL_TEXT);
    } else {
        ui_font_draw(r, FONT_UI_18, 28, fy + 12,
                     "Dual-pane ready  |  FTP changes auto-refresh both panes",
                     COL_TEXT_DIM);
    }

    // Bottom controller legend
    int lx = 26;
    int ly = fy + 48;
    lx += draw_key_badge(r, lx, ly, "X", (SDL_Color){42, 118, 214, 255}, "Open");
    lx += draw_key_badge(r, lx, ly, "O", (SDL_Color){210, 72, 86, 255}, "Up / Back");
    lx += draw_key_badge(r, lx, ly, "[]", (SDL_Color){168, 86, 178, 255}, "Select");
    lx += draw_key_badge(r, lx, ly, "/\\", (SDL_Color){44, 158, 126, 255}, "Actions");
    lx += draw_key_badge(r, lx, ly, "L1/R1", (SDL_Color){68, 84, 114, 255}, "Switch Pane");
    lx += draw_key_badge(r, lx, ly, "L2/R2", (SDL_Color){68, 84, 114, 255}, "Page");
    lx += draw_key_badge(r, lx, ly, "OPT", (SDL_Color){68, 84, 114, 255}, "FTP & Places");
    (void)lx;
}

static void draw_backdrop(SDL_Renderer *r) {
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    fill_rect(r, 0, 0, LOGICAL_W, LOGICAL_H, (SDL_Color){4, 8, 16, 185});
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
}

static void draw_menu_modal(SDL_Renderer *r, const AppState *app) {
    draw_backdrop(r);
    int mw = 540;
    int mh = 78 + MENU_COUNT * 48 + 30;
    int mx = (LOGICAL_W - mw) / 2;
    int my = (LOGICAL_H - mh) / 2;

    fill_rounded(r, mx, my, mw, mh, 16, COL_MODAL_BG);
    draw_border_thick(r, mx, my, mw, mh, 2, COL_BORDER_ACT);

    ui_font_draw(r, FONT_UI_26, mx + 28, my + 22, "Actions", COL_TEXT);
    fill_rect(r, mx + 24, my + 60, mw - 48, 2, COL_BORDER);

    for (int i = 0; i < MENU_COUNT; i++) {
        int ry = my + 74 + i * 48;
        bool cur = (i == app->menu_cursor);
        if (cur) {
            fill_rounded(r, mx + 20, ry, mw - 40, 42, 8, COL_BTN_ACT);
        }
        SDL_Color tc = (i == MENU_EXIT) ? (cur ? COL_TEXT : COL_RED) : (cur ? COL_TEXT : COL_TEXT_DIM);
        if (i == MENU_DELETE && !cur) tc = COL_AMBER;
        ui_font_draw(r, FONT_UI_22, mx + 38, ry + 9, kMenuLabels[i], tc);
    }
}

static void draw_ftp_places_modal(SDL_Renderer *r, const AppState *app) {
    draw_backdrop(r);
    int mw = 1480;
    int mh = 780;
    int mx = (LOGICAL_W - mw) / 2;
    int my = (LOGICAL_H - mh) / 2;

    fill_rounded(r, mx, my, mw, mh, 16, COL_MODAL_BG);
    draw_border_thick(r, mx, my, mw, mh, 2, COL_BORDER_ACT);

    ui_font_draw(r, FONT_UI_26, mx + 32, my + 24, "Storage Quick-Jump & FTP Server", COL_TEXT);
    const char *ftp_hint = "[L1/R1] Switch Column   [Square] Toggle FTP   [O] Close";
    int fhw = ui_font_measure(FONT_UI_18, ftp_hint);
    ui_font_draw(r, FONT_UI_18, mx + mw - 32 - fhw, my + 30, ftp_hint, COL_TEXT_DIM);
    fill_rect(r, mx + 28, my + 68, mw - 56, 2, COL_BORDER);

    // Left column: bookmarks
    int lx = mx + 32;
    int ly = my + 88;
    int lw = 560;
    int lh = mh - 122;
    fill_rounded(r, lx, ly, lw, lh, 12, COL_PANEL);
    draw_border_thick(r, lx, ly, lw, lh, app->ftp_panel_focus == 0 ? 2 : 1,
                      app->ftp_panel_focus == 0 ? COL_BORDER_ACT : COL_BORDER);
    ui_font_draw(r, FONT_UI_22, lx + 20, ly + 16, "Locations", COL_ACCENT);

    for (size_t i = 0; i < app->bookmark_count; i++) {
        int ry = ly + 56 + (int)i * 64;
        bool cur = (app->ftp_panel_focus == 0 && (int)i == app->bookmark_cursor);
        fill_rounded(r, lx + 14, ry, lw - 28, 56, 8,
                     cur ? COL_BTN_ACT : (SDL_Color){22, 31, 48, 255});
        ui_font_draw(r, FONT_UI_22, lx + 28, ry + 7, app->bookmarks[i].label,
                     app->bookmark_ok[i] ? COL_TEXT : COL_TEXT_DIM);
        ui_font_draw_clipped(r, FONT_MONO_17, lx + 28, ry + 32, lw - 210,
                             app->bookmarks[i].path, COL_TEXT_DIM);
        if (app->bookmark_ok[i] && app->bookmark_disks[i].valid) {
            char fs_buf[32];
            fs_format_size(app->bookmark_disks[i].avail_bytes, fs_buf, sizeof(fs_buf));
            char free_lbl[48];
            snprintf(free_lbl, sizeof(free_lbl), "%s free", fs_buf);
            int fw = ui_font_measure(FONT_MONO_17, free_lbl);
            ui_font_draw(r, FONT_MONO_17, lx + lw - 28 - fw, ry + 20, free_lbl, COL_GREEN);
        } else {
            const char *na = "unmounted";
            int fw = ui_font_measure(FONT_MONO_17, na);
            ui_font_draw(r, FONT_MONO_17, lx + lw - 28 - fw, ry + 20, na, COL_TEXT_DIM);
        }
    }

    // Right column: FTP server controls & logs
    int rx = lx + lw + 28;
    int rw = mw - 64 - lw - 28;
    fill_rounded(r, rx, ly, rw, lh, 12, COL_PANEL);
    draw_border_thick(r, rx, ly, rw, lh, app->ftp_panel_focus == 1 ? 2 : 1,
                      app->ftp_panel_focus == 1 ? COL_BORDER_ACT : COL_BORDER);
    ui_font_draw(r, FONT_UI_22, rx + 24, ly + 16, "FTP Server", COL_ACCENT);

    // Status card
    fill_rounded(r, rx + 20, ly + 56, rw - 40, 128, 10, (SDL_Color){14, 20, 34, 255});
    draw_circle_filled(r, rx + 46, ly + 88, 9, app->ftp_stats.running ? COL_GREEN : COL_AMBER);
    char hdr[128];
    if (app->ftp_stats.running) {
        snprintf(hdr, sizeof(hdr), "RUNNING  -  ftp://%s:%u",
                 app->ftp_stats.bind_ip, app->ftp_stats.port);
    } else {
        snprintf(hdr, sizeof(hdr), "STOPPED  -  Port %u configured", app->ftp_stats.port);
    }
    ui_font_draw_clipped(r, FONT_UI_26, rx + 68, ly + 73, rw - 110, hdr, COL_TEXT);

    char tx_s[32], rx_s[32], stats_line[160];
    fs_format_size(app->ftp_stats.bytes_sent, tx_s, sizeof(tx_s));
    fs_format_size(app->ftp_stats.bytes_received, rx_s, sizeof(rx_s));
    snprintf(stats_line, sizeof(stats_line),
             "Active clients: %d    Total conns: %llu    TX: %s    RX: %s",
             app->ftp_stats.active_clients,
             (unsigned long long)app->ftp_stats.total_connections,
             tx_s, rx_s);
    ui_font_draw_clipped(r, FONT_MONO_17, rx + 36, ly + 122, rw - 80, stats_line, COL_TEXT_DIM);

    ui_font_draw(r, FONT_UI_18, rx + 36, ly + 150,
                 "Login: anonymous (any user/pass accepted)  |  PASV / PORT / MLSD / REST",
                 COL_TEXT_DIM);

    // Control buttons
    const char *btn_labels[3] = {
        app->ftp_stats.running ? "Stop FTP Server" : "Start FTP Server",
        "Restart FTP Server",
        "Refresh Status",
    };
    int bw = (rw - 40 - 24) / 3;
    for (int i = 0; i < 3; i++) {
        int bx = rx + 20 + i * (bw + 12);
        int by = ly + 202;
        bool cur = (app->ftp_panel_focus == 1 && app->ftp_ctrl_cursor == i);
        SDL_Color bg = cur ? COL_BTN_ACT : COL_BTN_BG;
        fill_rounded(r, bx, by, bw, 48, 8, bg);
        int tw = ui_font_measure(FONT_UI_22, btn_labels[i]);
        ui_font_draw(r, FONT_UI_22, bx + (bw - tw) / 2, by + 11, btn_labels[i], COL_TEXT);
    }

    // Activity log
    int log_y = ly + 272;
    int log_h = lh - 294;
    fill_rounded(r, rx + 20, log_y, rw - 40, log_h, 10, (SDL_Color){10, 15, 25, 255});
    draw_rect(r, rx + 20, log_y, rw - 40, log_h, COL_BORDER);
    ui_font_draw(r, FONT_UI_18, rx + 34, log_y + 12, "Activity Log", COL_TEXT_DIM);
    fill_rect(r, rx + 28, log_y + 38, rw - 56, 1, COL_BORDER);

    int max_lines = (log_h - 52) / 24;
    if (app->ftp_log_count == 0) {
        ui_font_draw(r, FONT_MONO_17, rx + 34, log_y + 52, "No FTP events yet.", COL_TEXT_DIM);
    } else {
        size_t start = app->ftp_log_count > (size_t)max_lines
            ? app->ftp_log_count - (size_t)max_lines
            : 0;
        for (size_t i = start; i < app->ftp_log_count; i++) {
            int row_y = log_y + 48 + (int)(i - start) * 24;
            char line[256];
            snprintf(line, sizeof(line), "[%s] %s",
                     app->ftp_logs[i].timestamp, app->ftp_logs[i].message);
            ui_font_draw_clipped(r, FONT_MONO_17, rx + 34, row_y, rw - 72, line, COL_TEXT);
        }
    }
}

static void draw_confirm_modal(SDL_Renderer *r, const AppState *app) {
    draw_backdrop(r);
    int mw = 700;
    int mh = 270;
    int mx = (LOGICAL_W - mw) / 2;
    int my = (LOGICAL_H - mh) / 2;

    fill_rounded(r, mx, my, mw, mh, 16, COL_MODAL_BG);
    draw_border_thick(r, mx, my, mw, mh, 2, COL_AMBER);

    ui_font_draw(r, FONT_UI_26, mx + 32, my + 28, app->confirm_title, COL_AMBER);
    ui_font_draw_clipped(r, FONT_UI_22, mx + 32, my + 90, mw - 64, app->confirm_body, COL_TEXT);

    const char *btns[2] = {"Confirm", "Cancel"};
    for (int i = 0; i < 2; i++) {
        int bx = mx + 32 + i * 332;
        int by = my + 186;
        bool cur = (app->confirm_cursor == i);
        SDL_Color bg = cur ? (i == 0 ? COL_RED : COL_BTN_ACT) : COL_BTN_BG;
        fill_rounded(r, bx, by, 304, 52, 8, bg);
        int tw = ui_font_measure(FONT_UI_22, btns[i]);
        ui_font_draw(r, FONT_UI_22, bx + (304 - tw) / 2, by + 13, btns[i], COL_TEXT);
    }
}

static void draw_osk_modal(SDL_Renderer *r, const AppState *app) {
    draw_backdrop(r);
    int mw = 1120;
    int mh = 540;
    int mx = (LOGICAL_W - mw) / 2;
    int my = (LOGICAL_H - mh) / 2;

    fill_rounded(r, mx, my, mw, mh, 16, COL_MODAL_BG);
    draw_border_thick(r, mx, my, mw, mh, 2, COL_BORDER_ACT);

    ui_font_draw(r, FONT_UI_26, mx + 32, my + 22, app->osk.title, COL_TEXT);
    const char *osk_hint = "[L1] Shift   [Square] Backspace   [OPT] Done";
    int ohw = ui_font_measure(FONT_UI_18, osk_hint);
    ui_font_draw(r, FONT_UI_18, mx + mw - 32 - ohw, my + 28, osk_hint, COL_TEXT_DIM);

    // Input box
    fill_rounded(r, mx + 32, my + 68, mw - 64, 58, 10, (SDL_Color){10, 15, 25, 255});
    draw_border_thick(r, mx + 32, my + 68, mw - 64, 58, 2, COL_ACCENT);
    char shown[300];
    snprintf(shown, sizeof(shown), "%s_", app->osk.text);
    ui_font_draw_clipped(r, FONT_MONO_20, mx + 52, my + 86, mw - 104, shown, COL_TEXT);

    // Key rows
    int start_y = my + 150;
    for (int row = 0; row < osk_row_count(); row++) {
        int cols = osk_col_count(row);
        int gap = 10;
        int row_w = mw - 64;
        int kw = (row_w - gap * (cols - 1)) / cols;
        int ky = start_y + row * 70;
        for (int col = 0; col < cols; col++) {
            int kx = mx + 32 + col * (kw + gap);
            bool cur = (row == app->osk.row && col == app->osk.col);
            const char *lbl = osk_key_label(row, col, app->osk.shift);
            if (strcmp(lbl, " ") == 0) lbl = "SPC";
            SDL_Color bg = cur ? COL_BTN_ACT : COL_BTN_BG;
            if (row == 4 && strcmp(lbl, "OK") == 0 && !cur) bg = (SDL_Color){28, 112, 72, 255};
            fill_rounded(r, kx, ky, kw, 56, 8, bg);
            if (cur) draw_border_thick(r, kx, ky, kw, 56, 2, COL_CYAN);
            int tw = ui_font_measure(FONT_UI_22, lbl);
            ui_font_draw(r, FONT_UI_22, kx + (kw - tw) / 2, ky + 15, lbl, COL_TEXT);
        }
    }
}

static void draw_viewer_modal(SDL_Renderer *r, const AppState *app) {
    draw_backdrop(r);
    int mw = 1660;
    int mh = 860;
    int mx = (LOGICAL_W - mw) / 2;
    int my = (LOGICAL_H - mh) / 2;

    fill_rounded(r, mx, my, mw, mh, 16, COL_MODAL_BG);
    draw_border_thick(r, mx, my, mw, mh, 2, COL_BORDER_ACT);

    char sz_s[32], hdr[360];
    fs_format_size(app->viewer.total_size, sz_s, sizeof(sz_s));
    snprintf(hdr, sizeof(hdr), "%s   (%s, %s mode%s)",
             app->viewer.title,
             sz_s,
             app->viewer.hex_mode ? "HEX" : "TEXT",
             app->viewer.total_size > VIEWER_MAX_BYTES ? ", preview 64 KB" : "");
    const char *vhint = "[Square] Hex/Text   [L2/R2] Page   [O] Close";
    int vhw = ui_font_measure(FONT_UI_18, vhint);
    ui_font_draw_clipped(r, FONT_UI_26, mx + 28, my + 20, mw - 84 - vhw, hdr, COL_TEXT);
    ui_font_draw(r, FONT_UI_18, mx + mw - 28 - vhw, my + 26, vhint, COL_TEXT_DIM);

    fill_rect(r, mx + 24, my + 64, mw - 48, 2, COL_BORDER);

    int content_x = mx + 28;
    int content_y = my + 82;
    int content_w = mw - 56;
    int line_h = 26;
    int max_lines = (mh - 134) / line_h;

    if (!app->viewer.buf || app->viewer.len == 0) {
        ui_font_draw(r, FONT_MONO_20, content_x, content_y, "(Empty file)", COL_TEXT_DIM);
    } else if (app->viewer.hex_mode) {
        for (int row = 0; row < max_lines; row++) {
            size_t line_idx = app->viewer.scroll_line + (size_t)row;
            size_t off = line_idx * 16;
            if (off >= app->viewer.len) break;
            char line[160];
            int pos = snprintf(line, sizeof(line), "%08zx  ", off);
            for (size_t b = 0; b < 16; b++) {
                if (off + b < app->viewer.len) {
                    pos += snprintf(line + pos, sizeof(line) - (size_t)pos, "%02x ", app->viewer.buf[off + b]);
                } else {
                    pos += snprintf(line + pos, sizeof(line) - (size_t)pos, "   ");
                }
                if (b == 7) pos += snprintf(line + pos, sizeof(line) - (size_t)pos, " ");
            }
            pos += snprintf(line + pos, sizeof(line) - (size_t)pos, " |");
            for (size_t b = 0; b < 16 && off + b < app->viewer.len; b++) {
                unsigned char ch = app->viewer.buf[off + b];
                line[pos++] = (ch >= 32 && ch < 127) ? (char)ch : '.';
            }
            line[pos++] = '|';
            line[pos] = '\0';
            ui_font_draw_clipped(r, FONT_MONO_20, content_x, content_y + row * line_h,
                                 content_w, line, COL_TEXT);
        }
    } else {
        size_t cur_line = 0;
        size_t i = 0;
        int drawn = 0;
        while (i < app->viewer.len && drawn < max_lines) {
            size_t line_start = i;
            while (i < app->viewer.len && app->viewer.buf[i] != '\n') {
                i++;
            }
            if (cur_line >= app->viewer.scroll_line) {
                char line[512];
                size_t l = i - line_start;
                if (l >= sizeof(line)) l = sizeof(line) - 1;
                size_t out_p = 0;
                for (size_t k = 0; k < l && out_p < sizeof(line) - 4; k++) {
                    unsigned char ch = app->viewer.buf[line_start + k];
                    if (ch == '\r') continue;
                    if (ch == '\t') {
                        for (int s = 0; s < 4 && out_p < sizeof(line) - 1; s++) line[out_p++] = ' ';
                    } else if (ch >= 32 && ch < 127) {
                        line[out_p++] = (char)ch;
                    } else {
                        line[out_p++] = '.';
                    }
                }
                line[out_p] = '\0';
                ui_font_draw_clipped(r, FONT_MONO_20, content_x, content_y + drawn * line_h,
                                     content_w, line, COL_TEXT);
                drawn++;
            }
            if (i < app->viewer.len && app->viewer.buf[i] == '\n') i++;
            cur_line++;
        }
    }

    char foot[96];
    snprintf(foot, sizeof(foot), "Line %zu / %zu",
             app->viewer.total_lines > 0 ? app->viewer.scroll_line + 1 : 0,
             app->viewer.total_lines);
    ui_font_draw(r, FONT_MONO_17, mx + 28, my + mh - 36, foot, COL_TEXT_DIM);
}

void app_render(SDL_Renderer *r, const AppState *app) {
    fill_rect(r, 0, 0, LOGICAL_W, LOGICAL_H, COL_BG);
    draw_header(r, app);

    int pad_x = 20;
    int gutter = 18;
    int pane_w = (LOGICAL_W - 2 * pad_x - gutter) / 2;
    int pane_y = 104;
    int pane_h = LOGICAL_H - 90 - pane_y - 14;

    draw_pane(r, app, 0, pad_x, pane_y, pane_w, pane_h);
    draw_pane(r, app, 1, pad_x + pane_w + gutter, pane_y, pane_w, pane_h);

    draw_footer(r, app);

    switch (app->modal) {
    case MODAL_MENU:
        draw_menu_modal(r, app);
        break;
    case MODAL_FTP_PLACES:
        draw_ftp_places_modal(r, app);
        break;
    case MODAL_CONFIRM:
        draw_confirm_modal(r, app);
        break;
    case MODAL_OSK:
        draw_osk_modal(r, app);
        break;
    case MODAL_VIEWER:
        draw_viewer_modal(r, app);
        break;
    case MODAL_NONE:
    default:
        break;
    }
}
