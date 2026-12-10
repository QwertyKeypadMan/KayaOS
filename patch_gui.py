#!/usr/bin/env python3
# KayaOS GUI yenilemesi: buzlu cam, yuzen dock, renkli trafik isiklari, gradyan baslik,
# tasarlanmis Launchpad, menu ve bildirim. Sadece cizim kodunu degistirir (hit-test,
# onbellek ve pencere mantigi AYNEN korunur).
import os, sys, shutil
ROOT = sys.argv[1] if len(sys.argv) > 1 else "."
P = os.path.join(ROOT, "src", "kernel", "gui.c")

with open(P, encoding="utf-8", newline="") as f: s = f.read()
crlf = "\r\n" in s
if crlf: s = s.replace("\r\n", "\n")

def rep(old, new, tag, count=1):
    global s
    c = s.count(old)
    if c < 1 or (count and c != count):
        print("HATA [%s]: eslesme=%d (beklenen %s) -> %r" % (tag, c, count, old[:70])); sys.exit(1)
    s = s.replace(old, new)

def cut(start, end, new, tag):
    global s
    a = s.find(start)
    if a < 0 or s.count(start) != 1: print("HATA [%s]: baslangic bulunamadi: %r" % (tag, start[:60])); sys.exit(1)
    b = s.find(end, a + 1)
    if b < 0: print("HATA [%s]: bitis bulunamadi: %r" % (tag, end[:60])); sys.exit(1)
    s = s[:a] + new + s[b:]

