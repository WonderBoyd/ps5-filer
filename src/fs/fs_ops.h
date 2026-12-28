#pragma once

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <time.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef enum FsSortMode {
    FS_SORT_NAME = 0,
    FS_SORT_SIZE = 1,
    FS_SORT_MTIME = 2,
} FsSortMode;

typedef struct FsEntry {
    char name[256];
    uint64_t size;
    time_t mtime;
    mode_t mode;
    bool is_dir;
    bool is_symlink;
    bool is_parent;
    bool selected;
} FsEntry;

typedef struct FsDirList {
    FsEntry *items;
    size_t count;
    size_t capacity;
    char path[PATH_MAX];
} FsDirList;

typedef struct FsDiskInfo {
    bool valid;
    uint64_t total_bytes;
    uint64_t free_bytes;
    uint64_t avail_bytes;
} FsDiskInfo;

typedef void (*FsProgressCb)(const char *current_item,
                             uint64_t bytes_done,
                             uint64_t bytes_total,
                             void *userdata);

bool fs_path_normalize(const char *base, const char *rel, char *out, size_t out_sz);
bool fs_path_join(const char *dir, const char *name, char *out, size_t out_sz);
bool fs_path_parent(const char *path, char *out, size_t out_sz);
bool fs_path_is_subpath(const char *parent, const char *candidate);

bool fs_list_dir(const char *path,
                 FsSortMode sort_mode,
                 bool show_hidden,
                 FsDirList *out,
                 char *err,
                 size_t err_sz);
void fs_dir_free(FsDirList *list);
bool fs_stat_disk(const char *path, FsDiskInfo *out);
void fs_format_size(uint64_t bytes, char *buf, size_t len);
const char *fs_sort_mode_label(FsSortMode mode);

bool fs_mkdir(const char *path, char *err, size_t err_sz);
bool fs_rename(const char *old_path, const char *new_path, char *err, size_t err_sz);
bool fs_delete_recursive(const char *path, char *err, size_t err_sz);
bool fs_copy_recursive(const char *src,
                       const char *dst,
                       FsProgressCb cb,
                       void *ud,
                       char *err,
                       size_t err_sz);
bool fs_move_recursive(const char *src,
                       const char *dst,
                       FsProgressCb cb,
                       void *ud,
                       char *err,
                       size_t err_sz);

bool fs_read_preview(const char *path,
                     uint8_t *buf,
                     size_t max_bytes,
                     size_t *out_len,
                     bool *out_is_binary,
                     uint64_t *out_total_size,
                     char *err,
                     size_t err_sz);
