#include "kernel/notepad.h"
#include "kernel/gui.h"
#include "kernel/graphics.h"
#include "kernel/ramfs.h"
#include "kernel/kstring.h"
#include "kernel/keyboard.h"

static notepad_state_t g_np;

extern void fill_rounded_rect_alpha(int x, int y, int w, int h, int r, uint32_t color, uint8_t alpha);
extern void fill_circle(int cx, int cy, int r, uint32_t color);
extern void gui_notify(const char *text);

/* ---- Yerlesim ---- */
#define NP_BAR_H     34
#define NP_STATUS_H  22
#define NP_GUTTER_W  44
#define NP_SCROLL_W  10
#define NP_CELL_W    9     /* sabit hucre: imlec her zaman harfle hizali */
#define NP_ROW_H     18
#define NP_PAD       6
#define NP_UNDO_MAX  2048

/* ---- Arac cubugu ---- */
enum { B_NEW, B_OPEN, B_SAVE, B_SAVEAS, B_UNDO, B_REDO, B_FIND, B_WRAP, B_COUNT };
static const char *s_btn_label[B_COUNT] = { "Yeni", "Ac", "Kaydet", "Farkli", "Geri", "Ileri", "Bul", "Kaydir" };
static const int   s_btn_w[B_COUNT]     = { 46, 34, 62, 58, 46, 46, 38, 60 };

/* ---- Alt pencere (modal) ---- */
typedef enum { M_NONE, M_OPEN, M_SAVEAS, M_FIND, M_CONFIRM } np_mode_t;
static np_mode_t s_mode = M_NONE;
static char s_input[128];
static int  s_input_len = 0;
static char s_pending_path[128];   /* onaydan sonra acilacak dosya ("" = yeni/sor) */
static int  s_pending = 0;         /* 1 = yeni belge, 2 = ac */

/* ---- Gorunum ---- */
static bool s_wrap = true;
static bool s_follow = true;       /* imleci ekranda tut */
static int  s_cols = 60, s_rows = 18, s_cw = 638, s_ch = 370;
static int  s_goal_col = -1;       /* yukari/asagi ok icin hedef kolon */
static int  s_frame = 0;

/* ---- Geri al / yinele ---- */
typedef struct { int pos; int group; char c; bool insert; } np_op_t;
static np_op_t s_ops[NP_UNDO_MAX];
static int s_op_count = 0, s_op_top = 0, s_group = 0;

/* -------------------------------------------------------------------------- */
/* TEMEL METIN ISLEMLERI                                                       */
/* -------------------------------------------------------------------------- */
static void raw_insert(int pos, char c) {
    for (int i = g_np.text_len; i > pos; i--) g_np.buffer[i] = g_np.buffer[i - 1];
    g_np.buffer[pos] = c;
    g_np.buffer[++g_np.text_len] = '\0';
    g_np.cursor_pos = pos + 1;
}

static void raw_delete(int pos) {
    for (int i = pos; i < g_np.text_len - 1; i++) g_np.buffer[i] = g_np.buffer[i + 1];
    g_np.buffer[--g_np.text_len] = '\0';
    g_np.cursor_pos = pos;
}

static void update_line_col(void) {
    int line = 1, col = 1;
    for (int i = 0; i < g_np.cursor_pos; i++) {
        if (g_np.buffer[i] == '\n') { line++; col = 1; }
        else col++;
    }
    g_np.current_line = line;
    g_np.current_col = col;
}

static void cursor_moved(void) {
    s_follow = true;
    update_line_col();
}

static void record(int pos, char c, bool insert) {
    if (s_op_top == NP_UNDO_MAX) {          /* dolduysa en eski yariyi at */
        for (int i = 0; i < NP_UNDO_MAX / 2; i++) s_ops[i] = s_ops[i + NP_UNDO_MAX / 2];
        s_op_top = NP_UNDO_MAX / 2;
    }
    s_ops[s_op_top].pos = pos;
    s_ops[s_op_top].c = c;
    s_ops[s_op_top].insert = insert;
    s_ops[s_op_top].group = s_group;
    s_op_count = ++s_op_top;
}

