#include "kernel/libk.h"

static settings_state_t g_settings;

/* System APIs */
extern void fill_rounded_rect_alpha(int x, int y, int w, int h, int r, uint32_t color, uint8_t alpha);
extern void fill_circle(int cx, int cy, int r, uint32_t color);
extern void gui_notify(const char *text);
extern void gui_mark_dirty(int win_id);

extern void gui_set_cursor(const char *bmp_path);
extern void gui_set_wallpaper(const char *bmp_path);
extern void gui_set_taskbar_position(int position);
extern int  gui_get_taskbar_position(void);

/* Yerel Yenileme (Dirty) Bayrağı */
static bool s_is_dirty = true;

/* Önbelleklenmiş Hover (Üstüne Gelme) Durumları */
static int s_hover_tab    = -1;
static int s_hover_cursor = -1;
static int s_hover_wp     = -1;
static int s_hover_tb     = -1;

/* Dosya Yolları */
static const char *s_cursor_paths[2] = {
    "cursor.bmp",
    "cursor_white.bmp"
};

static const char *s_wallpaper_paths[3] = {
    "wallpaper.bmp",
    "wl2.bmp",
    "wl3.bmp"
};

/* -------------------------------------------------------------------------- */
/* ARAYÜZ ÇİZİMİ (Sadece Dirty Olduğunda Çağrılır)                           */
/* -------------------------------------------------------------------------- */
void settings_draw(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win;

    /* Çizim yapıldığı an dirty durumunu sıfırla */
    s_is_dirty = false;

    /* ---- RENK PALETİ ---- */
    uint32_t bg_main       = graphics_rgb(23, 24, 29);
    uint32_t sidebar_bg    = graphics_rgb(18, 19, 23);
    uint32_t card_bg       = graphics_rgb(30, 32, 40);
    uint32_t card_hover    = graphics_rgb(38, 41, 52);
    uint32_t border_col    = graphics_rgb(50, 53, 64);
    uint32_t text_col      = graphics_rgb(224, 227, 232);
    uint32_t dim_text      = graphics_rgb(120, 126, 138);
    uint32_t accent        = graphics_rgb(80, 150, 250);
    uint32_t active_tab_bg = graphics_rgb(45, 92, 168);

    /* 1. Arka Plan */
    graphics_fill_rect(cx, cy, cw, ch, bg_main);

    /* 2. Sol Bölme (Sidebar) */
    int sidebar_w = 140;
    graphics_fill_rect(cx, cy, sidebar_w, ch, sidebar_bg);
    graphics_fill_rect(cx + sidebar_w - 1, cy, 1, ch, border_col);

    ui_draw_text("Ayarlar", cx + 16, cy + 16, text_col, sidebar_bg, 15.0f);

    /* Sidebar Sekmesi: Gorunum */
    int tab_y = cy + 50;
    bool tab_hover = (s_hover_tab == 0);
    uint32_t tab_bg = (g_settings.current_tab == 0) ? active_tab_bg : (tab_hover ? card_hover : sidebar_bg);
    
    fill_rounded_rect_alpha(cx + 8, tab_y, sidebar_w - 16, 32, 6, tab_bg, 255);
    ui_draw_text("Gorunum", cx + 20, tab_y + 8, graphics_rgb(255, 255, 255), tab_bg, 13.0f);

    /* 3. Sağ İçerik Alanı */
    int content_x = cx + sidebar_w + 20;
    int content_y = cy + 20;

    ui_draw_text("Gorunum Ayarlari", content_x, content_y, text_col, bg_main, 16.0f);
    
    /* --- BÖLÜM 1: Fare İmleci Rengi --- */
    int section1_y = content_y + 35;
    ui_draw_text("Fare Imleci", content_x, section1_y, dim_text, bg_main, 12.0f);

    int card_w = 160;
    int card_h = 42;
    int cursor_cards_y = section1_y + 20;
    const char *cursor_names[2] = { "Siyah (cursor.bmp)", "Beyaz (cursorwhite.bmp)" };

    for (int i = 0; i < 2; i++) {
        int card_x = content_x + (i * (card_w + 12));
        bool is_selected = (g_settings.selected_cursor == i);
        bool hover = (s_hover_cursor == i);

        uint32_t c_bg = is_selected ? graphics_rgb(35, 55, 90) : (hover ? card_hover : card_bg);
        fill_rounded_rect_alpha(card_x, cursor_cards_y, card_w, card_h, 8, c_bg, 255);
        graphics_draw_rounded_rect(card_x, cursor_cards_y, card_w, card_h, 8, is_selected ? accent : border_col);

        fill_circle(card_x + 16, cursor_cards_y + (card_h / 2), 6, is_selected ? accent : border_col);
        if (is_selected) {
            fill_circle(card_x + 16, cursor_cards_y + (card_h / 2), 2, graphics_rgb(255, 255, 255));
        }

        ui_draw_text(cursor_names[i], card_x + 30, cursor_cards_y + 13, text_col, c_bg, 11.0f);
    }

    /* --- BÖLÜM 2: Duvar Kağıdı Seçimi --- */
    int section2_y = cursor_cards_y + card_h + 25;
    ui_draw_text("Masaustu Duvar Kagidi", content_x, section2_y, dim_text, bg_main, 12.0f);

    int wp_cards_y = section2_y + 20;
    int wp_card_w = 110;
    int wp_card_h = 60;
    const char *wp_names[3] = { "wallpaper.bmp", "wl2.bmp", "wl3.bmp" };

    for (int i = 0; i < 3; i++) {
        int card_x = content_x + (i * (wp_card_w + 10));
        bool is_selected = (g_settings.selected_wallpaper == i);
        bool hover = (s_hover_wp == i);

        uint32_t c_bg = is_selected ? graphics_rgb(35, 55, 90) : (hover ? card_hover : card_bg);
        fill_rounded_rect_alpha(card_x, wp_cards_y, wp_card_w, wp_card_h, 8, c_bg, 255);
        graphics_draw_rounded_rect(card_x, wp_cards_y, wp_card_w, wp_card_h, 8, is_selected ? accent : border_col);

        graphics_fill_rect(card_x + 8, wp_cards_y + 8, wp_card_w - 16, 26, graphics_rgb(15, 16, 20));
        fill_circle(card_x + (wp_card_w / 2), wp_cards_y + 21, 5, is_selected ? accent : dim_text);

        ui_draw_text(wp_names[i], card_x + 10, wp_cards_y + 40, text_col, c_bg, 11.0f);
    }

    /* --- BÖLÜM 3: Görev Çubuğu Konumu --- */
    int section3_y = wp_cards_y + wp_card_h + 25;
    ui_draw_text("Gorev Cubugu Konumu", content_x, section3_y, dim_text, bg_main, 12.0f);

    int tb_cards_y = section3_y + 20;
    int tb_card_w = 160;
    int tb_card_h = 42;
    const char *tb_names[2] = { "Ustte", "Altta" };
    int current_tb_pos = gui_get_taskbar_position();

    for (int i = 0; i < 2; i++) {
        int card_x = content_x + (i * (tb_card_w + 12));
        bool is_selected = (current_tb_pos == i);
        bool hover = (s_hover_tb == i);

        uint32_t c_bg = is_selected ? graphics_rgb(35, 55, 90) : (hover ? card_hover : card_bg);
        fill_rounded_rect_alpha(card_x, tb_cards_y, tb_card_w, tb_card_h, 8, c_bg, 255);
        graphics_draw_rounded_rect(card_x, tb_cards_y, tb_card_w, tb_card_h, 8, is_selected ? accent : border_col);

        fill_circle(card_x + 16, tb_cards_y + (tb_card_h / 2), 6, is_selected ? accent : border_col);
        if (is_selected) {
            fill_circle(card_x + 16, tb_cards_y + (tb_card_h / 2), 2, graphics_rgb(255, 255, 255));
        }

        ui_draw_text(tb_names[i], card_x + 30, tb_cards_y + 13, text_col, c_bg, 11.0f);
    }
}

