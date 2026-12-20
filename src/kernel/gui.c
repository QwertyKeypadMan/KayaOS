#include "kernel/gui.h"
#include "kernel/kclock.h"
#include "kernel/graphics.h"
#include "kernel/assets.h"
#include "kernel/bmp.h"
#include "kernel/terminal.h"
#include "kernel/keyboard.h"
#include "kernel/kstring.h"
#include "kernel/io.h"
#include "kernel/vfs.h"
#include "kernel/opa.h"
#include "kernel/kwin.h"
#include "kernel/kapp.h"
#include "freetype/kayaos/kayaos_freetype.h" 
#include "kernel/rtc.h"
#include "kernel/notepad.h"
#include "kernel/acpi/acpi.h"
#include "kernel/acpi/acpi_power.h"
#include "png_file.h"
#include <png.h>
#include <jpeglib.h>
#include <jerror.h>
#include <setjmp.h>
#include "kernel/ksnake.h"
#include "kernel/tetris.h"
#include <hb.h>

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifndef GUI_MENUBAR_HEIGHT
#define GUI_MENUBAR_HEIGHT 22
#endif

/* Harici Uygulama Başlatıcı Tanımları */
extern void kterm_open(void);
extern void kbrowser_open(void);
extern void fm_open(void);
extern void taskmgr_open(void);
extern void sysinfo_open(void);
extern void kaya_designer_ui_open(void);
extern void settings_open(void);
extern void snake_open(void);
extern void tetris_open(void);
extern void doom_open(void);

extern void fm_handle_mouse(int win_id, int mouse_x, int mouse_y, uint8_t buttons);
extern void fm_handle_wheel(int win_id, int mouse_x, int mouse_y, int delta);
extern void notepad_handle_mouse(int win_id, int mouse_x, int mouse_y, uint8_t buttons);

/* graphics.c icinde tanimli fonksiyonlar ve backbuffer erisimi */
extern void fill_rounded_rect_alpha(int x, int y, int w, int h, int r, uint32_t color, uint8_t alpha);
extern void opa_window_on_closed(int win_id);
extern uint32_t *graphics_get_backbuffer(void);

/* Kernel bellek tahsis edicisi */
extern void *kmalloc(size_t size);
extern void kfree(void *ptr);

#define GUI_START_MENU_MAX_ITEMS 8
#define GUI_START_ICON_SIZE    32

/* ACPI ve Menü Buton Ölçüleri */
#define GUI_POWER_BTN_W 95
#define GUI_POWER_BTN_H 28
#define GUI_POWER_AREA_H 38
#define GUI_GAMES_AREA_H 34
#define GUI_HEADER_AREA_H 36
#define GUI_FOOTER_AREA_H (GUI_POWER_AREA_H + GUI_GAMES_AREA_H)
#define GUI_STATUSBAR_HEIGHT  1

/* =========================================================================
 * RENK PALETİ TANIMLARI (Siyah - Gri Monokrom ve Mavi Vurgu)
/* =========================================================================
 * YENİLENMİŞ MODERN SLATE / NEO-DARK TEMA PALETİ
 * ========================================================================= */
#define COLOR_BG_DARK        graphics_rgb(10, 11, 14)     /* Derin OLED Siyahı */
#define COLOR_TOPBAR_BG      graphics_rgb(18, 20, 26)     /* Şeffaf Cam Görev Çubuğu */
#define COLOR_WIN_BG         graphics_rgb(20, 22, 28)     /* Pencere İç Gövdesi */
#define COLOR_WIN_TITLE_ACT  graphics_rgb(32, 36, 48)     /* Aktif Pencere Başlık Çubuğu */
#define COLOR_WIN_TITLE_INA  graphics_rgb(22, 24, 32)     /* Pasif Başlık Çubuğu */
#define COLOR_BORDER_SUBTLE  graphics_rgb(50, 56, 72)     /* İnce Glassmorphic Kenarlık */
#define COLOR_ACCENT_BLUE    graphics_rgb(59, 130, 246)   /* Canlı Mavi Vurgu (Tailwind-style) */
#define COLOR_HOVER_BG       graphics_rgb(42, 48, 64)     /* Yumuşak Hover Arka Planı */
#define COLOR_TEXT_MAIN      graphics_rgb(243, 244, 246)   /* Yüksek Kontrast Ana Metin */
#define COLOR_TEXT_MUTED     graphics_rgb(243, 244, 246)   /* Sönük/İkincil Metin */

/* Ek Vurgu ve Işık Renkleri */
#define COLOR_ACCENT_GLOW    graphics_rgb(96, 165, 250)   /* Aktif Pencere Üst Çizgisi */
#define COLOR_ACCENT_RED     graphics_rgb(239, 68, 68)
#define COLOR_ACCENT_YELLOW  graphics_rgb(245, 158, 11)
#define COLOR_ACCENT_GREEN   graphics_rgb(34, 197, 94)
#define COLOR_GLASS_HI       graphics_rgb(255, 255, 255)

/* Ek vurgu renkleri */

/* =========================================================================
 * PNG ASSET CACHING SYSTEM
 * ========================================================================= */
#define PNG_CACHE_MAX_ENTRIES 64

typedef struct {
    char asset_name[64];
    uint32_t *pixels;
    uint32_t width;
    uint32_t height;
    bool valid;
} png_cache_entry_t;

static png_cache_entry_t g_png_cache[PNG_CACHE_MAX_ENTRIES];
static int g_png_cache_count = 0;

/* =========================================================================
 * MINIMIZE / MAXIMIZE DURUM TAKİP YAPISI
 * ========================================================================= */
typedef enum {
    ANIM_TYPE_OPEN_RESTORE = 0, /* Dock'tan ekrana büyüme */
    ANIM_TYPE_MINIMIZE     = 1  /* Ekrandan Dock'a küçülüp süzülme */
} anim_type_t;

typedef struct {
    bool is_minimized;
    bool is_maximized;
    bool is_snapped;        /* Kenara yaslanmis (sol/sag yari-ekran) mi? */
    int saved_x;
    int saved_y;
    int saved_w;
    int saved_h;
    
    /* Animasyon Durum Bilgileri */
    bool animating;
    int anim_progress;      /* 0 - 100 arası */
    anim_type_t anim_type;  /* Açılma mı küçülme mi? */
    int target_x;           /* Dock ikonunun X koordinatı */
    int target_y;           /* Dock ikonunun Y koordinatı */
} win_extra_t;

static win_extra_t g_win_extra[4];
static char g_current_wallpaper[64] = "wallpaper.jpeg";
static char g_current_cursor[64]    = "cursorwhite.png";

/* =========================================================================
 * WALLPAPER CACHING & DOUBLE BUFFERING SISTEMI
 * ========================================================================= */
static uint32_t *g_wallpaper_cache = NULL;
static int g_wp_cache_w = 0;
static int g_wp_cache_h = 0;
static bool g_wallpaper_cached = false;

/* =========================================================================
 * BUZLU CAM (FROSTED GLASS)
 * Duvar kagidi 1/4 boyuta indirilip bulaniklastirilir (acilista bir kez).
 * glass_fill() bu bulanik kopyayi (bilinear) ornekleyip uzerine renk bindirir:
 * dock, Launchpad ve tepsi "cam" gibi gorunur -- gercek zamanli blur maliyeti yok.
 * ========================================================================= */
#define GLASS_Q    4
#define GLASS_MAXQ 512
static uint32_t *g_glass_q = NULL;
static int g_glass_qw = 0, g_glass_qh = 0;

static void glass_build(const uint32_t *src, int w, int h) {
    int qw = w / GLASS_Q, qh = h / GLASS_Q;
    if (!src || qw < 8 || qh < 8 || qw > GLASS_MAXQ || qh > GLASS_MAXQ) { g_glass_q = NULL; return; }
    if (g_glass_q == NULL || g_glass_qw != qw || g_glass_qh != qh) {
        g_glass_q = (uint32_t *)kmalloc((size_t)qw * qh * sizeof(uint32_t));
        if (!g_glass_q) return;
    }
    g_glass_qw = qw; g_glass_qh = qh;

    for (int y = 0; y < qh; y++) {
        for (int x = 0; x < qw; x++) {
            uint32_t r = 0, g = 0, b = 0;
            for (int j = 0; j < GLASS_Q; j++) {
                const uint32_t *row = &src[(y * GLASS_Q + j) * w + x * GLASS_Q];
                for (int i = 0; i < GLASS_Q; i++) {
                    uint32_t c = row[i];
                    r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF;
                }
            }
            r /= (GLASS_Q * GLASS_Q); g /= (GLASS_Q * GLASS_Q); b /= (GLASS_Q * GLASS_Q);
            g_glass_q[y * qw + x] = (r << 16) | (g << 8) | b;
        }
    }

    /* 3 gecis ayrilabilir kutu bulaniklastirma (yaricap 3) */
    static uint32_t tmp[GLASS_MAXQ];
    const int R = 3;
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < qh; y++) {
            uint32_t *row = &g_glass_q[y * qw];
            for (int x = 0; x < qw; x++) {
                uint32_t r = 0, g = 0, b = 0;
                for (int k = -R; k <= R; k++) {
                    int xx = x + k; if (xx < 0) xx = 0; if (xx >= qw) xx = qw - 1;
                    uint32_t c = row[xx]; r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF;
                }
                tmp[x] = ((r / (2 * R + 1)) << 16) | ((g / (2 * R + 1)) << 8) | (b / (2 * R + 1));
            }
            for (int x = 0; x < qw; x++) row[x] = tmp[x];
        }
        for (int x = 0; x < qw; x++) {
            for (int y = 0; y < qh; y++) {
                uint32_t r = 0, g = 0, b = 0;
                for (int k = -R; k <= R; k++) {
                    int yy = y + k; if (yy < 0) yy = 0; if (yy >= qh) yy = qh - 1;
                    uint32_t c = g_glass_q[yy * qw + x]; r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF;
                }
                tmp[y] = ((r / (2 * R + 1)) << 16) | ((g / (2 * R + 1)) << 8) | (b / (2 * R + 1));
            }
            for (int y = 0; y < qh; y++) g_glass_q[y * qw + x] = tmp[y];
        }
    }
}

