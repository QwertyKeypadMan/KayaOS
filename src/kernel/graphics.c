#include "kernel/graphics.h"
#include "kernel/kstring.h"
#include <string.h> 
#include <stdint.h>
#include <stdbool.h>
#include <emmintrin.h> /* 🚀 SSE2 SIMD Intrinsics */
#include <xmmintrin.h> /* _mm_sfence için */

/* ---- 📦 ÇEKİRDEK GLOBAL EKRAN DURUMU ---- */
uint8_t *framebuffer;      /* Gerçek VRAM Adresi (Front Buffer) */
uint32_t fb_width;
uint32_t fb_height;
uint32_t fb_pitch;
uint8_t fb_bpp;
static bool fb_ready = false;

/* Bootloader'ın ekran kartı bit dizilimine göre dinamik renk ayarlama maskeleri */
static uint8_t red_position;
static uint8_t red_size;
static uint8_t green_position;
static uint8_t green_size;
static uint8_t blue_position;
static uint8_t blue_size;

/* ---- 🛡️ KIRPMA BÖLGESİ (CLIP RECTANGLE - NUKLEAR İÇİN HAYATİ) ---- */
static int clip_x0;
static int clip_y0;
static int clip_x1;
static int clip_y1;

/* ---- 🎛️ ARKA TAMPON (DOUBLE-BUFFERING) MİMARİSİ ---- */
#define GRAPHICS_BACKBUFFER_MAX_BYTES (4u * 1024u * 1024u) /* Max 4MB sayfa hizalamalı tampon */
static uint8_t back_buffer[GRAPHICS_BACKBUFFER_MAX_BYTES] __attribute__((aligned(4096)));
static bool backbuffer_enabled = false;

/* ---- 🚨 KİRLİ BÖLGE (DIRTY RECTANGLE) TAKİBİ ---- */
static int dirty_min_x;
static int dirty_min_y;
static int dirty_max_x;
static int dirty_max_y;
static bool dirty_any = false;

/* ---- 💾 DIŞ BAĞLANTILAR (KERNEL ALLOCATOR & STRINGS) ---- */
extern void kserial_write(const char *str);

/* ---- 📐 STB_TRUETYPE ENTEGRASYON MATEMATİĞİ ---- */
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_memcpy k_memcpy
#define STB_TRUETYPE_H

#define STBTT_malloc(x,u)   k_malloc(x)
#define STBTT_free(x,u)    k_free(x)
#define STBTT_strlen(x)    k_strlen(x)
#define STBTT_memset(d,v,c) k_memset(d,v,c)
#define STBTT_memcpy(d,s,c) k_memcpy(d,s,c)
#define STBTT_assert(x)    do { if(!(x)) { /* Kernel Panic */ } } while(0)

static void kserial_write_hex(uint32_t value)
{
    char buf[11];
    const char *hex = "0123456789ABCDEF";

    buf[0] = '0';
    buf[1] = 'x';

    for (int i = 0; i < 8; i++) {
        buf[9 - i] = hex[value & 0xF];
        value >>= 4;
    }

    buf[10] = '\0';

    kserial_write(buf);
}

static inline float k_fabs(float x) { return x < 0 ? -x : x; }
#define STBTT_fabs(x)      k_fabs(x)

static inline float k_floor(float x) {
    int i = (int)x;
    return (x < i) ? (float)(i - 1) : (float)i;
}
#define STBTT_floor(x)     k_floor(x)

static inline float k_ceil(float x) {
    int i = (int)x;
    return (x > i) ? (float)(i + 1) : (float)i;
}
#define STBTT_ceil(x)      k_ceil(x)

static inline float k_sqrt(float x) {
    if (x <= 0.0f) return 0.0f;
    float z = x;
    for (int i = 0; i < 10; i++) {
        z = 0.5f * (z + x / z);
    }
    return z;
}
#define STBTT_sqrt(x)      k_sqrt(x)

static inline float k_fmod(float x, float y) {
    if (y == 0.0f) return 0.0f;
    float quotient = (float)((int)(x / y));
    return x - quotient * y;
}
#define STBTT_fmod(x, y)     k_fmod(x, y)

static inline float k_pow(float base, float exp) {
    if (exp == 0.0f) return 1.0f;
    if (base == 0.0f) return 0.0f;
    float result = 1.0f;
    int num = (int)(k_fabs(exp));
    for(int i = 0; i < num; i++) result *= base;
    if (exp < 0.0f) return 1.0f / result;
    return result;
}
#define STBTT_pow(x,y)     k_pow(x,y)

static inline float k_cos(float x) {
    float x2 = x * x;
    return 1.0f - (x2 / 2.0f) + (x2 * x2 / 24.0f);
}
#define STBTT_cos(x)       k_cos(x)

static inline float k_acos(float x) {
    if (x < -1.0f) x = -1.0f;
    if (x > 1.0f) x = 1.0f;
    float root = k_sqrt(1.0f - x);
    float result = 1.570796f - (0.570796f * x);
    return root * result;
}
#define STBTT_acos(x)      k_acos(x)

#include "kernel/stb_truetype.h"

/* ---- 🚨 KİRLİ BÖLGE VE BLITTING YÖNETİCİLERİ ---- */
static inline void mark_dirty(int x0, int y0, int x1, int y1) {
    if (x1 <= x0 || y1 <= y0) return;
    if (!dirty_any) {
        dirty_min_x = x0; dirty_min_y = y0;
        dirty_max_x = x1; dirty_max_y = y1;
        dirty_any = true;
        return;
    }
    if (x0 < dirty_min_x) dirty_min_x = x0;
    if (y0 < dirty_min_y) dirty_min_y = y0;
    if (x1 > dirty_max_x) dirty_max_x = x1;
    if (y1 > dirty_max_y) dirty_max_y = y1;
}

static inline void mark_dirty_all(void) {
    dirty_min_x = 0;
    dirty_min_y = 0;
    dirty_max_x = (int)fb_width;
    dirty_max_y = (int)fb_height;
    dirty_any = true;
}

