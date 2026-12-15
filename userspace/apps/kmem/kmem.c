/* ==============================================================================
 * kmem -- KayaOS M6 dinamik bellek dogrulama uygulamasi
 * ------------------------------------------------------------------------------
 * Gosterdikleri:
 *   - brk tabanli buyuyen heap (1.5 MB'a kadar), free/coalescing
 *   - kaya_heap_trim() ile brk'nin geri kucultulmesi
 *   - realloc ve serbest blok yeniden kullanimi
 *   - anonim mmap/munmap, sifir dolu sayfalar ve adres yeniden kullanimi
 *   - meminfo ile heap/mmap sayfa muhasebesi
 *
 * Kisayol: q = cikis
 * ============================================================================== */
#include "kaya/libkaya.h"

#define WIN_W       520
#define WIN_H       300
#define CONTENT_W   (WIN_W - 2)
#define CONTENT_H   (WIN_H - 30)

#define COL_BG      0x0F172Au
#define COL_PANEL   0x16213Bu
#define COL_INK     0xE5E7EBu
#define COL_DIM     0x94A3B8u
#define COL_ACCENT  0x3B82F6u
#define COL_GREEN   0x22C55Eu
#define COL_RED     0xEF4444u
#define COL_YELLOW  0xFBBF24u

static int g_ok = 1;
static int g_finished = 0;
static char g_reason[64];

static void set_reason(const char *s) {
    int i = 0;
    while (s != 0 && s[i] != '\0' && i < (int)sizeof(g_reason) - 1) {
        g_reason[i] = s[i];
        i++;
    }
    g_reason[i] = '\0';
}

static void fail(const char *why) {
    if (g_ok) {
        g_ok = 0;
        set_reason(why);
    }
}

static void fill_pages(unsigned char *p, unsigned int bytes, unsigned char seed) {
    for (unsigned int i = 0; i < bytes; i += 4096u) p[i] = seed;
    p[bytes - 1] = (unsigned char)(seed ^ 0x5Au);
}

static int check_pages(const unsigned char *p, unsigned int bytes, unsigned char seed) {
    for (unsigned int i = 0; i < bytes; i += 4096u) {
        if (p[i] != seed) return 0;
    }
    return p[bytes - 1] == (unsigned char)(seed ^ 0x5Au);
}

/* 1) Heap buyume + desen + free/coalescing + trim */
static void test_heap_grow(void) {
    enum { NCHUNK = 24, CHUNK = 65536 };
    static void *chunks[NCHUNK];

    size_t t0 = kaya_heap_total();
    int b0 = kaya_heap_blocks();
    kaya_logf("[M6] heap initial total=%u blocks=%d",
              (unsigned)t0, b0);
    if (t0 != 0 || b0 != 0) fail("initial heap not empty");

    int made = 0;
    for (int i = 0; i < NCHUNK; i++) {
        chunks[i] = kaya_malloc(CHUNK);
        if (chunks[i] == 0) { fail("heap grow failed"); break; }
        fill_pages((unsigned char *)chunks[i], CHUNK, (unsigned char)(0x40 + i));
        made++;
    }

    int patterns = 1;
    for (int i = 0; i < made; i++) {
        if (!check_pages((const unsigned char *)chunks[i], CHUNK,
                         (unsigned char)(0x40 + i))) {
            patterns = 0;
            break;
        }
    }

    size_t grown = kaya_heap_total();
    kaya_logf("[M6] heap grow total=%u blocks=%d used=%u chunks=%d",
              (unsigned)grown, kaya_heap_blocks(),
              (unsigned)kaya_heap_used(), made);
    if (grown < (size_t)NCHUNK * CHUNK) fail("heap did not grow enough");
    if (!patterns) fail("heap pattern mismatch");
    else kaya_logf("[M6] heap pattern OK");

    for (int i = 0; i < made; i++) kaya_free(chunks[i]);

    size_t used = kaya_heap_used();
    int blocks = kaya_heap_blocks();
    kaya_logf("[M6] heap free used=%u blocks=%d", (unsigned)used, blocks);
    if (used != 0) fail("heap free left used bytes");
    if (blocks != 1) fail("heap coalescing failed");

    int trimmed = kaya_heap_trim();
    size_t after = kaya_heap_total();
    kaya_logf("[M6] trim returned=%d total=%u", trimmed, (unsigned)after);
    if (trimmed <= 0 || after != 0) fail("heap trim failed");
}