static void edit_insert(char c) {
    if (g_np.text_len >= NOTEPAD_MAX_BUFFER - 1) { gui_notify("Belge dolu!"); return; }
    record(g_np.cursor_pos, c, true);
    raw_insert(g_np.cursor_pos, c);
    g_np.modified = true;
    s_goal_col = -1;
    cursor_moved();
}

static void edit_delete(int pos) {
    if (pos < 0 || pos >= g_np.text_len) return;
    record(pos, g_np.buffer[pos], false);
    raw_delete(pos);
    g_np.modified = true;
    s_goal_col = -1;
    cursor_moved();
}

static void do_undo(void) {
    if (s_op_top == 0) return;
    int group = s_ops[s_op_top - 1].group;
    while (s_op_top > 0 && s_ops[s_op_top - 1].group == group) {
        np_op_t *op = &s_ops[--s_op_top];
        if (op->insert) raw_delete(op->pos);
        else raw_insert(op->pos, op->c);
    }
    g_np.modified = true;
    cursor_moved();
}

static void do_redo(void) {
    if (s_op_top >= s_op_count) return;
    int group = s_ops[s_op_top].group;
    while (s_op_top < s_op_count && s_ops[s_op_top].group == group) {
        np_op_t *op = &s_ops[s_op_top++];
        if (op->insert) raw_insert(op->pos, op->c);
        else raw_delete(op->pos);
    }
    g_np.modified = true;
    cursor_moved();
}

void notepad_insert_char(char c) {
    s_group++;
    edit_insert(c);
}

void notepad_delete_backspace(void) {
    if (g_np.cursor_pos <= 0) return;
    s_group++;
    /* UTF-8 karakterini butun olarak sil */
    while (g_np.cursor_pos > 1 && ((uint8_t)g_np.buffer[g_np.cursor_pos - 1] & 0xC0) == 0x80)
        edit_delete(g_np.cursor_pos - 1);
    edit_delete(g_np.cursor_pos - 1);
}

void notepad_delete_suppr(void) {
    if (g_np.cursor_pos >= g_np.text_len) return;
    s_group++;
    int pos = g_np.cursor_pos;
    edit_delete(pos);
    while (pos < g_np.text_len && ((uint8_t)g_np.buffer[pos] & 0xC0) == 0x80)
        edit_delete(pos);
}

/* -------------------------------------------------------------------------- */
/* GORSEL SATIRLAR (satir kaydirma dahil)                                      */
/* -------------------------------------------------------------------------- */
/* start'tan baslayan satirin bitisini doner; *next = sonraki satir (-1: yok) */
static int row_end(int start, int *next) {
    int i = start, last_space = -1;
    while (i < g_np.text_len && g_np.buffer[i] != '\n') {
        if (s_wrap && i - start >= s_cols) {
            int end = (last_space >= start) ? last_space + 1 : i;
            *next = end;
            return end;
        }
        if (g_np.buffer[i] == ' ') last_space = i;
        i++;
    }
    *next = (i < g_np.text_len) ? i + 1 : -1;
    return i;
}

/* pos'un bulundugu gorsel satirin numarasi; start/end/next doldurulur */
static int row_of(int pos, int *start, int *end, int *next) {
    int s = 0, row = 0;
    for (;;) {
        int n, e = row_end(s, &n);
        if (n < 0 || pos < n) { *start = s; *end = e; *next = n; return row; }
        s = n;
        row++;
    }
}

static int row_start(int row) {
    int s = 0;
    while (row-- > 0) {
        int n;
        row_end(s, &n);
        if (n < 0) break;
        s = n;
    }
    return s;
}

static int row_count(void) {
    int s, e, n;
    return row_of(g_np.text_len, &s, &e, &n) + 1;
}

static int pos_in_row(int row, int col) {
    int s = row_start(row), n, e = row_end(s, &n);
    int max = (n == e && e > s) ? e - 1 : e;   /* kaydirilan satirda son hucre */
    int p = s + (col < 0 ? 0 : col);
    return p > max ? max : p;
}

void notepad_move_cursor(int delta) {
    int p = g_np.cursor_pos + delta;
    if (p < 0 || p > g_np.text_len) return;
    g_np.cursor_pos = p;
    s_goal_col = -1;
    cursor_moved();
}