/* 🚀 SSE2 İLE HIZLANDIRILMIŞ BELLEK KOPYALAMA (128-bit SIMD) */
static inline void fast_copy(void *dest, const void *src, size_t bytes) {
    uint8_t *d = (uint8_t *)dest;
    const uint8_t *s = (const uint8_t *)src;

    size_t i = 0;
    size_t vec_bytes = bytes - (bytes % 16);

    for (; i < vec_bytes; i += 16) {
        __m128i data = _mm_loadu_si128((const __m128i *)(const void *)(s + i));
        _mm_storeu_si128((__m128i *)(void *)(d + i), data);
    }

    for (; i < bytes; i++) {
        d[i] = s[i];
    }
}

/* 🚀 SSE2 NON-TEMPORAL STORE (VRAM YAZIMLARI İÇİN ÖNBELLEK KİRLETMEYEN AŞIRI HIZLI KOPYALAMA) */
static inline void vram_copy_sse2(void *dest, const void *src, size_t bytes) {
    uint8_t *d = (uint8_t *)dest;
    const uint8_t *s = (const uint8_t *)src;

    size_t i = 0;
    size_t vec_bytes = bytes - (bytes % 16);

    if (((uintptr_t)d % 16 == 0) && ((uintptr_t)s % 16 == 0)) {
        for (; i < vec_bytes; i += 16) {
            __m128i data = _mm_load_si128((const __m128i *)(const void *)(s + i));
            _mm_stream_si128((__m128i *)(void *)(d + i), data);
        }
    } else {
        for (; i < vec_bytes; i += 16) {
            __m128i data = _mm_loadu_si128((const __m128i *)(const void *)(s + i));
            _mm_storeu_si128((__m128i *)(void *)(d + i), data);
        }
    }

    for (; i < bytes; i++) {
        d[i] = s[i];
    }
}

/* ---- 🎨 DİNAMİK RENK PAKETLEME ÇARKLARI ---- */
uint32_t graphics_rgb(uint8_t red, uint8_t green, uint8_t blue) {
    return ((uint32_t)red << 16) | ((uint32_t)green << 8) | blue;
}

static inline uint32_t channel_value(uint8_t value, uint8_t mask_size) {
    if (mask_size == 0) return 0;
    if (mask_size >= 8) return (uint32_t)value << (mask_size - 8);
    return (uint32_t)value >> (8 - mask_size);
}

void set_framebuffer_ptr(uint8_t *new_address) {
    framebuffer = new_address;
}

static inline uint32_t pack_color(uint32_t rgb) {
    /* Fast path for standard 32bpp XRGB/ARGB */
    if (fb_bpp == 32 && red_position == 16 && green_position == 8 && blue_position == 0) {
        return rgb;
    }

    uint8_t red   = (uint8_t)((rgb >> 16) & 0xFF);
    uint8_t green = (uint8_t)((rgb >> 8) & 0xFF);
    uint8_t blue  = (uint8_t)(rgb & 0xFF);

    return (channel_value(red, red_size) << red_position) |
           (channel_value(green, green_size) << green_position) |
           (channel_value(blue, blue_size) << blue_position);
}

static inline uint32_t unpack_channel(uint32_t native, uint8_t position, uint8_t size) {
    if (size == 0) return 0;
    uint32_t mask = (size >= 32) ? 0xFFFFFFFFu : ((1u << size) - 1u);
    uint32_t value = (native >> position) & mask;
    if (size >= 8) return value >> (size - 8);
    return value << (8 - size);
}

static inline uint32_t unpack_color(uint32_t native) {
    if (fb_bpp == 32 && red_position == 16 && green_position == 8 && blue_position == 0) {
        return native & 0x00FFFFFF;
    }

    uint8_t r = (uint8_t)unpack_channel(native, red_position, red_size);
    uint8_t g = (uint8_t)unpack_channel(native, green_position, green_size);
    uint8_t b = (uint8_t)unpack_channel(native, blue_position, blue_size);
    return graphics_rgb(r, g, b);
}

static inline uint32_t blend_rgb(uint32_t bg, uint32_t fg, uint8_t alpha) {
    if (alpha == 0) return bg;
    if (alpha == 255) return fg;

    uint32_t bg_r = (bg >> 16) & 0xFF;
    uint32_t bg_g = (bg >> 8) & 0xFF;
    uint32_t bg_b = bg & 0xFF;

    uint32_t fg_r = (fg >> 16) & 0xFF;
    uint32_t fg_g = (fg >> 8) & 0xFF;
    uint32_t fg_b = fg & 0xFF;

    uint32_t r = bg_r + (uint32_t)(((int32_t)fg_r - (int32_t)bg_r) * alpha >> 8);
    uint32_t g = bg_g + (uint32_t)(((int32_t)fg_g - (int32_t)bg_g) * alpha >> 8);
    uint32_t b = bg_b + (uint32_t)(((int32_t)fg_b - (int32_t)bg_b) * alpha >> 8);

    return (r << 16) | (g << 8) | b;
}

uint32_t blend_colors(uint32_t fg, uint32_t bg, uint8_t alpha) {
    return blend_rgb(bg, fg, alpha);
}

/* ---- 🔧 TEK PİKSEL OKUMA/YAZMA ÇEKİRDEĞİ ---- */
static inline uint32_t read_native_pixel(const uint8_t *p) {
    if (fb_bpp == 32) return *(const uint32_t *)p;
    if (fb_bpp == 24) return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
    if (fb_bpp == 16) return *(const uint16_t *)p;
    return 0;
}

static inline void write_native_pixel(uint8_t *p, uint32_t packed) {
    if (fb_bpp == 32) {
        *(uint32_t *)p = packed;
    } else if (fb_bpp == 24) {
        p[0] = (uint8_t)(packed & 0xFF);
        p[1] = (uint8_t)((packed >> 8) & 0xFF);
        p[2] = (uint8_t)((packed >> 16) & 0xFF);
    } else if (fb_bpp == 16) {
        *(uint16_t *)p = (uint16_t)packed;
    }
}