/* 2) realloc: kucuk blok buyutulurken eski veri korunmali */
static void test_realloc(void) {
    unsigned char *p = (unsigned char *)kaya_malloc(32000);
    if (p == 0) { fail("realloc malloc failed"); return; }
    for (int i = 0; i < 32000; i++) p[i] = (unsigned char)((i * 7) & 0xFF);

    unsigned char *q = (unsigned char *)kaya_realloc(p, 96000);
    if (q == 0) { fail("realloc failed"); return; }

    int same = 1;
    for (int i = 0; i < 32000; i++) {
        if (q[i] != (unsigned char)((i * 7) & 0xFF)) { same = 0; break; }
    }
    if (!same) fail("realloc prefix corrupted");
    for (int i = 32000; i < 96000; i++) q[i] = 0xA5;

    kaya_free(q);
    kaya_heap_trim();
    kaya_logf("[M6] realloc OK size=96000");
}

/* 3) Serbest birakilan blok yeniden kullanilmali */
static void test_reuse(void) {
    void *a = kaya_malloc(4096);
    if (a == 0) { fail("reuse malloc failed"); return; }
    kaya_free(a);
    void *b = kaya_malloc(4096);
    kaya_logf("[M6] reuse addr=0x%x reuse=%d", (unsigned)(uintptr_t)b, (b == a));
    if (b != a) fail("freed block not reused");
    kaya_free(b);
    kaya_heap_trim();
}

/* 4) Anonim mmap: sifir sayfalar, desen, munmap, adres yeniden kullanimi */
static void test_mmap(void) {
    unsigned int sz = 256u * 1024u;
    unsigned char *m = (unsigned char *)kaya_mmap(sz);
    if (m == 0) { fail("mmap failed"); return; }

    int zero = 1;
    for (unsigned int i = 0; i < sz; i += 4096u) {
        if (m[i] != 0) { zero = 0; break; }
    }
    if (m[sz - 1] != 0) zero = 0;
    kaya_logf("[M6] mmap addr=0x%x size=%u zero=%s",
              (unsigned)(uintptr_t)m, sz, zero ? "ok" : "FAIL");
    if (!zero) fail("mmap pages not zeroed");

    fill_pages(m, sz, 0xC3);
    if (!check_pages(m, sz, 0xC3)) fail("mmap pattern mismatch");
    else kaya_logf("[M6] mmap pattern OK");

    kaya_mem_info_t mi;
    kaya_mem_info(&mi);
    kaya_logf("[M6] mmap info bytes=%u user_pages=%u",
              (unsigned)mi.mmap_bytes, (unsigned)mi.user_pages);
    if (mi.mmap_bytes < sz) fail("mmap accounting wrong");

    int rc = kaya_munmap(m, sz);
    kaya_logf("[M6] mmap unmap rc=%d", rc);
    if (rc != 0) fail("munmap failed");

    kaya_mem_info(&mi);
    if (mi.mmap_bytes != 0) fail("munmap accounting wrong");

    unsigned char *m2 = (unsigned char *)kaya_mmap(sz);
    kaya_logf("[M6] mmap reuse addr=0x%x same=%d",
              (unsigned)(uintptr_t)m2, (m2 == m));
    if (m2 != m) fail("mmap address not reused");
    if (m2 != 0) kaya_munmap(m2, sz);
}

