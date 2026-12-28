#include "input.h"

#include <string.h>

#define STICK_DEADZONE   12000
#define TRIGGER_THRESH   16000
#define REPEAT_DELAY_MS  350
#define REPEAT_RATE_MS   70

static void open_controller_idx(InputState *in, int device_index) {
    if (!SDL_IsGameController(device_index)) {
        return;
    }
    SDL_GameController *gc = SDL_GameControllerOpen(device_index);
    if (!gc) {
        return;
    }
    SDL_JoystickID jid = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gc));
    for (int i = 0; i < 4; i++) {
        if (in->controllers[i]) {
            SDL_JoystickID existing = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(in->controllers[i]));
            if (existing == jid) {
                SDL_GameControllerClose(gc);
                return;
            }
        }
    }
    for (int i = 0; i < 4; i++) {
        if (!in->controllers[i]) {
            in->controllers[i] = gc;
            return;
        }
    }
    SDL_GameControllerClose(gc);
}

static void close_controller_id(InputState *in, SDL_JoystickID jid) {
    for (int i = 0; i < 4; i++) {
        if (in->controllers[i]) {
            SDL_JoystickID existing = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(in->controllers[i]));
            if (existing == jid) {
                SDL_GameControllerClose(in->controllers[i]);
                in->controllers[i] = NULL;
                return;
            }
        }
    }
}

void input_init(InputState *in) {
    memset(in, 0, sizeof(*in));
    int num = SDL_NumJoysticks();
    for (int i = 0; i < num; i++) {
        open_controller_idx(in, i);
    }
}

void input_shutdown(InputState *in) {
    for (int i = 0; i < 4; i++) {
        if (in->controllers[i]) {
            SDL_GameControllerClose(in->controllers[i]);
            in->controllers[i] = NULL;
        }
    }
}

static UiAction current_held_dir(const InputState *in) {
    if (in->dpad_up || in->key_up || in->stick_y_dir < 0) return ACT_UP;
    if (in->dpad_down || in->key_down || in->stick_y_dir > 0) return ACT_DOWN;
    if (in->dpad_left || in->key_left || in->stick_x_dir < 0) return ACT_LEFT;
    if (in->dpad_right || in->key_right || in->stick_x_dir > 0) return ACT_RIGHT;
    return ACT_NONE;
}

static void sync_repeat(InputState *in, UiAction prev_dir, uint32_t now_ms) {
    UiAction cur = current_held_dir(in);
    if (cur == ACT_NONE) {
        in->held_dir = ACT_NONE;
        in->next_repeat_ms = 0;
    } else if (cur != prev_dir) {
        in->held_dir = cur;
        in->next_repeat_ms = now_ms + REPEAT_DELAY_MS;
    }
}