/* -------------------------------------------------------------------------- */
/* ETKİLEŞİM VE OLAYLAR (Dirty Kontrolü Burada Yapılır)                     */
/* -------------------------------------------------------------------------- */
void settings_handle_mouse(int win_id, int mouse_x, int mouse_y, uint8_t buttons) {
    if (win_id != g_settings.win_id) return;

    int sidebar_w = 140;
    int content_x = sidebar_w + 20;

    int new_hover_tab    = -1;
    int new_hover_cursor = -1;
    int new_hover_wp     = -1;
    int new_hover_tb     = -1;

    /* 1. Sidebar Tab Hover */
    if (mouse_x >= 8 && mouse_x < sidebar_w - 8 && mouse_y >= 50 && mouse_y < 82) {
        new_hover_tab = 0;
    }

    /* 2. Cursor Cards Hover */
    int cursor_cards_y = 75;
    int card_w = 160;
    int card_h = 42;
    if (mouse_y >= cursor_cards_y && mouse_y < cursor_cards_y + card_h) {
        for (int i = 0; i < 2; i++) {
            int card_x = content_x + (i * (card_w + 12));
            if (mouse_x >= card_x && mouse_x < card_x + card_w) {
                new_hover_cursor = i;
                break;
            }
        }
    }

    /* 3. Wallpaper Cards Hover */
    int wp_cards_y = 182;
    int wp_card_w = 110;
    int wp_card_h = 60;
    if (mouse_y >= wp_cards_y && mouse_y < wp_cards_y + wp_card_h) {
        for (int i = 0; i < 3; i++) {
            int card_x = content_x + (i * (wp_card_w + 10));
            if (mouse_x >= card_x && mouse_x < card_x + wp_card_w) {
                new_hover_wp = i;
                break;
            }
        }
    }

    /* 4. Taskbar Position Hover */
    int tb_cards_y = 267;
    int tb_card_w = 160;
    int tb_card_h = 42;
    if (mouse_y >= tb_cards_y && mouse_y < tb_cards_y + tb_card_h) {
        for (int i = 0; i < 2; i++) {
            int card_x = content_x + (i * (tb_card_w + 12));
            if (mouse_x >= card_x && mouse_x < card_x + tb_card_w) {
                new_hover_tb = i;
                break;
            }
        }
    }

    /* Hover durumu değiştiyse DIRTY yap */
    if (new_hover_tab != s_hover_tab || new_hover_cursor != s_hover_cursor ||
        new_hover_wp != s_hover_wp || new_hover_tb != s_hover_tb) {
        
        s_hover_tab    = new_hover_tab;
        s_hover_cursor = new_hover_cursor;
        s_hover_wp     = new_hover_wp;
        s_hover_tb     = new_hover_tb;
        
        s_is_dirty = true;
    }

    /* TIKLAMA İŞLEMLERİ */
    if (buttons & 0x01) {
        if (new_hover_cursor != -1 && g_settings.selected_cursor != new_hover_cursor) {
            g_settings.selected_cursor = new_hover_cursor;
            gui_set_cursor(s_cursor_paths[new_hover_cursor]);
            gui_notify("Imlec degistirildi.");
            s_is_dirty = true;
        } 
        else if (new_hover_wp != -1 && g_settings.selected_wallpaper != new_hover_wp) {
            g_settings.selected_wallpaper = new_hover_wp;
            gui_set_wallpaper(s_wallpaper_paths[new_hover_wp]);
            gui_notify("Duvar kagidi degistirildi.");
            s_is_dirty = true;
        } 
        else if (new_hover_tb != -1 && gui_get_taskbar_position() != new_hover_tb) {
            gui_set_taskbar_position(new_hover_tb);
            gui_notify(new_hover_tb == 0 ? "Gorev cubugu ustte." : "Gorev cubugu altta.");
            s_is_dirty = true;
        }
    }

}

