#pragma once

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "torbox/torbox.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define JOB_QUEUE_MAX 128

typedef enum JobType {
    JOB_COPY = 0,
    JOB_MOVE,
    JOB_DELETE,
    JOB_EXTRACT,
    JOB_SHA256,
    JOB_TORBOX_DOWNLOAD,
} JobType;

typedef enum JobState {
    JOB_QUEUED = 0,
    JOB_RUNNING,
    JOB_DONE,
    JOB_FAILED,
    JOB_CANCELLED,
} JobState;

typedef struct JobInfo {
    uint64_t id;
    JobType type;
    JobState state;
    char label[192];
    char src[PATH_MAX];
    char dst[PATH_MAX];
    char detail[256];
    char result[256];
    uint64_t bytes_done;
    uint64_t bytes_total;
    double speed_bps;
    int eta_sec;
} JobInfo;

typedef struct TorboxJobParams {
    TorboxKind kind;
    int64_t item_id;
    int64_t file_id;
    bool zip_link;
    char filename[256];
    char dest_dir[PATH_MAX];
    bool auto_extract;
    bool delete_after_extract;
} TorboxJobParams;

typedef struct JobQueue JobQueue;

const char *job_type_label(JobType t);
const char *job_state_label(JobState s);

JobQueue *job_queue_create(void);
void job_queue_destroy(JobQueue *q);
void job_queue_set_torbox_config(JobQueue *q, const char *base_url, const char *api_key);

uint64_t job_queue_enqueue_fs(JobQueue *q,
                              JobType type,
                              const char *label,
                              const char *src,
                              const char *dst);
uint64_t job_queue_enqueue_torbox(JobQueue *q, const TorboxJobParams *params);

bool job_queue_cancel(JobQueue *q, uint64_t job_id);
void job_queue_cancel_active(JobQueue *q);
void job_queue_clear_finished(JobQueue *q);

size_t job_queue_get_snapshot(JobQueue *q,
                              JobInfo *out_items,
                              size_t max_items,
                              int *out_active,
                              int *out_queued,
                              uint64_t *out_mutation_seq);
