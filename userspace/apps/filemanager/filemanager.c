/* ============================================================================
 * KayaOS - Dosya Yoneticisi (filemanager.kapp)
 * ----------------------------------------------------------------------------
 * Kaynak: src/kernel/filemanager.c (cekirdek ici surum). Bu kopya kcompat
 * uyumluluk katmani uzerinden ayni cizim ve gezinme mantigini korur.
 * ============================================================================ */

#include "kaya/kcompat.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ----------------------------------------------------------------------------
 * Makrolar ve Sabitler
 * ---------------------------------------------------------------------------- */
#define MAX_FM_ITEMS        128
#define ITEM_NAME_LEN       64

#define TOOLBAR_HEIGHT      38
#define COL_HEADER_HEIGHT   24
#define STATUSBAR_HEIGHT    24
#define ROW_HEIGHT          36
/* 640x420 pencere: icerik alani 420 - 28 (baslik) - 2 (cerceve) = 390 px. */
#define FM_CONTENT_HEIGHT   390

/* Modern Slate / Dark Tema Renkleri */
#define FM_COLOR_BG         graphics_rgb(20, 22, 28)
#define FM_COLOR_TOOLBAR    graphics_rgb(26, 29, 38)
#define FM_COLOR_CARD       graphics_rgb(32, 36, 48)
#define FM_COLOR_ACCENT     graphics_rgb(59, 130, 246)  /* Tailwind Accent Blue */
#define FM_COLOR_BORDER     graphics_rgb(50, 56, 72)
#define FM_COLOR_TEXT_MAIN  graphics_rgb(243, 244, 246)
#define FM_COLOR_TEXT_MUTED graphics_rgb(156, 163, 175)

/* ----------------------------------------------------------------------------
 * Veri Yapıları
 * ---------------------------------------------------------------------------- */
typedef struct {
    char name[ITEM_NAME_LEN];
    int node_id;
    bool is_dir;
    uint32_t size;
} fm_item_t;

typedef struct {
    int win_id;
    bool active;

    /* Dizin Durumu */
    int current_node;
    char cwd_path[256];

    /* Öğeler ve Seçim */
    fm_item_t items[MAX_FM_ITEMS];
    int item_count;
    int selected_index;
    int scroll_offset;
} fm_state_t;

static fm_state_t g_fm;

/* Cift tiklama tespiti (ayni fiziksel tik birden fazla kez teslim edilir). */
#define FM_DOUBLE_CLICK_MS 400
#define FM_CLICK_DEDUPE_MS 40
static uint32_t g_fm_last_click_ms = 0;
static int g_fm_last_click_row = -1;
static uint32_t g_fm_dup_ms = 0;

/* Extern GUI Yardımcıları */
extern void fill_rounded_rect_alpha(int x, int y, int w, int h, int r, uint32_t color, uint8_t alpha);

/* ============================================================================
 * YARDIMCI VE DÖNÜŞTÜRÜCÜ FONKSİYONLAR
 * ============================================================================ */

static void fm_format_size(uint32_t size, bool is_dir, char *buf, size_t buf_len) {
    if (is_dir) {
        k_strlcpy(buf, "Dizin", buf_len);
        return;
    }

    if (size < 1024) {
        char num[16];
        int val = size, pos = 0;
        if (val == 0) num[pos++] = '0';
        else {
            char temp[16]; int tpos = 0;
            while (val > 0) { temp[tpos++] = '0' + (val % 10); val /= 10; }
            while (tpos > 0) { num[pos++] = temp[--tpos]; }
        }
        num[pos] = '\0';
        k_strlcpy(buf, num, buf_len);
        k_strlcat(buf, " B", buf_len);
    } else if (size < 1024 * 1024) {
        uint32_t kb = size / 1024;
        char num[16];
        int val = kb, pos = 0;
        if (val == 0) num[pos++] = '0';
        else {
            char temp[16]; int tpos = 0;
            while (val > 0) { temp[tpos++] = '0' + (val % 10); val /= 10; }
            while (tpos > 0) { num[pos++] = temp[--tpos]; }
        }
        num[pos] = '\0';
        k_strlcpy(buf, num, buf_len);
        k_strlcat(buf, " KB", buf_len);
    } else {
        uint32_t mb = size / (1024 * 1024);
        char num[16];
        int val = mb, pos = 0;
        if (val == 0) num[pos++] = '0';
        else {
            char temp[16]; int tpos = 0;
            while (val > 0) { temp[tpos++] = '0' + (val % 10); val /= 10; }
            while (tpos > 0) { num[pos++] = temp[--tpos]; }
        }
        num[pos] = '\0';
        k_strlcpy(buf, num, buf_len);
        k_strlcat(buf, " MB", buf_len);
    }
}

