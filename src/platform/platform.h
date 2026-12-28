#pragma once

#include <stddef.h>
#include <stdbool.h>

typedef struct PlatformBookmark {
    const char *label;
    const char *path;
} PlatformBookmark;

void platform_init(void);
void platform_get_local_ip(char *buf, size_t len);
void platform_get_system_label(char *buf, size_t len);
void platform_notify(const char *title, const char *msg);
size_t platform_get_bookmarks(PlatformBookmark *out, size_t max_count);
const char *platform_default_left_dir(const char *override_root);
const char *platform_default_right_dir(const char *override_root);
bool platform_is_ps5(void);
