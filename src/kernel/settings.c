#include "kernel/libk.h"

static settings_state_t g_settings;

/* System APIs */
extern void fill_rounded_rect_alpha(int x, int y, int w, int h, int r, uint32_t color, uint8_t alpha);
extern void fill_circle(int cx, int cy, int r, uint32_t color);
extern void gui_notify(const char *text);
extern void gui_mark_dirty(int win_id);

extern void gui_set_cursor(const char *bmp_path);
extern void gui_set_taskbar_position(int position);
extern int  gui_get_taskbar_position(void);

/* Koyu Neo-Dark / Siyaha Yakın Mavi Tema Renkleri */
#define SETTINGS_BG_MAIN        graphics_rgb(17, 19, 25)
#define SETTINGS_BG_SIDEBAR     graphics_rgb(12, 14, 19)
#define SETTINGS_CARD_BG        graphics_rgb(24, 27, 36)
#define SETTINGS_CARD_HOVER     graphics_rgb(31, 36, 49)
#define SETTINGS_CARD_SELECTED  graphics_rgb(18, 29, 48)
#define SETTINGS_BORDER         graphics_rgb(42, 48, 64)
#define SETTINGS_TEXT_MAIN      graphics_rgb(243, 244, 246)
#define SETTINGS_TEXT_MUTED     graphics_rgb(148, 156, 172)
#define SETTINGS_ACCENT_BLUE    graphics_rgb(29, 78, 137)
#define SETTINGS_ACCENT_GLOW    graphics_rgb(43, 108, 176)
#define SETTINGS_ACTIVE_TAB     graphics_rgb(20, 34, 58)

/* Yerleşim Sabitleri */
#define SETTINGS_SIDEBAR_W      152
#define SETTINGS_CARD_W         176
#define SETTINGS_CARD_H         48
#define SETTINGS_CARD_GAP       12

/* Yerel Yenileme & Hover Durumları */
static bool s_is_dirty = true;
static int s_hover_tab    = -1;
static int s_hover_cursor = -1;
static int s_hover_tb     = -1;

static const char *s_cursor_paths[2] = {
    "cursorblack.png",
    "cursorwhite.png"
};

static const char *s_cursor_labels[2] = {
    "Siyah İmleç",
    "Beyaz İmleç"
};

static const char *s_tb_labels[2] = {
    "Üstte",
    "Altta"
};

/* -------------------------------------------------------------------------- */
/* YARDIMCI ÇİZİM FONKSİYONLARI                                              */
/* -------------------------------------------------------------------------- */
static void draw_option_card(int x, int y, int w, int h,
                             const char *label, const char *sublabel,
                             bool selected, bool hovered) {
    uint32_t bg = selected ? SETTINGS_CARD_SELECTED : (hovered ? SETTINGS_CARD_HOVER : SETTINGS_CARD_BG);
    uint32_t border = selected ? SETTINGS_ACCENT_GLOW : (hovered ? SETTINGS_ACCENT_BLUE : SETTINGS_BORDER);

    fill_rounded_rect_alpha(x, y, w, h, 8, bg, 255);
    graphics_draw_rounded_rect(x, y, w, h, 8, border);

    if (selected) {
        graphics_fill_rect(x + 1, y + 6, 3, h - 12, SETTINGS_ACCENT_GLOW);
    }

    int radio_x = x + 18;
    int radio_y = y + (h / 2);
    fill_circle(radio_x, radio_y, 6, selected ? SETTINGS_ACCENT_GLOW : SETTINGS_BORDER);
    if (selected) {
        fill_circle(radio_x, radio_y, 2, SETTINGS_TEXT_MAIN);
    }

    if (sublabel) {
        ui_draw_text(label, x + 34, y + 9, SETTINGS_TEXT_MAIN, bg, 12.0f);
        ui_draw_text(sublabel, x + 34, y + 25, SETTINGS_TEXT_MUTED, bg, 10.0f);
    } else {
        ui_draw_text(label, x + 34, y + ((h - 12) / 2), SETTINGS_TEXT_MAIN, bg, 12.0f);
    }
}

