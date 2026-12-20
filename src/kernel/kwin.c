/* ==============================================================================
 * KayaOS Ring3 Pencere Yoneticisi (kwin) -- M3
 * ------------------------------------------------------------------------------
 * .kapp uygulamalarinin sahip oldugu pencereleri, kare tabanli cizim
 * listelerini ve klavye/fare olay kuyrugunu yonetir. GUI'nin draw_cb'si
 * cekirdek baglaminda calisir; bu yuzden uygulama kodu ASLA buradan
 * cagrilmaz, yalnizca onceden kopyalanmis cizim listesi oynatilir.
 * ============================================================================== */
#include "kernel/kwin.h"
#include "kernel/gui.h"
#include "kernel/graphics.h"
#include "kernel/process.h"
#include "kernel/keyboard.h"

#include <stddef.h>
#include <stdbool.h>

extern void kserial_write(const char *s);
extern void *kmalloc(size_t size);
extern int gui_draw_png(const char *asset_name, int dest_x, int dest_y);
extern void fill_rounded_rect_alpha(int x, int y, int w, int h, int r,
                                    uint32_t color, uint8_t alpha);
extern void notepad_open(const char *path);

#define KWIN_MAX_WINDOWS   4
#define KWIN_MAX_OPS       256
#define KWIN_TEXT_MAX      64
#define KWIN_EVENT_QUEUE   32

#define KWIN_OP_NONE       0
#define KWIN_OP_RECT       1
#define KWIN_OP_TEXT       2
#define KWIN_OP_PIXELS     3
#define KWIN_OP_TEXT_FT    4
#define KWIN_OP_LINE       5
#define KWIN_OP_PNG        6
#define KWIN_OP_ROUND      7
#define KWIN_OP_ROUND_ALPHA 8

/* Canvas siniri: 640x480 = 307200 piksel (1.2 MB/tampon). Uygulamalar
 * pencere icerigi kadar buyuk tek bir canvas gonderebilir. */
#define KWIN_CANVAS_MAX_PIXELS (640 * 480)

typedef struct {
    int type;
    int x, y, w, h;
    int x0, y0, x1, y1;
    uint32_t color;
    uint32_t bg;
    int scale;
    int size_x10;
    char text[KWIN_TEXT_MAX];
} kwin_op_t;

typedef struct {
    int used;
    int win_id;                 /* GUI pencere indeksi */
    uint32_t owner_pid;
    int alive;                  /* pencere hala acik mi? */
    int in_frame;

    kwin_op_t ops[2][KWIN_MAX_OPS];
    int op_count[2];
    int front;                  /* GUI'nin cizdigi tampon indeksi */

    /* M4 canvas: iki tampon (front/back). op listesiyle ayni indeksleri
     * kullanir; kwin_end() ikisini birlikte cevirir. Bellek ilk kullanimda
     * ayrilir ve slot yeniden kullanildiginda korunur. */
    uint32_t *canvas_buf[2];
    int canvas_cap[2];          /* piksel kapasitesi */
    int canvas_w[2];
    int canvas_h[2];

    kwin_event_t events[KWIN_EVENT_QUEUE];
    int ev_head;
    int ev_tail;
    int ev_count;

    uint32_t last_mouse_x;
    uint32_t last_mouse_y;
    int last_mouse_buttons;
    int focused;                /* M5: KWIN_EV_FOCUS durumu */
    int last_key_pressed;       /* M5: son tus olayi (tekrar filtresi) */
} kwin_slot_t;

static kwin_slot_t g_slots[KWIN_MAX_WINDOWS];

/* --- Kucuk seri log yardimcilari ------------------------------------------- */

static void kwin_log_uint(uint32_t v) {
    char buf[12];
    int i = 11;
    buf[11] = '\0';
    if (v == 0) buf[--i] = '0';
    while (v > 0 && i > 0) { buf[--i] = (char)('0' + (v % 10u)); v /= 10u; }
    kserial_write(&buf[i]);
}

static void kwin_log_int(int v) {
    if (v < 0) { kserial_write("-"); v = -v; }
    kwin_log_uint((uint32_t)v);
}

static kwin_slot_t *kwin_find(int win_id) {
    for (int i = 0; i < KWIN_MAX_WINDOWS; i++) {
        if (g_slots[i].used && g_slots[i].win_id == win_id) return &g_slots[i];
    }
    return NULL;
}

