/*
 * kb_image.c - KayaOS tarayici resim cozumleyici (PNG / BMP / JPEG / ICO)
 * ------------------------------------------------------------------------
 * Tum pikseller statik havuzlarda tutulur; kmalloc/kfree kullanilmaz.
 * Cikti bicimi: 0xAARRGGBB (alpha ust baytta).
 */
#include "kb_internal.h"
#include "kernel/kstring.h"
#include "kernel/graphics.h"
#include <png.h>
#include <jpeglib.h>
#include <setjmp.h>

typedef struct {
    uint32_t *base;
    size_t    cap;
    size_t   *used;
} kb_pool_t;

static uint32_t g_pixel_pool[KB_MAX_IMAGE_PIXELS];
static size_t   g_pixel_used;
static uint32_t g_favicon_pool[KB_MAX_FAVICON_PIXELS];
static size_t   g_favicon_used;

void kb_images_reset(void) {
    g_pixel_used = 0;
    g_favicon_used = 0;
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool is_png_sig(const uint8_t *d, size_t len) {
    static const uint8_t s[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (len < 8) return false;
    for (int i = 0; i < 8; i++) if (d[i] != s[i]) return false;
    return true;
}
static bool is_bmp_sig(const uint8_t *d, size_t len) { return len > 2 && d[0] == 'B' && d[1] == 'M'; }
static bool is_jpg_sig(const uint8_t *d, size_t len) { return len > 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF; }
static bool is_ico_sig(const uint8_t *d, size_t len) { return len > 6 && d[0] == 0 && d[1] == 0 && d[2] == 1 && d[3] == 0; }

/* Havuzdan n piksel ayirir (used ilerletilmez; basarida commit edilir). */
static uint32_t *pool_reserve(kb_pool_t *p, size_t n) {
    if (n == 0 || *p->used + n > p->cap) return NULL;
    return p->base + *p->used;
}

/* =====================================================================
 * PNG
 * ===================================================================== */

typedef struct { const uint8_t *data; size_t size; size_t offset; } kb_png_reader_t;

static void kb_png_read(png_structp png_ptr, png_bytep out, png_size_t count) {
    kb_png_reader_t *r = (kb_png_reader_t *)png_get_io_ptr(png_ptr);
    if (!r) return;
    if (r->offset >= r->size) { k_memset(out, 0, count); return; }
    if (r->offset + count > r->size) count = (png_size_t)(r->size - r->offset);
    k_memcpy(out, r->data + r->offset, count);
    r->offset += count;
}

static bool kb_decode_png(kb_pool_t *pool, const uint8_t *data, size_t size,
                          int max_w, int max_h, uint32_t **out_pix, int *out_w, int *out_h) {
    kb_png_reader_t reader = { data, size, 0 };
    png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png_ptr) return false;
    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) { png_destroy_read_struct(&png_ptr, NULL, NULL); return false; }
    if (setjmp(png_jmpbuf(png_ptr))) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return false;
    }
    png_set_read_fn(png_ptr, (void *)&reader, kb_png_read);
    png_read_info(png_ptr, info_ptr);

    uint32_t width = png_get_image_width(png_ptr, info_ptr);
    uint32_t height = png_get_image_height(png_ptr, info_ptr);
    png_byte color_type = png_get_color_type(png_ptr, info_ptr);
    png_byte bit_depth = png_get_bit_depth(png_ptr, info_ptr);
    if (width == 0 || height == 0 || width > 8192 || height > 8192) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return false;
    }
    if (bit_depth == 16) png_set_strip_16(png_ptr);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png_ptr);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png_ptr);
    if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png_ptr);
    if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_PALETTE)
        png_set_add_alpha(png_ptr, 0xFF, PNG_FILLER_AFTER);
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
        png_set_gray_to_rgb(png_ptr);
    png_read_update_info(png_ptr, info_ptr);

    size_t row_bytes = png_get_rowbytes(png_ptr, info_ptr);
    uint32_t channels = (uint32_t)(row_bytes / width);
    if (channels < 3 || channels > 4) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return false;
    }
    int step = 1;
    size_t budget = pool->cap - *pool->used;
    if (budget > 400000) budget = 400000;
    for (;;) {
        int ow = (int)((width + (uint32_t)step - 1) / (uint32_t)step);
        int oh = (int)((height + (uint32_t)step - 1) / (uint32_t)step);
        bool ok = (max_w <= 0 || ow <= max_w) && (max_h <= 0 || oh <= max_h) &&
                  ((size_t)ow * (size_t)oh <= budget);
        if (ok || step >= 32) break;
        step *= 2;
    }
    int ow = (int)((width + (uint32_t)step - 1) / (uint32_t)step);
    int oh = (int)((height + (uint32_t)step - 1) / (uint32_t)step);
    size_t out_pixels = (size_t)ow * (size_t)oh;
    size_t need = out_pixels * sizeof(uint32_t) + row_bytes + 16;
    if (*pool->used + need > pool->cap) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return false;
    }
    uint32_t *dst = pool->base + *pool->used;
    uint8_t *row_buf = (uint8_t *)(dst + out_pixels);

    for (uint32_t y = 0; y < height; y++) {
        png_read_row(png_ptr, row_buf, NULL);
        if ((int)(y % (uint32_t)step) != 0) continue;
        int oy = (int)(y / (uint32_t)step);
        if (oy >= oh) continue;
        uint32_t *drow = dst + (size_t)oy * (size_t)ow;
        for (int ox = 0; ox < ow; ox++) {
            uint32_t x = (uint32_t)ox * (uint32_t)step;
            if (x >= width) break;
            const uint8_t *px = row_buf + (size_t)x * channels;
            uint8_t r = px[0], g = px[1], b = px[2];
            uint8_t a = (channels == 4) ? px[3] : 255;
            drow[ox] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    *pool->used += out_pixels;
    *out_pix = dst;
    *out_w = ow;
    *out_h = oh;
    return true;
}
/* =====================================================================
 * BMP / ICO DIB
 * ===================================================================== */

static bool kb_decode_bmp(kb_pool_t *pool, const uint8_t *data, size_t len,
                          bool dib_only, int max_w, int max_h,
                          uint32_t **out_pix, int *out_w, int *out_h) {
    uint32_t pixel_offset, dib;
    int32_t w, hraw;
    uint16_t bpp;
    uint32_t comp;
    if (!dib_only) {
        if (len < 54 || !is_bmp_sig(data, len)) return false;
        pixel_offset = rd32(data + 10);
        dib = rd32(data + 14);
        if (dib < 40) return false;
        w = (int32_t)rd32(data + 18);
        hraw = (int32_t)rd32(data + 22);
        bpp = rd16(data + 28);
        comp = rd32(data + 30);
    } else {
        if (len < 40) return false;
        dib = rd32(data);
        if (dib < 40) return false;
        pixel_offset = 14 + dib; /* dosya basi eklenmis gibi dusunulur */
        w = (int32_t)rd32(data + 4);
        hraw = (int32_t)rd32(data + 8);
        bpp = rd16(data + 14);
        comp = rd32(data + 16);
    }
    if (w <= 0 || w > 4096 || hraw == 0) return false;
    int height = (hraw < 0) ? -hraw : hraw;
    bool top_down = (hraw < 0);
    if (dib_only) {
        if ((height & 1) == 0 && height >= 2) height /= 2;
        top_down = false;
    }
    if (height <= 0 || height > 4096) return false;
    if (bpp != 24 && bpp != 32) return false;
    if (comp != 0) return false;
    size_t bytes_pp = bpp / 8;
    size_t stride = (((size_t)w * bpp + 31) / 32) * 4;
    size_t start = dib_only ? (size_t)dib : (size_t)pixel_offset;
    if (start + stride * (size_t)height > len) return false;

    int step = 1;
    size_t budget = pool->cap - *pool->used;
    if (budget > 400000) budget = 400000;
    for (;;) {
        int ow = ((int)w + step - 1) / step;
        int oh = (height + step - 1) / step;
        bool ok = (max_w <= 0 || ow <= max_w) && (max_h <= 0 || oh <= max_h) &&
                  ((size_t)ow * (size_t)oh <= budget);
        if (ok || step >= 32) break;
        step *= 2;
    }
    int ow = ((int)w + step - 1) / step;
    int oh = (height + step - 1) / step;
    size_t out_pixels = (size_t)ow * (size_t)oh;
    uint32_t *dst = pool_reserve(pool, out_pixels);
    if (!dst) return false;

    bool use_alpha = false;
    if (bpp == 32) {
        for (int y = 0; y < height && !use_alpha; y += (height > 64 ? height / 64 : 1)) {
            int sy = top_down ? y : height - 1 - y;
            const uint8_t *row = data + start + (size_t)sy * stride;
            for (int x = 0; x < (int)w; x++) {
                if (row[(size_t)x * 4 + 3] != 0) { use_alpha = true; break; }
            }
        }
    }
    for (int oy = 0; oy < oh; oy++) {
        int y = oy * step;
        if (y >= height) break;
        int sy = top_down ? y : height - 1 - y;
        const uint8_t *row = data + start + (size_t)sy * stride;
        uint32_t *drow = dst + (size_t)oy * (size_t)ow;
        for (int ox = 0; ox < ow; ox++) {
            int x = ox * step;
            if (x >= (int)w) break;
            const uint8_t *px = row + (size_t)x * bytes_pp;
            uint8_t b = px[0], g = px[1], r = px[2];
            uint8_t a = (bpp == 32) ? (use_alpha ? px[3] : 255) : 255;
            drow[ox] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
    *pool->used += out_pixels;
    *out_pix = dst;
    *out_w = ow;
    *out_h = oh;
    return true;
}

/* =====================================================================
 * JPEG (libjpeg-turbo)
 * ===================================================================== */

typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf jb;
} kb_jerr_t;

static void kb_jpeg_error_exit(j_common_ptr cinfo) {
    kb_jerr_t *e = (kb_jerr_t *)cinfo->err;
    longjmp(e->jb, 1);
}

static bool kb_decode_jpeg(kb_pool_t *pool, const uint8_t *data, size_t len,
                           int max_w, int max_h, uint32_t **out_pix, int *out_w, int *out_h) {
    struct jpeg_decompress_struct cinfo;
    kb_jerr_t jerr;
    k_memset(&cinfo, 0, sizeof(cinfo));
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = kb_jpeg_error_exit;
    if (setjmp(jerr.jb)) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, (const unsigned char *)data, (unsigned long)len);
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    cinfo.out_color_space = JCS_RGB;
    size_t budget = pool->cap - *pool->used;
    if (budget > 400000) budget = 400000;
    int denom = 1;
    for (;;) {
        cinfo.scale_num = 1;
        cinfo.scale_denom = (unsigned int)denom;
        jpeg_calc_output_dimensions(&cinfo);
        unsigned ow = cinfo.output_width, oh = cinfo.output_height;
        bool ok = ow > 0 && oh > 0 &&
                  (max_w <= 0 || ow <= (unsigned)max_w) &&
                  (max_h <= 0 || oh <= (unsigned)max_h) &&
                  ((size_t)ow * (size_t)oh <= budget);
        if (ok || denom >= 8) break;
        denom *= 2;
    }
    if (cinfo.output_width == 0 || cinfo.output_height == 0) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    jpeg_start_decompress(&cinfo);
    int ow = (int)cinfo.output_width, oh = (int)cinfo.output_height;
    int comps = cinfo.output_components;
    if (comps < 1 || comps > 4) { jpeg_destroy_decompress(&cinfo); return false; }
    size_t out_pixels = (size_t)ow * (size_t)oh;
    size_t row_bytes = (size_t)ow * (size_t)comps;
    size_t need = out_pixels * 4 + row_bytes + 16;
    if (*pool->used + need > pool->cap) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    uint32_t *dst = pool->base + *pool->used;
    uint8_t *row = (uint8_t *)(dst + out_pixels);
    int y = 0;
    while (cinfo.output_scanline < cinfo.output_height && y < oh) {
        JSAMPROW rows[1] = { row };
        if (jpeg_read_scanlines(&cinfo, rows, 1) != 1) break;
        uint32_t *drow = dst + (size_t)y * (size_t)ow;
        for (int x = 0; x < ow; x++) {
            uint8_t r, g, b;
            if (comps == 1) { r = g = b = row[x]; }
            else { r = row[x * comps]; g = row[x * comps + 1]; b = row[x * comps + 2]; }
            drow[x] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
        y++;
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    if (y <= 0) return false;
    *pool->used += out_pixels;
    *out_pix = dst;
    *out_w = ow;
    *out_h = y;
    return true;
}

/* =====================================================================
 * GENEL COZUMLEME + FAVICON
 * ===================================================================== */

static bool kb_decode_any(kb_pool_t *pool, const uint8_t *data, size_t len,
                          int max_w, int max_h, uint32_t **out_pix, int *out_w, int *out_h) {
    if (!data || len < 4) return false;
    if (is_png_sig(data, len)) return kb_decode_png(pool, data, len, max_w, max_h, out_pix, out_w, out_h);
    if (is_bmp_sig(data, len)) return kb_decode_bmp(pool, data, len, false, max_w, max_h, out_pix, out_w, out_h);
    if (is_jpg_sig(data, len)) return kb_decode_jpeg(pool, data, len, max_w, max_h, out_pix, out_w, out_h);
    return false;
}

bool kb_image_decode(kb_image_t *img, const uint8_t *data, size_t len,
                     int max_w, int max_h) {
    if (!img) return false;
    img->loaded = false;
    img->pixels = NULL;
    img->width = 0;
    img->height = 0;
    if (!data || len < 4) return false;
    kb_pool_t pool = { g_pixel_pool, KB_MAX_IMAGE_PIXELS, &g_pixel_used };
    uint32_t *pix = NULL; int w = 0, h = 0;
    bool ok = false;
    if (is_png_sig(data, len)) ok = kb_decode_png(&pool, data, len, max_w, max_h, &pix, &w, &h);
    else if (is_bmp_sig(data, len)) ok = kb_decode_bmp(&pool, data, len, false, max_w, max_h, &pix, &w, &h);
    else if (is_jpg_sig(data, len)) ok = kb_decode_jpeg(&pool, data, len, max_w, max_h, &pix, &w, &h);
    if (!ok) return false;
    img->pixels = pix;
    img->width = w;
    img->height = h;
    img->loaded = true;
    return true;
}

bool kb_favicon_decode(const uint8_t *data, size_t len, int max_w, int max_h,
                       uint32_t **out_pixels, int *out_w, int *out_h) {
    if (!data || len < 4) return false;
    kb_pool_t pool = { g_favicon_pool, KB_MAX_FAVICON_PIXELS, &g_favicon_used };
    uint32_t *pix = NULL; int w = 0, h = 0;
    if (is_ico_sig(data, len)) {
        int count = (int)rd16(data + 4);
        if (count <= 0) return false;
        const uint8_t *e = data + 6;
        if (len < 6 + 16) return false;
        uint32_t isize = rd32(e + 8);
        uint32_t ioff = rd32(e + 12);
        if ((size_t)ioff + (size_t)isize > len || isize < 8) return false;
        const uint8_t *img = data + ioff;
        if (is_png_sig(img, isize)) {
            if (!kb_decode_png(&pool, img, isize, max_w, max_h, &pix, &w, &h)) return false;
        } else {
            if (!kb_decode_bmp(&pool, img, isize, true, max_w, max_h, &pix, &w, &h)) return false;
        }
    } else {
        if (!kb_decode_any(&pool, data, len, max_w, max_h, &pix, &w, &h)) return false;
    }
    *out_pixels = pix;
    *out_w = w;
    *out_h = h;
    return true;
}

/* =====================================================================
 * OLCEKLI RGBA BLIT (arka tampona, kırpma dikdortgeni icinde)
 * ===================================================================== */

void kb_blit_rgba_scaled(const uint32_t *src, int sw, int sh,
                         int dx, int dy, int dw, int dh,
                         int clip_x, int clip_y, int clip_w, int clip_h) {
    if (!src || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    uint32_t *bb = graphics_get_backbuffer();
    if (!bb) return;
    int scr_w = (int)graphics_width();
    int scr_h = (int)graphics_height();
    int x0 = dx, y0 = dy, x1 = dx + dw, y1 = dy + dh;
    if (x0 < clip_x) x0 = clip_x;
    if (y0 < clip_y) y0 = clip_y;
    if (x1 > clip_x + clip_w) x1 = clip_x + clip_w;
    if (y1 > clip_y + clip_h) y1 = clip_y + clip_h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > scr_w) x1 = scr_w;
    if (y1 > scr_h) y1 = scr_h;
    if (x0 >= x1 || y0 >= y1) return;

    for (int y = y0; y < y1; y++) {
        int sy = ((y - dy) * sh) / dh;
        if (sy < 0) sy = 0;
        if (sy >= sh) sy = sh - 1;
        const uint32_t *srow = src + (size_t)sy * (size_t)sw;
        uint32_t *drow = bb + (size_t)y * (size_t)scr_w;
        for (int x = x0; x < x1; x++) {
            int sx = ((x - dx) * sw) / dw;
            if (sx < 0) sx = 0;
            if (sx >= sw) sx = sw - 1;
            uint32_t color = srow[sx];
            uint8_t a = (uint8_t)(color >> 24);
            if (a == 0) continue;
            if (a == 255) {
                drow[x] = 0xFF000000u | (color & 0x00FFFFFFu);
            } else {
                uint32_t bg = drow[x];
                uint32_t rb = (((color & 0x00FF00FFu) * a) + ((bg & 0x00FF00FFu) * (255 - a))) >> 8;
                uint32_t g  = (((color & 0x0000FF00u) * a) + ((bg & 0x0000FF00u) * (255 - a))) >> 8;
                drow[x] = 0xFF000000u | (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
            }
        }
    }
}

