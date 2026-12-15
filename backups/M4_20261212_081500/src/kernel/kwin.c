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

#include <stddef.h>
#include <stdbool.h>

extern void kserial_write(const char *s);

#define KWIN_MAX_WINDOWS   4
#define KWIN_MAX_OPS       128
#define KWIN_TEXT_MAX      64
#define KWIN_EVENT_QUEUE   32

#define KWIN_OP_NONE       0
#define KWIN_OP_RECT       1
#define KWIN_OP_TEXT       2

typedef struct {
    int type;
    int x, y, w, h;
    uint32_t color;
    uint32_t bg;
    int scale;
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

    kwin_event_t events[KWIN_EVENT_QUEUE];
    int ev_head;
    int ev_tail;
    int ev_count;

    uint32_t last_mouse_x;
    uint32_t last_mouse_y;
    int last_mouse_buttons;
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
        }
    }
}

static void kwin_gui_key(int win_id, char ch, uint8_t scancode) {
    kwin_slot_t *slot = kwin_find(win_id);
    if (slot == NULL) return;

    kwin_event_t ev;
    ev.type = KWIN_EV_KEY;
    ev.ch = (int)(unsigned char)ch;
    ev.scancode = (int)scancode;
    ev.x = 0; ev.y = 0; ev.buttons = 0;
    kwin_push_event(slot, &ev);

    if (ch >= 32 && ch <= 126) {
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

static void kwin_gui_close(int win_id) {
    kwin_slot_t *slot = kwin_find(win_id);
    if (slot == NULL) return;

    slot->alive = 0;

    kwin_event_t ev;
    ev.type = KWIN_EV_CLOSE;
    ev.ch = 0;
    ev.scancode = 0;
    ev.x = 0; ev.y = 0; ev.buttons = 0;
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
    slot->ev_head = 0;
    slot->ev_tail = 0;
    slot->ev_count = 0;

    gui_window_set_user_data(win, slot);
    gui_set_key_callback(win, kwin_gui_key);
    gui_set_mouse_callback(win, kwin_gui_mouse);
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
    op->color = 0;
    op->bg = 0;
    op->scale = 1;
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