void notepad_move_cursor_line(int line_delta) {
    int s, e, n;
    int row = row_of(g_np.cursor_pos, &s, &e, &n);
    int target = row + line_delta;
    if (target < 0 || target >= row_count()) return;
    if (s_goal_col < 0) s_goal_col = g_np.cursor_pos - s;
    g_np.cursor_pos = pos_in_row(target, s_goal_col);
    cursor_moved();
}

/* -------------------------------------------------------------------------- */
/* DOSYA ISLEMLERI                                                             */
/* -------------------------------------------------------------------------- */
static void set_path(const char *path) {
    k_strlcpy(g_np.filepath, path, sizeof(g_np.filepath));
    const char *name = path;
    for (const char *p = path; *p; p++)
        if (*p == '/') name = p + 1;
    k_strlcpy(g_np.filename, name, sizeof(g_np.filename));
}

static void reset_view(void) {
    g_np.cursor_pos = 0;
    g_np.scroll_x = 0;
    g_np.scroll_y = 0;
    g_np.modified = false;
    s_op_count = s_op_top = 0;
    s_goal_col = -1;
    cursor_moved();
}

void notepad_new(void) {
    g_np.buffer[0] = '\0';
    g_np.text_len = 0;
    k_strlcpy(g_np.filepath, "", sizeof(g_np.filepath));
    k_strlcpy(g_np.filename, "Yeni Belge.txt", sizeof(g_np.filename));
    reset_view();
}

bool notepad_load_file(const char *path) {
    if (!path || !path[0]) return false;

    int id = ramfs_resolve(ramfs_root(), path);
    if (id < 0) return false;
    const ramfs_node_t *node = ramfs_get(id);
    if (!node || node->type == RAMFS_NODE_DIR) return false;

    int len = 0;
    for (uint32_t i = 0; node->data && i < node->size && len < NOTEPAD_MAX_BUFFER - 1; i++) {
        char c = ((const char *)node->data)[i];
        if (c == '\0') break;
        if (c != '\r') g_np.buffer[len++] = c;
    }
    g_np.buffer[len] = '\0';
    g_np.text_len = len;

    set_path(path);
    reset_view();
    return true;
}

bool notepad_save_file(const char *path) {
    const char *target = (path && path[0]) ? path : g_np.filepath;
    if (!target[0]) return false;
    if (ramfs_write_file(ramfs_root(), target, g_np.buffer, false) < 0) return false;

    if (target != g_np.filepath) set_path(target);
    g_np.modified = false;
    return true;
}

/* '/' ile baslamayan adlar, acik dosyanin klasorune (yoksa koke) yazilir */
static void resolve_path(const char *name, char *out, size_t size) {
    if (name[0] == '/') { k_strlcpy(out, name, size); return; }

    int slash = -1;
    for (int i = 0; g_np.filepath[i]; i++)
        if (g_np.filepath[i] == '/') slash = i;

    if (slash >= 0) {
        size_t n = (size_t)slash + 2;
        k_strlcpy(out, g_np.filepath, n < size ? n : size);
    } else {
        k_strlcpy(out, "/", size);
    }
    k_strlcat(out, name, size);
}

static void save_and_notify(const char *path) {
    gui_notify(notepad_save_file(path) ? "Dosya kaydedildi." : "Dosya kaydetme hatasi!");
}

/* -------------------------------------------------------------------------- */
/* KOMUTLAR                                                                    */
/* -------------------------------------------------------------------------- */
static void open_prompt(np_mode_t mode, const char *initial) {
    s_mode = mode;
    k_strlcpy(s_input, initial, sizeof(s_input));
    s_input_len = (int)k_strlen(s_input);
}

static void run_pending(void) {
    s_mode = M_NONE;
    if (s_pending == 1) notepad_new();
    else if (s_pending_path[0]) {
        if (!notepad_load_file(s_pending_path)) gui_notify("Dosya acilamadi!");
    } else open_prompt(M_OPEN, "/");
}

/* Kaydedilmemis degisiklik varsa once onay iste */
static void guarded(int action, const char *path) {
    s_pending = action;
    k_strlcpy(s_pending_path, path, sizeof(s_pending_path));
    if (g_np.modified) s_mode = M_CONFIRM;
    else run_pending();
}

