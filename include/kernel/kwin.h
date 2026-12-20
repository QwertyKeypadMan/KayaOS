#ifndef KERNEL_KWIN_H
#define KERNEL_KWIN_H

#include <stdbool.h>
#include <stdint.h>

/* ==============================================================================
 * KayaOS Ring3 Pencere (kwin) -- M3
 * ------------------------------------------------------------------------------
 * Bir .kapp uygulamasi bu API ile kendi penceresini acar, kare tabanli
 * dikdortgen/yazi cizimi yapar ve klavye/fare olaylarini alir.
 *
 * Syscall sozlesmesi (int 0x80):
 *   eax = HANDLE_WINDOW (5), ebx = WIN_ACT_*, ecx = arg pointer
 * ============================================================================== */

#define HANDLE_WINDOW          5u

#define WIN_ACT_CREATE         501u
#define WIN_ACT_DESTROY        502u
#define WIN_ACT_SET_TITLE      503u
#define WIN_ACT_BEGIN          504u
#define WIN_ACT_RECT           505u
#define WIN_ACT_TEXT           506u
#define WIN_ACT_END            507u
#define WIN_ACT_POLL_EVENT     508u
#define WIN_ACT_ALIVE          509u
/* M4: cizim altyapisi genisletmesi */
#define WIN_ACT_PIXELS         510u   /* piksel tamponu (canvas) gonder */
#define WIN_ACT_TEXT_FT        511u   /* FreeType/ui_draw_text ile yazi */
#define WIN_ACT_LINE           512u
#define WIN_ACT_TEXT_FT_WIDTH  513u   /* metin genisligi olcumu */
/* M9: filemanager.kapp icin zengin cizim / kopru eylemleri */
#define WIN_ACT_PNG            514u   /* PNG varligini ciz (gui_draw_png) */
#define WIN_ACT_ROUND          515u   /* graphics_draw_rounded_rect (dolu) */
#define WIN_ACT_ROUND_ALPHA    516u   /* fill_rounded_rect_alpha */
#define WIN_ACT_NOTIFY         517u   /* gui_notify (anlik, op degil) */
#define WIN_ACT_OPEN_NOTEPAD   518u   /* notepad_open (anlik, op degil) */
#define WIN_ACT_GET_SIZE       519u   /* guncel icerik alani boyutu */

/* Olay turleri */
#define KWIN_EV_NONE           0
#define KWIN_EV_KEY            1
#define KWIN_EV_MOUSE          2   /* tik / buton olayi */
#define KWIN_EV_CLOSE          3
/* M5: zengin girdi */
#define KWIN_EV_MOUSE_MOVE     4   /* imlec hareketi (icerik-goreli) */
#define KWIN_EV_FOCUS          5   /* x=1 odak kazanildi, x=0 kaybedildi */
#define KWIN_EV_WHEEL          6   /* tekerlek: wheel=+1 yukari, -1 asagi */

/* M5: tus olayi modifier bitleri */
#define KWIN_MOD_SHIFT         0x01
#define KWIN_MOD_CTRL          0x02
#define KWIN_MOD_ALT           0x04
#define KWIN_MOD_CAPS          0x08

/* Syscall argüman yapilari (kullanici ve cekirdek ayni tanimi kullanir) */
typedef struct {
    const char *title;
    int width;
    int height;
} kwin_create_t;

typedef struct {
    int win;
} kwin_win_t;

typedef struct {
    int win;
    const char *title;
} kwin_title_t;

typedef struct {
    int win;
    int x;
    int y;
    int w;
    int h;
    uint32_t color;
} kwin_rect_t;

typedef struct {
    int win;
    int x;
    int y;
    const char *text;
    uint32_t color;
    uint32_t bg;
    int scale;
} kwin_text_t;

/* M4: canvas (piksel tamponu). pixels = w*h adet 0x00RRGGBB, satirlar
 * ardisik. Tampon syscall aninda cekirdege kopyalanir; kullanici bellegi
 * sonradan serbest birakilabilir. */
typedef struct {
    int win;
    int x;
    int y;
    int w;
    int h;
    const uint32_t *pixels;
} kwin_pixels_t;