# ======================================================================
# 1) Buzlu cam yardimcilari (duvar kagidinin bulanik kopyasi)
# ======================================================================
GLASS = r'''/* =========================================================================
 * BUZLU CAM (FROSTED GLASS)
 * Duvar kagidi 1/4 boyuta indirilip bulaniklastirilir (acilista bir kez).
 * glass_fill() bu bulanik kopyayi (bilinear) ornekleyip uzerine renk bindirir:
 * dock, Launchpad ve tepsi "cam" gibi gorunur -- gercek zamanli blur maliyeti yok.
 * ========================================================================= */
#define GLASS_Q    4
#define GLASS_MAXQ 512
static uint32_t *g_glass_q = NULL;
static int g_glass_qw = 0, g_glass_qh = 0;

static void glass_build(const uint32_t *src, int w, int h) {
    int qw = w / GLASS_Q, qh = h / GLASS_Q;
    if (!src || qw < 8 || qh < 8 || qw > GLASS_MAXQ || qh > GLASS_MAXQ) { g_glass_q = NULL; return; }
    if (g_glass_q == NULL || g_glass_qw != qw || g_glass_qh != qh) {
        g_glass_q = (uint32_t *)kmalloc((size_t)qw * qh * sizeof(uint32_t));
        if (!g_glass_q) return;
    }
    g_glass_qw = qw; g_glass_qh = qh;

    for (int y = 0; y < qh; y++) {
        for (int x = 0; x < qw; x++) {
            uint32_t r = 0, g = 0, b = 0;
            for (int j = 0; j < GLASS_Q; j++) {
                const uint32_t *row = &src[(y * GLASS_Q + j) * w + x * GLASS_Q];
                for (int i = 0; i < GLASS_Q; i++) {
                    uint32_t c = row[i];
                    r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF;
                }
            }
            r /= (GLASS_Q * GLASS_Q); g /= (GLASS_Q * GLASS_Q); b /= (GLASS_Q * GLASS_Q);
            g_glass_q[y * qw + x] = (r << 16) | (g << 8) | b;
        }
    }

    /* 3 gecis ayrilabilir kutu bulaniklastirma (yaricap 3) */
    static uint32_t tmp[GLASS_MAXQ];
    const int R = 3;
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < qh; y++) {
            uint32_t *row = &g_glass_q[y * qw];
            for (int x = 0; x < qw; x++) {
                uint32_t r = 0, g = 0, b = 0;
                for (int k = -R; k <= R; k++) {
                    int xx = x + k; if (xx < 0) xx = 0; if (xx >= qw) xx = qw - 1;
                    uint32_t c = row[xx]; r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF;
                }
                tmp[x] = ((r / (2 * R + 1)) << 16) | ((g / (2 * R + 1)) << 8) | (b / (2 * R + 1));
            }
            for (int x = 0; x < qw; x++) row[x] = tmp[x];
        }
        for (int x = 0; x < qw; x++) {
            for (int y = 0; y < qh; y++) {
                uint32_t r = 0, g = 0, b = 0;
                for (int k = -R; k <= R; k++) {
                    int yy = y + k; if (yy < 0) yy = 0; if (yy >= qh) yy = qh - 1;
                    uint32_t c = g_glass_q[yy * qw + x]; r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF;
                }
                tmp[y] = ((r / (2 * R + 1)) << 16) | ((g / (2 * R + 1)) << 8) | (b / (2 * R + 1));
            }
            for (int y = 0; y < qh; y++) g_glass_q[y * qw + x] = tmp[y];
        }
    }
}

static inline uint32_t glass_lerp(uint32_t a, uint32_t b, uint32_t t) {
    uint32_t rb = (((a & 0x00FF00FFu) * (256 - t)) + ((b & 0x00FF00FFu) * t)) >> 8;
    uint32_t g  = (((a & 0x0000FF00u) * (256 - t)) + ((b & 0x0000FF00u) * t)) >> 8;
    return (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
}

/* Yuvarlatilmis dikdortgen icine buzlu cam doldurur; tint = ustune bindirilen renk. */
static void glass_fill(int x, int y, int w, int h, int r, uint32_t tint, uint8_t ta) {
    uint32_t *bb = graphics_get_backbuffer();
    int sw = (int)graphics_width(), sh = (int)graphics_height();
    if (!bb || w <= 0 || h <= 0) return;

    if (g_glass_q == NULL) {   /* bulanik kopya yoksa duz yari saydam dolgu */
        uint16_t a2 = (uint16_t)ta + 70; if (a2 > 255) a2 = 255;
        fill_rounded_rect_alpha(x, y, w, h, r, tint, (uint8_t)a2);
        return;
    }

    if (r > 30) r = 30;
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    int inset[32];
    for (int k = 0; k < r; k++) {
        int fy = (r - k) * 2 - 1;
        int d2 = 4 * r * r - fy * fy, dx = 0;
        while ((dx + 1) * (dx + 1) <= d2) dx++;
        inset[k] = r - (dx + 1) / 2;
        if (inset[k] < 0) inset[k] = 0;
    }

    uint32_t t256 = ta;
    for (int py = y; py < y + h; py++) {
        if (py < 0 || py >= sh) continue;
        int top = py - y, bot = y + h - 1 - py;
        int k = top < bot ? top : bot;
        int ins = (k < r) ? inset[k] : 0;
        int x0 = x + ins, x1 = x + w - ins;
        if (x0 < 0) x0 = 0;
        if (x1 > sw) x1 = sw;

        int qy = py << 6;                    /* py * 256 / GLASS_Q */
        int iy = qy >> 8, fy8 = qy & 255;
        int iy1 = iy + 1; if (iy >= g_glass_qh) iy = g_glass_qh - 1; if (iy1 >= g_glass_qh) iy1 = g_glass_qh - 1;
        const uint32_t *r0 = &g_glass_q[iy * g_glass_qw];
        const uint32_t *r1 = &g_glass_q[iy1 * g_glass_qw];
        uint32_t *row = &bb[py * sw];

        for (int px = x0; px < x1; px++) {
            int qx = px << 6;
            int ix = qx >> 8, fx8 = qx & 255;
            int ix1 = ix + 1; if (ix >= g_glass_qw) ix = g_glass_qw - 1; if (ix1 >= g_glass_qw) ix1 = g_glass_qw - 1;
            uint32_t a = glass_lerp(r0[ix], r0[ix1], (uint32_t)fx8);
            uint32_t b = glass_lerp(r1[ix], r1[ix1], (uint32_t)fx8);
            uint32_t c = glass_lerp(a, b, (uint32_t)fy8);
            row[px] = glass_lerp(c, tint & 0x00FFFFFFu, t256);
        }
    }
    graphics_mark_dirty_rect(x, y, w, h);
}

static uint32_t lerp_rgb(uint32_t a, uint32_t b, int t, int max) {
    if (max <= 0) return a;
    return glass_lerp(a & 0x00FFFFFFu, b & 0x00FFFFFFu, (uint32_t)((t * 256) / max));
}

/* Metin genisligi: FreeType katmanindan GERCEK olcu (ui_text_w_est* tanimi, g_ui_font'tan sonra). */
static int ui_text_w_est(const char *t, float size);
static int ui_text_w_est_bold(const char *t, float size);

'''
rep("void gui_invalidate_wallpaper(void) {", GLASS + "void gui_invalidate_wallpaper(void) {", "glass-block")
rep("        k_memcpy(g_wallpaper_cache, backbuffer, w * h * sizeof(uint32_t));\n        g_wallpaper_cached = true;",
    "        k_memcpy(g_wallpaper_cache, backbuffer, w * h * sizeof(uint32_t));\n        g_wallpaper_cached = true;\n        glass_build(g_wallpaper_cache, w, h);", "glass-build-call")

