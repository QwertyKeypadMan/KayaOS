/* ==============================================================================
 * kcanvas -- KayaOS Ring3 piksel canvas demosu (M4)
 * ------------------------------------------------------------------------------
 * libkaya'nin yeni kaya_canvas_* API'sini kullanir: uygulama kendi piksel
 * tamponunu cizer, tek syscall ile pencereye gonderir. Ayrica cekirdegin
 * ui_draw_text (FreeType) cizimini kaya_win_text_ft ile kullanir.
 *
 * Kisayol : q = cikis
 * Fare    : sol tik -> isaretci halkasi
 * ============================================================================== */
#include "kaya/libkaya.h"

#define WIN_W        480
#define WIN_H        360
#define CW           (WIN_W - 2)     /* 478 */
#define CH           (WIN_H - 30)    /* 330 */

#define COL_INK      0xE5E7EBu
#define COL_DIM      0x6B7280u
#define COL_ACCENT   0x3B82F6u
#define COL_CYAN     0x22D3EEu
#define COL_PINK     0xF472B6u
#define COL_YELLOW   0xFBBF24u

static uint32_t g_pixels[CW * CH];   /* .bss: .kapp dosyasini buyutmez */
static kaya_canvas_t g_canvas;

/* 32 noktali birim cember (x100). */
static const int s_cos32[32] = {
     100,  98,  92,  83,  71,  56,  38,  20,
       0, -20, -38, -56, -71, -83, -92, -98,
    -100, -98, -92, -83, -71, -56, -38, -20,
       0,  20,  38,  56,  71,  83,  92,  98
};
static const int s_sin32[32] = {
       0,  20,  38,  56,  71,  83,  92,  98,
     100,  98,  92,  83,  71,  56,  38,  20,
       0, -20, -38, -56, -71, -83, -92, -98,
    -100, -98, -92, -83, -71, -56, -38, -20
};

static void put_uint(char *out, int *n, unsigned int v) {
    char tmp[12];
    int i = 0;
    if (v == 0) tmp[i++] = '0';
    while (v > 0) { tmp[i++] = (char)('0' + (v % 10u)); v /= 10u; }
    while (i > 0) out[(*n)++] = tmp[--i];
}

static void put_text(char *out, int *n, const char *s) {
    while (s != 0 && *s != '\0') out[(*n)++] = *s++;
}

static void draw_scene(int win, int phase, int clicks, int click_x, int click_y,
                       uint32_t frame) {
    kaya_canvas_t *c = &g_canvas;
    char buf[96];
    int n = 0;

    kaya_canvas_gradient_v(c, 0, 0, CW, CH, 0x141B2D, 0x070A12);

    /* Izgara */
    for (int x = 0; x < CW; x += 32)
        kaya_canvas_vline(c, x, 0, CH, 0x1B2438);
    for (int y = 0; y < CH; y += 32)
        kaya_canvas_hline(c, 0, y, CW, 0x1B2438);

    /* Ucgen dalgalar (x ekseninde kayan) */
    for (int k = 0; k < 3; k++) {
        uint32_t col = (k == 0) ? COL_ACCENT : (k == 1) ? COL_CYAN : COL_PINK;
        int base_y = 86 + k * 46;
        int amp = 16 + k * 7;
        int px = 0, py = base_y;
        for (int x = 0; x < CW; x += 4) {
            int t = (x + phase * (k + 1) * 2) & 127;
            int tri = (t < 64) ? (t - 32) : (96 - t);   /* -32..32 */
            int y = base_y + tri * amp / 32;
            kaya_canvas_line(c, px, py, x, y, col);
            px = x; py = y;
        }
    }

    /* Yorungedeki dolgulu daireler */
    int cx = CW / 2, cy = 232, orbit = 92;
    for (int k = 0; k < 3; k++) {
        int idx = (phase * 2 + k * 10) & 31;
        int x = cx + s_cos32[idx] * (orbit - k * 18) / 100;
        int y = cy + s_sin32[idx] * (orbit - k * 18) / 100;
        uint32_t halo = (k == 0) ? 0x1D4ED8u : (k == 1) ? 0x0E7490u : 0x9D174Du;
        uint32_t core = (k == 0) ? COL_ACCENT : (k == 1) ? COL_CYAN : COL_PINK;
        kaya_canvas_fill_circle(c, x, y, 12 + k * 3, halo);
        kaya_canvas_fill_circle(c, x, y, 6 + k, core);
        kaya_canvas_circle(c, x, y, 18 + k * 4, core);
    }

    /* Tiklama isareti */
    if (clicks > 0) {
        kaya_canvas_circle(c, click_x, click_y, 8, COL_YELLOW);
        kaya_canvas_circle(c, click_x, click_y, 12, COL_YELLOW);
        kaya_canvas_circle(c, click_x, click_y, 16, COL_YELLOW);
        kaya_canvas_hline(c, click_x - 22, click_y, 9, COL_YELLOW);
        kaya_canvas_hline(c, click_x + 14, click_y, 9, COL_YELLOW);
        kaya_canvas_vline(c, click_x, click_y - 22, 9, COL_YELLOW);
        kaya_canvas_vline(c, click_x, click_y + 14, 9, COL_YELLOW);
    }

    /* Canvas icinde 8x8 bitmap yazi */
    kaya_canvas_text(c, 12, CH - 24, "PIXEL CANVAS / kaya_canvas_*",
                     COL_INK, 0x01000000, 1);

    put_text(buf, &n, "frame ");
    put_uint(buf, &n, frame);
    put_text(buf, &n, "  tik ");
    put_uint(buf, &n, (unsigned int)clicks);
    if (clicks > 0) {
        put_text(buf, &n, "  @");
        put_uint(buf, &n, (unsigned int)(click_x < 0 ? 0 : click_x));
        buf[n++] = ',';
        put_uint(buf, &n, (unsigned int)(click_y < 0 ? 0 : click_y));
    }
    buf[n] = '\0';
    kaya_canvas_text(c, 12, CH - 12, buf, COL_DIM, 0x01000000, 1);

    kaya_canvas_present(win, c, 0, 0);
}

int main(void) {
    int win = kaya_win_create("KayaOS Pixel Canvas", WIN_W, WIN_H);
    if (win < 0) return 20;

    kaya_canvas_init(&g_canvas, CW, CH, g_pixels);

    int phase = 0;
    int clicks = 0;
    int click_x = CW / 2;
    int click_y = 232;
    uint32_t frame = 0;

    for (;;) {
        kwin_event_t ev;
        while (kaya_win_poll(win, &ev) == 1) {
            if (ev.type == KWIN_EV_KEY) {
                if (ev.ch == 'q' || ev.ch == 'Q') {
                    kaya_win_destroy(win);
                    return 0;
                }
            } else if (ev.type == KWIN_EV_MOUSE) {
                if ((ev.buttons & 1) != 0) {
                    clicks++;
                    click_x = ev.x;
                    click_y = ev.y;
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

        kaya_win_begin(win);
        draw_scene(win, phase, clicks, click_x, click_y, frame);

        /* Canvas'in uzerine cekirdek cizimleri: FreeType baslik + cizgi. */
        kaya_win_text_ft(win, 12, 8, "PIXEL CANVAS", COL_INK, 0x141B2D, 200);
        kaya_win_text_ft(win, 13, 31, "kaya_canvas_* + ui_draw_text",
                         COL_DIM, 0x141B2D, 110);
        kaya_win_line(win, 0, 60, CW - 1, 60, 0x243049);
        kaya_win_end(win);

        phase += 3;
        frame++;
        kaya_sleep_ms(40);
    }
}
