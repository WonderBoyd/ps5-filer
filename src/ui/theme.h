#pragma once

#include <SDL2/SDL.h>

typedef struct UiTheme {
    const char *name;
    SDL_Color bg;
    SDL_Color header;
    SDL_Color panel;
    SDL_Color panel_hdr;
    SDL_Color row_alt;
    SDL_Color row_cursor;
    SDL_Color row_sel;
    SDL_Color row_sel_cur;
    SDL_Color row_cursor_inactive;
    SDL_Color border;
    SDL_Color border_active;
    SDL_Color focus_ring;
    SDL_Color bar_track;
    SDL_Color text;
    SDL_Color text_dim;
    SDL_Color text_muted;
    SDL_Color accent;
    SDL_Color cyan;
    SDL_Color green;
    SDL_Color amber;
    SDL_Color red;
    SDL_Color modal_bg;
    SDL_Color btn_bg;
    SDL_Color btn_active;
} UiTheme;

static inline const UiTheme *ui_get_theme(int theme_id) {
    static const UiTheme kThemes[3] = {
        {
            .name = "Midnight Blue",
            .bg = {10, 15, 27, 255},
            .header = {15, 22, 38, 255},
            .panel = {17, 25, 42, 255},
            .panel_hdr = {22, 32, 54, 255},
            .row_alt = {21, 30, 50, 255},
            .row_cursor = {34, 92, 188, 255},
            .row_sel = {18, 66, 92, 255},
            .row_sel_cur = {28, 114, 152, 255},
            .row_cursor_inactive = {28, 44, 72, 255},
            .border = {40, 56, 82, 255},
            .border_active = {58, 140, 255, 255},
            .focus_ring = {164, 216, 255, 255},
            .bar_track = {11, 17, 29, 255},
            .text = {234, 241, 252, 255},
            .text_dim = {166, 184, 214, 255},
            .text_muted = {118, 136, 168, 255},
            .accent = {66, 153, 255, 255},
            .cyan = {62, 212, 224, 255},
            .green = {66, 211, 132, 255},
            .amber = {244, 180, 68, 255},
            .red = {240, 88, 96, 255},
            .modal_bg = {16, 23, 39, 255},
            .btn_bg = {31, 45, 71, 255},
            .btn_active = {42, 108, 214, 255},
        },
        {
            .name = "OLED Pure Black",
            .bg = {0, 0, 0, 255},
            .header = {8, 10, 14, 255},
            .panel = {10, 12, 17, 255},
            .panel_hdr = {15, 19, 26, 255},
            .row_alt = {14, 17, 24, 255},
            .row_cursor = {22, 86, 172, 255},
            .row_sel = {10, 54, 74, 255},
            .row_sel_cur = {18, 98, 132, 255},
            .row_cursor_inactive = {22, 28, 38, 255},
            .border = {36, 42, 54, 255},
            .border_active = {74, 166, 255, 255},
            .focus_ring = {186, 228, 255, 255},
            .bar_track = {20, 24, 34, 255},
            .text = {242, 246, 252, 255},
            .text_dim = {168, 178, 196, 255},
            .text_muted = {116, 126, 144, 255},
            .accent = {74, 166, 255, 255},
            .cyan = {68, 224, 236, 255},
            .green = {72, 220, 136, 255},
            .amber = {248, 186, 72, 255},
            .red = {246, 94, 102, 255},
            .modal_bg = {9, 11, 16, 255},
            .btn_bg = {24, 29, 38, 255},
            .btn_active = {30, 104, 206, 255},
        },
        {
            .name = "Classic Gray",
            .bg = {32, 35, 42, 255},
            .header = {42, 46, 54, 255},
            .panel = {48, 52, 62, 255},
            .panel_hdr = {58, 63, 74, 255},
            .row_alt = {54, 58, 69, 255},
            .row_cursor = {68, 108, 158, 255},
            .row_sel = {46, 86, 98, 255},
            .row_sel_cur = {62, 120, 136, 255},
            .row_cursor_inactive = {66, 71, 82, 255},
            .border = {82, 88, 102, 255},
            .border_active = {132, 174, 226, 255},
            .focus_ring = {214, 232, 252, 255},
            .bar_track = {32, 36, 44, 255},
            .text = {238, 240, 244, 255},
            .text_dim = {188, 194, 206, 255},
            .text_muted = {142, 148, 160, 255},
            .accent = {122, 168, 224, 255},
            .cyan = {98, 206, 214, 255},
            .green = {92, 208, 140, 255},
            .amber = {236, 186, 90, 255},
            .red = {228, 102, 108, 255},
            .modal_bg = {44, 48, 56, 255},
            .btn_bg = {66, 72, 84, 255},
            .btn_active = {78, 124, 182, 255},
        },
    };
    if (theme_id < 0 || theme_id > 2) return &kThemes[0];
    return &kThemes[theme_id];
}
