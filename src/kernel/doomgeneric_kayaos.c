#include "kernel/gui.h"
#include "kernel/graphics.h"
#include "kernel/keyboard.h"
#include "kernel/kstring.h"
#include "../src/kernel/doom/doomgeneric.h"
#include "doomkeys.h"
#include <stdint.h>
#include <stdbool.h>

#define DOOM_WIDTH  320
#define DOOM_HEIGHT 200
#define SCALE_FACTOR 2  // 1 yaparsan 320x200, 2 yaparsan 640x400 pencere boyutu olur

typedef struct {
    int win_id;
    bool active;
    int client_x;
    int client_y;
    int client_w;
    int client_h;
} doom_app_t;

static doom_app_t g_doom;

/* -------------------------------------------------------------
 * APIC TIMER VE SİSTEM ZAMANLAYICI TANIMLARI
 * ------------------------------------------------------------- */
// apic.c içerisindeki gecikme fonksiyonu
extern void apic_delay_ms(uint32_t ms);

// 0x20 kesme işleyicinde (APIC ISR) her 1ms'de bir +1 arttırdığın sayaç.
// Eğer ismi farklıysa kendi projenizdeki global değişken adı ile değiştirin.
#include "kernel/kclock.h"
extern volatile uint32_t g_ticks_ms; 

/* -------------------------------------------------------------
 * KLAVYE ETKİNLİK KUYRUĞU (Ring Buffer)
 * ------------------------------------------------------------- */
#define KEY_QUEUE_SIZE 32

typedef struct {
    int pressed;
    unsigned char key;
} doom_key_event_t;

static doom_key_event_t key_queue[KEY_QUEUE_SIZE];
static int key_queue_head = 0;
static int key_queue_tail = 0;

static void queue_key_event(int pressed, unsigned char key) {
    int next = (key_queue_tail + 1) % KEY_QUEUE_SIZE;
    if (next != key_queue_head) {
        key_queue[key_queue_tail].pressed = pressed;
        key_queue[key_queue_tail].key = key;
        key_queue_tail = next;
    }
}

/* -------------------------------------------------------------
 * KAYAOS GUI CALLBACK FONKSİYONLARI
 * ------------------------------------------------------------- */

/* Ham scancode (set 1) -> Doom tusu. Birakma olaylari da geldigi icin
 * tus basili tutma / birakma duzgun calisir. */
extern void keyboard_set_raw_hook(void (*cb)(uint8_t raw));
extern int  gui_top_window_id(void);

static bool s_scan_ext = false;
static bool s_doom_created = false;

extern void doom_audio_suspend(void);
extern void doom_audio_resume(void);
extern void ac97_stream_pump(void);

#include <setjmp.h>
extern void kserial_write(const char *s);
extern void gui_notify(const char *text);

static jmp_buf s_fatal_jb;
static volatile bool s_fatal_armed = false;
static char s_fatal_msg[512] = "";
static uint32_t s_doom_last_tick_ms = 0;
static bool s_doom_tick_started = false;

/* Doom tic araligi (35 tic/sn ~ 28,57 ms). */
#define DOOM_TIC_INTERVAL_MS 28u

/* i_system.c'deki I_Error buradan gecer. Kanca kuruluysa (Create/Tick icindeyiz)
 * setjmp noktasina doneriz -- eskiden exit() -> _exit() -> cli;hlt ile OS donuyordu. */
void DG_FatalError(const char *msg) {
    kserial_write("[DOOM] FATAL: ");
    kserial_write(msg ? msg : "?");
    kserial_write("\n");
    if (!s_fatal_armed) return;
    k_strlcpy(s_fatal_msg, msg ? msg : "?", sizeof(s_fatal_msg));
    s_fatal_armed = false;
    s_doom_created = false;
    longjmp(s_fatal_jb, 1);
}

