#if !defined(__PROSPERO__) && !defined(__FreeBSD__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "job_queue.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "fs/archive.h"
#include "fs/fs_ops.h"
#include "fs/sha256.h"

typedef struct JobSlot {
    bool used;
    JobInfo info;
    TorboxJobParams tb;
    volatile bool cancel_flag;
} JobSlot;

struct JobQueue {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    pthread_t worker;
    bool stop;
    uint64_t next_id;
    uint64_t mutation_seq;

    char tb_base_url[256];
    char tb_api_key[128];

    JobSlot slots[JOB_QUEUE_MAX];
    size_t count;
};

const char *job_type_label(JobType t) {
    switch (t) {
    case JOB_COPY:            return "Copy";
    case JOB_MOVE:            return "Move";
    case JOB_DELETE:          return "Delete";
    case JOB_EXTRACT:         return "Extract";
    case JOB_SHA256:          return "SHA-256";
    case JOB_TORBOX_DOWNLOAD: return "TorBox";
    default:                  return "Job";
    }
}

const char *job_state_label(JobState s) {
    switch (s) {
    case JOB_QUEUED:    return "Queued";
    case JOB_RUNNING:   return "Running";
    case JOB_DONE:      return "Done";
    case JOB_FAILED:    return "Failed";
    case JOB_CANCELLED: return "Cancelled";
    default:            return "Unknown";
    }
}

static uint64_t now_ms_mono(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static bool mkdir_p_0755(const char *dir) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", dir);
    size_t len = strlen(tmp);
    while (len > 1 && tmp[len - 1] == '/') tmp[--len] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
    }
    return (mkdir(tmp, 0755) == 0 || errno == EEXIST);
}

typedef struct ProgressBridge {
    JobQueue *q;
    JobSlot *slot;
    uint64_t last_ms;
    uint64_t last_bytes;
    double speed_ema;
} ProgressBridge;

static void bridge_progress(const char *item, uint64_t done, uint64_t total, void *ud) {
    ProgressBridge *b = (ProgressBridge *)ud;
    uint64_t now = now_ms_mono();
    if (now - b->last_ms < 120 && (total == 0 || done < total)) {
        return;
    }
    uint64_t dt = now - b->last_ms;
    if (dt > 0 && done >= b->last_bytes) {
        double inst = ((double)(done - b->last_bytes) * 1000.0) / (double)dt;
        b->speed_ema = (b->speed_ema <= 0.0) ? inst : (0.7 * b->speed_ema + 0.3 * inst);
    }
    b->last_ms = now;
    b->last_bytes = done;

    int eta = -1;
    if (total > done && b->speed_ema > 1.0) {
        eta = (int)((double)(total - done) / b->speed_ema);
    }

    pthread_mutex_lock(&b->q->mu);
    b->slot->info.bytes_done = done;
    b->slot->info.bytes_total = total;
    b->slot->info.speed_bps = b->speed_ema;
    b->slot->info.eta_sec = eta;
    if (item && item[0]) {
        const char *slash = strrchr(item, '/');
        snprintf(b->slot->info.detail, sizeof(b->slot->info.detail), "%s", slash ? slash + 1 : item);
    }
    pthread_mutex_unlock(&b->q->mu);
}

