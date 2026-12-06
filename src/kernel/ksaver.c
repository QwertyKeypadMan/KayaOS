#include "kernel/ksaver.h"
#include "kernel/graphics.h"
#include "kernel/gui.h"
#include "kernel/rtc.h"

#include <stdint.h>
#include <stddef.h>

#define KS_CELL_W     14
#define KS_CELL_H     16
#define KS_MAX_COLS   128
#define KS_MAX_ROWS   80
#define KS_TRAIL      14
#define KS_FONT_SIZE  14.0f
#define KS_CHECK_EVERY 30   /* RTC'yi her 30 karede bir oku (port I/O ucuz degil) */

static bool     s_active = false;
static bool     s_poked = true;      /* ilk karede "aktivite var" say */
static uint32_t s_last_activity_s = 0;
static uint32_t s_check_counter = 0;

static int      s_head[KS_MAX_COLS];
static uint8_t  s_speed[KS_MAX_COLS];
static uint8_t  s_tick[KS_MAX_COLS];
static char     s_grid[KS_MAX_COLS][KS_MAX_ROWS];
static bool     s_inited = false;
static uint32_t s_rng = 0x1234ABCDu;

/* Gercek zaman (gui.c'deki TSC tabanli sayac) */
extern uint32_t gui_now_ms(void);
#define KS_STEP_MS 45u
static uint32_t s_last_step_ms = 0;
static uint32_t s_last_check_ms = 0;

static uint32_t rnd(void) {
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static char rand_glyph(void) {
    static const char set[] =
        "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz@#$%&*+=<>?";
    return set[rnd() % (sizeof(set) - 1)];
}

static uint32_t seconds_of_day(void) {
    rtc_time_t t;
    rtc_get_time(&t);
    return (uint32_t)t.hour * 3600u + (uint32_t)t.minute * 60u + (uint32_t)t.second;
}

void ksaver_poke(void) {
    s_poked = true;
}

bool ksaver_active(void) {
    return s_active;
}

static void ksaver_init_columns(int rows) {
    s_rng ^= seconds_of_day() * 2654435761u;
    if (s_rng == 0) s_rng = 0xDEADBEEFu;
    for (int c = 0; c < KS_MAX_COLS; c++) {
        s_head[c]  = -(int)(rnd() % (uint32_t)(rows > 0 ? rows : 1));
        s_speed[c] = (uint8_t)(1 + rnd() % 4);
        s_tick[c]  = 0;
        for (int r = 0; r < KS_MAX_ROWS; r++) s_grid[c][r] = rand_glyph();
    }
    s_inited = true;
}

static void ksaver_draw(void) {
    int w = (int)graphics_width();
    int h = (int)graphics_height();
    int cols = w / KS_CELL_W;
    int rows = h / KS_CELL_H;
    if (cols > KS_MAX_COLS) cols = KS_MAX_COLS;
    if (rows > KS_MAX_ROWS) rows = KS_MAX_ROWS;
    if (cols < 1 || rows < 1) return;

    if (!s_inited) { ksaver_init_columns(rows); s_last_step_ms = 0; }

    uint32_t black = graphics_rgb(0, 0, 0);
    graphics_fill_rect(0, 0, w, h, black);

    /* Kac adim ilerlenecek: kareye degil gercek zamana bagli */
    int steps = 0;
    {
        uint32_t now_ms = gui_now_ms();
        if (s_last_step_ms == 0 || now_ms - s_last_step_ms > 1000u) s_last_step_ms = now_ms;
        while (now_ms - s_last_step_ms >= KS_STEP_MS && steps < 4) {
            s_last_step_ms += KS_STEP_MS;
            steps++;
        }
    }

    for (int c = 0; c < cols; c++) {
        for (int st = 0; st < steps; st++) {
            /* kolonu ilerlet */
            if (++s_tick[c] >= s_speed[c]) {
                s_tick[c] = 0;
                s_head[c]++;
                if (s_head[c] - KS_TRAIL > rows) {
                    s_head[c]  = -(int)(rnd() % (uint32_t)rows);
                    s_speed[c] = (uint8_t)(1 + rnd() % 4);
                }
            }

            /* ara sira bir hucrenin harfi degissin (canli his) */
            if ((rnd() & 7u) == 0) s_grid[c][rnd() % (uint32_t)rows] = rand_glyph();
        }

        for (int t = 0; t < KS_TRAIL; t++) {
            int row = s_head[c] - t;
            if (row < 0 || row >= rows) continue;

            uint32_t color;
            if (t == 0) {
                color = graphics_rgb(210, 255, 220);               /* parlak bas */
            } else {
                int g = 255 - (t * 215) / KS_TRAIL;                /* yesil, giderek soner */
                color = graphics_rgb(0, (uint8_t)g, (uint8_t)(g / 6));
            }

            char s[2] = { s_grid[c][row], '\0' };
            ui_draw_text(s, c * KS_CELL_W, row * KS_CELL_H, color, black, KS_FONT_SIZE);
        }
    }

    ui_draw_text("KayaOS", w / 2 - 70, h / 2 - 30,
                 graphics_rgb(180, 255, 200), black, 44.0f);
    ui_draw_text("uyanmak icin fareyi oynat ya da bir tusa bas", w / 2 - 150, h / 2 + 30,
                 graphics_rgb(0, 150, 60), black, 13.0f);

    graphics_present();
}

bool ksaver_frame(bool *left_click, bool *right_click) {
    if (s_poked) {
        s_poked = false;
        s_last_activity_s = seconds_of_day();
        s_check_counter = 0;

        if (s_active) {
            /* Uyanma: uyandiran tik/tus arkadaki pencereye gecmesin. */
            s_active = false;
            if (left_click)  *left_click = false;
            if (right_click) *right_click = false;
        }
        return false;
    }

    if (!s_active) {
        if (gui_now_ms() - s_last_check_ms >= 250u) {
            s_last_check_ms = gui_now_ms();
            s_check_counter = 0;
            uint32_t now = seconds_of_day();
            uint32_t idle = (now + 86400u - s_last_activity_s) % 86400u;
            if (idle >= KSAVER_IDLE_SECONDS) {
                s_active = true;
                s_inited = false;   /* her aktivasyonda taze desen */
            }
        }
        return false;
    }

    ksaver_draw();
    return true;
}
