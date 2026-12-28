#if !defined(__PROSPERO__) && !defined(__FreeBSD__)
#define _GNU_SOURCE
#endif

#include "fs_ops.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define FS_COPY_CHUNK (64 * 1024)
#define FS_MAX_DEPTH  64

static void set_err(char *err, size_t err_sz, const char *fmt, ...) {
    if (!err || err_sz == 0) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, err_sz, fmt, ap);
    va_end(ap);
}

static bool push_part(const char *src, size_t len, char ***parts, size_t *count, size_t *cap) {
    if (len == 0 || (len == 1 && src[0] == '.')) {
        return true;
    }
    if (len == 2 && src[0] == '.' && src[1] == '.') {
        if (*count > 0) {
            free((*parts)[*count - 1]);
            (*count)--;
        }
        return true;
    }
    if (*count == *cap) {
        size_t new_cap = (*cap == 0) ? 16 : (*cap * 2);
        char **tmp = realloc(*parts, new_cap * sizeof(char *));
        if (!tmp) {
            return false;
        }
        *parts = tmp;
        *cap = new_cap;
    }
    char *copy = malloc(len + 1);
    if (!copy) {
        return false;
    }
    memcpy(copy, src, len);
    copy[len] = '\0';
    (*parts)[(*count)++] = copy;
    return true;
}

static bool consume_path_parts(const char *input, char ***parts, size_t *count, size_t *cap) {
    const char *p = input;
    while (*p) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            break;
        }
        const char *start = p;
        while (*p && *p != '/') {
            p++;
        }
        if (!push_part(start, (size_t)(p - start), parts, count, cap)) {
            return false;
        }
    }
    return true;
}

bool fs_path_normalize(const char *base, const char *rel, char *out, size_t out_sz) {
    if (!out || out_sz < 2) {
        return false;
    }

    char **parts = NULL;
    size_t count = 0;
    size_t cap = 0;
    bool ok = true;

    if (rel && rel[0] == '/') {
        ok = consume_path_parts(rel, &parts, &count, &cap);
    } else {
        if (base && base[0]) {
            ok = consume_path_parts(base, &parts, &count, &cap);
        }
        if (ok && rel && rel[0]) {
            ok = consume_path_parts(rel, &parts, &count, &cap);
        }
    }

    if (!ok) {
        for (size_t i = 0; i < count; i++) {
            free(parts[i]);
        }
        free(parts);
        return false;
    }

    if (count == 0) {
        out[0] = '/';
        out[1] = '\0';
        free(parts);
        return true;
    }

    size_t pos = 0;
    for (size_t i = 0; i < count; i++) {
        size_t plen = strlen(parts[i]);
        if (pos + 1 + plen >= out_sz) {
            ok = false;
            break;
        }
        out[pos++] = '/';
        memcpy(out + pos, parts[i], plen);
        pos += plen;
    }
    if (ok) {
        out[pos] = '\0';
    }

    for (size_t i = 0; i < count; i++) {
        free(parts[i]);
    }
    free(parts);
    return ok;
}

bool fs_path_join(const char *dir, const char *name, char *out, size_t out_sz) {
    if (!dir || !name || !out || out_sz < 2) {
        return false;
    }
    char tmp[PATH_MAX];
    if (strcmp(dir, "/") == 0) {
        if (snprintf(tmp, sizeof(tmp), "/%s", name) >= (int)sizeof(tmp)) {
            return false;
        }
    } else {
        if (snprintf(tmp, sizeof(tmp), "%s/%s", dir, name) >= (int)sizeof(tmp)) {
            return false;
        }
    }
    return fs_path_normalize("/", tmp, out, out_sz);
}

bool fs_path_parent(const char *path, char *out, size_t out_sz) {
    if (!path || !out || out_sz < 2) {
        return false;
    }
    return fs_path_normalize(path, "..", out, out_sz);
}

bool fs_path_is_subpath(const char *parent, const char *candidate) {
    char np[PATH_MAX];
    char nc[PATH_MAX];
    if (!fs_path_normalize("/", parent, np, sizeof(np)) ||
        !fs_path_normalize("/", candidate, nc, sizeof(nc))) {
        return false;
    }
    if (strcmp(np, "/") == 0) {
        return nc[0] == '/';
    }
    size_t plen = strlen(np);
    if (strncmp(np, nc, plen) != 0) {
        return false;
    }
    return nc[plen] == '\0' || nc[plen] == '/';
}

