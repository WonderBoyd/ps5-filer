#pragma once

#include <SDL2/SDL.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum UiGlyphId {
    GLYPH_NONE = 0,
    GLYPH_CROSS,
    GLYPH_CIRCLE,
    GLYPH_SQUARE,
    GLYPH_TRIANGLE,
    GLYPH_L1,
    GLYPH_R1,
    GLYPH_L2,
    GLYPH_R2,
    GLYPH_OPTIONS,
    GLYPH_DPAD,
    GLYPH_DPAD_LR,
    GLYPH_DPAD_UD,
    GLYPH_COUNT
} UiGlyphId;

typedef struct UiPromptItem {
    UiGlyphId glyph;
    UiGlyphId glyph2;
    const char *label;
} UiPromptItem;

bool ui_glyphs_init(SDL_Renderer *renderer);
void ui_glyphs_shutdown(void);

int ui_glyph_width(UiGlyphId id);
int ui_glyph_height(UiGlyphId id);
void ui_glyph_draw(SDL_Renderer *renderer, UiGlyphId id, int x, int y_center);

int ui_prompt_measure(const UiPromptItem *items, size_t count);
void ui_prompt_draw_bar(SDL_Renderer *renderer,
                        int x,
                        int y_center,
                        int max_w,
                        const UiPromptItem *items,
                        size_t count,
                        SDL_Color label_color,
                        bool center_align);
