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
/* M8b: kterm.kapp birebir terminal icin ek nesneler. */
#define KAYA_HANDLE_AUDIO         6u
#define KAYA_HANDLE_NET           7u

#define KAYA_SYS_GET_STATS        101u
#define KAYA_SYS_GET_TIME         102u
#define KAYA_SYS_SLEEP_MS         103u
#define KAYA_SYS_GET_ARGS         104u   /* M5: baslatma komut satiri */
#define KAYA_SYS_GET_PID          105u   /* M5: cagiran surecin PID'si */
#define KAYA_SYS_BRK              106u   /* M6: program break (heap) */
#define KAYA_SYS_MMAP             107u   /* M6: anonim mmap */
#define KAYA_SYS_MUNMAP           108u   /* M6: mmap geri alma */
#define KAYA_SYS_MEM_INFO         109u   /* M6: bellek yerlesimi */
/* M7: paylasimli bellek + vm istatistikleri. */
#define KAYA_SYS_SHM_CREATE       110u
#define KAYA_SYS_SHM_OPEN         111u
#define KAYA_SYS_SHM_MAP          112u
#define KAYA_SYS_SHM_UNMAP        113u
#define KAYA_SYS_SHM_DESTROY      114u
#define KAYA_SYS_VM_STATS         115u
/* M8b: kterm.kapp birebir terminal servisleri. */
#define KAYA_SYS_UPTIME_MS        116u
#define KAYA_SYS_RUN_ELF          117u
#define KAYA_SYS_POWER            118u

#define KAYA_PROC_GET_LIST        201u
#define KAYA_PROC_CONTROL         202u
#define KAYA_PROC_SPAWN           203u   /* M5: .kapp baslat */
#define KAYA_PROC_WAIT            204u   /* M5: cocuk cikis kodu */

#define KAYA_CON_WRITE_TEXT       301u
#define KAYA_CON_DRAW_TEXT        302u
#define KAYA_CON_CLEAR            303u
#define KAYA_CON_SET_CURSOR       304u
#define KAYA_CON_PRINT_LINE       305u
#define KAYA_CON_SERIAL_LOG       306u   /* M5: seri porta teshis satiri */

#define KAYA_FS_OPEN              401u
#define KAYA_FS_READ              402u
#define KAYA_FS_WRITE             403u
#define KAYA_FS_SEEK              404u
#define KAYA_FS_CLOSE             405u
#define KAYA_FS_STAT              406u   /* M5 */
#define KAYA_FS_LIST              407u   /* M5: dizin listesi (index ile) */
#define KAYA_FS_MKDIR             408u   /* M8: dizin olustur */
#define KAYA_FS_REMOVE            409u   /* M8: dosya/dizin sil */
#define KAYA_FS_INFO              410u   /* M8b: RAMFS istatistikleri */
#define KAYA_FS_UNZIP             411u   /* M9: zip'i RAMFS'e cikart */

/* M8b: ses action'lari. */
#define KAYA_AUDIO_INFO           601u
#define KAYA_AUDIO_BEEP           602u
#define KAYA_AUDIO_PLAY           603u
#define KAYA_AUDIO_SET_VOLUME     604u
#define KAYA_AUDIO_STOP           605u

/* M8b: TCP action'lari (nettest). */
#define KAYA_NET_SOCKET           701u
#define KAYA_NET_CONNECT          702u
#define KAYA_NET_SEND             703u
#define KAYA_NET_RECV             704u
#define KAYA_NET_CLOSE            705u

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

/* M9: zip cikartma mesaji (FS_ACT_UNZIP ile ayni duzen). */
typedef struct {
    const char *zip_path;
    const char *dest_name;
    int *skipped;
} kaya_fs_unzip_t;

int kaya_fs_unzip(const char *zip_path, const char *dest_name, int *skipped);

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

/* M5: runtime mesajlari */
typedef struct {
    char *buf;
    int cap;
} kaya_args_t;

typedef struct {
    const char *path;
    const char *args;
} kaya_spawn_t;

typedef struct {
    uint32_t pid;
    int *code;
} kaya_wait_t;

/* M6: bellek mesajlari (cekirdek syscalls.c ile ayni duzen). */
#define KAYA_MAP_ANON             0x1u

typedef struct {
    uint32_t new_brk;      /* 0 = sorgu */
} kaya_brk_t;

typedef struct {
    uint32_t size;
    uint32_t flags;        /* 0 veya KAYA_MAP_ANON */
} kaya_mmap_t;

typedef struct {
    uint32_t addr;
    uint32_t size;
} kaya_munmap_t;