static FsSortMode g_sort_mode = FS_SORT_NAME;

static int compare_entries(const void *va, const void *vb) {
    const FsEntry *a = (const FsEntry *)va;
    const FsEntry *b = (const FsEntry *)vb;
    if (a->is_parent != b->is_parent) {
        return a->is_parent ? -1 : 1;
    }
    if (a->is_dir != b->is_dir) {
        return a->is_dir ? -1 : 1;
    }
    if (g_sort_mode == FS_SORT_SIZE && !a->is_dir) {
        if (a->size != b->size) {
            return (a->size > b->size) ? -1 : 1;
        }
    } else if (g_sort_mode == FS_SORT_MTIME) {
        if (a->mtime != b->mtime) {
            return (a->mtime > b->mtime) ? -1 : 1;
        }
    }
    int cmp = strcasecmp(a->name, b->name);
    if (cmp != 0) {
        return cmp;
    }
    return strcmp(a->name, b->name);
}

static bool dir_list_push(FsDirList *list, const FsEntry *entry) {
    if (list->count == list->capacity) {
        size_t new_cap = (list->capacity == 0) ? 32 : (list->capacity * 2);
        FsEntry *tmp = realloc(list->items, new_cap * sizeof(FsEntry));
        if (!tmp) {
            return false;
        }
        list->items = tmp;
        list->capacity = new_cap;
    }
    list->items[list->count++] = *entry;
    return true;
}

void fs_dir_free(FsDirList *list) {
    if (!list) {
        return;
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

bool fs_list_dir(const char *path,
                 FsSortMode sort_mode,
                 bool show_hidden,
                 FsDirList *out,
                 char *err,
                 size_t err_sz) {
    if (!path || !out) {
        set_err(err, err_sz, "Invalid argument");
        return false;
    }

    char norm[PATH_MAX];
    if (!fs_path_normalize("/", path, norm, sizeof(norm))) {
        set_err(err, err_sz, "Invalid path");
        return false;
    }

    DIR *dp = opendir(norm);
    if (!dp) {
        set_err(err, err_sz, "Cannot open %s: %s", norm, strerror(errno));
        return false;
    }

    FsDirList list;
    memset(&list, 0, sizeof(list));
    snprintf(list.path, sizeof(list.path), "%s", norm);

    if (strcmp(norm, "/") != 0) {
        FsEntry parent;
        memset(&parent, 0, sizeof(parent));
        snprintf(parent.name, sizeof(parent.name), "..");
        parent.is_dir = true;
        parent.is_parent = true;
        if (!dir_list_push(&list, &parent)) {
            closedir(dp);
            fs_dir_free(&list);
            set_err(err, err_sz, "Out of memory");
            return false;
        }
    }

    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
            continue;
        }
        if (!show_hidden && de->d_name[0] == '.') {
            continue;
        }

        FsEntry entry;
        memset(&entry, 0, sizeof(entry));
        snprintf(entry.name, sizeof(entry.name), "%s", de->d_name);

        char full[PATH_MAX];
        if (fs_path_join(norm, de->d_name, full, sizeof(full))) {
            struct stat lst;
            if (lstat(full, &lst) == 0) {
                entry.mode = lst.st_mode;
                entry.mtime = lst.st_mtime;
                entry.size = (uint64_t)(lst.st_size > 0 ? lst.st_size : 0);
                entry.is_symlink = S_ISLNK(lst.st_mode);
                entry.is_dir = S_ISDIR(lst.st_mode);
                if (entry.is_symlink) {
                    struct stat tst;
                    if (stat(full, &tst) == 0) {
                        entry.is_dir = S_ISDIR(tst.st_mode);
                        if (!entry.is_dir && tst.st_size > 0) {
                            entry.size = (uint64_t)tst.st_size;
                        }
                    }
                }
            }
        }

        if (!dir_list_push(&list, &entry)) {
            closedir(dp);
            fs_dir_free(&list);
            set_err(err, err_sz, "Out of memory");
            return false;
        }
    }
    closedir(dp);

    if (list.count > 1) {
        g_sort_mode = sort_mode;
        qsort(list.items, list.count, sizeof(FsEntry), compare_entries);
    }

    fs_dir_free(out);
    *out = list;
    return true;
}

