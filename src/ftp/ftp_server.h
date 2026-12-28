#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FTP_MAX_LOG_ENTRIES 64

typedef struct FtpServer FtpServer;

typedef struct FtpLogEntry {
    char timestamp[16];
    char message[192];
} FtpLogEntry;

typedef struct FtpStats {
    bool running;
    uint16_t port;
    char bind_ip[64];
    int active_clients;
    uint64_t total_connections;
    uint64_t bytes_sent;
    uint64_t bytes_received;
    uint64_t fs_mutation_seq;
    char last_error[128];
} FtpStats;

FtpServer *ftp_server_create(uint16_t port, const char *jail_root);
bool ftp_server_set_port(FtpServer *srv, uint16_t port);
bool ftp_server_start(FtpServer *srv, char *err, size_t err_sz);
void ftp_server_stop(FtpServer *srv);
void ftp_server_destroy(FtpServer *srv);

void ftp_server_get_stats(FtpServer *srv, FtpStats *out);
size_t ftp_server_get_logs(FtpServer *srv, FtpLogEntry *out, size_t max_entries);
uint16_t ftp_server_get_port(FtpServer *srv);
