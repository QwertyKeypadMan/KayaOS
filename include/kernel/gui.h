#ifndef LTHU_GUI_H
#define LTHU_GUI_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * SABİTLER (CONSTANTS)
 * ========================================================================= */
#define GUI_MENU_MAX_ITEMS   12
#define GUI_MENU_MAX_TITLES  8
#define GUI_MENUBAR_HEIGHT   24

#define COLOR_BG_DARK        graphics_rgb(10, 11, 14)     /* Derin OLED Siyahı */
#define COLOR_TOPBAR_BG      graphics_rgb(18, 20, 26)     /* Şeffaf Cam Görev Çubuğu */
#define COLOR_WIN_BG         graphics_rgb(20, 22, 28)     /* Pencere İç Gövdesi */
#define COLOR_WIN_TITLE_ACT  graphics_rgb(32, 36, 48)     /* Aktif Pencere Başlık Çubuğu */
#define COLOR_WIN_TITLE_INA  graphics_rgb(22, 24, 32)     /* Pasif Başlık Çubuğu */
#define COLOR_BORDER_SUBTLE  graphics_rgb(50, 56, 72)     /* İnce Glassmorphic Kenarlık */
#define COLOR_ACCENT_BLUE    graphics_rgb(59, 130, 246)   /* Canlı Mavi Vurgu (Tailwind-style) */
#define COLOR_HOVER_BG       graphics_rgb(42, 48, 64)     /* Yumuşak Hover Arka Planı */
#define COLOR_TEXT_MAIN      graphics_rgb(243, 244, 246)   /* Yüksek Kontrast Ana Metin */
#define COLOR_TEXT_MUTED     graphics_rgb(156, 163, 175)   /* Sönük/İkincil Metin */

/* Ek Vurgu ve Işık Renkleri */
#define COLOR_ACCENT_GLOW    graphics_rgb(96, 165, 250)   /* Aktif Pencere Üst Çizgisi */
#define COLOR_ACCENT_RED     graphics_rgb(239, 68, 68)
#define COLOR_ACCENT_YELLOW  graphics_rgb(245, 158, 11)
#define COLOR_ACCENT_GREEN   graphics_rgb(34, 197, 94)
#define COLOR_GLASS_HI       graphics_rgb(255, 255, 255)

/* =========================================================================
 * VERİ YAPILARI VE TİP TANIMLARI
 * ========================================================================= */
struct gui_window;

typedef void (*gui_draw_cb_t)(struct gui_window *win, int cx, int cy, int cw, int ch);
typedef void (*menu_item_callback_t)(void);
typedef void (*save_dialog_cb_t)(const char *filename, bool saved);

/* Pencere Yapısı */
typedef struct gui_window {
    int x, y, w, h;
    char title[64];
    bool open;
    bool dragging;
    int drag_off_x, drag_off_y;
    bool is_app;
    gui_draw_cb_t draw_cb;
    void *user_data;            /* Uygulama/katman ozel verisi (kwin slotu) */

    /* Serbest yeniden boyutlandirma (kenardan surukleme) durumu */
    bool resizing;
    int  resize_edge;           /* GUI_RESIZE_LEFT/RIGHT/BOTTOM bit maskesi */
    int  resize_start_mouse_x;
    int  resize_start_mouse_y;
    int  resize_orig_x, resize_orig_y;
    int  resize_orig_w, resize_orig_h;
} gui_window_t;

/* Yeniden boyutlandirma kenar bit maskeleri (gui.c icinde kullanilir,
 * disariya da acik ki gerekirse baska modul de referans verebilsin). */
#define GUI_RESIZE_NONE    0
#define GUI_RESIZE_LEFT    1
#define GUI_RESIZE_RIGHT   2
#define GUI_RESIZE_BOTTOM  4

/* Menü Elemanı Yapısı */
typedef struct {
    char title[64];
    menu_item_callback_t callback;
    bool is_separator;
    bool enabled;
} gui_menu_item_t;


typedef struct {
    char title[64];
    int x, w;
    gui_menu_item_t items[64];
    int item_count;
} gui_menu_t;

/* Menü Başlığı Yapısı */
typedef struct {
    char title[64];
    gui_menu_item_t items[GUI_MENU_MAX_ITEMS];
    int item_count;
    int x_offset;
    int width;
} gui_menu_header_t;

/* Menü Çubuğu (MenuBar) Yapısı */
typedef struct {
    gui_menu_header_t headers[GUI_MENU_MAX_TITLES];
    int header_count;
    int active_menu;   /* -1: Açık menü yok, >=0: Açık olan menünün indeksi */
    int hovered_item;  /* -1: Vurgulanan öge yok, >=0: Vurgulanan alt öge indeksi */
    int height;
} gui_menubar_t;

/* =========================================================================
 * TEMEL GUI VE ÇİZİM API FONKSİYONLARI
 * ========================================================================= */

/**
 * @brief Lthu OS Grafik Arayüz (GUI) alt sistemini başlatır.
 *        Pencere yöneticisini ve LVGL motorunu ayağa kaldırır.
 */
void gui_init(void);

/**
 * @brief Fare girdilerini ve GUI durumunu günceller.
 */
void gui_update(int mouse_x, int mouse_y, bool mouse_clicked);

/**
 * @brief Sag tik (right-click) durumunu GUI'ye bildirir. gui_update()'in
 *        imzasi degismesin diye ayri bir setter olarak eklendi -- kernel
 *        ana dongusu bunu HER KAREDE, gui_update()'ten hemen once cagirmali.
 */