static unsigned char doom_map_scancode(uint8_t sc, bool ext) {
    static const char row_q[] = "qwertyuiop";
    static const char row_a[] = "asdfghjkl";
    static const char row_z[] = "zxcvbnm";

    if (ext) {
        switch (sc) {
            case 0x48: return KEY_UPARROW;
            case 0x50: return KEY_DOWNARROW;
            case 0x4B: return KEY_LEFTARROW;
            case 0x4D: return KEY_RIGHTARROW;
            case 0x1D: return KEY_FIRE;      /* sag Ctrl */
            case 0x38: return KEY_RALT;      /* sag Alt (strafe) */
            case 0x1C: return KEY_ENTER;     /* keypad Enter */
            default:   return 0;
        }
    }

    if (sc >= 0x02 && sc <= 0x0A) return (unsigned char)('1' + (sc - 0x02));
    if (sc == 0x0B) return '0';
    if (sc >= 0x10 && sc <= 0x19) return (unsigned char)row_q[sc - 0x10];
    if (sc >= 0x1E && sc <= 0x26) return (unsigned char)row_a[sc - 0x1E];
    if (sc >= 0x2C && sc <= 0x32) return (unsigned char)row_z[sc - 0x2C];
    if (sc >= 0x3B && sc <= 0x44) return (unsigned char)(KEY_F1 + (sc - 0x3B));

    switch (sc) {
        case 0x01: return KEY_ESCAPE;
        case 0x0C: return KEY_MINUS;
        case 0x0D: return KEY_EQUALS;
        case 0x0E: return KEY_BACKSPACE;
        case 0x0F: return KEY_TAB;
        case 0x1C: return KEY_ENTER;
        case 0x1D: return KEY_FIRE;          /* sol Ctrl */
        case 0x2A: case 0x36: return KEY_RSHIFT;  /* kos */
        case 0x38: return KEY_RALT;          /* sol Alt (strafe) */
        case 0x39: return KEY_USE;           /* Space */
        case 0x48: return KEY_UPARROW;       /* numpad (NumLock kapali) */
        case 0x50: return KEY_DOWNARROW;
        case 0x4B: return KEY_LEFTARROW;
        case 0x4D: return KEY_RIGHTARROW;
        case 0x57: return KEY_F11;
        default:   return 0;
    }
}

static void doom_raw_key(uint8_t raw) {
    if (raw == 0xE0) { s_scan_ext = true; return; }
    bool ext = s_scan_ext;
    s_scan_ext = false;

    int pressed = !(raw & 0x80);
    unsigned char key = doom_map_scancode(raw & 0x7F, ext);
    if (key == 0 || !g_doom.active) return;

    /* Birakma olaylari her zaman iletilir (takili tus kalmasin);
     * basma olaylari sadece Doom penceresi en ustteyken. */
    if (pressed && gui_top_window_id() != g_doom.win_id) return;
    queue_key_event(pressed, key);
}

/* Pencere Cizim Callback'i: her karede Doom'u bir adim ilerletir ve
 * 640x400 cerceveyi icerik alanina kopyalar. Oyun hizi DG_GetTicksMs()
 * (gercek zaman) ile 35 tic/sn'ye kilitli -- FPS'ten bagimsiz. */
void doom_draw_cb(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win;

    if (s_fatal_msg[0]) {
        uint32_t blk = graphics_rgb(0, 0, 0);
        graphics_fill_rect(cx, cy, cw, ch, blk);
        ui_draw_text("DOOM hata verdi:", cx + 16, cy + 16, graphics_rgb(239, 68, 68), blk, 16.0f);
        char line[72];
        int pos = 0, row = 0;
        while (s_fatal_msg[pos] && row < 10) {
            int n = 0;
            while (s_fatal_msg[pos] && n < 70) line[n++] = s_fatal_msg[pos++];
            line[n] = '\0';
            ui_draw_text(line, cx + 16, cy + 48 + row * 20, graphics_rgb(243, 244, 246), blk, 13.0f);
            row++;
        }
        ui_draw_text("Pencereyi kapatip tekrar acarak yeniden deneyebilirsin.",
                     cx + 16, cy + ch - 28, graphics_rgb(156, 163, 175), blk, 12.0f);
        return;
    }

    if (!g_doom.active || !s_doom_created || DG_ScreenBuffer == NULL) return;

    {
        static bool logged_first = false;
        if (!logged_first) { logged_first = true; kserial_write("[DOOM] ilk doomgeneric_Tick\n"); }
    }

    /* Her GUI karesinde doomgeneric_Tick() cagirmak yerine tic zamanini bekle.
     * Tick icindeki TryRunTics bir sonraki tic'i beklerken DG_SleepMs ile ana
     * donguyu bloke ediyordu; bu yuzden fare/klavye ancak ~35 Hz isleniyor,
     * PS/2 fare kuyrugu birikiyordu. Tic gelmeden sadece son kareyi kopyala. */
    uint32_t now_ms = kclock_ms();
    if (!s_doom_tick_started ||
        (uint32_t)(now_ms - s_doom_last_tick_ms) >= DOOM_TIC_INTERVAL_MS) {
        s_fatal_armed = true;
        if (setjmp(s_fatal_jb) == 0) {
            doomgeneric_Tick();
            s_fatal_armed = false;
            s_doom_last_tick_ms = now_ms;
            s_doom_tick_started = true;
            ac97_stream_pump();
        } else {
            gui_notify("Doom calisirken hata verdi");
            return;
        }
    }

    uint32_t *bb = graphics_get_backbuffer();
    if (!bb) return;
    int sw = (int)graphics_width();
    int sh = (int)graphics_height();

    int w = DOOMGENERIC_RESX;
    int h = DOOMGENERIC_RESY;
    if (w > cw) w = cw;
    if (h > ch) h = ch;

    for (int y = 0; y < h; y++) {
        int py = cy + y;
        if (py < 0 || py >= sh) continue;
        const uint32_t *src = (const uint32_t *)DG_ScreenBuffer + y * DOOMGENERIC_RESX;
        for (int x = 0; x < w; x++) {
            int px = cx + x;
            if (px < 0 || px >= sw) continue;
            bb[py * sw + px] = 0xFF000000u | (src[x] & 0x00FFFFFFu);
        }
    }
}