/* Sadece folder.png ve file.png Kullanan İkon Çizim Fonksiyonu */
static void fm_draw_icon(int x, int y, bool is_dir) {
    if (is_dir) {
       gui_draw_png("folder.png", x, y);
        
    } else {
       gui_draw_png("file.png", x, y);
        
    }
}

/* Guncel icerik alani yuksekligi (maximize/snap/resize sonrasi guncel).
 * Pencere boyutu henuz bilinmiyorsa 640x420 varsayilanina duser. */
static int fm_current_content_height(void) {
    int w = 0, h = 0;
    if (g_fm.win_id >= 0 && gui_window_content_size(g_fm.win_id, &w, &h) == 0 && h > 0) {
        return h;
    }
    return FM_CONTENT_HEIGHT;
}

static void fm_refresh_list(void) {
    /* Cekirdek RAMFS'ini yeniden tara: baska uygulama (kterm, zip) dosya
     * olusturmus olabilir. Ayni zamanda dugum kimlikleri tazelenir. */
    int keep = ramfs_refresh(g_fm.cwd_path);
    if (keep >= 0) g_fm.current_node = keep;

    g_fm.item_count = 0;
    g_fm.selected_index = -1;

    const ramfs_node_t *node = ramfs_get(g_fm.current_node);
    if (!node || node->type != RAMFS_NODE_DIR) {
        g_fm.scroll_offset = 0;
        g_fm_last_click_row = -1;
        return;
    }

    int child = node->first_child;
    while (child >= 0 && g_fm.item_count < MAX_FM_ITEMS) {
        const ramfs_node_t *cnode = ramfs_get(child);
        if (cnode) {
            k_strlcpy(g_fm.items[g_fm.item_count].name, cnode->name, ITEM_NAME_LEN);
            g_fm.items[g_fm.item_count].node_id = child;
            g_fm.items[g_fm.item_count].is_dir  = (cnode->type == RAMFS_NODE_DIR);
            g_fm.items[g_fm.item_count].size    = cnode->size;
            g_fm.item_count++;
        }
        child = cnode->next_sibling;
    }

    /* Kaydirma konumunu yeni listeye gore sinirla; eski tiklama gecmisini sifirla. */
    int content_h = fm_current_content_height();
    int visible_rows = (content_h - STATUSBAR_HEIGHT - TOOLBAR_HEIGHT - COL_HEADER_HEIGHT) / ROW_HEIGHT;
    if (visible_rows < 1) visible_rows = 1;
    int max_offset = g_fm.item_count - visible_rows;
    if (max_offset < 0) max_offset = 0;
    if (g_fm.scroll_offset > max_offset) g_fm.scroll_offset = max_offset;
    if (g_fm.scroll_offset < 0) g_fm.scroll_offset = 0;
    g_fm_last_click_row = -1;
}

/* ============================================================================
 * DİZİN VE ÖĞE YÖNETİMİ API
 * ============================================================================ */

void fm_change_directory(int target_node, const char *path) {
    if (target_node < 0 || !path) return;

    g_fm.current_node = target_node;
    k_strlcpy(g_fm.cwd_path, path, sizeof(g_fm.cwd_path));
    g_fm.scroll_offset = 0;
    
    fm_refresh_list();
}

void fm_select_item(int index) {
    if (index >= 0 && index < g_fm.item_count) {
        g_fm.selected_index = index;
    } else {
        g_fm.selected_index = -1;
    }
}

