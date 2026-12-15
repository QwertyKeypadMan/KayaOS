#ifndef KAYA_LIBKAYA_H
#define KAYA_LIBKAYA_H

/* ==============================================================================
 * libkaya -- KayaOS Ring3 kullanici kutuphanesi
 * ------------------------------------------------------------------------------
 * KayaOS syscall ABI'si (int 0x80):
 *   eax == 1          -> SYS_EXIT, ebx = cikis kodu
 *   aksi halde        -> sys_invoke(handle=eax, action=ebx, arg=ecx)
 *
 * NOT: eax==1 SYS_EXIT icin ayrildigindan, kullanici modunda surec
 * nesnesi HANDLE_PROCESS_USER (4) ile cagrilir. Cekirdek 1 ve 4'u ayni
 * surec nesnesine yonlendirir.
 * ============================================================================== */

#include <stdint.h>
#include <stddef.h>

/* ABI yapilarini cekirdekle birebir ayni tutmak icin ortak basligi kullaniyoruz. */
#include "kernel/process.h"
#include "kernel/kwin.h"

/* --- Handle / action sabitleri (src/kernel/syscalls.c ile ayni) --- */
#define KAYA_HANDLE_SYSTEM        0u
#define KAYA_HANDLE_PROCESS       4u   /* 1 SYS_EXIT icin ayrilmistir */
#define KAYA_HANDLE_CONSOLE       2u
#define KAYA_HANDLE_RAMFS         3u

#define KAYA_SYS_GET_STATS        101u
#define KAYA_SYS_GET_TIME         102u
#define KAYA_SYS_SLEEP_MS         103u

#define KAYA_PROC_GET_LIST        201u
#define KAYA_PROC_CONTROL         202u

#define KAYA_CON_WRITE_TEXT       301u
#define KAYA_CON_DRAW_TEXT        302u
#define KAYA_CON_CLEAR            303u
#define KAYA_CON_SET_CURSOR       304u
#define KAYA_CON_PRINT_LINE       305u

#define KAYA_FS_OPEN              401u
#define KAYA_FS_READ              402u
#define KAYA_FS_WRITE             403u
#define KAYA_FS_SEEK              404u
#define KAYA_FS_CLOSE             405u

/* --- open() bayraklari (cekirdegin newlib fcntl degerleriyle ayni) --- */
#define KAYA_O_RDONLY             0x0000
#define KAYA_O_WRONLY             0x0001
#define KAYA_O_RDWR               0x0002
#define KAYA_O_APPEND             0x0008
#define KAYA_O_CREAT              0x0200
#define KAYA_O_TRUNC              0x0400

/* --- lseek whence --- */
#define KAYA_SEEK_SET             0
#define KAYA_SEEK_CUR             1
#define KAYA_SEEK_END             2

/* --- Syscall mesaj yapilari --- */
typedef struct {
    const char *text;
    int x;
    int y;
    unsigned int color;
} kaya_draw_text_t;

typedef struct {
    int x;
    int y;
} kaya_cursor_t;

typedef struct {
    const char *name;
    int flags;
} kaya_fs_open_t;

typedef struct {
    int fd;
    char *buffer;
    size_t length;
} kaya_fs_io_t;

typedef struct {
    process_info_t *user_buf;
    uint32_t max_count;
} kaya_proc_list_t;

/* gettimeofday ABI'si: iki adet 32-bit alan (newlib struct timeval). */
typedef struct {
    int32_t tv_sec;
    int32_t tv_usec;
} kaya_timeval_t;

/* --- Dusuk seviye --- */
int kaya_syscall(uint32_t handle, uint32_t action, void *arg);
void kaya_exit(int code) __attribute__((noreturn));

/* --- Konsol --- */
int kaya_print(const char *s);
int kaya_printn(const char *s, int len);
int kaya_printf(const char *fmt, ...);
int kaya_snprintf(char *buf, int cap, const char *fmt, ...);
int kaya_vsnprintf(char *buf, int cap, const char *fmt, __builtin_va_list ap);
void kaya_move_to(int x, int y);
void kaya_clear(void);
int kaya_draw_text(int x, int y, const char *text, unsigned int color);
int kaya_print_line(const char *text);

/* --- Sistem / surec --- */
int kaya_get_stats(system_stats_t *out);
int kaya_get_time(kaya_timeval_t *out);
int kaya_get_process_list(process_info_t *buf, uint32_t max_count);
void kaya_sleep_ms(uint32_t ms);