/* Pencere Kapanma Callback'i */
static void doom_on_close(int win_id) {
    (void)win_id;
    g_doom.active = false;
    keyboard_set_raw_hook(NULL);
    doom_audio_suspend();
    s_scan_ext = false;
}

#include "kernel/assets.h"
#include <stdio.h>
#include <string.h>

/* RAM üzerindeki dosya konumunu tutan sahte FILE yapısı */
typedef struct {
    const asset_t *asset;
    size_t offset;
} MEM_FILE;

static MEM_FILE g_doom_file;

FILE *fopen(const char *filename, const char *mode) {
    (void)mode;

    /* 
     * 1. Path Temizleme:
     * Doom "/ramfs/doom1.wad" veya "./doom1.wad" dese bile 
     * sadece "doom1.wad" kısmını alıyoruz.
     */
    const char *basename = filename;
    for (const char *p = filename; *p; p++) {
        if (*p == '/' || *p == '\\') {
            basename = p + 1;
        }
    }

    /* 2. Senin asset sisteminden dosyayı arıyoruz */
    const asset_t *asset = asset_find(basename);

    /* Eğer tam adıyla bulunamadıysa orijinal string ile bir kez daha dene */
    if (!asset) {
        asset = asset_find(filename);
    }

    if (!asset) {
        return NULL; /* Asset bulunamadı */
    }

    /* 3. Dosyayı bulduk, okuma imlecini (offset) sıfırlayıp döndürüyoruz */
    g_doom_file.asset = asset;
    g_doom_file.offset = 0;

    return (FILE *)&g_doom_file;
}

size_t fread(void *ptr, size_t size, size_t count, FILE *stream) {
    MEM_FILE *file = (MEM_FILE *)stream;
    if (!file || !file->asset || !file->asset->data) return 0;

    size_t bytes_to_read = size * count;

    /* Dosya sonunu geçmesini engelle */
    if (file->offset + bytes_to_read > file->asset->size) {
        bytes_to_read = file->asset->size - file->offset;
    }

    /* Veriyi asset tamponundan (data) hedef adrese kopyala */
    memcpy(ptr, file->asset->data + file->offset, bytes_to_read);
    file->offset += bytes_to_read;

    return bytes_to_read / size;
}

int fseek(FILE *stream, long offset, int whence) {
    MEM_FILE *file = (MEM_FILE *)stream;
    if (!file || !file->asset) return -1;

    switch (whence) {
        case SEEK_SET:
            file->offset = offset;
            break;
        case SEEK_CUR:
            file->offset += offset;
            break;
        case SEEK_END:
            file->offset = file->asset->size + offset;
            break;
        default:
            return -1;
    }
    return 0;
}

long ftell(FILE *stream) {
    MEM_FILE *file = (MEM_FILE *)stream;
    if (!file || !file->asset) return -1;
    return (long)file->offset;
}

int fclose(FILE *stream) {
    MEM_FILE *file = (MEM_FILE *)stream;
    if (file) {
        file->asset = NULL;
        file->offset = 0;
    }
    return 0;
}

/* -------------------------------------------------------------
 * DOOMGENERIC BRİDGE (KÖPRÜ) FONKSİYONLARI (APIC TIMER İLE)
 * ------------------------------------------------------------- */

