#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fs/fs_ops.h"

typedef enum TorboxKind {
    TB_TORRENT = 0,
    TB_USENET = 1,
    TB_WEBDL = 2,
} TorboxKind;

typedef struct TorboxFile {
    int64_t id;
    char name[256];
    char short_name[256];
    uint64_t size;
} TorboxFile;

typedef struct TorboxItem {
    int64_t id;
    TorboxKind kind;
    char name[256];
    char state[64];
    uint64_t size;
    double progress;
    bool download_finished;
    bool cached;
    TorboxFile *files;
    size_t file_count;
} TorboxItem;

typedef struct TorboxList {
    TorboxItem *items;
    size_t count;
} TorboxList;

const char *torbox_kind_api_seg(TorboxKind kind);
const char *torbox_kind_id_param(TorboxKind kind);
const char *torbox_kind_label(TorboxKind kind);
void torbox_list_free(TorboxList *list);

bool torbox_list(const char *base_url,
                 const char *api_key,
                 TorboxKind kind,
                 TorboxList *out,
                 char *err,
                 size_t err_sz);

bool torbox_request_dl(const char *base_url,
                       const char *api_key,
                       TorboxKind kind,
                       int64_t item_id,
                       int64_t file_id,
                       bool zip_link,
                       char *out_url,
                       size_t out_sz,
                       char *err,
                       size_t err_sz);

bool torbox_add_magnet(const char *base_url,
                       const char *api_key,
                       const char *magnet,
                       const char *name,
                       char *err,
                       size_t err_sz);

bool torbox_add_torrent_file(const char *base_url,
                             const char *api_key,
                             const char *torrent_path,
                             char *err,
                             size_t err_sz);

bool torbox_add_webdl(const char *base_url,
                      const char *api_key,
                      const char *link,
                      const char *name,
                      char *err,
                      size_t err_sz);

bool torbox_download_file(const char *url,
                          const char *dest_path,
                          FsProgressCb cb,
                          const volatile bool *cancel_flag,
                          void *ud,
                          char *err,
                          size_t err_sz);
