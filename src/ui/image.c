#include "image.h"

#include <stdio.h>
#include <jpeglib.h>
#include <png.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define IMG_MAX_DIM 4096

static bool ends_with_ci(const char *s, const char *suffix) {
    size_t sl = strlen(s);
    size_t xl = strlen(suffix);
    if (xl > sl) return false;
    return strcasecmp(s + sl - xl, suffix) == 0;
}

bool image_is_supported(const char *path) {
    if (!path || !path[0]) return false;
    return ends_with_ci(path, ".png") || ends_with_ci(path, ".jpg") || ends_with_ci(path, ".jpeg");
}

static bool load_png_rgba(const char *path, uint8_t **out_rgba, int *out_w, int *out_h, char *err, size_t err_sz) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        snprintf(err, err_sz, "Cannot open PNG file");
        return false;
    }
    png_byte sig[8];
    if (fread(sig, 1, 8, fp) != 8 || png_sig_cmp(sig, 0, 8) != 0) {
        fclose(fp);
        snprintf(err, err_sz, "Invalid PNG header");
        return false;
    }
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png) {
        fclose(fp);
        snprintf(err, err_sz, "libpng init failed");
        return false;
    }
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_read_struct(&png, NULL, NULL);
        fclose(fp);
        snprintf(err, err_sz, "libpng info failed");
        return false;
    }
    png_bytep *volatile rows = NULL;
    uint8_t *volatile buf = NULL;
    if (setjmp(png_jmpbuf(png))) {
        free(rows);
        free(buf);
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        snprintf(err, err_sz, "PNG decode failed");
        return false;
    }
    png_init_io(png, fp);
    png_set_sig_bytes(png, 8);
    png_read_info(png, info);

    png_uint_32 w = png_get_image_width(png, info);
    png_uint_32 h = png_get_image_height(png, info);
    if (w == 0 || h == 0 || w > IMG_MAX_DIM || h > IMG_MAX_DIM) {
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        snprintf(err, err_sz, "Image dimensions unsupported (%ux%u)", (unsigned)w, (unsigned)h);
        return false;
    }

    png_byte color_type = png_get_color_type(png, info);
    png_byte bit_depth = png_get_bit_depth(png, info);
    if (bit_depth == 16) png_set_strip_16(png);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (color_type == PNG_COLOR_TYPE_RGB ||
        color_type == PNG_COLOR_TYPE_GRAY ||
        color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png);
    }
    png_set_interlace_handling(png);
    png_read_update_info(png, info);

    size_t rowbytes = (size_t)w * 4;
    buf = malloc(rowbytes * (size_t)h);
    rows = malloc(sizeof(png_bytep) * (size_t)h);
    if (!buf || !rows) {
        free(rows);
        free(buf);
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        snprintf(err, err_sz, "Out of memory");
        return false;
    }
    for (png_uint_32 y = 0; y < h; y++) {
        rows[y] = buf + (size_t)y * rowbytes;
    }
    png_read_image(png, rows);
    free(rows);
    png_destroy_read_struct(&png, &info, NULL);
    fclose(fp);

    *out_rgba = buf;
    *out_w = (int)w;
    *out_h = (int)h;
    return true;
}

typedef struct JpgErrMgr {
    struct jpeg_error_mgr pub;
    jmp_buf jmp;
} JpgErrMgr;

static void jpg_err_exit(j_common_ptr cinfo) {
    JpgErrMgr *mgr = (JpgErrMgr *)cinfo->err;
    longjmp(mgr->jmp, 1);
}

static bool load_jpeg_rgba(const char *path, uint8_t **out_rgba, int *out_w, int *out_h, char *err, size_t err_sz) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        snprintf(err, err_sz, "Cannot open JPEG file");
        return false;
    }
    struct jpeg_decompress_struct cinfo;
    JpgErrMgr jerr;
    uint8_t *volatile buf = NULL;
    uint8_t *volatile row = NULL;

    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpg_err_exit;
    if (setjmp(jerr.jmp)) {
        free(row);
        free(buf);
        jpeg_destroy_decompress(&cinfo);
        fclose(fp);
        snprintf(err, err_sz, "JPEG decode failed");
        return false;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_stdio_src(&cinfo, fp);
    jpeg_read_header(&cinfo, TRUE);
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);

    int w = (int)cinfo.output_width;
    int h = (int)cinfo.output_height;
    if (w <= 0 || h <= 0 || w > IMG_MAX_DIM || h > IMG_MAX_DIM) {
        jpeg_destroy_decompress(&cinfo);
        fclose(fp);
        snprintf(err, err_sz, "Image dimensions unsupported (%dx%d)", w, h);
        return false;
    }

    buf = malloc((size_t)w * (size_t)h * 4);
    row = malloc((size_t)w * 3);
    if (!buf || !row) {
        free(row);
        free(buf);
        jpeg_destroy_decompress(&cinfo);
        fclose(fp);
        snprintf(err, err_sz, "Out of memory");
        return false;
    }
    while ((int)cinfo.output_scanline < h) {
        int y = (int)cinfo.output_scanline;
        JSAMPROW rptr = row;
        jpeg_read_scanlines(&cinfo, &rptr, 1);
        uint8_t *dst = buf + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; x++) {
            dst[x * 4 + 0] = row[x * 3 + 0];
            dst[x * 4 + 1] = row[x * 3 + 1];
            dst[x * 4 + 2] = row[x * 3 + 2];
            dst[x * 4 + 3] = 255;
        }
    }
    free(row);
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    fclose(fp);

    *out_rgba = buf;
    *out_w = w;
    *out_h = h;
    return true;
}

bool image_load_rgba(const char *path,
                     uint8_t **out_rgba,
                     int *out_w,
                     int *out_h,
                     char *err,
                     size_t err_sz) {
    if (!path || !out_rgba || !out_w || !out_h) return false;
    *out_rgba = NULL;
    if (ends_with_ci(path, ".png")) {
        return load_png_rgba(path, out_rgba, out_w, out_h, err, err_sz);
    }
    if (ends_with_ci(path, ".jpg") || ends_with_ci(path, ".jpeg")) {
        return load_jpeg_rgba(path, out_rgba, out_w, out_h, err, err_sz);
    }
    snprintf(err, err_sz, "Unsupported image format");
    return false;
}