/* 🚀 SSE2 DOKUNUŞU: SATIR DOLDURMADA TEK SEFERDE 4/8 PİKSEL YAZMA */
static inline void fill_scanline_fast(uint8_t *row_ptr, int width, uint32_t packed) {
    if (fb_bpp == 32) {
        uint32_t *p = (uint32_t *)row_ptr;
        int i = 0;

        if (width >= 4) {
            __m128i color_vec = _mm_set1_epi32((int)packed);
            int vec_end = width - (width % 4);

            for (; i < vec_end; i += 4) {
                _mm_storeu_si128((__m128i *)(p + i), color_vec);
            }
        }

        for (; i < width; i++) p[i] = packed;
    } else if (fb_bpp == 16) {
        uint16_t *p = (uint16_t *)row_ptr;
        uint16_t v = (uint16_t)packed;
        int i = 0;

        if (width >= 8) {
            __m128i color_vec = _mm_set1_epi16((short)v);
            int vec_end = width - (width % 8);

            for (; i < vec_end; i += 8) {
                _mm_storeu_si128((__m128i *)(p + i), color_vec);
            }
        }

        for (; i < width; i++) p[i] = v;
    } else if (fb_bpp == 24) {
        uint8_t *p = row_ptr;
        uint8_t b0 = (uint8_t)(packed & 0xFF);
        uint8_t b1 = (uint8_t)((packed >> 8) & 0xFF);
        uint8_t b2 = (uint8_t)((packed >> 16) & 0xFF);
        for (int i = 0; i < width; i++) {
            p[0] = b0; p[1] = b1; p[2] = b2;
            p += 3;
        }
    }
}

/* ---- 🎛️ KIRPMA AYARLARI ---- */
void graphics_set_clip(int32_t x, int32_t y, int32_t w, int32_t h) {
    int32_t x1 = x + w;
    int32_t y1 = y + h;

    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > (int32_t)fb_width)  x1 = (int32_t)fb_width;
    if (y1 > (int32_t)fb_height) y1 = (int32_t)fb_height;

    clip_x0 = x;  clip_y0 = y;
    clip_x1 = (x1 < x) ? x : x1;
    clip_y1 = (y1 < y) ? y : y1;
}

void graphics_reset_clip(void) {
    clip_x0 = 0;
    clip_y0 = 0;
    clip_x1 = (int)fb_width;
    clip_y1 = (int)fb_height;
}

/* ---- 🛡️ TEK PİKSEL MOTORU ---- */
void graphics_draw_pixel(int x, int y, uint32_t color) {
    if (!fb_ready || x < clip_x0 || x >= clip_x1 || y < clip_y0 || y >= clip_y1) {
        return;
    }

    uint32_t packed = pack_color(color);
    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint8_t *pixel  = target + (uint32_t)y * fb_pitch + (uint32_t)x * (fb_bpp / 8);

    write_native_pixel(pixel, packed);

    if (backbuffer_enabled) {
        mark_dirty(x, y, x + 1, y + 1);
    }
}

/* ---- 📐 GEOMETRİK İLKEL ÇİZİM MOTORU ---- */
void graphics_fill_rect(int x, int y, int width, int height, uint32_t color) {
    if (!fb_ready || width <= 0 || height <= 0) return;

    int x0 = x, y0 = y;
    int x1 = x + width, y1 = y + height;

    if (x0 < clip_x0) x0 = clip_x0;
    if (y0 < clip_y0) y0 = clip_y0;
    if (x1 > clip_x1) x1 = clip_x1;
    if (y1 > clip_y1) y1 = clip_y1;
    if (x0 >= x1 || y0 >= y1) return;

    uint32_t packed = pack_color(color);
    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint32_t bypp = fb_bpp / 8;
    int row_width = x1 - x0;
    uint8_t *row_ptr = target + (uint32_t)y0 * fb_pitch + (uint32_t)x0 * bypp;

    for (int row = y0; row < y1; row++) {
        fill_scanline_fast(row_ptr, row_width, packed);
        row_ptr += fb_pitch;
    }

    if (backbuffer_enabled) {
        mark_dirty(x0, y0, x1, y1);
    }
}

void graphics_fill_rect_alpha(int x, int y, int width, int height, uint32_t color, uint8_t alpha) {
    if (!fb_ready || width <= 0 || height <= 0 || alpha == 0) return;
    if (alpha == 255) {
        graphics_fill_rect(x, y, width, height, color);
        return;
    }

    int x0 = x, y0 = y;
    int x1 = x + width, y1 = y + height;
    if (x0 < clip_x0) x0 = clip_x0;
    if (y0 < clip_y0) y0 = clip_y0;
    if (x1 > clip_x1) x1 = clip_x1;
    if (y1 > clip_y1) y1 = clip_y1;
    if (x0 >= x1 || y0 >= y1) return;

    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint32_t bypp = fb_bpp / 8;

    for (int row = y0; row < y1; row++) {
        uint8_t *p = target + (uint32_t)row * fb_pitch + (uint32_t)x0 * bypp;
        for (int col = x0; col < x1; col++) {
            uint32_t bg = unpack_color(read_native_pixel(p));
            uint32_t blended = blend_rgb(bg, color, alpha);
            write_native_pixel(p, pack_color(blended));
            p += bypp;
        }
    }

    if (backbuffer_enabled) {
        mark_dirty(x0, y0, x1, y1);
    }
}

void graphics_draw_rect(int x, int y, int width, int height, uint32_t color) {
    graphics_fill_rect(x, y, width, 1, color);
    graphics_fill_rect(x, y + height - 1, width, 1, color);
    graphics_fill_rect(x, y, 1, height, color);
    graphics_fill_rect(x + width - 1, y, 1, height, color);
}