int main(void) {
    int win = kaya_win_create("M6 Memory", WIN_W, WIN_H);
    if (win < 0) {
        kaya_logf("[M6] pencere acilamadi rc=%d", win);
        return 20;
    }

    kaya_logf("[M6] start pid=%d", kaya_getpid());

    kaya_mem_info_t mi;
    kaya_mem_info(&mi);
    kaya_logf("[M6] meminfo heap=0x%x brk=0x%x limit=0x%x mmap_top=0x%x",
              (unsigned)mi.heap_start, (unsigned)mi.heap_brk,
              (unsigned)mi.heap_limit, (unsigned)mi.mmap_top);
    kaya_logf("[M6] brk query=%d", kaya_brk(0));

    test_heap_grow();
    test_realloc();
    test_reuse();
    test_mmap();

    g_finished = 1;
    if (g_ok) {
        kaya_logf("[M6] PASS");
    } else {
        kaya_logf("[M6] FAIL reason=%s", g_reason);
    }

    for (;;) {
        kwin_event_t ev;
        while (kaya_win_poll(win, &ev) == 1) {
            if (ev.type == KWIN_EV_KEY && ev.pressed) {
                if (ev.ch == 'q' || ev.ch == 'Q') {
                    kaya_win_destroy(win);
                    return 0;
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

        kaya_mem_info(&mi);
        char line[96];
        kaya_win_begin(win);
        kaya_win_rect(win, 0, 0, CONTENT_W, CONTENT_H, COL_BG);
        kaya_win_rect(win, 0, 0, CONTENT_W, 2, COL_ACCENT);
        kaya_win_rect(win, 10, 10, CONTENT_W - 20, 52, COL_PANEL);
        kaya_win_text_ft(win, 16, 14, "M6 -- mmap/brk + dinamik heap",
                         COL_INK, COL_BG, 180);
        kaya_win_text_ft(win, 17, 39, "brk buyurur, trim geri verir; mmap asagi dogru",
                         COL_DIM, COL_BG, 100);
        kaya_win_line(win, 10, 70, CONTENT_W - 11, 70, COL_ACCENT);

        kaya_snprintf(line, sizeof(line), "heap %u/%u B  blocks=%d  used=%u B",
                      (unsigned)kaya_heap_used(), (unsigned)kaya_heap_total(),
                      kaya_heap_blocks(), (unsigned)kaya_heap_used());
        kaya_win_text_ft(win, 16, 82, line, COL_INK, COL_BG, 105);

        kaya_snprintf(line, sizeof(line), "brk=0x%x  limit=0x%x",
                      (unsigned)mi.heap_brk, (unsigned)mi.heap_limit);
        kaya_win_text_ft(win, 16, 106, line, COL_DIM, COL_BG, 105);

        kaya_snprintf(line, sizeof(line), "mmap bytes=%u  user pages=%u",
                      (unsigned)mi.mmap_bytes, (unsigned)mi.user_pages);
        kaya_win_text_ft(win, 16, 130, line, COL_DIM, COL_BG, 105);

        if (!g_finished) {
            kaya_win_text_ft(win, 16, 162, "testler calisiyor...", COL_YELLOW, COL_BG, 110);
        } else if (g_ok) {
            kaya_win_text_ft(win, 16, 162, "TUM TESTLER PASS", COL_GREEN, COL_BG, 110);
        } else {
            kaya_snprintf(line, sizeof(line), "FAIL: %s", g_reason);
            kaya_win_text_ft(win, 16, 162, line, COL_RED, COL_BG, 105);
        }

        kaya_win_text_ft(win, 16, 194,
                         "heap: grow + coalesce + trim, realloc, reuse",
                         COL_DIM, COL_BG, 100);
        kaya_win_text_ft(win, 16, 212,
                         "mmap: anonim, sifir sayfa, munmap, adres reuse",
                         COL_DIM, COL_BG, 100);
        kaya_win_text_ft(win, 16, 238, "q = cikis", COL_DIM, COL_BG, 100);
        kaya_win_end(win);

        kaya_sleep_ms(16);
    }
}
