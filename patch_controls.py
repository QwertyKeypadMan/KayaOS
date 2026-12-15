#!/usr/bin/env python3
# Pencere kontrolleri: sol ustteki renkli "trafik isiklari" yerine sag ustte TUP (hap) seklinde
# 3 dugmeli kontrol: [ - ][ [] ][ x ]. Hem cizimi hem tiklama (hit-test) kodunu degistirir.
# patch_gui.py UYGULANMIS gui.c uzerinde calisir. Tekrar calistirmaya karsi korumali.
import os, sys, shutil
ROOT = sys.argv[1] if len(sys.argv) > 1 else "."
P = os.path.join(ROOT, "src", "kernel", "gui.c")
with open(P, encoding="utf-8", newline="") as f: s = f.read()
crlf = "\r\n" in s
if crlf: s = s.replace("\r\n", "\n")

if "draw_window_controls" in s:
    print("ATLA: pencere kontrolleri zaten tup tasarimina cevrilmis"); sys.exit(0)

def rep(old, new, tag):
    global s
    if s.count(old) != 1:
        print("HATA [%s]: eslesme=%d -> %r  (patch_gui.py once uygulanmis olmali)" % (tag, s.count(old), old[:70])); sys.exit(1)
    s = s.replace(old, new)

def cut(start, end, new, tag):
    global s
    a = s.find(start)
    if a < 0 or s.count(start) != 1: print("HATA [%s]: baslangic yok" % tag); sys.exit(1)
    b = s.find(end, a + 1)
    if b < 0: print("HATA [%s]: bitis yok" % tag); sys.exit(1)
    s = s[:a] + new + s[b:]

CTRL = r'''/* =========================================================================
 * PENCERE KONTROLLERI -- sag ustte TUP (hap) seklinde 3 dugme: [ - ][ [] ][ x ]
 * Cizim ve tiklama ayni geometriyi kullanir (window_ctrl_hit).
 * ========================================================================= */
#define GUI_CTRL_SEG_W   26
#define GUI_CTRL_H       20
#define GUI_CTRL_PAD_R    9
#define GUI_CTRL_COUNT    3

static int ctrl_tube_x(int win_x, int win_w) {
    return win_x + win_w - GUI_CTRL_PAD_R - GUI_CTRL_COUNT * GUI_CTRL_SEG_W;
}

/* 0 = yok, 1 = simge durumuna kucult, 2 = buyut/geri al, 3 = kapat */
static int window_ctrl_hit(int win_x, int win_y, int win_w, int mx, int my) {
    int tx = ctrl_tube_x(win_x, win_w);
    if (my < win_y + 1 || my >= win_y + GUI_TITLEBAR_HEIGHT) return 0;
    if (mx < tx || mx >= tx + GUI_CTRL_COUNT * GUI_CTRL_SEG_W) return 0;
    return 1 + (mx - tx) / GUI_CTRL_SEG_W;
}

static void draw_window_controls(int x, int y, int w, int mouse_x, int mouse_y,
                                  bool focused, bool maximized) {
    int tx = ctrl_tube_x(x, w);
    int ty = y + (GUI_TITLEBAR_HEIGHT - GUI_CTRL_H) / 2 + 1;
    int tw = GUI_CTRL_COUNT * GUI_CTRL_SEG_W;
    int cy = ty + GUI_CTRL_H / 2;
    int hover = window_ctrl_hit(x, y, w, mouse_x, mouse_y);

    uint32_t bg   = focused ? graphics_rgb(15, 17, 25) : graphics_rgb(19, 21, 29);
    uint32_t edge = focused ? graphics_rgb(72, 80, 106) : graphics_rgb(46, 50, 64);

    /* tup govdesi: koyu, icine oyulmus hap */
    fill_rounded_rect_alpha(tx, ty, tw, GUI_CTRL_H, GUI_CTRL_H / 2, bg, 255);
    graphics_stroke_rounded_rect(tx, ty, tw, GUI_CTRL_H, GUI_CTRL_H / 2, 1, edge, 255);

    /* dugmeler arasi ince ayiricilar (vurgulu dugmede gizlenir) */
    for (int i = 1; i < GUI_CTRL_COUNT; i++) {
        if (hover == i || hover == i + 1) continue;
        graphics_fill_rect(tx + i * GUI_CTRL_SEG_W, cy - 4, 1, 9, graphics_rgb(46, 52, 70));
    }

    for (int i = 0; i < GUI_CTRL_COUNT; i++) {
        int sx = tx + i * GUI_CTRL_SEG_W;
        int cx = sx + GUI_CTRL_SEG_W / 2;
        bool hv = (hover == i + 1);
        uint32_t glyph = focused ? graphics_rgb(204, 210, 224) : graphics_rgb(108, 114, 132);

        if (hv) {
            uint32_t hc = (i == 2) ? graphics_rgb(232, 72, 72) : graphics_rgb(66, 78, 112);
            fill_rounded_rect_alpha(sx + 2, ty + 2, GUI_CTRL_SEG_W - 4, GUI_CTRL_H - 4,
                                    (GUI_CTRL_H - 4) / 2, hc, 255);
            glyph = graphics_rgb(255, 255, 255);
        }

        if (i == 0) {                       /* simge durumuna kucult: alt cizgi */
            graphics_fill_rect(cx - 4, cy + 2, 9, 2, glyph);
        } else if (i == 1) {                /* buyut / geri al */
            if (!maximized) {
                graphics_draw_rect(cx - 4, cy - 4, 9, 9, glyph);
                graphics_fill_rect(cx - 4, cy - 4, 9, 2, glyph);
            } else {
                graphics_draw_rect(cx - 4, cy - 2, 7, 7, glyph);
                graphics_fill_rect(cx - 2, cy - 4, 7, 1, glyph);
                graphics_fill_rect(cx + 4, cy - 4, 1, 6, glyph);
            }
        } else {                            /* kapat: kalin X */
            graphics_draw_line(cx - 3, cy - 3, cx + 3, cy + 3, glyph);
            graphics_draw_line(cx - 2, cy - 3, cx + 4, cy + 3, glyph);
            graphics_draw_line(cx + 3, cy - 3, cx - 3, cy + 3, glyph);
            graphics_draw_line(cx + 4, cy - 3, cx - 2, cy + 3, glyph);
        }
    }
}

'''
cut("static void draw_traffic_lights(", "static void draw_window_shadow(", CTRL, "ctrl-draw")

