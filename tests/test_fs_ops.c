#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#include "fs/fs_ops.h"

#define CHECK(expr)                                                                 \
    do {                                                                            \
        if (!(expr)) {                                                              \
            fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #expr); \
            exit(1);                                                                \
        }                                                                           \
    } while (0)

static void write_file_bytes(const char *path, const void *data, size_t len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    CHECK(fd >= 0);
    ssize_t w = write(fd, data, len);
    CHECK(w == (ssize_t)len);
    CHECK(close(fd) == 0);
}

static void test_path_helpers(void) {
    char out[PATH_MAX];

    CHECK(fs_path_normalize("/", "/", out, sizeof(out)));
    CHECK(strcmp(out, "/") == 0);

    CHECK(fs_path_normalize("/", "/../../data//homebrew/./PS5Filer/", out, sizeof(out)));
    CHECK(strcmp(out, "/data/homebrew/PS5Filer") == 0);

    CHECK(fs_path_normalize("/data/a/b", "../c/./d", out, sizeof(out)));
    CHECK(strcmp(out, "/data/a/c/d") == 0);

    CHECK(fs_path_normalize("/data", "../../../../../", out, sizeof(out)));
    CHECK(strcmp(out, "/") == 0);

    CHECK(fs_path_join("/", "data", out, sizeof(out)));
    CHECK(strcmp(out, "/data") == 0);

    CHECK(fs_path_join("/data", "test.bin", out, sizeof(out)));
    CHECK(strcmp(out, "/data/test.bin") == 0);

    CHECK(fs_path_parent("/data/homebrew", out, sizeof(out)));
    CHECK(strcmp(out, "/data") == 0);

    CHECK(fs_path_parent("/", out, sizeof(out)));
    CHECK(strcmp(out, "/") == 0);

    CHECK(fs_path_is_subpath("/a", "/a"));
    CHECK(fs_path_is_subpath("/a", "/a/b"));
    CHECK(!fs_path_is_subpath("/a", "/ab"));
    CHECK(fs_path_is_subpath("/", "/anything"));
}

static void test_format_size(void) {
    char buf[32];
    fs_format_size(0, buf, sizeof(buf));
    CHECK(strcmp(buf, "0 B") == 0);
    fs_format_size(512, buf, sizeof(buf));
    CHECK(strcmp(buf, "512 B") == 0);
    fs_format_size(1536, buf, sizeof(buf));
    CHECK(strcmp(buf, "1.50 KB") == 0);
    fs_format_size(12ULL * 1024 * 1024, buf, sizeof(buf));
    CHECK(strcmp(buf, "12.0 MB") == 0);
}