void graphics_draw_line(int x0, int y0, int x1, int y1, uint32_t color) {
    if (y0 == y1) {
        int left = (x0 < x1) ? x0 : x1;
        int w = (x0 < x1) ? (x1 - x0 + 1) : (x0 - x1 + 1);
        graphics_fill_rect(left, y0, w, 1, color);
        return;
    }
    if (x0 == x1) {
        int top = (y0 < y1) ? y0 : y1;
        int h = (y0 < y1) ? (y1 - y0 + 1) : (y0 - y1 + 1);
        graphics_fill_rect(x0, top, 1, h, color);
        return;
    }

    int dx = (x1 - x0 >= 0) ? x1 - x0 : x0 - x1;
    int sx = (x0 < x1) ? 1 : -1;
    int dy = (y1 - y0 >= 0) ? y0 - y1 : y1 - y0;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    while (1) {
        graphics_draw_pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void graphics_draw_triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t color) {
    graphics_draw_line(x0, y0, x1, y1, color);
    graphics_draw_line(x1, y1, x2, y2, color);
    graphics_draw_line(x2, y2, x0, y0, color);
}

void graphics_draw_rounded_rect(int x, int y, int w, int h, int r, uint32_t color) {
    if (!fb_ready || w <= 0 || h <= 0) return;
    if (r < 0) r = 0;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;

    if (r == 0) {
        graphics_fill_rect(x, y, w, h, color);
        return;
    }

    if (h > 2 * r) {
        graphics_fill_rect(x, y + r, w, h - 2 * r, color);
    }

    for (int band = 0; band < 2; band++) {
        for (int row = 0; row < r; row++) {
            int cy = (band == 0) ? row : (h - r + row);
            int local_cy = (band == 0) ? row : (r - 1 - row);
            int dy = r - 1 - local_cy;
            int py = y + cy;

            int inset = r;
            for (int cx = 0; cx < r; cx++) {
                int dx = r - 1 - cx;
                if (dx * dx + dy * dy <= r * r) { inset = cx; break; }
            }

            for (int cx = inset; cx < r; cx++) {
                int dx = r - 1 - cx;
                if (dx * dx + dy * dy <= r * r) {
                    graphics_draw_pixel(x + cx, py, color);
                    graphics_draw_pixel(x + w - 1 - cx, py, color);
                }
            }

            if (w - 2 * r > 0) {
                graphics_fill_rect(x + r, py, w - 2 * r, 1, color);
            }
        }
    }
}

void graphics_clear(uint32_t color) {
    graphics_fill_rect(0, 0, (int)fb_width, (int)fb_height, color);
}

void graphics_fill_gradient_v(int x, int y, int width, int height, uint32_t color_top, uint32_t color_bottom) {
    if (!fb_ready || width <= 0 || height <= 0) return;

    int x0 = x, y0 = y;
    int x1 = x + width, y1 = y + height;
    if (x0 < clip_x0) x0 = clip_x0;
    if (y0 < clip_y0) y0 = clip_y0;
    if (x1 > clip_x1) x1 = clip_x1;
    if (y1 > clip_y1) y1 = clip_y1;
    if (x0 >= x1 || y0 >= y1) return;

    int tr = (int)((color_top >> 16) & 0xFF);
    int tg = (int)((color_top >> 8) & 0xFF);
    int tb = (int)(color_top & 0xFF);
    int br = (int)((color_bottom >> 16) & 0xFF);
    int bg = (int)((color_bottom >> 8) & 0xFF);
    int bb = (int)(color_bottom & 0xFF);

    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint32_t bypp = fb_bpp / 8;
    int row_width = x1 - x0;

    for (int row = y0; row < y1; row++) {
        int t = (height <= 1) ? 0 : (((row - y) * 255) / (height - 1));
        uint8_t r = (uint8_t)(tr + ((br - tr) * t) / 255);
        uint8_t g = (uint8_t)(tg + ((bg - tg) * t) / 255);
        uint8_t b = (uint8_t)(tb + ((bb - tb) * t) / 255);
        uint32_t packed = pack_color(graphics_rgb(r, g, b));

        uint8_t *row_ptr = target + (uint32_t)row * fb_pitch + (uint32_t)x0 * bypp;
        fill_scanline_fast(row_ptr, row_width, packed);
    }

    if (backbuffer_enabled) {
        mark_dirty(x0, y0, x1, y1);
    }
}

void graphics_copy_rect(int dst_x, int dst_y, int src_x, int src_y, int w, int h) {
    if (!fb_ready || w <= 0 || h <= 0) return;

    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint32_t bypp = fb_bpp / 8;
    size_t row_bytes = (size_t)w * bypp;

    if (dst_y <= src_y) {
        for (int row = 0; row < h; row++) {
            fast_copy(
                target + (size_t)(dst_y + row) * fb_pitch + (size_t)dst_x * bypp,
                target + (size_t)(src_y + row) * fb_pitch + (size_t)src_x * bypp,
                row_bytes);
        }
    } else {
        for (int row = h - 1; row >= 0; row--) {
            fast_copy(
                target + (size_t)(dst_y + row) * fb_pitch + (size_t)dst_x * bypp,
                target + (size_t)(src_y + row) * fb_pitch + (size_t)src_x * bypp,
                row_bytes);
        }
    }

    if (backbuffer_enabled) {
        mark_dirty(dst_x, dst_y, dst_x + w, dst_y + h);
    }
}

void graphics_blit_argb(int x, int y, int w, int h, const uint32_t *pixels) {
    if (!fb_ready || pixels == 0 || w <= 0 || h <= 0) return;

    int sx0 = 0, sy0 = 0, sx1 = w, sy1 = h;
    int dx0 = x, dy0 = y;

    if (dx0 < clip_x0) { sx0 += clip_x0 - dx0; dx0 = clip_x0; }
    if (dy0 < clip_y0) { sy0 += clip_y0 - dy0; dy0 = clip_y0; }
    int dx1 = x + w, dy1 = y + h;
    if (dx1 > clip_x1) { sx1 -= dx1 - clip_x1; dx1 = clip_x1; }
    if (dy1 > clip_y1) { sy1 -= dy1 - clip_y1; dy1 = clip_y1; }
    if (sx0 >= sx1 || sy0 >= sy1) return;

    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint32_t bypp = fb_bpp / 8;

    for (int row = sy0; row < sy1; row++) {
        const uint32_t *src_row = pixels + (size_t)row * w;
        uint8_t *dst = target + (uint32_t)(dy0 + (row - sy0)) * fb_pitch + (uint32_t)dx0 * bypp;

        for (int col = sx0; col < sx1; col++) {
            uint32_t argb = src_row[col];
            uint8_t alpha = (uint8_t)(argb >> 24);

            if (alpha != 0) {
                uint32_t rgb = argb & 0x00FFFFFF;
                if (alpha == 255) {
                    write_native_pixel(dst, pack_color(rgb));
                } else {
                    uint32_t bg = unpack_color(read_native_pixel(dst));
                    write_native_pixel(dst, pack_color(blend_rgb(bg, rgb, alpha)));
                }
            }
            dst += bypp;
        }
    }

    if (backbuffer_enabled) {
        mark_dirty(dx0, dy0, dx1, dy1);
    }
}

/* ---- 🖱️ YAZILIMSAL İMLEÇ (SAVE-UNDER) ---- */
#define CURSOR_MAX_DIM 32
static uint32_t cursor_backing[CURSOR_MAX_DIM * CURSOR_MAX_DIM];
static int cursor_saved_x = 0, cursor_saved_y = 0;
static int cursor_saved_w = 0, cursor_saved_h = 0;
static bool cursor_is_saved = false;

static void cursor_save_region(int x, int y, int w, int h) {
    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint32_t bypp = fb_bpp / 8;

    for (int row = 0; row < h; row++) {
        uint8_t *p = target + (uint32_t)(y + row) * fb_pitch + (uint32_t)x * bypp;
        for (int col = 0; col < w; col++) {
            cursor_backing[row * w + col] = unpack_color(read_native_pixel(p));
            p += bypp;
        }
    }

    cursor_saved_x = x; cursor_saved_y = y;
    cursor_saved_w = w; cursor_saved_h = h;
    cursor_is_saved = true;
}

void graphics_cursor_hide(void) {
    if (!fb_ready || !cursor_is_saved) return;

    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint32_t bypp = fb_bpp / 8;

    for (int row = 0; row < cursor_saved_h; row++) {
        uint8_t *p = target + (uint32_t)(cursor_saved_y + row) * fb_pitch + (uint32_t)cursor_saved_x * bypp;
        for (int col = 0; col < cursor_saved_w; col++) {
            write_native_pixel(p, pack_color(cursor_backing[row * cursor_saved_w + col]));
            p += bypp;
        }
    }

    if (backbuffer_enabled) {
        mark_dirty(cursor_saved_x, cursor_saved_y,
                   cursor_saved_x + cursor_saved_w, cursor_saved_y + cursor_saved_h);
    }

    cursor_is_saved = false;
}

uint32_t *graphics_get_backbuffer(void) {
    return (uint32_t *)back_buffer;
}

void graphics_cursor_show(int x, int y, const uint32_t *argb, int w, int h) {
    if (!fb_ready || argb == 0 || w <= 0 || h <= 0) return;
    if (w > CURSOR_MAX_DIM) w = CURSOR_MAX_DIM;
    if (h > CURSOR_MAX_DIM) h = CURSOR_MAX_DIM;

    int cx0 = x, cy0 = y, cx1 = x + w, cy1 = y + h;
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > (int)fb_width)  cx1 = (int)fb_width;
    if (cy1 > (int)fb_height) cy1 = (int)fb_height;
    if (cx0 >= cx1 || cy0 >= cy1) return;

    cursor_save_region(cx0, cy0, cx1 - cx0, cy1 - cy0);
    graphics_blit_argb(x, y, w, h, argb);
}