static kwin_slot_t *kwin_alloc_slot(void) {
    for (int i = 0; i < KWIN_MAX_WINDOWS; i++) {
        if (!g_slots[i].used) return &g_slots[i];
    }
    return NULL;
}

/* --- Olay kuyrugu ----------------------------------------------------------- */

static void kwin_push_event(kwin_slot_t *slot, const kwin_event_t *ev) {
    if (slot == NULL || !slot->used) return;
    if (slot->ev_count >= KWIN_EVENT_QUEUE) {
        /* Kuyruk dolu: en eski olayi dusur, yenisini kabul et. */
        slot->ev_head = (slot->ev_head + 1) % KWIN_EVENT_QUEUE;
        slot->ev_count--;
    }
    slot->events[slot->ev_tail] = *ev;
    slot->ev_tail = (slot->ev_tail + 1) % KWIN_EVENT_QUEUE;
    slot->ev_count++;
}

/* --- GUI geri cagrilari ----------------------------------------------------- */

static void kwin_gui_draw(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)cw; (void)ch;
    if (win == NULL) return;

    kwin_slot_t *slot = (kwin_slot_t *)win->user_data;
    if (slot == NULL || !slot->used) return;

    int f = slot->front;
    for (int i = 0; i < slot->op_count[f]; i++) {
        const kwin_op_t *op = &slot->ops[f][i];
        if (op->type == KWIN_OP_RECT) {
            graphics_fill_rect(cx + op->x, cy + op->y, op->w, op->h, op->color);
        } else if (op->type == KWIN_OP_TEXT) {
            graphics_draw_text(cx + op->x, cy + op->y, op->text,
                               op->color, op->bg, op->scale);
        } else if (op->type == KWIN_OP_PIXELS) {
            if (slot->canvas_buf[f] != NULL &&
                slot->canvas_w[f] == op->w && slot->canvas_h[f] == op->h) {
                graphics_blit_rgb(cx + op->x, cy + op->y, op->w, op->h,
                                  slot->canvas_buf[f]);
            }
        } else if (op->type == KWIN_OP_TEXT_FT) {
            ui_draw_text(op->text, cx + op->x, cy + op->y,
                         op->color, op->bg, (float)op->size_x10 / 10.0f);
        } else if (op->type == KWIN_OP_LINE) {
            graphics_draw_line(cx + op->x0, cy + op->y0,
                               cx + op->x1, cy + op->y1, op->color);
        } else if (op->type == KWIN_OP_PNG) {
            gui_draw_png(op->text, cx + op->x, cy + op->y);
        } else if (op->type == KWIN_OP_ROUND) {
            graphics_draw_rounded_rect(cx + op->x, cy + op->y,
                                       op->w, op->h, op->scale, op->color);
        } else if (op->type == KWIN_OP_ROUND_ALPHA) {
            fill_rounded_rect_alpha(cx + op->x, cy + op->y,
                                    op->w, op->h, op->scale,
                                    op->color, (uint8_t)op->bg);
        }
    }
}

static void kwin_gui_key(int win_id, char ch, uint8_t scancode, int pressed, uint8_t mods) {
    kwin_slot_t *slot = kwin_find(win_id);
    if (slot == NULL) return;

    kwin_event_t ev;
    ev.type = KWIN_EV_KEY;
    ev.ch = (int)(unsigned char)ch;
    ev.scancode = (int)scancode;
    ev.x = 0; ev.y = 0; ev.buttons = 0;
    ev.pressed = pressed ? 1 : 0;
    ev.mods = (int)mods;
    ev.wheel = 0;
    kwin_push_event(slot, &ev);

    /* M3/M4 testleri basilma olaylarini sayar; birakma olayini loglamiyoruz. */
    if (pressed && ch >= 32 && ch <= 126) {
        kserial_write("[KWIN] Tus: ");
        char s[2] = { ch, '\0' };
        kserial_write(s);
        kserial_write(" (win=");
        kwin_log_int(win_id);
        kserial_write(")\n");
    }
}