UiAction input_translate_event(InputState *in, const SDL_Event *ev, bool text_mode, uint32_t now_ms) {
    UiAction prev_dir = current_held_dir(in);
    UiAction act = ACT_NONE;

    switch (ev->type) {
    case SDL_QUIT:
        return ACT_QUIT;

    case SDL_CONTROLLERDEVICEADDED:
        open_controller_idx(in, ev->cdevice.which);
        return ACT_NONE;

    case SDL_CONTROLLERDEVICEREMOVED:
        close_controller_id(in, ev->cdevice.which);
        return ACT_NONE;

    case SDL_CONTROLLERBUTTONDOWN:
        switch (ev->cbutton.button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
            in->dpad_up = true;
            act = ACT_UP;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            in->dpad_down = true;
            act = ACT_DOWN;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            in->dpad_left = true;
            act = ACT_LEFT;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            in->dpad_right = true;
            act = ACT_RIGHT;
            break;
        case SDL_CONTROLLER_BUTTON_A:
            return ACT_CONFIRM; // Cross
        case SDL_CONTROLLER_BUTTON_B:
            return ACT_BACK; // Circle
        case SDL_CONTROLLER_BUTTON_X:
            return ACT_MARK; // Square
        case SDL_CONTROLLER_BUTTON_Y:
            return ACT_MENU; // Triangle
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
            return ACT_L1; // L1
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
            return ACT_R1; // R1
        case SDL_CONTROLLER_BUTTON_START:
            return ACT_OPTIONS; // Options
        default:
            break;
        }
        sync_repeat(in, prev_dir, now_ms);
        return act;

    case SDL_CONTROLLERBUTTONUP:
        switch (ev->cbutton.button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP:    in->dpad_up = false; break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:  in->dpad_down = false; break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  in->dpad_left = false; break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: in->dpad_right = false; break;
        default: break;
        }
        sync_repeat(in, prev_dir, now_ms);
        return ACT_NONE;

    case SDL_CONTROLLERAXISMOTION:
        if (ev->caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) {
            int nd = (ev->caxis.value < -STICK_DEADZONE) ? -1 :
                     (ev->caxis.value > STICK_DEADZONE) ? 1 : 0;
            if (nd != in->stick_x_dir) {
                in->stick_x_dir = nd;
                if (nd < 0) act = ACT_LEFT;
                else if (nd > 0) act = ACT_RIGHT;
            }
            sync_repeat(in, prev_dir, now_ms);
            return act;
        } else if (ev->caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) {
            int nd = (ev->caxis.value < -STICK_DEADZONE) ? -1 :
                     (ev->caxis.value > STICK_DEADZONE) ? 1 : 0;
            if (nd != in->stick_y_dir) {
                in->stick_y_dir = nd;
                if (nd < 0) act = ACT_UP;
                else if (nd > 0) act = ACT_DOWN;
            }
            sync_repeat(in, prev_dir, now_ms);
            return act;
        } else if (ev->caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) {
            bool down = ev->caxis.value > TRIGGER_THRESH;
            if (down && !in->l2_down) {
                in->l2_down = true;
                return ACT_PAGE_UP;
            }
            in->l2_down = down;
            return ACT_NONE;
        } else if (ev->caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
            bool down = ev->caxis.value > TRIGGER_THRESH;
            if (down && !in->r2_down) {
                in->r2_down = true;
                return ACT_PAGE_DOWN;
            }
            in->r2_down = down;
            return ACT_NONE;
        }
        return ACT_NONE;

    case SDL_KEYDOWN:
        if (ev->key.repeat) {
            return ACT_NONE;
        }
        switch (ev->key.keysym.sym) {
        case SDLK_UP:
            in->key_up = true;
            act = ACT_UP;
            break;
        case SDLK_DOWN:
            in->key_down = true;
            act = ACT_DOWN;
            break;
        case SDLK_LEFT:
            in->key_left = true;
            act = ACT_LEFT;
            break;
        case SDLK_RIGHT:
            in->key_right = true;
            act = ACT_RIGHT;
            break;
        case SDLK_PAGEUP:
            return ACT_PAGE_UP;
        case SDLK_PAGEDOWN:
            return ACT_PAGE_DOWN;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            return ACT_CONFIRM;
        case SDLK_ESCAPE:
            return ACT_BACK;
        case SDLK_BACKSPACE:
            return text_mode ? ACT_NONE : ACT_BACK;
        case SDLK_LEFTBRACKET:
            return text_mode ? ACT_NONE : ACT_L1;
        case SDLK_RIGHTBRACKET:
            return text_mode ? ACT_NONE : ACT_R1;
        case SDLK_TAB:
            return ACT_SWITCH_PANE;
        case SDLK_SPACE:
            return text_mode ? ACT_NONE : ACT_MARK;
        case SDLK_m:
            return text_mode ? ACT_NONE : ACT_MENU;
        case SDLK_p:
        case SDLK_o:
            return text_mode ? ACT_NONE : ACT_OPTIONS;
        case SDLK_f:
            return text_mode ? ACT_NONE : ACT_TOGGLE_FTP;
        case SDLK_q:
            return text_mode ? ACT_NONE : ACT_QUIT;
        default:
            break;
        }
        sync_repeat(in, prev_dir, now_ms);
        return act;

    case SDL_KEYUP:
        switch (ev->key.keysym.sym) {
        case SDLK_UP:    in->key_up = false; break;
        case SDLK_DOWN:  in->key_down = false; break;
        case SDLK_LEFT:  in->key_left = false; break;
        case SDLK_RIGHT: in->key_right = false; break;
        default: break;
        }
        sync_repeat(in, prev_dir, now_ms);
        return ACT_NONE;

    default:
        return ACT_NONE;
    }
}

UiAction input_poll_repeat(InputState *in, uint32_t now_ms) {
    if (in->held_dir == ACT_NONE || in->next_repeat_ms == 0) {
        return ACT_NONE;
    }
    if ((int32_t)(now_ms - in->next_repeat_ms) >= 0) {
        in->next_repeat_ms = now_ms + REPEAT_RATE_MS;
        return in->held_dir;
    }
    return ACT_NONE;
}
