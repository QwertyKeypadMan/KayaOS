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

/* Klavye Girdilerini Yakalama */
static void doom_on_key(int win_id, char ch, uint8_t scancode) {
    (void)win_id;
    
    // Scancode üzerinden tuşun basılma/bırakılma durumunu kontrol et
    bool is_pressed = !(scancode & 0x80);
    uint8_t code = scancode & 0x7F;
    unsigned char doom_key = 0;

    // KayaOS Scancode -> Doom Key Eşlemesi
    switch (code) {
        case 0x48: doom_key = KEY_UPARROW; break;    // Yukarı Ok
        case 0x50: doom_key = KEY_DOWNARROW; break;  // Aşağı Ok
        case 0x4B: doom_key = KEY_LEFTARROW; break;  // Sol Ok
        case 0x4D: doom_key = KEY_RIGHTARROW; break; // Sağ Ok
        case 0x1C: doom_key = KEY_ENTER; break;      // Enter
        case 0x39: doom_key = KEY_FIRE; break;       // Space (Ateş)
        case 0x1D: doom_key = KEY_FIRE; break;       // Sol Ctrl (Ateş)
        case 0x01: doom_key = KEY_ESCAPE; break;     // ESC
        default:
            if (ch >= 'a' && ch <= 'z') doom_key = ch;
            else if (ch >= 'A' && ch <= 'Z') doom_key = ch + 32;
            else doom_key = ch;
            break;
    }

    if (doom_key != 0) {
        queue_key_event(is_pressed ? 1 : 0, doom_key);
    }
}

/* Pencere Çizim Callback'i */
#include "kernel/assets.h"
#include <stdint.h>
#include <stdbool.h>

#define DOOM_WIDTH  320
#define DOOM_HEIGHT 200
#define SCALE_FACTOR 2 // 320x200 -> 640x400 pencere boyutu için

extern uint32_t *DG_ScreenBuffer;

void doom_draw_cb(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)cw; (void)ch;

    // 1. Buffer henüz hazır değilse çizimi atla
   

    // 2. Piksel döngüsü
    for (int y = 0; y < DOOM_HEIGHT; y++) {
        for (int x = 0; x < DOOM_WIDTH; x++) {
            
            // DoomGeneric'ten gelen 32-bit ham piksel
            uint32_t raw_color = DG_ScreenBuffer[y * DOOM_WIDTH + x];

            // R ve B kanallarının yerini değiştirme (Renk bozukluğunu çözer)
            // Eğer renkler hala garipse bu maskelemeyi "raw_color" olarak bırakıp deneyin.
            uint8_t r = (raw_color >> 16) & 0xFF;
            uint8_t g = (raw_color >> 8)  & 0xFF;
            uint8_t b = (raw_color)       & 0xFF;
            uint32_t color = 0xFF000000 | (r << 16) | (g << 8) | b;

            // 3. DOĞRU YÖNTEM: Doğrudan pencere arabelleğine (win->buffer) yazma
            // Not: win->width değeri pencerenin toplam genişliğidir (pitch/stride)
  
                    
                
            }
        }
    }


/* Pencere Kapanma Callback'i */
static void doom_on_close(int win_id) {
    (void)win_id;
    g_doom.active = false;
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
    // GUI sisteminiz pencereyi redraw ettiğinde doom_draw_cb tetiklenir.
    if (g_doom.active) {
        doom_draw_cb(NULL, g_doom.client_x, g_doom.client_y, g_doom.client_w, g_doom.client_h);
    }
}

uint32_t DG_GetTicksMs() {
    // APIC Timer periyodik olarak 1ms aralıklarla kesme ürettiği için
    // IRQ işleyicinde arttırdığın global milisaniye sayacını dönüyoruz.
    return g_ticks_ms; 
}

void DG_SleepMs(uint32_t ms) {
    // apic.c içindeki donanımsal APIC gecikme fonksiyonunu kullanıyoruz
    apic_delay_ms(ms);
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

    int win_w = DOOM_WIDTH * SCALE_FACTOR;
    int win_h = DOOM_HEIGHT * SCALE_FACTOR;

    // 1. KayaOS Penceresini Oluştur
    int win = opa_window_create("DOOM (Classic)", win_w, win_h, (void*)doom_draw_cb);
    if (win < 0) return;

    g_doom.win_id = win;
    g_doom.active = true;

    // 2. Callback'leri Bağla
    gui_set_key_callback(win, doom_on_key);
    gui_set_close_callback(win, doom_on_close);

    // 3. Doom Argümanlarını Hazırla ve Oyunu Başlat
    char *doom_args[] = { "doom", "-iwad", "/ramfs/doom1.wad" };
    main(3, doom_args);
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