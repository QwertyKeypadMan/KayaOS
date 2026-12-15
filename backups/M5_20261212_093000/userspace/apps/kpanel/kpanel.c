/* ==============================================================================
 * kpanel -- KayaOS Ring3 Sistem Paneli (M3)
 * ------------------------------------------------------------------------------
 * Ilk gercek GUI uygulamasi. libkaya pencere API'si ile kendi penceresini acar,
 * canli sistem istatistiklerini ve surec listesini cizer; klavye ve fare
 * olaylarini isler.
 *
 * Kisayollar : r = yenile, q = cikis
 * Fare       : [ Yenile ] ve [ Cikis ] dugmeleri
 * ============================================================================== */
#include "kaya/libkaya.h"

#define WIN_W        560
#define WIN_H        360
#define CONTENT_W    (WIN_W - 2)
#define CONTENT_H    (WIN_H - 30)

#define COL_BG        0x14161Cu
#define COL_TEXT      0xF3F4F6u
#define COL_MUTED     0x9CA3AFu
#define COL_ACCENT    0x3B82F6u
#define COL_GREEN     0x22C55Eu
#define COL_YELLOW    0xF59E0Bu
#define COL_RED       0xEF4444u
#define COL_BTN       0x2A3040u
#define COL_BTN_HOVER 0x3A4358u
#define COL_BAR_BG    0x252A36u
#define COL_WHITE     0xFFFFFFu

#define MAX_ROWS     12
#define BTN_Y        296
#define BTN_H        24

#define CANVAS_W     (CONTENT_W - 24)
#define CANVAS_H     16

static process_info_t g_procs[MAX_ROWS];
static uint32_t g_ram_px[CANVAS_W * CANVAS_H];   /* BSS: dosyaya girmez */
static kaya_canvas_t g_ram_bar;
static int g_canvas_ready = 0;