typedef struct {
    uint32_t heap_start;
    uint32_t heap_brk;
    uint32_t heap_limit;
    uint32_t mmap_top;
    uint32_t mmap_bytes;
    uint32_t user_pages;
} kaya_mem_info_t;

/* M7: paylasimli bellek mesajlari ve vm istatistikleri. */
typedef struct {
    const char *name;
    uint32_t size;
} kaya_shm_create_t;

typedef struct {
    const char *name;
} kaya_shm_open_t;

typedef struct {
    uint32_t id;
} kaya_shm_id_t;

typedef struct {
    uint32_t addr;
    uint32_t size;
} kaya_shm_unmap_t;

typedef struct {
    uint32_t user_pages;
    uint32_t demand_faults;
    uint32_t demand_pages;
    uint32_t vma_count;
    uint32_t mmap_bytes;
    uint32_t shm_objects;
    uint32_t shm_mappings;
} kaya_vm_stats_t;

/* Kullanici yigini / guard page yerlesimi (M7). */
#define KAYA_USER_STACK_TOP     0x0FF00000u
#define KAYA_USER_STACK_BOTTOM  0x0FEC0000u
#define KAYA_USER_STACK_GUARD   0x0FEBF000u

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
/* Guncel pencere icerik alani boyutu (maximize/snap/resize sonrasi guncel). */
int kaya_win_get_size(int win, int *w, int *h);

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

/* --- M9: filemanager.kapp icin zengin cizim / kopruler ------------------- */
/* PNG varligini pencereye ciz (cekirdekte gui_draw_png). */
int kaya_win_png(int win, int x, int y, const char *asset);
/* Dolu yuvarlatilmis dikdortgen (graphics_draw_rounded_rect). */
int kaya_win_round(int win, int x, int y, int w, int h, int radius,
                   unsigned int color);
/* Alfa karisimli yuvarlatilmis dikdortgen (fill_rounded_rect_alpha). */
int kaya_win_round_alpha(int win, int x, int y, int w, int h, int radius,
                         unsigned int color, int alpha);
/* Cekirdek gui_notify ile ekran alti bildirimi. */
int kaya_notify(const char *text);
/* Cekirdek icindeki notepad'i verilen dosya ile ac. */
int kaya_open_notepad(const char *path);

