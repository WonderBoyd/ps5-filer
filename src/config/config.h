#pragma once

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef struct AppConfig {
    char config_path[PATH_MAX];
    char torbox_api_key[128];
    char control_api_token[128];
    uint16_t control_api_port;
    uint16_t ftp_port;
    char default_download_dir[PATH_MAX];
    bool auto_extract;
    bool delete_archive_after_extract;
    int theme_id;     // 0=Midnight Blue, 1=OLED Black, 2=Classic Gray
    int overscan_px;  // 0, 16, 24, 32, 48
    int sort_mode;    // FsSortMode
    bool show_hidden;
    char last_left_dir[PATH_MAX];
    char last_right_dir[PATH_MAX];
} AppConfig;

void config_default_path(char *out, size_t out_sz);
void config_init_defaults(AppConfig *cfg, const char *path);
bool config_load(AppConfig *cfg, const char *path, char *err, size_t err_sz);
bool config_save(const AppConfig *cfg, char *err, size_t err_sz);
int config_clamp_overscan(int px);
int config_clamp_theme(int id);