static void run_job(JobQueue *q, JobSlot *slot) {
    char err[256] = {0};
    bool ok = false;
    bool mutated = false;

    ProgressBridge br;
    memset(&br, 0, sizeof(br));
    br.q = q;
    br.slot = slot;
    br.last_ms = now_ms_mono();

    char src[PATH_MAX], dst[PATH_MAX], tb_base[256], tb_key[128];
    TorboxJobParams tb;
    JobType type;

    pthread_mutex_lock(&q->mu);
    type = slot->info.type;
    snprintf(src, sizeof(src), "%s", slot->info.src);
    snprintf(dst, sizeof(dst), "%s", slot->info.dst);
    snprintf(tb_base, sizeof(tb_base), "%s", q->tb_base_url);
    snprintf(tb_key, sizeof(tb_key), "%s", q->tb_api_key);
    tb = slot->tb;
    slot->info.state = JOB_RUNNING;
    slot->info.detail[0] = '\0';
    pthread_mutex_unlock(&q->mu);

    switch (type) {
    case JOB_COPY:
        ok = fs_copy_recursive(src, dst, bridge_progress, &br, err, sizeof(err));
        mutated = ok;
        if (ok) snprintf(slot->info.result, sizeof(slot->info.result), "Copied successfully");
        break;

    case JOB_MOVE:
        ok = fs_move_recursive(src, dst, bridge_progress, &br, err, sizeof(err));
        mutated = ok;
        if (ok) snprintf(slot->info.result, sizeof(slot->info.result), "Moved successfully");
        break;

    case JOB_DELETE:
        ok = fs_delete_recursive(src, err, sizeof(err));
        mutated = ok;
        if (ok) snprintf(slot->info.result, sizeof(slot->info.result), "Deleted");
        break;

    case JOB_EXTRACT:
        ok = archive_extract(src, dst, bridge_progress, &slot->cancel_flag, &br, err, sizeof(err));
        mutated = ok;
        if (ok) snprintf(slot->info.result, sizeof(slot->info.result), "Extracted to %.230s", dst);
        break;

    case JOB_SHA256: {
        char hex[65] = {0};
        ok = sha256_file_hex(src, hex, bridge_progress, &slot->cancel_flag, &br, err, sizeof(err));
        if (ok) snprintf(slot->info.result, sizeof(slot->info.result), "%s", hex);
        break;
    }

    case JOB_TORBOX_DOWNLOAD: {
        pthread_mutex_lock(&q->mu);
        snprintf(slot->info.detail, sizeof(slot->info.detail), "Requesting TorBox link...");
        pthread_mutex_unlock(&q->mu);

        if (!mkdir_p_0755(tb.dest_dir)) {
            snprintf(err, sizeof(err), "Cannot create %.170s: %.60s", tb.dest_dir, strerror(errno));
            break;
        }

        char dl_url[2048] = {0};
        if (!torbox_request_dl(tb_base[0] ? tb_base : NULL, tb_key, tb.kind,
                               tb.item_id, tb.file_id, tb.zip_link,
                               dl_url, sizeof(dl_url), err, sizeof(err))) {
            break;
        }

        char dest_file[PATH_MAX];
        if (!fs_path_join(tb.dest_dir, tb.filename, dest_file, sizeof(dest_file))) {
            snprintf(err, sizeof(err), "Destination path too long");
            break;
        }

        ok = torbox_download_file(dl_url, dest_file, bridge_progress, &slot->cancel_flag, &br, err, sizeof(err));
        if (!ok) {
            break;
        }
        mutated = true;

        if (tb.auto_extract && archive_is_supported(dest_file)) {
            char stem[256];
            archive_stem_name(dest_file, stem, sizeof(stem));
            char extract_dir[PATH_MAX];
            if (fs_path_join(tb.dest_dir, stem, extract_dir, sizeof(extract_dir))) {
                pthread_mutex_lock(&q->mu);
                snprintf(slot->info.detail, sizeof(slot->info.detail), "Extracting %.220s...", tb.filename);
                slot->info.bytes_done = 0;
                slot->info.bytes_total = 0;
                slot->info.speed_bps = 0;
                slot->info.eta_sec = -1;
                pthread_mutex_unlock(&q->mu);

                br.last_ms = now_ms_mono();
                br.last_bytes = 0;
                br.speed_ema = 0;

                if (archive_extract(dest_file, extract_dir, bridge_progress, &slot->cancel_flag, &br, err, sizeof(err))) {
                    if (tb.delete_after_extract) {
                        unlink(dest_file);
                    }
                    snprintf(slot->info.result, sizeof(slot->info.result),
                             "Downloaded & extracted to %.220s", extract_dir);
                } else {
                    ok = false;
                }
            }
        } else {
            snprintf(slot->info.result, sizeof(slot->info.result), "Saved to %.235s", dest_file);
        }
        break;
    }
    }

    pthread_mutex_lock(&q->mu);
    slot->info.speed_bps = 0.0;
    slot->info.eta_sec = -1;
    if (slot->cancel_flag) {
        slot->info.state = JOB_CANCELLED;
        snprintf(slot->info.detail, sizeof(slot->info.detail), "%s", err[0] ? err : "Cancelled");
    } else if (ok) {
        slot->info.state = JOB_DONE;
        if (slot->info.bytes_total > 0) slot->info.bytes_done = slot->info.bytes_total;
        snprintf(slot->info.detail, sizeof(slot->info.detail), "%s", slot->info.result);
    } else {
        slot->info.state = JOB_FAILED;
        snprintf(slot->info.detail, sizeof(slot->info.detail), "%s", err[0] ? err : "Failed");
    }
    if (mutated) {
        q->mutation_seq++;
    }
    pthread_mutex_unlock(&q->mu);
}