static void test_fs_crud_and_sorting(void) {
    char tmpl[] = "/tmp/ps5filer_test_fs_XXXXXX";
    char *root = mkdtemp(tmpl);
    CHECK(root != NULL);

    char err[256] = {0};
    char p_dir_a[PATH_MAX], p_dir_b[PATH_MAX], p_file_big[PATH_MAX];
    char p_file_small[PATH_MAX], p_file_hidden[PATH_MAX], p_nested[PATH_MAX];
    char p_copy_dst[PATH_MAX], p_self_dst[PATH_MAX], p_move_dst[PATH_MAX];
    char p_ren_dst[PATH_MAX], p_bin[PATH_MAX];

    CHECK(fs_path_join(root, "alpha_dir", p_dir_a, sizeof(p_dir_a)));
    CHECK(fs_path_join(root, "beta_dir", p_dir_b, sizeof(p_dir_b)));
    CHECK(fs_path_join(root, "small.txt", p_file_small, sizeof(p_file_small)));
    CHECK(fs_path_join(root, "big.txt", p_file_big, sizeof(p_file_big)));
    CHECK(fs_path_join(root, ".secret", p_file_hidden, sizeof(p_file_hidden)));
    CHECK(fs_path_join(p_dir_a, "nested.txt", p_nested, sizeof(p_nested)));
    CHECK(fs_path_join(root, "copy_alpha", p_copy_dst, sizeof(p_copy_dst)));
    CHECK(fs_path_join(p_dir_a, "into_self", p_self_dst, sizeof(p_self_dst)));
    CHECK(fs_path_join(root, "moved_alpha", p_move_dst, sizeof(p_move_dst)));
    CHECK(fs_path_join(root, "renamed.txt", p_ren_dst, sizeof(p_ren_dst)));
    CHECK(fs_path_join(root, "blob.bin", p_bin, sizeof(p_bin)));

    CHECK(fs_mkdir(p_dir_a, err, sizeof(err)));
    CHECK(fs_mkdir(p_dir_b, err, sizeof(err)));

    write_file_bytes(p_file_small, "hi\n", 3);
    char big_content[2048];
    memset(big_content, 'A', sizeof(big_content));
    write_file_bytes(p_file_big, big_content, sizeof(big_content));
    write_file_bytes(p_file_hidden, "hidden", 6);
    write_file_bytes(p_nested, "nested payload", 14);

    struct utimbuf ut_old = {1700000000, 1700000000};
    struct utimbuf ut_new = {1750000000, 1750000000};
    CHECK(utime(p_file_big, &ut_old) == 0);
    CHECK(utime(p_file_small, &ut_new) == 0);

    // Hidden excluded, dirs first, name sort
    FsDirList list = {0};
    CHECK(fs_list_dir(root, FS_SORT_NAME, false, &list, err, sizeof(err)));
    CHECK(list.count == 5); // .., alpha_dir, beta_dir, big.txt, small.txt
    CHECK(list.items[0].is_parent);
    CHECK(strcmp(list.items[1].name, "alpha_dir") == 0);
    CHECK(strcmp(list.items[2].name, "beta_dir") == 0);
    CHECK(strcmp(list.items[3].name, "big.txt") == 0);
    CHECK(strcmp(list.items[4].name, "small.txt") == 0);

    // Show hidden
    CHECK(fs_list_dir(root, FS_SORT_NAME, true, &list, err, sizeof(err)));
    CHECK(list.count == 6);

    // Sort by size descending (files only, dirs remain first)
    CHECK(fs_list_dir(root, FS_SORT_SIZE, false, &list, err, sizeof(err)));
    CHECK(strcmp(list.items[3].name, "big.txt") == 0);
    CHECK(strcmp(list.items[4].name, "small.txt") == 0);

    // Sort by mtime descending
    CHECK(fs_list_dir(root, FS_SORT_MTIME, false, &list, err, sizeof(err)));
    CHECK(strcmp(list.items[3].name, "small.txt") == 0);
    CHECK(strcmp(list.items[4].name, "big.txt") == 0);
    fs_dir_free(&list);

    // Self-copy rejection
    CHECK(!fs_copy_recursive(p_dir_a, p_self_dst, NULL, NULL, err, sizeof(err)));

    // Recursive copy
    CHECK(fs_copy_recursive(p_dir_a, p_copy_dst, NULL, NULL, err, sizeof(err)));
    char p_copied_nested[PATH_MAX];
    CHECK(fs_path_join(p_copy_dst, "nested.txt", p_copied_nested, sizeof(p_copied_nested)));
    struct stat st;
    CHECK(stat(p_copied_nested, &st) == 0 && st.st_size == 14);

    // Move
    CHECK(fs_move_recursive(p_copy_dst, p_move_dst, NULL, NULL, err, sizeof(err)));
    CHECK(stat(p_copy_dst, &st) != 0);
    CHECK(stat(p_move_dst, &st) == 0);

    // Rename
    CHECK(fs_rename(p_file_small, p_ren_dst, err, sizeof(err)));
    CHECK(stat(p_ren_dst, &st) == 0);

    // Preview text vs binary
    uint8_t prev[256];
    size_t plen = 0;
    bool is_bin = true;
    uint64_t total_sz = 0;
    CHECK(fs_read_preview(p_nested, prev, sizeof(prev), &plen, &is_bin, &total_sz, err, sizeof(err)));
    CHECK(plen == 14 && !is_bin && total_sz == 14);

    uint8_t bin_data[4] = {0x7f, 'E', 'L', 0x00};
    write_file_bytes(p_bin, bin_data, sizeof(bin_data));
    CHECK(fs_read_preview(p_bin, prev, sizeof(prev), &plen, &is_bin, &total_sz, err, sizeof(err)));
    CHECK(plen == 4 && is_bin && total_sz == 4);

    // Root deletion guard
    CHECK(!fs_delete_recursive("/", err, sizeof(err)));

    // Disk stat sanity
    FsDiskInfo di;
    CHECK(fs_stat_disk(root, &di));
    CHECK(di.valid && di.total_bytes > 0);

    // Cleanup temp tree
    CHECK(fs_delete_recursive(root, err, sizeof(err)));
    CHECK(stat(root, &st) != 0);
}

int main(void) {
    test_path_helpers();
    test_format_size();
    test_fs_crud_and_sorting();
    printf("test_fs_ops: all checks passed\n");
    return 0;
}