void fm_open_selected(void) {
    if (g_fm.selected_index < 0 || g_fm.selected_index >= g_fm.item_count) return;

    fm_item_t *item = &g_fm.items[g_fm.selected_index];
    
    char full_path[256];
    k_strlcpy(full_path, g_fm.cwd_path, sizeof(full_path));
    
    if (!k_streq(full_path, "/")) {
        k_strlcat(full_path, "/", sizeof(full_path));
    }
    k_strlcat(full_path, item->name, sizeof(full_path));

    if (item->is_dir) {
        fm_change_directory(item->node_id, full_path);
        return;
    }

    /* .zip uzantili dosyalar: notepad yerine ayni dizine cikart */
    size_t name_len = k_strlen(item->name);
    if (name_len > 4 &&
        (item->name[name_len - 4] == '.') &&
        (item->name[name_len - 3] == 'z' || item->name[name_len - 3] == 'Z') &&
        (item->name[name_len - 2] == 'i' || item->name[name_len - 2] == 'I') &&
        (item->name[name_len - 1] == 'p' || item->name[name_len - 1] == 'P')) {

        char dest_folder[ITEM_NAME_LEN];
        k_strlcpy(dest_folder, item->name, sizeof(dest_folder));
        dest_folder[name_len - 4] = '\0'; /* ".zip" kirp */

        /* Zip'i cekirdekteki kzip modulu cikartir; kapp yalnizca yol verir.
         * Cikartma ayni dizinde dest_folder adinda klasor olusturur. */
        int skipped = 0;
        int extracted = kzip_extract_path(full_path, dest_folder, &skipped);
        if (extracted >= 0) {
            char msg[96];
            k_strlcpy(msg, "Zip cikartildi: ", sizeof(msg));
            k_strlcat(msg, dest_folder, sizeof(msg));
            gui_notify(msg);
            if (skipped > 0) {
                gui_notify("Bazi girdiler atlandi (desteklenmeyen format)");
            }
        } else {
            gui_notify("Zip cikartma basarisiz");
        }

        fm_refresh_list();
        return;
    }

    /* .kapp uygulamalari: cift tikla -> Ring3 surec olarak baslat */
    if (name_len > 5 &&
        item->name[name_len - 5] == '.' &&
        (item->name[name_len - 4] == 'k' || item->name[name_len - 4] == 'K') &&
        (item->name[name_len - 3] == 'a' || item->name[name_len - 3] == 'A') &&
        (item->name[name_len - 2] == 'p' || item->name[name_len - 2] == 'P') &&
        (item->name[name_len - 1] == 'p' || item->name[name_len - 1] == 'P')) {
        int rc = run_kapp_from_ramfs_args(full_path, NULL);
        if (rc < 0) {
            gui_notify("Uygulama baslatilamadi");
        }
        return;
    }

    notepad_open(full_path);
}

static void fm_go_up_directory(void) {
    if (k_streq(g_fm.cwd_path, "/")) return;

    int len = (int)k_strlen(g_fm.cwd_path);
    int last_slash = -1;
    
    for (int s = len - 1; s >= 0; s--) {
        if (g_fm.cwd_path[s] == '/') {
            last_slash = s;
            break;
        }
    }

    if (last_slash > 0) {
        g_fm.cwd_path[last_slash] = '\0';
    } else {
        k_strlcpy(g_fm.cwd_path, "/", sizeof(g_fm.cwd_path));
    }

    int parent = ramfs_resolve(ramfs_root(), g_fm.cwd_path);
    fm_change_directory(parent >= 0 ? parent : ramfs_root(), g_fm.cwd_path);
}

/* ============================================================================
 * ARAYÜZ ÇİZİM FONKSİYONLARI
 * ============================================================================ */

void fm_draw_toolbar(int cx, int cy, int cw) {
    graphics_fill_rect(cx, cy, cw, TOOLBAR_HEIGHT, FM_COLOR_TOOLBAR);
    graphics_fill_rect(cx, cy + TOOLBAR_HEIGHT - 1, cw, 1, FM_COLOR_BORDER);

    /* Geri / Üst Dizin Butonu */
    fill_rounded_rect_alpha(cx + 8, cy + 6, 28, 26, 6, FM_COLOR_CARD, 255);
    ui_draw_text("^", cx + 18, cy + 11, FM_COLOR_TEXT_MAIN, FM_COLOR_CARD, 13.0f);

    /* Yenileme Butonu */
    fill_rounded_rect_alpha(cx + 42, cy + 6, 28, 26, 6, FM_COLOR_CARD, 255);
    ui_draw_text("R", cx + 52, cy + 11, FM_COLOR_TEXT_MAIN, FM_COLOR_CARD, 12.0f);

    /* Adres Çubuğu Container */
    int path_x = cx + 78;
    int path_w = cw - 86;
    fill_rounded_rect_alpha(path_x, cy + 6, path_w, 26, 6, FM_COLOR_BG, 255);
    graphics_draw_rounded_rect(path_x, cy + 6, path_w, 26, 6, FM_COLOR_BORDER);

    /* Adres Metni */
    ui_draw_text(g_fm.cwd_path, path_x + 10, cy + 11, FM_COLOR_TEXT_MAIN, FM_COLOR_BG, 12.0f);
}