static inline uint32_t glass_lerp(uint32_t a, uint32_t b, uint32_t t) {
    uint32_t rb = (((a & 0x00FF00FFu) * (256 - t)) + ((b & 0x00FF00FFu) * t)) >> 8;
    uint32_t g  = (((a & 0x0000FF00u) * (256 - t)) + ((b & 0x0000FF00u) * t)) >> 8;
    return (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
}

/* Yuvarlatilmis dikdortgen icine buzlu cam doldurur; tint = ustune bindirilen renk. */
static void glass_fill(int x, int y, int w, int h, int r, uint32_t tint, uint8_t ta) {
    uint32_t *bb = graphics_get_backbuffer();
    int sw = (int)graphics_width(), sh = (int)graphics_height();
    if (!bb || w <= 0 || h <= 0) return;

    if (g_glass_q == NULL) {   /* bulanik kopya yoksa duz yari saydam dolgu */
        uint16_t a2 = (uint16_t)ta + 70; if (a2 > 255) a2 = 255;
        fill_rounded_rect_alpha(x, y, w, h, r, tint, (uint8_t)a2);
        return;
    }

    if (r > 30) r = 30;
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    int inset[32];
    for (int k = 0; k < r; k++) {
        int fy = (r - k) * 2 - 1;
        int d2 = 4 * r * r - fy * fy, dx = 0;
        while ((dx + 1) * (dx + 1) <= d2) dx++;
        inset[k] = r - (dx + 1) / 2;
        if (inset[k] < 0) inset[k] = 0;
    }

    uint32_t t256 = ta;
    for (int py = y; py < y + h; py++) {
        if (py < 0 || py >= sh) continue;
        int top = py - y, bot = y + h - 1 - py;
        int k = top < bot ? top : bot;
        int ins = (k < r) ? inset[k] : 0;
        int x0 = x + ins, x1 = x + w - ins;
        if (x0 < 0) x0 = 0;
        if (x1 > sw) x1 = sw;

        int qy = py << 6;                    /* py * 256 / GLASS_Q */
        int iy = qy >> 8, fy8 = qy & 255;
        int iy1 = iy + 1; if (iy >= g_glass_qh) iy = g_glass_qh - 1; if (iy1 >= g_glass_qh) iy1 = g_glass_qh - 1;
        const uint32_t *r0 = &g_glass_q[iy * g_glass_qw];
        const uint32_t *r1 = &g_glass_q[iy1 * g_glass_qw];
        uint32_t *row = &bb[py * sw];

        for (int px = x0; px < x1; px++) {
            int qx = px << 6;
            int ix = qx >> 8, fx8 = qx & 255;
            int ix1 = ix + 1; if (ix >= g_glass_qw) ix = g_glass_qw - 1; if (ix1 >= g_glass_qw) ix1 = g_glass_qw - 1;
            uint32_t a = glass_lerp(r0[ix], r0[ix1], (uint32_t)fx8);
            uint32_t b = glass_lerp(r1[ix], r1[ix1], (uint32_t)fx8);
            uint32_t c = glass_lerp(a, b, (uint32_t)fy8);
            row[px] = glass_lerp(c, tint & 0x00FFFFFFu, t256);
        }
    }
    graphics_mark_dirty_rect(x, y, w, h);
}

static uint32_t lerp_rgb(uint32_t a, uint32_t b, int t, int max) {
    if (max <= 0) return a;
    return glass_lerp(a & 0x00FFFFFFu, b & 0x00FFFFFFu, (uint32_t)((t * 256) / max));
}

/* Metin genisligi tahmini (FreeType olcme API'si yok): UTF-8 karakter sayisi * em * 0.54 */
static int ui_text_w_est(const char *t, float size) {
    int n = 0;
    for (const char *p = t; *p; p++) if (((unsigned char)*p & 0xC0) != 0x80) n++;
    return (int)((float)n * size * 0.54f + 0.5f);
}

void gui_invalidate_wallpaper(void) {
    g_wallpaper_cached = false;
}

static void init_wallpaper_cache(int w, int h) {
    if (g_wallpaper_cache == NULL || g_wp_cache_w != w || g_wp_cache_h != h) {
        g_wallpaper_cache = (uint32_t *)kmalloc(w * h * sizeof(uint32_t));
        if (!g_wallpaper_cache) {
            g_wallpaper_cached = false;
            return;
        }
    }

    g_wp_cache_w = w;
    g_wp_cache_h = h;

    const asset_t *wp_asset = asset_find(g_current_wallpaper);
    if (wp_asset != NULL) {
        gui_draw_image(g_current_wallpaper, 0, 0);
    } else {
        graphics_fill_rect(0, 0, w, h, COLOR_BG_DARK);
    }

    uint32_t *backbuffer = graphics_get_backbuffer();
    if (backbuffer != NULL) {
        k_memcpy(g_wallpaper_cache, backbuffer, w * h * sizeof(uint32_t));
        g_wallpaper_cached = true;
        glass_build(g_wallpaper_cache, w, h);
    }
}

static void draw_wallpaper(void) {
    int w = (int)graphics_width();
    int h = (int)graphics_height();

    if (!g_wallpaper_cached || g_wp_cache_w != w || g_wp_cache_h != h) {
        init_wallpaper_cache(w, h);
        return;
    }

    uint32_t *backbuffer = graphics_get_backbuffer();
    if (backbuffer && g_wallpaper_cache) {
        k_memcpy(backbuffer, g_wallpaper_cache, w * h * sizeof(uint32_t));
    } else {
        const asset_t *wp_asset = asset_find(g_current_wallpaper);
        if (wp_asset != NULL) {
            gui_draw_image(g_current_wallpaper, 0, 0);
        } else {
            graphics_fill_rect(0, 0, w, h, COLOR_BG_DARK);
        }
    }
}

/* Forward Declarations */
void notepad_open(const char *path);
void notepad_close(void);
void notepad_new(void);
bool notepad_save_file(const char *path);
bool notepad_load_file(const char *path);
void gui_notify(const char *text);

/* =========================================================================
 * MENUBAR VE DIALOG SİSTEMİ
 * ========================================================================= */
typedef void (*gui_save_dialog_cb_t)(const char *filename, bool saved);

static bool g_save_dialog_open = false;
static char g_save_dialog_filename[128] = "yeni_dosya.txt";

bool gui_save_dialog_is_open(void) {
    return g_save_dialog_open;
}

void gui_show_save_dialog(const char *default_filename, int parent_win_id, gui_save_dialog_cb_t cb) {
    (void)parent_win_id;
    g_save_dialog_open = true;

    if (default_filename && k_strlen(default_filename) > 0) {
        k_strlcpy(g_save_dialog_filename, default_filename, sizeof(g_save_dialog_filename));
    } else {
        k_strlcpy(g_save_dialog_filename, "yeni_dosya.txt", sizeof(g_save_dialog_filename));
    }

    if (cb) {
        cb(g_save_dialog_filename, true);
    }

    g_save_dialog_open = false;
}

void gui_menubar_init(gui_menubar_t *mb) {
    if (!mb) return;
    k_memset(mb, 0, sizeof(gui_menubar_t));
    mb->active_menu = -1;
}

int gui_menubar_add_menu(gui_menubar_t *mb, const char *title) {
    if (!mb || !title || mb->header_count >= GUI_MENU_MAX_TITLES) return -1;

    int idx = mb->header_count;
    k_strlcpy(mb->headers[idx].title, title, sizeof(mb->headers[idx].title));
    mb->headers[idx].item_count = 0;

    if (idx == 0) {
        mb->headers[idx].x_offset = 6;
    } else {
        int prev_len = k_strlen(mb->headers[idx - 1].title);
        int prev_width = (prev_len * 8) + 16;
        mb->headers[idx].x_offset = mb->headers[idx - 1].x_offset + prev_width;
    }

    mb->header_count++;
    return idx;
}

bool gui_menubar_add_item(gui_menubar_t *mb, int menu_idx, const char *label, menu_item_callback_t cb) {
    if (!mb || menu_idx < 0 || menu_idx >= mb->header_count) return false;

    gui_menu_header_t *m = &mb->headers[menu_idx];
    if (m->item_count >= GUI_MENU_MAX_ITEMS) return false;

    gui_menu_item_t *item = &m->items[m->item_count];
    if (label) {
        k_strlcpy(item->title, label, sizeof(item->title));
    } else {
        item->title[0] = '\0';
    }
    item->callback = cb;
    item->is_separator = false;
    item->enabled = true;
    m->item_count++;
    return true;
}

bool gui_menubar_add_separator(gui_menubar_t *mb, int menu_idx) {
    if (!mb || menu_idx < 0 || menu_idx >= mb->header_count) return false;

    gui_menu_header_t *m = &mb->headers[menu_idx];
    if (m->item_count >= GUI_MENU_MAX_ITEMS) return false;

    gui_menu_item_t *item = &m->items[m->item_count];
    item->title[0] = '\0';
    item->callback = NULL;
    item->is_separator = true;
    item->enabled = false;
    m->item_count++;
    return true;
}

void gui_draw_menubar(gui_menubar_t *mb, int x, int y, int w) {
    if (!mb) return;

    graphics_fill_rect(x, y, w, GUI_MENUBAR_HEIGHT, COLOR_WIN_TITLE_INA);

    for (int i = 0; i < mb->header_count; i++) {
        gui_menu_header_t *m = &mb->headers[i];
        int header_x = x + m->x_offset;
        int header_w = (k_strlen(m->title) * 8) + 16;

        bool is_active = (mb->active_menu == i);
        if (is_active) {
            graphics_fill_rect(header_x, y, header_w, GUI_MENUBAR_HEIGHT, COLOR_WIN_TITLE_ACT);
        }

        ui_draw_text(m->title, header_x + 8, y + 4,
                     COLOR_TEXT_MAIN,
                     is_active ? COLOR_WIN_TITLE_ACT : COLOR_WIN_TITLE_INA,
                     12.0f);
    }

    if (mb->active_menu >= 0 && mb->active_menu < mb->header_count) {
        gui_menu_header_t *m = &mb->headers[mb->active_menu];

        int drop_x = x + m->x_offset;
        int drop_y = y + GUI_MENUBAR_HEIGHT;
        int drop_w = 160;
        int item_height = 22;
        int drop_h = m->item_count * item_height + 4;

        fill_rounded_rect_alpha(drop_x, drop_y, drop_w, drop_h, 6, graphics_rgb(35, 35, 35), 245);
        graphics_draw_rounded_rect(drop_x, drop_y, drop_w, drop_h, 6, COLOR_BORDER_SUBTLE);

        for (int j = 0; j < m->item_count; j++) {
            gui_menu_item_t *item = &m->items[j];
            int item_y = drop_y + 2 + (j * item_height);

            if (item->is_separator) {
                graphics_fill_rect(drop_x + 6, item_y + item_height / 2, drop_w - 12, 1, COLOR_BORDER_SUBTLE);
            } else {
                ui_draw_text(item->title, drop_x + 12, item_y + 4,
                             item->enabled ? COLOR_TEXT_MAIN : COLOR_TEXT_MUTED,
                             graphics_rgb(35, 35, 35), 12.0f);
            }
        }
    }
}

bool gui_menubar_handle_mouse(gui_menubar_t *mb, int mouse_x, int mouse_y, uint8_t buttons, bool is_click) {
    (void)buttons;
    if (!mb) return false;

    if (mb->active_menu >= 0 && mb->active_menu < mb->header_count) {
        gui_menu_header_t *m = &mb->headers[mb->active_menu];
        int drop_x = m->x_offset;
        int drop_y = GUI_MENUBAR_HEIGHT;
        int drop_w = 160;
        int item_height = 22;
        int drop_h = m->item_count * item_height + 4;

        if (mouse_x >= drop_x && mouse_x < drop_x + drop_w &&
            mouse_y >= drop_y && mouse_y < drop_y + drop_h) {

            if (is_click) {
                int clicked_idx = (mouse_y - drop_y - 2) / item_height;
                if (clicked_idx >= 0 && clicked_idx < m->item_count) {
                    gui_menu_item_t *item = &m->items[clicked_idx];
                    if (item->enabled && !item->is_separator && item->callback) {
                        item->callback();
                    }
                }
                mb->active_menu = -1;
            }
            return true;
        }
    }

    if (mouse_y >= 0 && mouse_y < GUI_MENUBAR_HEIGHT) {
        for (int i = 0; i < mb->header_count; i++) {
            gui_menu_header_t *m = &mb->headers[i];
            int header_x = m->x_offset;
            int header_w = (k_strlen(m->title) * 8) + 16;

            if (mouse_x >= header_x && mouse_x < header_x + header_w) {
                if (is_click) {
                    mb->active_menu = (mb->active_menu == i) ? -1 : i;
                } else if (mb->active_menu >= 0) {
                    mb->active_menu = i;
                }
                return true;
            }
        }
    }

    if (is_click && mb->active_menu != -1) {
        mb->active_menu = -1;
    }

    return false;
}

/* =========================================================================
 * BAŞLAT MENÜSÜ (LAUNCHPAD) VERİ YAPILARI VE CACHE
 * ========================================================================= */
typedef struct {
    char display_name[24];
    char full_path[64];
    const asset_t *icon;
} start_menu_item_t;

static start_menu_item_t g_start_menu_cache[GUI_START_MENU_MAX_ITEMS];
static int g_start_menu_cache_count = 0;

/* DIRTY RECTANGLE BUFFER & CONTROL */
static uint32_t *g_start_menu_buffer = NULL;
static int g_start_menu_buf_w = 0;
static int g_start_menu_buf_h = 0;
static bool g_start_menu_dirty = true;
static int g_start_menu_last_hover = -2;

void gui_invalidate_start_menu(void) {
    g_start_menu_dirty = true;
}

static int scan_desktop_apps(start_menu_item_t *out, int max_items);
void start_menu_geometry(int *out_x, int *out_y, int *out_h, int item_count);

/* =========================================================================
 * NATIVE WIDGET TANIMLARI
 * ========================================================================= */
typedef enum {
    GUI_WIDGET_BUTTON,
    GUI_WIDGET_TEXTBOX
} gui_widget_type_t;

typedef struct gui_widget {
    gui_widget_type_t type;
    int x, y, w, h;
    char label[64];
    char text[128];
    bool is_hovered;
    bool is_pressed;
    bool is_focused;
    void (*on_click)(void);
} gui_widget_t;

/* =========================================================================
 * SERI PORT (COM1) DEBUG LOGGER
 * ========================================================================= */
#define KSERIAL_COM1 0x3F8

static void kserial_init(void) {
    outb(KSERIAL_COM1 + 1, 0x00);
    outb(KSERIAL_COM1 + 3, 0x80);
    outb(KSERIAL_COM1 + 0, 0x03);
    outb(KSERIAL_COM1 + 1, 0x00);
    outb(KSERIAL_COM1 + 3, 0x03);
    outb(KSERIAL_COM1 + 2, 0xC7);
    outb(KSERIAL_COM1 + 4, 0x0B);
}

static bool kserial_tx_empty(void) {
    return (inb(KSERIAL_COM1 + 5) & 0x20) != 0;
}

static void kserial_putc(char c) {
    while (!kserial_tx_empty()) { }
    outb(KSERIAL_COM1, (uint8_t)c);
}

void kserial_write(const char *s) {
    while (*s) {
        if (*s == '\n') kserial_putc('\r');
        kserial_putc(*s++);
    }
}

void kserial_write_dec(uint32_t value) {
    char buf[11];
    int i = 0;
    if (value == 0) { kserial_putc('0'); return; }
    while (value > 0 && i < 10) { buf[i++] = (char)('0' + value % 10); value /= 10; }
    while (i > 0) kserial_putc(buf[--i]);
}

/* =========================================================================
 * fedi Grafik Kabugu (GUI)
 * ========================================================================= */
#define GUI_MAX_WINDOWS        4
#define GUI_TITLEBAR_HEIGHT    28

/* Serbest yeniden boyutlandirma ayarlari */
#define GUI_RESIZE_MARGIN      6    /* kenardan bu kadar px icinde/disinda yakalanir */
#define GUI_RESIZE_MIN_W       220
#define GUI_RESIZE_MIN_H       140

/* Kenara-yaslama (snap) ayarlari */
#define GUI_SNAP_EDGE_THRESHOLD 8    /* ekran kenarina bu kadar px kala tetiklenir */
#define GUI_SNAP_NONE           0
#define GUI_SNAP_LEFT           1
#define GUI_SNAP_RIGHT          2

static int g_snap_preview = GUI_SNAP_NONE;
#define GUI_CURSOR_H           20

#define GUI_DOCK_ICON_IMG       32   /* uygulama ikon görselinin gerçek boyutu (px) */
#define GUI_DOCK_ICON_SIZE      38   /* dock içindeki ikon hücresinin boyutu (px) */
#define GUI_DOCK_ICON_OFFSET    ((GUI_DOCK_ICON_SIZE - GUI_DOCK_ICON_IMG) / 2)
#define GUI_DOCK_ICON_GAP        10
#define GUI_DOCK_PAD_X          12
#define GUI_DOCK_PAD_Y           3
#define GUI_DOCK_MARGIN          0   /* Yere tamamen birleşik yapıldı */
#define GUI_DOCK_BAR_H          (GUI_DOCK_ICON_SIZE + GUI_DOCK_PAD_Y * 2 + 12)
#define GUI_DOCK_MAX_PINNED     10
#define GUI_DOCK_MAX_SLOTS      (1 + GUI_DOCK_MAX_PINNED + GUI_MAX_WINDOWS)
#define GUI_DOCK_DRAG_THRESHOLD_SQ 64
#define GUI_DOCK_CLOCK_GAP      14
#define GUI_DOCK_CLOCK_W        50
#define GUI_LP_COLS             4
#define GUI_LP_CELL_W           96
#define GUI_LP_CELL_H          104
#define GUI_LP_ICON_SIZE        48
#define GUI_LP_PAD              26
#define GUI_LP_PANEL_W          (GUI_LP_COLS * GUI_LP_CELL_W + GUI_LP_PAD * 2)
#define GUI_LP_HEADER_H         34

#define GUI_POWER_BTN_LEGACY_W 175

#define GUI_NOTIFY_MAX_LEN            96
#define GUI_NOTIFY_DURATION_FRAMES    180
#define GUI_NOTIFY_FADE_FRAMES        30

struct gui_window;
typedef void (*gui_draw_cb_t)(struct gui_window *win, int cx, int cy, int cw, int ch);

typedef void (*gui_key_cb_t)(int win_id, char ch, uint8_t scancode);
typedef void (*gui_key_ex_cb_t)(int win_id, char ch, uint8_t scancode,
                                int pressed, uint8_t mods);
typedef void (*gui_close_cb_t)(int win_id);
typedef void (*gui_mouse_cb_t)(int win_id, int x, int y, uint8_t buttons);

static gui_key_cb_t   g_key_callbacks[GUI_MAX_WINDOWS]   = { NULL };
static gui_key_ex_cb_t g_key_ex_callbacks[GUI_MAX_WINDOWS] = { NULL };
static gui_close_cb_t g_close_callbacks[GUI_MAX_WINDOWS] = { NULL };
static gui_mouse_cb_t g_mouse_callbacks[GUI_MAX_WINDOWS] = { NULL };
static gui_mouse_cb_t g_mouse_move_callbacks[GUI_MAX_WINDOWS] = { NULL };
static gui_wheel_cb_t g_wheel_callbacks[GUI_MAX_WINDOWS] = { NULL };

/* Tekerlek olaylari kare basina bir kez dagitilir. */
static int g_pending_wheel = 0;

static gui_window_t windows[GUI_MAX_WINDOWS];
static int z_order[GUI_MAX_WINDOWS];
static int window_count = 0;

/* =========================================================================
 * PENCERE "CHROME" DIRTY CACHE
 * ========================================================================= */
#define GUI_CHROME_BUF_H (GUI_TITLEBAR_HEIGHT + 2)

typedef struct {
    bool init;
    int last_x, last_y, last_w, last_h;
    bool last_focused;
    bool chrome_dirty;
    uint32_t *buf;
    int buf_w;
} win_chrome_cache_t;

static win_chrome_cache_t g_win_chrome[GUI_MAX_WINDOWS];

void gui_invalidate_window(int win_id) {
    if (win_id >= 0 && win_id < GUI_MAX_WINDOWS) {
        g_win_chrome[win_id].chrome_dirty = true;
    }
}

static void ensure_chrome_buffer(win_chrome_cache_t *cc, int screen_w) {
    if (cc->buf == NULL || cc->buf_w < screen_w) {
        cc->buf = (uint32_t *)kmalloc((size_t)screen_w * GUI_CHROME_BUF_H * sizeof(uint32_t));
        cc->buf_w = screen_w;
    }
}

static uint32_t frame_counter = 0;
static uint32_t g_frame_dt_ms = 16;     /* son kareden beri gecen gercek sure */
static uint32_t g_notify_end_ms = 0;
static bool last_mouse_down = false;
static int hovered_dock_icon = -1;

static int g_mouse_x = 0;
static int g_mouse_y = 0;
static bool g_mouse_down = false;

static int g_ui_font = -1;
static int g_ui_font_italic = -1; /* assets/a_italic.ttf -- yoksa -1 kalir */
static int g_ui_font_bold   = -1; /* assets/a_bold.ttf   -- yoksa -1 kalir */
static bool g_debug_font_found = false;
static size_t g_debug_font_size = 0;

static bool g_start_menu_open = false;
static char g_notify_text[GUI_NOTIFY_MAX_LEN];
static uint32_t g_notify_timer = 0;

static int clampi(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void gui_set_mouse_callback(int win_id, gui_mouse_cb_t cb) {
    if (win_id >= 0 && win_id < GUI_MAX_WINDOWS) {
        g_mouse_callbacks[win_id] = cb;
    }
}

void gui_set_mouse_move_callback(int win_id, gui_mouse_cb_t cb) {
    if (win_id >= 0 && win_id < GUI_MAX_WINDOWS) {
        g_mouse_move_callbacks[win_id] = cb;
    }
}

void gui_set_wheel_callback(int win_id, gui_wheel_cb_t cb) {
    if (win_id >= 0 && win_id < GUI_MAX_WINDOWS) {
        g_wheel_callbacks[win_id] = cb;
    }
}

void gui_add_wheel(int delta) {
    g_pending_wheel += delta;
}

void gui_set_cursor(const char *bmp_path) {
    if (bmp_path && bmp_path[0] != '\0') {
        k_strlcpy(g_current_cursor, bmp_path, sizeof(g_current_cursor));
    }
}

void gui_set_wallpaper(const char *bmp_path) {
    if (bmp_path && bmp_path[0] != '\0') {
        k_strlcpy(g_current_wallpaper, bmp_path, sizeof(g_current_wallpaper));
        gui_invalidate_wallpaper();
    }
}

static bool g_power_submenu_open = false;
static bool g_games_submenu_open = false;

#define GUI_TASKBAR_TOP    0
#define GUI_TASKBAR_BOTTOM 1

static int g_taskbar_position = GUI_TASKBAR_BOTTOM;

int gui_get_taskbar_position(void) {
    return g_taskbar_position;
}

void gui_set_taskbar_position(int position) {
    g_taskbar_position = (position == GUI_TASKBAR_BOTTOM) ? GUI_TASKBAR_BOTTOM : GUI_TASKBAR_TOP;
    g_start_menu_open = false;
    g_power_submenu_open = false;
    g_games_submenu_open = false;
    g_start_menu_dirty = true;
}

static int gui_workspace_top(void) {
    if (g_taskbar_position == GUI_TASKBAR_BOTTOM) return 0;
    return GUI_DOCK_BAR_H + GUI_DOCK_MARGIN * 2;
}

static int gui_workspace_drag_bottom_limit(void) {
    if (g_taskbar_position == GUI_TASKBAR_BOTTOM) {
        return (int)graphics_height() - GUI_DOCK_BAR_H - GUI_DOCK_MARGIN * 2 - 100;
    }
    return (int)graphics_height() - 100;
}

static void bring_to_front(int z_idx);

/* =========================================================================
 * SÜRÜKLE-BIRAK DURUM MAKİNESİ (Başlat Menüsü <-> Dock)
 * ========================================================================= */
typedef enum { DRAG_NONE = 0, DRAG_FROM_STARTMENU, DRAG_FROM_DOCK } drag_source_t;

static drag_source_t g_drag_source = DRAG_NONE;
static int  g_drag_src_index = -1;
static int  g_drag_start_x = 0, g_drag_start_y = 0;
static bool g_drag_active = false;
static char g_drag_label[24];
static char g_drag_ref[64];
static char g_drag_icon_png[32];
static const asset_t *g_drag_icon_bmp = NULL;

/* =========================================================================
 * DOCK PIN (SABİTLENMİŞ UYGULAMA) YÖNETİMİ
 * ========================================================================= */
typedef struct {
    bool used;
    char label[24];
    char ref[64];
    char icon_png[32];
    const asset_t *icon_bmp;
} dock_pin_t;

static dock_pin_t g_dock_pins[GUI_DOCK_MAX_PINNED];
static int g_dock_pin_count = 0;

typedef struct {
    bool is_launcher;
    int pin_idx;   /* -1 ise pinlenmemis */
    int win_id;    /* -1 ise acik pencere yok */
    char icon_png[32];
    const asset_t *icon_bmp;
    char label[24];
} dock_slot_t;

static dock_slot_t g_dock_slots[GUI_DOCK_MAX_SLOTS];
static int g_dock_slot_count = 0;

/* ---- Dock DIRTY-CACHE (gereksiz yeniden cizimi onlemek icin) ---- */
static dock_slot_t g_dock_slots_prev[GUI_DOCK_MAX_SLOTS];
static int g_dock_slot_count_prev = -1;
static int g_dock_hover_prev = -3;
static int g_dock_drag_hide_prev = -2;
static char g_dock_clock_prev[6] = "";
static uint32_t *g_dock_buffer = NULL;
static int g_dock_buf_w = 0;
static int g_dock_buf_h = 0;
static bool g_dock_dirty = true;

void gui_invalidate_dock(void) {
    g_dock_dirty = true;
}

static bool dock_slot_equal(const dock_slot_t *a, const dock_slot_t *b) {
    if (a->is_launcher != b->is_launcher) return false;
    if (a->pin_idx != b->pin_idx) return false;
    if (a->win_id != b->win_id) return false;
    if (a->icon_bmp != b->icon_bmp) return false;
    if (!k_streq(a->icon_png, b->icon_png)) return false;
    if (!k_streq(a->label, b->label)) return false;
    return true;
}

/* Ref bir Ring3 uygulama paketi (.kapp) dosyasina mi isaret ediyor? */
static bool ref_is_kapp(const char *ref) {
    if (!ref) return false;
    size_t n = k_strlen(ref);
    return n > 5 && k_streq(ref + n - 5, ".kapp");
}

static void launch_by_ref(const char *ref) {
    if (!ref) return;
    if (k_streq(ref, "builtin:terminal")) kterm_open();
    else if (k_streq(ref, "builtin:browser")) kbrowser_open();
    else if (k_streq(ref, "builtin:filemanager")) fm_open();
    else if (k_streq(ref, "builtin:taskmanager")) taskmgr_open();
    else if (k_streq(ref, "builtin:notepad")) notepad_open(NULL);
    else if (k_streq(ref, "builtin:settings")) settings_open();
	else if (k_streq(ref, "builtin:sysinfo")) sysinfo_open();
    else if (ref_is_kapp(ref)) {
        if (run_kapp_from_ramfs_args(ref, NULL) < 0) {
            gui_notify("Uygulama baslatilamadi");
        }
    }
    else opa_run(0, ref);
}

/* Pencereyi baslikla bulur. want_kapp true ise yalnizca kwin (.kapp)
 * pencerelerine, false ise yalnizca yerlesik (builtin) pencerelere bakar;
 * boylece ayni baslikli ("Terminal" gibi) builtin ve kapp pencereleri
 * birbirine karismaz. */
static int find_window_by_title(const char *title, bool want_kapp) {
    if (!title || title[0] == '\0') return -1;
    for (int i = 0; i < GUI_MAX_WINDOWS; i++) {
        if (!windows[i].open || !k_streq(windows[i].title, title)) continue;
        if (kwin_is_kapp_gui_window(i) == want_kapp) return i;
    }
    return -1;
}

static void dock_focus_window(int win_id) {
    if (win_id < 0 || win_id >= GUI_MAX_WINDOWS || !windows[win_id].open) return;
    g_win_extra[win_id].is_minimized = false;
    for (int z = 0; z < window_count; z++) {
        if (z_order[z] == win_id) { bring_to_front(z); break; }
    }
}

static bool dock_pin_exists(const char *ref) {
    for (int i = 0; i < g_dock_pin_count; i++) {
        if (k_streq(g_dock_pins[i].ref, ref)) return true;
    }
    return false;
}

/* 0..100 arasındaki doğrusal ilerlemeyi yumuşak Ease-Out eğrisine çevirir */
static int apply_ease_out(int progress) {
    if (progress <= 0) return 0;
    if (progress >= 100) return 100;
    
    /* Formula: 1 - (1 - t)^2 */
    int inv = 100 - progress;
    return 100 - ((inv * inv) / 100);
}

static void dock_pin_append(const char *label, const char *ref, const char *icon_png,
                             const asset_t *icon_bmp, bool notify) {
    if (!ref || ref[0] == '\0') return;
    if (dock_pin_exists(ref)) return;
    if (g_dock_pin_count >= GUI_DOCK_MAX_PINNED) {
        if (notify) gui_notify("Dock dolu!");
        return;
    }

    dock_pin_t *p = &g_dock_pins[g_dock_pin_count];
    k_strlcpy(p->label, label ? label : "", sizeof(p->label));
    k_strlcpy(p->ref, ref, sizeof(p->ref));
    if (icon_png && icon_png[0]) {
        k_strlcpy(p->icon_png, icon_png, sizeof(p->icon_png));
        { /* menuden gelen "xxxbig.png" -> dock icin "xxx.png" */
            size_t ilen = k_strlen(p->icon_png);
            if (ilen > 7 && k_streq(p->icon_png + ilen - 7, "big.png")) {
                k_strlcpy(p->icon_png + ilen - 7, ".png", 5);
            }
        }
        /* Menuden gelen "xxxbig.png" ikonunu dock icin "xxx.png"ye cevir */
        size_t ilen = k_strlen(p->icon_png);
        if (ilen > 7 && k_streq(p->icon_png + ilen - 7, "big.png")) {
            p->icon_png[ilen - 7] = '.';
            p->icon_png[ilen - 6] = 'p';
            p->icon_png[ilen - 5] = 'n';
            p->icon_png[ilen - 4] = 'g';
            p->icon_png[ilen - 3] = '\0';
        }
    } else {
        p->icon_png[0] = '\0';
    }
    p->icon_bmp = icon_bmp;
    p->used = true;
    g_dock_pin_count++;

    if (notify) gui_notify("Dock'a eklendi");
}

static void dock_remove_pin_at(int idx) {
    if (idx < 0 || idx >= g_dock_pin_count) return;
    for (int i = idx; i < g_dock_pin_count - 1; i++) {
        g_dock_pins[i] = g_dock_pins[i + 1];
    }
    g_dock_pin_count--;
    gui_notify("Dock'tan kaldırıldı");
}

static void dock_init_defaults(void) {
    g_dock_pin_count = 0;
    dock_pin_append("Terminal", "/Userspace/Apps/kterm.kapp", "terminal.png", NULL, false);
    dock_pin_append("Dosya Yoneticisi", "/Userspace/Apps/filemanager.kapp", "filemng.png", NULL, false);
    dock_pin_append("Notepad", "builtin:notepad", "notepad.png", NULL, false);
    dock_pin_append("Ayarlar", "builtin:settings", "settings.png", NULL, false);
}

static void dock_rebuild(void) {
    int n = 0;

    g_dock_slots[n].is_launcher = true;
    g_dock_slots[n].pin_idx = -1;
    g_dock_slots[n].win_id = -1;
    k_strlcpy(g_dock_slots[n].icon_png, "menu.png", sizeof(g_dock_slots[n].icon_png));
    g_dock_slots[n].icon_bmp = NULL;
    g_dock_slots[n].label[0] = '\0';
    n++;

    for (int i = 0; i < g_dock_pin_count && n < GUI_DOCK_MAX_SLOTS; i++) {
        dock_pin_t *p = &g_dock_pins[i];
        g_dock_slots[n].is_launcher = false;
        g_dock_slots[n].pin_idx = i;
        g_dock_slots[n].win_id = find_window_by_title(p->label, ref_is_kapp(p->ref));
        k_strlcpy(g_dock_slots[n].icon_png, p->icon_png, sizeof(g_dock_slots[n].icon_png));
        g_dock_slots[n].icon_bmp = p->icon_bmp;
        k_strlcpy(g_dock_slots[n].label, p->label, sizeof(g_dock_slots[n].label));
        n++;
    }

    for (int w = 0; w < GUI_MAX_WINDOWS && n < GUI_DOCK_MAX_SLOTS; w++) {
        if (!windows[w].open) continue;
        bool matched = false;
        for (int i = 0; i < g_dock_pin_count; i++) {
            if (k_streq(g_dock_pins[i].label, windows[w].title)) { matched = true; break; }
        }
        if (matched) continue;

        g_dock_slots[n].is_launcher = false;
        g_dock_slots[n].pin_idx = -1;
        g_dock_slots[n].win_id = w;
        g_dock_slots[n].icon_png[0] = '\0';
        g_dock_slots[n].icon_bmp = NULL;
        k_strlcpy(g_dock_slots[n].label, windows[w].title, sizeof(g_dock_slots[n].label));
        n++;
    }

    g_dock_slot_count = n;
}

static void dock_geometry(int *out_x, int *out_y, int *out_w, int *out_h) {
    int screen_w = (int)graphics_width();
    int screen_h = (int)graphics_height();

    int h = GUI_DOCK_BAR_H;

    /* Chrome OS Görev Çubuğu: Tam ekran genişliği ve tabana birleşik */
    *out_w = screen_w;
    *out_h = h;
    *out_x = 0;
    *out_y = (g_taskbar_position == GUI_TASKBAR_BOTTOM)
                 ? (screen_h - h)
                 : 0;
}

static void dock_slot_rect(int dock_x, int dock_y, int index, int *out_x, int *out_y) {
    int screen_w = (int)graphics_width();
    int n = g_dock_slot_count > 0 ? g_dock_slot_count : 1;

    int icons_w = n * GUI_DOCK_ICON_SIZE + (n - 1) * GUI_DOCK_ICON_GAP;
    int start_x = (screen_w - icons_w) / 2;

    *out_x = start_x + index * (GUI_DOCK_ICON_SIZE + GUI_DOCK_ICON_GAP);
    *out_y = dock_y + (GUI_DOCK_BAR_H - GUI_DOCK_ICON_SIZE) / 2 - 2;
}

static bool dock_point_in_bounds(int mx, int my) {
    int dx, dy, dw, dh;
    dock_geometry(&dx, &dy, &dw, &dh);
    return (mx >= dx && mx < dx + dw && my >= dy && my < dy + dh);
}



static int dock_hit_test(int mx, int my) {
    if (!dock_point_in_bounds(mx, my)) return -1;
    int dx, dy, dw, dh;
    dock_geometry(&dx, &dy, &dw, &dh);
    (void)dw; (void)dh;
    for (int i = 0; i < g_dock_slot_count; i++) {
        int sx, sy;
        dock_slot_rect(dx, dy, i, &sx, &sy);
        if (mx >= sx && mx < sx + GUI_DOCK_ICON_SIZE &&
            my >= sy && my < sy + GUI_DOCK_ICON_SIZE) {
            return i;
        }
    }
    return -1;
}

static void dock_activate_slot(int slot_idx) {
    if (slot_idx < 0 || slot_idx >= g_dock_slot_count) return;
    dock_slot_t *slot = &g_dock_slots[slot_idx];

    if (slot->win_id >= 0) {
        dock_focus_window(slot->win_id);
        return;
    }
    if (slot->pin_idx >= 0 && slot->pin_idx < g_dock_pin_count) {
        launch_by_ref(g_dock_pins[slot->pin_idx].ref);
    }
}

static void draw_dock_content(int dx, int dy, int dw, int dh, int hovered, int drag_hide_pin,
                               const char *clock_text, const char *date_text) {
    int n = g_dock_slot_count > 0 ? g_dock_slot_count : 1;
    int pad = 14;
    int icons_w = n * GUI_DOCK_ICON_SIZE + (n - 1) * GUI_DOCK_ICON_GAP;
    int pw = icons_w + pad * 2;
    int ph = 46;
    int px = dx + (dw - pw) / 2;
    int py = dy + 2;

    /* Cam kapsul */
    glass_fill(px, py, pw, ph, 18, graphics_rgb(8, 10, 18), 176);
    graphics_stroke_rounded_rect(px, py, pw, ph, 18, 1, graphics_rgb(82, 90, 114), 255);
    graphics_fill_rect(px + 18, py + 1, pw - 36, 1, graphics_rgb(112, 122, 152));

    for (int i = 0; i < g_dock_slot_count; i++) {
        dock_slot_t *slot = &g_dock_slots[i];

        bool is_drag_src = (slot->pin_idx >= 0 && slot->pin_idx == drag_hide_pin);
        if (is_drag_src) continue;

        int sx, sy;
        dock_slot_rect(dx, dy, i, &sx, &sy);

        bool hover = (i == hovered);
        if (hover) {
            fill_rounded_rect_alpha(sx - 2, sy - 2, GUI_DOCK_ICON_SIZE + 4, GUI_DOCK_ICON_SIZE + 4,
                12, graphics_rgb(255, 255, 255), 34);
        }

        int ix = sx + GUI_DOCK_ICON_OFFSET;
        int iy = sy + GUI_DOCK_ICON_OFFSET - (hover ? 3 : 0);

        if (slot->is_launcher) {
            gui_draw_png(hover ? "menuhover.png" : "menu.png", ix, iy);
            /* baslatici ile uygulamalar arasina ince ayirici */
            graphics_fill_rect(sx + GUI_DOCK_ICON_SIZE + GUI_DOCK_ICON_GAP / 2, py + 12, 1, ph - 24,
                graphics_rgb(78, 86, 108));
        } else if (slot->icon_png[0]) {
            gui_draw_png(slot->icon_png, ix, iy);
        } else if (slot->icon_bmp != NULL) {
            bmp_draw(slot->icon_bmp->data, slot->icon_bmp->size, ix, iy, true);
        } else {
            fill_rounded_rect_alpha(sx, iy - GUI_DOCK_ICON_OFFSET, GUI_DOCK_ICON_SIZE, GUI_DOCK_ICON_SIZE, 10,
                graphics_rgb(52, 60, 84), 255);
            char initial[2];
            initial[0] = slot->label[0] ? slot->label[0] : '?';
            initial[1] = '\0';
            ui_draw_text_bold(initial, sx + GUI_DOCK_ICON_SIZE / 2 - 5, sy + GUI_DOCK_ICON_SIZE / 2 - 9,
                COLOR_ACCENT_GLOW, graphics_rgb(52, 60, 84), 18.0f);
        }

        /* Acik pencere gostergesi: odakli = uzun capsule, digerleri = nokta */
        if (slot->win_id >= 0) {
            bool focused_slot = (window_count > 0 && z_order[window_count - 1] == slot->win_id &&
                                 !g_win_extra[slot->win_id].is_minimized);
            int cx0 = sx + GUI_DOCK_ICON_SIZE / 2;
            int dot_y = py + ph - 6;
            if (focused_slot) {
                fill_rounded_rect_alpha(cx0 - 8, dot_y, 16, 3, 1, COLOR_ACCENT_GLOW, 255);
            } else {
                fill_rounded_rect_alpha(cx0 - 2, dot_y, 4, 4, 2, graphics_rgb(150, 160, 184), 255);
            }
        }
    }

    /* Cam sistem tepsisi: saat + tarih */
    int tw = 98;
    int tx = dx + dw - 14 - tw;
    glass_fill(tx, py, tw, ph, 18, graphics_rgb(8, 10, 18), 176);
    graphics_stroke_rounded_rect(tx, py, tw, ph, 18, 1, graphics_rgb(82, 90, 114), 255);
    graphics_fill_rect(tx + 18, py + 1, tw - 36, 1, graphics_rgb(112, 122, 152));

    int cw = ui_text_w_est(clock_text, 16.0f);
    ui_draw_text_bold(clock_text, tx + (tw - cw) / 2, py + 5, COLOR_TEXT_MAIN, graphics_rgb(30, 34, 46), 16.0f);
    int dwid = ui_text_w_est(date_text, 11.0f);
    ui_draw_text(date_text, tx + (tw - dwid) / 2, py + 26, graphics_rgb(176, 184, 204), graphics_rgb(30, 34, 46), 11.0f);
}

static void draw_dock(int mouse_x, int mouse_y) {
    dock_rebuild();

    int dx, dy, dw, dh;
    dock_geometry(&dx, &dy, &dw, &dh);

    int hovered = dock_hit_test(mouse_x, mouse_y);
    hovered_dock_icon = hovered;

    int drag_hide_pin = -1;
    if (g_drag_source == DRAG_FROM_DOCK && g_drag_active) {
        drag_hide_pin = g_drag_src_index;
    }

    static rtc_time_t last_clock_time = {0};
    static char clock_text[6] = "00:00";
    static char date_text[11] = "01.01.2026";
    rtc_time_t current_time;
    rtc_get_time(&current_time);
    if (current_time.hour != last_clock_time.hour || current_time.minute != last_clock_time.minute ||
        current_time.day != last_clock_time.day) {
        clock_text[0] = (char)('0' + (current_time.hour / 10));
        clock_text[1] = (char)('0' + (current_time.hour % 10));
        clock_text[2] = ':';
        clock_text[3] = (char)('0' + (current_time.minute / 10));
        clock_text[4] = (char)('0' + (current_time.minute % 10));
        clock_text[5] = '\0';

        unsigned y = current_time.year;
        date_text[0] = (char)('0' + (current_time.day / 10) % 10);
        date_text[1] = (char)('0' + (current_time.day % 10));
        date_text[2] = '.';
        date_text[3] = (char)('0' + (current_time.month / 10) % 10);
        date_text[4] = (char)('0' + (current_time.month % 10));
        date_text[5] = '.';
        date_text[6] = (char)('0' + (y / 1000) % 10);
        date_text[7] = (char)('0' + (y / 100) % 10);
        date_text[8] = (char)('0' + (y / 10) % 10);
        date_text[9] = (char)('0' + (y % 10));
        date_text[10] = '\0';
        last_clock_time = current_time;
    }

    draw_dock_content(dx, dy, dw, dh, hovered, drag_hide_pin, clock_text, date_text);
}
static void draw_drag_ghost(void) {
    if (g_drag_source == DRAG_NONE || !g_drag_active) return;

    int gx = g_mouse_x - GUI_DOCK_ICON_SIZE / 2;
    int gy = g_mouse_y - GUI_DOCK_ICON_SIZE / 2;

    if (g_drag_icon_png[0]) {
        gui_draw_png(g_drag_icon_png, gx, gy);
    } else if (g_drag_icon_bmp != NULL) {
        bmp_draw(g_drag_icon_bmp->data, g_drag_icon_bmp->size, gx, gy, true);
    } else {
        fill_rounded_rect_alpha(gx, gy, GUI_DOCK_ICON_SIZE, GUI_DOCK_ICON_SIZE, 10, COLOR_ACCENT_BLUE, 200);
    }
}

/* =========================================================================
 * ALT MENÜ GEOMETRİSİ (Oyunlar / Guc acilir kutulari, grid hucresine gore)
 * ========================================================================= */
static void lp_cell_rect(int panel_x, int panel_y, int index, int *cx, int *cy) {
    int r = index / GUI_LP_COLS;
    int c = index % GUI_LP_COLS;
    *cx = panel_x + GUI_LP_PAD + c * GUI_LP_CELL_W;
    *cy = panel_y + GUI_LP_PAD + GUI_LP_HEADER_H + r * GUI_LP_CELL_H;
}

static void get_power_submenu_geometry(int *out_x, int *out_y, int *out_w, int *out_h) {
    int menu_x, menu_y, menu_h;
    start_menu_geometry(&menu_x, &menu_y, &menu_h, g_start_menu_cache_count);

    int power_idx = g_start_menu_cache_count + 1;
    int cx, cy;
    lp_cell_rect(menu_x, menu_y, power_idx, &cx, &cy);

    *out_w = GUI_POWER_BTN_LEGACY_W;
    *out_h = 76;
    *out_x = cx + GUI_LP_CELL_W + 6;

    int screen_w = (int)graphics_width();
    int screen_h = (int)graphics_height();

    if (*out_x + *out_w > screen_w) *out_x = cx - *out_w - 6;
    if (*out_x < 4) *out_x = 4;

    *out_y = cy;
    if (*out_y + *out_h > screen_h - 4) *out_y = screen_h - *out_h - 4;
    if (*out_y < 4) *out_y = 4;
}

static void get_games_submenu_geometry(int *out_x, int *out_y, int *out_w, int *out_h) {
    int menu_x, menu_y, menu_h;
    start_menu_geometry(&menu_x, &menu_y, &menu_h, g_start_menu_cache_count);

    int games_idx = g_start_menu_cache_count;
    int cx, cy;
    lp_cell_rect(menu_x, menu_y, games_idx, &cx, &cy);

    *out_w = GUI_POWER_BTN_LEGACY_W;
    *out_h = 112;
    *out_x = cx + GUI_LP_CELL_W + 6;

    int screen_w = (int)graphics_width();
    int screen_h = (int)graphics_height();

    if (*out_x + *out_w > screen_w) *out_x = cx - *out_w - 6;
    if (*out_x < 4) *out_x = 4;

    *out_y = cy;
    if (*out_y + *out_h > screen_h - 4) *out_y = screen_h - *out_h - 4;
    if (*out_y < 4) *out_y = 4;
}

void draw_power_submenu(int mouse_x, int mouse_y) {
    if (!g_power_submenu_open) return;

    int sub_x, sub_y, sub_w, sub_h;
    get_power_submenu_geometry(&sub_x, &sub_y, &sub_w, &sub_h);

    fill_rounded_rect_alpha(sub_x, sub_y, sub_w, sub_h, 12, graphics_rgb(22, 25, 34), 248);
    graphics_stroke_rounded_rect(sub_x, sub_y, sub_w, sub_h, 12, 1, graphics_rgb(72, 80, 104), 255);

    int item_h = 32;

    int item0_y = sub_y + 6;
    bool hover0 = (mouse_x >= sub_x && mouse_x < sub_x + sub_w &&
                   mouse_y >= item0_y && mouse_y < item0_y + item_h);

    if (hover0) {
        fill_rounded_rect_alpha(sub_x + 4, item0_y, sub_w - 8, item_h, 6, COLOR_ACCENT_BLUE, 255);
    }
    gui_draw_png("shutdown.png", sub_x + 10, item0_y + 4);
    ui_draw_text("Kapat", sub_x + 42, item0_y + 8, COLOR_TEXT_MAIN, COLOR_WIN_BG, 13.0f);

    int item1_y = item0_y + item_h + 2;
    bool hover1 = (mouse_x >= sub_x && mouse_x < sub_x + sub_w &&
                   mouse_y >= item1_y && mouse_y < item1_y + item_h);

    if (hover1) {
        fill_rounded_rect_alpha(sub_x + 4, item1_y, sub_w - 8, item_h, 6, COLOR_ACCENT_BLUE, 255);
    }
    gui_draw_png("reboot.png", sub_x + 10, item1_y + 4);
    ui_draw_text("Yeniden Başlat", sub_x + 42, item1_y + 8, COLOR_TEXT_MAIN, COLOR_WIN_BG, 13.0f);
}

void draw_games_submenu(int mouse_x, int mouse_y) {
    if (!g_games_submenu_open) return;

    int sub_x, sub_y, sub_w, sub_h;
    get_games_submenu_geometry(&sub_x, &sub_y, &sub_w, &sub_h);

    fill_rounded_rect_alpha(sub_x, sub_y, sub_w, sub_h, 12, graphics_rgb(22, 25, 34), 248);
    graphics_stroke_rounded_rect(sub_x, sub_y, sub_w, sub_h, 12, 1, graphics_rgb(72, 80, 104), 255);

    int item_h = 32;

    int item0_y = sub_y + 6;
    bool hover0 = (mouse_x >= sub_x && mouse_x < sub_x + sub_w &&
                   mouse_y >= item0_y && mouse_y < item0_y + item_h);

    if (hover0) {
        fill_rounded_rect_alpha(sub_x + 4, item0_y, sub_w - 8, item_h, 6, COLOR_ACCENT_BLUE, 255);
    }
    gui_draw_png("snake.png", sub_x + 10, item0_y + 4);
    ui_draw_text("Snake", sub_x + 42, item0_y + 8, COLOR_TEXT_MAIN, COLOR_WIN_BG, 13.0f);

    int item1_y = item0_y + item_h + 2;
    bool hover1 = (mouse_x >= sub_x && mouse_x < sub_x + sub_w &&
                   mouse_y >= item1_y && mouse_y < item1_y + item_h);

    if (hover1) {
        fill_rounded_rect_alpha(sub_x + 4, item1_y, sub_w - 8, item_h, 6, COLOR_ACCENT_BLUE, 255);
    }
    gui_draw_png("tetris.png", sub_x + 10, item1_y + 4);
    ui_draw_text("Tetris", sub_x + 42, item1_y + 8, COLOR_TEXT_MAIN, COLOR_WIN_BG, 13.0f);

    int item2_y = item1_y + item_h + 2;
    bool hover2 = (mouse_x >= sub_x && mouse_x < sub_x + sub_w &&
                   mouse_y >= item2_y && mouse_y < item2_y + item_h);

    if (hover2) {
        fill_rounded_rect_alpha(sub_x + 4, item2_y, sub_w - 8, item_h, 6, COLOR_ACCENT_BLUE, 255);
    }
    gui_draw_png("doom.png", sub_x + 10, item2_y + 4);
    ui_draw_text("Doom", sub_x + 42, item2_y + 8, COLOR_TEXT_MAIN, COLOR_WIN_BG, 13.0f);
}

bool handle_power_submenu_click(int mouse_x, int mouse_y) {
    if (!g_power_submenu_open) return false;

    int sub_x, sub_y, sub_w, sub_h;
    get_power_submenu_geometry(&sub_x, &sub_y, &sub_w, &sub_h);

    if (mouse_x < sub_x || mouse_x >= sub_x + sub_w ||
        mouse_y < sub_y || mouse_y >= sub_y + sub_h) {
        return false;
    }

    int item_h = 32;
    int item0_y = sub_y + 6;
    int item1_y = item0_y + item_h + 2;

    if (mouse_y >= item0_y && mouse_y < item0_y + item_h) {
        g_power_submenu_open = false;
        g_start_menu_open = false;
        acpi_shutdown();
        return true;
    }

    if (mouse_y >= item1_y && mouse_y < item1_y + item_h) {
        g_power_submenu_open = false;
        g_start_menu_open = false;
        acpi_reboot();
        return true;
    }

    return true;
}

bool handle_games_submenu_click(int mouse_x, int mouse_y) {
    if (!g_games_submenu_open) return false;

    int sub_x, sub_y, sub_w, sub_h;
    get_games_submenu_geometry(&sub_x, &sub_y, &sub_w, &sub_h);

    if (mouse_x < sub_x || mouse_x >= sub_x + sub_w ||
        mouse_y < sub_y || mouse_y >= sub_y + sub_h) {
        return false;
    }

    int item_h = 32;
    int item0_y = sub_y + 6;
    int item1_y = item0_y + item_h + 2;
    int item2_y = item1_y + item_h + 2;

    if (mouse_y >= item0_y && mouse_y < item0_y + item_h) {
        g_games_submenu_open = false;
        g_start_menu_open = false;
        snake_open();
        return true;
    }

    if (mouse_y >= item1_y && mouse_y < item1_y + item_h) {
        g_games_submenu_open = false;
        g_start_menu_open = false;
        tetris_open();
        return true;
    }

    if (mouse_y >= item2_y && mouse_y < item2_y + item_h) {
        g_games_submenu_open = false;
        g_start_menu_open = false;
        doom_open();
        return true;
    }

    return true;
}

void gui_set_key_callback(int win_id, gui_key_cb_t cb) {
    if (win_id >= 0 && win_id < GUI_MAX_WINDOWS) {
        g_key_callbacks[win_id] = cb;
    }
}

void gui_set_key_ex_callback(int win_id, gui_key_ex_cb_t cb) {
    if (win_id >= 0 && win_id < GUI_MAX_WINDOWS) {
        g_key_ex_callbacks[win_id] = cb;
    }
}

void gui_set_close_callback(int win_id, gui_close_cb_t cb) {
    if (win_id >= 0 && win_id < GUI_MAX_WINDOWS) {
        g_close_callbacks[win_id] = cb;
    }
}

void gui_window_set_user_data(int win_id, void *data) {
    if (win_id >= 0 && win_id < GUI_MAX_WINDOWS) {
        windows[win_id].user_data = data;
    }
}

static void bring_to_front(int z_idx) {
    if (z_idx == window_count - 1) return;
    int id = z_order[z_idx];
    for (int i = z_idx; i < window_count - 1; i++) {
        z_order[i] = z_order[i + 1];
    }
    z_order[window_count - 1] = id;
}

/* Bir pencereyi tam ekran / eski boyutuna geri alma arasinda gecis yapar.
 * Hem baslik cubugundaki buyut/kucult butonu hem de sag-tik baglam menusu
 * "Ekrani Kapla / Geri Yukle" ogesi bu FONKSIYONU cagirir -- tek yerden
 * yonetilen, tekrarsiz mantik. */
static void toggle_maximize_window(int win_id) {
    if (win_id < 0 || win_id >= GUI_MAX_WINDOWS || !windows[win_id].open) return;
    gui_window_t *win = &windows[win_id];

    if (!g_win_extra[win_id].is_maximized) {
        g_win_extra[win_id].saved_x = win->x;
        g_win_extra[win_id].saved_y = win->y;
        g_win_extra[win_id].saved_w = win->w;
        g_win_extra[win_id].saved_h = win->h;

        int reserved_bottom = (g_taskbar_position == GUI_TASKBAR_BOTTOM)
            ? (GUI_DOCK_BAR_H + GUI_DOCK_MARGIN * 2) : 0;

        win->x = 0;
        win->y = gui_workspace_top();
        win->w = (int)graphics_width();
        win->h = (int)graphics_height() - gui_workspace_top() - reserved_bottom;
        g_win_extra[win_id].is_maximized = true;
    } else {
        win->x = g_win_extra[win_id].saved_x;
        win->y = g_win_extra[win_id].saved_y;
        win->w = g_win_extra[win_id].saved_w;
        win->h = g_win_extra[win_id].saved_h;
        g_win_extra[win_id].is_maximized = false;
    }
}

/* Pencereyi ekranin sol ya da sag yarisina yaslar (Windows "Snap" /
 * macOS "Tile" tarzi). Onceki normal boyutu saved_x/y/w/h'e kaydeder ki
 * pencere tekrar surukelenince eski boyutuna donebilsin. */
static void apply_snap(int win_id, int snap_side) {
    if (win_id < 0 || win_id >= GUI_MAX_WINDOWS || !windows[win_id].open) return;
    gui_window_t *win = &windows[win_id];

    if (!g_win_extra[win_id].is_snapped && !g_win_extra[win_id].is_maximized) {
        g_win_extra[win_id].saved_x = win->x;
        g_win_extra[win_id].saved_y = win->y;
        g_win_extra[win_id].saved_w = win->w;
        g_win_extra[win_id].saved_h = win->h;
    }

    int screen_w = (int)graphics_width();
    int screen_h = (int)graphics_height();
    int top = gui_workspace_top();
    int reserved_bottom = (g_taskbar_position == GUI_TASKBAR_BOTTOM)
        ? (GUI_DOCK_BAR_H + GUI_DOCK_MARGIN * 2) : 0;
    int usable_h = screen_h - top - reserved_bottom;
    int half_w = screen_w / 2;

    win->y = top;
    win->h = usable_h;
    win->w = half_w;
    win->x = (snap_side == GUI_SNAP_LEFT) ? 0 : (screen_w - half_w);

    g_win_extra[win_id].is_maximized = false;
    g_win_extra[win_id].is_snapped = true;
}

/* Snap ya da maximize durumundaki bir pencere tekrar surukelenmeye
 * baslandiginda, once eski (normal) boyutuna dondurur -- standart masaustu
 * isletim sistemi davranisi ("surukleyerek geri al"). Imlecin pencere
 * icindeki oransal x konumunu korumaya calisir ki surukleme dogal hissettirsin. */
static void unsnap_for_drag(int win_id, int mouse_x, int mouse_y) {
    if (win_id < 0 || win_id >= GUI_MAX_WINDOWS) return;
    if (!g_win_extra[win_id].is_snapped && !g_win_extra[win_id].is_maximized) return;

    gui_window_t *win = &windows[win_id];
    int old_w = win->w;
    int rel_frac_num = mouse_x - win->x; /* imlecin eski genislik icindeki konumu */
    if (rel_frac_num < 0) rel_frac_num = 0;
    if (rel_frac_num > old_w) rel_frac_num = old_w;

    win->x = g_win_extra[win_id].saved_x;
    win->y = g_win_extra[win_id].saved_y;
    win->w = g_win_extra[win_id].saved_w;
    win->h = g_win_extra[win_id].saved_h;

    g_win_extra[win_id].is_maximized = false;
    g_win_extra[win_id].is_snapped = false;

    /* Imlec, yeni (normal) genislikte de ayni oransal konumda kalsin. */
    int new_rel_x = (old_w > 0) ? (rel_frac_num * win->w) / old_w : win->w / 2;
    win->drag_off_x = new_rel_x;
    win->drag_off_y = mouse_y - win->y;
}

void close_window(int idx) {
    if (idx < 0 || idx >= GUI_MAX_WINDOWS || !windows[idx].open) return;
    
    if (g_close_callbacks[idx] != NULL) {
        g_close_callbacks[idx](idx);
        g_close_callbacks[idx] = NULL;
    }
    g_key_callbacks[idx] = NULL;
    g_key_ex_callbacks[idx] = NULL;
    g_mouse_callbacks[idx] = NULL;
    g_mouse_move_callbacks[idx] = NULL;
    g_wheel_callbacks[idx] = NULL;

    g_win_extra[idx].is_minimized = false;
    g_win_extra[idx].is_maximized = false;
    g_win_extra[idx].is_snapped = false;

    windows[idx].resizing = false;
    windows[idx].resize_edge = GUI_RESIZE_NONE;

    g_win_chrome[idx].init = false;
    g_win_chrome[idx].chrome_dirty = true;

    opa_window_on_closed(idx);
    windows[idx].open = false;

    int found = -1;
    for (int i = 0; i < window_count; i++) {
        if (z_order[i] == idx) { found = i; break; }
    }
    if (found >= 0) {
        for (int i = found; i < window_count - 1; i++) {
            z_order[i] = z_order[i + 1];
        }
        window_count--;
    }
}

void opt_log(const char *msg) {
    kserial_write("[OPT_LOG] ");
    kserial_write(msg);
    kserial_write("\n");
}

void opt_log_val(const char *msg, uint32_t val) {
    kserial_write("[OPT_LOG] ");
    kserial_write(msg);
    kserial_write(" = ");
    kserial_write_dec(val);
    kserial_write("\n");
}

int gui_top_window_id(void) {
    return (window_count > 0) ? z_order[window_count - 1] : -1;
}

void gui_dispatch_key_ex(char ch, uint8_t scancode, int pressed, uint8_t mods) {
    if (window_count <= 0) return;

    int active_win_id = z_order[window_count - 1];
    if (active_win_id < 0 || active_win_id >= GUI_MAX_WINDOWS) return;
    if (!windows[active_win_id].open) return;

    /* Genisletilmis kanca varsa onu kullan (kwin.c). Yoksa eski kanca
     * yalnizca basilma + karakter olaylari icin cagrilir. */
    if (g_key_ex_callbacks[active_win_id] != NULL) {
        g_key_ex_callbacks[active_win_id](active_win_id, ch, scancode, pressed, mods);
    } else if (pressed && ch != '\0' && g_key_callbacks[active_win_id] != NULL) {
        g_key_callbacks[active_win_id](active_win_id, ch, scancode);
    }
}

void gui_dispatch_key(char ch, uint8_t scancode) {
    gui_dispatch_key_ex(ch, scancode, 1, 0);
}

static void set_title(gui_window_t *win, const char *text) {
    int i = 0;
    while (text[i] != '\0' && i < (int)sizeof(win->title) - 1) {
        win->title[i] = text[i];
        i++;
    }
    win->title[i] = '\0';
}

/* Pencere ID'sine gore acik bir pencerenin baslik cubugunu sonradan
 * degistirir (ornegin tarayicinin <title> etiketini gostermesi icin). */
void gui_window_set_title(int win_id, const char *title) {
    if (win_id < 0 || win_id >= GUI_MAX_WINDOWS) return;
    if (!windows[win_id].open) return;
    if (!title || title[0] == '\0') return;
    set_title(&windows[win_id], title);
    g_win_chrome[win_id].chrome_dirty = true;
}

int gui_window_content_size(int win_id, int *out_w, int *out_h) {
    if (win_id < 0 || win_id >= GUI_MAX_WINDOWS) return -1;
    if (!windows[win_id].open) return -1;

    int w = windows[win_id].w;
    int h = windows[win_id].h;
    int titlebar_h = GUI_TITLEBAR_HEIGHT;
    if (titlebar_h > h - 2) titlebar_h = h - 2;

    int cw = w - 2;
    int ch = h - titlebar_h - 2;
    if (cw < 0) cw = 0;
    if (ch < 0) ch = 0;
    if (out_w) *out_w = cw;
    if (out_h) *out_h = ch;
    return 0;
}

typedef struct {
    const uint8_t *data;
    size_t size;
    size_t offset;
} png_memory_reader_t;

static void user_png_read_mem_fn(png_structp png_ptr, png_bytep out_bytes, png_size_t byte_count_to_read) {
    png_memory_reader_t *reader = (png_memory_reader_t *)png_get_io_ptr(png_ptr);
    if (!reader) return;

    if (reader->offset + byte_count_to_read > reader->size) {
        byte_count_to_read = reader->size - reader->offset;
    }

    if (byte_count_to_read > 0) {
        k_memcpy(out_bytes, reader->data + reader->offset, byte_count_to_read);
        reader->offset += byte_count_to_read;
    }
}

/* =========================================================================
 * FAST DIRECT BLITTING WITH ALPHA BLENDING
 * ========================================================================= */
static void gui_blit_rgba_fast(const uint32_t *src, uint32_t width, uint32_t height, int dest_x, int dest_y) {
    uint32_t *backbuffer = graphics_get_backbuffer();
    if (!backbuffer) return;

    int screen_w = (int)graphics_width();
    int screen_h = (int)graphics_height();

    int start_x = (dest_x < 0) ? -dest_x : 0;
    int start_y = (dest_y < 0) ? -dest_y : 0;
    int end_x   = (dest_x + (int)width > screen_w)  ? (screen_w - dest_x)  : (int)width;
    int end_y   = (dest_y + (int)height > screen_h) ? (screen_h - dest_y) : (int)height;

    if (start_x >= end_x || start_y >= end_y) return;

    for (int y = start_y; y < end_y; y++) {
        int py = dest_y + y;
        if (py < 0 || py >= screen_h) continue;
        uint32_t *dst_row = &backbuffer[py * screen_w + dest_x];
        const uint32_t *src_row = &src[y * width];

        for (int x = start_x; x < end_x; x++) {
            uint32_t color = src_row[x];
            uint8_t a = (uint8_t)(color >> 24);
            if (a == 0) continue;

            if (a == 255) {
                dst_row[x] = color;
            } else {
                uint32_t bg = dst_row[x];
                uint32_t rb = (((color & 0x00FF00FF) * a) + ((bg & 0x00FF00FF) * (255 - a))) >> 8;
                uint32_t g  = (((color & 0x0000FF00) * a) + ((bg & 0x0000FF00) * (255 - a))) >> 8;
                dst_row[x] = (color & 0xFF000000) | (rb & 0x00FF00FF) | (g & 0x0000FF00);
            }
        }
    }
}

int gui_draw_png(const char *asset_name, int dest_x, int dest_y) {
    if (!asset_name) return -1;

    for (int i = 0; i < g_png_cache_count; i++) {
        if (g_png_cache[i].valid && k_streq(g_png_cache[i].asset_name, asset_name)) {
            gui_blit_rgba_fast(g_png_cache[i].pixels, g_png_cache[i].width, g_png_cache[i].height, dest_x, dest_y);
            return 0;
        }
    }

    const asset_t *asset = asset_find(asset_name);
    if (!asset || !asset->data || asset->size == 0) {
        return -1;
    }

    png_memory_reader_t reader;
    reader.data = (const uint8_t *)asset->data;
    reader.size = asset->size;
    reader.offset = 0;

    png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png_ptr) return -2;

    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_read_struct(&png_ptr, NULL, NULL);
        return -3;
    }

    if (setjmp(png_jmpbuf(png_ptr))) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return -4;
    }

    png_set_read_fn(png_ptr, (void *)&reader, user_png_read_mem_fn);
    png_read_info(png_ptr, info_ptr);

    uint32_t width      = png_get_image_width(png_ptr, info_ptr);
    uint32_t height     = png_get_image_height(png_ptr, info_ptr);
    png_byte color_type = png_get_color_type(png_ptr, info_ptr);
    png_byte bit_depth  = png_get_bit_depth(png_ptr, info_ptr);

    if (bit_depth == 16) png_set_strip_16(png_ptr);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png_ptr);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png_ptr);
    if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png_ptr);
    if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_add_alpha(png_ptr, 0xFF, PNG_FILLER_AFTER);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png_ptr);
    }

    png_read_update_info(png_ptr, info_ptr);

    size_t row_bytes = png_get_rowbytes(png_ptr, info_ptr);
    uint32_t *decoded_pixels = (uint32_t *)kmalloc(width * height * sizeof(uint32_t));
    png_bytep row_tmp = (png_bytep)kmalloc(row_bytes);

    if (!decoded_pixels || !row_tmp) {
        if (decoded_pixels) kfree(decoded_pixels);
        if (row_tmp) kfree(row_tmp);
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return -5;
    }

    for (uint32_t y = 0; y < height; y++) {
        png_read_row(png_ptr, row_tmp, NULL);
        for (uint32_t x = 0; x < width; x++) {
            png_bytep px = &(row_tmp[x * 4]);
            uint8_t r = px[0], g = px[1], b = px[2], a = px[3];
            decoded_pixels[y * width + x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }

    kfree(row_tmp);
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

    if (g_png_cache_count < PNG_CACHE_MAX_ENTRIES) {
        k_strlcpy(g_png_cache[g_png_cache_count].asset_name, asset_name, sizeof(g_png_cache[0].asset_name));
        g_png_cache[g_png_cache_count].pixels = decoded_pixels;
        g_png_cache[g_png_cache_count].width = width;
        g_png_cache[g_png_cache_count].height = height;
        g_png_cache[g_png_cache_count].valid = true;
        g_png_cache_count++;
        
        gui_blit_rgba_fast(decoded_pixels, width, height, dest_x, dest_y);
    } else {
        gui_blit_rgba_fast(decoded_pixels, width, height, dest_x, dest_y);
        kfree(decoded_pixels);
    }

    return 0;
}

/* =========================================================================
 * JPEG DECODE (libjpeg-turbo, SIMD kapali - native gcc + -msse/-msse2 ile
 * derlendi, ayni PNG onbellek dizisini (g_png_cache) paylasir cunku ikisi
 * de RGBA32 piksel formatinda cikti uretir).
 * ========================================================================= */
typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf setjmp_buffer;
} kayaos_jpeg_error_mgr_t;