# gercek metin olcusu (g_ui_font / g_ui_font_bold tanimlandiktan sonra)
rep("static int scan_desktop_apps(start_menu_item_t *out, int max_items) {",
"""static int ui_text_w_est(const char *t, float size) {
    if (g_ui_font >= 0) return kayaos_ft_text_width(g_ui_font, t, size);
    return (int)((float)k_strlen(t) * size * 0.54f + 0.5f);
}

static int ui_text_w_est_bold(const char *t, float size) {
    int f = (g_ui_font_bold >= 0) ? g_ui_font_bold : g_ui_font;
    if (f >= 0) return kayaos_ft_text_width(f, t, size);
    return (int)((float)k_strlen(t) * size * 0.54f + 0.5f);
}

static int scan_desktop_apps(start_menu_item_t *out, int max_items) {""", "text-width-defs")

# ======================================================================
# 2) Launchpad geometrisi: ust baslik alani
# ======================================================================
rep("#define GUI_LP_PANEL_W          (GUI_LP_COLS * GUI_LP_CELL_W + GUI_LP_PAD * 2)",
    "#define GUI_LP_PANEL_W          (GUI_LP_COLS * GUI_LP_CELL_W + GUI_LP_PAD * 2)\n#define GUI_LP_HEADER_H         34", "lp-define")
rep("    *cy = panel_y + GUI_LP_PAD + r * GUI_LP_CELL_H;",
    "    *cy = panel_y + GUI_LP_PAD + GUI_LP_HEADER_H + r * GUI_LP_CELL_H;", "lp-cell")
rep("    int panel_h = rows * GUI_LP_CELL_H + GUI_LP_PAD * 2;",
    "    int panel_h = rows * GUI_LP_CELL_H + GUI_LP_PAD * 2 + GUI_LP_HEADER_H;", "lp-geom")

# dock cubugu: ikonlar kapsulun ustune oturur, altta bosluk kalir
rep("#define GUI_DOCK_PAD_Y           7", "#define GUI_DOCK_PAD_Y           3", "dock-pady")
rep("#define GUI_DOCK_BAR_H          (GUI_DOCK_ICON_SIZE + GUI_DOCK_PAD_Y * 2)",
    "#define GUI_DOCK_BAR_H          (GUI_DOCK_ICON_SIZE + GUI_DOCK_PAD_Y * 2 + 12)", "dock-barh")

