#include "kernel/gui.h"
#include "kernel/graphics.h"
#include "kernel/kstring.h"
#include "kernel/keyboard.h"
#include "kernel/process.h"
#include "kernel/apic.h"
#include <stdint.h>
#include <stdbool.h>

#define MAX_TASKS 16
#define TASK_NAME_LEN 32

typedef struct {
    int win_id;
    bool active;
    int selected_index;
    int process_count;
    process_info_t processes[MAX_TASKS];
} taskmgr_state_t;

static taskmgr_state_t g_taskmgr;

/* Tamsayıyı metne çevirme (kterm.c ile aynı yardımcı fonksiyon) */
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

/* Süreç Verilerini Çekirdekten Güncelleme */
static void taskmgr_refresh_data(void) {
    // Çekirdek süreç listesini al
    g_taskmgr.process_count = sys_get_process_list(g_taskmgr.processes, MAX_TASKS);
    if (g_taskmgr.process_count < 0) {
        g_taskmgr.process_count = 0;
    }

    // Seçim sınırlarını koru
    if (g_taskmgr.selected_index >= g_taskmgr.process_count) {
        g_taskmgr.selected_index = g_taskmgr.process_count > 0 ? g_taskmgr.process_count - 1 : 0;
    }
}

/* ÇİZİM CALLBACK FONKSİYONU (kterm_draw_cb Mimarisine Uygun) */
void taskmgr_draw_cb(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win;

    /* Catppuccin Macchiato Renk Paleti (kterm ile Birebir Uyumlu) */
    uint32_t bg_color       = graphics_rgb(24, 25, 38);    /* Derin Koyu Gri/Mavi */
    uint32_t header_bg      = graphics_rgb(36, 39, 58);    /* Başlık Şerit Rengi */
    uint32_t sel_bg         = graphics_rgb(54, 90, 138);   /* Seçili Satır Vurgusu */
    uint32_t col_title      = graphics_rgb(137, 220, 235); /* Cyan Başlık Metni */
    uint32_t col_text       = graphics_rgb(202, 211, 245); /* Yumuşak Beyaz */
    uint32_t col_subtext    = graphics_rgb(140, 143, 161); /* Pasif Gri */
    uint32_t col_status_run = graphics_rgb(166, 227, 161); /* Yeşil - Running */
    uint32_t col_status_slp = graphics_rgb(250, 179, 135); /* Turuncu - Sleep */

    /* 1. Arka Planı Temizle */
    graphics_fill_rect(cx, cy, cw, ch, bg_color);

    int margin_x = 10;
    int margin_y = 10;
    int line_height = 18;
    int current_y = cy + margin_y;

    /* 2. Üst Başlık Bilgisi */
    ui_draw_text("KayaOS Gorev Yoneticisi", cx + margin_x, current_y, col_title, bg_color, 14.0f);
    current_y += 20;

    /* 3. Tablo Başlık Şeridi */
    graphics_fill_rect(cx + margin_x, current_y, cw - (margin_x * 2), 20, header_bg);
    ui_draw_text("PID", cx + margin_x + 5,   current_y + 3, col_title, header_bg, 14.0f);
    ui_draw_text("ISIM", cx + margin_x + 60,  current_y + 3, col_title, header_bg, 14.0f);
    ui_draw_text("DURUM", cx + margin_x + 220, current_y + 3, col_title, header_bg, 14.0f);
    ui_draw_text("RAM(KB)", cx + margin_x + 320, current_y + 3, col_title, header_bg, 14.0f);
    
    current_y += 24;

    /* 4. Süreç Satırları */
    if (g_taskmgr.process_count == 0) {
        ui_draw_text("(Aktif surec yok)", cx + margin_x, current_y, col_subtext, bg_color, 14.0f);
    } else {
        for (int i = 0; i < g_taskmgr.process_count; i++) {
            process_info_t *proc = &g_taskmgr.processes[i];
            bool is_selected = (i == g_taskmgr.selected_index);
            uint32_t row_bg = is_selected ? sel_bg : bg_color;

            // Seçili satırın arka planını çiz
            if (is_selected) {
                graphics_fill_rect(cx + margin_x, current_y, cw - (margin_x * 2), line_height, row_bg);
            }

            // PID Formatla ve Yaz
            char num_buf[16];
            u32_to_str((uint32_t)proc->pid, num_buf);
            ui_draw_text(num_buf, cx + margin_x + 5, current_y + 2, col_text, row_bg, 14.0f);

            // Isim Yaz
            ui_draw_text(proc->name, cx + margin_x + 60, current_y + 2, col_text, row_bg, 14.0f);

            // Durum Yaz
            const char *st_str = (proc->state == PROC_STATE_RUNNING) ? "RUNNING" : "SLEEP";
            uint32_t st_color = (proc->state == PROC_STATE_RUNNING) ? col_status_run : col_status_slp;
            ui_draw_text(st_str, cx + margin_x + 220, current_y + 2, st_color, row_bg, 14.0f);

            // RAM Kullanımı (Bytes -> KB)
            u32_to_str((uint32_t)(proc->ram_usage_bytes / 1024), num_buf);
            ui_draw_text(num_buf, cx + margin_x + 320, current_y + 2, col_text, row_bg, 14.0f);

            current_y += line_height;
        }
    }

    /* 5. Alt Bilgi Çubuğu */
    int footer_y = cy + ch - 22;
    ui_draw_text("[Yon Tuslari]: Sec | [K]: Sonlandir | [R]: Yenile", cx + margin_x, footer_y, col_subtext, bg_color, 14.0f);
}

/* Klavyeden Gelen Komutlar */
static void taskmgr_on_key(int win_id, char ch, uint8_t scancode) {
    (void)win_id;

    if (scancode == 0x48) { // Yukarı Ok
        if (g_taskmgr.selected_index > 0) {
            g_taskmgr.selected_index--;
        }
    } else if (scancode == 0x50) { // Aşağı Ok
        if (g_taskmgr.selected_index < g_taskmgr.process_count - 1) {
            g_taskmgr.selected_index++;
        }
    } else if (ch == 'r' || ch == 'R') { // Manuel Yenile
        taskmgr_refresh_data();
    } else if (ch == 'k' || ch == 'K') { // Süreci Kapat
        if (g_taskmgr.process_count > 0 && g_taskmgr.selected_index < g_taskmgr.process_count) {
            uint32_t pid_to_kill = g_taskmgr.processes[g_taskmgr.selected_index].pid;
            sys_process_control(1, pid_to_kill, 0); // 1 = KILL
            taskmgr_refresh_data();
        }
    } else if (ch == 'q' || ch == 'Q') { // Çıkış
        close_window(g_taskmgr.win_id);
    }
}

/* Kapanma Callback */
static void taskmgr_on_close(int win_id) {
    (void)win_id;
    g_taskmgr.active = false;
}

/* Uygulamayı Başlatan Ana Fonksiyon */
void taskmgr_open(void) {
    if (g_taskmgr.active) return;

    int win = opa_window_create("Gorev Yoneticisi", 440, 280, (void*)taskmgr_draw_cb);
    if (win < 0) return;

    g_taskmgr.win_id = win;
    g_taskmgr.selected_index = 0;
    
    // Ilk verileri cek
    taskmgr_refresh_data();

    gui_set_key_callback(win, taskmgr_on_key);
    gui_set_close_callback(win, taskmgr_on_close);

    g_taskmgr.active = true;
}