#pragma once

#include <SDL2/SDL.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum UiAction {
    ACT_NONE = 0,
    ACT_UP,
    ACT_DOWN,
    ACT_LEFT,
    ACT_RIGHT,
    ACT_PAGE_UP,
    ACT_PAGE_DOWN,
    ACT_CONFIRM,
    ACT_BACK,
    ACT_MARK,
    ACT_MENU,
    ACT_L1,
    ACT_R1,
    ACT_SWITCH_PANE,
    ACT_OPTIONS,
    ACT_TOGGLE_FTP,
    ACT_QUIT,
} UiAction;

typedef struct InputState {
    SDL_GameController *controllers[4];
    UiAction held_dir;
    uint32_t next_repeat_ms;
    bool l2_down;
    bool r2_down;
    int stick_x_dir;
    int stick_y_dir;
    bool dpad_up;
    bool dpad_down;
    bool dpad_left;
    bool dpad_right;
    bool key_up;
    bool key_down;
    bool key_left;
    bool key_right;
} InputState;

void input_init(InputState *in);
void input_shutdown(InputState *in);
UiAction input_translate_event(InputState *in, const SDL_Event *ev, bool text_mode, uint32_t now_ms);
UiAction input_poll_repeat(InputState *in, uint32_t now_ms);
