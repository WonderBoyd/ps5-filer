#include "font.h"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "embedded_font_mono.h"
#include "embedded_font_sans.h"
#include "embedded_font_sans_bold.h"

#define GLYPH_FIRST 32
#define GLYPH_LAST  126
#define GLYPH_COUNT (GLYPH_LAST - GLYPH_FIRST + 1)

typedef struct Glyph {
    SDL_Texture *tex;
    int width;
    int height;
    int bearing_x;
    int bearing_y;
    int advance;
} Glyph;

typedef struct FontBucket {
    int px_size;
    int ascender;
    int cap_height;
    int line_height;
    Glyph glyphs[GLYPH_COUNT];
} FontBucket;

typedef enum FontFaceKind {
    FACE_SANS = 0,
    FACE_SANS_BOLD,
    FACE_MONO,
} FontFaceKind;

typedef struct FontSpec {
    FontFaceKind face_kind;
    int px_size;
} FontSpec;

static const FontSpec kFontSpecs[FONT_COUNT] = {
    {FACE_SANS_BOLD, 18}, // FONT_UI_18_BOLD
    {FACE_SANS,      20}, // FONT_UI_20
    {FACE_SANS,      22}, // FONT_UI_22
    {FACE_SANS_BOLD, 22}, // FONT_UI_22_BOLD
    {FACE_SANS,      26}, // FONT_UI_26
    {FACE_SANS_BOLD, 26}, // FONT_UI_26_BOLD
    {FACE_SANS_BOLD, 32}, // FONT_UI_32_BOLD
    {FACE_SANS_BOLD, 36}, // FONT_UI_36_BOLD
    {FACE_MONO,      20}, // FONT_MONO_20
    {FACE_MONO,      22}, // FONT_MONO_22
};

static FT_Library g_ft = NULL;
static FT_Face g_face_sans = NULL;
static FT_Face g_face_sans_bold = NULL;
static FT_Face g_face_mono = NULL;
static FontBucket g_buckets[FONT_COUNT];
static bool g_initialized = false;

static bool build_bucket(SDL_Renderer *renderer, FT_Face face, FontBucket *bucket, int px_size) {
    memset(bucket, 0, sizeof(*bucket));
    bucket->px_size = px_size;

    if (FT_Set_Pixel_Sizes(face, 0, (FT_UInt)px_size) != 0) {
        return false;
    }

    bucket->ascender = (int)(face->size->metrics.ascender >> 6);
    bucket->line_height = (int)(face->size->metrics.height >> 6);
    if (bucket->line_height <= 0) {
        bucket->line_height = px_size + 4;
    }

    for (int ch = GLYPH_FIRST; ch <= GLYPH_LAST; ch++) {
        if (FT_Load_Char(face, (FT_ULong)ch, FT_LOAD_RENDER) != 0) {
            continue;
        }
        FT_GlyphSlot slot = face->glyph;
        Glyph *g = &bucket->glyphs[ch - GLYPH_FIRST];
        g->width = (int)slot->bitmap.width;
        g->height = (int)slot->bitmap.rows;
        g->bearing_x = slot->bitmap_left;
        g->bearing_y = slot->bitmap_top;
        g->advance = (int)(slot->advance.x >> 6);

        if (g->width > 0 && g->height > 0 && slot->bitmap.buffer != NULL) {
            size_t count = (size_t)g->width * (size_t)g->height;
            uint32_t *rgba = malloc(count * sizeof(uint32_t));
            if (!rgba) {
                continue;
            }
            for (int row = 0; row < g->height; row++) {
                const uint8_t *src = slot->bitmap.buffer + row * slot->bitmap.pitch;
                for (int col = 0; col < g->width; col++) {
                    uint8_t a = src[col];
                    rgba[row * g->width + col] = ((uint32_t)a << 24) | 0x00FFFFFFu;
                }
            }
            SDL_Texture *tex = SDL_CreateTexture(renderer,
                                                 SDL_PIXELFORMAT_ARGB8888,
                                                 SDL_TEXTUREACCESS_STATIC,
                                                 g->width,
                                                 g->height);
            if (tex) {
                SDL_UpdateTexture(tex, NULL, rgba, g->width * (int)sizeof(uint32_t));
                SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
                g->tex = tex;
            }
            free(rgba);
        }
    }

    int cap = bucket->glyphs['H' - GLYPH_FIRST].bearing_y;
    if (cap <= 0) {
        cap = (int)(px_size * 0.72f);
    }
    bucket->cap_height = cap;
    return true;
}