static uint32_t lighten(uint32_t color, int amount) {
    int r = (int)((color >> 16) & 0xFF) + amount;
    int g = (int)((color >> 8) & 0xFF) + amount;
    int b = (int)(color & 0xFF) + amount;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void put_str(char *out, int cap, int *n, const char *s) {
    int i = 0;
    if (s == 0) return;
    while (s[i] != '\0' && *n < cap - 1) out[(*n)++] = s[i++];
}

static void put_field(char *out, int cap, int *n, const char *s, int width) {
    int i = 0;
    while (s != 0 && s[i] != '\0' && i < width && *n < cap - 1) {
        out[(*n)++] = s[i++];
    }
    while (i < width && *n < cap - 1) {
        out[(*n)++] = ' ';
        i++;
    }
}

static const char *state_short(process_state_t st) {
    switch (st) {
        case PROC_STATE_RUNNING:   return "RUN";
        case PROC_STATE_READY:     return "READY";
        case PROC_STATE_SLEEPING:  return "SLEEP";
        case PROC_STATE_WAITING:   return "WAIT";
        case PROC_STATE_SUSPENDED: return "SUSP";
        case PROC_STATE_ZOMBIE:    return "ZOMBIE";
        default:                   return "-";
    }
}

static void draw_panel(int win, const system_stats_t *st, int nproc,
                       int clicks, int refreshes) {
    char buf[128];
    int n;
    char num[12];

    (void)kaya_win_begin(win);

    /* Arka plan */
    kaya_win_rect(win, 0, 0, CONTENT_W, CONTENT_H, COL_BG);
    kaya_win_rect(win, 0, 0, CONTENT_W, 2, COL_ACCENT);

    /* Baslik (FreeType/ui_draw_text) */
    kaya_win_text_ft(win, 12, 6, "KayaOS Sistem Paneli", COL_WHITE, COL_BG, 190);
    kaya_win_text_ft(win, 13, 31, "Ring3 / libkaya -- M3", COL_MUTED, COL_BG, 110);
    {
        int wlabel = kaya_win_text_ft_width("M3 canvas", 110);
        if (wlabel > 0)
            kaya_win_text_ft(win, CONTENT_W - 12 - wlabel, 31,
                             "M3 canvas", COL_ACCENT, COL_BG, 110);
    }

    /* Uptime + surec sayisi */
    kaya_utoa((uint32_t)st->total_system_ticks, num);
    n = 0;
    put_str(buf, sizeof(buf), &n, "Uptime: ");
    put_str(buf, sizeof(buf), &n, num);
    put_str(buf, sizeof(buf), &n, " ms    Aktif surec: ");
    kaya_utoa(st->total_processes, num);
    put_str(buf, sizeof(buf), &n, num);
    buf[n] = '\0';
    kaya_win_text(win, 12, 50, buf, COL_TEXT, COL_BG, 1);

    /* RAM metni */
    uint32_t total_kb = (uint32_t)(st->total_ram_bytes >> 10);
    uint32_t used_kb  = (uint32_t)(st->used_ram_bytes >> 10);
    uint32_t pct = (total_kb > 0) ? (used_kb * 100u / total_kb) : 0;

    kaya_utoa(used_kb, num);
    n = 0;
    put_str(buf, sizeof(buf), &n, "RAM: ");
    put_str(buf, sizeof(buf), &n, num);
    put_str(buf, sizeof(buf), &n, " / ");
    kaya_utoa(total_kb, num);
    put_str(buf, sizeof(buf), &n, num);
    put_str(buf, sizeof(buf), &n, " KB  (%");
    kaya_utoa(pct, num);
    put_str(buf, sizeof(buf), &n, num);
    put_str(buf, sizeof(buf), &n, ")");
    buf[n] = '\0';
    kaya_win_text(win, 12, 64, buf, COL_TEXT, COL_BG, 1);

    /* RAM cubugu -- M4 piksel canvas'i: her sutun tek tek hesaplanir,
     * ustte parlama, %10'da tick, dolum icinde bitmap yazi. */
    int bar_x = 12, bar_y = 78, bar_w = CANVAS_W, bar_h = CANVAS_H;
    if (!g_canvas_ready) {
        kaya_canvas_init(&g_ram_bar, CANVAS_W, CANVAS_H, g_ram_px);
        g_canvas_ready = 1;
    }
    kaya_canvas_clear(&g_ram_bar, COL_BAR_BG);

    uint32_t fill_w = (uint32_t)bar_w * pct / 100u;
    uint32_t bar_col = (pct < 60) ? COL_GREEN : (pct < 85) ? COL_YELLOW : COL_RED;

    for (uint32_t x = 0; x < fill_w && (int)x < bar_w; x++) {
        int t = (bar_w > 1) ? (int)(x * 64u / (uint32_t)bar_w) : 0;
        uint32_t col = lighten(bar_col, t);
        kaya_canvas_fill_rect(&g_ram_bar, (int)x, 0, 1, CANVAS_H, col);
    }
    if (fill_w > 0) {
        kaya_canvas_fill_rect(&g_ram_bar, 0, 0, (int)fill_w, 1,
                              lighten(bar_col, 90));
        kaya_canvas_fill_rect(&g_ram_bar, 0, CANVAS_H - 1, (int)fill_w, 1,
                              lighten(bar_col, -40));
    }
    for (int x = 0; x < bar_w; x += bar_w / 10) {
        uint32_t tick = (x < (int)fill_w) ? lighten(bar_col, 70) : COL_BTN_HOVER;
        kaya_canvas_vline(&g_ram_bar, x, 0, CANVAS_H, tick);
    }
    {
        char ptxt[24];
        int pn = 0;
        put_str(ptxt, sizeof(ptxt), &pn, "RAM %");
        kaya_utoa(pct, num);
        put_str(ptxt, sizeof(ptxt), &pn, num);
        ptxt[pn] = '\0';
        kaya_canvas_text(&g_ram_bar, 5, 4, ptxt, COL_WHITE, 0x01000000, 1);
    }
    kaya_canvas_present(win, &g_ram_bar, bar_x, bar_y);

    /* Tablo basligi */
    kaya_win_text(win, 12, 98,
                  "PID  ISIM              DURUM   RAM_KB  UPTIME",
                  COL_ACCENT, COL_BG, 1);
    kaya_win_rect(win, 12, 108, CONTENT_W - 24, 1, COL_BAR_BG);

    /* Surec satirlari */
    int rows = (nproc > MAX_ROWS) ? MAX_ROWS : nproc;
    for (int i = 0; i < rows; i++) {
        int y = 114 + i * 10;
        kaya_utoa(g_procs[i].pid, num);
        n = 0;
        put_field(buf, sizeof(buf), &n, num, 5);
        put_field(buf, sizeof(buf), &n, g_procs[i].name, 18);
        put_field(buf, sizeof(buf), &n, state_short(g_procs[i].state), 8);
        kaya_utoa((uint32_t)(g_procs[i].ram_usage_bytes >> 10), num);
        put_field(buf, sizeof(buf), &n, num, 8);
        kaya_utoa((uint32_t)g_procs[i].uptime_ticks, num);
        put_field(buf, sizeof(buf), &n, num, 8);
        buf[n] = '\0';

        uint32_t row_col = (g_procs[i].state == PROC_STATE_RUNNING)
                           ? COL_GREEN : COL_TEXT;
        kaya_win_text(win, 12, y, buf, row_col, COL_BG, 1);
    }

    /* Alt bilgi */
    n = 0;
    put_str(buf, sizeof(buf), &n, "Yenileme: ");
    kaya_utoa((uint32_t)refreshes, num);
    put_str(buf, sizeof(buf), &n, num);
    put_str(buf, sizeof(buf), &n, "   Tiklama: ");
    kaya_utoa((uint32_t)clicks, num);
    put_str(buf, sizeof(buf), &n, num);
    put_str(buf, sizeof(buf), &n, "   r=yenile  q=cikis");
    buf[n] = '\0';
    kaya_win_text(win, 12, 268, buf, COL_MUTED, COL_BG, 1);

    /* Dugmeler */
    kaya_win_rect(win, 12, BTN_Y, 96, BTN_H, COL_BTN);
    kaya_win_rect(win, 116, BTN_Y, 96, BTN_H, 0x7F1D1Du);
    kaya_win_text(win, 20, BTN_Y + 8, "Yenile", COL_WHITE, COL_BTN, 1);
    kaya_win_text(win, 124, BTN_Y + 8, "Cikis", COL_WHITE, 0x7F1D1Du, 1);

    kaya_win_text(win, 224, BTN_Y + 8,
                  "Fare ile tiklayin (M3 kaniti)", COL_MUTED, COL_BG, 1);

    (void)kaya_win_end(win);
}

int main(void) {
    int win = kaya_win_create("KayaOS Sistem Paneli", WIN_W, WIN_H);
    if (win < 0) return 20;

    uint32_t last_refresh = 0;
    int refresh = 1;
    int clicks = 0;
    int refreshes = 0;

    for (;;) {
        kwin_event_t ev;
        while (kaya_win_poll(win, &ev) == 1) {
            if (ev.type == KWIN_EV_KEY) {
                if (ev.ch == 'q' || ev.ch == 'Q') {
                    kaya_win_destroy(win);
                    return 0;
                }
                if (ev.ch == 'r' || ev.ch == 'R') refresh = 1;
            } else if (ev.type == KWIN_EV_MOUSE) {
                if (ev.buttons & 1) {
                    clicks++;
                    /* [ Cikis ] dugmesi */
                    if (ev.x >= 116 && ev.x < 212 &&
                        ev.y >= BTN_Y && ev.y < BTN_Y + BTN_H) {
                        kaya_win_destroy(win);
                        return 0;
                    }
                    /* [ Yenile ] dugmesi */
                    if (ev.x >= 12 && ev.x < 108 &&
                        ev.y >= BTN_Y && ev.y < BTN_Y + BTN_H) {
                        refresh = 1;
                    }
                }
            } else if (ev.type == KWIN_EV_CLOSE) {
                kaya_win_destroy(win);
                return 0;
            }
        }

        if (!kaya_win_alive(win)) {
            kaya_win_destroy(win);
            return 0;
        }

        system_stats_t st;
        if (kaya_get_stats(&st) < 0) {
            kaya_win_destroy(win);
            return 21;
        }

        uint32_t now = (uint32_t)st.total_system_ticks;
        if (refresh || (now - last_refresh) >= 1000u) {
            int nproc = kaya_get_process_list(g_procs, MAX_ROWS);
            if (nproc < 0) nproc = 0;
            refreshes++;
            draw_panel(win, &st, nproc, clicks, refreshes);
            last_refresh = now;
            refresh = 0;
        }

        kaya_sleep_ms(50);
    }
}