static void kwin_gui_mouse(int win_id, int x, int y, uint8_t buttons) {
    kwin_slot_t *slot = kwin_find(win_id);
    if (slot == NULL) return;

    /* GUI icerik alanini win->x + 1'den baslatir; fare olayi ise win->x'e
     * gore gelir. Aradaki 1 piksellik farki burada normalize ediyoruz. */
    int rx = x - 1;
    if (rx < 0) rx = 0;

    kwin_event_t ev;
    ev.type = KWIN_EV_MOUSE;
    ev.ch = 0;
    ev.scancode = 0;
    ev.x = rx;
    ev.y = y;
    ev.buttons = (int)buttons;
    ev.pressed = 1;
    ev.mods = (int)keyboard_get_mods();
    ev.wheel = 0;
    kwin_push_event(slot, &ev);

    kserial_write("[KWIN] Fare: x=");
    kwin_log_int(rx);
    kserial_write(" y=");
    kwin_log_int(y);
    kserial_write(" buton=");
    kwin_log_int((int)buttons);
    kserial_write(" (win=");
    kwin_log_int(win_id);
    kserial_write(")\n");

    slot->last_mouse_x = (uint32_t)rx;
    slot->last_mouse_y = (uint32_t)y;
    slot->last_mouse_buttons = (int)buttons;
}

static void kwin_gui_mouse_move(int win_id, int x, int y, uint8_t buttons) {
    kwin_slot_t *slot = kwin_find(win_id);
    if (slot == NULL) return;

    int rx = x - 1;
    if (rx < 0) rx = 0;

    kwin_event_t ev;
    ev.type = KWIN_EV_MOUSE_MOVE;
    ev.ch = 0;
    ev.scancode = 0;
    ev.x = rx;
    ev.y = y;
    ev.buttons = (int)buttons;
    ev.pressed = 0;
    ev.mods = (int)keyboard_get_mods();
    ev.wheel = 0;
    kwin_push_event(slot, &ev);

    slot->last_mouse_x = (uint32_t)rx;
    slot->last_mouse_y = (uint32_t)y;
    slot->last_mouse_buttons = (int)buttons;
}

static void kwin_gui_wheel(int win_id, int x, int y, int delta) {
    kwin_slot_t *slot = kwin_find(win_id);
    if (slot == NULL || delta == 0) return;

    int rx = x - 1;
    if (rx < 0) rx = 0;

    kwin_event_t ev;
    ev.type = KWIN_EV_WHEEL;
    ev.ch = 0;
    ev.scancode = 0;
    ev.x = rx;
    ev.y = y;
    ev.buttons = 0;
    ev.pressed = 1;
    ev.mods = (int)keyboard_get_mods();
    ev.wheel = delta;
    kwin_push_event(slot, &ev);

    kserial_write("[KWIN] Tekerlek: delta=");
    kwin_log_int(delta);
    kserial_write(" x=");
    kwin_log_int(rx);
    kserial_write(" y=");
    kwin_log_int(y);
    kserial_write(" (win=");
    kwin_log_int(win_id);
    kserial_write(")\n");
}

static void kwin_gui_close(int win_id) {
    kwin_slot_t *slot = kwin_find(win_id);
    if (slot == NULL) return;

    slot->alive = 0;

    kwin_event_t ev;
    ev.type = KWIN_EV_CLOSE;
    ev.ch = 0;
    ev.scancode = 0;
    ev.x = 0; ev.y = 0; ev.buttons = 0;
    ev.pressed = 0;
    ev.mods = 0;
    ev.wheel = 0;
    kwin_push_event(slot, &ev);

    kserial_write("[KWIN] Pencere kapatildi (win=");
    kwin_log_int(win_id);
    kserial_write(", pid=");
    kwin_log_uint(slot->owner_pid);
    kserial_write(")\n");
}

/* --- Cekirdek API ----------------------------------------------------------- */