/* -------------------------------------------------------------------------- */
/* ARAYÜZ ÇİZİMİ                                                              */
/* -------------------------------------------------------------------------- */
void settings_draw(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win;
    s_is_dirty = false;

    /* 1. Ana Pencere Arka Planı */
    graphics_fill_rect(cx, cy, cw, ch, SETTINGS_BG_MAIN);

    /* 2. Sol Menü (Sidebar) */
    graphics_fill_rect(cx, cy, SETTINGS_SIDEBAR_W, ch, SETTINGS_BG_SIDEBAR);
    graphics_fill_rect(cx + SETTINGS_SIDEBAR_W - 1, cy, 1, ch, SETTINGS_BORDER);

    ui_draw_text_bold("Ayarlar", cx + 18, cy + 18, SETTINGS_TEXT_MAIN, SETTINGS_BG_SIDEBAR, 15.0f);
    ui_draw_text("KayaOS GUI", cx + 18, cy + 38, SETTINGS_TEXT_MUTED, SETTINGS_BG_SIDEBAR, 10.0f);

    int tab_y = cy + 68;
    bool tab_hover = (s_hover_tab == 0);
    uint32_t tab_bg = (g_settings.current_tab == 0)
        ? SETTINGS_ACTIVE_TAB
        : (tab_hover ? SETTINGS_CARD_HOVER : SETTINGS_BG_SIDEBAR);

    fill_rounded_rect_alpha(cx + 10, tab_y, SETTINGS_SIDEBAR_W - 20, 34, 7, tab_bg, 255);
    if (g_settings.current_tab == 0) {
        graphics_fill_rect(cx + 10, tab_y + 7, 3, 20, SETTINGS_ACCENT_GLOW);
    }
    ui_draw_text("Görünüm", cx + 22, tab_y + 10, SETTINGS_TEXT_MAIN, tab_bg, 12.0f);

    /* 3. Sağ İçerik Alanı */
    int content_x = cx + SETTINGS_SIDEBAR_W + 24;
    int content_y = cy + 20;
    int content_w = cw - SETTINGS_SIDEBAR_W - 48;

    ui_draw_text_bold("Görünüm", content_x, content_y, SETTINGS_TEXT_MAIN, SETTINGS_BG_MAIN, 16.0f);
    ui_draw_text("İmleç ve görev çubuğu tercihlerini yönetin",
                 content_x, content_y + 22, SETTINGS_TEXT_MUTED, SETTINGS_BG_MAIN, 11.0f);

    graphics_fill_rect(content_x, content_y + 44, content_w, 1, SETTINGS_BORDER);

    /* --- Bölüm 1: Fare İmleci --- */
    int sec1_y = content_y + 58;
    ui_draw_text_bold("FARE İMLECİ", content_x, sec1_y, SETTINGS_TEXT_MUTED, SETTINGS_BG_MAIN, 10.0f);

    int cursor_y = sec1_y + 20;
    const char *cursor_subs[2] = { "Koyu tema uyumu", "Açık kontrast" };

    for (int i = 0; i < 2; i++) {
        int card_x = content_x + (i * (SETTINGS_CARD_W + SETTINGS_CARD_GAP));
        draw_option_card(card_x, cursor_y, SETTINGS_CARD_W, SETTINGS_CARD_H,
                         s_cursor_labels[i], cursor_subs[i],
                         g_settings.selected_cursor == i, s_hover_cursor == i);
    }

    /* --- Bölüm 2: Görev Çubuğu Konumu --- */
    int sec2_y = cursor_y + SETTINGS_CARD_H + 28;
    ui_draw_text_bold("GÖREV ÇUBUĞU KONUMU", content_x, sec2_y, SETTINGS_TEXT_MUTED, SETTINGS_BG_MAIN, 10.0f);

    int tb_y = sec2_y + 20;
    int current_tb_pos = gui_get_taskbar_position();
    const char *tb_subs[2] = { "Ekran üst kenarı", "Ekran alt kenarı" };

    for (int i = 0; i < 2; i++) {
        int card_x = content_x + (i * (SETTINGS_CARD_W + SETTINGS_CARD_GAP));
        draw_option_card(card_x, tb_y, SETTINGS_CARD_W, SETTINGS_CARD_H,
                         s_tb_labels[i], tb_subs[i],
                         current_tb_pos == i, s_hover_tb == i);
    }
}