void fm_draw_file_list(int cx, int cy, int cw, int ch) {
    /* 1. Tablo Başlığı */
    graphics_fill_rect(cx, cy, cw, COL_HEADER_HEIGHT, FM_COLOR_TOOLBAR);
    graphics_fill_rect(cx, cy + COL_HEADER_HEIGHT - 1, cw, 1, FM_COLOR_BORDER);

    ui_draw_text("Ad", cx + 44, cy + 5, FM_COLOR_TEXT_MUTED, FM_COLOR_TOOLBAR, 11.0f);
    ui_draw_text("Boyut", cx + (cw - 110), cy + 5, FM_COLOR_TEXT_MUTED, FM_COLOR_TOOLBAR, 11.0f);

    /* 2. Liste Gövdesi */
    int list_y = cy + COL_HEADER_HEIGHT;
    int list_h = ch - COL_HEADER_HEIGHT;

    graphics_fill_rect(cx, list_y, cw, list_h, FM_COLOR_BG);

    int visible_rows = list_h / ROW_HEIGHT;
    int start_index  = g_fm.scroll_offset;
    int end_index    = start_index + visible_rows;
    if (end_index > g_fm.item_count) end_index = g_fm.item_count;

    int draw_y = list_y + 4;
    for (int i = start_index; i < end_index; i++) {
        bool is_selected = (i == g_fm.selected_index);
        
        if (is_selected) {
            fill_rounded_rect_alpha(cx + 6, draw_y, cw - 12, ROW_HEIGHT - 4, 6, FM_COLOR_ACCENT, 200);
        }

        uint32_t row_fg = is_selected ? graphics_rgb(255, 255, 255) : FM_COLOR_TEXT_MAIN;
        uint32_t row_bg = is_selected ? FM_COLOR_ACCENT : FM_COLOR_BG;

        /* Sadece folder.png ve file.png İkon Çizimi */
        fm_draw_icon(cx + 12, draw_y + 4, g_fm.items[i].is_dir);

        /* Dosya / Dizin Adı */
        ui_draw_text(g_fm.items[i].name, cx + 44, draw_y + 9, row_fg, row_bg, 12.0f);

        /* Boyut Bilgisi */
        char size_str[32];
        fm_format_size(g_fm.items[i].size, g_fm.items[i].is_dir, size_str, sizeof(size_str));
        ui_draw_text(size_str, cx + (cw - 110), draw_y + 9, 
                     is_selected ? graphics_rgb(230, 230, 230) : FM_COLOR_TEXT_MUTED, 
                     row_bg, 11.0f);

        draw_y += ROW_HEIGHT;
    }

    /* 3. Kaydirma cubugu (oge sayisi gorunen satirlari asarsa) */
    if (g_fm.item_count > visible_rows && visible_rows > 0) {
        int track_x = cx + cw - 6;
        int track_y = list_y + 6;
        int track_h = list_h - 12;
        if (track_h > 0) {
            fill_rounded_rect_alpha(track_x, track_y, 3, track_h, 1,
                                    FM_COLOR_BORDER, 180);
            int thumb_h = (track_h * visible_rows) / g_fm.item_count;
            if (thumb_h < 20) thumb_h = 20;
            if (thumb_h > track_h) thumb_h = track_h;
            int max_off = g_fm.item_count - visible_rows;
            int thumb_y = track_y;
            if (max_off > 0) {
                thumb_y += ((track_h - thumb_h) * g_fm.scroll_offset) / max_off;
            }
            fill_rounded_rect_alpha(track_x, thumb_y, 3, thumb_h, 1,
                                    FM_COLOR_ACCENT, 230);
        }
    }
}