bool fs_stat_disk(const char *path, FsDiskInfo *out) {
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (!path || !path[0]) {
        return false;
    }
    struct statvfs vfs;
    if (statvfs(path, &vfs) != 0) {
        return false;
    }
    uint64_t frsize = (uint64_t)(vfs.f_frsize ? vfs.f_frsize : vfs.f_bsize);
    out->valid = true;
    out->total_bytes = (uint64_t)vfs.f_blocks * frsize;
    out->free_bytes = (uint64_t)vfs.f_bfree * frsize;
    out->avail_bytes = (uint64_t)vfs.f_bavail * frsize;
    return true;
}

void fs_format_size(uint64_t bytes, char *buf, size_t len) {
    if (!buf || len == 0) {
        return;
    }
    static const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    double val = (double)bytes;
    size_t u = 0;
    while (val >= 1024.0 && u < 4) {
        val /= 1024.0;
        u++;
    }
    if (u == 0) {
        snprintf(buf, len, "%llu B", (unsigned long long)bytes);
    } else if (val >= 100.0) {
        snprintf(buf, len, "%.0f %s", val, units[u]);
    } else if (val >= 10.0) {
        snprintf(buf, len, "%.1f %s", val, units[u]);
    } else {
        snprintf(buf, len, "%.2f %s", val, units[u]);
    }
}

const char *fs_sort_mode_label(FsSortMode mode) {
    switch (mode) {
    case FS_SORT_SIZE:
        return "Size";
    case FS_SORT_MTIME:
        return "Date";
    case FS_SORT_NAME:
    default:
        return "Name";
    }
}

bool fs_mkdir(const char *path, char *err, size_t err_sz) {
    if (!path || !path[0]) {
        set_err(err, err_sz, "Empty folder path");
        return false;
    }
    if (mkdir(path, 0755) != 0) {
        set_err(err, err_sz, "mkdir failed: %s", strerror(errno));
        return false;
    }
    return true;
}

bool fs_rename(const char *old_path, const char *new_path, char *err, size_t err_sz) {
    if (!old_path || !new_path || !old_path[0] || !new_path[0]) {
        set_err(err, err_sz, "Invalid rename path");
        return false;
    }
    if (rename(old_path, new_path) != 0) {
        set_err(err, err_sz, "rename failed: %s", strerror(errno));
        return false;
    }
    return true;
}

static bool delete_rec_impl(const char *path, int depth, char *err, size_t err_sz) {
    if (depth > FS_MAX_DEPTH) {
        set_err(err, err_sz, "Maximum directory depth exceeded");
        return false;
    }
    char norm[PATH_MAX];
    if (!fs_path_normalize("/", path, norm, sizeof(norm))) {
        set_err(err, err_sz, "Invalid path");
        return false;
    }
    if (strcmp(norm, "/") == 0) {
        set_err(err, err_sz, "Refusing to delete root directory /");
        return false;
    }

    struct stat lst;
    if (lstat(norm, &lst) != 0) {
        set_err(err, err_sz, "Cannot stat %s: %s", norm, strerror(errno));
        return false;
    }

    if (S_ISDIR(lst.st_mode)) {
        DIR *dp = opendir(norm);
        if (!dp) {
            set_err(err, err_sz, "Cannot open %s: %s", norm, strerror(errno));
            return false;
        }
        struct dirent *de;
        while ((de = readdir(dp)) != NULL) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
                continue;
            }
            char child[PATH_MAX];
            if (!fs_path_join(norm, de->d_name, child, sizeof(child))) {
                closedir(dp);
                set_err(err, err_sz, "Path too long");
                return false;
            }
            if (!delete_rec_impl(child, depth + 1, err, err_sz)) {
                closedir(dp);
                return false;
            }
        }
        closedir(dp);
        if (rmdir(norm) != 0) {
            set_err(err, err_sz, "rmdir %s failed: %s", norm, strerror(errno));
            return false;
        }
        return true;
    }

    if (unlink(norm) != 0) {
        set_err(err, err_sz, "unlink %s failed: %s", norm, strerror(errno));
        return false;
    }
    return true;
}

