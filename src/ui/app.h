#pragma once

#include <SDL2/SDL.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fs/fs_ops.h"
#include "ftp/ftp_server.h"
#include "platform/platform.h"
#include "ui/input.h"

#define LOGICAL_W    1920
#define LOGICAL_H    1080
#define VISIBLE_ROWS 17
#define VIEWER_MAX_BYTES (64 * 1024)
#define MAX_BOOKMARKS 12

typedef enum ModalMode {
    MODAL_NONE = 0,
    MODAL_MENU,
    MODAL_FTP_PLACES,
    MODAL_CONFIRM,
    MODAL_OSK,
    MODAL_VIEWER,
} ModalMode;

typedef enum ConfirmKind {
    CONFIRM_DELETE = 0,
    CONFIRM_EXIT,
} ConfirmKind;

typedef enum OskPurpose {
    OSK_RENAME = 0,
    OSK_MKDIR,
} OskPurpose;

typedef enum MenuActionId {
    MENU_COPY = 0,
    MENU_MOVE,
    MENU_DELETE,
    MENU_RENAME,
    MENU_MKDIR,
    MENU_SELECT_ALL,
    MENU_CLEAR_SEL,
    MENU_TOGGLE_HIDDEN,
    MENU_CYCLE_SORT,
    MENU_VIEW_FILE,
    MENU_REFRESH,
    MENU_FTP_PANEL,
    MENU_EXIT,
    MENU_COUNT
} MenuActionId;

typedef struct PaneState {
    char cwd[PATH_MAX];
    FsDirList list;
    FsDiskInfo disk;
    size_t cursor;
    size_t scroll;
    char last_error[256];
} PaneState;

typedef struct ViewerState {
    char title[256];
    char full_path[PATH_MAX];
    uint8_t *buf;
    size_t len;
    uint64_t total_size;
    bool hex_mode;
    bool is_binary;
    size_t scroll_line;
    size_t total_lines;
} ViewerState;

typedef struct OskState {
    OskPurpose purpose;
    char title[64];
    char original_path[PATH_MAX];
    char text[256];
    int row;
    int col;
    bool shift;
} OskState;

typedef struct AppState {
    PaneState panes[2];
    int active_pane;
    FsSortMode sort_mode;
    bool show_hidden;
    bool running;

    char system_label[64];
    char status_msg[256];
    bool status_is_error;
    uint32_t status_expire_ms;

    FtpServer *ftp;
    FtpStats ftp_stats;
    FtpLogEntry ftp_logs[FTP_MAX_LOG_ENTRIES];
    size_t ftp_log_count;
    uint64_t last_seen_mutation_seq;
    uint32_t last_ftp_poll_ms;

    PlatformBookmark bookmarks[MAX_BOOKMARKS];
    FsDiskInfo bookmark_disks[MAX_BOOKMARKS];
    bool bookmark_ok[MAX_BOOKMARKS];
    size_t bookmark_count;

    ModalMode modal;
    int menu_cursor;
    int ftp_panel_focus; // 0 = bookmarks, 1 = ftp controls
    int bookmark_cursor;
    int ftp_ctrl_cursor; // 0 = toggle start/stop, 1 = restart, 2 = refresh

    ConfirmKind confirm_kind;
    char confirm_title[64];
    char confirm_body[256];
    int confirm_cursor; // 0 = Confirm, 1 = Cancel

    OskState osk;
    ViewerState viewer;
} AppState;

bool app_init(AppState *app,
              const char *override_root,
              uint16_t ftp_port,
              bool allow_port_fallback,
              bool start_ftp);
void app_shutdown(AppState *app);
void app_set_status(AppState *app, bool is_error, uint32_t now_ms, const char *fmt, ...);
void app_refresh_pane(AppState *app, int idx, bool preserve_cursor);
void app_refresh_bookmarks(AppState *app);
void app_update(AppState *app, uint32_t now_ms);
void app_handle_action(AppState *app, UiAction act, uint32_t now_ms);
void app_handle_text_input(AppState *app, const char *text);
void app_handle_osk_backspace(AppState *app);
void app_setup_screenshot_scene(AppState *app, const char *scene, uint32_t now_ms);

void app_render(SDL_Renderer *renderer, const AppState *app);

// OSK layout helpers shared between app.c and render.c
int osk_row_count(void);
int osk_col_count(int row);
const char *osk_key_label(int row, int col, bool shift);