void fm_draw_statusbar(int cx, int cy, int cw, int ch) {
    (void)ch;
    graphics_fill_rect(cx, cy, cw, STATUSBAR_HEIGHT, FM_COLOR_TOOLBAR);
    graphics_fill_rect(cx, cy, cw, 1, FM_COLOR_BORDER);

    char status_str[128];
    if (g_fm.selected_index >= 0 && g_fm.selected_index < g_fm.item_count) {
        k_strlcpy(status_str, "Secili: ", sizeof(status_str));
        k_strlcat(status_str, g_fm.items[g_fm.selected_index].name, sizeof(status_str));
        
        if (!g_fm.items[g_fm.selected_index].is_dir) {
            k_strlcat(status_str, " (", sizeof(status_str));
            char sz_buf[32];
            fm_format_size(g_fm.items[g_fm.selected_index].size, false, sz_buf, sizeof(sz_buf));
            k_strlcat(status_str, sz_buf, sizeof(status_str));
            k_strlcat(status_str, ")", sizeof(status_str));
        }
    } else {
        k_strlcpy(status_str, "Toplam Oge: ", sizeof(status_str));
        
        char count_buf[16];
        int val = g_fm.item_count, pos = 0;
        if (val == 0) count_buf[pos++] = '0';
        else {
            char temp[16]; int tpos = 0;
            while (val > 0) { temp[tpos++] = '0' + (val % 10); val /= 10; }
            while (tpos > 0) { count_buf[pos++] = temp[--tpos]; }
        }
        count_buf[pos] = '\0';
        k_strlcat(status_str, count_buf, sizeof(status_str));
    }

    ui_draw_text(status_str, cx + 12, cy + 5, FM_COLOR_TEXT_MUTED, FM_COLOR_TOOLBAR, 11.0f);
}

/* ============================================================================
 * ETKİLEŞİM VE KLAVYE / FARE YÖNETİMİ
 * ============================================================================ */

void fm_draw(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win;

    graphics_fill_rect(cx, cy, cw, ch, FM_COLOR_BG);

    int content_h = ch - TOOLBAR_HEIGHT - STATUSBAR_HEIGHT;
    
    fm_draw_toolbar(cx, cy, cw);
    fm_draw_file_list(cx, cy + TOOLBAR_HEIGHT, cw, content_h);
    fm_draw_statusbar(cx, cy + ch - STATUSBAR_HEIGHT, cw, STATUSBAR_HEIGHT);
}

void fm_handle_mouse(int win_id, int mouse_x, int mouse_y, uint8_t buttons) {
    if (win_id != g_fm.win_id || !(buttons & 0x01)) return;

    /* 1. Araç Çubuğu Etkileşimi */
    if (mouse_y >= 0 && mouse_y < TOOLBAR_HEIGHT) {
        if (mouse_x >= 8 && mouse_x <= 36) {
            fm_go_up_directory();
        } else if (mouse_x >= 42 && mouse_x <= 70) {
            fm_refresh_list();
        }
        return;
    }

    int content_top = TOOLBAR_HEIGHT;
    int content_bottom = fm_current_content_height() - STATUSBAR_HEIGHT;

    /* 2. Tam Genişlikte Dosya Listesi Etkileşimi */
    int list_top = content_top + COL_HEADER_HEIGHT;
    if (mouse_y >= list_top && mouse_y < content_bottom) {
        int clicked_row = (mouse_y - list_top - 4) / ROW_HEIGHT + g_fm.scroll_offset;
        
        if (clicked_row >= 0 && clicked_row < g_fm.item_count) {
            uint32_t now = kclock_ms();

            /* kcompat ayni fiziksel tiklamayi birden fazla kez teslim eder.
             * Ilk isleme (ornegin .kapp baslatma ya da dizin degistirme)
             * 40 ms'den uzun surebilir; bu yuzden tekrar penceresini islem
             * bittikten sonra baslatiriz. */
            if ((now - g_fm_dup_ms) < FM_CLICK_DEDUPE_MS) {
                return;
            }

            bool is_double = (g_fm_last_click_row == clicked_row) &&
                             ((now - g_fm_last_click_ms) <= FM_DOUBLE_CLICK_MS);

            if (is_double) {
                if (g_fm.selected_index != clicked_row) {
                    fm_select_item(clicked_row);
                }
                g_fm_last_click_row = -1;
                fm_open_selected();
                g_fm_dup_ms = kclock_ms();
            } else {
                fm_select_item(clicked_row);
                g_fm_last_click_row = clicked_row;
                g_fm_last_click_ms = now;
                g_fm_dup_ms = kclock_ms();
            }
        }
        return;
    }
}