static void kayaos_jpeg_error_exit(j_common_ptr cinfo) {
    kayaos_jpeg_error_mgr_t *err = (kayaos_jpeg_error_mgr_t *)cinfo->err;
    longjmp(err->setjmp_buffer, 1);
}

int gui_draw_jpg(const char *asset_name, int dest_x, int dest_y) {
    if (!asset_name) return -1;

    for (int i = 0; i < g_png_cache_count; i++) {
        if (g_png_cache[i].valid && k_streq(g_png_cache[i].asset_name, asset_name)) {
            gui_blit_rgba_fast(g_png_cache[i].pixels, g_png_cache[i].width, g_png_cache[i].height, dest_x, dest_y);
            return 0;
        }
    }

    const asset_t *asset = asset_find(asset_name);
    if (!asset || !asset->data || asset->size == 0) {
        return -1;
    }

    struct jpeg_decompress_struct cinfo;
    kayaos_jpeg_error_mgr_t jerr;

    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = kayaos_jpeg_error_exit;

    if (setjmp(jerr.setjmp_buffer)) {
        jpeg_destroy_decompress(&cinfo);
        return -2;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, (const unsigned char *)asset->data, (unsigned long)asset->size);

    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return -3;
    }

    /* Gri tonlama dahil her zaman RGB'ye zorla, blit fonksiyonu RGBA bekliyor */
    cinfo.out_color_space = JCS_RGB;

    jpeg_start_decompress(&cinfo);

    uint32_t width  = cinfo.output_width;
    uint32_t height = cinfo.output_height;
    int channels    = cinfo.output_components;

    uint32_t *decoded_pixels = (uint32_t *)kmalloc((size_t)width * height * sizeof(uint32_t));
    JSAMPROW row_buf = (JSAMPROW)kmalloc((size_t)width * (size_t)channels);

    if (!decoded_pixels || !row_buf) {
        if (decoded_pixels) kfree(decoded_pixels);
        if (row_buf) kfree(row_buf);
        jpeg_destroy_decompress(&cinfo);
        return -4;
    }

    uint32_t y = 0;
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW rows[1] = { row_buf };
        jpeg_read_scanlines(&cinfo, rows, 1);

        for (uint32_t x = 0; x < width; x++) {
            uint8_t r = row_buf[x * channels + 0];
            uint8_t g = row_buf[x * channels + 1];
            uint8_t b = row_buf[x * channels + 2];
            decoded_pixels[y * width + x] = (0xFFu << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
        y++;
    }

    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    kfree(row_buf);

    if (g_png_cache_count < PNG_CACHE_MAX_ENTRIES) {
        k_strlcpy(g_png_cache[g_png_cache_count].asset_name, asset_name, sizeof(g_png_cache[0].asset_name));
        g_png_cache[g_png_cache_count].pixels = decoded_pixels;
        g_png_cache[g_png_cache_count].width = width;
        g_png_cache[g_png_cache_count].height = height;
        g_png_cache[g_png_cache_count].valid = true;
        g_png_cache_count++;

        gui_blit_rgba_fast(decoded_pixels, width, height, dest_x, dest_y);
    } else {
        gui_blit_rgba_fast(decoded_pixels, width, height, dest_x, dest_y);
        kfree(decoded_pixels);
    }

    return 0;
}

