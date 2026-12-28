#include "glyphs.h"
#include "font.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct GlyphTex {
    SDL_Texture *tex;
    int w;
    int h;
} GlyphTex;

static GlyphTex g_glyphs[GLYPH_COUNT];
static bool g_ready = false;

static float clamp01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static float cov(float dist) {
    return clamp01(0.5f - dist * 1.15f);
}

static float sd_circle(float px, float py, float cx, float cy, float r) {
    float dx = px - cx;
    float dy = py - cy;
    return sqrtf(dx * dx + dy * dy) - r;
}

static float sd_round_box(float px, float py, float hw, float hh, float r) {
    float qx = fabsf(px) - (hw - r);
    float qy = fabsf(py) - (hh - r);
    float ox = qx > 0.0f ? qx : 0.0f;
    float oy = qy > 0.0f ? qy : 0.0f;
    float inside = fminf(fmaxf(qx, qy), 0.0f);
    return sqrtf(ox * ox + oy * oy) + inside - r;
}

static float sd_segment(float px, float py, float ax, float ay, float bx, float by) {
    float pax = px - ax, pay = py - ay;
    float bax = bx - ax, bay = by - ay;
    float denom = bax * bax + bay * bay;
    float h = (denom > 1e-6f) ? clamp01((pax * bax + pay * bay) / denom) : 0.0f;
    float dx = pax - bax * h;
    float dy = pay - bay * h;
    return sqrtf(dx * dx + dy * dy);
}

static float sd_bumper(float px, float py, float hw, float hh) {
    // Arched-top DualSense shoulder silhouette: larger top radius, tighter bottom corners.
    float arch = 1.6f * (px / hw) * (px / hw);
    float y_adj = py + 0.5f - arch * 0.5f;
    float r = (py < 0.0f) ? 11.5f : 5.0f;
    return sd_round_box(px, y_adj, hw, hh - 0.8f, r);
}

static float sd_trigger(float px, float py, float hw_top, float hw_bot, float hh) {
    // Tapered DualSense trigger shield silhouette: narrower top, wider bottom.
    float t = clamp01((py + hh) / (2.0f * hh));
    float hw = hw_top + (hw_bot - hw_top) * t;
    float r = (py < 0.0f) ? 7.5f : 5.5f;
    return sd_round_box(px, py, hw, hh, r);
}

static float sd_dpad_wedge_right(float lx, float ly) {
    // Pentagon pointing left (toward center), outer flat edge on +x.
    float d_outer = lx - 16.5f;
    float d_sides = fabsf(ly) - 5.2f;
    // Tip at (3.6, 0), shoulders at (9.0, +-5.2)
    // Outward unit normal for diagonal edge (dx=5.4, dy=5.2): (-0.6937, 0.7203)
    float d_diag = -0.6937f * (lx - 3.6f) + 0.7203f * fabsf(ly);
    float d_poly = fmaxf(fmaxf(d_outer, d_sides), d_diag);
    return d_poly - 0.85f;
}

typedef struct RGBAf {
    float r, g, b, a;
} RGBAf;

static RGBAf blend_over(RGBAf dst, float sr, float sg, float sb, float sa) {
    sa = clamp01(sa);
    float out_a = sa + dst.a * (1.0f - sa);
    if (out_a <= 1e-6f) {
        return (RGBAf){0.0f, 0.0f, 0.0f, 0.0f};
    }
    RGBAf out;
    out.r = (sr * sa + dst.r * dst.a * (1.0f - sa)) / out_a;
    out.g = (sg * sa + dst.g * dst.a * (1.0f - sa)) / out_a;
    out.b = (sb * sa + dst.b * dst.a * (1.0f - sa)) / out_a;
    out.a = out_a;
    return out;
}

static void sample_cap_fill(RGBAf *px, float d_body, float t_grad) {
    float sh_a = cov(d_body - 1.1f) * 0.42f;
    *px = blend_over(*px, 2.0f, 5.0f, 12.0f, sh_a);

    float fill_a = cov(d_body);
    float fr = 40.0f + (18.0f - 40.0f) * t_grad;
    float fg = 52.0f + (25.0f - 52.0f) * t_grad;
    float fb = 76.0f + (40.0f - 76.0f) * t_grad;
    *px = blend_over(*px, fr, fg, fb, fill_a);

    float rim_a = cov(fabsf(d_body + 0.85f) - 0.72f) * (0.62f - 0.22f * t_grad);
    *px = blend_over(*px, 218.0f, 230.0f, 248.0f, rim_a);
}

