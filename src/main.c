#include <stdio.h>
#include <SDL2/SDL.h>

#include "embedded_font_sans.h"
#include "embedded_font_mono.h"

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;
    printf("PS5Filer scaffold (sans=%zu bytes, mono=%zu bytes)\n",
           g_font_sans_data_len, g_font_mono_data_len);
    if (SDL_Init(SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Quit();
    return 0;
}