/* -------------------------------------------------------------------------- */
/* LIFECYCLE MANAGEMENT                                                       */
/* -------------------------------------------------------------------------- */
static void settings_on_close(int win_id) {
    (void)win_id;
    g_settings.active = false;
    s_hover_tab    = -1;
    s_hover_cursor = -1;
    s_hover_wp     = -1;
    s_hover_tb     = -1;
}

void settings_open(void) {
    if (g_settings.active) return;

    g_settings.current_tab = 0;
    s_is_dirty = true;

    int win = opa_window_create("Ayarlar", 540, 400, (void*)settings_draw);
    if (win < 0) return;

    g_settings.win_id = win;
    g_settings.active = true;

    gui_set_mouse_callback(win, settings_handle_mouse);
    gui_set_close_callback(win, settings_on_close);
}

void settings_close(void) {
    if (g_settings.active) {
        close_window(g_settings.win_id);
        g_settings.active = false;
    }
}

static settings_state_t g_settings;
// ... (senin yazdığın ayarlar çizim ve mouse fonksiyonlarının tamamı) ...

/* ELF Başlangıç Noktası */
int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    // Ayarlar penceremi aç
    settings_open();

    // Event Loop (Pencere açık olduğu sürece çalışır)
    while (g_settings.active) {
        // Kernel'dan klavye/fare etkileşimlerini dinle
        // yield veya sys_wait_event ile işlemciyi dinlenmeye bırakabilirsin
    }

    return 0;
}