static RGBAf eval_glyph_sample(UiGlyphId id, float px, float py, int w, int h) {
    RGBAf out = {0.0f, 0.0f, 0.0f, 0.0f};
    float cx = (float)w * 0.5f;
    float cy = (float)h * 0.5f;
    float dx = px - cx;
    float dy = py - cy;

    switch (id) {
    case GLYPH_CROSS:
    case GLYPH_CIRCLE:
    case GLYPH_SQUARE:
    case GLYPH_TRIANGLE: {
        float d_cap = sd_circle(px, py, cx, cy - 0.2f, 16.0f);
        float t = clamp01((dy + 16.0f) / 32.0f);
        sample_cap_fill(&out, d_cap, t);

        float stroke_half = 1.72f;
        float d_sym = 100.0f;
        float sr = 255.0f, sg = 255.0f, sb = 255.0f;

        if (id == GLYPH_CROSS) {
            float d1 = sd_segment(dx, dy, -6.2f, -6.2f, 6.2f, 6.2f);
            float d2 = sd_segment(dx, dy, -6.2f, 6.2f, 6.2f, -6.2f);
            d_sym = fminf(d1, d2) - stroke_half;
            sr = 102.0f; sg = 186.0f; sb = 255.0f;
        } else if (id == GLYPH_CIRCLE) {
            d_sym = fabsf(sqrtf(dx * dx + dy * dy) - 7.3f) - stroke_half;
            sr = 255.0f; sg = 106.0f; sb = 118.0f;
        } else if (id == GLYPH_SQUARE) {
            d_sym = fabsf(sd_round_box(dx, dy, 6.4f, 6.4f, 1.0f)) - stroke_half;
            sr = 228.0f; sg = 132.0f; sb = 242.0f;
        } else {
            float d1 = sd_segment(dx, dy, 0.0f, -7.8f, -7.6f, 5.4f);
            float d2 = sd_segment(dx, dy, -7.6f, 5.4f, 7.6f, 5.4f);
            float d3 = sd_segment(dx, dy, 7.6f, 5.4f, 0.0f, -7.8f);
            d_sym = fminf(fminf(d1, d2), d3) - stroke_half;
            sr = 68.0f; sg = 226.0f; sb = 158.0f;
        }

        // Subtle inner drop glow for couch readability
        float halo = cov(d_sym - 1.2f) * 0.22f;
        out = blend_over(out, sr, sg, sb, halo);
        out = blend_over(out, sr, sg, sb, cov(d_sym));
        break;
    }

    case GLYPH_L1:
    case GLYPH_R1: {
        float d_body = sd_bumper(dx, dy, 21.8f, 13.5f);
        float t = clamp01((dy + 13.5f) / 27.0f);
        sample_cap_fill(&out, d_body, t);
        break;
    }

    case GLYPH_L2:
    case GLYPH_R2: {
        float d_body = sd_trigger(dx, dy, 17.5f, 21.5f, 14.2f);
        float t = clamp01((dy + 14.2f) / 28.4f);
        sample_cap_fill(&out, d_body, t);
        break;
    }

    case GLYPH_OPTIONS: {
        float d_body = sd_round_box(dx, dy, 10.6f, 14.8f, 10.6f);
        float t = clamp01((dy + 14.8f) / 29.6f);
        sample_cap_fill(&out, d_body, t);
        float b1 = sd_round_box(dx, dy + 4.8f, 4.6f, 1.0f, 0.9f);
        float b2 = sd_round_box(dx, dy,        4.6f, 1.0f, 0.9f);
        float b3 = sd_round_box(dx, dy - 4.8f, 4.6f, 1.0f, 0.9f);
        float d_bars = fminf(fminf(b1, b2), b3);
        out = blend_over(out, 238.0f, 244.0f, 255.0f, cov(d_bars));
        break;
    }

    case GLYPH_DPAD:
    case GLYPH_DPAD_LR:
    case GLYPH_DPAD_UD: {
        float d_right = sd_dpad_wedge_right(dx, dy);
        float d_left  = sd_dpad_wedge_right(-dx, dy);
        float d_down  = sd_dpad_wedge_right(dy, dx);
        float d_up    = sd_dpad_wedge_right(-dy, dx);

        bool hi_lr = (id == GLYPH_DPAD || id == GLYPH_DPAD_LR);
        bool hi_ud = (id == GLYPH_DPAD || id == GLYPH_DPAD_UD);
        bool accent_lr = (id == GLYPH_DPAD_LR);
        bool accent_ud = (id == GLYPH_DPAD_UD);

        struct { float d; bool hi; bool acc; } wedges[4] = {
            {d_up,    hi_ud, accent_ud},
            {d_down,  hi_ud, accent_ud},
            {d_left,  hi_lr, accent_lr},
            {d_right, hi_lr, accent_lr},
        };
        for (int i = 0; i < 4; i++) {
            float d = wedges[i].d;
            out = blend_over(out, 2.0f, 5.0f, 12.0f, cov(d - 0.9f) * 0.38f);
            if (wedges[i].hi) {
                float r = wedges[i].acc ? 112.0f : 220.0f;
                float g = wedges[i].acc ? 198.0f : 234.0f;
                float b = 255.0f;
                out = blend_over(out, r, g, b, cov(d));
                float rim = cov(fabsf(d + 0.65f) - 0.45f) * 0.35f;
                out = blend_over(out, 255.0f, 255.0f, 255.0f, rim);
            } else {
                out = blend_over(out, 46.0f, 60.0f, 84.0f, cov(d));
                float rim = cov(fabsf(d + 0.65f) - 0.5f) * 0.35f;
                out = blend_over(out, 130.0f, 152.0f, 186.0f, rim);
            }
        }
        break;
    }

    default:
        break;
    }
    return out;
}