/* Uzantiya gore otomatik yonlendirme: .jpg/.jpeg -> gui_draw_jpg,
 * digerleri (.png varsayilan) -> gui_draw_png. kbrowser.c gibi genel
 * amacli tuketicilerin tek fonksiyon cagirmasi icin. */
int gui_draw_image(const char *asset_name, int dest_x, int dest_y) {
    if (!asset_name) return -1;
    size_t len = k_strlen(asset_name);

    if (len > 4 && (k_streq(asset_name + len - 4, ".jpg"))) {
        return gui_draw_jpg(asset_name, dest_x, dest_y);
    }
    if (len > 5 && (k_streq(asset_name + len - 5, ".jpeg"))) {
        return gui_draw_jpg(asset_name, dest_x, dest_y);
    }
    return gui_draw_png(asset_name, dest_x, dest_y);
}

static void draw_debug_font_status(void) {
    if (!graphics_available()) return;

    graphics_fill_rect(10, 40, 20, 20,
        g_debug_font_found ? graphics_rgb(0, 255, 0) : graphics_rgb(255, 0, 0));
    graphics_fill_rect(35, 40, 20, 20,
        (g_ui_font >= 0) ? graphics_rgb(0, 255, 0) : graphics_rgb(255, 0, 0));

    if (g_debug_font_found) {
        int size_bar = (int)(g_debug_font_size / 4096);
        if (size_bar > 200) size_bar = 200;
        if (size_bar < 1) size_bar = 1;
        graphics_fill_rect(10, 65, size_bar, 6, COLOR_ACCENT_BLUE);
    }
}