void gui_set_right_click(bool right_down);

/**
 * @brief Fare tekerlegi hareketini biriktirir; gui_update() bir sonraki
 *        karede imlecin altindaki pencereye iletir. +1 yukari, -1 asagi.
 */
void gui_add_wheel(int delta);

/**
 * @brief Pencereye tekerlek callback'i baglar (Ring3 kwin koprusu).
 */
typedef void (*gui_wheel_cb_t)(int win_id, int x, int y, int delta);
void gui_set_wheel_callback(int win_id, gui_wheel_cb_t cb);

/**
 * @brief Tüm masaüstünü, görev çubuğunu, pencereleri ve LVGL içeriklerini ekrana çizer.
 */
void gui_draw(void);

/**
 * @brief Ekrana belirtilen renk ve boyutta metin çizer.
 */
void ui_draw_text(const char *text, int x, int y,
                  uint32_t foreground, uint32_t background,
                  float font_size);

/* Ayri font dosyalariyla (assets/a_italic.ttf, assets/a_bold.ttf) cizim.
 * O font asset'i bulunamazsa/yuklenemezse NORMAL fonta zarifce duser --
 * hicbir zaman hata vermez ya da bos birakmaz. */
void ui_draw_text_italic(const char *text, int x, int y,
                          uint32_t foreground, uint32_t background,
                          float font_size);
void ui_draw_text_bold(const char *text, int x, int y,
                        uint32_t foreground, uint32_t background,
                        float font_size);

/* Metnin gercek piksel genisligi (ortalamak/hizalama icin). FreeType
 * fontu yoksa 8x8 fontun genisligine duser. */
int ui_text_width(const char *text, float font_size);

/* =========================================================================
 * PENCERE YÖNETİMİ VE OPA UYGULAMA API
 * ========================================================================= */

/**
 * @brief OPA uygulamaları için boş, başlığı verilmiş yeni bir pencere açar.
 * @return Başarılı olursa pencere indeksini (>=0), yer yoksa -1 döner.
 */
int opa_window_create(const char *title, int custom_w, int custom_h, gui_draw_cb_t draw_cb);

/* Pencere olay/veri kancalari. Ring3 uygulama pencereleri (kwin.c) bu
 * setter'lar uzerinden klavye, fare ve kapatma olaylarini alir. */
void gui_set_key_callback(int win_id, void (*cb)(int win_id, char ch, uint8_t scancode));
/* M5: basma/birakma + modifier bilgisi isteyen pencereler icin genisletilmis
 * klavye kancasi. Kayitliysa eski (2 argumanli) kanca cagrilmaz. */
void gui_set_key_ex_callback(int win_id,
                             void (*cb)(int win_id, char ch, uint8_t scancode,
                                        int pressed, uint8_t mods));
void gui_set_close_callback(int win_id, void (*cb)(int win_id));
void gui_set_mouse_callback(int win_id, void (*cb)(int win_id, int x, int y, uint8_t buttons));
/* M5: imlec her hareket ettiginde (icerik alaninda) cagrilir. */
void gui_set_mouse_move_callback(int win_id,
                                 void (*cb)(int win_id, int x, int y, uint8_t buttons));
void gui_window_set_user_data(int win_id, void *data);

/* M5: genisletilmis tus dagitimi. keyboard.c / kernel.c kullanir. */
void gui_dispatch_key_ex(char ch, uint8_t scancode, int pressed, uint8_t mods);
/* Eski sozlesme (yalnizca basilma + karakter). */
int gui_top_window_id(void);
/* Eski sozlesme (yalnizca basilma + karakter). */
void gui_dispatch_key(char ch, uint8_t scancode);

/**
 * @brief Belirtilen indeksteki pencereyi kapatır.
 */
void close_window(int idx);
void gui_window_set_title(int win_id, const char *title);
/* Acik bir pencerenin guncel icerik alani genislik/yuksekligini dondurur.
 * Pencere tasindiginda/buyutuldugunde (maximize/snap/resize) deger gunceldir. */
int gui_window_content_size(int win_id, int *out_w, int *out_h);

/**
 * @brief Ekranın altında kısa süreli bir bildirim (toast) gösterir.
 */
void gui_notify(const char *text);

/* =========================================================================
 * MENUBAR API
 * ========================================================================= */
void gui_menubar_init(gui_menubar_t *mb);
int  gui_menubar_add_menu(gui_menubar_t *mb, const char *title);
bool gui_menubar_add_item(gui_menubar_t *mb, int menu_idx, const char *label, menu_item_callback_t cb);
bool gui_menubar_add_separator(gui_menubar_t *mb, int menu_idx);
void gui_draw_menubar(gui_menubar_t *mb, int x, int y, int w);
bool gui_menubar_handle_mouse(gui_menubar_t *mb, int mouse_x, int mouse_y, uint8_t buttons, bool is_click);

/* =========================================================================
 * SAVE DIALOG API
 * ========================================================================= */
void gui_show_save_dialog(const char *default_filename, int parent_win_id, save_dialog_cb_t cb);
bool gui_save_dialog_is_open(void);
int  gui_save_dialog_get_win_id(void);
// Dosyanın en üstüne eklenecek prototipler:
void draw_statusbar(void);
void draw_xbar(void);


#ifdef __cplusplus
}
#endif

#endif // LTHU_GUI_H