static bool build_glyph_tex(SDL_Renderer *renderer, UiGlyphId id, int w, int h) {
    uint32_t *pixels = calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    if (!pixels) return false;

    const int ss = 4;
    const float inv_n = 1.0f / (float)(ss * ss);

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            float acc_r = 0.0f, acc_g = 0.0f, acc_b = 0.0f, acc_a = 0.0f;
            for (int sy = 0; sy < ss; sy++) {
                float py = (float)y + ((float)sy + 0.5f) / (float)ss;
                for (int sx = 0; sx < ss; sx++) {
                    float px = (float)x + ((float)sx + 0.5f) / (float)ss;
                    RGBAf s = eval_glyph_sample(id, px, py, w, h);
                    acc_r += s.r * s.a;
                    acc_g += s.g * s.a;
                    acc_b += s.b * s.a;
                    acc_a += s.a;
                }
            }
            float a = acc_a * inv_n;
            uint32_t px32 = 0;
            if (a > 0.002f) {
                float r = acc_r / acc_a;
                float g = acc_g / acc_a;
                float b = acc_b / acc_a;
                uint32_t ia = (uint32_t)(clamp01(a) * 255.0f + 0.5f);
                uint32_t ir = (uint32_t)(clamp01(r / 255.0f) * 255.0f + 0.5f);
                uint32_t ig = (uint32_t)(clamp01(g / 255.0f) * 255.0f + 0.5f);
                uint32_t ib = (uint32_t)(clamp01(b / 255.0f) * 255.0f + 0.5f);
                px32 = (ia << 24) | (ir << 16) | (ig << 8) | ib;
            }
            pixels[y * w + x] = px32;
        }
    }

    SDL_Texture *tex = SDL_CreateTexture(renderer,
                                         SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STATIC,
                                         w,
                                         h);
    if (!tex) {
        free(pixels);
        return false;
    }
    SDL_UpdateTexture(tex, NULL, pixels, w * (int)sizeof(uint32_t));
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    free(pixels);

    g_glyphs[id].tex = tex;
    g_glyphs[id].w = w;
    g_glyphs[id].h = h;
    return true;
}

bool ui_glyphs_init(SDL_Renderer *renderer) {
    if (g_ready) return true;
    if (!renderer) return false;
    memset(g_glyphs, 0, sizeof(g_glyphs));

    bool ok = true;
    ok &= build_glyph_tex(renderer, GLYPH_CROSS,    36, 36);
    ok &= build_glyph_tex(renderer, GLYPH_CIRCLE,   36, 36);
    ok &= build_glyph_tex(renderer, GLYPH_SQUARE,   36, 36);
    ok &= build_glyph_tex(renderer, GLYPH_TRIANGLE, 36, 36);
    ok &= build_glyph_tex(renderer, GLYPH_L1,       48, 32);
    ok &= build_glyph_tex(renderer, GLYPH_R1,       48, 32);
    ok &= build_glyph_tex(renderer, GLYPH_L2,       48, 34);
    ok &= build_glyph_tex(renderer, GLYPH_R2,       48, 34);
    ok &= build_glyph_tex(renderer, GLYPH_OPTIONS,  32, 36);
    ok &= build_glyph_tex(renderer, GLYPH_DPAD,     38, 38);
    ok &= build_glyph_tex(renderer, GLYPH_DPAD_LR,  38, 38);
    ok &= build_glyph_tex(renderer, GLYPH_DPAD_UD,  38, 38);

    if (!ok) {
        ui_glyphs_shutdown();
        return false;
    }
    g_ready = true;
    return true;
}