/* -------------------------------------------------------------------------- */
/* ETKİLEŞİM VE OLAYLAR                                                       */
/* -------------------------------------------------------------------------- */
void settings_handle_mouse(int win_id, int mouse_x, int mouse_y, uint8_t buttons) {
    if (win_id != g_settings.win_id) return;

    int content_x = SETTINGS_SIDEBAR_W + 24;
    int cursor_y  = 20 + 58 + 20;
    int tb_y      = cursor_y + SETTINGS_CARD_H + 28 + 20;

    int new_hover_tab    = -1;
    int new_hover_cursor = -1;
    int new_hover_tb     = -1;

    if (mouse_x >= 10 && mouse_x < SETTINGS_SIDEBAR_W - 10 && mouse_y >= 68 && mouse_y < 102) {
        new_hover_tab = 0;
    }

    if (mouse_y >= cursor_y && mouse_y < cursor_y + SETTINGS_CARD_H) {
        for (int i = 0; i < 2; i++) {
            int card_x = content_x + (i * (SETTINGS_CARD_W + SETTINGS_CARD_GAP));
            if (mouse_x >= card_x && mouse_x < card_x + SETTINGS_CARD_W) {
                new_hover_cursor = i;
                break;
            }
        }
    }

    if (mouse_y >= tb_y && mouse_y < tb_y + SETTINGS_CARD_H) {
        for (int i = 0; i < 2; i++) {
            int card_x = content_x + (i * (SETTINGS_CARD_W + SETTINGS_CARD_GAP));
            if (mouse_x >= card_x && mouse_x < card_x + SETTINGS_CARD_W) {
                new_hover_tb = i;
                break;
            }
        }
    }

    if (new_hover_tab != s_hover_tab ||
        new_hover_cursor != s_hover_cursor ||
        new_hover_tb != s_hover_tb) {
        s_hover_tab    = new_hover_tab;
        s_hover_cursor = new_hover_cursor;
        s_hover_tb     = new_hover_tb;
        s_is_dirty     = true;
    }

    if (buttons & 0x01) {
        if (new_hover_cursor != -1 && g_settings.selected_cursor != new_hover_cursor) {
            g_settings.selected_cursor = new_hover_cursor;
            gui_set_cursor(s_cursor_paths[new_hover_cursor]);
            gui_notify("İmleç güncellendi.");
            s_is_dirty = true;
        } else if (new_hover_tb != -1 && gui_get_taskbar_position() != new_hover_tb) {
            gui_set_taskbar_position(new_hover_tb);
            gui_notify(new_hover_tb == 0 ? "Görev çubuğu üstte." : "Görev çubuğu altta.");
            s_is_dirty = true;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* YAŞAM DÖNGÜSÜ                                                             */
/* -------------------------------------------------------------------------- */
static void settings_on_close(int win_id) {
    (void)win_id;
    g_settings.active = false;
    s_hover_tab    = -1;
    s_hover_cursor = -1;
    s_hover_tb     = -1;
}

void settings_open(void) {
    if (g_settings.active) return;

    g_settings.current_tab = 0;
    s_is_dirty = true;

    int win = opa_window_create("Ayarlar", 560, 340, (void *)settings_draw);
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