/* M4: FreeType (ui_draw_text) ile yazi. size_x10 = 140 -> 14.0 px. */
typedef struct {
    int win;
    int x;
    int y;
    const char *text;
    uint32_t color;
    uint32_t bg;        /* FT yolunda kullanilmaz; 8x8 geri dususte zemin */
    int size_x10;
} kwin_text_ft_t;

typedef struct {
    int win;
    int x0, y0;
    int x1, y1;
    uint32_t color;
} kwin_line_t;

typedef struct {
    const char *text;
    int size_x10;
} kwin_text_width_t;

/* M9: PNG varlik cizimi. asset = "folder.png" gibi varlik adi; op listesine
 * kopyalanir, compose aninda gui_draw_png ile cizilir. */
typedef struct {
    int win;
    int x;
    int y;
    const char *asset;
} kwin_png_t;

/* M9: yuvarlatilmis dikdortgen. alpha < 0 ise dolu cizim
 * (graphics_draw_rounded_rect), aksi halde alfa karisimli
 * (fill_rounded_rect_alpha). */
typedef struct {
    int win;
    int x;
    int y;
    int w;
    int h;
    int radius;
    uint32_t color;
    int alpha;
} kwin_round_t;

typedef struct {
    int win;
    int w;
    int h;
} kwin_size_t;

typedef struct {
    int type;        /* KWIN_EV_* */
    int ch;          /* tus karakteri (KEY; basili/birakilan ayni) */
    int scancode;    /* ham scancode (KEY) */
    int x;           /* icerik-goreli fare x (MOUSE) */
    int y;           /* icerik-goreli fare y (MOUSE) */
    int buttons;     /* 1=sol, 2=sag (MOUSE) */
    /* M5: KEY icin basma/birakma ve modifier'lar; MOUSE_MOVE icin de
     * buttons anlamli. Eski alanlarin sonuna eklendi. */
    int pressed;     /* KEY: 1 basildi, 0 birakildi */
    int mods;        /* KWIN_MOD_* bit maskesi */
    int wheel;       /* WHEEL: +1 yukari, -1 asagi */
} kwin_event_t;

typedef struct {
    int win;
    kwin_event_t *event;
} kwin_poll_t;

/* --- Cekirdek ici API (kwin.c) --- */
int  kwin_create(const char *title, int width, int height);
int  kwin_destroy(int win);
int  kwin_set_title(int win, const char *title);
int  kwin_begin(int win);
int  kwin_rect(int win, int x, int y, int w, int h, uint32_t color);
int  kwin_text(int win, int x, int y, const char *text,
               uint32_t color, uint32_t bg, int scale);
int  kwin_pixels(int win, int x, int y, int w, int h, const uint32_t *pixels);
int  kwin_text_ft(int win, int x, int y, const char *text,
                  uint32_t color, uint32_t bg, int size_x10);
int  kwin_line(int win, int x0, int y0, int x1, int y1, uint32_t color);
int  kwin_text_ft_width(const char *text, int size_x10);
/* M9 */
int  kwin_png(int win, int x, int y, const char *asset);
int  kwin_round(int win, int x, int y, int w, int h, int radius, uint32_t color);
int  kwin_round_alpha(int win, int x, int y, int w, int h, int radius,
                      uint32_t color, int alpha);
int  kwin_notify(const char *text);
int  kwin_open_notepad(const char *path);
int  kwin_end(int win);
int  kwin_poll(int win, kwin_event_t *out);
int  kwin_alive(int win);
int  kwin_get_size(int win, int *out_w, int *out_h);

/* Bir GUI penceresinin Ring3 (.kapp / kwin) penceresi olup olmadigini dondurur.
 * Dock, .kapp pinlerini yalnizca kapp pencereleriyle eslestirir. */
bool kwin_is_kapp_gui_window(int gui_win_id);

/* Sahibi sonlanan surecin pencerelerini kapatir (process_exit/reaper). */
void kwin_close_owner(uint32_t pid);

#endif /* KERNEL_KWIN_H */
