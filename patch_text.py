#!/usr/bin/env python3
# KayaOS yazi duzeltmesi: harfler birbirine giriyor / lekeleniyor.
#  - kayaos_freetype.c: 26.6 advance birikimi, 1/3 piksel konumlama, gercek hedef pikselle
#    karistirma, 16 boyut slotu, kesirli boyut, kayaos_ft_text_width()
#  - graphics.c: graphics_blend_pixel_lcd() eklenir
#  - kayaos_freetype.h: kayaos_ft_text_width() bildirimi
import os, sys, shutil
ROOT = sys.argv[1] if len(sys.argv) > 1 else "."

def load(p):
    with open(p, encoding="utf-8", newline="") as f: s = f.read()
    c = "\r\n" in s
    return (s.replace("\r\n", "\n") if c else s), c
def save(p, s, c):
    shutil.copyfile(p, p + ".bak_text")
    with open(p, "w", encoding="utf-8", newline="") as f: f.write(s.replace("\n", "\r\n") if c else s)
    print("OK:", os.path.relpath(p, ROOT))

NEW_C = r'''/*
 * kayaos_freetype.c
 * ------------------
 * FreeType'i KayaOS'un framebuffer/graphics.c motoruna baglayan yapistirici
 * katman. Subpixel (LCD ClearType) destekli glif haritalama yapisi.
 *
 * DUZELTMELER (harfler birbirine giriyor / lekeleniyor):
 *  1) Ilerleme (advance) artik 26.6 sabit noktada BIRIKTIRILIR. Eskiden her
 *     glifin advance'i (>>6) ile asagi yuvarlaniyordu; FT_LOAD_NO_HINTING ile
 *     gercek advance kesirli oldugundan harfler giderek sikisiyor, birbirine
 *     giriyordu.
 *  2) Glif konumu 1/3 piksel (LCD alt-piksel) hassasiyetinde: kesirli kalem
 *     konumu, onbellekteki LCD kaplamasini 0/1/2 alt-piksel kaydirarak uygulanir
 *     (yeniden rasterize gerekmez) -> duzgun ve esit harf araligi.
 *  3) Karistirma artik GERCEK hedef pikselle yapilir (graphics_blend_pixel_lcd).
 *     Eskiden cagirandan gelen sabit "background" rengiyle karistiriliyordu:
 *     komsu glifleri ortusen kenar pikselleri birbirini eziyor, gradyan/cam
 *     uzerinde ise renkli lekeler birakiyordu.
 *  4) Yuz basina boyut onbellegi 6 -> 16 (dolunca metin SESSIZCE cizilmiyordu);
 *     dolarsa en eski slot yeniden kullanilir. Kesirli boyutlar (11.5 gibi)
 *     FT_Set_Char_Size ile desteklenir (eskiden 11'e kirpiliyordu).
 *  5) kayaos_ft_text_width(): gercek metin genisligi (ortalama icin).
 */

#include "kayaos_freetype.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H

/* ---- Kernel taraflari ---- */
extern bool     graphics_available( void );
extern void     graphics_draw_pixel( int x, int y, uint32_t color );
extern uint32_t graphics_rgb( uint8_t r, uint8_t g, uint8_t b );
extern void    *k_malloc( size_t size );
extern void     graphics_blend_pixel_lcd( int x, int y, uint32_t fg,
                                           uint8_t cov_r, uint8_t cov_g, uint8_t cov_b );

#define KFT_MAX_FACES        4
#define KFT_MAX_SIZE_SLOTS   16    /* Yuz basina en fazla farkli font boyutu */
#define KFT_GLYPH_CACHE_N    384   /* U+0000..U+017F: ASCII + Latin-1 + Latin Ext-A (Turkce dahil) */

typedef struct {
    bool     valid;
    int16_t  width, height;   /* bitmap boyutu (0 ise bosluk/gorunmez glif) */
    int16_t  bearing_x, bearing_y;
    int32_t  advance26;       /* 26.6 sabit nokta (yuvarlanMAMIS) */
    uint8_t *coverage;        /* width*height*3 byte (RGB LCD kaplamasi). k_malloc ile kalici. */
} kft_glyph_t;

typedef struct {
    bool         used;
    float        font_size;
    kft_glyph_t  glyphs[KFT_GLYPH_CACHE_N];
} kft_size_slot_t;

typedef struct {
    bool             used;
    FT_Face          face;
    kft_size_slot_t  slots[KFT_MAX_SIZE_SLOTS];
    unsigned         evict_next;
} kft_face_slot_t;

static FT_Library      s_library;
static bool             s_ready = false;
static kft_face_slot_t  s_faces[KFT_MAX_FACES];

/* Basit istatistikler (kayaos_ft_debug_stats icin) */
static uint32_t s_glyphs_rasterized = 0;
static uint32_t s_glyphs_from_cache = 0;

bool kayaos_ft_init( void )
{
    if ( s_ready )
        return true;

    if ( FT_Init_FreeType( &s_library ) != 0 )
        return false;

    for ( int i = 0; i < KFT_MAX_FACES; i++ )
        s_faces[i].used = false;

    s_ready = true;
    return true;
}

int kayaos_ft_load_font_from_memory( const uint8_t *ttf_buffer, size_t buffer_size )
{
    if ( !s_ready || ttf_buffer == 0 || buffer_size == 0 )
        return -1;

    int slot = -1;
    for ( int i = 0; i < KFT_MAX_FACES; i++ ) {
        if ( !s_faces[i].used ) { slot = i; break; }
    }
    if ( slot < 0 )
        return -1; /* KFT_MAX_FACES doldu */

    FT_Face face;
    FT_Error err = FT_New_Memory_Face( s_library, ttf_buffer, (FT_Long)buffer_size, 0, &face );
    if ( err != 0 )
        return -1;

    s_faces[slot].used = true;
    s_faces[slot].face = face;
    s_faces[slot].evict_next = 0;
    for ( int i = 0; i < KFT_MAX_SIZE_SLOTS; i++ )
        s_faces[slot].slots[i].used = false;

    return slot;
}

static void reset_size_slot( kft_size_slot_t *s, float font_size )
{
    s->used = true;
    s->font_size = font_size;
    for ( int g = 0; g < KFT_GLYPH_CACHE_N; g++ )
        s->glyphs[g].valid = false;
}

static kft_size_slot_t *get_size_slot( kft_face_slot_t *fs, float font_size )
{
    for ( int i = 0; i < KFT_MAX_SIZE_SLOTS; i++ ) {
        if ( fs->slots[i].used && fs->slots[i].font_size == font_size )
            return &fs->slots[i];
    }
    for ( int i = 0; i < KFT_MAX_SIZE_SLOTS; i++ ) {
        if ( !fs->slots[i].used ) {
            reset_size_slot( &fs->slots[i], font_size );
            return &fs->slots[i];
        }
    }
    /* Hepsi dolu: en eski slotu yeniden kullan (metni sessizce atlamaktan iyidir). */
    kft_size_slot_t *victim = &fs->slots[fs->evict_next % KFT_MAX_SIZE_SLOTS];
    fs->evict_next++;
    reset_size_slot( victim, font_size );
    return victim;
}

/* Yuzun boyutunu kesirli piksel olarak ayarlar (72 dpi => 1pt = 1px). */
static void set_face_size( FT_Face face, float font_size )
{
    FT_F26Dot6 sz = (FT_F26Dot6)( font_size * 64.0f + 0.5f );
    FT_Set_Char_Size( face, 0, sz, 72, 72 );
}

/* UTF-8 dizisinden bir sonraki codepoint'i okur, *i'yi ilerletir.
 * Gecersiz/eksik dizilerde '?' doner ve 1 bayt ilerler. */
static uint32_t kft_utf8_next( const char *s, size_t *i )
{
    const unsigned char *p = (const unsigned char *)s + *i;
    uint32_t c = p[0];

    if ( c < 0x80 ) {
        *i += 1;
        return c;
    }
    if ( (c & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80 ) {
        *i += 2;
        return ((c & 0x1Fu) << 6) | (p[1] & 0x3Fu);
    }
    if ( (c & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 ) {
        *i += 3;
        return ((c & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
    }
    if ( (c & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80 ) {
        *i += 4;
        return ((c & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
    }
    *i += 1;
    return '?';
}

/* Bir codepoint'i rasterize edip (gerekirse) onbellege yazar.
 * Onbellek araligi disindaki codepoint'ler '?' olarak cizilir.
 * NOT: face boyutu cagirandan once set_face_size() ile ayarlanmis olmali. */
static kft_glyph_t *rasterize_glyph( kft_face_slot_t *fs, kft_size_slot_t *slot,
                                      FT_Face face, uint32_t cp )
{
    if ( cp >= KFT_GLYPH_CACHE_N )
        cp = '?';

    kft_glyph_t *g = &slot->glyphs[cp];
    if ( g->valid ) {
        s_glyphs_from_cache++;
        return g;
    }

    (void)fs;

    /* 1. Glifi Vektor Olarak Yukle */
    if ( FT_Load_Char( face, (FT_ULong)cp, FT_LOAD_NO_HINTING ) != 0 ) {
        g->valid = true;
        g->width = g->height = 0;
        g->advance26 = 0;
        g->coverage = 0;
        return g;
    }

    /* Advance'i render'dan ONCE al (26.6, yuvarlanmamis). */
    g->advance26 = (int32_t)face->glyph->advance.x;

    /* 2. LCD (Subpixel) Modunda Rasterize Et */
    if ( FT_Render_Glyph( face->glyph, FT_RENDER_MODE_LCD ) != 0 ) {
        g->valid = true;
        g->width = g->height = 0;
        g->coverage = 0;
        return g;
    }

    FT_GlyphSlot slot_ft = face->glyph;
    FT_Bitmap   *bmp = &slot_ft->bitmap;

    /* LCD modunda bmp->width, 3 * gercek_genislik'tir! */
    g->width     = (int16_t)(bmp->width / 3);
    g->height    = (int16_t)bmp->rows;
    g->bearing_x = (int16_t)slot_ft->bitmap_left;
    g->bearing_y = (int16_t)slot_ft->bitmap_top;

    if ( g->width > 0 && g->height > 0 ) {
        /* Her piksel icin 3 byte (R_cov, G_cov, B_cov) sakliyoruz */
        size_t n = (size_t)g->width * (size_t)g->height * 3;
        g->coverage = (uint8_t *)k_malloc( n );
        if ( g->coverage != 0 ) {
            for ( int row = 0; row < g->height; row++ ) {
                const uint8_t *src = bmp->buffer + (ptrdiff_t)row * bmp->pitch;
                if ( bmp->pitch < 0 )
                    src = bmp->buffer + (ptrdiff_t)( g->height - 1 - row ) * ( -bmp->pitch );

                uint8_t *dst = g->coverage + (size_t)row * ((size_t)g->width * 3);
                for ( int col = 0; col < g->width * 3; col++ )
                    dst[col] = src[col];
            }
        } else {
            g->width = g->height = 0;
        }
    } else {
        g->coverage = 0;
    }

    g->valid = true;
    s_glyphs_rasterized++;
    return g;
}

/* =========================================================================
 * Ana Cizim Fonksiyonu
 * ========================================================================= */
void kayaos_ft_draw_text( int font_handle,
                           const char *text,
                           int x, int y,
                           uint32_t foreground, uint32_t background,
                           float font_size )
{
    (void)background; /* artik gercek hedef piksel okunuyor */

    if ( !s_ready || !graphics_available() || text == 0 )
        return;
    if ( font_handle < 0 || font_handle >= KFT_MAX_FACES || !s_faces[font_handle].used )
        return;
    if ( font_size <= 0.0f )
        return;

    kft_face_slot_t *fs = &s_faces[font_handle];
    FT_Face face = fs->face;

    kft_size_slot_t *slot = get_size_slot( fs, font_size );
    if ( slot == 0 )
        return;

    set_face_size( face, font_size );

    int line_h   = (int)( ( face->size->metrics.height + 32 ) >> 6 );
    int ascent   = (int)( ( face->size->metrics.ascender + 32 ) >> 6 );
    int baseline = y + ascent;
    int32_t pen26 = (int32_t)x << 6;

    for ( size_t i = 0; text[i] != '\0'; ) {
        uint32_t ch = kft_utf8_next( text, &i );

        if ( ch == '\n' ) {
            pen26 = (int32_t)x << 6;
            baseline += line_h;
            continue;
        }

        kft_glyph_t *g = rasterize_glyph( fs, slot, face, ch );

        if ( g->width > 0 && g->height > 0 && g->coverage != 0 ) {
            /* Kalem konumunu 1/3 piksel (alt-piksel) hassasiyetine yuvarla. */
            int pen_px = pen26 >> 6;
            int sub    = (int)( ( (pen26 & 63) * 3 + 32 ) >> 6 );   /* 0..3 */
            if ( sub == 3 ) { sub = 0; pen_px++; }

            int draw_x0 = pen_px + g->bearing_x;
            int draw_y0 = baseline - g->bearing_y;
            int stride  = g->width * 3;

            /* sub kadar alt-piksel saga kaydirilmis kaplama: cikis genisligi width + (sub ? 1 : 0) */
            int out_w = g->width + ( sub ? 1 : 0 );

            for ( int row = 0; row < g->height; row++ ) {
                const uint8_t *src = g->coverage + (size_t)row * (size_t)stride;

                for ( int col = 0; col < out_w; col++ ) {
                    uint8_t cov[3];
                    for ( int c = 0; c < 3; c++ ) {
                        int si = col * 3 + c - sub;
                        cov[c] = ( si >= 0 && si < stride ) ? src[si] : 0;
                    }
                    if ( cov[0] == 0 && cov[1] == 0 && cov[2] == 0 )
                        continue;

                    graphics_blend_pixel_lcd( draw_x0 + col, draw_y0 + row, foreground,
                                              cov[0], cov[1], cov[2] );
                }
            }
        }

        pen26 += g->advance26;
    }
}

/* Gercek metin genisligi (piksel). Birden cok satirda en genis satir. */
int kayaos_ft_text_width( int font_handle, const char *text, float font_size )
{
    if ( !s_ready || text == 0 || font_size <= 0.0f )
        return 0;
    if ( font_handle < 0 || font_handle >= KFT_MAX_FACES || !s_faces[font_handle].used )
        return 0;

    kft_face_slot_t *fs = &s_faces[font_handle];
    FT_Face face = fs->face;
    kft_size_slot_t *slot = get_size_slot( fs, font_size );
    if ( slot == 0 )
        return 0;

    set_face_size( face, font_size );

    int32_t pen26 = 0, best26 = 0;
    for ( size_t i = 0; text[i] != '\0'; ) {
        uint32_t ch = kft_utf8_next( text, &i );
        if ( ch == '\n' ) {
            if ( pen26 > best26 ) best26 = pen26;
            pen26 = 0;
            continue;
        }
        kft_glyph_t *g = rasterize_glyph( fs, slot, face, ch );
        pen26 += g->advance26;
    }
    if ( pen26 > best26 ) best26 = pen26;
    return (int)( ( best26 + 32 ) >> 6 );
}

void kayaos_ft_debug_stats( void )
{
    (void)s_glyphs_rasterized;
    (void)s_glyphs_from_cache;
}

FT_Face kayaos_ft_get_face( int font_handle )
{
    if ( font_handle < 0 || font_handle >= KFT_MAX_FACES || !s_faces[font_handle].used )
        return 0;
    return s_faces[font_handle].face;
}
'''