int kwin_create(const char *title, int width, int height) {
    if (title == NULL) title = "KayaOS Uygulamasi";

    process_t *cur = process_get_current();
    if (cur == NULL) return -1;

    kwin_slot_t *slot = kwin_alloc_slot();
    if (slot == NULL) {
        kserial_write("[KWIN] Pencere havuzu dolu.\n");
        return -2;
    }

    if (width < 120) width = 120;
    if (height < 80) height = 80;
    if (width > (int)graphics_width() - 80) width = (int)graphics_width() - 80;
    if (height > (int)graphics_height() - 80) height = (int)graphics_height() - 80;

    int win = opa_window_create(title, width, height, kwin_gui_draw);
    if (win < 0) {
        kserial_write("[KWIN] GUI penceresi olusturulamadi.\n");
        return -3;
    }

    /* Ayni GUI pencere indeksini tasiyan eski bir slot kalmissa (pencere GUI
     * tarafindan kapatilmis ama uygulama henuz destroy cagirmamis), onu
     * serbest birak. Aksi halde iki slot ayni win_id'yi paylasir ve olaylar
     * yanlis surece gidebilir. */
    for (int i = 0; i < KWIN_MAX_WINDOWS; i++) {
        if (g_slots[i].used && g_slots[i].win_id == win) {
            g_slots[i].used = 0;
            g_slots[i].alive = 0;
        }
    }

    slot->used = 1;
    slot->win_id = win;
    slot->owner_pid = cur->pid;
    slot->alive = 1;
    slot->in_frame = 0;
    slot->op_count[0] = 0;
    slot->op_count[1] = 0;
    slot->front = 0;
    slot->canvas_w[0] = 0;
    slot->canvas_h[0] = 0;
    slot->canvas_w[1] = 0;
    slot->canvas_h[1] = 0;
    slot->ev_head = 0;
    slot->ev_tail = 0;
    slot->ev_count = 0;
    slot->focused = 0;
    slot->last_key_pressed = 0;

    gui_window_set_user_data(win, slot);
    gui_set_key_ex_callback(win, kwin_gui_key);
    gui_set_mouse_callback(win, kwin_gui_mouse);
    gui_set_mouse_move_callback(win, kwin_gui_mouse_move);
    gui_set_wheel_callback(win, kwin_gui_wheel);
    gui_set_close_callback(win, kwin_gui_close);

    kserial_write("[KWIN] Pencere acildi (win=");
    kwin_log_int(win);
    kserial_write(", pid=");
    kwin_log_uint(cur->pid);
    kserial_write(", baslik=");
    kserial_write(title);
    kserial_write(")\n");

    return win;
}

int kwin_destroy(int win) {
    kwin_slot_t *slot = kwin_find(win);
    if (slot == NULL) return -1;

    if (slot->alive) close_window(win);
    slot->alive = 0;
    slot->used = 0;
    return 0;
}

int kwin_set_title(int win, const char *title) {
    kwin_slot_t *slot = kwin_find(win);
    if (slot == NULL || title == NULL) return -1;
    gui_window_set_title(win, title);
    return 0;
}

int kwin_begin(int win) {
    kwin_slot_t *slot = kwin_find(win);
    if (slot == NULL || !slot->alive) return -1;
    int back = 1 - slot->front;
    slot->op_count[back] = 0;
    slot->in_frame = 1;
    return 0;
}

static kwin_op_t *kwin_next_op(kwin_slot_t *slot) {
    if (slot == NULL || !slot->alive || !slot->in_frame) return NULL;
    int back = 1 - slot->front;
    if (slot->op_count[back] >= KWIN_MAX_OPS) return NULL;
    kwin_op_t *op = &slot->ops[back][slot->op_count[back]++];
    op->type = KWIN_OP_NONE;
    op->x = op->y = op->w = op->h = 0;
    op->x0 = op->y0 = op->x1 = op->y1 = 0;
    op->color = 0;
    op->bg = 0;
    op->scale = 1;
    op->size_x10 = 120;
    op->text[0] = '\0';
    return op;
}

int kwin_rect(int win, int x, int y, int w, int h, uint32_t color) {
    kwin_slot_t *slot = kwin_find(win);
    if (w <= 0 || h <= 0) return -1;
    kwin_op_t *op = kwin_next_op(slot);
    if (op == NULL) return -1;
    op->type = KWIN_OP_RECT;
    op->x = x; op->y = y; op->w = w; op->h = h;
    op->color = color;
    return 0;
}

int kwin_text(int win, int x, int y, const char *text,
              uint32_t color, uint32_t bg, int scale) {
    kwin_slot_t *slot = kwin_find(win);
    if (text == NULL) return -1;
    kwin_op_t *op = kwin_next_op(slot);
    if (op == NULL) return -1;

    op->type = KWIN_OP_TEXT;
    op->x = x; op->y = y;
    op->color = color;
    op->bg = bg;
    if (scale < 1) scale = 1;
    if (scale > 3) scale = 3;
    op->scale = scale;

    int i = 0;
    while (text[i] != '\0' && i < KWIN_TEXT_MAX - 1) {
        op->text[i] = text[i];
        i++;
    }
    op->text[i] = '\0';
    return 0;
}