void graphics_scroll_up(uint32_t pixels, uint32_t fill_color) {
    if (!fb_ready || pixels == 0 || pixels >= fb_height) {
        graphics_clear(fill_color);
        return;
    }

    uint32_t copy_rows = fb_height - pixels;
    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    fast_copy(target, target + (size_t)pixels * fb_pitch, (size_t)copy_rows * fb_pitch);
    graphics_fill_rect(0, (int)copy_rows, (int)fb_width, (int)pixels, fill_color);

    if (backbuffer_enabled) {
        mark_dirty_all();
    }
}

/* ---- 🔤 RAW 8X8 FONT ---- */
static const uint8_t raw_font8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // space (32)
    {0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x00}, // !
    {0x24,0x24,0x24,0x00,0x00,0x00,0x00,0x00}, // "
    {0x24,0x24,0x7E,0x24,0x7E,0x24,0x24,0x00}, // #
    {0x08,0x3E,0x1C,0x08,0x18,0x3E,0x08,0x00}, // $
    {0x62,0x66,0x0C,0x18,0x30,0x66,0x46,0x00}, // %
    {0x38,0x6C,0x38,0x6C,0x6C,0x6C,0x3A,0x00}, // &
    {0x18,0x18,0x08,0x00,0x00,0x00,0x00,0x00}, // '
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, // (
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00}, // )
    {0x00,0x24,0x18,0x7E,0x18,0x24,0x00,0x00}, // *
    {0x00,0x10,0x10,0x7C,0x10,0x10,0x00,0x00}, // +
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x08}, // ,
    {0x00,0x00,0x00,0x3E,0x00,0x00,0x00,0x00}, // -
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, // .
    {0x00,0x04,0x08,0x10,0x20,0x40,0x00,0x00}, // /
    {0x3C,0x46,0x4A,0x52,0x62,0x62,0x3C,0x00}, // 0 (48)
    {0x18,0x28,0x08,0x08,0x08,0x08,0x3E,0x00}, // 1
    {0x3C,0x42,0x02,0x3C,0x40,0x40,0x7E,0x00}, // 2
    {0x3C,0x42,0x02,0x1C,0x02,0x42,0x3C,0x00}, // 3
    {0x08,0x18,0x28,0x48,0x7E,0x08,0x08,0x00}, // 4
    {0x7E,0x40,0x40,0x7C,0x02,0x42,0x3C,0x00}, // 5
    {0x3C,0x40,0x40,0x7C,0x42,0x42,0x3C,0x00}, // 6
    {0x7E,0x02,0x04,0x08,0x10,0x10,0x10,0x00}, // 7
    {0x3C,0x42,0x42,0x3C,0x42,0x42,0x3C,0x00}, // 8
    {0x3C,0x42,0x42,0x3E,0x02,0x02,0x3C,0x00}, // 9
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, // :
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x08}, // ;
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, // <
    {0x00,0x00,0x3E,0x00,0x3E,0x00,0x00,0x00}, // =
    {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00}, // >
    {0x3C,0x42,0x02,0x0C,0x10,0x00,0x10,0x00}, // ?
    {0x3C,0x42,0x5A,0x5A,0x5A,0x40,0x3C,0x00}, // @
    {0x18,0x24,0x42,0x42,0x7E,0x42,0x42,0x00}, // A (65)
    {0x7C,0x42,0x42,0x7C,0x40,0x40,0x40,0x00}, // B
    {0x3C,0x42,0x40,0x40,0x40,0x42,0x3C,0x00}, // C
    {0x78,0x44,0x42,0x42,0x42,0x44,0x78,0x00}, // D
    {0x7E,0x40,0x40,0x78,0x40,0x40,0x7E,0x00}, // E
    {0x7E,0x40,0x40,0x78,0x40,0x40,0x40,0x00}, // F
    {0x3C,0x42,0x40,0x4E,0x42,0x42,0x3C,0x00}, // G
    {0x42,0x42,0x42,0x7E,0x42,0x42,0x42,0x00}, // H
    {0x3E,0x08,0x08,0x08,0x08,0x08,0x3E,0x00}, // I
    {0x02,0x02,0x02,0x02,0x02,0x42,0x3C,0x00}, // J
    {0x44,0x48,0x50,0x60,0x50,0x48,0x44,0x00}, // K
    {0x40,0x40,0x40,0x40,0x40,0x40,0x7E,0x00}, // L
    {0x42,0x66,0x5A,0x42,0x42,0x42,0x42,0x00}, // M
    {0x42,0x62,0x52,0x4A,0x46,0x42,0x42,0x00}, // N
    {0x3C,0x42,0x42,0x42,0x42,0x42,0x3C,0x00}, // O
    {0x7C,0x42,0x42,0x7C,0x40,0x40,0x40,0x00}, // P
    {0x3C,0x42,0x42,0x42,0x42,0x4A,0x3C,0x02}, // Q
    {0x7C,0x42,0x42,0x7C,0x48,0x44,0x42,0x00}, // R
    {0x3C,0x42,0x40,0x3C,0x02,0x42,0x3C,0x00}, // S
    {0x7E,0x08,0x08,0x08,0x08,0x08,0x08,0x00}, // T
    {0x42,0x42,0x42,0x42,0x42,0x42,0x3C,0x00}, // U
    {0x42,0x42,0x42,0x42,0x42,0x24,0x18,0x00}, // V
    {0x42,0x42,0x42,0x4A,0x5A,0x66,0x42,0x00}, // W
    {0x42,0x42,0x24,0x18,0x24,0x42,0x42,0x00}, // X
    {0x42,0x42,0x24,0x18,0x08,0x08,0x08,0x00}, // Y
    {0x7E,0x02,0x04,0x08,0x10,0x20,0x7E,0x00}, // Z
    {0x3C,0x20,0x20,0x20,0x20,0x20,0x3C,0x00}, // [
    {0x00,0x40,0x20,0x10,0x08,0x04,0x00,0x00}, 
    {0x3C,0x02,0x02,0x02,0x02,0x02,0x3C,0x00}, // ]
    {0x08,0x14,0x22,0x00,0x00,0x00,0x00,0x00}, // ^
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}, // _
    {0x10,0x08,0x04,0x00,0x00,0x00,0x00,0x00}, // `
    {0x00,0x00,0x3C,0x02,0x3E,0x42,0x3E,0x00}, // a (97)
    {0x40,0x40,0x7C,0x42,0x42,0x42,0x7C,0x00}, // b
    {0x00,0x00,0x3C,0x40,0x40,0x42,0x3C,0x00}, // c
    {0x02,0x02,0x3E,0x42,0x42,0x42,0x3E,0x00}, // d
    {0x00,0x00,0x3C,0x42,0x7E,0x40,0x3C,0x00}, // e
    {0x1C,0x22,0x20,0x78,0x20,0x20,0x20,0x00}, // f
    {0x00,0x00,0x3E,0x42,0x42,0x3E,0x02,0x3C}, // g
    {0x40,0x40,0x7C,0x42,0x42,0x42,0x42,0x00}, // h
    {0x08,0x00,0x18,0x08,0x08,0x08,0x1C,0x00}, // i
    {0x02,0x00,0x06,0x02,0x02,0x42,0x3C,0x00}, // j
    {0x40,0x44,0x48,0x70,0x48,0x44,0x42,0x00}, // k
    {0x18,0x08,0x08,0x08,0x08,0x08,0x1C,0x00}, // l
    {0x00,0x00,0x66,0x5A,0x42,0x42,0x42,0x00}, // m
    {0x00,0x00,0x7C,0x42,0x42,0x42,0x42,0x00}, // n
    {0x00,0x00,0x3C,0x42,0x42,0x42,0x3C,0x00}, // o
    {0x00,0x00,0x7C,0x42,0x42,0x7C,0x40,0x40}, // p
    {0x00,0x00,0x3E,0x42,0x42,0x3E,0x02,0x02}, // q
    {0x00,0x00,0x5C,0x62,0x40,0x40,0x40,0x00}, // r
    {0x00,0x00,0x3E,0x40,0x3C,0x02,0x3E,0x00}, // s
    {0x20,0x20,0x78,0x20,0x20,0x22,0x1C,0x00}, // t
    {0x00,0x00,0x42,0x42,0x42,0x42,0x3E,0x00}, // u
    {0x00,0x00,0x42,0x42,0x42,0x24,0x18,0x00}, // v
    {0x00,0x00,0x42,0x42,0x5A,0x5A,0x24,0x00}, // w
    {0x00,0x00,0x42,0x24,0x18,0x24,0x42,0x00}, // x
    {0x00,0x00,0x42,0x42,0x42,0x3E,0x02,0x3C}, // y
    {0x00,0x00,0x7E,0x04,0x08,0x10,0x7E,0x00}, // z
    {0x0E,0x10,0x10,0x30,0x10,0x10,0x0E,0x00}, // {
    {0x08,0x08,0x08,0x00,0x08,0x08,0x08,0x00}, // |
    {0x70,0x08,0x08,0x0C,0x08,0x08,0x70,0x00}, // }
    {0x00,0x00,0x34,0x58,0x00,0x00,0x00,0x00}  // ~ (126)
};