static void find_next(void) {
    int n = s_input_len;
    if (n == 0) return;
    /* imlecten sonra ara, sona gelince basa don */
    for (int k = 0; k <= g_np.text_len; k++) {
        int i = (g_np.cursor_pos + k) % (g_np.text_len + 1);
        int j = 0;
        while (j < n && i + j < g_np.text_len && g_np.buffer[i + j] == s_input[j]) j++;
        if (j == n) {
            g_np.cursor_pos = i + n;   /* imlec eslesmenin sonunda */
            cursor_moved();
            return;
        }
    }
    gui_notify("Bulunamadi.");
}

static void run_button(int b) {
    switch (b) {
        case B_NEW:    guarded(1, ""); break;
        case B_OPEN:   guarded(2, ""); break;
        case B_SAVE:
            if (g_np.filepath[0]) save_and_notify(NULL);
            else open_prompt(M_SAVEAS, g_np.filename);
            break;
        case B_SAVEAS: open_prompt(M_SAVEAS, g_np.filename); break;
        case B_UNDO:   do_undo(); break;
        case B_REDO:   do_redo(); break;
        case B_FIND:   open_prompt(M_FIND, ""); break;
        case B_WRAP:
            s_wrap = !s_wrap;
            g_np.scroll_x = 0;
            g_np.scroll_y = 0;
            s_follow = true;
            break;
    }
}

/* -------------------------------------------------------------------------- */
/* CIZIM                                                                       */
/* -------------------------------------------------------------------------- */
static void put_num(char *out, size_t size, const char *label, int v) {
    char tmp[12];
    int i = 11;
    tmp[i] = '\0';
    do { tmp[--i] = (char)('0' + v % 10); v /= 10; } while (v > 0 && i > 0);
    k_strlcat(out, label, size);
    k_strlcat(out, &tmp[i], size);
}

/* Kutu boyutu: Bul cubugu altta (metni kapatmaz), digerleri ortada */
static void draw_prompt(int cx, int cy, int cw, int ch) {
    uint32_t box = graphics_rgb(38, 41, 52), accent = graphics_rgb(80, 150, 250);
    uint32_t text = graphics_rgb(236, 238, 242), dim = graphics_rgb(140, 147, 160);
    uint32_t field = graphics_rgb(18, 19, 23);
    int w = 340, h = (s_mode == M_CONFIRM) ? 74 : 92;
    int x = cx + (cw - w) / 2, y = cy + (ch - h) / 2;
    if (s_mode == M_FIND) y = cy + ch - NP_STATUS_H - h - 8;

    fill_rounded_rect_alpha(x, y, w, h, 10, box, 250);
    graphics_draw_rounded_rect(x, y, w, h, 10, accent);

    if (s_mode == M_CONFIRM) {
        ui_draw_text("Kaydedilmemis degisiklikler silinsin mi?", x + 16, y + 16, text, box, 13.0f);
        ui_draw_text("Enter: Sil ve devam et    Esc: Vazgec", x + 16, y + 46, dim, box, 11.0f);
        return;
    }

    const char *title = s_mode == M_OPEN ? "Dosya Ac" : s_mode == M_FIND ? "Bul" : "Farkli Kaydet";
    ui_draw_text(title, x + 16, y + 10, text, box, 14.0f);
    graphics_fill_rect(x + 16, y + 36, w - 32, 24, field);
    graphics_draw_rounded_rect(x + 16, y + 36, w - 32, 24, 4, accent);

    /* uzun girdide son karakterler gorunsun */
    int max = (w - 48) / NP_CELL_W;
    int first = s_input_len > max ? s_input_len - max : 0;
    char g[2] = { 0, 0 };
    for (int i = first; i < s_input_len; i++) {
        g[0] = s_input[i];
        ui_draw_text(g, x + 22 + (i - first) * NP_CELL_W, y + 41, text, field, 13.0f);
    }
    if ((s_frame / 30) % 2 == 0)
        graphics_fill_rect(x + 22 + (s_input_len - first) * NP_CELL_W, y + 40, 2, 16, text);

    ui_draw_text(s_mode == M_FIND ? "Enter: Sonraki    Esc: Kapat" : "Enter: Tamam    Esc: Iptal",
                 x + 16, y + 70, dim, box, 11.0f);
}