void ui_glyphs_shutdown(void) {
    for (int i = 0; i < GLYPH_COUNT; i++) {
        if (g_glyphs[i].tex) {
            SDL_DestroyTexture(g_glyphs[i].tex);
            g_glyphs[i].tex = NULL;
        }
        g_glyphs[i].w = 0;
        g_glyphs[i].h = 0;
    }
    g_ready = false;
}

int ui_glyph_width(UiGlyphId id) {
    if (id <= GLYPH_NONE || id >= GLYPH_COUNT) return 0;
    return g_glyphs[id].w;
}

int ui_glyph_height(UiGlyphId id) {
    if (id <= GLYPH_NONE || id >= GLYPH_COUNT) return 0;
    return g_glyphs[id].h;
}

void ui_glyph_draw(SDL_Renderer *renderer, UiGlyphId id, int x, int y_center) {
    if (!g_ready || !renderer || id <= GLYPH_NONE || id >= GLYPH_COUNT) return;
    const GlyphTex *g = &g_glyphs[id];
    if (!g->tex) return;

    SDL_Rect dst = {x, y_center - (g->h / 2), g->w, g->h};
    SDL_RenderCopy(renderer, g->tex, NULL, &dst);

    const char *lbl = NULL;
    if (id == GLYPH_L1) lbl = "L1";
    else if (id == GLYPH_R1) lbl = "R1";
    else if (id == GLYPH_L2) lbl = "L2";
    else if (id == GLYPH_R2) lbl = "R2";
    if (lbl) {
        ui_font_draw_centered(renderer,
                              FONT_UI_18_BOLD,
                              x + (g->w / 2),
                              y_center + (id == GLYPH_L2 || id == GLYPH_R2 ? 1 : 0),
                              lbl,
                              (SDL_Color){240, 246, 255, 255});
    }
}

int ui_prompt_measure(const UiPromptItem *items, size_t count) {
    if (!items || count == 0) return 0;
    int total = 0;
    for (size_t i = 0; i < count; i++) {
        if (i > 0) total += 28;
        int gw = ui_glyph_width(items[i].glyph);
        if (items[i].glyph2 != GLYPH_NONE) {
            gw += 4 + ui_glyph_width(items[i].glyph2);
        }
        total += gw;
        if (items[i].label && items[i].label[0]) {
            total += 10 + ui_font_measure(FONT_UI_22, items[i].label);
        }
    }
    return total;
}

void ui_prompt_draw_bar(SDL_Renderer *renderer,
                        int x,
                        int y_center,
                        int max_w,
                        const UiPromptItem *items,
                        size_t count,
                        SDL_Color label_color,
                        bool center_align) {
    if (!renderer || !items || count == 0) return;
    int total_w = ui_prompt_measure(items, count);
    int cur_x = x;
    if (center_align && total_w < max_w) {
        cur_x = x + (max_w - total_w) / 2;
    }

    for (size_t i = 0; i < count; i++) {
        int gw = ui_glyph_width(items[i].glyph);
        int g2w = (items[i].glyph2 != GLYPH_NONE) ? (4 + ui_glyph_width(items[i].glyph2)) : 0;
        int lw = (items[i].label && items[i].label[0]) ? (10 + ui_font_measure(FONT_UI_22, items[i].label)) : 0;
        if (max_w > 0 && cur_x + gw + g2w + lw > x + max_w) break;

        ui_glyph_draw(renderer, items[i].glyph, cur_x, y_center);
        cur_x += gw;
        if (items[i].glyph2 != GLYPH_NONE) {
            cur_x += 4;
            ui_glyph_draw(renderer, items[i].glyph2, cur_x, y_center);
            cur_x += ui_glyph_width(items[i].glyph2);
        }
        if (items[i].label && items[i].label[0]) {
            cur_x += 10;
            ui_font_draw_vcenter(renderer, FONT_UI_22, cur_x, y_center, items[i].label, label_color);
            cur_x += ui_font_measure(FONT_UI_22, items[i].label);
        }
        cur_x += 28;
    }
}
