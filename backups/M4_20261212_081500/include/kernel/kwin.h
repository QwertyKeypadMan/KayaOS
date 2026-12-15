#ifndef KERNEL_KWIN_H
#define KERNEL_KWIN_H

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

/* Olay turleri */
#define KWIN_EV_NONE           0
#define KWIN_EV_KEY            1
#define KWIN_EV_MOUSE          2
#define KWIN_EV_CLOSE          3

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

typedef struct {
    int type;        /* KWIN_EV_* */
    int ch;          /* tus karakteri (KEY) */
    int scancode;    /* ham scancode (KEY) */
    int x;           /* icerik-goreli fare x (MOUSE) */
    int y;           /* icerik-goreli fare y (MOUSE) */
    int buttons;     /* 1=sol, 2=sag (MOUSE) */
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
int  kwin_end(int win);
int  kwin_poll(int win, kwin_event_t *out);
int  kwin_alive(int win);

/* Sahibi sonlanan surecin pencerelerini kapatir (process_exit/reaper). */
void kwin_close_owner(uint32_t pid);

#endif /* KERNEL_KWIN_H */