void notepad_draw(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win;
    s_frame++;

    uint32_t bg = graphics_rgb(23, 24, 29),       side = graphics_rgb(18, 19, 23);
    uint32_t bar = graphics_rgb(33, 35, 43),      btn = graphics_rgb(45, 48, 60);
    uint32_t line = graphics_rgb(50, 53, 64),     text = graphics_rgb(224, 227, 232);
    uint32_t dim = graphics_rgb(112, 118, 130),   accent = graphics_rgb(80, 150, 250);
    uint32_t cur_bg = graphics_rgb(33, 36, 46),   warn = graphics_rgb(240, 170, 60);

    int text_h = ch - NP_BAR_H - NP_STATUS_H;
    int old_cols = s_cols;
    s_cw = cw;
    s_ch = ch;
    s_cols = (cw - NP_GUTTER_W - NP_SCROLL_W - NP_PAD * 2) / NP_CELL_W;
    s_rows = (text_h - 4) / NP_ROW_H;
    if (s_cols < 1) s_cols = 1;
    if (s_rows < 1) s_rows = 1;
    if (old_cols != s_cols) s_follow = true;

    graphics_fill_rect(cx, cy, cw, ch, bg);

    /* Arac cubugu */
    graphics_fill_rect(cx, cy, cw, NP_BAR_H, bar);
    graphics_fill_rect(cx, cy + NP_BAR_H - 1, cw, 1, line);
    int bx = cx + 8;
    for (int i = 0; i < B_COUNT; i++) {
        bool on = (i == B_WRAP && s_wrap);
        bool off = (i == B_UNDO && s_op_top == 0) || (i == B_REDO && s_op_top >= s_op_count);
        uint32_t c = on ? graphics_rgb(45, 92, 168) : btn;
        fill_rounded_rect_alpha(bx, cy + 5, s_btn_w[i], 24, 6, c, 255);
        ui_draw_text(s_btn_label[i], bx + 8, cy + 10, off ? dim : text, c, 12.0f);
        bx += s_btn_w[i] + 4;
    }

    /* Metin alani */
    int ty = cy + NP_BAR_H;
    graphics_fill_rect(cx, ty, NP_GUTTER_W, text_h, side);
    graphics_fill_rect(cx + NP_GUTTER_W, ty, 1, text_h, line);

    int cs, ce, cn;
    int cur_row = row_of(g_np.cursor_pos, &cs, &ce, &cn);
    int total = row_count();

    if (s_follow) {
        int col = g_np.cursor_pos - cs;
        if (cur_row < g_np.scroll_y) g_np.scroll_y = cur_row;
        if (cur_row >= g_np.scroll_y + s_rows) g_np.scroll_y = cur_row - s_rows + 1;
        if (s_wrap) g_np.scroll_x = 0;
        else if (col < g_np.scroll_x) g_np.scroll_x = col;
        else if (col >= g_np.scroll_x + s_cols) g_np.scroll_x = col - s_cols + 1;
        s_follow = false;
    }
    if (g_np.scroll_y > total - 1) g_np.scroll_y = total - 1;

    /* ilk gorunen satirin mantiksal satir numarasi */
    int s = row_start(g_np.scroll_y), number = 1;
    for (int i = 0; i < s; i++)
        if (g_np.buffer[i] == '\n') number++;

    int text_x = cx + NP_GUTTER_W + NP_PAD;
    for (int r = 0; r < s_rows && s >= 0; r++) {
        int n, e = row_end(s, &n);
        int y = ty + 3 + r * NP_ROW_H;
        bool current = (g_np.scroll_y + r == cur_row);
        uint32_t row_bg = current ? cur_bg : bg;

        if (current)
            graphics_fill_rect(cx + NP_GUTTER_W + 1, y, cw - NP_GUTTER_W - 1, NP_ROW_H, cur_bg);

        if (s == 0 || g_np.buffer[s - 1] == '\n') {
            char num[12] = "";
            put_num(num, sizeof(num), "", number);
            ui_draw_text(num, cx + NP_GUTTER_W - 8 - (int)k_strlen(num) * 7, y + 2,
                         current ? accent : dim, side, 12.0f);
        }

        for (int i = s + g_np.scroll_x; i < e && i - s - g_np.scroll_x < s_cols; i++) {
            uint8_t c = (uint8_t)g_np.buffer[i];
            if (c <= ' ' || (c & 0xC0) == 0x80) continue;
            char g[5] = { (char)c, 0, 0, 0, 0 };
            for (int k = 1; c >= 0xC0 && k < 4 && ((uint8_t)g_np.buffer[i + k] & 0xC0) == 0x80; k++)
                g[k] = g_np.buffer[i + k];
            ui_draw_text(g, text_x + (i - s - g_np.scroll_x) * NP_CELL_W, y + 2, text, row_bg, 13.0f);
        }

        int col = g_np.cursor_pos - s - g_np.scroll_x;
        if (current && col >= 0 && col <= s_cols && (s_frame / 30) % 2 == 0)
            graphics_fill_rect(text_x + col * NP_CELL_W, y + 1, 2, NP_ROW_H - 2, accent);

        if (e < g_np.text_len && g_np.buffer[e] == '\n') number++;
        s = n;
    }

    /* Kaydirma cubugu */
    if (total > s_rows) {
        int track_h = text_h - 4;
        int thumb_h = track_h * s_rows / total;
        if (thumb_h < 20) thumb_h = 20;
        int max = total - s_rows;
        int pos = g_np.scroll_y > max ? max : g_np.scroll_y;
        graphics_fill_rect(cx + cw - 8, ty + 2, 5, track_h, side);
        graphics_fill_rect(cx + cw - 8, ty + 2 + (track_h - thumb_h) * pos / max, 5, thumb_h, accent);
    }

    /* Durum cubugu */
    int sy = cy + ch - NP_STATUS_H;
    graphics_fill_rect(cx, sy, cw, NP_STATUS_H, side);
    graphics_fill_rect(cx, sy, cw, 1, line);
    fill_circle(cx + 12, sy + NP_STATUS_H / 2, 4, g_np.modified ? warn : graphics_rgb(110, 200, 120));
    ui_draw_text(g_np.filename, cx + 22, sy + 5, g_np.modified ? warn : text, side, 12.0f);

    char status[96] = "";
    put_num(status, sizeof(status), "Satir ", g_np.current_line);
    put_num(status, sizeof(status), "   Kolon ", g_np.current_col);
    put_num(status, sizeof(status), "   Boyut ", g_np.text_len);
    ui_draw_text(status, cx + cw - 220, sy + 5, dim, side, 12.0f);

    if (s_mode != M_NONE) draw_prompt(cx, cy, cw, ch);
}