# ======================================================================
# 3) Dock: yuzen cam kapsul + cam tepsi (saat + tarih)
# ======================================================================
DOCK = r'''static void draw_dock_content(int dx, int dy, int dw, int dh, int hovered, int drag_hide_pin,
                               const char *clock_text, const char *date_text) {
    int n = g_dock_slot_count > 0 ? g_dock_slot_count : 1;
    int pad = 14;
    int icons_w = n * GUI_DOCK_ICON_SIZE + (n - 1) * GUI_DOCK_ICON_GAP;
    int pw = icons_w + pad * 2;
    int ph = 46;
    int px = dx + (dw - pw) / 2;
    int py = dy + 2;

    /* Cam kapsul */
    glass_fill(px, py, pw, ph, 18, graphics_rgb(8, 10, 18), 176);
    graphics_stroke_rounded_rect(px, py, pw, ph, 18, 1, graphics_rgb(82, 90, 114), 255);
    graphics_fill_rect(px + 18, py + 1, pw - 36, 1, graphics_rgb(112, 122, 152));

    for (int i = 0; i < g_dock_slot_count; i++) {
        dock_slot_t *slot = &g_dock_slots[i];

        bool is_drag_src = (slot->pin_idx >= 0 && slot->pin_idx == drag_hide_pin);
        if (is_drag_src) continue;

        int sx, sy;
        dock_slot_rect(dx, dy, i, &sx, &sy);

        bool hover = (i == hovered);
        if (hover) {
            fill_rounded_rect_alpha(sx - 2, sy - 2, GUI_DOCK_ICON_SIZE + 4, GUI_DOCK_ICON_SIZE + 4,
                12, graphics_rgb(255, 255, 255), 34);
        }

        int ix = sx + GUI_DOCK_ICON_OFFSET;
        int iy = sy + GUI_DOCK_ICON_OFFSET - (hover ? 3 : 0);

        if (slot->is_launcher) {
            gui_draw_png(hover ? "menuhover.png" : "menu.png", ix, iy);
            /* baslatici ile uygulamalar arasina ince ayirici */
            graphics_fill_rect(sx + GUI_DOCK_ICON_SIZE + GUI_DOCK_ICON_GAP / 2, py + 12, 1, ph - 24,
                graphics_rgb(78, 86, 108));
        } else if (slot->icon_png[0]) {
            gui_draw_png(slot->icon_png, ix, iy);
        } else if (slot->icon_bmp != NULL) {
            bmp_draw(slot->icon_bmp->data, slot->icon_bmp->size, ix, iy, true);
        } else {
            fill_rounded_rect_alpha(sx, iy - GUI_DOCK_ICON_OFFSET, GUI_DOCK_ICON_SIZE, GUI_DOCK_ICON_SIZE, 10,
                graphics_rgb(52, 60, 84), 255);
            char initial[2];
            initial[0] = slot->label[0] ? slot->label[0] : '?';
            initial[1] = '\0';
            ui_draw_text_bold(initial, sx + GUI_DOCK_ICON_SIZE / 2 - 5, sy + GUI_DOCK_ICON_SIZE / 2 - 9,
                COLOR_ACCENT_GLOW, graphics_rgb(52, 60, 84), 18.0f);
        }

        /* Acik pencere gostergesi: odakli = uzun capsule, digerleri = nokta */
        if (slot->win_id >= 0) {
            bool focused_slot = (window_count > 0 && z_order[window_count - 1] == slot->win_id &&
                                 !g_win_extra[slot->win_id].is_minimized);
            int cx0 = sx + GUI_DOCK_ICON_SIZE / 2;
            int dot_y = py + ph - 6;
            if (focused_slot) {
                fill_rounded_rect_alpha(cx0 - 8, dot_y, 16, 3, 1, COLOR_ACCENT_GLOW, 255);
            } else {
                fill_rounded_rect_alpha(cx0 - 2, dot_y, 4, 4, 2, graphics_rgb(150, 160, 184), 255);
            }
        }
    }

    /* Cam sistem tepsisi: saat + tarih */
    int tw = 98;
    int tx = dx + dw - 14 - tw;
    glass_fill(tx, py, tw, ph, 18, graphics_rgb(8, 10, 18), 176);
    graphics_stroke_rounded_rect(tx, py, tw, ph, 18, 1, graphics_rgb(82, 90, 114), 255);
    graphics_fill_rect(tx + 18, py + 1, tw - 36, 1, graphics_rgb(112, 122, 152));

    int cw = ui_text_w_est_bold(clock_text, 16.0f);
    ui_draw_text_bold(clock_text, tx + (tw - cw) / 2, py + 5, COLOR_TEXT_MAIN, graphics_rgb(30, 34, 46), 16.0f);
    int dwid = ui_text_w_est(date_text, 11.0f);
    ui_draw_text(date_text, tx + (tw - dwid) / 2, py + 26, graphics_rgb(176, 184, 204), graphics_rgb(30, 34, 46), 11.0f);
}

static void draw_dock(int mouse_x, int mouse_y) {
    dock_rebuild();

    int dx, dy, dw, dh;
    dock_geometry(&dx, &dy, &dw, &dh);

    int hovered = dock_hit_test(mouse_x, mouse_y);
    hovered_dock_icon = hovered;

    int drag_hide_pin = -1;
    if (g_drag_source == DRAG_FROM_DOCK && g_drag_active) {
        drag_hide_pin = g_drag_src_index;
    }

    static rtc_time_t last_clock_time = {0};
    static char clock_text[6] = "00:00";
    static char date_text[11] = "01.01.2026";
    rtc_time_t current_time;
    rtc_get_time(&current_time);
    if (current_time.hour != last_clock_time.hour || current_time.minute != last_clock_time.minute ||
        current_time.day != last_clock_time.day) {
        clock_text[0] = (char)('0' + (current_time.hour / 10));
        clock_text[1] = (char)('0' + (current_time.hour % 10));
        clock_text[2] = ':';
        clock_text[3] = (char)('0' + (current_time.minute / 10));
        clock_text[4] = (char)('0' + (current_time.minute % 10));
        clock_text[5] = '\0';

        unsigned y = current_time.year;
        date_text[0] = (char)('0' + (current_time.day / 10) % 10);
        date_text[1] = (char)('0' + (current_time.day % 10));
        date_text[2] = '.';
        date_text[3] = (char)('0' + (current_time.month / 10) % 10);
        date_text[4] = (char)('0' + (current_time.month % 10));
        date_text[5] = '.';
        date_text[6] = (char)('0' + (y / 1000) % 10);
        date_text[7] = (char)('0' + (y / 100) % 10);
        date_text[8] = (char)('0' + (y / 10) % 10);
        date_text[9] = (char)('0' + (y % 10));
        date_text[10] = '\0';
        last_clock_time = current_time;
    }

    draw_dock_content(dx, dy, dw, dh, hovered, drag_hide_pin, clock_text, date_text);
}
'''
cut("static void draw_dock_content(", "static void draw_drag_ghost(void) {", DOCK, "dock")