static void *worker_main(void *arg) {
    JobQueue *q = (JobQueue *)arg;
    for (;;) {
        pthread_mutex_lock(&q->mu);
        JobSlot *next = NULL;
        while (!q->stop) {
            for (size_t i = 0; i < JOB_QUEUE_MAX; i++) {
                if (q->slots[i].used && q->slots[i].info.state == JOB_QUEUED) {
                    next = &q->slots[i];
                    break;
                }
            }
            if (next) break;
            pthread_cond_wait(&q->cv, &q->mu);
        }
        if (q->stop) {
            pthread_mutex_unlock(&q->mu);
            break;
        }
        pthread_mutex_unlock(&q->mu);

        if (next) {
            run_job(q, next);
        }
    }
    return NULL;
}

JobQueue *job_queue_create(void) {
    JobQueue *q = calloc(1, sizeof(JobQueue));
    if (!q) return NULL;
    pthread_mutex_init(&q->mu, NULL);
    pthread_cond_init(&q->cv, NULL);
    q->next_id = 1;
    if (pthread_create(&q->worker, NULL, worker_main, q) != 0) {
        pthread_cond_destroy(&q->cv);
        pthread_mutex_destroy(&q->mu);
        free(q);
        return NULL;
    }
    return q;
}

void job_queue_destroy(JobQueue *q) {
    if (!q) return;
    pthread_mutex_lock(&q->mu);
    q->stop = true;
    for (size_t i = 0; i < JOB_QUEUE_MAX; i++) {
        if (q->slots[i].used && (q->slots[i].info.state == JOB_RUNNING || q->slots[i].info.state == JOB_QUEUED)) {
            q->slots[i].cancel_flag = true;
        }
    }
    pthread_cond_broadcast(&q->cv);
    pthread_mutex_unlock(&q->mu);

    pthread_join(q->worker, NULL);
    pthread_cond_destroy(&q->cv);
    pthread_mutex_destroy(&q->mu);
    free(q);
}

void job_queue_set_torbox_config(JobQueue *q, const char *base_url, const char *api_key) {
    if (!q) return;
    pthread_mutex_lock(&q->mu);
    snprintf(q->tb_base_url, sizeof(q->tb_base_url), "%s", base_url ? base_url : "");
    snprintf(q->tb_api_key, sizeof(q->tb_api_key), "%s", api_key ? api_key : "");
    pthread_mutex_unlock(&q->mu);
}

static JobSlot *alloc_slot_locked(JobQueue *q) {
    for (size_t i = 0; i < JOB_QUEUE_MAX; i++) {
        if (!q->slots[i].used) return &q->slots[i];
    }
    // Evict oldest finished job
    JobSlot *oldest = NULL;
    for (size_t i = 0; i < JOB_QUEUE_MAX; i++) {
        JobState st = q->slots[i].info.state;
        if (st == JOB_DONE || st == JOB_FAILED || st == JOB_CANCELLED) {
            if (!oldest || q->slots[i].info.id < oldest->info.id) {
                oldest = &q->slots[i];
            }
        }
    }
    return oldest;
}

uint64_t job_queue_enqueue_fs(JobQueue *q,
                              JobType type,
                              const char *label,
                              const char *src,
                              const char *dst) {
    if (!q) return 0;
    pthread_mutex_lock(&q->mu);
    JobSlot *slot = alloc_slot_locked(q);
    if (!slot) {
        pthread_mutex_unlock(&q->mu);
        return 0;
    }
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->info.id = q->next_id++;
    slot->info.type = type;
    slot->info.state = JOB_QUEUED;
    slot->info.eta_sec = -1;
    snprintf(slot->info.label, sizeof(slot->info.label), "%s", label ? label : job_type_label(type));
    snprintf(slot->info.src, sizeof(slot->info.src), "%s", src ? src : "");
    snprintf(slot->info.dst, sizeof(slot->info.dst), "%s", dst ? dst : "");
    snprintf(slot->info.detail, sizeof(slot->info.detail), "Waiting in queue...");
    uint64_t id = slot->info.id;
    pthread_cond_signal(&q->cv);
    pthread_mutex_unlock(&q->mu);
    return id;
}