bool fs_delete_recursive(const char *path, char *err, size_t err_sz) {
    return delete_rec_impl(path, 0, err, err_sz);
}

static bool copy_file_contents(const char *src,
                               const char *dst,
                               mode_t mode,
                               uint64_t total_size,
                               FsProgressCb cb,
                               void *ud,
                               char *err,
                               size_t err_sz) {
    int in_fd = open(src, O_RDONLY);
    if (in_fd < 0) {
        set_err(err, err_sz, "Cannot open source %s: %s", src, strerror(errno));
        return false;
    }
    int out_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, mode & 0777);
    if (out_fd < 0) {
        set_err(err, err_sz, "Cannot create target %s: %s", dst, strerror(errno));
        close(in_fd);
        return false;
    }

    uint8_t *buf = malloc(FS_COPY_CHUNK);
    if (!buf) {
        set_err(err, err_sz, "Out of memory");
        close(in_fd);
        close(out_fd);
        return false;
    }

    uint64_t done = 0;
    bool ok = true;
    for (;;) {
        ssize_t n = read(in_fd, buf, FS_COPY_CHUNK);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            set_err(err, err_sz, "Read error on %s: %s", src, strerror(errno));
            ok = false;
            break;
        }
        if (n == 0) {
            break;
        }
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = write(out_fd, buf + off, (size_t)(n - off));
            if (w < 0) {
                if (errno == EINTR) {
                    continue;
                }
                set_err(err, err_sz, "Write error on %s: %s", dst, strerror(errno));
                ok = false;
                break;
            }
            off += w;
        }
        if (!ok) {
            break;
        }
        done += (uint64_t)n;
        if (cb) {
            cb(src, done, total_size, ud);
        }
    }

    free(buf);
    close(in_fd);
    if (close(out_fd) != 0 && ok) {
        set_err(err, err_sz, "Close error on %s: %s", dst, strerror(errno));
        ok = false;
    }
    if (ok) {
        chmod(dst, mode & 0777);
    }
    return ok;
}

static bool copy_rec_impl(const char *src,
                          const char *dst,
                          int depth,
                          FsProgressCb cb,
                          void *ud,
                          char *err,
                          size_t err_sz) {
    if (depth > FS_MAX_DEPTH) {
        set_err(err, err_sz, "Maximum directory depth exceeded");
        return false;
    }
    struct stat lst;
    if (lstat(src, &lst) != 0) {
        set_err(err, err_sz, "Cannot stat %s: %s", src, strerror(errno));
        return false;
    }

    if (S_ISLNK(lst.st_mode)) {
        char target[PATH_MAX];
        ssize_t n = readlink(src, target, sizeof(target) - 1);
        if (n < 0) {
            set_err(err, err_sz, "readlink %s failed: %s", src, strerror(errno));
            return false;
        }
        target[n] = '\0';
        unlink(dst);
        if (symlink(target, dst) != 0) {
            set_err(err, err_sz, "symlink %s failed: %s", dst, strerror(errno));
            return false;
        }
        return true;
    }

    if (S_ISDIR(lst.st_mode)) {
        if (fs_path_is_subpath(src, dst)) {
            set_err(err, err_sz, "Cannot copy directory into itself");
            return false;
        }
        if (mkdir(dst, lst.st_mode & 0777) != 0 && errno != EEXIST) {
            set_err(err, err_sz, "Cannot create dir %s: %s", dst, strerror(errno));
            return false;
        }
        if (cb) {
            cb(src, 0, 0, ud);
        }
        DIR *dp = opendir(src);
        if (!dp) {
            set_err(err, err_sz, "Cannot open %s: %s", src, strerror(errno));
            return false;
        }
        struct dirent *de;
        while ((de = readdir(dp)) != NULL) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
                continue;
            }
            char child_src[PATH_MAX];
            char child_dst[PATH_MAX];
            if (!fs_path_join(src, de->d_name, child_src, sizeof(child_src)) ||
                !fs_path_join(dst, de->d_name, child_dst, sizeof(child_dst))) {
                closedir(dp);
                set_err(err, err_sz, "Path too long");
                return false;
            }
            if (!copy_rec_impl(child_src, child_dst, depth + 1, cb, ud, err, err_sz)) {
                closedir(dp);
                return false;
            }
        }
        closedir(dp);
        return true;
    }

    if (S_ISREG(lst.st_mode)) {
        uint64_t total = (uint64_t)(lst.st_size > 0 ? lst.st_size : 0);
        return copy_file_contents(src, dst, lst.st_mode, total, cb, ud, err, err_sz);
    }

    set_err(err, err_sz, "Unsupported file type: %s", src);
    return false;
}