# ======================================================================
# 4) Renkli trafik isiklari + golge + pencere cercevesi
# ======================================================================
TL = r'''static void draw_traffic_lights(int x, int y, int mouse_x, int mouse_y, bool focused) {
    uint32_t cols[3] = { graphics_rgb(255, 95, 87), graphics_rgb(254, 188, 46), graphics_rgb(40, 200, 64) };
    uint32_t edge[3] = { graphics_rgb(210, 66, 58), graphics_rgb(206, 146, 28), graphics_rgb(26, 156, 46) };
    uint32_t off = graphics_rgb(64, 69, 84);

    int cy = y + GUI_TITLEBAR_HEIGHT / 2;
    bool group_hover = (mouse_x >= x + 4 && mouse_x < x + 64 && mouse_y >= cy - 10 && mouse_y < cy + 10);

    for (int i = 0; i < 3; i++) {
        int cx = x + 14 + (i * 18);
        bool lit = focused || group_hover;

        fill_rounded_rect_alpha(cx - 6, cy - 6, 12, 12, 6, lit ? cols[i] : off, 255);
        graphics_stroke_rounded_rect(cx - 6, cy - 6, 12, 12, 6, 1, lit ? edge[i] : graphics_rgb(50, 54, 68), 255);

        if (group_hover) {
            uint32_t gl = graphics_rgb(62, 22, 18);
            if (i == 0) {
                graphics_draw_line(cx - 2, cy - 2, cx + 2, cy + 2, gl);
                graphics_draw_line(cx + 2, cy - 2, cx - 2, cy + 2, gl);
            } else if (i == 1) {
                graphics_draw_line(cx - 3, cy, cx + 3, cy, graphics_rgb(80, 52, 6));
            } else {
                graphics_draw_rect(cx - 3, cy - 3, 6, 6, graphics_rgb(10, 66, 18));
            }
        }
    }
}

'''
cut("static void draw_traffic_lights(", "static void draw_window_shadow(", TL, "traffic")
rep("    graphics_draw_shadow(x, y, w, h, 10, 10, 6, 140);", "    graphics_draw_shadow(x, y, w, h, 10, 16, 8, 150);", "shadow")
rep("        uint32_t win_border_color = focused ? COLOR_BORDER_SUBTLE : graphics_rgb(45, 45, 45);",
    "        uint32_t win_border_color = focused ? graphics_rgb(78, 88, 116) : graphics_rgb(40, 44, 56);", "win-border")