rep("                draw_traffic_lights(cur_x, cur_y, mouse_x, mouse_y, focused);",
    "                draw_window_controls(cur_x, cur_y, cur_w, mouse_x, mouse_y, focused, extra->is_maximized);",
    "ctrl-call")

# baslik blogu: patch_gui.py'nin iki surumu da taninir (tahmini genislik / gercek olcu)
tfn = "ui_text_w_est_bold" if "int tw_est = ui_text_w_est_bold(win->title, 13.0f);" in s else "ui_text_w_est"
rep("""                if (cur_w > 140) {
                    int tw_est = %s(win->title, 13.0f);
                    int tx = cur_x + (cur_w - tw_est) / 2;
                    if (tx < cur_x + 70) tx = cur_x + 70;""" % tfn,
"""                if (cur_w > 170) {
                    int tw_est = %s(win->title, 13.0f);
                    int tx = cur_x + (cur_w - tw_est) / 2;
                    int tube_left = ctrl_tube_x(cur_x, cur_w) - 12;
                    if (tx + tw_est > tube_left) tx = tube_left - tw_est;   /* tupun altina girmesin */
                    if (tx < cur_x + 16) tx = cur_x + 16;""" % tfn, "ctrl-title")

rep('''                    int cy = win->y + GUI_TITLEBAR_HEIGHT / 2;
                    int close_cx = win->x + 14;
                    int min_cx   = win->x + 14 + 18;
                    int max_cx   = win->x + 14 + 36;

                    int dx_close = mouse_x - close_cx;
                    int dy_close = mouse_y - cy;

                    int dx_min = mouse_x - min_cx;
                    int dy_min = mouse_y - cy;

                    int dx_max = mouse_x - max_cx;
                    int dy_max = mouse_y - cy;

                    if (dx_close * dx_close + dy_close * dy_close <= 49) {
                        close_window(win_id);
                    } else if (dx_min * dx_min + dy_min * dy_min <= 49) {
                        g_win_extra[win_id].is_minimized = true;
                    } else if (dx_max * dx_max + dy_max * dy_max <= 49) {
                        toggle_maximize_window(win_id);
                    } else {''',
'''                    int ctrl = window_ctrl_hit(win->x, win->y, win->w, mouse_x, mouse_y);

                    if (ctrl == 3) {
                        close_window(win_id);
                    } else if (ctrl == 1) {
                        g_win_extra[win_id].is_minimized = true;
                    } else if (ctrl == 2) {
                        toggle_maximize_window(win_id);
                    } else {''', "ctrl-hit")

# ======================================================================
# Eskiden beri var olan hata: alttaki pencerenin kenar (yeniden boyutlandirma) tutamaci,
# USTTEKI pencerenin uzerinden tiklamayi caliyordu (ust pencerenin dugmesine basinca alttaki
# pencere one gelip boyutlandirmaya basliyordu). Artik tikladigin nokta ust bir pencerenin
# icindeyse alt pencerelerin tutamaclarina bakilmaz.
# ======================================================================
rep("""            if (g_win_extra[win_id].is_minimized) continue;
            if (g_win_extra[win_id].is_maximized) continue; /* maximize'liyken resize yok */

            bool near_left """,
"""            if (g_win_extra[win_id].is_minimized) continue;

            /* KayaOS: ust pencere kenar tutamacini calmasin */
            bool inside_rect = (mouse_x >= rw->x && mouse_x < rw->x + rw->w &&
                                mouse_y >= rw->y && mouse_y < rw->y + rw->h);
            if (g_win_extra[win_id].is_maximized) {   /* maximize'liyken resize yok */
                if (inside_rect) break;
                continue;
            }

            bool near_left """, "click-through-1")
rep("""                last_mouse_down = mouse_clicked;
                return;
            }
        }

        for (int i = window_count - 1; i >= 0; i--) {
            int win_id = z_order[i];
            gui_window_t *win = &windows[win_id];
""", """                last_mouse_down = mouse_clicked;
                return;
            }

            if (inside_rect) break;   /* bu pencere imlecin altinda: altindakilere bakma */
        }

        for (int i = window_count - 1; i >= 0; i--) {
            int win_id = z_order[i];
            gui_window_t *win = &windows[win_id];
""", "click-through-2")

shutil.copyfile(P, P + ".bak_controls")
with open(P, "w", encoding="utf-8", newline="") as f: f.write(s.replace("\n", "\r\n") if crlf else s)
print("OK:", P)
