#include <SDL2/SDL.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/platform.h"
#include "ui/app.h"
#include "ui/font.h"
#include "ui/glyphs.h"
#include "ui/input.h"

static bool save_screenshot(SDL_Renderer *renderer, const char *path) {
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormat(0, LOGICAL_W, LOGICAL_H, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!surf) return false;
    if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_ARGB8888, surf->pixels, surf->pitch) != 0) {
        SDL_FreeSurface(surf);
        return false;
    }
    bool ok = (SDL_SaveBMP(surf, path) == 0);
    SDL_FreeSurface(surf);
    return ok;
}

int main(int argc, char *argv[]) {
    const char *override_root = NULL;
    const char *config_path = NULL;
    const char *screenshot_path = NULL;
    const char *screenshot_scene = "main";
    uint16_t ftp_port = 2121;
    uint16_t control_port = 0; // 0 = use config (default 8131)
    bool port_explicit = false;
    bool start_ftp = true;
    bool start_control_api = true;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--root") == 0 && i + 1 < argc) {
            override_root = argv[++i];
        } else if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            config_path = argv[++i];
        } else if (strcmp(argv[i], "--ftp-port") == 0 && i + 1 < argc) {
            int p = atoi(argv[++i]);
            if (p >= 0 && p <= 65535) { ftp_port = (uint16_t)p; port_explicit = true; }
        } else if (strcmp(argv[i], "--control-port") == 0 && i + 1 < argc) {
            int p = atoi(argv[++i]);
            if (p >= 0 && p <= 65535) control_port = (uint16_t)p;
        } else if (strcmp(argv[i], "--no-ftp") == 0) {
            start_ftp = false;
        } else if (strcmp(argv[i], "--no-control-api") == 0) {
            start_control_api = false;
        } else if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            screenshot_path = argv[++i];
        } else if (strcmp(argv[i], "--screenshot-scene") == 0 && i + 1 < argc) {
            screenshot_scene = argv[++i];
        }
    }

    platform_init();

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    bool is_ps5 = platform_is_ps5();
    int win_w = (is_ps5 || screenshot_path) ? LOGICAL_W : 1280;
    int win_h = (is_ps5 || screenshot_path) ? LOGICAL_H : 720;
    Uint32 win_flags = is_ps5 ? SDL_WINDOW_FULLSCREEN : (SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);

    SDL_Window *window = SDL_CreateWindow("PS5Filer", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                          win_w, win_h, win_flags);
    if (!window) {
        SDL_Quit();
        return 1;
    }

    Uint32 ren_flags = is_ps5
        ? (SDL_RENDERER_SOFTWARE | SDL_RENDERER_PRESENTVSYNC)
        : (SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_Renderer *renderer = SDL_CreateRenderer(window, -1, ren_flags);
    if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer) {
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    SDL_RenderSetLogicalSize(renderer, LOGICAL_W, LOGICAL_H);
    if (!ui_font_init(renderer)) {
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    if (!ui_glyphs_init(renderer)) {
        ui_font_shutdown();
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    InputState input;
    input_init(&input);

    AppState app;
    app_init(&app, renderer, override_root, config_path, ftp_port, !port_explicit, start_ftp, control_port, start_control_api);

    int exit_code = 0;
    if (screenshot_path) {
        app_setup_screenshot_scene(&app, renderer, screenshot_scene, SDL_GetTicks());
        app_render(renderer, &app);
        SDL_RenderPresent(renderer);
        if (!save_screenshot(renderer, screenshot_path)) exit_code = 1;
    } else {
        bool text_active = false;
        while (app.running) {
            uint32_t now_ms = SDL_GetTicks();
            bool want_text = (app.modal == MODAL_OSK);
            if (want_text != text_active) {
                if (want_text) SDL_StartTextInput(); else SDL_StopTextInput();
                text_active = want_text;
            }
            SDL_Event ev;
            while (SDL_PollEvent(&ev)) {
                if (ev.type == SDL_TEXTINPUT && app.modal == MODAL_OSK) {
                    app_handle_text_input(&app, ev.text.text);
                    continue;
                }
                if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_BACKSPACE && app.modal == MODAL_OSK) {
                    app_handle_osk_backspace(&app);
                    continue;
                }
                UiAction act = input_translate_event(&input, &ev, app.modal == MODAL_OSK, now_ms);
                if (act != ACT_NONE) app_handle_action(&app, renderer, act, now_ms);
            }
            UiAction rep = input_poll_repeat(&input, now_ms);
            if (rep != ACT_NONE) app_handle_action(&app, renderer, rep, now_ms);
            app_update(&app, renderer, now_ms);
            app_render(renderer, &app);
            SDL_RenderPresent(renderer);
            SDL_Delay(16);
        }
    }

    app_shutdown(&app);
    input_shutdown(&input);
    ui_glyphs_shutdown();
    ui_font_shutdown();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return exit_code;
}