void graphics_draw_char(int x, int y, char ch, uint32_t foreground, uint32_t background, int scale) {
    if (ch < 32 || ch > 126) ch = ' ';
    int font_index = ch - 32;
    if (scale < 1) scale = 1;

    for (int row = 0; row < 8; row++) {
        uint8_t line = raw_font8x8[font_index][row];
        for (int col = 0; col < 8; col++) {
            int pixel_active = (line & (0x80 >> col)) != 0;
            uint32_t color = pixel_active ? foreground : background;

            if (scale == 1) {
                graphics_draw_pixel(x + col, y + row, color);
            } else {
                graphics_fill_rect(x + col * scale, y + row * scale, scale, scale, color);
            }
        }
    }
}

void graphics_draw_text(int x, int y, const char *text, uint32_t foreground, uint32_t background, int scale) {
    if (!text) return;
    if (scale < 1) scale = 1;

    int cursor_x = x;
    int cursor_y = y;
    int font_width  = 8 * scale;
    int font_height = 8 * scale;

    for (size_t i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\n') {
            cursor_x = x;
            cursor_y += font_height;
            continue;
        }

        if (cursor_x + font_width > (int)fb_width) {
            cursor_x = x;
            cursor_y += font_height;
        }

        graphics_draw_char(cursor_x, cursor_y, text[i], foreground, background, scale);
        cursor_x += font_width;
    }
}

