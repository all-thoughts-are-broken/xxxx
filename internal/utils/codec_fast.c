// 快速解码/编码路径（cgo）。只在 CGO_ENABLED=1 时参与构建。
//
// 为什么值得单独写一份：
//   - 标准库 image/jpeg 与 x/image/webp 都是纯 Go 标量实现，
//     libjpeg-turbo / libwebp 有 SIMD 汇编，实测同一批图快 6~8 倍；
//   - 还原只是"把纵向分段顺序颠倒"，不需要中间整图：
//     解码到 RGB 缓冲后，按目标顺序把行直接喂给编码器即可，
//     省掉一次整图分配 + 两次色彩空间转换（YCbCr→NRGBA→YCbCr）。
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <jpeglib.h>
#include <webp/decode.h>

typedef struct {
    int top;
    int height;
} band_t;

static void compute_bands(int height, int segments, band_t *bands) {
    int segH = height / segments;
    int rem = height % segments;
    int i;
    for (i = 0; i < segments; i++) {
        /* 余数并入第 0 段（还原后位于最上方），与 Go/JS 实现一致 */
        bands[i].height = segH + (i == 0 ? rem : 0);
        bands[i].top = height - ((i + 1) * segH + rem);
        if (bands[i].top < 0) bands[i].top = 0;
    }
}

static int has_suffix(const char *s, const char *suffix) {
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && strcmp(s + n - m, suffix) == 0;
}

static unsigned char *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    long n;
    unsigned char *buf;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    n = ftell(f);
    if (n < 0) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    buf = (unsigned char *) malloc((size_t) n);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t) n, f) != (size_t) n) { free(buf); fclose(f); return NULL; }
    fclose(f);
    *size = (size_t) n;
    return buf;
}

// jm_restore_jpeg 把 in 还原成 out（JPEG）。
//
// 返回：
//   1 成功
//   0 输入格式不支持（调用方回退纯 Go 路径）
//   <0 失败
int jm_restore_jpeg(const char *in, const char *out, int segments) {
    size_t fsize = 0;
    unsigned char *fbuf;
    unsigned char *rgb = NULL;
    unsigned char *mem = NULL;
    unsigned long memSize = 0;
    int w = 0, h = 0;
    int is_webp;
    band_t bands[64];
    struct jpeg_compress_struct c;
    struct jpeg_error_mgr ce;
    size_t stride;
    int i, rc = 0;
    FILE *o;

    if (!in || !out) return -1;
    is_webp = has_suffix(in, ".webp") || has_suffix(in, ".WEBP");
    if (!is_webp && !has_suffix(in, ".jpg") && !has_suffix(in, ".jpeg") &&
        !has_suffix(in, ".JPG") && !has_suffix(in, ".JPEG")) {
        return 0;
    }

    fbuf = read_file(in, &fsize);
    if (!fbuf) return -2;

    if (is_webp) {
        if (!WebPGetInfo(fbuf, fsize, &w, &h)) { free(fbuf); return -3; }
        rgb = (unsigned char *) malloc((size_t) w * (size_t) h * 3);
        if (!rgb) { free(fbuf); return -4; }
        if (!WebPDecodeRGBInto(fbuf, fsize, rgb, (size_t) w * (size_t) h * 3, w * 3)) {
            free(rgb); free(fbuf); return -5;
        }
    } else {
        struct jpeg_decompress_struct d;
        struct jpeg_error_mgr de;
        d.err = jpeg_std_error(&de);
        jpeg_create_decompress(&d);
        jpeg_mem_src(&d, fbuf, (unsigned long) fsize);
        if (jpeg_read_header(&d, TRUE) != JPEG_HEADER_OK) {
            jpeg_destroy_decompress(&d); free(fbuf); return -6;
        }
        d.out_color_space = JCS_RGB;
        jpeg_start_decompress(&d);
        w = (int) d.output_width;
        h = (int) d.output_height;
        rgb = (unsigned char *) malloc((size_t) w * (size_t) h * 3);
        if (!rgb) { jpeg_destroy_decompress(&d); free(fbuf); return -4; }
        stride = (size_t) w * 3;
        while (d.output_scanline < d.output_height) {
            JSAMPROW row = rgb + stride * (size_t) d.output_scanline;
            jpeg_read_scanlines(&d, &row, 1);
        }
        jpeg_finish_decompress(&d);
        jpeg_destroy_decompress(&d);
    }
    free(fbuf);

    if (w <= 0 || h <= 0) { free(rgb); return -7; }
    if (segments > 64) segments = 64;
    if (segments < 1) segments = 1;
    compute_bands(h, segments, bands);

    c.err = jpeg_std_error(&ce);
    jpeg_create_compress(&c);
    jpeg_mem_dest(&c, &mem, &memSize);
    c.image_width = (JDIMENSION) w;
    c.image_height = (JDIMENSION) h;
    c.input_components = 3;
    c.in_color_space = JCS_RGB;
    jpeg_set_defaults(&c);
    jpeg_set_quality(&c, 95, TRUE);
    c.optimize_coding = FALSE;
    jpeg_start_compress(&c, TRUE);

    stride = (size_t) w * 3;
    for (i = 0; i < segments; i++) {
        const unsigned char *base = rgb + stride * (size_t) bands[i].top;
        int remaining = bands[i].height;
        while (remaining > 0) {
            JSAMPROW rows[512];
            int n = remaining > 512 ? 512 : remaining;
            int r;
            JDIMENSION wrote;
            for (r = 0; r < n; r++) rows[r] = (JSAMPROW) (base + stride * (size_t) r);
            wrote = jpeg_write_scanlines(&c, rows, (JDIMENSION) n);
            if (wrote == 0) { rc = -8; break; }
            base += stride * wrote;
            remaining -= (int) wrote;
        }
        if (rc != 0) break;
    }
    if (rc == 0) jpeg_finish_compress(&c);
    jpeg_destroy_compress(&c);
    free(rgb);

    if (rc == 0) {
        o = fopen(out, "wb");
        if (!o) {
            rc = -9;
        } else {
            if (fwrite(mem, 1, memSize, o) != memSize) rc = -9;
            fclose(o);
        }
    }
    free(mem);
    return rc == 0 ? 1 : rc;
}
