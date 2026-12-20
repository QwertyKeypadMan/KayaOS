#ifndef KAYA_KCOMPAT_H
#define KAYA_KCOMPAT_H

/* ==============================================================================
 * kcompat -- cekirdek uygulamalarinin Ring3 .kapp olarak derlenmesi icin
 * ince uyumluluk katmani.
 * ------------------------------------------------------------------------------
 * Amac: src/kernel icindeki uygulamalarin kullandigi kernel API'lerini
 * (ramfs_*, gui_*, graphics_*, ui_draw_text, k_str*, audio_*, net, ...)
 * libkaya syscall'lari uzerinden ayni isim ve davranisla sunmak.
 *
 * Bu ilk surum kterm.c'nin ihtiyac duydugu yuzeyi kapsar; ileride toplu
 * kapp donusumu icin genisletilecektir.
 * ============================================================================== */
#include "kaya/libkaya.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* --- kstring ------------------------------------------------------------- */
size_t k_strlen(const char *s);
size_t k_strlcpy(char *dst, const char *src, size_t cap);
size_t k_strlcat(char *dst, const char *src, size_t cap);
bool k_streq(const char *a, const char *b);
int k_strncmp(const char *a, const char *b, size_t n);
bool k_isspace(char c);
void *k_memcpy(void *dst, const void *src, size_t n);
void *k_memset(void *dst, int c, size_t n);

/* --- Renk / cizim -------------------------------------------------------- */
uint32_t graphics_rgb(uint8_t r, uint8_t g, uint8_t b);
void graphics_fill_rect(int x, int y, int w, int h, uint32_t color);
void graphics_draw_rounded_rect(int x, int y, int w, int h, int r, uint32_t color);
void fill_rounded_rect_alpha(int x, int y, int w, int h, int r,
                             uint32_t color, uint8_t alpha);
int graphics_width(void);
int graphics_height(void);
void graphics_present(void);
/* Cekirdekteki PNG onbellegi uzerinden varlik cizimi (gui.c). */
int gui_draw_png(const char *asset_name, int dest_x, int dest_y);

/* --- GUI / pencere ------------------------------------------------------- */
typedef struct gui_window gui_window_t;
typedef void (*gui_draw_cb_t)(gui_window_t *win, int cx, int cy, int cw, int ch);
typedef void (*gui_key_cb_t)(int win, char ch, uint8_t scancode);
typedef void (*gui_close_cb_t)(int win);
typedef void (*gui_mouse_cb_t)(int win, int x, int y, uint8_t buttons);
typedef void (*gui_wheel_cb_t)(int win, int x, int y, int delta);

int opa_window_create(const char *title, int custom_w, int custom_h,
                      gui_draw_cb_t draw_cb);
void gui_set_key_callback(int win, gui_key_cb_t cb);
void gui_set_close_callback(int win, gui_close_cb_t cb);
void gui_set_mouse_callback(int win, gui_mouse_cb_t cb);
void gui_set_wheel_callback(int win, gui_wheel_cb_t cb);
int close_window(int win);
/* Acik pencerenin guncel icerik alani genislik/yuksekligi (kernel gui.c
 * gui_window_content_size ile ayni sozlesme). */
int gui_window_content_size(int win_id, int *out_w, int *out_h);
void ui_draw_text(const char *text, int x, int y, uint32_t fg, uint32_t bg,
                  float font_size);
void gui_notify(const char *text);
/* Cekirdek icindeki notepad uygulamasini acar (kopru syscall). */
void notepad_open(const char *path);

/* kterm dongusu: olaylari isler ve bir kare cizer. 0 = pencere kapandi. */
int kcompat_pump(void);
void kcompat_shutdown(void);
/* Cekirdek gui.c, filemanager penceresi icin fare olayini hem kayitli
 * callback'e hem de dogrudan fm_handle_mouse'a verir. Ayni davranisi
 * korumak icin olay basina tekrar sayisi (varsayilan 1). */
void kcompat_set_mouse_repeat(int count);

/* --- Zaman --------------------------------------------------------------- */
uint32_t kclock_ms(void);
void apic_delay_ms(uint32_t ms);

/* --- Cekirdek panic / guc ------------------------------------------------- */
void kernel_panic(const char *reason);
void kcompat_reboot(void);
void kcompat_halt(const char *reason);
void outb(uint16_t port, uint8_t value);