/* ---- 🔤 TRUETYPE YAZI MOTORU ---- */
#define GLYPH_CACHE_SIZE 128
typedef struct {
    bool valid;
    int width, height;
    int x0, y0;
    int advance;
    uint8_t *bitmap;
} glyph_cache_entry_t;

static glyph_cache_entry_t glyph_cache[GLYPH_CACHE_SIZE];
static const uint8_t *glyph_cache_font = 0;
static float glyph_cache_size = 0.0f;

static void glyph_cache_reset(void) {
    for (int i = 0; i < GLYPH_CACHE_SIZE; i++) {
        if (glyph_cache[i].valid && glyph_cache[i].bitmap != 0) {
            STBTT_free(glyph_cache[i].bitmap, NULL);
        }
        glyph_cache[i].valid = false;
        glyph_cache[i].bitmap = 0;
    }
}

void graphics_draw_ttf_text(const uint8_t *ttf_buffer, const char *text, int x, int y, 
                            uint32_t foreground, uint32_t background, float font_size) {
    if (!fb_ready || ttf_buffer == 0 || text == 0) return;

    if (glyph_cache_font != ttf_buffer || glyph_cache_size != font_size) {
        glyph_cache_reset();
        glyph_cache_font = ttf_buffer;
        glyph_cache_size = font_size;
    }

    stbtt_fontinfo font;
    if (!stbtt_InitFont(&font, ttf_buffer, stbtt_GetFontOffsetForIndex(ttf_buffer, 0))) return;

    float scale = stbtt_ScaleForPixelHeight(&font, font_size);
    int ascent, descent, line_gap;
    stbtt_GetFontVMetrics(&font, &ascent, &descent, &line_gap);
    
    int baseline = y + (int)((float)ascent * scale);
    int cursor_x = x;

    for (size_t i = 0; text[i] != '\0'; i++) {
        char ch = text[i];

        glyph_cache_entry_t *entry = 0;
        if ((unsigned char)ch < GLYPH_CACHE_SIZE) {
            entry = &glyph_cache[(unsigned char)ch];
        }

        int advance, lsb;
        int gx0, gy0, gx1, gy1;
        int glyph_width, glyph_height;
        uint8_t *bitmap;
        bool owns_bitmap = false;

        if (entry != 0 && entry->valid) {
            advance = entry->advance;
            gx0 = entry->x0; gy0 = entry->y0;
            glyph_width = entry->width; glyph_height = entry->height;
            bitmap = entry->bitmap;
        } else {
            stbtt_GetCodepointHMetrics(&font, ch, &advance, &lsb);
            stbtt_GetCodepointBitmapBox(&font, ch, scale, scale, &gx0, &gy0, &gx1, &gy1);
            glyph_width = gx1 - gx0;
            glyph_height = gy1 - gy0;
            bitmap = 0;

            if (glyph_width > 0 && glyph_height > 0) {
                bitmap = (uint8_t *)STBTT_malloc(glyph_width * glyph_height, NULL);
                if (bitmap != 0) {
                    stbtt_MakeCodepointBitmap(&font, bitmap, glyph_width, glyph_height,
                                              glyph_width, scale, scale, ch);
                }
            }

            if (entry != 0) {
                entry->valid = true;
                entry->advance = advance;
                entry->x0 = gx0; entry->y0 = gy0;
                entry->width = glyph_width; entry->height = glyph_height;
                entry->bitmap = bitmap;
            } else {
                owns_bitmap = true;
            }
        }

        if (bitmap != 0 && glyph_width > 0 && glyph_height > 0) {
            for (int row = 0; row < glyph_height; row++) {
                for (int col = 0; col < glyph_width; col++) {
                    uint8_t coverage = bitmap[row * glyph_width + col];
                    if (coverage > 0) {
                        int pixel_x = cursor_x + gx0 + col;
                        int pixel_y = baseline + gy0 + row;
                        uint32_t final_color = blend_rgb(background, foreground, coverage);
                        graphics_draw_pixel(pixel_x, pixel_y, final_color);
                    }
                }
            }
        }

        if (owns_bitmap && bitmap != 0) {
            STBTT_free(bitmap, NULL);
        }

        cursor_x += (int)((float)advance * scale);

        if (text[i + 1] != '\0') {
            int kern = stbtt_GetCodepointKernAdvance(&font, ch, text[i + 1]);
            cursor_x += (int)((float)kern * scale);
        }
    }
}

/* ---- 🚀 İLKLENDİRME VE DOUBLE BUFFER TAKAS MOTORU ---- */
bool graphics_initialize(const multiboot_info_t *info) {
    fb_ready = false;

    if (info && (info->flags & (1u << 12)) && info->framebuffer_addr_low != 0) {
        framebuffer = (uint8_t *)(uintptr_t)info->framebuffer_addr_low;
        fb_width    = info->framebuffer_width;
        fb_height   = info->framebuffer_height;
        fb_bpp      = info->framebuffer_bpp;                     
        fb_pitch    = info->framebuffer_pitch; 
    } 
    else {
        framebuffer = (uint8_t *)(uintptr_t)0xFD000000;
        fb_width    = 1024;
        fb_height   = 768;
        fb_bpp      = 32;                     
        fb_pitch    = 1024 * (32 / 8); 
    }

    kserial_write("FLAGS : ");
    kserial_write_hex(info->flags);

    kserial_write("TYPE : ");
    kserial_write_hex(info->framebuffer_type);

    kserial_write("PITCH : ");
    kserial_write_hex(info->framebuffer_pitch);

    kserial_write("BPP : ");
    kserial_write_hex(info->framebuffer_bpp);
    
    red_position = 16;   red_size = 8;
    green_position = 8;  green_size = 8;
    blue_position = 0;   blue_size = 8;

    fb_ready = (framebuffer != 0 && fb_width > 0 && fb_height > 0 && fb_pitch > 0);

    if (fb_ready) {
        uint32_t needed_bytes = fb_pitch * fb_height;
        backbuffer_enabled = (needed_bytes <= sizeof(back_buffer));
        if (backbuffer_enabled) {
            k_memset(back_buffer, 0, needed_bytes);
        }
    } else {
        backbuffer_enabled = false;
    }

    graphics_reset_clip();
    dirty_any = false;
    cursor_is_saved = false;
    glyph_cache_reset();
    glyph_cache_font = 0;
    glyph_cache_size = 0.0f;

    if (fb_ready) {
        mark_dirty_all();
    }
    kserial_write("\nGRAPHICS INIT\n");

    kserial_write("FBADDRLOW : ");
    kserial_write_hex(info->framebuffer_addr_low);
    kserial_write("\n");

    kserial_write("FRAMEBUFFER : ");
    kserial_write_hex((uint32_t)(uintptr_t)framebuffer);
    kserial_write("\n");
    return fb_ready;
}