void ui_draw_text(const char *text, int x, int y,
                  uint32_t foreground, uint32_t background,
                  float font_size) {
    if (g_ui_font >= 0) {
        kayaos_ft_draw_text(g_ui_font, text, x, y, foreground, background, font_size);
        return;
    }

    int scale = (int)(font_size / 8.0f + 0.5f);
    if (scale < 1) scale = 1;
    graphics_draw_text(x, y, text, foreground, background, scale);
}

void ui_draw_text_italic(const char *text, int x, int y,
                          uint32_t foreground, uint32_t background,
                          float font_size) {
    if (g_ui_font_italic >= 0) {
        kayaos_ft_draw_text(g_ui_font_italic, text, x, y, foreground, background, font_size);
        return;
    }
    ui_draw_text(text, x, y, foreground, background, font_size);
}

void ui_draw_text_bold(const char *text, int x, int y,
                        uint32_t foreground, uint32_t background,
                        float font_size) {
    if (g_ui_font_bold >= 0) {
        kayaos_ft_draw_text(g_ui_font_bold, text, x, y, foreground, background, font_size);
        return;
    }
    ui_draw_text(text, x, y, foreground, background, font_size);
}

int ui_text_width(const char *text, float font_size) {
    if (text == NULL || font_size <= 0.0f) return 0;
    if (g_ui_font >= 0) {
        return kayaos_ft_text_width(g_ui_font, text, font_size);
    }
    int scale = (int)(font_size / 8.0f + 0.5f);
    if (scale < 1) scale = 1;
    int n = 0;
    while (text[n] != '\0') n++;
    return n * 8 * scale;
}

static int scan_desktop_apps(start_menu_item_t *out, int max_items) {
    int count = 0;

    if (count < max_items) {
        k_strlcpy(out[count].display_name, "Terminal", sizeof(out[count].display_name));
        k_strlcpy(out[count].full_path, "builtin:terminal", sizeof(out[count].full_path));
        out[count].icon = asset_find("terminal.png");
        count++;
    }

    if (count < max_items) {
        k_strlcpy(out[count].display_name, "Tarayıcı", sizeof(out[count].display_name));
        k_strlcpy(out[count].full_path, "builtin:browser", sizeof(out[count].full_path));
        out[count].icon = asset_find("browser.png");
        count++;
    }

    if (count < max_items) {
        k_strlcpy(out[count].display_name, "Görev Yöneticisi", sizeof(out[count].display_name));
        k_strlcpy(out[count].full_path, "builtin:taskmanager", sizeof(out[count].full_path));
        out[count].icon = asset_find("taskmanager.png");
        count++;
    }

    if (count < max_items) {
        k_strlcpy(out[count].display_name, "Dosya Yöneticisi", sizeof(out[count].display_name));
        k_strlcpy(out[count].full_path, "builtin:filemanager", sizeof(out[count].full_path));
        out[count].icon = asset_find("filemng.png");
        count++;
    }

    if (count < max_items) {
        k_strlcpy(out[count].display_name, "Notepad", sizeof(out[count].display_name));
        k_strlcpy(out[count].full_path, "builtin:notepad", sizeof(out[count].full_path));
        out[count].icon = asset_find("notepad.png");
        count++;
    }

    if (count < max_items) {
        k_strlcpy(out[count].display_name, "Ayarlar", sizeof(out[count].display_name));
        k_strlcpy(out[count].full_path, "builtin:settings", sizeof(out[count].full_path));
        
        const asset_t *icon = asset_find("settings.png");
        if (!icon) {
            icon = asset_find("test.bmp");
        }
        out[count].icon = icon;
        count++;
    }
	
	 if (count < max_items) {
        k_strlcpy(out[count].display_name, "Sistem Bilgisi", sizeof(out[count].display_name));
        k_strlcpy(out[count].full_path, "builtin:sysinfo", sizeof(out[count].full_path));
        out[count].icon = asset_find("sysinfo.png");
        count++;
    }

    vfs_dir_entry_t entries[GUI_START_MENU_MAX_ITEMS];
    int entry_count = vfs_list("/desktop", entries, GUI_START_MENU_MAX_ITEMS);

    if (entry_count > 0) {
        for (int i = 0; i < entry_count && count < max_items; i++) {
            if (entries[i].type == VFS_NODE_FILE) {
                size_t len = k_strlen(entries[i].name);
                if (len > 4 && k_streq(entries[i].name + len - 4, ".opa")) {
                    start_menu_item_t *item = &out[count];

                    size_t base_len = len - 4;
                    if (base_len >= sizeof(item->display_name)) {
                        base_len = sizeof(item->display_name) - 1;
                    }
                    k_memcpy(item->display_name, entries[i].name, base_len);
                    item->display_name[base_len] = '\0';

                    item->full_path[0] = '\0';
                    k_strlcpy(item->full_path, "/desktop/", sizeof(item->full_path));
                    size_t prefix_len = k_strlen(item->full_path);
                    k_strlcpy(item->full_path + prefix_len, entries[i].name,
                              sizeof(item->full_path) - prefix_len);

                    count++;
                }
            }
        }
    }

    return count;
}

/* Başlat Menüsü (Launchpad) Ekran Geometrisi - ortada yuzen panel */
void start_menu_geometry(int *out_x, int *out_y, int *out_h, int item_count) {
    int total = item_count + 2; /* +Oyunlar +Guc */
    int rows = (total + GUI_LP_COLS - 1) / GUI_LP_COLS;
    if (rows < 1) rows = 1;

    int panel_w = GUI_LP_PANEL_W;
    int panel_h = rows * GUI_LP_CELL_H + GUI_LP_PAD * 2 + GUI_LP_HEADER_H;

    int screen_w = (int)graphics_width();
    int screen_h = (int)graphics_height();

    *out_x = (screen_w - panel_w) / 2;
    *out_y = (screen_h - panel_h) / 2;
    *out_h = panel_h;
}

static void get_startmenu_icon_ref(int idx, char *out_png, size_t out_png_sz, const asset_t **out_bmp) {
    out_png[0] = '\0';
    *out_bmp = NULL;
    if (idx < 0 || idx >= g_start_menu_cache_count) return;

    const char *fp = g_start_menu_cache[idx].full_path;
    if (k_streq(fp, "builtin:terminal"))      { k_strlcpy(out_png, "terminalbig.png", out_png_sz); return; }
    if (k_streq(fp, "builtin:filemanager"))   { k_strlcpy(out_png, "filemngbig.png", out_png_sz); return; }
    if (k_streq(fp, "builtin:notepad"))       { k_strlcpy(out_png, "notepadbig.png", out_png_sz); return; }
    if (k_streq(fp, "builtin:settings"))      { k_strlcpy(out_png, "settingsbig.png", out_png_sz); return; }
    if (k_streq(fp, "builtin:taskmanager"))   { k_strlcpy(out_png, "taskmanagerbig.png", out_png_sz); return; }
	if (k_streq(fp, "builtin:sysinfo"))   { k_strlcpy(out_png, "sysinfobig.png", out_png_sz); return; }
	if (k_streq(fp, "builtin:browser"))   { k_strlcpy(out_png, "browserbig.png", out_png_sz); return; }

    *out_bmp = g_start_menu_cache[idx].icon;
}

static int launchpad_hit_test(int mouse_x, int mouse_y) {
    if (!g_start_menu_open) return -1;

    int count = g_start_menu_cache_count;
    int menu_x, menu_y, menu_h;
    start_menu_geometry(&menu_x, &menu_y, &menu_h, count);

    if (mouse_x < menu_x || mouse_x >= menu_x + GUI_LP_PANEL_W ||
        mouse_y < menu_y || mouse_y >= menu_y + menu_h) {
        return -1;
    }

    int total = count + 2;
    for (int i = 0; i < total; i++) {
        int cx, cy;
        lp_cell_rect(menu_x, menu_y, i, &cx, &cy);
        if (mouse_x >= cx && mouse_x < cx + GUI_LP_CELL_W &&
            mouse_y >= cy && mouse_y < cy + GUI_LP_CELL_H) {
            return i;
        }
    }
    return -1;
}

/* =========================================================================
 * LAUNCHPAD (BAŞLAT MENÜSÜ) IZGARA ÇİZİMİ
 * ========================================================================= */
static void render_start_menu_content(int menu_x, int menu_y, int menu_h, int count, int mouse_x, int mouse_y) {
    /* Buzlu cam panel */
    glass_fill(menu_x, menu_y, GUI_LP_PANEL_W, menu_h, 26, graphics_rgb(8, 10, 18), 204);
    graphics_stroke_rounded_rect(menu_x, menu_y, GUI_LP_PANEL_W, menu_h, 26, 1, graphics_rgb(86, 94, 118), 255);
    graphics_fill_rect(menu_x + 26, menu_y + 1, GUI_LP_PANEL_W - 52, 1, graphics_rgb(112, 122, 152));

    uint32_t head_bg = graphics_rgb(26, 30, 42);
    ui_draw_text_bold("Uygulamalar", menu_x + GUI_LP_PAD + 4, menu_y + 18, COLOR_TEXT_MAIN, head_bg, 15.0f);
    graphics_fill_rect(menu_x + GUI_LP_PAD, menu_y + GUI_LP_PAD + GUI_LP_HEADER_H - 8,
                       GUI_LP_PANEL_W - GUI_LP_PAD * 2, 1, graphics_rgb(70, 78, 100));

    int games_idx = count;
    int power_idx = count + 1;
    int total = count + 2;

    for (int i = 0; i < total; i++) {
        bool is_drag_src = (g_drag_source == DRAG_FROM_STARTMENU && g_drag_active && g_drag_src_index == i);
        if (is_drag_src) continue;

        int cx, cy;
        lp_cell_rect(menu_x, menu_y, i, &cx, &cy);

        bool hover = (mouse_x >= cx && mouse_x < cx + GUI_LP_CELL_W &&
                      mouse_y >= cy && mouse_y < cy + GUI_LP_CELL_H);

        int icon_x = cx + (GUI_LP_CELL_W - GUI_LP_ICON_SIZE) / 2;
        int icon_y = cy + 8;

        /* ikon karosu */
        int tile = GUI_LP_ICON_SIZE + 14;
        fill_rounded_rect_alpha(icon_x - 7, icon_y - 7, tile, tile, 18,
            graphics_rgb(255, 255, 255), hover ? 42 : 16);
        if (hover) {
            graphics_stroke_rounded_rect(icon_x - 7, icon_y - 7, tile, tile, 18, 1, graphics_rgb(128, 140, 172), 255);
        }

        const char *label;

       if (i == games_idx) {
            fill_rounded_rect_alpha(icon_x, icon_y, GUI_LP_ICON_SIZE, GUI_LP_ICON_SIZE, 14,
                g_games_submenu_open ? COLOR_ACCENT_BLUE : graphics_rgb(45, 45, 45), 255);
            gui_draw_png("game.png", icon_x, icon_y);
            label = "Oyunlar";
        } else if (i == power_idx) {
            fill_rounded_rect_alpha(icon_x, icon_y, GUI_LP_ICON_SIZE, GUI_LP_ICON_SIZE, 14,
                g_power_submenu_open ? COLOR_ACCENT_RED : graphics_rgb(45, 45, 45), 255);
            gui_draw_png("shutdownbig.png", icon_x, icon_y);
            label = "Güç";
        } else {
            char icon_png[32];
            const asset_t *icon_bmp;
            get_startmenu_icon_ref(i, icon_png, sizeof(icon_png), &icon_bmp);
            label = g_start_menu_cache[i].display_name;

            if (icon_png[0] && asset_find(icon_png)) {
                gui_draw_png(icon_png, icon_x, icon_y);
            } else if (icon_bmp != NULL) {
                bmp_draw(icon_bmp->data, icon_bmp->size, icon_x, icon_y, true);
            } else {
                /* ikonu olmayan uygulamalar icin harf rozeti (bos kare yerine) */
                uint32_t bc = graphics_rgb(56, 66, 98);
                fill_rounded_rect_alpha(icon_x, icon_y, GUI_LP_ICON_SIZE, GUI_LP_ICON_SIZE, 14, bc, 255);
                char ini[3] = { label[0] ? label[0] : '?', 0, 0 };
                if (((unsigned char)label[0] & 0xE0) == 0xC0 && label[1]) ini[1] = label[1];
                ui_draw_text_bold(ini, icon_x + GUI_LP_ICON_SIZE / 2 - 8, icon_y + 10,
                    COLOR_ACCENT_GLOW, bc, 24.0f);
            }
        }

        int text_w = ui_text_w_est(label, 11.5f);
        int text_x = cx + (GUI_LP_CELL_W - text_w) / 2;
        if (text_x < cx + 2) text_x = cx + 2;
        int text_y = icon_y + GUI_LP_ICON_SIZE + 10;

        ui_draw_text(label, text_x, text_y,
            hover ? COLOR_TEXT_MAIN : graphics_rgb(190, 197, 212), graphics_rgb(24, 28, 40), 11.5f);
    }
}

/* =========================================================================
 * BASLAT MENUSU ANIMASYONU
 * g_sm_v: gorunurluk 0..1000. Menu aciksa artar (170 ms), kapaliysa azalir (120 ms).
 * Cizim: onbellekteki panel goruntusu, alt-orta capaya gore 0.94 -> 1.0 olceklenip
 * asagidan yukari kayarak ve solukluktan belirerek canli sahnenin ustune karistirilir.
 * ========================================================================= */
#define SM_ANIM_OPEN_MS   170
#define SM_ANIM_CLOSE_MS  120

static int g_sm_v = 0;
static uint32_t g_sm_last_ms = 0;
static uint32_t *g_sm_behind = NULL;   /* onbellegi tazelerken arka plani saklamak icin */
static int g_sm_behind_w = 0, g_sm_behind_h = 0;

static int sm_ease_out(int v) {        /* 1 - (1-t)^3 */
    int inv = 1000 - v;
    return 1000 - ((inv * inv) / 1000) * inv / 1000;
}

static void sm_update_visibility(void) {
    uint32_t now = kclock_ms();
    int dt = (int)(now - g_sm_last_ms);
    g_sm_last_ms = now;
    if (dt < 0 || dt > 50) dt = 16;   /* ilk kare / uzun bosluk */
    if (g_start_menu_open) {
        g_sm_v += dt * 1000 / SM_ANIM_OPEN_MS;
        if (g_sm_v > 1000) g_sm_v = 1000;
    } else if (g_sm_v > 0) {
        g_sm_v -= dt * 1000 / SM_ANIM_CLOSE_MS;
        if (g_sm_v < 0) g_sm_v = 0;
    }
}

static void sm_grab(uint32_t *dst, int x, int y, int w, int h) {
    uint32_t *bb = graphics_get_backbuffer();
    int sw = (int)graphics_width(), sh = (int)graphics_height();
    if (!bb) return;
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < 0 || py >= sh) continue;
        k_memcpy(&dst[j * w], &bb[py * sw + x], (size_t)w * sizeof(uint32_t));
    }
}

static void sm_put(const uint32_t *src, int x, int y, int w, int h) {
    uint32_t *bb = graphics_get_backbuffer();
    int sw = (int)graphics_width(), sh = (int)graphics_height();
    if (!bb) return;
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < 0 || py >= sh) continue;
        k_memcpy(&bb[py * sw + x], &src[j * w], (size_t)w * sizeof(uint32_t));
    }
}

/* src (W x H) panel goruntusunu animasyon durumu v'ye gore backbuffer'a karistirir. */
static void sm_blit_anim(const uint32_t *src, int W, int H, int px, int py, int v) {
    uint32_t *bb = graphics_get_backbuffer();
    if (!bb || !src) return;
    int sw = (int)graphics_width(), sh = (int)graphics_height();

    int e = sm_ease_out(v);                 /* 0..1000 */
    int s256 = 240 + (16 * e) / 1000;       /* 0.9375 .. 1.0 */
    int alpha = (255 * e) / 1000;
    int slide = (26 * (1000 - e)) / 1000;   /* asagidan yukari kayma */
    int dw = (W * s256) >> 8, dh = (H * s256) >> 8;
    if (dw < 1 || dh < 1 || alpha <= 0) return;

    int dx0 = px + (W - dw) / 2;
    int dy0 = py + (H - dh) + slide;        /* alt-orta capaya gore olcekle */
    uint32_t xstep = ((uint32_t)W << 16) / (uint32_t)dw;
    uint32_t ystep = ((uint32_t)H << 16) / (uint32_t)dh;
    uint32_t t = (uint32_t)alpha + ((uint32_t)alpha >> 7);   /* 0..256 */

    for (int y = 0; y < dh; y++) {
        int ty = dy0 + y;
        if (ty < 0 || ty >= sh) continue;
        const uint32_t *srow = &src[(int)(((uint32_t)y * ystep) >> 16) * W];
        uint32_t *drow = &bb[ty * sw];
        uint32_t sx = 0;
        for (int x = 0; x < dw; x++, sx += xstep) {
            int tx = dx0 + x;
            if (tx < 0 || tx >= sw) continue;
            drow[tx] = glass_lerp(drow[tx], srow[sx >> 16], t);
        }
    }
    graphics_mark_dirty_rect(dx0, dy0, dw, dh);
}

static void draw_start_menu(int mouse_x, int mouse_y) {
    sm_update_visibility();

    if (!g_start_menu_open) {
        g_power_submenu_open = false;
        g_games_submenu_open = false;

        /* kapanma animasyonu: son cizilen paneli sonerek goster */
        if (g_sm_v > 0 && g_start_menu_buffer != NULL && g_start_menu_buf_w == GUI_LP_PANEL_W) {
            int mx, my, mh;
            start_menu_geometry(&mx, &my, &mh, g_start_menu_cache_count);
            if (mh == g_start_menu_buf_h) {
                sm_blit_anim(g_start_menu_buffer, GUI_LP_PANEL_W, mh, mx, my, g_sm_v);
            }
        }
        return;
    }

    int count = g_start_menu_cache_count;
    int menu_x, menu_y, menu_h;
    start_menu_geometry(&menu_x, &menu_y, &menu_h, count);

    int p_sub_x, p_sub_y, p_sub_w, p_sub_h;
    get_power_submenu_geometry(&p_sub_x, &p_sub_y, &p_sub_w, &p_sub_h);

    int g_sub_x, g_sub_y, g_sub_w, g_sub_h;
    get_games_submenu_geometry(&g_sub_x, &g_sub_y, &g_sub_w, &g_sub_h);

    int games_idx = count;
    int power_idx = count + 1;

    int gcx, gcy, pcx, pcy;
    lp_cell_rect(menu_x, menu_y, games_idx, &gcx, &gcy);
    lp_cell_rect(menu_x, menu_y, power_idx, &pcx, &pcy);

    bool in_games_item = (mouse_x >= gcx && mouse_x < gcx + GUI_LP_CELL_W &&
                          mouse_y >= gcy && mouse_y < gcy + GUI_LP_CELL_H);
    bool in_power_item = (mouse_x >= pcx && mouse_x < pcx + GUI_LP_CELL_W &&
                          mouse_y >= pcy && mouse_y < pcy + GUI_LP_CELL_H);

    bool in_p_sub = (mouse_x >= p_sub_x && mouse_x < p_sub_x + p_sub_w &&
                     mouse_y >= p_sub_y && mouse_y < p_sub_y + p_sub_h);
    bool in_g_sub = (mouse_x >= g_sub_x && mouse_x < g_sub_x + g_sub_w &&
                     mouse_y >= g_sub_y && mouse_y < g_sub_y + g_sub_h);

    bool in_main_menu = (mouse_x >= menu_x && mouse_x < menu_x + GUI_LP_PANEL_W &&
                         mouse_y >= menu_y && mouse_y < menu_y + menu_h);

    if (!in_main_menu && !in_p_sub && !in_g_sub) {
        if (g_power_submenu_open || g_games_submenu_open) {
            g_power_submenu_open = false;
            g_games_submenu_open = false;
            g_start_menu_dirty = true;
        }
    }
    (void)in_games_item; (void)in_power_item;

    uint32_t *backbuffer = graphics_get_backbuffer();
    if (!backbuffer) return;

    int screen_w = (int)graphics_width();
    int screen_h = (int)graphics_height();

    if (g_start_menu_buffer == NULL || g_start_menu_buf_w != GUI_LP_PANEL_W || g_start_menu_buf_h != menu_h) {
        if (g_start_menu_buffer != NULL) {
            kfree(g_start_menu_buffer);
        }
        g_start_menu_buffer = (uint32_t *)kmalloc(GUI_LP_PANEL_W * menu_h * sizeof(uint32_t));
        g_start_menu_buf_w = GUI_LP_PANEL_W;
        g_start_menu_buf_h = menu_h;
        g_start_menu_dirty = true;
    }

    if (g_sm_behind == NULL || g_sm_behind_w != GUI_LP_PANEL_W || g_sm_behind_h != menu_h) {
        g_sm_behind = (uint32_t *)kmalloc(GUI_LP_PANEL_W * menu_h * sizeof(uint32_t));
        g_sm_behind_w = GUI_LP_PANEL_W;
        g_sm_behind_h = menu_h;
    }

    int current_hover = launchpad_hit_test(mouse_x, mouse_y);
    if (current_hover != g_start_menu_last_hover) {
        g_start_menu_last_hover = current_hover;
        g_start_menu_dirty = true;
    }

    /* acilma animasyonu: onbellegi (gerekirse) tazele, sonra olcekleyerek karistir */
    if (g_sm_v < 1000 && g_start_menu_buffer != NULL) {
        if (g_start_menu_dirty) {
            if (g_sm_behind != NULL) {
                sm_grab(g_sm_behind, menu_x, menu_y, GUI_LP_PANEL_W, menu_h);   /* arka plani sakla */
                render_start_menu_content(menu_x, menu_y, menu_h, count, mouse_x, mouse_y);
                sm_grab(g_start_menu_buffer, menu_x, menu_y, GUI_LP_PANEL_W, menu_h);
                sm_put(g_sm_behind, menu_x, menu_y, GUI_LP_PANEL_W, menu_h);    /* geri al */
                g_start_menu_dirty = false;
            } else {
                g_sm_v = 1000;   /* bellek yoksa animasyonsuz ac */
            }
        }
        if (g_sm_v < 1000) {
            sm_blit_anim(g_start_menu_buffer, GUI_LP_PANEL_W, menu_h, menu_x, menu_y, g_sm_v);
            return;
        }
    }

    if (!g_start_menu_dirty && g_start_menu_buffer != NULL) {
        for (int y = 0; y < menu_h; y++) {
            int py = menu_y + y;
            if (py < 0 || py >= screen_h) continue;
            k_memcpy(&backbuffer[py * screen_w + menu_x],
                     &g_start_menu_buffer[y * GUI_LP_PANEL_W],
                     GUI_LP_PANEL_W * sizeof(uint32_t));
        }
    } else {
        render_start_menu_content(menu_x, menu_y, menu_h, count, mouse_x, mouse_y);

        if (g_start_menu_buffer != NULL) {
            for (int y = 0; y < menu_h; y++) {
                int py = menu_y + y;
                if (py < 0 || py >= screen_h) continue;
                k_memcpy(&g_start_menu_buffer[y * GUI_LP_PANEL_W],
                         &backbuffer[py * screen_w + menu_x],
                         GUI_LP_PANEL_W * sizeof(uint32_t));
            }
        }
        g_start_menu_dirty = false;
    }

    draw_power_submenu(mouse_x, mouse_y);
    draw_games_submenu(mouse_x, mouse_y);
}