bool ui_font_init(SDL_Renderer *renderer) {
    if (g_initialized) {
        return true;
    }
    if (!renderer) {
        return false;
    }
    if (FT_Init_FreeType(&g_ft) != 0) {
        fprintf(stderr, "[font] FT_Init_FreeType failed\n");
        return false;
    }
    if (FT_New_Memory_Face(g_ft,
                           g_font_sans_data,
                           (FT_Long)g_font_sans_data_len,
                           0,
                           &g_face_sans) != 0) {
        fprintf(stderr, "[font] Failed to load embedded sans font\n");
        ui_font_shutdown();
        return false;
    }
    if (FT_New_Memory_Face(g_ft,
                           g_font_sans_bold_data,
                           (FT_Long)g_font_sans_bold_data_len,
                           0,
                           &g_face_sans_bold) != 0) {
        fprintf(stderr, "[font] Failed to load embedded bold sans font\n");
        ui_font_shutdown();
        return false;
    }
    if (FT_New_Memory_Face(g_ft,
                           g_font_mono_data,
                           (FT_Long)g_font_mono_data_len,
                           0,
                           &g_face_mono) != 0) {
        fprintf(stderr, "[font] Failed to load embedded mono font\n");
        ui_font_shutdown();
        return false;
    }

    for (int i = 0; i < FONT_COUNT; i++) {
        FT_Face face = g_face_sans;
        if (kFontSpecs[i].face_kind == FACE_SANS_BOLD) face = g_face_sans_bold;
        else if (kFontSpecs[i].face_kind == FACE_MONO) face = g_face_mono;
        if (!build_bucket(renderer, face, &g_buckets[i], kFontSpecs[i].px_size)) {
            fprintf(stderr, "[font] Failed to build bucket %d\n", i);
            ui_font_shutdown();
            return false;
        }
    }

    g_initialized = true;
    return true;
}

void ui_font_shutdown(void) {
    for (int i = 0; i < FONT_COUNT; i++) {
        for (int j = 0; j < GLYPH_COUNT; j++) {
            if (g_buckets[i].glyphs[j].tex) {
                SDL_DestroyTexture(g_buckets[i].glyphs[j].tex);
                g_buckets[i].glyphs[j].tex = NULL;
            }
        }
        memset(&g_buckets[i], 0, sizeof(g_buckets[i]));
    }
    if (g_face_sans) {
        FT_Done_Face(g_face_sans);
        g_face_sans = NULL;
    }
    if (g_face_sans_bold) {
        FT_Done_Face(g_face_sans_bold);
        g_face_sans_bold = NULL;
    }
    if (g_face_mono) {
        FT_Done_Face(g_face_mono);
        g_face_mono = NULL;
    }
    if (g_ft) {
        FT_Done_FreeType(g_ft);
        g_ft = NULL;
    }
    g_initialized = false;
}

static const Glyph *get_glyph(const FontBucket *b, char c) {
    unsigned char uc = (unsigned char)c;
    if (uc < GLYPH_FIRST || uc > GLYPH_LAST) {
        uc = '?';
    }
    return &b->glyphs[uc - GLYPH_FIRST];
}

int ui_font_line_height(UiFontId id) {
    if (!g_initialized || id < 0 || id >= FONT_COUNT) {
        return 22;
    }
    return g_buckets[id].line_height;
}

int ui_font_cap_height(UiFontId id) {
    if (!g_initialized || id < 0 || id >= FONT_COUNT) {
        return 14;
    }
    return g_buckets[id].cap_height;
}

static int vcenter_top_y(UiFontId id, int y_center) {
    if (!g_initialized || id < 0 || id >= FONT_COUNT) {
        return y_center - 10;
    }
    const FontBucket *b = &g_buckets[id];
    return y_center + ((b->cap_height + 1) / 2) - b->ascender;
}

int ui_font_measure(UiFontId id, const char *text) {
    if (!g_initialized || !text || id < 0 || id >= FONT_COUNT) {
        return 0;
    }
    const FontBucket *b = &g_buckets[id];
    int width = 0;
    for (const char *p = text; *p; p++) {
        width += get_glyph(b, *p)->advance;
    }
    return width;
}

