#include "kernel/gui.h"
#include "kernel/graphics.h"
#include "kernel/kstring.h"
#include "kernel/ramfs.h"
#include <stdint.h>
#include <stdbool.h>


/* Gui / Graphics dış referanslar */
extern void fill_rounded_rect_alpha(int x, int y, int w, int h, int r, uint32_t color, uint8_t alpha);
extern void fill_circle(int cx, int cy, int r, uint32_t color);
extern uint32_t graphics_width(void);
extern uint32_t graphics_height(void);

/* Kernel Tarafı Gerçek Bilgi Getiren API'ler */
extern const char* k_get_kernel_version(void);
extern const char* k_get_cpu_name(void);
extern uint32_t    k_get_total_ram_mb(void);
extern uint32_t    k_get_used_ram_mb(void);

typedef struct {
    int  win_id;
    bool active;
} sysinfo_state_t;

static sysinfo_state_t g_sysinfo = { .win_id = -1, .active = false };

/* Pozitif int değerini stringe dönüştürme yardımcısı */
static void u32_to_str(uint32_t val, char *buf) {
    if (val == 0) {
        buf[0] = '0';
        buf[1] = '\0';
        return;
    }
    char temp[12];
    int i = 0;
    while (val > 0) {
        temp[i++] = '0' + (val % 10);
        val /= 10;
    }
    int j = 0;
    while (i > 0) {
        buf[j++] = temp[--i];
    }
    buf[j] = '\0';
}

static int sysinfo_itoa(uint32_t value, char *out) {
    if (value == 0) {
        out[0] = '0';
        out[1] = '\0';
        return 1;
    }
    char tmp[16];
    int tp = 0;
    while (value > 0) {
        tmp[tp++] = (char)('0' + (value % 10));
        value /= 10;
    }
    int len = 0;
    while (tp > 0) {
        out[len++] = tmp[--tp];
    }
    out[len] = '\0';
    return len;
}

/* Arayüz Çizim Fonksiyonu */

/* RAMFS bellek fonksiyonlarının harici bildirimleri */
extern uint32_t ramfs_used_nodes(void);
extern uint32_t ramfs_total_nodes(void);
extern uint32_t ramfs_used_bytes(void);
extern uint32_t ramfs_total_bytes(void);

void sysinfo_draw(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win;

    /* Arka planı pencere rengiyle doldur */
    graphics_fill_rect(cx, cy, cw, ch, COLOR_WIN_BG);

    int line_y = cy + 15;
    int text_x = cx + 20;
    char buf[64];
    char num[16];

    /* 1. Başlık ve 32-Bit Mimari Bilgisi */
    ui_draw_text_bold("KayaOS System Info", text_x, line_y, COLOR_ACCENT_BLUE, COLOR_WIN_BG, 14.0f);
    line_y += 22;

    ui_draw_text("Architecture: 32-Bit (x86)", text_x, line_y, COLOR_TEXT_MUTED, COLOR_WIN_BG, 11.0f);
    line_y += 20;

    /* Ayırıcı çizgi */
    graphics_fill_rect(cx + 15, line_y, cw - 30, 1, COLOR_BORDER_SUBTLE);
    line_y += 15;

    /* 2. Nodes Bilgisi (kterm mantığı) */
    k_strlcpy(buf, "Nodes: ", sizeof(buf));
    u32_to_str((uint32_t)ramfs_used_nodes(), num);
    k_strlcat(buf, num, sizeof(buf));
    k_strlcat(buf, "/", sizeof(buf));
    u32_to_str((uint32_t)ramfs_total_nodes(), num);
    k_strlcat(buf, num, sizeof(buf));

    ui_draw_text(buf, text_x, line_y, COLOR_TEXT_MAIN, COLOR_WIN_BG, 12.0f);
    line_y += 22;

    /* 3. Bytes Bilgisi (kterm mantığı) */
   /* 3. Megabayt Bilgisi (Ondalıklı tam sayı matematiği) */
    uint32_t used_bytes  = (uint32_t)ramfs_used_bytes();
    uint32_t total_bytes = (uint32_t)ramfs_total_bytes();

    uint32_t used_tenths  = (uint32_t)(((uint64_t)used_bytes * 10u) / 1048576u);
    uint32_t total_tenths = (uint32_t)(((uint64_t)total_bytes * 10u) / 1048576u);

    k_strlcpy(buf, "Memory: ", sizeof(buf));

    u32_to_str(used_tenths / 10u, num);
    k_strlcat(buf, num, sizeof(buf));
    k_strlcat(buf, ".", sizeof(buf));
    u32_to_str(used_tenths % 10u, num);
    k_strlcat(buf, num, sizeof(buf));

    k_strlcat(buf, "/", sizeof(buf));

    u32_to_str(total_tenths / 10u, num);
    k_strlcat(buf, num, sizeof(buf));
    k_strlcat(buf, ".", sizeof(buf));
    u32_to_str(total_tenths % 10u, num);
    k_strlcat(buf, num, sizeof(buf));

    k_strlcat(buf, " MB", sizeof(buf));

    ui_draw_text(buf, text_x, line_y, COLOR_TEXT_MAIN, COLOR_WIN_BG, 12.0f);

    /* 4. Alt Kısımda 32.png Çizdirilmesi */
    /* Görseli pencerenin alt-ortasına hizalar (32x32px ikon varsayımıyla) */
    int img_w = 32; 
    int img_x = cx + (cw - img_w) / 2;
    int img_y = cy + ch - 42;

    gui_draw_png("32.png", img_x, img_y);
}

static void sysinfo_on_close(int win_id) {
    (void)win_id;
    g_sysinfo.active = false;
    g_sysinfo.win_id = -1;
}

void sysinfo_open(void) {
    if (g_sysinfo.active) return;

    int win = opa_window_create("Sistem Bilgisi", 450, 230, (void*)sysinfo_draw);
    if (win < 0) return;

    g_sysinfo.win_id = win;
    g_sysinfo.active = true;

    gui_set_close_callback(win, sysinfo_on_close);
}

void sysinfo_close(void) {
    if (g_sysinfo.active) {
        close_window(g_sysinfo.win_id);
        g_sysinfo.active = false;
        g_sysinfo.win_id = -1;
    }
}