/* -------------------------------------------------------------------------- */
/* GIRDI                                                                       */
/* -------------------------------------------------------------------------- */
static void prompt_key(char ascii) {
    if (ascii == 27) { s_mode = M_NONE; return; }
    bool enter = (ascii == '\n' || ascii == '\r');

    if (s_mode == M_CONFIRM) {
        if (enter) run_pending();
        return;
    }

    if (enter) {
        if (s_input_len == 0) return;
        if (s_mode == M_FIND) { find_next(); return; }

        char path[160];
        resolve_path(s_input, path, sizeof(path));
        np_mode_t mode = s_mode;
        s_mode = M_NONE;
        if (mode == M_SAVEAS) save_and_notify(path);
        else if (!notepad_load_file(path)) gui_notify("Dosya bulunamadi!");
    } else if (ascii == '\b') {
        if (s_input_len > 0) s_input[--s_input_len] = '\0';
    } else if (ascii >= 32 && ascii <= 126 && s_input_len < (int)sizeof(s_input) - 1) {
        s_input[s_input_len++] = ascii;
        s_input[s_input_len] = '\0';
    }
}

void notepad_on_key(int win_id, char ascii, uint8_t scancode) {
    (void)win_id;
    if (!g_np.active) return;
    if (s_mode != M_NONE) { prompt_key(ascii); return; }

    int s, e, n;
    switch (scancode) {
        case KEY_LEFT:   notepad_move_cursor(-1); return;
        case KEY_RIGHT:  notepad_move_cursor(1); return;
        case KEY_UP:     notepad_move_cursor_line(-1); return;
        case KEY_DOWN:   notepad_move_cursor_line(1); return;
        case KEY_DELETE: notepad_delete_suppr(); return;
        case KEY_HOME:
        case KEY_END:
            row_of(g_np.cursor_pos, &s, &e, &n);
            if (scancode == KEY_HOME) g_np.cursor_pos = s;
            else g_np.cursor_pos = (n == e && e > s) ? e - 1 : e;
            s_goal_col = -1;
            cursor_moved();
            return;
    }

    if (ascii == '\n' || ascii == '\r') {
        /* otomatik girinti: ayni satirdaki bastaki bosluklari koru */
        int ls = g_np.cursor_pos, indent = 0;
        while (ls > 0 && g_np.buffer[ls - 1] != '\n') ls--;
        while (ls + indent < g_np.cursor_pos && g_np.buffer[ls + indent] == ' ') indent++;
        s_group++;
        edit_insert('\n');
        while (indent-- > 0) edit_insert(' ');
        s_group++;
    } else if (ascii == '\b') {
        notepad_delete_backspace();
    } else if (ascii == '\t') {
        s_group++;
        for (int i = 0; i < 4; i++) edit_insert(' ');
    } else if (ascii >= 32 && ascii <= 126) {
        /* geri al kelime kelime calissin */
        bool joins = s_op_top > 0 && s_op_top == s_op_count && ascii != ' ' &&
                     s_ops[s_op_top - 1].insert && s_ops[s_op_top - 1].pos == g_np.cursor_pos - 1 &&
                     s_ops[s_op_top - 1].c != '\n';
        if (!joins) s_group++;
        edit_insert(ascii);
    }
}

