/* ==============================================================================
 * kruntime -- KayaOS M5 kapp Runtime v2 dogrulama uygulamasi
 * ------------------------------------------------------------------------------
 * Gosterdikleri:
 *   - argv:  runapp /kruntime.kapp alpha beta  -> argc/argv
 *   - heap:  kaya_malloc/free/realloc + istatistik
 *   - FS:    kaya_stat + kaya_readdir
 *   - girdi: basma/birakma + modifier, fare hareketi/tik, odak olayi
 *   - surec: kaya_spawn + kaya_wait_blocking (kchild.kapp -> kod 42)
 *
 * Kisayol: s = cocuk surec baslat, q = cikis
 * ============================================================================== */
#include "kaya/libkaya.h"

#define WIN_W       460
#define WIN_H       280
#define CONTENT_W   (WIN_W - 2)
#define CONTENT_H   (WIN_H - 30)

#define COL_BG      0x0F172Au
#define COL_PANEL   0x16213Bu
#define COL_INK     0xE5E7EBu
#define COL_DIM     0x94A3B8u
#define COL_ACCENT  0x3B82F6u
#define COL_GREEN   0x22C55Eu
#define COL_YELLOW  0xFBBF24u

static int g_keys_down = 0;
static int g_keys_up = 0;
static int g_clicks = 0;
static int g_moves = 0;
static int g_spawn_state = 0;     /* 0=yok, 1=bekliyor, 2=bitti */
static int g_child_pid = -1;
static int g_child_code = -999;

static int heap_selftest(void) {
    kaya_logf("[M5] heap total=%u used_before=%u",
              (unsigned int)kaya_heap_total(),
              (unsigned int)kaya_heap_used());

    unsigned char *a = (unsigned char *)kaya_malloc(1000);
    unsigned char *b = (unsigned char *)kaya_malloc(2000);
    unsigned char *c = (unsigned char *)kaya_malloc(3000);
    int ok = (a != 0 && b != 0 && c != 0);

    if (ok) {
        kaya_memset(a, 0xAA, 1000);
        kaya_memset(c, 0xCC, 3000);
        kaya_free(b);
        b = 0;
        unsigned char *d = (unsigned char *)kaya_malloc(1500);
        ok = (d != 0 && a[0] == 0xAA && a[999] == 0xAA &&
              c[0] == 0xCC && c[2999] == 0xCC);
        kaya_free(a);
        kaya_free(c);
        kaya_free(d);
    } else {
        kaya_free(a);
        kaya_free(b);
        kaya_free(c);
    }

    kaya_logf("[M5] heap %s used_after=%u blocks=%d",
              ok ? "ok" : "FAIL",
              (unsigned int)kaya_heap_used(), kaya_heap_blocks());
    return ok;
}

static void fs_selftest(void) {
    kaya_stat_t st;
    int r = kaya_stat("/kpanel.kapp", &st);
    if (r == 0) {
        kaya_logf("[M5] stat /kpanel.kapp size=%u type=%d node=%d",
                  (unsigned int)st.size, st.type, st.node);
    } else {
        kaya_logf("[M5] stat FAIL rc=%d", r);
    }

    int count = 0;
    for (int i = 0; i < 8; i++) {
        kaya_dirent_t de;
        int rr = kaya_readdir("/", i, &de);
        if (rr != 1) break;
        kaya_logf("[M5] dirent[%d] %s type=%d size=%u", i, de.name,
                  de.type, (unsigned int)de.size);
        count++;
    }
    kaya_logf("[M5] readdir / count=%d", count);
}

