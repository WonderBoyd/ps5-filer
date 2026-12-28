#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "jobs/job_queue.h"

typedef struct ControlApi ControlApi;

typedef struct ControlApiCallbacks {
    void *userdata;
    void (*get_status)(void *ud,
                       char *sys_label, size_t sys_sz,
                       char *local_ip, size_t ip_sz,
                       bool *ftp_running, uint16_t *ftp_port,
                       char *default_dl_dir, size_t dl_sz);
    void (*request_config_reload)(void *ud);
} ControlApiCallbacks;

ControlApi *control_api_create(uint16_t port,
                               const char *bearer_token,
                               JobQueue *queue,
                               const ControlApiCallbacks *cbs);
bool control_api_start(ControlApi *api, char *err, size_t err_sz);
void control_api_stop(ControlApi *api);
void control_api_destroy(ControlApi *api);
void control_api_set_token(ControlApi *api, const char *bearer_token);
uint16_t control_api_get_port(ControlApi *api);
