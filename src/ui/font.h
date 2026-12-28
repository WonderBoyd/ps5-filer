#pragma once

#include <SDL2/SDL.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum UiFontId {
    FONT_UI_18_BOLD = 0,
    FONT_UI_20,
    FONT_UI_22,
    FONT_UI_22_BOLD,
    FONT_UI_26,
    FONT_UI_26_BOLD,
    FONT_UI_32_BOLD,
    FONT_UI_36_BOLD,
    FONT_MONO_20,
    FONT_MONO_22,
    FONT_COUNT
} UiFontId;

bool ui_font_init(SDL_Renderer *renderer);
void ui_font_shutdown(void);

int ui_font_line_height(UiFontId id);
int ui_font_cap_height(UiFontId id);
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

void ui_font_draw_vcenter(SDL_Renderer *renderer,
                          UiFontId id,
                          int x,
                          int y_center,
                          const char *text,
                          SDL_Color color);
void ui_font_draw_clipped_vcenter(SDL_Renderer *renderer,
                                  UiFontId id,
                                  int x,
                                  int y_center,
                                  int max_width,
                                  const char *text,
                                  SDL_Color color);
void ui_font_draw_path_clipped_vcenter(SDL_Renderer *renderer,
                                       UiFontId id,
                                       int x,
                                       int y_center,
                                       int max_width,
                                       const char *path,
                                       SDL_Color color);
void ui_font_draw_right_vcenter(SDL_Renderer *renderer,
                                UiFontId id,
                                int right_x,
                                int y_center,
                                const char *text,
                                SDL_Color color);
void ui_font_draw_centered(SDL_Renderer *renderer,
                           UiFontId id,
                           int cx,
                           int y_center,
                           const char *text,
                           SDL_Color color);