/* --- M4: canvas / FreeType / cizgi ---------------------------------------- */

static uint32_t *kwin_canvas_ensure(kwin_slot_t *slot, int idx, int need) {
    if (slot->canvas_buf[idx] != NULL && slot->canvas_cap[idx] >= need) {
        return slot->canvas_buf[idx];
    }
    /* kfree() no-op oldugu icin eski tampon bilerek birakilir; slotlar
     * yeniden kullanildiginda ayni boyut tekrar tahsis edilmez. */
    uint32_t *buf = (uint32_t *)kmalloc((size_t)need * sizeof(uint32_t));
    if (buf == NULL) return NULL;
    slot->canvas_buf[idx] = buf;
    slot->canvas_cap[idx] = need;
    return buf;
}

int kwin_pixels(int win, int x, int y, int w, int h, const uint32_t *pixels) {
    kwin_slot_t *slot = kwin_find(win);
    if (slot == NULL || !slot->alive || !slot->in_frame) return -1;
    if (pixels == NULL || w <= 0 || h <= 0) return -1;
    if ((int64_t)w * (int64_t)h > KWIN_CANVAS_MAX_PIXELS) return -2;

    int back = 1 - slot->front;
    uint32_t *dst = kwin_canvas_ensure(slot, back, w * h);
    if (dst == NULL) return -3;

    /* Kullanici tamponunu syscall aninda kopyala. Ust bayt (alfa) atilir;
     * renkler 0x00RRGGBB. */
    int total = w * h;
    for (int i = 0; i < total; i++) dst[i] = pixels[i] & 0x00FFFFFFu;

    slot->canvas_w[back] = w;
    slot->canvas_h[back] = h;

    /* Ayni kare icinde ikinci bir canvas gonderilirse yeni op eklemek
     * yerine mevcut PIXELS op'unu guncelle (tek canvas yuzeyi). */
    kwin_op_t *op = NULL;
    for (int i = slot->op_count[back] - 1; i >= 0; i--) {
        if (slot->ops[back][i].type == KWIN_OP_PIXELS) {
            op = &slot->ops[back][i];
            break;
        }
    }
    if (op == NULL) {
        op = kwin_next_op(slot);
        if (op == NULL) return -4;
    }
    op->type = KWIN_OP_PIXELS;
    op->x = x; op->y = y; op->w = w; op->h = h;
    return 0;
}

int kwin_text_ft(int win, int x, int y, const char *text,
                 uint32_t color, uint32_t bg, int size_x10) {
    kwin_slot_t *slot = kwin_find(win);
    if (text == NULL) return -1;
    kwin_op_t *op = kwin_next_op(slot);
    if (op == NULL) return -1;

    op->type = KWIN_OP_TEXT_FT;
    op->x = x; op->y = y;
    op->color = color;
    op->bg = bg;
    if (size_x10 < 60) size_x10 = 60;      /* 6.0 px */
    if (size_x10 > 400) size_x10 = 400;    /* 40.0 px */
    op->size_x10 = size_x10;

    int i = 0;
    while (text[i] != '\0' && i < KWIN_TEXT_MAX - 1) {
        op->text[i] = text[i];
        i++;
    }
    op->text[i] = '\0';
    return 0;
}

int kwin_line(int win, int x0, int y0, int x1, int y1, uint32_t color) {
    kwin_slot_t *slot = kwin_find(win);
    kwin_op_t *op = kwin_next_op(slot);
    if (op == NULL) return -1;
    op->type = KWIN_OP_LINE;
    op->x0 = x0; op->y0 = y0;
    op->x1 = x1; op->y1 = y1;
    op->color = color;
    return 0;
}

int kwin_text_ft_width(const char *text, int size_x10) {
    if (text == NULL) return 0;
    if (size_x10 < 60) size_x10 = 60;
    if (size_x10 > 400) size_x10 = 400;
    return ui_text_width(text, (float)size_x10 / 10.0f);
}