void ui_font_draw(SDL_Renderer *renderer,
                  UiFontId id,
                  int x,
                  int y,
                  const char *text,
                  SDL_Color color) {
    if (!g_initialized || !renderer || !text || id < 0 || id >= FONT_COUNT) {
        return;
    }
    const FontBucket *b = &g_buckets[id];
    int pen_x = x;
    int baseline_y = y + b->ascender;

    for (const char *p = text; *p; p++) {
        const Glyph *g = get_glyph(b, *p);
        if (g->tex) {
            SDL_SetTextureColorMod(g->tex, color.r, color.g, color.b);
            SDL_SetTextureAlphaMod(g->tex, color.a);
            SDL_Rect dst = {
                pen_x + g->bearing_x,
                baseline_y - g->bearing_y,
                g->width,
                g->height,
            };
            SDL_RenderCopy(renderer, g->tex, NULL, &dst);
        }
        pen_x += g->advance;
    }
}

void ui_font_draw_clipped(SDL_Renderer *renderer,
                          UiFontId id,
                          int x,
                          int y,
                          int max_width,
                          const char *text,
                          SDL_Color color) {
    if (!text || max_width <= 0) {
        return;
    }
    if (ui_font_measure(id, text) <= max_width) {
        ui_font_draw(renderer, id, x, y, text, color);
        return;
    }

    const char *ell = "...";
    int ell_w = ui_font_measure(id, ell);
    if (ell_w >= max_width) {
        return;
    }

    char buf[512];
    size_t len = strlen(text);
    if (len >= sizeof(buf) - 4) {
        len = sizeof(buf) - 4;
    }

    const FontBucket *b = &g_buckets[id];
    int w = 0;
    size_t keep = 0;
    while (keep < len) {
        int adv = get_glyph(b, text[keep])->advance;
        if (w + adv + ell_w > max_width) {
            break;
        }
        w += adv;
        keep++;
    }
    memcpy(buf, text, keep);
    memcpy(buf + keep, ell, 4);
    ui_font_draw(renderer, id, x, y, buf, color);
}

void ui_font_draw_path_clipped(SDL_Renderer *renderer,
                               UiFontId id,
                               int x,
                               int y,
                               int max_width,
                               const char *path,
                               SDL_Color color) {
    if (!path || max_width <= 0) {
        return;
    }
    if (ui_font_measure(id, path) <= max_width) {
        ui_font_draw(renderer, id, x, y, path, color);
        return;
    }

    const char *ell = "...";
    int ell_w = ui_font_measure(id, ell);
    if (ell_w >= max_width) {
        return;
    }

    size_t len = strlen(path);
    const FontBucket *b = &g_buckets[id];
    int w = 0;
    size_t start = len;
    while (start > 0) {
        int adv = get_glyph(b, path[start - 1])->advance;
        if (w + adv + ell_w > max_width) {
            break;
        }
        w += adv;
        start--;
    }

    char buf[512];
    size_t tail_len = len - start;
    if (tail_len >= sizeof(buf) - 4) {
        tail_len = sizeof(buf) - 4;
    }
    memcpy(buf, ell, 3);
    memcpy(buf + 3, path + start, tail_len);
    buf[3 + tail_len] = '\0';
    ui_font_draw(renderer, id, x, y, buf, color);
}

void ui_font_draw_vcenter(SDL_Renderer *renderer,
                          UiFontId id,
                          int x,
                          int y_center,
                          const char *text,
                          SDL_Color color) {
    ui_font_draw(renderer, id, x, vcenter_top_y(id, y_center), text, color);
}

void ui_font_draw_clipped_vcenter(SDL_Renderer *renderer,
                                  UiFontId id,
                                  int x,
                                  int y_center,
                                  int max_width,
                                  const char *text,
                                  SDL_Color color) {
    ui_font_draw_clipped(renderer, id, x, vcenter_top_y(id, y_center), max_width, text, color);
}

void ui_font_draw_path_clipped_vcenter(SDL_Renderer *renderer,
                                       UiFontId id,
                                       int x,
                                       int y_center,
                                       int max_width,
                                       const char *path,
                                       SDL_Color color) {
    ui_font_draw_path_clipped(renderer, id, x, vcenter_top_y(id, y_center), max_width, path, color);
}

void ui_font_draw_right_vcenter(SDL_Renderer *renderer,
                                UiFontId id,
                                int right_x,
                                int y_center,
                                const char *text,
                                SDL_Color color) {
    int w = ui_font_measure(id, text);
    ui_font_draw_vcenter(renderer, id, right_x - w, y_center, text, color);
}

void ui_font_draw_centered(SDL_Renderer *renderer,
                           UiFontId id,
                           int cx,
                           int y_center,
                           const char *text,
                           SDL_Color color) {
    int w = ui_font_measure(id, text);
    ui_font_draw_vcenter(renderer, id, cx - (w / 2), y_center, text, color);
}