static void draw(int win, int argc, const char *arg1) {
    char line[96];

    kaya_win_rect(win, 0, 0, CONTENT_W, CONTENT_H, COL_BG);
    kaya_win_rect(win, 0, 0, CONTENT_W, 2, COL_ACCENT);
    kaya_win_rect(win, 10, 10, CONTENT_W - 20, 52, COL_PANEL);
    kaya_win_text_ft(win, 16, 14, "M5 -- kapp Runtime v2",
                     COL_INK, COL_BG, 190);
    kaya_win_text_ft(win, 17, 39, "argv + heap + fs + input + spawn",
                     COL_DIM, COL_BG, 105);
    kaya_win_line(win, 10, 70, CONTENT_W - 11, 70, COL_ACCENT);

    kaya_snprintf(line, sizeof(line), "pid=%d  argc=%d  argv[1]=%s",
                  kaya_getpid(), argc, arg1);
    kaya_win_text_ft(win, 16, 80, line, COL_INK, COL_BG, 115);

    kaya_snprintf(line, sizeof(line), "heap %u/%u B  blocks=%d",
                  (unsigned int)kaya_heap_used(),
                  (unsigned int)kaya_heap_total(), kaya_heap_blocks());
    kaya_win_text_ft(win, 16, 104, line, COL_DIM, COL_BG, 105);

    kaya_snprintf(line, sizeof(line), "key down=%d up=%d  click=%d move=%d",
                  g_keys_down, g_keys_up, g_clicks, g_moves);
    kaya_win_text_ft(win, 16, 126, line, COL_DIM, COL_BG, 105);

    if (g_spawn_state == 0) {
        kaya_win_text_ft(win, 16, 150, "spawn: hazir ('s' ile dene)",
                         COL_YELLOW, COL_BG, 105);
    } else if (g_spawn_state == 1) {
        kaya_snprintf(line, sizeof(line), "spawn: cocuk pid=%d calisiyor...",
                      g_child_pid);
        kaya_win_text_ft(win, 16, 150, line, COL_YELLOW, COL_BG, 105);
    } else {
        kaya_snprintf(line, sizeof(line), "spawn: pid=%d cikis kodu=%d",
                      g_child_pid, g_child_code);
        kaya_win_text_ft(win, 16, 150, line,
                         (g_child_code == 42) ? COL_GREEN : COL_YELLOW,
                         COL_BG, 105);
    }

    kaya_win_text_ft(win, 16, 184, "q = cikis   s = cocuk surec",
                     COL_DIM, COL_BG, 100);
    kaya_win_line(win, 10, 208, CONTENT_W - 11, 208, COL_PANEL);
    kaya_win_text_ft(win, 16, 216,
                     "M5: heap, argv, stat/readdir, key up/down,",
                     COL_DIM, COL_BG, 100);
    kaya_win_text_ft(win, 16, 232,
                     "mouse move, focus, spawn/wait -- hepsi Ring3'ten.",
                     COL_DIM, COL_BG, 100);
}

static void start_spawn(void) {
    if (g_spawn_state != 0) return;

    g_spawn_state = 1;
    g_child_pid = kaya_spawn("/kchild.kapp", "42 test");
    kaya_logf("[M5] spawn /kchild.kapp -> pid=%d", g_child_pid);

    if (g_child_pid < 0) {
        g_spawn_state = 2;
        g_child_code = g_child_pid;
        kaya_logf("[M5] spawn FAIL rc=%d", g_child_pid);
        return;
    }

    int code = kaya_wait_blocking(g_child_pid);
    g_child_code = code;
    g_spawn_state = 2;
    kaya_logf("[M5] wait pid=%d code=%d", g_child_pid, code);
}

int main(void) {
    int win = kaya_win_create("M5 Runtime", WIN_W, WIN_H);
    if (win < 0) {
        kaya_logf("[M5] pencere acilamadi rc=%d", win);
        return 20;
    }

    int argc = kaya_argc();
    const char *arg1 = (argc > 1) ? kaya_argv(1) : "";

    kaya_logf("[M5] start pid=%d argc=%d", kaya_getpid(), argc);
    for (int i = 0; i < argc; i++) {
        kaya_logf("[M5] argv[%d]=%s", i, kaya_argv(i));
    }
    kaya_logf("[M5] cmdline=%s", kaya_cmdline());

    int heap_ok = heap_selftest();
    fs_selftest();
    kaya_logf("[M5] selftest heap=%s", heap_ok ? "PASS" : "FAIL");

    for (;;) {
        kwin_event_t ev;
        while (kaya_win_poll(win, &ev) == 1) {
            if (ev.type == KWIN_EV_KEY) {
                if (ev.pressed) g_keys_down++;
                else g_keys_up++;

                kaya_logf("[M5] KEY %s ch=%c sc=%d mods=%d",
                          ev.pressed ? "down" : "up",
                          (ev.ch >= 32 && ev.ch <= 126) ? (char)ev.ch : '?',
                          ev.scancode, ev.mods);

                if (ev.pressed && (ev.ch == 'q' || ev.ch == 'Q')) {
                    kaya_win_destroy(win);
                    return 0;
                }
                if (ev.pressed && (ev.ch == 's' || ev.ch == 'S')) {
                    start_spawn();
                }
            } else if (ev.type == KWIN_EV_MOUSE) {
                g_clicks++;
                kaya_logf("[M5] CLICK x=%d y=%d buttons=%d mods=%d",
                          ev.x, ev.y, ev.buttons, ev.mods);
            } else if (ev.type == KWIN_EV_MOUSE_MOVE) {
                g_moves++;
                if (g_moves <= 12) {
                    kaya_logf("[M5] MOVE x=%d y=%d buttons=%d",
                              ev.x, ev.y, ev.buttons);
                }
            } else if (ev.type == KWIN_EV_FOCUS) {
                kaya_logf("[M5] FOCUS %d", ev.x);
            } else if (ev.type == KWIN_EV_CLOSE) {
                kaya_win_destroy(win);
                return 0;
            }
        }

        if (!kaya_win_alive(win)) {
            kaya_win_destroy(win);
            return 0;
        }

        kaya_win_begin(win);
        draw(win, argc, arg1);
        kaya_win_end(win);

        kaya_sleep_ms(16);
    }
}