void notepad_handle_mouse(int win_id, int mouse_x, int mouse_y, uint8_t buttons) {
    if (!g_np.active || win_id != g_np.win_id || !(buttons & 0x01)) return;
    if (s_mode != M_NONE && s_mode != M_FIND) return;

    if (mouse_y < NP_BAR_H) {
        int bx = 8;
        for (int i = 0; i < B_COUNT; i++) {
            if (mouse_x >= bx && mouse_x < bx + s_btn_w[i] && mouse_y >= 5 && mouse_y < 29) {
                s_mode = M_NONE;
                run_button(i);
                return;
            }
            bx += s_btn_w[i] + 4;
        }
        return;
    }

    if (mouse_y >= s_ch - NP_STATUS_H) return;

    /* kaydirma cubugu: ust yariya tik = sayfa yukari, alt = sayfa asagi */
    if (mouse_x >= s_cw - NP_SCROLL_W - 4) {
        int mid = NP_BAR_H + (s_ch - NP_BAR_H - NP_STATUS_H) / 2;
        g_np.scroll_y += (mouse_y < mid) ? -s_rows : s_rows;
        int max = row_count() - s_rows;
        if (g_np.scroll_y > max) g_np.scroll_y = max;
        if (g_np.scroll_y < 0) g_np.scroll_y = 0;
        s_follow = false;
        return;
    }

    /* metne tiklayinca imleci oraya tasi */
    int row = g_np.scroll_y + (mouse_y - NP_BAR_H - 3) / NP_ROW_H;
    int total = row_count();
    if (row >= total) row = total - 1;
    int col = g_np.scroll_x + (mouse_x - NP_GUTTER_W - NP_PAD + NP_CELL_W / 2) / NP_CELL_W;
    g_np.cursor_pos = pos_in_row(row, col);
    s_goal_col = -1;
    cursor_moved();
}

/* -------------------------------------------------------------------------- */
/* YASAM DONGUSU                                                               */
/* -------------------------------------------------------------------------- */
static void notepad_on_close(int win_id) {
    (void)win_id;
    g_np.active = false;
    s_mode = M_NONE;
}

void notepad_open(const char *path) {
    if (g_np.active) {
        if (path && path[0]) guarded(2, path);
        return;
    }

    notepad_new();
    s_mode = M_NONE;
    if (path && path[0] && !notepad_load_file(path)) gui_notify("Dosya acilamadi!");

    /* Baslik dock'taki "Notepad" pini ile ayni: ikinci ikon olusmaz */
    int win = opa_window_create("Notepad", 640, 440, (void *)notepad_draw);
    if (win < 0) return;

    g_np.win_id = win;
    g_np.active = true;

    /* Fare: gui.c notepad_handle_mouse'u dogrudan cagiriyor, callback gerekmez */
    gui_set_key_callback(win, notepad_on_key);
    gui_set_close_callback(win, notepad_on_close);
}

void notepad_close(void) {
    if (g_np.active) {
        close_window(g_np.win_id);
        g_np.active = false;
    }
}