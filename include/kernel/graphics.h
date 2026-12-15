#ifndef GRAPHICS_H
#define GRAPHICS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "kernel/multiboot.h"

/* Temel Veri Tipleri */

/* Çekirdek API Fonksiyonları */
bool graphics_initialize(const multiboot_info_t *info);
bool graphics_available(void);
uint32_t graphics_width(void);
uint32_t graphics_height(void);
void graphics_present(void);
void graphics_clear(uint32_t color);
void graphics_scroll_up(uint32_t pixels, uint32_t fill_color);

/* Kırpma (Clipping) Fonksiyonları */
void graphics_set_clip(int32_t x, int32_t y, int32_t w, int32_t h);
void graphics_reset_clip(void);
uint32_t *graphics_get_backbuffer(void);

/* Belirtilen bolgeyi "kirli" (degisti) olarak isaretler -- graphics_present()
 * SADECE kirli isaretlenen bolgeleri gercek ekrana (VRAM) basar. Dogrudan
 * backbuffer pointer'ina (graphics_get_backbuffer()) yazan HERHANGI bir
 * kod (bmp_draw, ozel blit fonksiyonlari vb.) cizdigi bolgeyi bu fonksiyonla
 * isaretlemek ZORUNDADIR, aksi halde cizim ekrana hic yansimayabilir. */
void graphics_mark_dirty(int x0, int y0, int x1, int y1);

/* İlkel Çizim API'leri */
void graphics_draw_pixel(int x, int y, uint32_t color);
void graphics_fill_rect(int x, int y, int width, int height, uint32_t color);
void graphics_blit_rgb(int x, int y, int w, int h, const uint32_t *pixels);
void graphics_draw_rect(int x, int y, int width, int height, uint32_t color);
void graphics_draw_rounded_rect(int x, int y, int w, int h, int r, uint32_t color);
void graphics_draw_line(int x0, int y0, int x1, int y1, uint32_t color);
void graphics_draw_triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t color);

/* Yazı Motoru API'leri */
void graphics_draw_char(int x, int y, char ch, uint32_t foreground, uint32_t background, int scale);
void graphics_draw_text(int x, int y, const char *text, uint32_t foreground, uint32_t background, int scale);
void graphics_draw_ttf_text(const uint8_t *ttf_buffer, const char *text, int x, int y, 
                            uint32_t foreground, uint32_t background, float font_size);

uint32_t graphics_rgb(uint8_t red, uint8_t green, uint8_t blue);

/* Kaba Kuvvet Eski Köprüler */
void put_pixel_fast(int x, int y, uint32_t color);
void update_screen(void);

void kserial_write_dec(uint32_t value);
void graphics_set_antialiasing(bool on); 
bool graphics_get_antialiasing(void); 
void graphics_stroke_rounded_rect(int x,int y,int w,int h,int r,int t,uint32_t color,uint8_t alpha);
void graphics_draw_shadow(int x, int y, int w, int h, int radius, int blur,
                          int offset_y, uint8_t alpha);
void graphics_invalidate_present(void);
void graphics_mark_dirty_rect(int x,int y,int w,int h);
void graphics_get_present_stats(uint32_t*,uint32_t*,uint32_t*,uint32_t*);

#endif