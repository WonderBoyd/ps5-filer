#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "fs/fs_ops.h"

bool archive_is_supported(const char *path);
void archive_stem_name(const char *archive_path, char *out, size_t out_sz);
bool archive_extract(const char *archive_path,
                     const char *dest_dir,
                     FsProgressCb cb,
                     const volatile bool *cancel_flag,
                     void *ud,
                     char *err,
                     size_t err_sz);
