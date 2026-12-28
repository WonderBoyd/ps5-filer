#if !defined(__PROSPERO__) && !defined(__FreeBSD__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "archive.h"

#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static bool ends_with_ci(const char *s, const char *suffix) {
    size_t sl = strlen(s);
    size_t xl = strlen(suffix);
    if (xl > sl) return false;
    return strcasecmp(s + sl - xl, suffix) == 0;
}

bool archive_is_supported(const char *path) {
    if (!path || !path[0]) return false;
    static const char *const kExts[] = {
        ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst",
        ".tgz", ".tbz2", ".txz", ".zip", ".7z", ".rar", ".tar",
    };
    for (size_t i = 0; i < sizeof(kExts) / sizeof(kExts[0]); i++) {
        if (ends_with_ci(path, kExts[i])) return true;
    }
    return false;
}

void archive_stem_name(const char *archive_path, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    if (!archive_path || !archive_path[0]) {
        snprintf(out, out_sz, "extracted");
        return;
    }
    const char *base = strrchr(archive_path, '/');
    base = base ? base + 1 : archive_path;
    snprintf(out, out_sz, "%s", base);

    static const char *const kStrip[] = {
        ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst",
        ".tgz", ".tbz2", ".txz", ".zip", ".7z", ".rar", ".tar",
    };
    for (size_t i = 0; i < sizeof(kStrip) / sizeof(kStrip[0]); i++) {
        if (ends_with_ci(out, kStrip[i])) {
            size_t len = strlen(out) - strlen(kStrip[i]);
            if (len > 0) out[len] = '\0';
            break;
        }
    }
}

static bool is_safe_entry_path(const char *name) {
    if (!name || !name[0] || name[0] == '/') return false;
    for (const char *p = name; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 32 || c == 127 || c == '\\') return false;
    }
    const char *p = name;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != '/') p++;
        size_t clen = (size_t)(p - start);
        if (clen == 2 && start[0] == '.' && start[1] == '.') {
            return false;
        }
    }
    return true;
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

bool archive_extract(const char *archive_path,
                     const char *dest_dir,
                     FsProgressCb cb,
                     const volatile bool *cancel_flag,
                     void *ud,
                     char *err,
                     size_t err_sz) {
    if (!archive_path || !dest_dir) {
        if (err && err_sz > 0) snprintf(err, err_sz, "Invalid archive arguments");
        return false;
    }

    char norm_dest[PATH_MAX];
    if (!fs_path_normalize("/", dest_dir, norm_dest, sizeof(norm_dest))) {
        if (err && err_sz > 0) snprintf(err, err_sz, "Invalid destination path");
        return false;
    }
    if (!mkdir_p_0755(norm_dest)) {
        if (err && err_sz > 0) snprintf(err, err_sz, "Cannot create dir %s: %s", norm_dest, strerror(errno));
        return false;
    }

    struct stat ast;
    uint64_t approx_total = 0;
    if (stat(archive_path, &ast) == 0 && ast.st_size > 0) {
        approx_total = (uint64_t)ast.st_size;
    }

    struct archive *a = archive_read_new();
    if (!a) {
        if (err && err_sz > 0) snprintf(err, err_sz, "Out of memory");
        return false;
    }
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);

    if (archive_read_open_filename(a, archive_path, 65536) != ARCHIVE_OK) {
        if (err && err_sz > 0) snprintf(err, err_sz, "Open archive failed: %s", archive_error_string(a));
        archive_read_free(a);
        return false;
    }

    uint8_t *buf = malloc(65536);
    if (!buf) {
        archive_read_free(a);
        if (err && err_sz > 0) snprintf(err, err_sz, "Out of memory");
        return false;
    }

    bool ok = true;
    struct archive_entry *entry = NULL;
    int r;
    while ((r = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
        if (cancel_flag && *cancel_flag) {
            if (err && err_sz > 0) snprintf(err, err_sz, "Cancelled");
            ok = false;
            break;
        }

        const char *epath = archive_entry_pathname(entry);
        if (!is_safe_entry_path(epath)) {
            if (err && err_sz > 0) snprintf(err, err_sz, "Unsafe archive entry rejected: %s", epath ? epath : "(null)");
            ok = false;
            break;
        }

        // Refuse symlinks and hardlinks to prevent escape attacks
        if (archive_entry_symlink(entry) != NULL || archive_entry_hardlink(entry) != NULL) {
            if (err && err_sz > 0) snprintf(err, err_sz, "Link entry rejected in archive: %s", epath);
            ok = false;
            break;
        }

        char full_out[PATH_MAX];
        if (!fs_path_normalize(norm_dest, epath, full_out, sizeof(full_out)) ||
            !fs_path_is_subpath(norm_dest, full_out)) {
            if (err && err_sz > 0) snprintf(err, err_sz, "Path escape blocked: %s", epath);
            ok = false;
            break;
        }

        mode_t ftype = archive_entry_filetype(entry);
        if (ftype == AE_IFDIR) {
            if (!mkdir_p_0755(full_out)) {
                if (err && err_sz > 0) snprintf(err, err_sz, "mkdir failed: %s", strerror(errno));
                ok = false;
                break;
            }
            continue;
        }
        if (ftype != AE_IFREG) {
            continue; // skip special device/fifo entries safely
        }

        char parent[PATH_MAX];
        if (!fs_path_parent(full_out, parent, sizeof(parent)) || !mkdir_p_0755(parent)) {
            if (err && err_sz > 0) snprintf(err, err_sz, "Cannot create parent dir: %s", strerror(errno));
            ok = false;
            break;
        }

        mode_t perm = (mode_t)(archive_entry_perm(entry) & 0777);
        if (perm == 0) perm = 0644;
        int out_fd = open(full_out, O_WRONLY | O_CREAT | O_TRUNC, perm);
        if (out_fd < 0) {
            if (err && err_sz > 0) snprintf(err, err_sz, "Cannot create %s: %s", full_out, strerror(errno));
            ok = false;
            break;
        }

        for (;;) {
            if (cancel_flag && *cancel_flag) {
                if (err && err_sz > 0) snprintf(err, err_sz, "Cancelled");
                ok = false;
                break;
            }
            la_ssize_t n = archive_read_data(a, buf, 65536);
            if (n < 0) {
                if (err && err_sz > 0) snprintf(err, err_sz, "Extract error: %s", archive_error_string(a));
                ok = false;
                break;
            }
            if (n == 0) break;
            ssize_t off = 0;
            while (off < (ssize_t)n) {
                ssize_t w = write(out_fd, buf + off, (size_t)n - (size_t)off);
                if (w < 0) {
                    if (errno == EINTR) continue;
                    if (err && err_sz > 0) snprintf(err, err_sz, "Write error: %s", strerror(errno));
                    ok = false;
                    break;
                }
                off += w;
            }
            if (!ok) break;
            if (cb) {
                int64_t fpos = archive_filter_bytes(a, -1);
                cb(epath, fpos > 0 ? (uint64_t)fpos : 0, approx_total, ud);
            }
        }
        close(out_fd);
        if (!ok) break;
    }

    if (ok && r != ARCHIVE_EOF) {
        if (err && err_sz > 0) snprintf(err, err_sz, "Archive read failed: %s", archive_error_string(a));
        ok = false;
    }

    free(buf);
    archive_read_free(a);
    return ok;
}