rep('''            if (titlebar_h > 0) {
                fill_rounded_rect_alpha(cur_x + 1, cur_y + 1, cur_w - 2, titlebar_h,
                    win_radius > 8 ? 8 : win_radius, title_bg, win_alpha);
            }

            if (show_chrome_details) {
                draw_traffic_lights(cur_x, cur_y, mouse_x, mouse_y, focused);

                if (cur_w > 90) {
                    ui_draw_text_bold(win->title, cur_x + 70, cur_y + 6,
                        focused ? COLOR_TEXT_MAIN : COLOR_TEXT_MUTED,
                        title_bg, 13.0f);
                }
            }
''', '''            if (titlebar_h > 0) {
                int rr = win_radius > 8 ? 8 : win_radius;
                uint32_t tc_top = focused ? graphics_rgb(46, 52, 70) : graphics_rgb(28, 31, 42);
                uint32_t tc_bot = focused ? graphics_rgb(32, 36, 50) : graphics_rgb(22, 24, 33);
                fill_rounded_rect_alpha(cur_x + 1, cur_y + 1, cur_w - 2, titlebar_h, rr, tc_top, win_alpha);
                if (win_alpha >= 250) {
                    for (int row = rr; row < titlebar_h; row++) {
                        graphics_fill_rect(cur_x + 1, cur_y + 1 + row, cur_w - 2, 1,
                            lerp_rgb(tc_top, tc_bot, row, titlebar_h));
                    }
                    graphics_fill_rect(cur_x + 1, cur_y + titlebar_h, cur_w - 2, 1,
                        focused ? graphics_rgb(16, 18, 26) : graphics_rgb(14, 16, 22));
                    if (focused) {
                        graphics_fill_rect(cur_x + rr, cur_y + 1, cur_w - 2 * rr, 1, graphics_rgb(108, 120, 154));
                    }
                }
            }

            if (show_chrome_details) {
                draw_traffic_lights(cur_x, cur_y, mouse_x, mouse_y, focused);

                if (cur_w > 140) {
                    int tw_est = ui_text_w_est_bold(win->title, 13.0f);
                    int tx = cur_x + (cur_w - tw_est) / 2;
                    if (tx < cur_x + 70) tx = cur_x + 70;
                    ui_draw_text_bold(win->title, tx, cur_y + 6,
                        focused ? COLOR_TEXT_MAIN : graphics_rgb(130, 136, 152),
                        graphics_rgb(38, 43, 58), 13.0f);
                }
            }
''', "titlebar")