uint64_t job_queue_enqueue_torbox(JobQueue *q, const TorboxJobParams *params) {
    if (!q || !params || !params->filename[0] || !params->dest_dir[0]) return 0;
    pthread_mutex_lock(&q->mu);
    JobSlot *slot = alloc_slot_locked(q);
    if (!slot) {
        pthread_mutex_unlock(&q->mu);
        return 0;
    }
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->tb = *params;
    slot->info.id = q->next_id++;
    slot->info.type = JOB_TORBOX_DOWNLOAD;
    slot->info.state = JOB_QUEUED;
    slot->info.eta_sec = -1;
    snprintf(slot->info.label, sizeof(slot->info.label), "%.180s", params->filename);
    snprintf(slot->info.dst, sizeof(slot->info.dst), "%s", params->dest_dir);
    snprintf(slot->info.detail, sizeof(slot->info.detail), "Queued (%s)", torbox_kind_label(params->kind));
    uint64_t id = slot->info.id;
    pthread_cond_signal(&q->cv);
    pthread_mutex_unlock(&q->mu);
    return id;
}

bool job_queue_cancel(JobQueue *q, uint64_t job_id) {
    if (!q || job_id == 0) return false;
    bool found = false;
    pthread_mutex_lock(&q->mu);
    for (size_t i = 0; i < JOB_QUEUE_MAX; i++) {
        if (q->slots[i].used && q->slots[i].info.id == job_id) {
            q->slots[i].cancel_flag = true;
            if (q->slots[i].info.state == JOB_QUEUED) {
                q->slots[i].info.state = JOB_CANCELLED;
                snprintf(q->slots[i].info.detail, sizeof(q->slots[i].info.detail), "Cancelled");
            }
            found = true;
            break;
        }
    }
    pthread_mutex_unlock(&q->mu);
    return found;
}

void job_queue_cancel_active(JobQueue *q) {
    if (!q) return;
    pthread_mutex_lock(&q->mu);
    for (size_t i = 0; i < JOB_QUEUE_MAX; i++) {
        if (q->slots[i].used && q->slots[i].info.state == JOB_RUNNING) {
            q->slots[i].cancel_flag = true;
        }
    }
    pthread_mutex_unlock(&q->mu);
}

void job_queue_clear_finished(JobQueue *q) {
    if (!q) return;
    pthread_mutex_lock(&q->mu);
    for (size_t i = 0; i < JOB_QUEUE_MAX; i++) {
        if (q->slots[i].used) {
            JobState st = q->slots[i].info.state;
            if (st == JOB_DONE || st == JOB_FAILED || st == JOB_CANCELLED) {
                q->slots[i].used = false;
            }
        }
    }
    pthread_mutex_unlock(&q->mu);
}

static int cmp_job_desc(const void *a, const void *b) {
    const JobInfo *ja = (const JobInfo *)a;
    const JobInfo *jb = (const JobInfo *)b;
    // Running first, then queued, then newest ID
    int ra = (ja->state == JOB_RUNNING) ? 0 : (ja->state == JOB_QUEUED ? 1 : 2);
    int rb = (jb->state == JOB_RUNNING) ? 0 : (jb->state == JOB_QUEUED ? 1 : 2);
    if (ra != rb) return ra - rb;
    if (ja->id != jb->id) return (ja->id > jb->id) ? -1 : 1;
    return 0;
}

size_t job_queue_get_snapshot(JobQueue *q,
                              JobInfo *out_items,
                              size_t max_items,
                              int *out_active,
                              int *out_queued,
                              uint64_t *out_mutation_seq) {
    if (!q) return 0;
    JobInfo tmp[JOB_QUEUE_MAX];
    size_t n = 0;
    int active = 0, queued = 0;

    pthread_mutex_lock(&q->mu);
    for (size_t i = 0; i < JOB_QUEUE_MAX; i++) {
        if (!q->slots[i].used) continue;
        if (q->slots[i].info.state == JOB_RUNNING) active++;
        else if (q->slots[i].info.state == JOB_QUEUED) queued++;
        tmp[n++] = q->slots[i].info;
    }
    if (out_mutation_seq) *out_mutation_seq = q->mutation_seq;
    pthread_mutex_unlock(&q->mu);

    if (out_active) *out_active = active;
    if (out_queued) *out_queued = queued;
    if (n > 1) qsort(tmp, n, sizeof(JobInfo), cmp_job_desc);

    size_t copy_n = (out_items && max_items > 0) ? (n < max_items ? n : max_items) : 0;
    for (size_t i = 0; i < copy_n; i++) {
        out_items[i] = tmp[i];
    }
    return copy_n;
}