bool graphics_available(void) { return fb_ready; }
uint32_t graphics_width(void)  { return fb_width; }
uint32_t graphics_height(void) { return fb_height; }

void put_pixel_fast(int x, int y, uint32_t color) { graphics_draw_pixel(x, y, color); }
void update_screen(void) { graphics_present(); }

uint32_t graphics_get_pixel(int x, int y) {
    if (!fb_ready || x < 0 || x >= (int)fb_width || y < 0 || y >= (int)fb_height) {
        return 0;
    }
    
    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint32_t bypp = fb_bpp / 8;
    uint8_t *p = target + (uint32_t)y * fb_pitch + (uint32_t)x * bypp;

    return read_native_pixel(p);
}

bool is_inside_rounded_rect(int px, int py, int x, int y, int w, int h, int r) {
    if (px < x || px >= x + w || py < y || py >= y + h) return false;
    
    if (px < x + r && py < y + r) return ((px - (x + r)) * (px - (x + r)) + (py - (y + r)) * (py - (y + r))) <= r * r;
    if (px >= x + w - r && py < y + r) return ((px - (x + w - r)) * (px - (x + w - r)) + (py - (y + r)) * (py - (y + r))) <= r * r;
    if (px < x + r && py >= y + h - r) return ((px - (x + r)) * (px - (x + r)) + (py - (y + h - r)) * (py - (y + h - r))) <= r * r;
    if (px >= x + w - r && py >= y + h - r) return ((px - (x + w - r)) * (px - (x + w - r)) + (py - (y + h - r)) * (py - (y + h - r))) <= r * r;
    
    return true;
}

#define graphics_argb(a, r, g, b) (((uint32_t)(a) << 24) | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

void graphics_draw_pixel_alpha(int x, int y, uint32_t src_color) {
    if (!fb_ready || x < clip_x0 || x >= clip_x1 || y < clip_y0 || y >= clip_y1) {
        return;
    }

    uint8_t alpha = (src_color >> 24) & 0xFF;
    if (alpha == 0) return;

    if (alpha == 255) {
        graphics_draw_pixel(x, y, src_color & 0x00FFFFFF); 
        return;
    }

    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint32_t bypp = fb_bpp / 8;
    uint8_t *p = target + (uint32_t)y * fb_pitch + (uint32_t)x * bypp;

    uint32_t dst_color = unpack_color(read_native_pixel(p)); 
    uint32_t blended = blend_rgb(dst_color, src_color & 0x00FFFFFF, alpha);

    write_native_pixel(p, pack_color(blended));

    if (backbuffer_enabled) {
        mark_dirty(x, y, x + 1, y + 1);
    }
}

void fill_rounded_rect_alpha(int x, int y, int w, int h, int r, uint32_t color, uint8_t alpha) {
    if (!fb_ready || w <= 0 || h <= 0 || alpha == 0) return;

    int x0 = x, y0 = y;
    int x1 = x + w, y1 = y + h;

    if (x0 < clip_x0) x0 = clip_x0;
    if (y0 < clip_y0) y0 = clip_y0;
    if (x1 > clip_x1) x1 = clip_x1;
    if (y1 > clip_y1) y1 = clip_y1;
    if (x0 >= x1 || y0 >= y1) return;

    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint32_t bypp = fb_bpp / 8;

    for (int iy = y0; iy < y1; iy++) {
        uint8_t *p = target + (uint32_t)iy * fb_pitch + (uint32_t)x0 * bypp;
        for (int ix = x0; ix < x1; ix++) {
            if (is_inside_rounded_rect(ix, iy, x, y, w, h, r)) {
                uint32_t bg = unpack_color(read_native_pixel(p));
                uint32_t mixed = blend_rgb(bg, color, alpha);
                write_native_pixel(p, pack_color(mixed));
            }
            p += bypp;
        }
    }

    if (backbuffer_enabled) {
        mark_dirty(x0, y0, x1, y1);
    }
}

/* 🚀 SSE2 DOKUNUŞU: FLUSH İŞLEMİ VRAM'E AŞIRI HIZLI AKTARILIR */
void graphics_present(void) {
    if (!fb_ready || !backbuffer_enabled || !dirty_any) {
        return;
    }

    int x0 = dirty_min_x;
    int y0 = dirty_min_y;
    int x1 = dirty_max_x;
    int y1 = dirty_max_y;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)fb_width)  x1 = (int)fb_width;
    if (y1 > (int)fb_height) y1 = (int)fb_height;

    dirty_any = false;

    if (x0 >= x1 || y0 >= y1) return;

    uint32_t bytes_per_pixel = fb_bpp / 8;
    size_t row_bytes = (size_t)(x1 - x0) * bytes_per_pixel;

    /* Tam ekran kirliyse SSE2 vram_copy ile VRAM'e bas */
    if (x0 == 0 && x1 == (int)fb_width) {
        size_t offset = (size_t)y0 * fb_pitch;
        size_t bytes  = (size_t)(y1 - y0) * fb_pitch;
        vram_copy_sse2(framebuffer + offset, back_buffer + offset, bytes);
        _mm_sfence(); /* Store buffer'ları VRAM'e anında boşalt */
        return;
    }

    /* Kirli bölge taraması - SSE2 vram_copy ile fırlat */
    for (int row = y0; row < y1; row++) {
        size_t offset = (size_t)row * fb_pitch + (size_t)x0 * bytes_per_pixel;
        vram_copy_sse2(framebuffer + offset, back_buffer + offset, row_bytes);
    }

    _mm_sfence(); /* Store buffer'ları VRAM'e anında boşalt */
}