static void refresh_start_menu_cache(void) {
    g_start_menu_cache_count = scan_desktop_apps(g_start_menu_cache, GUI_START_MENU_MAX_ITEMS);
    g_start_menu_dirty = true;
}

void gui_notify(const char *text) {
    if (text == 0) return;
    k_strlcpy(g_notify_text, text, sizeof(g_notify_text));
    g_notify_timer = 1;
    g_notify_end_ms = kclock_ms() + 3000u;
}

static void draw_notification(void) {
    if (g_notify_timer == 0) return;
    int32_t notify_left = (int32_t)(g_notify_end_ms - kclock_ms());
    if (notify_left <= 0) { g_notify_timer = 0; return; }

    int w = (int)graphics_width();
    int h = (int)graphics_height();
    int box_w = 360;
    int box_h = 36;
    int box_x = w / 2 - box_w / 2;

    int box_y;
    if (g_taskbar_position == GUI_TASKBAR_BOTTOM) {
        box_y = h - GUI_DOCK_BAR_H - GUI_DOCK_MARGIN - 20 - box_h;
    } else {
        box_y = h - 20 - box_h;
    }

    uint8_t alpha = (notify_left < 500)
        ? (uint8_t)((notify_left * 230) / 500)
        : 230;

    fill_rounded_rect_alpha(box_x, box_y, box_w, box_h, 12, graphics_rgb(22, 25, 34), alpha);
    graphics_stroke_rounded_rect(box_x, box_y, box_w, box_h, 12, 1, graphics_rgb(72, 80, 104), 255);
    fill_rounded_rect_alpha(box_x + 14, box_y + box_h / 2 - 4, 8, 8, 4, COLOR_ACCENT_GLOW, alpha);

    ui_draw_text(g_notify_text, box_x + 34, box_y + 10,
        COLOR_TEXT_MAIN, graphics_rgb(22, 25, 34), 13.0f);
}

/* =========================================================================
 * PENCERE KONTROLLERI -- sag ustte TUP (hap) seklinde 3 dugme: [ - ][ [] ][ x ]
 * Cizim ve tiklama ayni geometriyi kullanir (window_ctrl_hit).
 * ========================================================================= */
#define GUI_CTRL_SEG_W   26
#define GUI_CTRL_H       20
#define GUI_CTRL_PAD_R    9
#define GUI_CTRL_COUNT    3

static int ctrl_tube_x(int win_x, int win_w) {
    return win_x + win_w - GUI_CTRL_PAD_R - GUI_CTRL_COUNT * GUI_CTRL_SEG_W;
}

/* 0 = yok, 1 = simge durumuna kucult, 2 = buyut/geri al, 3 = kapat */
static int window_ctrl_hit(int win_x, int win_y, int win_w, int mx, int my) {
    int tx = ctrl_tube_x(win_x, win_w);
    if (my < win_y + 1 || my >= win_y + GUI_TITLEBAR_HEIGHT) return 0;
    if (mx < tx || mx >= tx + GUI_CTRL_COUNT * GUI_CTRL_SEG_W) return 0;
    return 1 + (mx - tx) / GUI_CTRL_SEG_W;
}

static void draw_window_controls(int x, int y, int w, int mouse_x, int mouse_y,
                                  bool focused, bool maximized) {
    int tx = ctrl_tube_x(x, w);
    int ty = y + (GUI_TITLEBAR_HEIGHT - GUI_CTRL_H) / 2 + 1;
    int tw = GUI_CTRL_COUNT * GUI_CTRL_SEG_W;
    int cy = ty + GUI_CTRL_H / 2;
    int hover = window_ctrl_hit(x, y, w, mouse_x, mouse_y);

    uint32_t bg   = focused ? graphics_rgb(15, 17, 25) : graphics_rgb(19, 21, 29);
    uint32_t edge = focused ? graphics_rgb(72, 80, 106) : graphics_rgb(46, 50, 64);

    /* tup govdesi: koyu, icine oyulmus hap */
    fill_rounded_rect_alpha(tx, ty, tw, GUI_CTRL_H, GUI_CTRL_H / 2, bg, 255);
    graphics_stroke_rounded_rect(tx, ty, tw, GUI_CTRL_H, GUI_CTRL_H / 2, 1, edge, 255);

    /* dugmeler arasi ince ayiricilar (vurgulu dugmede gizlenir) */
    for (int i = 1; i < GUI_CTRL_COUNT; i++) {
        if (hover == i || hover == i + 1) continue;
        graphics_fill_rect(tx + i * GUI_CTRL_SEG_W, cy - 4, 1, 9, graphics_rgb(46, 52, 70));
    }

    for (int i = 0; i < GUI_CTRL_COUNT; i++) {
        int sx = tx + i * GUI_CTRL_SEG_W;
        int cx = sx + GUI_CTRL_SEG_W / 2;
        bool hv = (hover == i + 1);
        uint32_t glyph = focused ? graphics_rgb(204, 210, 224) : graphics_rgb(108, 114, 132);

        if (hv) {
            uint32_t hc = (i == 2) ? graphics_rgb(232, 72, 72) : graphics_rgb(66, 78, 112);
            fill_rounded_rect_alpha(sx + 2, ty + 2, GUI_CTRL_SEG_W - 4, GUI_CTRL_H - 4,
                                    (GUI_CTRL_H - 4) / 2, hc, 255);
            glyph = graphics_rgb(255, 255, 255);
        }

        if (i == 0) {                       /* simge durumuna kucult: alt cizgi */
            graphics_fill_rect(cx - 4, cy + 2, 9, 2, glyph);
        } else if (i == 1) {                /* buyut / geri al */
            if (!maximized) {
                graphics_draw_rect(cx - 4, cy - 4, 9, 9, glyph);
                graphics_fill_rect(cx - 4, cy - 4, 9, 2, glyph);
            } else {
                graphics_draw_rect(cx - 4, cy - 2, 7, 7, glyph);
                graphics_fill_rect(cx - 2, cy - 4, 7, 1, glyph);
                graphics_fill_rect(cx + 4, cy - 4, 1, 6, glyph);
            }
        } else {                            /* kapat: kalin X */
            graphics_draw_line(cx - 3, cy - 3, cx + 3, cy + 3, glyph);
            graphics_draw_line(cx - 2, cy - 3, cx + 4, cy + 3, glyph);
            graphics_draw_line(cx + 3, cy - 3, cx - 3, cy + 3, glyph);
            graphics_draw_line(cx + 4, cy - 3, cx - 2, cy + 3, glyph);
        }
    }
}

static void draw_window_shadow(int x, int y, int w, int h) {
    graphics_draw_shadow(x, y, w, h, 10, 16, 8, 150);
}

void gui_draw_button(gui_widget_t *btn, int win_x, int win_y) {
    if (!btn) return;
    int abs_x = win_x + btn->x;
    int abs_y = win_y + btn->y;

    uint32_t bg_color;
    uint32_t border_color = COLOR_BORDER_SUBTLE;

    if (btn->is_pressed) {
        bg_color = graphics_rgb(40, 40, 40);
    } else if (btn->is_hovered) {
        bg_color = graphics_rgb(60, 60, 60);
    } else {
        bg_color = graphics_rgb(48, 48, 48);
    }

    fill_rounded_rect_alpha(abs_x, abs_y, btn->w, btn->h, 6, bg_color, 255);
    graphics_stroke_rounded_rect(abs_x, abs_y, btn->w, btn->h, 6, 1, border_color, 255);

    int text_len = (int)k_strlen(btn->label);
    int text_x = abs_x + (btn->w - (text_len * 8)) / 2; 
    if (text_x < abs_x + 6) text_x = abs_x + 6;
    int text_y = abs_y + (btn->h - 12) / 2;

    ui_draw_text(btn->label, text_x, text_y, COLOR_TEXT_MAIN, bg_color, 13.0f);
}

void gui_draw_textbox(gui_widget_t *tb, int win_x, int win_y) {
    if (!tb) return;
    int abs_x = win_x + tb->x;
    int abs_y = win_y + tb->y;

    uint32_t bg_color = graphics_rgb(18, 18, 18);
    uint32_t border_color = tb->is_focused ? COLOR_ACCENT_BLUE : COLOR_BORDER_SUBTLE;

    fill_rounded_rect_alpha(abs_x, abs_y, tb->w, tb->h, 6, bg_color, 255);
    graphics_stroke_rounded_rect(abs_x, abs_y, tb->w, tb->h, 6, 1, border_color, 255);

    const char *disp_text = (tb->text[0] != '\0') ? tb->text : tb->label;
    uint32_t text_color = (tb->text[0] != '\0') ? COLOR_TEXT_MAIN : COLOR_TEXT_MUTED;

    ui_draw_text(disp_text, abs_x + 10, abs_y + (tb->h - 12) / 2, text_color, bg_color, 13.0f);

    if (tb->is_focused && (kclock_ms() / 500) % 2 == 0) {
        int cursor_x = abs_x + 10 + ((int)k_strlen(tb->text) * 8);
        graphics_fill_rect(cursor_x, abs_y + 6, 2, tb->h - 12, COLOR_ACCENT_BLUE);
    }
}


static void draw_windows(int mouse_x, int mouse_y) {
    int screen_w = (int)graphics_width();
    int screen_h = (int)graphics_height();

    for (int i = 0; i < window_count; i++) {
        int win_id = z_order[i];
        gui_window_t *win = &windows[win_id];
        win_extra_t *extra = &g_win_extra[win_id];
        
        /* Minimised ve kapalı pencereleri es geç */
        if (!win->open || (extra->is_minimized && !extra->animating)) continue;
        
        bool focused = (i == window_count - 1);

        /* -------------------------------------------------------------------------
         * SMOOTH DOCK SCALE & TRANSLATE ANIMASYONU
         * ------------------------------------------------------------------------- */
        if (extra->animating) {
            { int step = (int)((g_frame_dt_ms * 100u) / 150u); if (step < 1) step = 1;
              extra->anim_progress += step; }
            if (extra->anim_progress >= 100) {
                extra->anim_progress = 100;
                extra->animating = false;

                if (extra->anim_type == ANIM_TYPE_MINIMIZE) {
                    extra->is_minimized = true;
                    continue;
                }
            }
        }

        int cur_x = win->x;
        int cur_y = win->y;
        int cur_w = win->w;
        int cur_h = win->h;

        /* alpha == 255 -> tam opak (animasyon yok ya da tamamlandi).
         * Animasyon sirasinda kutu-morph'un kabalığını gizlemek icin
         * fade in/out uygulanir (macOS "genie" hissi -- pencere kucukken
         * yari saydam, buyudukce/acildikca opaklasir). */
        uint8_t win_alpha = 255;

        if (extra->animating) {
            int eased_p = apply_ease_out(extra->anim_progress);

            int start_x = extra->target_x;
            int start_y = extra->target_y;
            int start_w = GUI_DOCK_ICON_SIZE;
            int start_h = GUI_DOCK_ICON_SIZE;

            if (extra->anim_type == ANIM_TYPE_OPEN_RESTORE) {
                cur_x = start_x + ((win->x - start_x) * eased_p) / 100;
                cur_y = start_y + ((win->y - start_y) * eased_p) / 100;
                cur_w = start_w + ((win->w - start_w) * eased_p) / 100;
                cur_h = start_h + ((win->h - start_h) * eased_p) / 100;
                win_alpha = (uint8_t)((eased_p * 255) / 100);
            } else {
                cur_x = win->x + ((start_x - win->x) * eased_p) / 100;
                cur_y = win->y + ((start_y - win->y) * eased_p) / 100;
                cur_w = win->w + ((start_w - win->w) * eased_p) / 100;
                cur_h = win->h + ((start_h - win->h) * eased_p) / 100;
                win_alpha = (uint8_t)(255 - ((eased_p * 255) / 100));
            }

            if (cur_w < 30) cur_w = 30;
            if (cur_h < GUI_TITLEBAR_HEIGHT + 4) cur_h = GUI_TITLEBAR_HEIGHT + 4;
            if (win_alpha < 40) win_alpha = 40; /* tamamen gorunmez olmasin, "cizgi" hissi versin */
        }

        /* Kucuk kutuda sabit 10px radius orantisiz/blob gibi durur --
         * kutunun kucuk kenarina gore oranti ile kucultuyoruz. */
        int win_radius = 10;
        {
            int min_dim = (cur_w < cur_h) ? cur_w : cur_h;
            if (min_dim < 90) {
                win_radius = (min_dim * 10) / 90;
                if (win_radius < 2) win_radius = 2;
            }
        }

        /* Kutu yeterince buyumeden (trafik isiklari/baslik metni tasip
         * havada asili kalmasin diye) detay ciziminin esigi. */
        bool show_chrome_details = (cur_w >= 90 && cur_h >= GUI_TITLEBAR_HEIGHT + 20);

        /* Gölgelendirme ve Kenarlık (ucuz -- her karede canli cizilir,
         * onbellege alinmiyor) */
        draw_window_shadow(cur_x, cur_y, cur_w, cur_h);

        uint32_t win_border_color = focused ? graphics_rgb(78, 88, 116) : graphics_rgb(40, 44, 56);
        if (win_alpha >= 250) {
            graphics_draw_rounded_rect(cur_x, cur_y, cur_w, cur_h, win_radius, win_border_color);
        } else {
            fill_rounded_rect_alpha(cur_x, cur_y, cur_w, cur_h, win_radius, win_border_color, win_alpha);
        }

        /* -------------------------------------------------------------------------
         * BAŞLIK ÇUBUĞU (TITLEBAR) -- ONBELLEKLI CIZIM
         * -------------------------------------------------------------------------
         * Pencere durgunken (animasyon/surukleme/resize yok) baslik cubugu
         * seridi (dolgu + trafik isiklari + baslik metni) degismez --
         * FreeType metin render'i ve 3 ikon blit'i her karede tekrarlamak
         * gereksiz. Sadece: konum/boyut/odak degisti, fare baslik
         * cubugunun ustunde (hover state), ya da disaridan invalidate
         * edildiyse yeniden ciziyoruz; aksi halde onceki karenin
         * pikselerini dogrudan kopyaliyoruz. Icerik alani (draw_cb) bu
         * onbellegin DISINDA, her zaman canli cizilir -- oyun/imlec gibi
         * dinamik uygulamalar asla donmus gorunmez. */
        uint32_t title_bg = focused ? COLOR_WIN_TITLE_ACT : COLOR_WIN_TITLE_INA;
        int titlebar_h = GUI_TITLEBAR_HEIGHT;
        if (titlebar_h > cur_h - 2) titlebar_h = cur_h - 2;

        bool mouse_in_titlebar = (mouse_x >= cur_x && mouse_x < cur_x + cur_w &&
                                   mouse_y >= cur_y && mouse_y < cur_y + titlebar_h + 4);

        bool can_cache_chrome = !extra->animating && !win->dragging && !win->resizing && win_alpha >= 250;

        win_chrome_cache_t *cc = &g_win_chrome[win_id];

        bool need_live_chrome = !can_cache_chrome || mouse_in_titlebar || !cc->init ||
                                 cc->chrome_dirty ||
                                 cc->last_x != cur_x || cc->last_y != cur_y ||
                                 cc->last_w != cur_w || cc->last_h != cur_h ||
                                 cc->last_focused != focused;

        int clamp_x = (cur_x < 0) ? 0 : cur_x;
        int clamp_w = cur_w - (clamp_x - cur_x);
        if (clamp_x + clamp_w > screen_w) clamp_w = screen_w - clamp_x;

        if (need_live_chrome) {
            if (titlebar_h > 0) {
                int rr = win_radius > 8 ? 8 : win_radius;
                uint32_t tc_top = focused ? graphics_rgb(46, 52, 70) : graphics_rgb(28, 31, 42);
                uint32_t tc_bot = focused ? graphics_rgb(32, 36, 50) : graphics_rgb(22, 24, 33);
                fill_rounded_rect_alpha(cur_x + 1, cur_y + 1, cur_w - 2, titlebar_h, rr, tc_top, win_alpha);
                if (win_alpha >= 250) {
                    for (int row = rr; row < titlebar_h; row++) {
                        graphics_fill_rect(cur_x + 1, cur_y + 1 + row, cur_w - 2, 1,
                            lerp_rgb(tc_top, tc_bot, row, titlebar_h));
                    }
                    graphics_fill_rect(cur_x + 1, cur_y + titlebar_h, cur_w - 2, 1,
                        focused ? graphics_rgb(16, 18, 26) : graphics_rgb(14, 16, 22));
                    if (focused) {
                        graphics_fill_rect(cur_x + rr, cur_y + 1, cur_w - 2 * rr, 1, graphics_rgb(108, 120, 154));
                    }
                }
            }

            if (show_chrome_details) {
                draw_window_controls(cur_x, cur_y, cur_w, mouse_x, mouse_y, focused, extra->is_maximized);

                if (cur_w > 170) {
                    int tw_est = ui_text_w_est(win->title, 13.0f);
                    int tx = cur_x + (cur_w - tw_est) / 2;
                    int tube_left = ctrl_tube_x(cur_x, cur_w) - 12;
                    if (tx + tw_est > tube_left) tx = tube_left - tw_est;   /* tupun altina girmesin */
                    if (tx < cur_x + 16) tx = cur_x + 16;
                    ui_draw_text_bold(win->title, tx, cur_y + 6,
                        focused ? COLOR_TEXT_MAIN : graphics_rgb(130, 136, 152),
                        graphics_rgb(38, 43, 58), 13.0f);
                }
            }

            if (can_cache_chrome && clamp_w > 0) {
                uint32_t *backbuffer_w = graphics_get_backbuffer();
                ensure_chrome_buffer(cc, screen_w);
                if (backbuffer_w != NULL && cc->buf != NULL) {
                    for (int y = 0; y < GUI_CHROME_BUF_H; y++) {
                        int py = cur_y + y;
                        if (py < 0 || py >= screen_h) continue;
                        k_memcpy(&cc->buf[y * cc->buf_w + clamp_x],
                                 &backbuffer_w[py * screen_w + clamp_x],
                                 (size_t)clamp_w * sizeof(uint32_t));
                    }
                }
                cc->last_x = cur_x;
                cc->last_y = cur_y;
                cc->last_w = cur_w;
                cc->last_h = cur_h;
                cc->last_focused = focused;
                cc->init = true;
                cc->chrome_dirty = false;
            } else {
                /* Onbelleklenemeyen durum (animasyon/surukleme/resize) --
                 * bir sonraki durgun karede sifirdan doldurulsun diye
                 * onbellegi gecersiz isaretle. */
                cc->init = false;
            }
        } else if (clamp_w > 0) {
            uint32_t *backbuffer_r = graphics_get_backbuffer();
            if (backbuffer_r != NULL && cc->buf != NULL) {
                for (int y = 0; y < GUI_CHROME_BUF_H; y++) {
                    int py = cur_y + y;
                    if (py < 0 || py >= screen_h) continue;
                    k_memcpy(&backbuffer_r[py * screen_w + clamp_x],
                             &cc->buf[y * cc->buf_w + clamp_x],
                             (size_t)clamp_w * sizeof(uint32_t));
                }
            }
        }

        /* -------------------------------------------------------------------------
         * İÇERİK ALANI (CLIP & DRAW)
         * ------------------------------------------------------------------------- */
        int content_y = cur_y + titlebar_h + 1;
        int content_h = cur_h - titlebar_h - 2;
        if (content_h > 0) {
            int content_x = cur_x + 1;
            int content_w = cur_w - 2;
            graphics_set_clip(content_x, content_y, content_w, content_h);
            graphics_fill_rect(content_x, content_y, content_w, content_h, COLOR_WIN_BG);

            /* Animasyon sirasinda uygulama icerigini CIZME -- kucuk/sikismis
             * kutuda cogu draw_cb bozuk/okunmaz gorunur. Sadece animasyon
             * tamamlandiktan sonra (kutu tam boyutundayken) goster. */
            if (!extra->animating && win->is_app && win->draw_cb != NULL) {
                win->draw_cb(win, content_x, content_y, content_w, content_h);
            }

            graphics_reset_clip();
        }
    }
}

