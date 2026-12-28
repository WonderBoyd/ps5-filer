#pragma once

#include <SDL2/SDL.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum UiFontId {
    FONT_UI_18 = 0,
    FONT_UI_22,
    FONT_UI_26,
    FONT_UI_32,
    FONT_MONO_17,
    FONT_MONO_20,
    FONT_COUNT
} UiFontId;

bool ui_font_init(SDL_Renderer *renderer);
void ui_font_shutdown(void);

int ui_font_line_height(UiFontId id);
int ui_font_measure(UiFontId id, const char *text);
void ui_font_draw(SDL_Renderer *renderer,
                  UiFontId id,
                  int x,
                  int y,
                  const char *text,
                  SDL_Color color);
void ui_font_draw_clipped(SDL_Renderer *renderer,
                          UiFontId id,
                          int x,
                          int y,
                          int max_width,
                          const char *text,
                          SDL_Color color);
void ui_font_draw_path_clipped(SDL_Renderer *renderer,
                               UiFontId id,
                               int x,
                               int y,
                               int max_width,
                               const char *path,
                               SDL_Color color);