bool fs_copy_recursive(const char *src,
                       const char *dst,
                       FsProgressCb cb,
                       void *ud,
                       char *err,
                       size_t err_sz) {
    char nsrc[PATH_MAX];
    char ndst[PATH_MAX];
    if (!fs_path_normalize("/", src, nsrc, sizeof(nsrc)) ||
        !fs_path_normalize("/", dst, ndst, sizeof(ndst))) {
        set_err(err, err_sz, "Invalid path");
        return false;
    }
    if (strcmp(nsrc, ndst) == 0) {
        set_err(err, err_sz, "Source and destination are identical");
        return false;
    }
    return copy_rec_impl(nsrc, ndst, 0, cb, ud, err, err_sz);
}

bool fs_move_recursive(const char *src,
                       const char *dst,
                       FsProgressCb cb,
                       void *ud,
                       char *err,
                       size_t err_sz) {
    char nsrc[PATH_MAX];
    char ndst[PATH_MAX];
    if (!fs_path_normalize("/", src, nsrc, sizeof(nsrc)) ||
        !fs_path_normalize("/", dst, ndst, sizeof(ndst))) {
        set_err(err, err_sz, "Invalid path");
        return false;
    }
    if (strcmp(nsrc, ndst) == 0) {
        set_err(err, err_sz, "Source and destination are identical");
        return false;
    }
    struct stat lst;
    if (lstat(nsrc, &lst) != 0) {
        set_err(err, err_sz, "Cannot stat %s: %s", nsrc, strerror(errno));
        return false;
    }
    if (S_ISDIR(lst.st_mode) && fs_path_is_subpath(nsrc, ndst)) {
        set_err(err, err_sz, "Cannot move directory into itself");
        return false;
    }
    if (rename(nsrc, ndst) == 0) {
        return true;
    }
    if (errno != EXDEV) {
        set_err(err, err_sz, "Move failed: %s", strerror(errno));
        return false;
    }
    if (!fs_copy_recursive(nsrc, ndst, cb, ud, err, err_sz)) {
        return false;
    }
    return fs_delete_recursive(nsrc, err, err_sz);
}

bool fs_read_preview(const char *path,
                     uint8_t *buf,
                     size_t max_bytes,
                     size_t *out_len,
                     bool *out_is_binary,
                     uint64_t *out_total_size,
                     char *err,
                     size_t err_sz) {
    if (!path || !buf || max_bytes == 0) {
        set_err(err, err_sz, "Invalid preview argument");
        return false;
    }
    struct stat st;
    if (stat(path, &st) != 0) {
        set_err(err, err_sz, "Cannot stat %s: %s", path, strerror(errno));
        return false;
    }
    if (S_ISDIR(st.st_mode)) {
        set_err(err, err_sz, "Cannot preview a directory");
        return false;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        set_err(err, err_sz, "Cannot open %s: %s", path, strerror(errno));
        return false;
    }

    size_t got = 0;
    while (got < max_bytes) {
        ssize_t n = read(fd, buf + got, max_bytes - got);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            set_err(err, err_sz, "Read error: %s", strerror(errno));
            close(fd);
            return false;
        }
        if (n == 0) {
            break;
        }
        got += (size_t)n;
    }
    close(fd);

    size_t non_print = 0;
    bool has_nul = false;
    for (size_t i = 0; i < got; i++) {
        uint8_t c = buf[i];
        if (c == 0) {
            has_nul = true;
            break;
        }
        if (c < 0x20 && c != '\n' && c != '\r' && c != '\t') {
            non_print++;
        }
    }

    bool is_bin = has_nul || (got > 0 && (non_print * 100) / got > 15);
    if (out_len) {
        *out_len = got;
    }
    if (out_is_binary) {
        *out_is_binary = is_bin;
    }
    if (out_total_size) {
        *out_total_size = (uint64_t)(st.st_size > 0 ? st.st_size : 0);
    }
    return true;
}