/* --- Pencere (M3) --- */
int kaya_win_create(const char *title, int width, int height);
int kaya_win_destroy(int win);
int kaya_win_set_title(int win, const char *title);
int kaya_win_begin(int win);
int kaya_win_rect(int win, int x, int y, int w, int h, unsigned int color);
int kaya_win_text(int win, int x, int y, const char *text,
                  unsigned int color, unsigned int bg, int scale);
int kaya_win_end(int win);
int kaya_win_poll(int win, kwin_event_t *event);
int kaya_win_alive(int win);

/* --- M4: cizim altyapisi ------------------------------------------------- */
/* FreeType destekli yazi (cekirdekte ui_draw_text). font_size_x10 = 140 ->
 * 14.0 piksel. FreeType fontu yoksa cekirdek 8x8 fonta duser. */
int kaya_win_text_ft(int win, int x, int y, const char *text,
                     unsigned int color, unsigned int bg, int font_size_x10);
/* Metnin gercek piksel genisligi (freeType varsa onunla). */
int kaya_win_text_ft_width(const char *text, int font_size_x10);
int kaya_win_line(int win, int x0, int y0, int x1, int y1, unsigned int color);
/* Ham piksel tamponu gonderir (w*h, 0x00RRGGBB). Tampon syscall aninda
 * cekirdege kopyalanir. Kare icinde en fazla bir canvas yuzeyi olabilir. */
int kaya_win_pixels(int win, int x, int y, int w, int h, const uint32_t *pixels);

/* --- M4: yazilim piksel canvas'i (kullanici tarafi) ----------------------
 * Tampon uygulama tarafindan saglanir (ornegin static uint32_t dizi).
 * Cizimler once burada yapilir, sonra kaya_canvas_present() ile pencereye
 * tek syscall'da gonderilir. Renkler 0x00RRGGBB'dir. */
typedef struct {
    int w;
    int h;
    uint32_t *px;   /* w*h adet piksel, satirlar ardisik */
} kaya_canvas_t;

uint32_t kaya_rgb(uint8_t r, uint8_t g, uint8_t b);
void kaya_canvas_init(kaya_canvas_t *c, int w, int h, uint32_t *buffer);
void kaya_canvas_clear(kaya_canvas_t *c, unsigned int color);
void kaya_canvas_put(kaya_canvas_t *c, int x, int y, unsigned int color);
unsigned int kaya_canvas_get(const kaya_canvas_t *c, int x, int y);
void kaya_canvas_fill_rect(kaya_canvas_t *c, int x, int y, int w, int h,
                           unsigned int color);
void kaya_canvas_frame_rect(kaya_canvas_t *c, int x, int y, int w, int h,
                            unsigned int color);
void kaya_canvas_hline(kaya_canvas_t *c, int x, int y, int w, unsigned int color);
void kaya_canvas_vline(kaya_canvas_t *c, int x, int y, int h, unsigned int color);
void kaya_canvas_line(kaya_canvas_t *c, int x0, int y0, int x1, int y1,
                      unsigned int color);
void kaya_canvas_circle(kaya_canvas_t *c, int cx, int cy, int r,
                        unsigned int color);
void kaya_canvas_fill_circle(kaya_canvas_t *c, int cx, int cy, int r,
                             unsigned int color);
/* Dikey dogrusal gradyan (ust -> alt). */
void kaya_canvas_gradient_v(kaya_canvas_t *c, int x, int y, int w, int h,
                            unsigned int top, unsigned int bottom);
/* src'yi dst'ye (dx,dy) noktasina kopyalar (kirpar). */
void kaya_canvas_blit(kaya_canvas_t *dst, int dx, int dy,
                      const kaya_canvas_t *src);
/* 8x8 bitmap yazi. scale 1..4. */
void kaya_canvas_text(kaya_canvas_t *c, int x, int y, const char *text,
                      unsigned int fg, unsigned int bg, int scale);
/* Canvas'i pencerenin (x,y) konumuna gonderir. */
int kaya_canvas_present(int win, const kaya_canvas_t *c, int x, int y);

/* --- Dosya sistemi (RAMFS) --- */
int kaya_open(const char *name, int flags);
int kaya_read(int fd, void *buf, int len);
int kaya_write(int fd, const void *buf, int len);
int kaya_close(int fd);
int kaya_seek(int fd, int offset, int whence);

/* --- Yardimcilar --- */
size_t kaya_strlen(const char *s);
void *kaya_memcpy(void *dst, const void *src, size_t n);
void *kaya_memset(void *dst, int c, size_t n);
char *kaya_utoa(uint32_t v, char *out);
char *kaya_xtoa(uint32_t v, char *out);

#endif /* KAYA_LIBKAYA_H */