#define CURSOR_WIDTH  20
#define CURSOR_HEIGHT 20

static const asset_t *g_cached_cursor_asset = NULL;
static char g_last_cursor_path[64] = "";

void draw_cursor(int x, int y, bool pressed) {
    uint32_t *backbuffer = graphics_get_backbuffer();
    if (!backbuffer) return;

    if (g_cached_cursor_asset == NULL || !k_streq(g_last_cursor_path, g_current_cursor)) {
        g_cached_cursor_asset = asset_find(g_current_cursor);
        k_strlcpy(g_last_cursor_path, g_current_cursor, sizeof(g_last_cursor_path));
    }

    int draw_x = pressed ? (x + 1) : x;
    int draw_y = pressed ? (y + 1) : y;

    if (g_cached_cursor_asset != NULL) {
        /* cursorwhite.png bir PNG, bmp_draw yerine gui_draw_image kullan
         * (uzantiya gore otomatik PNG/JPEG decode + RGBA cache). */
        gui_draw_image(g_current_cursor, draw_x, draw_y);
    }
}

void reset_cursor_state(void) {
    g_cached_cursor_asset = NULL;
    g_last_cursor_path[0] = '\0';
}

/* ---- GENEL GUI API'SI ---- */
void gui_init(void) {
    window_count = 0;
    frame_counter = 0;
    last_mouse_down = false;
    g_mouse_down = false;
    hovered_dock_icon = -1;
    g_start_menu_open = false;
    g_power_submenu_open = false;
    g_games_submenu_open = false;
    g_start_menu_dirty = true;
    g_start_menu_last_hover = -2;
    g_notify_timer = 0;
    g_notify_text[0] = '\0';
    g_png_cache_count = 0;

    g_drag_source = DRAG_NONE;
    g_drag_src_index = -1;
    g_drag_active = false;
    dock_init_defaults();

    for (int i = 0; i < PNG_CACHE_MAX_ENTRIES; i++) {
        g_png_cache[i].valid = false;
        g_png_cache[i].pixels = NULL;
    }

    for (int i = 0; i < GUI_MAX_WINDOWS; i++) {
        windows[i].open = false;
        windows[i].dragging = false;
        windows[i].is_app = false;
        windows[i].draw_cb = NULL;
        windows[i].resizing = false;
        windows[i].resize_edge = GUI_RESIZE_NONE;
        z_order[i] = -1;

        g_win_extra[i].is_minimized = false;
        g_win_extra[i].is_maximized = false;
        g_win_extra[i].is_snapped = false;
        g_win_extra[i].saved_x = 0;
        g_win_extra[i].saved_y = 0;
        g_win_extra[i].saved_w = 0;
        g_win_extra[i].saved_h = 0;
        g_win_extra[i].animating = false;
        g_win_extra[i].anim_progress = 100;

        g_win_chrome[i].init = false;
        g_win_chrome[i].chrome_dirty = true;
        g_win_chrome[i].buf = NULL;
        g_win_chrome[i].buf_w = 0;
        g_win_chrome[i].last_x = 0;
        g_win_chrome[i].last_y = 0;
        g_win_chrome[i].last_w = 0;
        g_win_chrome[i].last_h = 0;
        g_win_chrome[i].last_focused = false;
    }

    kserial_init();
    kserial_write("\n[fedi/GUI] gui_init basladi\n");

    bool ft_init_ok = kayaos_ft_init();
    kserial_write("[FT] kayaos_ft_init(): ");
    kserial_write(ft_init_ok ? "OK\n" : "BASARISIZ\n");

    const asset_t* font_asset = asset_find("a.ttf"); 
    kserial_write("[FT] asset_find(\"a.ttf\"): ");
    kserial_write(font_asset != NULL ? "BULUNDU, boyut=" : "BULUNAMADI (NULL)\n");
	kserial_write("[HB] hb_version_string(): ");
	kserial_write(hb_version_string());
    if (font_asset != NULL) {
        kserial_write_dec((uint32_t)font_asset->size);
        kserial_write(" byte\n");
    }
    
    if (font_asset != NULL) {
        g_ui_font = kayaos_ft_load_font_from_memory(font_asset->data, font_asset->size);
    } else {
        g_ui_font = -1; 
    }
    kserial_write("[FT] kayaos_ft_load_font_from_memory() handle: ");
    kserial_write_dec((uint32_t)(g_ui_font < 0 ? 0xFFFFFFFFu : (uint32_t)g_ui_font));
    kserial_write(g_ui_font >= 0 ? "  (BASARILI)\n" : "  (-1, BASARISIZ)\n");

    /* Italik ve kalin fontlar OPSIYONEL -- assets/a_italic.ttf ve
     * assets/a_bold.ttf bulunamazsa g_ui_font_italic/g_ui_font_bold -1
     * kalir ve ui_draw_text_italic()/ui_draw_text_bold() otomatik olarak
     * normal fonta zarifce duser (hicbir yerde crash/bos yazi olmaz). */
    const asset_t* italic_asset = asset_find("a_italic.ttf");
    if (italic_asset != NULL) {
        g_ui_font_italic = kayaos_ft_load_font_from_memory(italic_asset->data, italic_asset->size);
    }
    kserial_write("[FT] italik font (a_italic.ttf): ");
    kserial_write(g_ui_font_italic >= 0 ? "yuklendi\n" : "bulunamadi/yuklenemedi (normale duser)\n");

    const asset_t* bold_asset = asset_find("a_bold.ttf");
    if (bold_asset != NULL) {
        g_ui_font_bold = kayaos_ft_load_font_from_memory(bold_asset->data, bold_asset->size);
    }
    kserial_write("[FT] kalin font (a_bold.ttf): ");
    kserial_write(g_ui_font_bold >= 0 ? "yuklendi\n" : "bulunamadi/yuklenemedi (normale duser)\n");

    kserial_write("[GFX] graphics_available(): ");
    kserial_write(graphics_available() ? "TRUE\n" : "FALSE\n");
    kserial_write_dec(graphics_width());
    kserial_write("x");
    kserial_write_dec(graphics_height());
    kserial_write("\n");

    g_debug_font_found = (font_asset != NULL);
    g_debug_font_size  = (font_asset != NULL) ? font_asset->size : 0;

    kterm_open();

    kserial_write("[GUI] Dock hazir -- sabitlenmis uygulamalar ve acik pencereler gosterilecek.\n");
}

/* =========================================================================
 * GÜNCELLENMİŞ MOUSE EVENT VE MOUSE CLICK YÖNETİMİ
 * ========================================================================= */
/* =========================================================================
 * SAĞ TIK BAĞLAM MENÜSÜ (GENEL ALTYAPI)
 * ========================================================================= */
#define GUI_CTX_MENU_MAX_ITEMS 6
#define GUI_CTX_ITEM_H         24
#define GUI_CTX_MENU_W         180

typedef void (*gui_ctx_action_t)(int context_id);

typedef struct {
    char label[32];
    gui_ctx_action_t action;
    bool is_separator;
    bool enabled;
} gui_ctx_item_t;

typedef struct {
    bool open;
    int x, y;
    int item_count;
    gui_ctx_item_t items[GUI_CTX_MENU_MAX_ITEMS];
    int context_id;
} gui_ctx_menu_t;

static gui_ctx_menu_t g_ctx_menu = {0};

static bool g_mouse_right_down = false;
static bool last_mouse_right_down = false;

/* kernel.c'nin ana donguden cagirdigi tek yeni giris noktasi -- mevcut
 * gui_update() imzasi degismiyor, sag tik durumu bu ayri setter ile
 * ayrica besleniyor (gui_update()'ten hemen once cagrilmali). */
void gui_set_right_click(bool right_down) {
    g_mouse_right_down = right_down;
}

static void ctx_menu_close(void) {
    g_ctx_menu.open = false;
}

static void ctx_menu_open_at(int x, int y, int context_id) {
    g_ctx_menu.open = true;
    g_ctx_menu.item_count = 0;
    g_ctx_menu.context_id = context_id;

    int screen_w = (int)graphics_width();
    if (x + GUI_CTX_MENU_W > screen_w) x = screen_w - GUI_CTX_MENU_W - 4;
    if (x < 4) x = 4;
    g_ctx_menu.x = x;
    g_ctx_menu.y = y;
}

static void ctx_menu_add_item(const char *label, gui_ctx_action_t action, bool enabled) {
    if (g_ctx_menu.item_count >= GUI_CTX_MENU_MAX_ITEMS) return;
    gui_ctx_item_t *item = &g_ctx_menu.items[g_ctx_menu.item_count++];
    k_strlcpy(item->label, label, sizeof(item->label));
    item->action = action;
    item->is_separator = false;
    item->enabled = enabled;
}

static void ctx_menu_add_separator(void) {
    if (g_ctx_menu.item_count >= GUI_CTX_MENU_MAX_ITEMS) return;
    gui_ctx_item_t *item = &g_ctx_menu.items[g_ctx_menu.item_count++];
    item->label[0] = '\0';
    item->action = NULL;
    item->is_separator = true;
    item->enabled = false;
}

static int ctx_menu_height(void) {
    return g_ctx_menu.item_count * GUI_CTX_ITEM_H + 8;
}

static int ctx_menu_clamped_y(void) {
    int menu_h = ctx_menu_height();
    int screen_h = (int)graphics_height();
    int y = g_ctx_menu.y;
    if (y + menu_h > screen_h) y = screen_h - menu_h - 4;
    if (y < 4) y = 4;
    return y;
}

static void ctx_menu_draw(int mouse_x, int mouse_y) {
    if (!g_ctx_menu.open) return;

    int menu_h = ctx_menu_height();
    int x = g_ctx_menu.x;
    int y = ctx_menu_clamped_y();

    fill_rounded_rect_alpha(x, y, GUI_CTX_MENU_W, menu_h, 10, graphics_rgb(22, 25, 34), 248);
    graphics_stroke_rounded_rect(x, y, GUI_CTX_MENU_W, menu_h, 10, 1, graphics_rgb(72, 80, 104), 255);

    for (int i = 0; i < g_ctx_menu.item_count; i++) {
        gui_ctx_item_t *item = &g_ctx_menu.items[i];
        int item_y = y + 4 + i * GUI_CTX_ITEM_H;

        if (item->is_separator) {
            graphics_fill_rect(x + 8, item_y + GUI_CTX_ITEM_H / 2, GUI_CTX_MENU_W - 16, 1, COLOR_BORDER_SUBTLE);
            continue;
        }

        bool hover = item->enabled && (mouse_x >= x && mouse_x < x + GUI_CTX_MENU_W &&
                                        mouse_y >= item_y && mouse_y < item_y + GUI_CTX_ITEM_H);
        if (hover) {
            fill_rounded_rect_alpha(x + 4, item_y, GUI_CTX_MENU_W - 8, GUI_CTX_ITEM_H, 6, COLOR_ACCENT_BLUE, 255);
        }

        ui_draw_text(item->label, x + 14, item_y + 5,
            item->enabled ? COLOR_TEXT_MAIN : COLOR_TEXT_MUTED,
            hover ? COLOR_ACCENT_BLUE : graphics_rgb(22, 25, 34), 12.0f);
    }
}

/* Sag-tik menusu acikken gelen bir SOL tiklamayi isler (oge secme ya da
 * disina tiklayip kapatma). Menu acikken TUM sol tiklamalar bunun
 * ustunden gecer -- baska hicbir sisteme sizmaz. */
static bool ctx_menu_handle_click(int mouse_x, int mouse_y) {
    if (!g_ctx_menu.open) return false;

    int menu_h = ctx_menu_height();
    int x = g_ctx_menu.x;
    int y = ctx_menu_clamped_y();

    if (mouse_x >= x && mouse_x < x + GUI_CTX_MENU_W &&
        mouse_y >= y && mouse_y < y + menu_h) {
        int rel_y = mouse_y - (y + 4);
        int idx = rel_y / GUI_CTX_ITEM_H;
        if (idx >= 0 && idx < g_ctx_menu.item_count) {
            gui_ctx_item_t *item = &g_ctx_menu.items[idx];
            if (!item->is_separator && item->enabled && item->action) {
                item->action(g_ctx_menu.context_id);
            }
        }
    }

    ctx_menu_close();
    return true;
}

/* ---- Baglam menusu eylemleri -- mevcut fonksiyonlari cagiran ince sarmalayicilar ---- */
static void ctx_action_close_window(int win_id) {
    close_window(win_id);
}
static void ctx_action_minimize_window(int win_id) {
    if (win_id < 0 || win_id >= GUI_MAX_WINDOWS) return;
    g_win_extra[win_id].is_minimized = true;
}
static void ctx_action_toggle_maximize(int win_id) {
    toggle_maximize_window(win_id);
}
static void ctx_action_dock_open(int slot_idx) {
    dock_activate_slot(slot_idx);
}
static void ctx_action_dock_unpin(int slot_idx) {
    /* dock_rebuild() pinli sloti HER ZAMAN slot_idx = pin_idx + 1 olacak
     * sekilde diziyor (slot 0 = baslatici, ardindan pinler sirayla) --
     * bu sabit iliski sayesinde ayri bir pin_idx context'i tasimaya
     * gerek kalmiyor. */
    int pin_idx = slot_idx - 1;
    dock_remove_pin_at(pin_idx);
}
static void ctx_action_dock_close_window(int slot_idx) {
    if (slot_idx < 0 || slot_idx >= g_dock_slot_count) return;
    close_window(g_dock_slots[slot_idx].win_id);
}
static void ctx_action_open_settings(int unused) {
    (void)unused;
    settings_open();
}
static void ctx_action_open_taskmgr(int unused) {
    (void)unused;
    taskmgr_open();
}
static void ctx_action_refresh_desktop(int unused) {
    (void)unused;
    gui_invalidate_wallpaper();
    gui_invalidate_dock();
    gui_invalidate_start_menu();
}

/* ---- Uc tetikleyici konum icin menu icerigini olusturan fonksiyonlar ---- */
static void build_window_ctx_menu(int win_id, int mouse_x, int mouse_y) {
    if (win_id < 0 || win_id >= GUI_MAX_WINDOWS || !windows[win_id].open) return;
    ctx_menu_open_at(mouse_x, mouse_y, win_id);
    ctx_menu_add_item("Kapat", ctx_action_close_window, true);
    ctx_menu_add_item("Simge Durumuna Küçült", ctx_action_minimize_window, true);
    ctx_menu_add_item(g_win_extra[win_id].is_maximized ? "Geri Yükle" : "Ekranı Kapla",
                       ctx_action_toggle_maximize, true);
}

static void build_dock_ctx_menu(int slot_idx, int mouse_x, int mouse_y) {
    if (slot_idx < 0 || slot_idx >= g_dock_slot_count) return;
    dock_slot_t *slot = &g_dock_slots[slot_idx];
    if (slot->is_launcher) return; /* Baslat ikonunda menu yok */

    if (slot->pin_idx >= 0) {
        /* Sabitlenmis bir uygulama */
        ctx_menu_open_at(mouse_x, mouse_y, slot_idx);
        ctx_menu_add_item("Aç", ctx_action_dock_open, true);
        ctx_menu_add_separator();
        ctx_menu_add_item("Dock'tan Kaldır", ctx_action_dock_unpin, true);
    } else if (slot->win_id >= 0) {
        /* Acik ama sabitlenmemis bir pencere -- pin secenegi YOK (ref
         * bilgisi tutulmuyor, bkz. dock_slot_t) -- sadece ac/kapat. */
        ctx_menu_open_at(mouse_x, mouse_y, slot_idx);
        ctx_menu_add_item("Aç", ctx_action_dock_open, true);
        ctx_menu_add_item("Kapat", ctx_action_dock_close_window, true);
    }
}

static void build_desktop_ctx_menu(int mouse_x, int mouse_y) {
    ctx_menu_open_at(mouse_x, mouse_y, 0);
    ctx_menu_add_item("Ayarlar", ctx_action_open_settings, true);
    ctx_menu_add_item("Görev Yöneticisi", ctx_action_open_taskmgr, true);
    ctx_menu_add_separator();
    ctx_menu_add_item("Yenile", ctx_action_refresh_desktop, true);
}

/* M5: imlec hareketini icerik-goreli koordinatlarla en ustteki pencereye
 * iletir. Tik olayindan bagimsizdir; her konum/buton degisiminde cagrilir. */
static void gui_dispatch_mouse_move(int mouse_x, int mouse_y, uint8_t buttons) {
    for (int i = window_count - 1; i >= 0; i--) {
        int win_id = z_order[i];
        if (win_id < 0 || win_id >= GUI_MAX_WINDOWS) continue;
        gui_window_t *win = &windows[win_id];
        if (!win->open || g_win_extra[win_id].is_minimized) continue;
        if (mouse_x < win->x || mouse_x >= win->x + win->w ||
            mouse_y < win->y || mouse_y >= win->y + win->h) continue;
        if (mouse_y < win->y + GUI_TITLEBAR_HEIGHT) return; /* baslik cubugu */

        int rel_x = mouse_x - win->x - 1;
        if (rel_x < 0) rel_x = 0;
        int rel_y = mouse_y - (win->y + GUI_TITLEBAR_HEIGHT + 1);
        if (g_mouse_move_callbacks[win_id] != NULL) {
            g_mouse_move_callbacks[win_id](win_id, rel_x, rel_y, buttons);
        }
        return;
    }
}