/* --- RAMFS --------------------------------------------------------------- */
#define RAMFS_MAX_NODES 128
#define RAMFS_NAME_MAX 31
#define RAMFS_FILE_CAPACITY 131072

#define RAMFS_ERR_NOT_FOUND -1
#define RAMFS_ERR_EXISTS -2
#define RAMFS_ERR_FULL -3
#define RAMFS_ERR_BAD_NAME -4
#define RAMFS_ERR_NOT_DIR -5
#define RAMFS_ERR_IS_DIR -6
#define RAMFS_ERR_NOT_EMPTY -7
#define RAMFS_ERR_TOO_BIG -8
#define RAMFS_ERR_ROOT -9

typedef enum {
    RAMFS_NODE_FILE = 1,
    RAMFS_NODE_DIR = 2
} ramfs_node_type_t;

/* data alani burada isaretcidir: dosya icerigi kapp tarafinda talep
 * uzerine okunur. kterm.c yalnizca node->data[offset] kullanir. */
typedef struct {
    bool used;
    ramfs_node_type_t type;
    char name[RAMFS_NAME_MAX + 1];
    int parent;
    int first_child;
    int next_sibling;
    size_t size;
    char *data;
} ramfs_node_t;

void ramfs_init(void);
int ramfs_root(void);
const ramfs_node_t *ramfs_get(int node_id);
/* Dosya icerigini talep uzerine kapp bellegine okur (cat/run icin). */
int ramfs_load_file(int node_id);
/* Cekirdek RAMFS'ini yeniden tarar (baska uygulama degistirdiyse).
 * keep_path verilirse o yolun yeni dugum kimligini dondurur. */
int ramfs_refresh(const char *keep_path);
int ramfs_resolve(int cwd, const char *path);
int ramfs_mkdir(int cwd, const char *path);
int ramfs_touch(int cwd, const char *path);
int ramfs_write_file(int cwd, const char *path, const char *data, bool append);
int ramfs_remove(int cwd, const char *path);
int ramfs_find_child(int parent, const char *name);
size_t ramfs_used_nodes(void);
size_t ramfs_total_nodes(void);
size_t ramfs_used_bytes(void);
size_t ramfs_total_bytes(void);
const char *ramfs_error(int error);

/* --- Uygulama baslatma --------------------------------------------------- */
int run_kapp_from_ramfs_args(const char *filename, const char *args);
int run_elf_from_ramfs(const char *filename);

/* --- Zip (kernel kzip koprusu) ------------------------------------------- */
/* zip_path'teki .zip dosyasini ayni dizinde dest_name klasorune cikartir.
 * Donus: cikarilan dosya sayisi (>=0) veya negatif hata.
 * skipped: desteklenmeyen girdi sayisi (NULL olabilir). */
int kzip_extract_path(const char *zip_path, const char *dest_name, int *skipped);

/* --- Ses (AC97) ---------------------------------------------------------- */
typedef struct {
    bool present;
    bool playing;
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t nambar;
    uint16_t nabmbar;
    uint32_t sample_rate;
    uint8_t master_volume;
    uint8_t pcm_volume;
    bool vra_supported;
    uint32_t queued_bytes;
    uint32_t total_samples_played;
} ac97_info_t;

bool ac97_is_present(void);
void ac97_get_info(ac97_info_t *out_info);
void audio_beep(uint32_t freq_hz, uint32_t duration_ms, uint8_t volume_pct);
void audio_set_volume(uint8_t master_pct, uint8_t pcm_pct);
bool audio_play_wav_file(const char *path);
void audio_stop(void);

/* --- Ag (nettest icin TCP) ---------------------------------------------- */
#define AF_INET     2
#define SOCK_STREAM 1
#define IPPROTO_TCP 6

struct in_addr {
    uint32_t s_addr;
};

struct sockaddr {
    uint16_t sa_family;
    char sa_data[14];
};

struct sockaddr_in {
    uint16_t sin_family;
    uint16_t sin_port;
    struct in_addr sin_addr;
    char sin_zero[8];
};

int k_socket(int domain, int type, int protocol);
int k_connect(int sockfd, const struct sockaddr *addr, uint32_t addrlen);
int k_send(int sockfd, const void *buf, size_t len, int flags);
int k_recv(int sockfd, void *buf, size_t len, int flags);
int k_close_socket(int sockfd);

#endif /* KAYA_KCOMPAT_H */
