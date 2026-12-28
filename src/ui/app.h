#pragma once

#include <SDL2/SDL.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "api/control_api.h"
#include "config/config.h"
#include "fs/fs_ops.h"
#include "ftp/ftp_server.h"
#include "jobs/job_queue.h"
#include "platform/platform.h"
#include "torbox/torbox.h"
#include "ui/input.h"

#define LOGICAL_W        1920
#define LOGICAL_H        1080
#define VISIBLE_ROWS     12
#define VIEWER_MAX_BYTES (64 * 1024)
#define MAX_BOOKMARKS    12
#define MAX_JOBS_VIEW    32

typedef enum ModalMode {
    MODAL_NONE = 0,
    MODAL_MENU,
    MODAL_FTP_PLACES,
    MODAL_CONFIRM,
    MODAL_OSK,
    MODAL_VIEWER,
    MODAL_IMAGE,
    MODAL_TORBOX,
    MODAL_TRANSFERS,
    MODAL_PROPS,
    MODAL_SETTINGS,
} ModalMode;

typedef enum ConfirmKind {
    CONFIRM_DELETE = 0,
    CONFIRM_EXIT,
} ConfirmKind;

typedef enum OskPurpose {
    OSK_RENAME = 0,
    OSK_MKDIR,
    OSK_FILTER,
    OSK_TORBOX_KEY,
    OSK_DL_DIR,
} OskPurpose;

typedef enum MenuActionId {
    MENU_COPY = 0,
    MENU_MOVE,
    MENU_DELETE,
    MENU_RENAME,
    MENU_MKDIR,
    MENU_EXTRACT,
    MENU_SEND_TORRENT,
    MENU_PROPS,
    MENU_FILTER,
    MENU_TORBOX,
    MENU_TRANSFERS,
    MENU_FTP_PANEL,
    MENU_VIEW_FILE,
    MENU_SETTINGS,
    MENU_TOGGLE_HIDDEN,
    MENU_CYCLE_SORT,
    MENU_REFRESH,
    MENU_EXIT,
    MENU_COUNT
} MenuActionId;

typedef struct PaneState {
    char cwd[PATH_MAX];
    char filter[64];
    FsDirList raw_list;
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

typedef struct ImageViewerState {
    char title[256];
    char full_path[PATH_MAX];
    SDL_Texture *tex;
    int img_w;
    int img_h;
    bool zoom_100;
    int pan_x;
    int pan_y;
} ImageViewerState;

typedef struct PropsState {
    char name[256];
    char full_path[PATH_MAX];
    char type_label[32];
    char perms[16];
    char size_exact[64];
    char size_human[32];
    char modified[32];
    char symlink_target[PATH_MAX];
    char sha256[80];
    uint64_t hash_job_id;
} PropsState;

typedef struct OskState {
    OskPurpose purpose;
    char title[64];
    char original_path[PATH_MAX];
    char text[256];
    int row;
    int col;
    bool shift;
} OskState;

typedef struct TorboxUiState {
    TorboxKind kind;
    TorboxList lists[3];
    bool loaded[3];
    bool loading;
    char error[256];
    size_t item_cursor;
    size_t item_scroll;
    bool picking_file;
    size_t file_cursor;
    size_t file_scroll;
    uint64_t fetch_gen;
    // Async fetch coordination
    void *fetch_mu;
    bool fetch_done;
    TorboxKind fetch_kind;
    TorboxList fetch_result;
    char fetch_err[256];
    bool fetch_ok;
} TorboxUiState;

typedef struct AppState {
    AppConfig config;
    char override_root[PATH_MAX];
    bool has_override_root;
    bool no_control_api;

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
    uint64_t last_seen_ftp_mut;
    uint32_t last_poll_ms;

    JobQueue *jobs;
    JobInfo job_items[MAX_JOBS_VIEW];
    size_t job_count;
    int jobs_active;
    int jobs_queued;
    uint64_t last_seen_job_mut;
    size_t transfers_cursor;
    size_t transfers_scroll;

    ControlApi *api;
    volatile int reload_config_flag;

    PlatformBookmark bookmarks[MAX_BOOKMARKS];
    FsDiskInfo bookmark_disks[MAX_BOOKMARKS];
    bool bookmark_ok[MAX_BOOKMARKS];
    size_t bookmark_count;

    ModalMode modal;
    int menu_cursor;
    int menu_scroll;
    int ftp_panel_focus;
    int bookmark_cursor;
    int ftp_ctrl_cursor;
    int settings_cursor;

    ConfirmKind confirm_kind;
    char confirm_title[64];
    char confirm_body[256];
    int confirm_cursor;

    OskState osk;
    ViewerState viewer;
    ImageViewerState img;
    PropsState props;
    TorboxUiState tb;
} AppState;

bool app_init(AppState *app,
              SDL_Renderer *renderer,
              const char *override_root,
              const char *config_path,
              uint16_t ftp_port,
              bool allow_port_fallback,
              bool start_ftp,
              uint16_t control_port,
              bool start_control_api);
void app_shutdown(AppState *app);
void app_set_status(AppState *app, bool is_error, uint32_t now_ms, const char *fmt, ...);
void app_refresh_pane(AppState *app, int idx, bool preserve_cursor);
void app_refresh_bookmarks(AppState *app);
void app_update(AppState *app, SDL_Renderer *renderer, uint32_t now_ms);
void app_handle_action(AppState *app, SDL_Renderer *renderer, UiAction act, uint32_t now_ms);
void app_handle_text_input(AppState *app, const char *text);
void app_handle_osk_backspace(AppState *app);
void app_setup_screenshot_scene(AppState *app, SDL_Renderer *renderer, const char *scene, uint32_t now_ms);

void app_render(SDL_Renderer *renderer, const AppState *app);

int osk_row_count(void);
int osk_col_count(int row);
const char *osk_key_label(int row, int col, bool shift);