# ======================================================================
# 5) Launchpad: cam panel + ikon karolari + eksik ikonlar icin harf rozeti
# ======================================================================
LP = r'''static void render_start_menu_content(int menu_x, int menu_y, int menu_h, int count, int mouse_x, int mouse_y) {
    /* Buzlu cam panel */
    glass_fill(menu_x, menu_y, GUI_LP_PANEL_W, menu_h, 26, graphics_rgb(8, 10, 18), 204);
    graphics_stroke_rounded_rect(menu_x, menu_y, GUI_LP_PANEL_W, menu_h, 26, 1, graphics_rgb(86, 94, 118), 255);
    graphics_fill_rect(menu_x + 26, menu_y + 1, GUI_LP_PANEL_W - 52, 1, graphics_rgb(112, 122, 152));

    uint32_t head_bg = graphics_rgb(26, 30, 42);
    ui_draw_text_bold("Uygulamalar", menu_x + GUI_LP_PAD + 4, menu_y + 18, COLOR_TEXT_MAIN, head_bg, 15.0f);
    graphics_fill_rect(menu_x + GUI_LP_PAD, menu_y + GUI_LP_PAD + GUI_LP_HEADER_H - 8,
                       GUI_LP_PANEL_W - GUI_LP_PAD * 2, 1, graphics_rgb(70, 78, 100));

    int games_idx = count;
    int power_idx = count + 1;
    int total = count + 2;

    for (int i = 0; i < total; i++) {
        bool is_drag_src = (g_drag_source == DRAG_FROM_STARTMENU && g_drag_active && g_drag_src_index == i);
        if (is_drag_src) continue;

        int cx, cy;
        lp_cell_rect(menu_x, menu_y, i, &cx, &cy);

        bool hover = (mouse_x >= cx && mouse_x < cx + GUI_LP_CELL_W &&
                      mouse_y >= cy && mouse_y < cy + GUI_LP_CELL_H);

        int icon_x = cx + (GUI_LP_CELL_W - GUI_LP_ICON_SIZE) / 2;
        int icon_y = cy + 8;

        /* ikon karosu */
        int tile = GUI_LP_ICON_SIZE + 14;
        fill_rounded_rect_alpha(icon_x - 7, icon_y - 7, tile, tile, 18,
            graphics_rgb(255, 255, 255), hover ? 42 : 16);
        if (hover) {
            graphics_stroke_rounded_rect(icon_x - 7, icon_y - 7, tile, tile, 18, 1, graphics_rgb(128, 140, 172), 255);
        }

        const char *label;

        if (i == games_idx) {
            fill_rounded_rect_alpha(icon_x, icon_y, GUI_LP_ICON_SIZE, GUI_LP_ICON_SIZE, 14,
                g_games_submenu_open ? COLOR_ACCENT_BLUE : graphics_rgb(54, 62, 90), 255);
            gui_draw_png("tetris.png", icon_x + 8, icon_y + 8);
            label = "Oyunlar";
        } else if (i == power_idx) {
            fill_rounded_rect_alpha(icon_x, icon_y, GUI_LP_ICON_SIZE, GUI_LP_ICON_SIZE, 14,
                g_power_submenu_open ? COLOR_ACCENT_RED : graphics_rgb(88, 48, 54), 255);
            gui_draw_png("shutdown.png", icon_x + 8, icon_y + 8);
            label = "Güç";
        } else {
            char icon_png[32];
            const asset_t *icon_bmp;
            get_startmenu_icon_ref(i, icon_png, sizeof(icon_png), &icon_bmp);
            label = g_start_menu_cache[i].display_name;

            if (icon_png[0] && asset_find(icon_png)) {
                gui_draw_png(icon_png, icon_x, icon_y);
            } else if (icon_bmp != NULL) {
                bmp_draw(icon_bmp->data, icon_bmp->size, icon_x, icon_y, true);
            } else {
                /* ikonu olmayan uygulamalar icin harf rozeti (bos kare yerine) */
                uint32_t bc = graphics_rgb(56, 66, 98);
                fill_rounded_rect_alpha(icon_x, icon_y, GUI_LP_ICON_SIZE, GUI_LP_ICON_SIZE, 14, bc, 255);
                char ini[3] = { label[0] ? label[0] : '?', 0, 0 };
                if (((unsigned char)label[0] & 0xE0) == 0xC0 && label[1]) ini[1] = label[1];
                ui_draw_text_bold(ini, icon_x + GUI_LP_ICON_SIZE / 2 - 8, icon_y + 10,
                    COLOR_ACCENT_GLOW, bc, 24.0f);
            }
        }

        /* Uzun etiketler komsu hucreye tasmasin: sigmazsa fontu kucult */
        float lsz = 11.5f;
        int text_w = ui_text_w_est(label, lsz);
        if (text_w > GUI_LP_CELL_W - 6) { lsz = 10.5f; text_w = ui_text_w_est(label, lsz); }
        if (text_w > GUI_LP_CELL_W - 2) { lsz = 9.5f;  text_w = ui_text_w_est(label, lsz); }
        int text_x = cx + (GUI_LP_CELL_W - text_w) / 2;
        if (text_x < cx + 1) text_x = cx + 1;
        int text_y = icon_y + GUI_LP_ICON_SIZE + 10;

        ui_draw_text(label, text_x, text_y,
            hover ? COLOR_TEXT_MAIN : graphics_rgb(190, 197, 212), graphics_rgb(24, 28, 40), lsz);
    }
}

'''
cut("static void render_start_menu_content(", "static void draw_start_menu(int mouse_x", LP, "launchpad")

# alt menuler: vurgulu hover
rep("item_h, 6, COLOR_HOVER_BG, 255);", "item_h, 6, COLOR_ACCENT_BLUE, 255);", "submenu-hover", count=0)

