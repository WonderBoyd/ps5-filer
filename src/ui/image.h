#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool image_is_supported(const char *path);
bool image_load_rgba(const char *path,
                     uint8_t **out_rgba,
                     int *out_w,
                     int *out_h,
                     char *err,
                     size_t err_sz);
