#define _GNU_SOURCE
#include <archive.h>
#include <archive_entry.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "config/config.h"
#include "fs/archive.h"
#include "fs/fs_ops.h"
#include "fs/sha256.h"

#define CHECK(expr)                                                                    \
    do {                                                                               \
        if (!(expr)) {                                                                 \
            fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #expr); \
            exit(1);                                                                   \
        }                                                                              \
    } while (0)

static void make_zip(const char *zip_path, const char *entry_name, const char *body) {
    struct archive *a = archive_write_new();
    CHECK(a != NULL);
    CHECK(archive_write_set_format_zip(a) == ARCHIVE_OK);
    CHECK(archive_write_open_filename(a, zip_path) == ARCHIVE_OK);

    struct archive_entry *e = archive_entry_new();
    archive_entry_set_pathname(e, entry_name);
    archive_entry_set_size(e, (la_int64_t)strlen(body));
    archive_entry_set_filetype(e, AE_IFREG);
    archive_entry_set_perm(e, 0644);
    CHECK(archive_write_header(a, e) == ARCHIVE_OK);
    CHECK(archive_write_data(a, body, strlen(body)) == (la_ssize_t)strlen(body));
    archive_entry_free(e);

    CHECK(archive_write_close(a) == ARCHIVE_OK);
    archive_write_free(a);
}

int main(void) {
    char tmpl[] = "/tmp/ps5filer_test_cfg_XXXXXX";
    char *root = mkdtemp(tmpl);
    CHECK(root != NULL);

    // 1. Config roundtrip + missing file fallback
    char cfg_path[PATH_MAX];
    char err[256] = {0};
    CHECK(fs_path_join(root, "sub/config.json", cfg_path, sizeof(cfg_path)));

    AppConfig cfg;
    CHECK(config_load(&cfg, cfg_path, err, sizeof(err)));
    CHECK(cfg.control_api_port == 8131);
    CHECK(cfg.auto_extract == true);
    CHECK(cfg.delete_archive_after_extract == true);

    snprintf(cfg.torbox_api_key, sizeof(cfg.torbox_api_key), "tb-test-secret-1234");
    snprintf(cfg.control_api_token, sizeof(cfg.control_api_token), "ctrl-tok-abcd");
    snprintf(cfg.default_download_dir, sizeof(cfg.default_download_dir), "/data/custom-dl");
    cfg.theme_id = 1;
    cfg.overscan_px = 32;
    cfg.auto_extract = false;
    CHECK(config_save(&cfg, err, sizeof(err)));

    struct stat st;
    CHECK(stat(cfg_path, &st) == 0);
    CHECK((st.st_mode & 0777) == 0600);

    AppConfig reloaded;
    CHECK(config_load(&reloaded, cfg_path, err, sizeof(err)));
    CHECK(strcmp(reloaded.torbox_api_key, "tb-test-secret-1234") == 0);
    CHECK(strcmp(reloaded.control_api_token, "ctrl-tok-abcd") == 0);
    CHECK(strcmp(reloaded.default_download_dir, "/data/custom-dl") == 0);
    CHECK(reloaded.theme_id == 1);
    CHECK(reloaded.overscan_px == 32);
    CHECK(reloaded.auto_extract == false);

    // 2. SHA-256 NIST vector ("abc") + file hash
    char hex[65];
    sha256_bytes_hex((const uint8_t *)"abc", 3, hex);
    CHECK(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);

    char abc_file[PATH_MAX];
    CHECK(fs_path_join(root, "abc.txt", abc_file, sizeof(abc_file)));
    FILE *fp = fopen(abc_file, "wb");
    CHECK(fp != NULL);
    CHECK(fwrite("abc", 1, 3, fp) == 3);
    CHECK(fclose(fp) == 0);
    char fhex[65];
    CHECK(sha256_file_hex(abc_file, fhex, NULL, NULL, NULL, err, sizeof(err)));
    CHECK(strcmp(fhex, hex) == 0);

    // 3. Archive support + clean extract + stem
    CHECK(archive_is_supported("/data/test.zip"));
    CHECK(archive_is_supported("/data/test.TAR.GZ"));
    CHECK(!archive_is_supported("/data/test.bin"));
    char stem[128];
    archive_stem_name("/data/my_game.tar.gz", stem, sizeof(stem));
    CHECK(strcmp(stem, "my_game") == 0);

    char good_zip[PATH_MAX], bad_zip[PATH_MAX], out_dir[PATH_MAX], extracted_file[PATH_MAX];
    CHECK(fs_path_join(root, "good.zip", good_zip, sizeof(good_zip)));
    CHECK(fs_path_join(root, "bad.zip", bad_zip, sizeof(bad_zip)));
    CHECK(fs_path_join(root, "extracted", out_dir, sizeof(out_dir)));
    make_zip(good_zip, "folder/hello.txt", "hello archive");
    CHECK(archive_extract(good_zip, out_dir, NULL, NULL, NULL, err, sizeof(err)));
    CHECK(fs_path_join(out_dir, "folder/hello.txt", extracted_file, sizeof(extracted_file)));
    CHECK(stat(extracted_file, &st) == 0 && st.st_size == 13);

    // 4. Zip-slip rejection
    make_zip(bad_zip, "../escape.txt", "evil");
    CHECK(!archive_extract(bad_zip, out_dir, NULL, NULL, NULL, err, sizeof(err)));

    CHECK(fs_delete_recursive(root, err, sizeof(err)));
    printf("test_config_archive: all checks passed\n");
    return 0;
}