# ======================================================================
# 6) Baglam menusu + bildirim
# ======================================================================
rep('''    fill_rounded_rect_alpha(x, y, GUI_CTX_MENU_W, menu_h, 8, graphics_rgb(35, 35, 35), 245);
    graphics_draw_rounded_rect(x, y, GUI_CTX_MENU_W, menu_h, 8, COLOR_BORDER_SUBTLE);
''', '''    fill_rounded_rect_alpha(x, y, GUI_CTX_MENU_W, menu_h, 10, graphics_rgb(22, 25, 34), 248);
    graphics_stroke_rounded_rect(x, y, GUI_CTX_MENU_W, menu_h, 10, 1, graphics_rgb(72, 80, 104), 255);
''', "ctx-bg")
rep("            fill_rounded_rect_alpha(x + 3, item_y, GUI_CTX_MENU_W - 6, GUI_CTX_ITEM_H, 5, COLOR_HOVER_BG, 255);",
    "            fill_rounded_rect_alpha(x + 4, item_y, GUI_CTX_MENU_W - 8, GUI_CTX_ITEM_H, 6, COLOR_ACCENT_BLUE, 255);", "ctx-hover")
rep('''        ui_draw_text(item->label, x + 12, item_y + 5,
            item->enabled ? COLOR_TEXT_MAIN : COLOR_TEXT_MUTED,
            graphics_rgb(35, 35, 35), 12.0f);''', '''        ui_draw_text(item->label, x + 14, item_y + 5,
            item->enabled ? COLOR_TEXT_MAIN : COLOR_TEXT_MUTED,
            hover ? COLOR_ACCENT_BLUE : graphics_rgb(22, 25, 34), 12.0f);''', "ctx-text")

rep('''    fill_rounded_rect_alpha(box_x, box_y, box_w, box_h, 8, COLOR_WIN_BG, alpha);
    graphics_draw_rounded_rect(box_x, box_y, box_w, box_h, 8, COLOR_BORDER_SUBTLE);

    ui_draw_text(g_notify_text, box_x + 16, box_y + 10,
        COLOR_TEXT_MAIN, COLOR_WIN_BG, 13.0f);''', '''    fill_rounded_rect_alpha(box_x, box_y, box_w, box_h, 12, graphics_rgb(22, 25, 34), alpha);
    graphics_stroke_rounded_rect(box_x, box_y, box_w, box_h, 12, 1, graphics_rgb(72, 80, 104), 255);
    fill_rounded_rect_alpha(box_x + 14, box_y + box_h / 2 - 4, 8, 8, 4, COLOR_ACCENT_GLOW, alpha);

    ui_draw_text(g_notify_text, box_x + 34, box_y + 10,
        COLOR_TEXT_MAIN, graphics_rgb(22, 25, 34), 13.0f);''', "notify")

# ======================================================================
# 7) Ayni hata: graphics_draw_rounded_rect() DOLU cizer (kenarlik degil) -> alt menuler ve
#    widget'lar duz renkli kaliyordu. Kenarliklar graphics_stroke_rounded_rect ile cizilir.
# ======================================================================
rep("""    fill_rounded_rect_alpha(sub_x, sub_y, sub_w, sub_h, 10, COLOR_WIN_BG, 245);
    graphics_draw_rounded_rect(sub_x, sub_y, sub_w, sub_h, 10, COLOR_BORDER_SUBTLE);""",
    """    fill_rounded_rect_alpha(sub_x, sub_y, sub_w, sub_h, 12, graphics_rgb(22, 25, 34), 248);
    graphics_stroke_rounded_rect(sub_x, sub_y, sub_w, sub_h, 12, 1, graphics_rgb(72, 80, 104), 255);""", "submenu-bg", count=2)
rep("    graphics_draw_rounded_rect(abs_x, abs_y, btn->w, btn->h, 6, border_color);",
    "    graphics_stroke_rounded_rect(abs_x, abs_y, btn->w, btn->h, 6, 1, border_color, 255);", "button-border")
rep("    graphics_draw_rounded_rect(abs_x, abs_y, tb->w, tb->h, 6, border_color);",
    "    graphics_stroke_rounded_rect(abs_x, abs_y, tb->w, tb->h, 6, 1, border_color, 255);", "textbox-border")

shutil.copyfile(P, P + ".bak_remake")
with open(P, "w", encoding="utf-8", newline="") as f: f.write(s.replace("\n", "\r\n") if crlf else s)
print("OK:", P)