void fm_handle_wheel(int win_id, int mouse_x, int mouse_y, int delta) {
    (void)mouse_x;
    if (!g_fm.active || win_id != g_fm.win_id || delta == 0) return;

    int list_top = TOOLBAR_HEIGHT + COL_HEADER_HEIGHT;
    int content_bottom = fm_current_content_height() - STATUSBAR_HEIGHT;

    /* Tekerlek yalnizca dosya listesi uzerindeyken kaydirir. */
    if (mouse_y < list_top || mouse_y >= content_bottom) return;

    int visible_rows = (content_bottom - list_top) / ROW_HEIGHT;
    if (visible_rows < 1) visible_rows = 1;
    int max_offset = g_fm.item_count - visible_rows;
    if (max_offset < 0) max_offset = 0;

    /* delta > 0 = teker yukari -> daha yukaridaki ogeler gorunur. */
    g_fm.scroll_offset -= delta;
    if (g_fm.scroll_offset < 0) g_fm.scroll_offset = 0;
    if (g_fm.scroll_offset > max_offset) g_fm.scroll_offset = max_offset;
}

void fm_handle_key(int win_id, char ch, uint8_t scancode) {
    if (win_id != g_fm.win_id) return;

    (void)ch;

    if (scancode == 0x48) { /* YUKARI OK */
        if (g_fm.selected_index > 0) {
            g_fm.selected_index--;
        }
    } else if (scancode == 0x50) { /* AŞAĞI OK */
        if (g_fm.selected_index < g_fm.item_count - 1) {
            g_fm.selected_index++;
        }
    } else if (scancode == 0x1C) { /* ENTER */
        fm_open_selected();
    } else if (scancode == 0x0E) { /* BACKSPACE */
        fm_go_up_directory();
    } else if (scancode == 0x3F || ch == 'r' || ch == 'R') { /* F5 / R */
        fm_refresh_list();
    }

    /* Secili oge gorunur alanda kalsin (klavye ile gezinirken kaydir). */
    if (g_fm.selected_index >= 0) {
        int list_top = TOOLBAR_HEIGHT + COL_HEADER_HEIGHT;
        int content_bottom = fm_current_content_height() - STATUSBAR_HEIGHT;
        int visible_rows = (content_bottom - list_top) / ROW_HEIGHT;
        if (visible_rows < 1) visible_rows = 1;
        if (g_fm.selected_index < g_fm.scroll_offset) {
            g_fm.scroll_offset = g_fm.selected_index;
        } else if (g_fm.selected_index >= g_fm.scroll_offset + visible_rows) {
            g_fm.scroll_offset = g_fm.selected_index - visible_rows + 1;
        }
        if (g_fm.scroll_offset < 0) g_fm.scroll_offset = 0;
    }
}

void fm_update(void) {
    /* Periyodik güncelleme mantığı */
}

/* ============================================================================
 * UYGULAMA YAŞAM DÖNGÜSÜ
 * ============================================================================ */

static void fm_on_close(int win_id) {
    (void)win_id;
    g_fm.active = false;
}

void fm_open(void) {
    if (g_fm.active) return;

    int win = opa_window_create("Dosya Yoneticisi", 640, 420, (void*)fm_draw);
    if (win < 0) return;

    g_fm.win_id = win;
    g_fm.active = true;

    /* Başlangıç Dizini */
    fm_change_directory(ramfs_root(), "/");

    /* Callback Bağlantıları */
    gui_set_mouse_callback(win, fm_handle_mouse);
    gui_set_wheel_callback(win, fm_handle_wheel);
    gui_set_key_callback(win, fm_handle_key);
    gui_set_close_callback(win, fm_on_close);
}

void fm_close(void) {
    if (g_fm.active) {
        close_window(g_fm.win_id);
        g_fm.active = false;
    }
}

/* ============================================================================
 * KAPP GIRISI
 * ============================================================================ */
int main(void) {
    /* RAMFS aynasini cekirdekten doldur, sonra pencereyi ac. */
    ramfs_init();

    /* Cekirdek gui.c filemanager penceresine fare olayini hem kayitli
     * callback'e hem dogrudan fm_handle_mouse'a verir; ayni davranis. */
    kcompat_set_mouse_repeat(2);

    fm_open();
    if (!g_fm.active) {
        kaya_logf("[FILEMANAGER] pencere acilamadi");
        return 20;
    }

    kaya_logf("[FILEMANAGER] start pid=%d win=%d", kaya_getpid(), g_fm.win_id);

    while (kcompat_pump()) {
        kaya_sleep_ms(20);
    }

    kcompat_shutdown();
    kaya_logf("[FILEMANAGER] exit");
    return 0;
}