void gui_update(int mouse_x, int mouse_y, bool mouse_clicked) {
    frame_counter++;

    /* M5: fare hareketi / buton degisimi -- erken return'lerden once. */
    {
        static int last_move_x = -1, last_move_y = -1, last_move_buttons = -1;
        uint8_t move_buttons = (uint8_t)((mouse_clicked ? 0x01 : 0) |
                                         (g_mouse_right_down ? 0x02 : 0));
        if (mouse_x != last_move_x || mouse_y != last_move_y ||
            (int)move_buttons != last_move_buttons) {
            last_move_x = mouse_x;
            last_move_y = mouse_y;
            last_move_buttons = (int)move_buttons;
            gui_dispatch_mouse_move(mouse_x, mouse_y, move_buttons);
        }
    }

    g_mouse_x = mouse_x;
    g_mouse_y = mouse_y;
    g_mouse_down = mouse_clicked;

    /* ---- Tekerlek: imlecin altindaki en ust pencereye ilet ---- */
    if (g_pending_wheel != 0) {
        int wheel_delta = g_pending_wheel;
        g_pending_wheel = 0;

        if (!g_ctx_menu.open && !g_start_menu_open) {
            for (int i = window_count - 1; i >= 0; i--) {
                int win_id = z_order[i];
                gui_window_t *win = &windows[win_id];
                if (g_win_extra[win_id].is_minimized) continue;

                if (mouse_x >= win->x && mouse_x < win->x + win->w &&
                    mouse_y >= win->y && mouse_y < win->y + win->h) {
                    int rel_x = mouse_x - win->x;
                    int rel_y = mouse_y - (win->y + GUI_TITLEBAR_HEIGHT + 1);

                    if (g_wheel_callbacks[win_id] != NULL) {
                        g_wheel_callbacks[win_id](win_id, rel_x, rel_y, wheel_delta);
                    } else {
                        fm_handle_wheel(win_id, rel_x, rel_y, wheel_delta);
                    }
                    break;
                }
            }
        }
    }

    bool click_just_pressed = mouse_clicked && !last_mouse_down;
    bool right_click_just_pressed = g_mouse_right_down && !last_mouse_right_down;    last_mouse_right_down = g_mouse_right_down; /* fonksiyonun HER cikis yolundan
        once tek seferde guncelleniyor -- asagidaki cok sayida return noktasinin
        hicbirinde ayrica set etmeye gerek yok, tutarlilik garanti */

    /* ---- Baglam menusu: acikken TUM sol tiklamalar oncelikli olarak buraya gelir ---- */
    if (g_ctx_menu.open && click_just_pressed) {
        ctx_menu_handle_click(mouse_x, mouse_y);
        last_mouse_down = mouse_clicked;
        return;
    }
    /* Menu acikken baska bir yere sag tiklanirsa da once kapat (yeni menu
     * asagida zaten acilacak, cift-acik durumu engellenir). */
    if (g_ctx_menu.open && right_click_just_pressed) {
        ctx_menu_close();
    }

    /* ---- Sag tik: baglam menusu tetikleme (oncelik: dock > pencere > masaustu) ---- */
    if (right_click_just_pressed && g_drag_source == DRAG_NONE && !g_start_menu_open) {
        int dock_slot = dock_hit_test(mouse_x, mouse_y);
        if (dock_slot > 0) { /* 0 = baslatici, orada menu yok */
            build_dock_ctx_menu(dock_slot, mouse_x, mouse_y);
            last_mouse_down = mouse_clicked;
            return;
        }

        bool hit_window = false;
        for (int i = window_count - 1; i >= 0; i--) {
            int win_id = z_order[i];
            gui_window_t *rw = &windows[win_id];
            if (g_win_extra[win_id].is_minimized) continue;

            if (mouse_x >= rw->x && mouse_x < rw->x + rw->w &&
                mouse_y >= rw->y && mouse_y < rw->y + rw->h) {
                /* Sadece baslik cubugunda sag-tik menusu acalim (icerik
                 * alaninda sag-tik ileride uygulamaya ozel menulere
                 * ayrilabilir, simdilik oraya dokunmuyoruz). */
                if (mouse_y < rw->y + GUI_TITLEBAR_HEIGHT) {
                    bring_to_front(i);
                    build_window_ctx_menu(win_id, mouse_x, mouse_y);
                    hit_window = true;
                }
                break; /* en ustteki pencereye carptik, altina bakmaya gerek yok */
            }
        }

        if (hit_window) {
            last_mouse_down = mouse_clicked;
            return;
        }

        if (!dock_point_in_bounds(mouse_x, mouse_y)) {
            build_desktop_ctx_menu(mouse_x, mouse_y);
            last_mouse_down = mouse_clicked;
            return;
        }
    }

    /* ---- Surukle-birak durum makinesi (Baslat Menusu <-> Dock) ---- */
    if (g_drag_source != DRAG_NONE) {
        if (mouse_clicked) {
            int ddx = mouse_x - g_drag_start_x;
            int ddy = mouse_y - g_drag_start_y;
            if (!g_drag_active && (ddx * ddx + ddy * ddy) > GUI_DOCK_DRAG_THRESHOLD_SQ) {
                g_drag_active = true;
                g_start_menu_dirty = true;
            }
            last_mouse_down = mouse_clicked;
            return;
        } else {
            if (g_drag_active) {
                bool in_dock = dock_point_in_bounds(mouse_x, mouse_y);
                if (g_drag_source == DRAG_FROM_STARTMENU) {
                    if (in_dock) {
                        dock_pin_append(g_drag_label, g_drag_ref, g_drag_icon_png, g_drag_icon_bmp, true);
                    }
                } else if (g_drag_source == DRAG_FROM_DOCK) {
                    if (!in_dock) {
                        dock_remove_pin_at(g_drag_src_index);
                    }
                }
                g_start_menu_dirty = true;
            } else {
                if (g_drag_source == DRAG_FROM_STARTMENU) {
                    launch_by_ref(g_drag_ref);
                    g_start_menu_open = false;
                    g_power_submenu_open = false;
                    g_games_submenu_open = false;
                    g_start_menu_dirty = true;
                } else if (g_drag_source == DRAG_FROM_DOCK) {
                    dock_rebuild();
                    for (int i = 0; i < g_dock_slot_count; i++) {
                        if (g_dock_slots[i].pin_idx == g_drag_src_index) {
                            dock_activate_slot(i);
                            break;
                        }
                    }
                }
            }
            g_drag_source = DRAG_NONE;
            g_drag_src_index = -1;
            g_drag_active = false;
            last_mouse_down = mouse_clicked;
            return;
        }
    }

    int dragging_idx = -1;
    for (int i = 0; i < window_count; i++) {
        if (windows[z_order[i]].dragging) { dragging_idx = z_order[i]; break; }
    }

    if (dragging_idx != -1) {
        if (mouse_clicked) {
            windows[dragging_idx].x = mouse_x - windows[dragging_idx].drag_off_x;
            windows[dragging_idx].y = mouse_y - windows[dragging_idx].drag_off_y;
            windows[dragging_idx].y = clampi(windows[dragging_idx].y, gui_workspace_top(),
                gui_workspace_drag_bottom_limit());
            if (g_start_menu_open) g_start_menu_dirty = true;

            /* Ekran kenarina yaklasti mi? -- snap onizlemesi icin durumu guncelle */
            int screen_w_drag = (int)graphics_width();
            if (mouse_x <= GUI_SNAP_EDGE_THRESHOLD) {
                g_snap_preview = GUI_SNAP_LEFT;
            } else if (mouse_x >= screen_w_drag - GUI_SNAP_EDGE_THRESHOLD) {
                g_snap_preview = GUI_SNAP_RIGHT;
            } else {
                g_snap_preview = GUI_SNAP_NONE;
            }
        } else {
            windows[dragging_idx].dragging = false;

            /* Birakma aninda kenara yaslanmis bir onizleme aktifse, pencereyi
             * o yariya yasla. */
            if (g_snap_preview != GUI_SNAP_NONE) {
                apply_snap(dragging_idx, g_snap_preview);
                g_snap_preview = GUI_SNAP_NONE;
            }
        }
        last_mouse_down = mouse_clicked;
        return;
    }

    /* ---- Serbest yeniden boyutlandirma -- surdurme (mouse basiliyken her karede) ---- */
    int resizing_idx = -1;
    for (int i = 0; i < window_count; i++) {
        if (windows[z_order[i]].resizing) { resizing_idx = z_order[i]; break; }
    }

    if (resizing_idx != -1) {
        gui_window_t *rw = &windows[resizing_idx];

        if (mouse_clicked) {
            int dx = mouse_x - rw->resize_start_mouse_x;
            int dy = mouse_y - rw->resize_start_mouse_y;

            int new_x = rw->resize_orig_x;
            int new_w = rw->resize_orig_w;
            int new_h = rw->resize_orig_h;

            if (rw->resize_edge & GUI_RESIZE_RIGHT) {
                new_w = rw->resize_orig_w + dx;
            }
            if (rw->resize_edge & GUI_RESIZE_LEFT) {
                new_w = rw->resize_orig_w - dx;
                new_x = rw->resize_orig_x + dx;
            }
            if (rw->resize_edge & GUI_RESIZE_BOTTOM) {
                new_h = rw->resize_orig_h + dy;
            }

            if (new_w < GUI_RESIZE_MIN_W) {
                if (rw->resize_edge & GUI_RESIZE_LEFT) {
                    /* sol kenardan kucultuyorsak x'i asiri kaymasin diye sabitle */
                    new_x = rw->resize_orig_x + (rw->resize_orig_w - GUI_RESIZE_MIN_W);
                }
                new_w = GUI_RESIZE_MIN_W;
            }
            if (new_h < GUI_RESIZE_MIN_H) {
                new_h = GUI_RESIZE_MIN_H;
            }

            int screen_w_now = (int)graphics_width();
            if (new_x < 0) new_x = 0;
            if (new_x + new_w > screen_w_now) new_w = screen_w_now - new_x;

            rw->x = new_x;
            rw->w = new_w;
            rw->h = new_h;

            gui_invalidate_window(resizing_idx);
        } else {
            rw->resizing = false;
        }
        last_mouse_down = mouse_clicked;
        return;
    }

    if (click_just_pressed) {
        /* ---- Dock tiklama / surukleme baslangici ---- */
        dock_rebuild();
        int dock_slot = dock_hit_test(mouse_x, mouse_y);
        if (dock_slot == 0) {
            g_start_menu_open = !g_start_menu_open;
            g_start_menu_dirty = true;
            if (g_start_menu_open) refresh_start_menu_cache();
            last_mouse_down = mouse_clicked;
            return;
        } else if (dock_slot > 0) {
            dock_slot_t *slot = &g_dock_slots[dock_slot];
            if (slot->pin_idx >= 0) {
                g_drag_source = DRAG_FROM_DOCK;
                g_drag_src_index = slot->pin_idx;
                g_drag_start_x = mouse_x;
                g_drag_start_y = mouse_y;
                g_drag_active = false;
                k_strlcpy(g_drag_label, slot->label, sizeof(g_drag_label));
                k_strlcpy(g_drag_ref, g_dock_pins[slot->pin_idx].ref, sizeof(g_drag_ref));
                k_strlcpy(g_drag_icon_png, slot->icon_png, sizeof(g_drag_icon_png));
                g_drag_icon_bmp = slot->icon_bmp;
            } else {
                dock_activate_slot(dock_slot);
                g_start_menu_open = false;
                g_power_submenu_open = false;
                g_games_submenu_open = false;
                g_start_menu_dirty = true;
            }
            last_mouse_down = mouse_clicked;
            return;
        }

        if (g_start_menu_open) {
            if (handle_power_submenu_click(mouse_x, mouse_y)) {
                last_mouse_down = mouse_clicked;
                return;
            }
            if (handle_games_submenu_click(mouse_x, mouse_y)) {
                last_mouse_down = mouse_clicked;
                return;
            }

            int hit = launchpad_hit_test(mouse_x, mouse_y);
            int games_idx = g_start_menu_cache_count;
            int power_idx = g_start_menu_cache_count + 1;

            if (hit == games_idx) {
                g_games_submenu_open = !g_games_submenu_open;
                if (g_games_submenu_open) g_power_submenu_open = false;
                g_start_menu_dirty = true;
            } else if (hit == power_idx) {
                g_power_submenu_open = !g_power_submenu_open;
                if (g_power_submenu_open) g_games_submenu_open = false;
                g_start_menu_dirty = true;
            } else if (hit >= 0) {
                g_drag_source = DRAG_FROM_STARTMENU;
                g_drag_src_index = hit;
                g_drag_start_x = mouse_x;
                g_drag_start_y = mouse_y;
                g_drag_active = false;
                k_strlcpy(g_drag_label, g_start_menu_cache[hit].display_name, sizeof(g_drag_label));
                k_strlcpy(g_drag_ref, g_start_menu_cache[hit].full_path, sizeof(g_drag_ref));
                get_startmenu_icon_ref(hit, g_drag_icon_png, sizeof(g_drag_icon_png), &g_drag_icon_bmp);
            } else {
                g_start_menu_open = false;
                g_power_submenu_open = false;
                g_games_submenu_open = false;
                g_start_menu_dirty = true;
            }
            last_mouse_down = mouse_clicked;
            return;
        }

        /* ---- Serbest yeniden boyutlandirma -- baslatma (kenara tiklandi mi?) ---- */
        for (int i = window_count - 1; i >= 0; i--) {
            int win_id = z_order[i];
            gui_window_t *rw = &windows[win_id];

            if (g_win_extra[win_id].is_minimized) continue;

            /* KayaOS: ust pencere kenar tutamacini calmasin */
            bool inside_rect = (mouse_x >= rw->x && mouse_x < rw->x + rw->w &&
                                mouse_y >= rw->y && mouse_y < rw->y + rw->h);
            if (g_win_extra[win_id].is_maximized) {   /* maximize'liyken resize yok */
                if (inside_rect) break;
                continue;
            }

            bool near_left   = (mouse_x >= rw->x - GUI_RESIZE_MARGIN && mouse_x <= rw->x + GUI_RESIZE_MARGIN);
            bool near_right  = (mouse_x >= rw->x + rw->w - GUI_RESIZE_MARGIN && mouse_x <= rw->x + rw->w + GUI_RESIZE_MARGIN);
            bool near_bottom = (mouse_y >= rw->y + rw->h - GUI_RESIZE_MARGIN && mouse_y <= rw->y + rw->h + GUI_RESIZE_MARGIN);
            bool within_y    = (mouse_y >= rw->y && mouse_y <= rw->y + rw->h + GUI_RESIZE_MARGIN);
            bool within_x    = (mouse_x >= rw->x - GUI_RESIZE_MARGIN && mouse_x <= rw->x + rw->w + GUI_RESIZE_MARGIN);

            int edge = GUI_RESIZE_NONE;
            if (near_bottom && within_x) edge |= GUI_RESIZE_BOTTOM;
            if (near_left && within_y)   edge |= GUI_RESIZE_LEFT;
            if (near_right && within_y)  edge |= GUI_RESIZE_RIGHT;

            if (edge != GUI_RESIZE_NONE) {
                bring_to_front(i);
                rw->resizing = true;
                rw->resize_edge = edge;
                rw->resize_start_mouse_x = mouse_x;
                rw->resize_start_mouse_y = mouse_y;
                rw->resize_orig_x = rw->x;
                rw->resize_orig_y = rw->y;
                rw->resize_orig_w = rw->w;
                rw->resize_orig_h = rw->h;
                last_mouse_down = mouse_clicked;
                return;
            }

            if (inside_rect) break;   /* bu pencere imlecin altinda: altindakilere bakma */
        }

        for (int i = window_count - 1; i >= 0; i--) {
            int win_id = z_order[i];
            gui_window_t *win = &windows[win_id];

            if (g_win_extra[win_id].is_minimized) continue;

            if (mouse_x >= win->x && mouse_x < win->x + win->w &&
                mouse_y >= win->y && mouse_y < win->y + win->h) {

                bring_to_front(i);

                if (mouse_y < win->y + GUI_TITLEBAR_HEIGHT) {
                    int ctrl = window_ctrl_hit(win->x, win->y, win->w, mouse_x, mouse_y);

                    if (ctrl == 3) {
                        close_window(win_id);
                    } else if (ctrl == 1) {
                        g_win_extra[win_id].is_minimized = true;
                    } else if (ctrl == 2) {
                        toggle_maximize_window(win_id);
                    } else {
                        /* Maximize/snap durumundaki bir pencere de artik
                         * suruklenebilir -- once normal boyutuna doner
                         * (standart "surukleyerek geri al" davranisi). */
                        if (g_win_extra[win_id].is_maximized || g_win_extra[win_id].is_snapped) {
                            unsnap_for_drag(win_id, mouse_x, mouse_y);
                        } else {
                            win->drag_off_x = mouse_x - win->x;
                            win->drag_off_y = mouse_y - win->y;
                        }
                        win->dragging = true;
                    }
                } else {
                    int rel_x = mouse_x - win->x;
                    int rel_y = mouse_y - (win->y + GUI_TITLEBAR_HEIGHT + 1);

                    if (g_mouse_callbacks[win_id] != NULL) {
                        g_mouse_callbacks[win_id](win_id, rel_x, rel_y, 0x01);
                    }

                    fm_handle_mouse(win_id, rel_x, rel_y, 0x01);
                    notepad_handle_mouse(win_id, rel_x, rel_y, 0x01);
                }
                break;
            }
        }
    }

    last_mouse_down = mouse_clicked;
}

void draw_statusbar(void) {
    if (g_taskbar_position == GUI_TASKBAR_BOTTOM) return;
    int w = (int)graphics_width();
    int h = (int)graphics_height();
    int bar_y = h - GUI_STATUSBAR_HEIGHT;
    graphics_fill_rect(0, bar_y, w, 1, COLOR_BORDER_SUBTLE);
}

void draw_xbar(void) {
    int w = (int)graphics_width();
    int bar_y = GUI_STATUSBAR_HEIGHT - 1; 
    graphics_fill_rect(0, bar_y, w, 1, COLOR_BORDER_SUBTLE);
}

int opa_window_create(const char *title, int custom_w, int custom_h, gui_draw_cb_t draw_cb) {
    if (window_count >= GUI_MAX_WINDOWS) {
        gui_notify("Pencere limiti doldu!");
        return -1;
    }

    int idx = -1;
    for (int i = 0; i < GUI_MAX_WINDOWS; i++) {
        if (!windows[i].open) { idx = i; break; }
    }
    if (idx < 0) return -1;

    int screen_w = (int)graphics_width();
    int screen_h = (int)graphics_height();

    int win_w = (custom_w > 0) ? custom_w : 400;
    int win_h = (custom_h > 0) ? custom_h : 280;

    int cascade = (window_count % GUI_MAX_WINDOWS) * 20;

    windows[idx].x = screen_w / 2 - win_w / 2 + cascade;
    windows[idx].y = screen_h / 2 - win_h / 2 + cascade;
    windows[idx].w = win_w;
    windows[idx].h = win_h;
    windows[idx].open = true;
	/* Yeni pencere açılırken: */
    windows[idx].dragging = false;
    windows[idx].is_app = true;
    windows[idx].draw_cb = draw_cb;
    windows[idx].user_data = NULL;
    windows[idx].resizing = false;
    windows[idx].resize_edge = GUI_RESIZE_NONE;
    set_title(&windows[idx], (title != 0) ? title : "OPA App");

    g_win_extra[idx].is_minimized = false;
    g_win_extra[idx].is_maximized = false;
    g_win_extra[idx].is_snapped = false;
    g_win_extra[idx].animating = true;
    g_win_extra[idx].anim_progress = 20;

    g_win_chrome[idx].init = false;
    g_win_chrome[idx].chrome_dirty = true;

    z_order[window_count] = idx;
    window_count++;
    bring_to_front(window_count - 1);

    return idx;
}

static void draw_snap_preview(void) {
    if (g_snap_preview == GUI_SNAP_NONE) return;

    int screen_w = (int)graphics_width();
    int screen_h = (int)graphics_height();
    int top = gui_workspace_top();
    int reserved_bottom = (g_taskbar_position == GUI_TASKBAR_BOTTOM)
        ? (GUI_DOCK_BAR_H + GUI_DOCK_MARGIN * 2) : 0;
    int usable_h = screen_h - top - reserved_bottom;
    int half_w = screen_w / 2;
    int x = (g_snap_preview == GUI_SNAP_LEFT) ? 0 : (screen_w - half_w);

    fill_rounded_rect_alpha(x + 6, top + 6, half_w - 12, usable_h - 12, 12, COLOR_ACCENT_BLUE, 70);
    graphics_draw_rounded_rect(x + 6, top + 6, half_w - 12, usable_h - 12, 12, COLOR_ACCENT_GLOW);
}

void gui_draw(void) {
    if (!graphics_available()) {
        return;
    }
    {
        static uint32_t last_ms = 0;
        uint32_t now_ms = kclock_ms();
        uint32_t dt = now_ms - last_ms;
        last_ms = now_ms;
        if (dt > 32) dt = 16;     /* uzun bosluk / ilk kare: animasyon sicramasin */
        g_frame_dt_ms = dt;
    }
    draw_wallpaper();
    draw_statusbar();
    draw_xbar();
    draw_windows(g_mouse_x, g_mouse_y);
    draw_snap_preview();
    draw_dock(g_mouse_x, g_mouse_y);
    draw_start_menu(g_mouse_x, g_mouse_y);
    draw_notification();
    draw_drag_ghost();
    ctx_menu_draw(g_mouse_x, g_mouse_y);
    draw_cursor(g_mouse_x, g_mouse_y, g_mouse_down);
    graphics_present();
}