# ---- kayaos_freetype.c: tamamen yenisiyle degistir ----
p = os.path.join(ROOT, "include", "freetype", "kayaos", "kayaos_freetype.c")
s, c = load(p)
if "kayaos_ft_get_face" not in s:
    print("HATA: beklenen kayaos_freetype.c degil"); sys.exit(1)
save(p, NEW_C, c)

# ---- kayaos_freetype.h: genislik fonksiyonu ----
p = os.path.join(ROOT, "include", "freetype", "kayaos", "kayaos_freetype.h")
s, c = load(p)
old = "/* Onbellek/bellek durumunu terminal'e yazdirmak icin"
if s.count(old) != 1: print("HATA [h]"); sys.exit(1)
s = s.replace(old, "/* Metnin gercek piksel genisligi (ortalamak icin). Cok satirda en genis satir. */\nint kayaos_ft_text_width( int font_handle, const char *text, float font_size );\n\n" + old)
save(p, s, c)

# ---- graphics.c: gercek hedef pikselle LCD karistirma ----
p = os.path.join(ROOT, "src", "kernel", "graphics.c")
s, c = load(p)
anchor = "void graphics_draw_pixel_alpha(int x, int y, uint32_t src_color) {"
if s.count(anchor) != 1: print("HATA [graphics.c]"); sys.exit(1)
fn = """/* Alt-piksel (LCD) metin icin: GERCEK hedef pikseli okuyup kanal basina karistirir.
 * (Eskiden cagirandan gelen sabit arka plan rengi kullaniliyordu -> komsu glif kenarlari
 * birbirini eziyor, gradyan/cam uzerinde leke birakiyordu.) */
void graphics_blend_pixel_lcd(int x, int y, uint32_t fg, uint8_t cov_r, uint8_t cov_g, uint8_t cov_b) {
    if (!fb_ready || x < clip_x0 || x >= clip_x1 || y < clip_y0 || y >= clip_y1) {
        return;
    }

    uint8_t *target = backbuffer_enabled ? back_buffer : framebuffer;
    uint32_t bypp = fb_bpp / 8;
    uint8_t *p = target + (uint32_t)y * fb_pitch + (uint32_t)x * bypp;

    uint32_t d = unpack_color(read_native_pixel(p));
    uint32_t dr = (d >> 16) & 0xFF, dg = (d >> 8) & 0xFF, db = d & 0xFF;
    uint32_t fr = (fg >> 16) & 0xFF, fgg = (fg >> 8) & 0xFF, fbb = fg & 0xFF;

    uint32_t r = (dr * (255u - cov_r) + fr  * cov_r + 127u) / 255u;
    uint32_t g = (dg * (255u - cov_g) + fgg * cov_g + 127u) / 255u;
    uint32_t b = (db * (255u - cov_b) + fbb * cov_b + 127u) / 255u;

    write_native_pixel(p, pack_color((r << 16) | (g << 8) | b));

    if (backbuffer_enabled) {
        mark_dirty(x, y, x + 1, y + 1);
    }
}

"""
s = s.replace(anchor, fn + anchor)
save(p, s, c)
print("Bitti.")
