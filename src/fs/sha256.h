#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fs/fs_ops.h"

typedef struct Sha256Ctx {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t data[64];
    size_t datalen;
} Sha256Ctx;

void sha256_init(Sha256Ctx *ctx);
void sha256_update(Sha256Ctx *ctx, const uint8_t *data, size_t len);
void sha256_final(Sha256Ctx *ctx, uint8_t out_hash[32]);

void sha256_bytes_hex(const uint8_t *data, size_t len, char out_hex[65]);
bool sha256_file_hex(const char *path,
                     char out_hex[65],
                     FsProgressCb cb,
                     const volatile bool *cancel_flag,
                     void *ud,
                     char *err,
                     size_t err_sz);