/* --- M4: yazilim piksel canvas'i (kullanici tarafi) ----------------------
 * Tampon uygulama tarafindan saglanir (ornegin static uint32_t dizi).
 * Cizimler once burada yapilir, sonra kaya_canvas_present() ile pencereye
 * tek syscall'da gonderilir. Renkler 0x00RRGGBB'dir. */typedef struct {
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

/* ==============================================================================
 * M6 -- gercek dinamik heap
 * ==============================================================================
 * Heap artik statik bir dizi degil: ilk malloc'ta mevcut brk'tan baslar ve
 * ihtiyac halinde kaya_brk() ile 64 KB'lik dilimler halinde buyur. free()
 * komsu bos bloklari birlestirir. kaya_heap_trim() son bos blogu brk ile
 * geri verir (otomatik degil; uygulama açıkca cagirir).
 * Anonim mmap ayri bir sanal alanda asagi dogru buyur.
 * ============================================================================== */
#define KAYA_HEAP_GROW         (64u * 1024u)
#define KAYA_HEAP_TRIM_MIN     (64u * 1024u)
#define KAYA_MAX_ARGS          16
#define KAYA_ARGS_MAX          255

void *kaya_malloc(size_t size);
void *kaya_calloc(size_t count, size_t size);
void *kaya_realloc(void *ptr, size_t size);
void kaya_free(void *ptr);
size_t kaya_heap_used(void);
size_t kaya_heap_total(void);
int kaya_heap_blocks(void);
/* Son bos blogu (en az KAYA_HEAP_TRIM_MIN ise) brk ile geri verir.
 * Geri verilen bayt sayisi, hata durumunda negatif deger. */
int kaya_heap_trim(void);

/* M6 bellek API'si. kaya_brk: 0 = sorgu; basarili olursa yeni brk,
 * hata durumunda negatif deger. */
int kaya_brk(uint32_t new_brk);
/* Sayfa hizali anonim bolge; basarili olursa adres, aksi halde NULL. */
void *kaya_mmap(size_t size);
int kaya_munmap(void *addr, size_t size);
int kaya_mem_info(kaya_mem_info_t *out);

/* M7: demand paging istatistikleri (user_pages, demand_faults, ...). */
int kaya_vm_stats(kaya_vm_stats_t *out);

/* M7: adlandirilmis paylasimli bellek. Basarili: nesne id'si (>0).
 * kaya_shm_map: basarili olursa kullanici adresi, aksi halde NULL. */
int kaya_shm_create(const char *name, size_t size);
int kaya_shm_open(const char *name);
void *kaya_shm_map(int id);
int kaya_shm_unmap(void *addr, size_t size);
int kaya_shm_destroy(int id);

/* Baslatma argumanlari: argv[0] = uygulama yolu (ornek "/kruntime.kapp").
 * Ilk cagrida cekirdekten alinir ve bosluklara gore ayrilir. */
int kaya_argc(void);
const char *kaya_argv(int index);
const char *kaya_cmdline(void);

/* Surec yardimcilari. */
int kaya_getpid(void);
/* path: RAMFS icinde .kapp yolu, args: NULL veya boslukla ayrilmis metin.
 * Basarili olursa cocuk PID, hata durumunda negatif deger. */
int kaya_spawn(const char *path, const char *args);
/* 1 = bitti (kodu *code'a yazildi), 0 = calisiyor, <0 = hata. */
int kaya_wait(int pid, int *code);
/* Cocuk bitene kadar uyur; cikis kodunu dondurur (hata: negatif). */
int kaya_wait_blocking(int pid);
int kaya_kill(int pid);
int kaya_suspend(int pid);
int kaya_resume(int pid);

/* Seri porta teshis satiri yazar (sonuna \n eklenir). */
int kaya_log(const char *text);
int kaya_logf(const char *fmt, ...);

/* RAMFS metaveri API'si (M5). */
#define KAYA_FS_NODE_FILE       1
#define KAYA_FS_NODE_DIR        2

typedef struct {
    uint32_t size;
    int type;       /* KAYA_FS_NODE_FILE / KAYA_FS_NODE_DIR */
    int node;       /* RAMFS dugum kimligi (teshis icin) */
} kaya_stat_t;

typedef struct {
    char name[32];
    int type;
    uint32_t size;
} kaya_dirent_t;

int kaya_stat(const char *path, kaya_stat_t *out);
/* index = 0,1,2,...; 1 = bulundu, 0 = liste bitti, <0 = hata. */
int kaya_readdir(const char *path, int index, kaya_dirent_t *out);

/* --- Dosya sistemi (RAMFS) --- */
int kaya_open(const char *name, int flags);
int kaya_read(int fd, void *buf, int len);
int kaya_write(int fd, const void *buf, int len);
int kaya_close(int fd);
int kaya_seek(int fd, int offset, int whence);
/* M8: RAMFS dizin/dosya islemleri. Basarili: 0, hata: negatif. */
int kaya_mkdir(const char *path);
int kaya_remove(const char *path);

/* M8b: kterm.kapp birebir terminal servisleri. */
typedef struct {
    uint32_t used_nodes;
    uint32_t total_nodes;
    uint32_t used_bytes;
    uint32_t total_bytes;
} kaya_fs_info_t;

typedef struct {
    uint8_t present;
    uint8_t playing;
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t nambar;
    uint16_t nabmbar;
    uint32_t sample_rate;
    uint8_t master_volume;
    uint8_t pcm_volume;
    uint8_t vra_supported;
    uint32_t queued_bytes;
    uint32_t total_samples_played;
} kaya_audio_info_t;

int kaya_fs_info(kaya_fs_info_t *out);
uint32_t kaya_uptime_ms(void);
int kaya_run_elf(const char *path);
/* cmd: 1 = reboot, 2 = halt (reason). Yalnizca kterm sureci icin yetkili. */
int kaya_power(int cmd, const char *reason);

int kaya_audio_info(kaya_audio_info_t *out);
int kaya_audio_beep(uint32_t freq, uint32_t duration_ms, uint32_t volume_pct);
int kaya_audio_play(const char *path);
int kaya_audio_set_volume(uint32_t master, uint32_t pcm);
int kaya_audio_stop(void);

int kaya_net_socket(int domain, int type, int protocol);
int kaya_net_connect(int sock, uint32_t ip, uint32_t port);
int kaya_net_send(int sock, const void *buf, int len);
int kaya_net_recv(int sock, void *buf, int len);
int kaya_net_close(int sock);

/* --- Yardimcilar --- */
size_t kaya_strlen(const char *s);
void *kaya_memcpy(void *dst, const void *src, size_t n);
void *kaya_memset(void *dst, int c, size_t n);
char *kaya_utoa(uint32_t v, char *out);
char *kaya_xtoa(uint32_t v, char *out);

#endif /* KAYA_LIBKAYA_H */