/* --- M9: PNG / yuvarlatilmis dikdortgen / kopruler --------------------- */
int kwin_png(int win, int x, int y, const char *asset) {
    kwin_slot_t *slot = kwin_find(win);
    if (asset == NULL || asset[0] == '\0') return -1;
    kwin_op_t *op = kwin_next_op(slot);
    if (op == NULL) return -1;
    op->type = KWIN_OP_PNG;
    op->x = x; op->y = y;
    int i = 0;
    while (asset[i] != '\0' && i < KWIN_TEXT_MAX - 1) {
        op->text[i] = asset[i];
        i++;
    }
    op->text[i] = '\0';
    return 0;
}

int kwin_round(int win, int x, int y, int w, int h, int radius, uint32_t color) {
    kwin_slot_t *slot = kwin_find(win);
    if (w <= 0 || h <= 0) return -1;
    kwin_op_t *op = kwin_next_op(slot);
    if (op == NULL) return -1;
    op->type = KWIN_OP_ROUND;
    op->x = x; op->y = y; op->w = w; op->h = h;
    op->scale = radius;
    op->color = color;
    return 0;
}

int kwin_round_alpha(int win, int x, int y, int w, int h, int radius,
                     uint32_t color, int alpha) {
    kwin_slot_t *slot = kwin_find(win);
    if (w <= 0 || h <= 0) return -1;
    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;
    kwin_op_t *op = kwin_next_op(slot);
    if (op == NULL) return -1;
    op->type = KWIN_OP_ROUND_ALPHA;
    op->x = x; op->y = y; op->w = w; op->h = h;
    op->scale = radius;
    op->color = color;
    op->bg = (uint32_t)alpha;
    return 0;
}

int kwin_notify(const char *text) {
    if (text == NULL) return -1;
    gui_notify(text);
    return 0;
}

int kwin_open_notepad(const char *path) {
    notepad_open(path);
    return 0;
}

int kwin_end(int win) {
    kwin_slot_t *slot = kwin_find(win);
    if (slot == NULL || !slot->alive || !slot->in_frame) return -1;
    slot->front = 1 - slot->front;
    slot->in_frame = 0;
    return 0;
}

int kwin_poll(int win, kwin_event_t *out) {
    kwin_slot_t *slot = kwin_find(win);
    if (slot == NULL || out == NULL) return -1;

    /* M5: odak degisimini sentezle. GUI'nin en ustteki penceresi odaklidir. */
    int focused = (slot->alive && gui_top_window_id() == win) ? 1 : 0;
    if (focused != slot->focused) {
        slot->focused = focused;
        kwin_event_t fev;
        fev.type = KWIN_EV_FOCUS;
        fev.ch = 0;
        fev.scancode = 0;
        fev.x = focused;
        fev.y = 0;
        fev.buttons = 0;
        fev.pressed = focused;
        fev.mods = 0;
        fev.wheel = 0;
        kwin_push_event(slot, &fev);
    }

    if (slot->ev_count <= 0) return 0;

    *out = slot->events[slot->ev_head];
    slot->ev_head = (slot->ev_head + 1) % KWIN_EVENT_QUEUE;
    slot->ev_count--;
    return 1;
}

int kwin_alive(int win) {
    kwin_slot_t *slot = kwin_find(win);
    return (slot != NULL && slot->alive) ? 1 : 0;
}

int kwin_get_size(int win, int *out_w, int *out_h) {
    kwin_slot_t *slot = kwin_find(win);
    if (slot == NULL || !slot->alive) return -1;

    int cw = 0, ch = 0;
    if (gui_window_content_size(win, &cw, &ch) != 0) return -1;
    if (out_w) *out_w = cw;
    if (out_h) *out_h = ch;
    return 0;
}

bool kwin_is_kapp_gui_window(int gui_win_id) {
    for (int i = 0; i < KWIN_MAX_WINDOWS; i++) {
        if (g_slots[i].used && g_slots[i].alive && g_slots[i].win_id == gui_win_id) {
            return true;
        }
    }
    return false;
}

void kwin_close_owner(uint32_t pid) {
    for (int i = 0; i < KWIN_MAX_WINDOWS; i++) {
        kwin_slot_t *slot = &g_slots[i];
        if (!slot->used || slot->owner_pid != pid) continue;

        int win = slot->win_id;
        if (slot->alive) close_window(win);
        slot->alive = 0;
        slot->used = 0;

        kserial_write("[KWIN] Sahip cikti, pencere temizlendi (pid=");
        kwin_log_uint(pid);
        kserial_write(")\n");
    }
}