void DG_Init() {
    // APIC Timer veya grafik başlatma işlemleri ana çekirdekte yapıldığı için
    // burayı boş bırakıyoruz.
}

void DG_DrawFrame() {
    /* Cizim doom_draw_cb icinde (her GUI karesinde) yapiliyor; burasi bilerek bos.
     * Eskiden burada doom_draw_cb cagriliyordu -> ic ice (recursive) cizim. */
}

uint32_t DG_GetTicksMs() {
    // APIC Timer periyodik olarak 1ms aralıklarla kesme ürettiği için
    // IRQ işleyicinde arttırdığın global milisaniye sayacını dönüyoruz.
    return kclock_ms();
}

void DG_SleepMs(uint32_t ms) {
    /* LAPIC zamanlayicisini yeniden programlamak yerine gercek-zaman sayaciyla bekle. */
    uint32_t t0 = kclock_ms();
    while ((uint32_t)(kclock_ms() - t0) < ms) {
        ac97_stream_pump();
        __asm__ __volatile__("pause");
    }
}

int DG_GetKey(int *pressed, unsigned char *key) {
    // Klavye kuyruğundan sıradaki tuşu çek
    if (key_queue_head != key_queue_tail) {
        *pressed = key_queue[key_queue_head].pressed;
        *key = key_queue[key_queue_head].key;
        key_queue_head = (key_queue_head + 1) % KEY_QUEUE_SIZE;
        return 1;
    }
    return 0;
}

/* -------------------------------------------------------------
 * UYGULAMA BAŞLATICI FONKSİYON
 * ------------------------------------------------------------- */

void doom_open(void) {
    if (g_doom.active) return;

    /* Icerik alani tam 640x400 olsun diye: +2 kenarlik, +30 baslik cubugu */
    int win = opa_window_create("DOOM", DOOMGENERIC_RESX + 2, DOOMGENERIC_RESY + 30, (void*)doom_draw_cb);
    if (win < 0) return;

    g_doom.win_id = win;
    g_doom.active = true;
    s_doom_tick_started = false;

    gui_set_close_callback(win, doom_on_close);
    keyboard_set_raw_hook(doom_raw_key);
    doom_audio_resume();

    if (!s_doom_created) {
        /* ESKI HATA: burada main(3, args) cagriliyordu -- ama KayaOS'ta main()
         * settings.c'deki ELF girisi; Doom yerine Ayarlar acilip sonsuz donguye
         * giriyordu. Dogrusu doomgeneric_Create(): WAD'i yukler, oyunu hazirlar
         * ve geri doner; sonrasi her karede doomgeneric_Tick() ile ilerler. */
        static char *doom_args[] = { "doom", "-iwad", "doom1.wad", "-nomusic" };
        s_fatal_msg[0] = '\0';
        kserial_write("[DOOM] doomgeneric_Create basliyor\n");
        s_fatal_armed = true;
        if (setjmp(s_fatal_jb) == 0) {
            doomgeneric_Create((int)(sizeof(doom_args) / sizeof(doom_args[0])), doom_args);
            s_fatal_armed = false;
            s_doom_created = true;
            kserial_write("[DOOM] doomgeneric_Create tamam\n");
        } else {
            gui_notify("Doom baslatilamadi (ayrinti pencerede)");
        }
    }
}

#include <errno.h>
#include <sys/types.h>

/* Doom generic başlık değiştirme köprüsü */
void DG_SetWindowTitle(const char *title) {
    (void)title; // Pencere başlığını KayaOS GUI'de değiştirmek istersen ileride doldurabilirsin
}

/* -------------------------------------------------------------
 * NEWLIB / POSIX SYSCALL STUB'LARI (Linker Hatalarını Kapatmak İçin)
 * ------------------------------------------------------------- */

int mkdir(const char *path, mode_t mode) {
    (void)path; (void)mode;
    return 0; // Klasör oluşturmayı geçici olarak başarılı sayıyoruz
}

int execve(const char *name, char *const argv[], char *const env[]) {
    (void)name; (void)argv; (void)env;
    errno = ENOSYS;
    return -1;
}

int fork(void) {
    errno = ENOSYS;
    return -1;
}

int wait(int *status) {
    (void)status;
    errno = ENOSYS;
    return -1;
}

int link(const char *oldpath, const char *newpath) {
    (void)oldpath; (void)newpath;
    errno = ENOSYS;
    return -1;
}