/*
 * kayaos_freetype.c
 * ------------------
 * FreeType'i KayaOS'un framebuffer/graphics.c motoruna baglayan yapistirici
 * katman. Subpixel (LCD ClearType) destekli glif haritalama yapisi.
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

#define KFT_MAX_FACES        4
#define KFT_MAX_SIZE_SLOTS   6     /* Yuz basina en fazla farkli font boyutu */
#define KFT_GLYPH_CACHE_N    384   /* U+0000..U+017F: ASCII + Latin-1 + Latin Ext-A (Turkce dahil) */

typedef struct {
    bool     valid;
    int16_t  width, height;   /* bitmap boyutu (0 ise bosluk/gorunmez glif) */
    int16_t  bearing_x, bearing_y;
    int16_t  advance;         /* 1/1 piksel (zaten yuvarlanmis) */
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
    for ( int i = 0; i < KFT_MAX_SIZE_SLOTS; i++ )
        s_faces[slot].slots[i].used = false;

    return slot;
}

static kft_size_slot_t *get_size_slot( kft_face_slot_t *fs, float font_size )
{
    for ( int i = 0; i < KFT_MAX_SIZE_SLOTS; i++ ) {
        if ( fs->slots[i].used && fs->slots[i].font_size == font_size )
            return &fs->slots[i];
    }
    for ( int i = 0; i < KFT_MAX_SIZE_SLOTS; i++ ) {
        if ( !fs->slots[i].used ) {
            fs->slots[i].used = true;
            fs->slots[i].font_size = font_size;
            for ( int g = 0; g < KFT_GLYPH_CACHE_N; g++ )
                fs->slots[i].glyphs[g].valid = false;
            return &fs->slots[i];
        }
    }
    return 0; /* KFT_MAX_SIZE_SLOTS doldu */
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
 * Onbellek araligi disindaki codepoint'ler '?' olarak cizilir. */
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

    /* 1. Glifi Vektör Olarak Yükle */
    if ( FT_Load_Char( face, (FT_ULong)cp, FT_LOAD_NO_HINTING ) != 0 ) {
        g->valid = true;
        g->width = g->height = 0;
        g->advance = 0;
        g->coverage = 0;
        return g;
    }

    /* 2. LCD (Subpixel) Modunda Rasterize Et */
    if ( FT_Render_Glyph( face->glyph, FT_RENDER_MODE_LCD ) != 0 ) {
        g->valid = true;
        g->width = g->height = 0;
        g->advance = 0;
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
    g->advance   = (int16_t)( slot_ft->advance.x >> 6 );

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
 * 1. Bagimsiz Global Blend Fonksiyonu (Subpixel RGB)
 * ========================================================================= */
static uint32_t blend_subpixel( uint32_t background, uint32_t foreground, 
                                 uint8_t cov_r, uint8_t cov_g, uint8_t cov_b )
{
    uint8_t bg_r = (uint8_t)( ( background >> 16 ) & 0xFF );
    uint8_t bg_g = (uint8_t)( ( background >> 8 ) & 0xFF );
    uint8_t bg_b = (uint8_t)( background & 0xFF );
    
    uint8_t fg_r = (uint8_t)( ( foreground >> 16 ) & 0xFF );
    uint8_t fg_g = (uint8_t)( ( foreground >> 8 ) & 0xFF );
    uint8_t fg_b = (uint8_t)( foreground & 0xFF );

    uint8_t r = (uint8_t)( ( bg_r * ( 255 - cov_r ) + fg_r * cov_r ) / 255 );
    uint8_t g = (uint8_t)( ( bg_g * ( 255 - cov_g ) + fg_g * cov_g ) / 255 );
    uint8_t b = (uint8_t)( ( bg_b * ( 255 - cov_b ) + fg_b * cov_b ) / 255 );

    return graphics_rgb( r, g, b );
}

/* =========================================================================
 * 2. Ana Cizim Fonksiyonu
 * ========================================================================= */
void kayaos_ft_draw_text( int font_handle,
                           const char *text,
                           int x, int y,
                           uint32_t foreground, uint32_t background,
                           float font_size )
{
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

    FT_Set_Pixel_Sizes( face, 0, (FT_UInt)font_size );

    int ascent = (int)( ( (float)face->size->metrics.ascender ) / 64.0f );
    int baseline = y + ascent;
    int cursor_x = x;

    for ( size_t i = 0; text[i] != '\0'; ) {
        uint32_t ch = kft_utf8_next( text, &i );

        if ( ch == '\n' ) {
            cursor_x = x;
            baseline += (int)( ( (float)face->size->metrics.height ) / 64.0f );
            continue;
        }

        kft_glyph_t *g = rasterize_glyph( fs, slot, face, ch );

        if ( g->width > 0 && g->height > 0 && g->coverage != 0 ) {
            int draw_x0 = cursor_x + g->bearing_x;
            int draw_y0 = baseline - g->bearing_y;

            for ( int row = 0; row < g->height; row++ ) {
                size_t row_offset = (size_t)row * ((size_t)g->width * 3);

                for ( int col = 0; col < g->width; col++ ) {
                    size_t idx = row_offset + ((size_t)col * 3);
                    
                    uint8_t cov_r = g->coverage[idx + 0];
                    uint8_t cov_g = g->coverage[idx + 1];
                    uint8_t cov_b = g->coverage[idx + 2];

                    if ( cov_r == 0 && cov_g == 0 && cov_b == 0 )
                        continue;

                    uint32_t final_color = blend_subpixel( background, foreground, cov_r, cov_g, cov_b );
                    graphics_draw_pixel( draw_x0 + col, draw_y0 + row, final_color );
                }
            }
        }

        cursor_x += g->advance;
    }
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