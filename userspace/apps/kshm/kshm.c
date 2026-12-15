/* ==============================================================================
 * kshm -- KayaOS M7 dogrulama uygulamasi
 * ------------------------------------------------------------------------------
 * Gosterdikleri:
 *   - Demand paging: brk ve anonim mmap sayfalari ilk erisimde haritalanir
 *   - Guard page: yigin altindaki koruma sayfasina erisim sureci oldurur
 *   - Paylasimli bellek: adlandirilmis shm nesnesi, iki surec arasinda veri
 *   - Gecersiz kullanici erisimi: surec oldurulur (cekirdek panic yok)
 *
 * Kisayol: q = cikis
 * ============================================================================== */
#include "kaya/libkaya.h"

#define WIN_W       540
#define WIN_H       340
#define CONTENT_W   (WIN_W - 2)
#define CONTENT_H   (WIN_H - 30)

#define COL_BG      0x0F172Au
#define COL_PANEL   0x16213Bu
#define COL_INK     0xE5E7EBu
#define COL_DIM     0x94A3B8u
#define COL_ACCENT  0x8B5CF6u
#define COL_GREEN   0x22C55Eu
#define COL_RED     0xEF4444u
#define COL_YELLOW  0xFBBF24u

#define SHM_NAME        "m7-shm"
#define SHM_SIZE        (128u * 1024u)
#define LOCAL_SHM_SIZE  (64u * 1024u)
#define BRK_TEST_BYTES  (256u * 1024u)
#define MMAP_TEST_BYTES (256u * 1024u)

static int g_ok = 1;
static int g_finished = 0;
static char g_reason[80];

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

static int streq(const char *a, const char *b) {
    if (a == 0 || b == 0) return 0;
    while (*a != '\0' && *b != '\0') {
        if (*a != *b) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static void fill_pages(volatile unsigned char *p, unsigned int bytes,
                       unsigned char seed) {
    for (unsigned int off = 0; off < bytes; off += 4096u) p[off] = seed;
    p[bytes - 1] = (unsigned char)(seed ^ 0xA5u);
}

/* --------------------------------------------------------------------------
 * 1) brk heap: buyut ama dokunma -> demand_pages artmamali; dokun -> artmali.
 * -------------------------------------------------------------------------- */
static void test_demand_brk(void) {
    kaya_vm_stats_t s0, s1, s2;
    kaya_vm_stats(&s0);

    int base = kaya_brk(0);
    if (base <= 0) { fail("brk sorgu"); return; }

    int want = base + (int)BRK_TEST_BYTES;
    int got = kaya_brk((uint32_t)want);
    if (got != want) { fail("brk buyutme"); return; }

    kaya_vm_stats(&s1);
    if (s1.demand_pages != s0.demand_pages) {
        fail("brk eager haritalanmis");
        kaya_brk((uint32_t)base);
        return;
    }

    volatile unsigned char *p = (volatile unsigned char *)(uintptr_t)base;
    int zero = 1;
    for (unsigned int off = 0; off < BRK_TEST_BYTES; off += 4096u) {
        if (p[off] != 0) zero = 0;
        p[off] = 0x77;
    }
    if (!zero) fail("brk sayfasi sifir degil");

    kaya_vm_stats(&s2);
    unsigned int expected = BRK_TEST_BYTES / 4096u;
    unsigned int mapped = s2.demand_pages - s1.demand_pages;
    kaya_logf("[M7] brk demand pages=%u faults=%u", mapped,
              s2.demand_faults - s1.demand_faults);
    if (mapped < expected) fail("brk demand pages az");

    if (kaya_brk((uint32_t)base) != base) fail("brk geri kucultme");
    kaya_vm_stats(&s2);
    if (s2.user_pages > s1.user_pages) fail("brk shrink user_pages");
}

/* --------------------------------------------------------------------------
 * 2) Anonim mmap: VMA hemen olusur, sayfalar ilk erisimde sifir haritalanir.
 * -------------------------------------------------------------------------- */
static void test_demand_mmap(void) {
    kaya_vm_stats_t s0, s1, s2, s3;
    kaya_vm_stats(&s0);

    unsigned char *m = (unsigned char *)kaya_mmap(MMAP_TEST_BYTES);
    if (m == 0) { fail("mmap"); return; }

    kaya_vm_stats(&s1);
    if (s1.vma_count != s0.vma_count + 1) fail("mmap VMA kaydi");
    if (s1.demand_pages != s0.demand_pages) fail("mmap eager haritalanmis");

    volatile unsigned char *p = (volatile unsigned char *)m;
    int zero = 1;
    for (unsigned int off = 0; off < MMAP_TEST_BYTES; off += 4096u) {
        if (p[off] != 0) zero = 0;
        p[off] = 0xC7;
    }
    if (p[MMAP_TEST_BYTES - 1] != 0) zero = 0;
    p[MMAP_TEST_BYTES - 1] = 0x3C;
    if (!zero) fail("mmap sayfasi sifir degil");

    kaya_vm_stats(&s2);
    unsigned int expected = MMAP_TEST_BYTES / 4096u;
    unsigned int mapped = s2.demand_pages - s1.demand_pages;
    kaya_logf("[M7] mmap demand pages=%u faults=%u", mapped,
              s2.demand_faults - s1.demand_faults);
    if (mapped < expected) fail("mmap demand pages az");
    if (p[0] != 0xC7 || p[MMAP_TEST_BYTES - 1] != 0x3C) fail("mmap desen");

    if (kaya_munmap(m, MMAP_TEST_BYTES) != 0) fail("munmap");
    kaya_vm_stats(&s3);
    if (s3.vma_count != s0.vma_count) fail("munmap VMA");
    if (s3.user_pages + expected > s2.user_pages) fail("munmap user_pages");
}

/* --------------------------------------------------------------------------
 * 3) Yerel shm: create/map/yaz/oku/unmap/destroy.
 * -------------------------------------------------------------------------- */
static void test_shm_local(void) {
    kaya_vm_stats_t c0, c1, c2;
    kaya_vm_stats(&c0);

    int id = kaya_shm_create("m7-local", LOCAL_SHM_SIZE);
    if (id <= 0) { fail("shm create"); return; }

    unsigned char *p = (unsigned char *)kaya_shm_map(id);
    if (p == 0) { fail("shm map"); kaya_shm_destroy(id); return; }

    if (p[0] != 0 || p[LOCAL_SHM_SIZE - 1] != 0) fail("shm sifir degil");
    fill_pages((volatile unsigned char *)p, LOCAL_SHM_SIZE, 0x5B);

    kaya_vm_stats(&c1);
    if (c1.shm_objects != c0.shm_objects + 1) fail("shm object sayaci");
    if (c1.shm_mappings != c0.shm_mappings + 1) fail("shm mapping sayaci");

    if (kaya_shm_unmap(p, LOCAL_SHM_SIZE) != 0) fail("shm unmap");
    if (kaya_shm_destroy(id) != 0) fail("shm destroy");

    kaya_vm_stats(&c2);
    if (c2.shm_objects != c0.shm_objects) fail("shm destroy sayaci");
    if (c2.shm_mappings != c0.shm_mappings) fail("shm unmap sayaci");
    kaya_logf("[M7] shm local OK id=%d", id);
}

/* --------------------------------------------------------------------------
 * 4) Surecler arasi shm: ebeveyn yazar, cocuk dogrular ve isaret koyar.
 * -------------------------------------------------------------------------- */
static void test_shm_cross(void) {
    int id = kaya_shm_create(SHM_NAME, SHM_SIZE);
    if (id <= 0) { fail("cross shm create"); return; }

    unsigned char *p = (unsigned char *)kaya_shm_map(id);
    if (p == 0) { fail("cross shm map"); kaya_shm_destroy(id); return; }

    for (unsigned int i = 0; i < SHM_SIZE / 4096u && i < 32u; i++) {
        p[i * 4096u] = (unsigned char)(0x30u + i);
    }
    p[SHM_SIZE - 1] = 0x11;

    int pid = kaya_spawn("/kshm.kapp", "child " SHM_NAME);
    if (pid < 0) { fail("cross shm spawn"); }
    if (pid > 0) {
        int code = kaya_wait_blocking(pid);
        kaya_logf("[M7] child shm code=%d marker=0x%x",
                  code, (unsigned)p[SHM_SIZE - 1]);
        if (code != 0) fail("cocuk shm dogrulama");
        if (p[SHM_SIZE - 1] != 0x5A) fail("shm marker yok");
    }

    if (kaya_shm_unmap(p, SHM_SIZE) != 0) fail("cross shm unmap");
    if (kaya_shm_destroy(id) != 0) fail("cross shm destroy");
    if (g_ok) kaya_logf("[M7] shm cross-process OK");
}

/* --------------------------------------------------------------------------
 * 5) Guard page ve gecersiz erisim: cocuk surec -11 ile oldurulmeli.
 * -------------------------------------------------------------------------- */
static void test_guard_and_invalid(void) {
    int pid = kaya_spawn("/kshm.kapp", "guard");
    if (pid < 0) { fail("guard spawn"); return; }
    int code = kaya_wait_blocking(pid);
    kaya_logf("[M7] guard child code=%d", code);
    if (code != -11) fail("guard page oldurmedi");

    pid = kaya_spawn("/kshm.kapp", "bad");
    if (pid < 0) { fail("bad spawn"); return; }
    code = kaya_wait_blocking(pid);
    kaya_logf("[M7] invalid access child code=%d", code);
    if (code != -11) fail("gecersiz erisim oldurmedi");
}

/* --------------------------------------------------------------------------
 * Cocuk modlari (pencere acmaz).
 * -------------------------------------------------------------------------- */
static int child_mode(void) {
    const char *mode = kaya_argv(1);

    if (streq(mode, "guard")) {
        kaya_logf("[M7-CHILD] guard page'e yaziliyor (beklenen: -11)");
        volatile unsigned char *g =
            (volatile unsigned char *)(uintptr_t)KAYA_USER_STACK_GUARD;
        *g = 0xAA;
        kaya_logf("[M7-CHILD] HATA: guard yazmasi oldurmedi");
        return 1;
    }

    if (streq(mode, "bad")) {
        kaya_logf("[M7-CHILD] gecersiz adrese yaziliyor (beklenen: -11)");
        volatile unsigned char *b =
            (volatile unsigned char *)(uintptr_t)0x30000000u;
        *b = 0xBB;
        kaya_logf("[M7-CHILD] HATA: gecersiz erisim oldurmedi");
        return 1;
    }

    if (streq(mode, "child")) {
        const char *name = kaya_argv(2);
        if (name == 0 || name[0] == '\0') return 2;

        int id = kaya_shm_open(name);
        if (id <= 0) {
            kaya_logf("[M7-CHILD] shm open FAIL rc=%d", id);
            return 3;
        }

        unsigned char *p = (unsigned char *)kaya_shm_map(id);
        if (p == 0) {
            kaya_logf("[M7-CHILD] shm map FAIL id=%d", id);
            return 4;
        }

        int ok = (p[SHM_SIZE - 1] == 0x11);
        for (unsigned int i = 0; i < SHM_SIZE / 4096u && i < 32u; i++) {
            if (p[i * 4096u] != (unsigned char)(0x30u + i)) ok = 0;
        }
        p[SHM_SIZE - 1] = 0x5A;

        kaya_logf("[M7-CHILD] shm id=%d addr=0x%x verify=%s",
                  id, (unsigned)(uintptr_t)p, ok ? "ok" : "FAIL");
        kaya_shm_unmap(p, SHM_SIZE);
        return ok ? 0 : 5;
    }

    kaya_logf("[M7-CHILD] bilinmeyen mod");
    return 6;
}

int main(void) {
    if (kaya_argc() > 1) {
        return child_mode();
    }

    int win = kaya_win_create("M7 - demand/guard/shm", WIN_W, WIN_H);
    if (win < 0) {
        kaya_logf("[M7] pencere acilamadi rc=%d", win);
        return 20;
    }

    kaya_logf("[M7] start pid=%d", kaya_getpid());
    kaya_mem_info_t mi;
    kaya_mem_info(&mi);
    kaya_logf("[M7] heap=0x%x brk=0x%x limit=0x%x guard=0x%x",
              (unsigned)mi.heap_start, (unsigned)mi.heap_brk,
              (unsigned)mi.heap_limit, (unsigned)KAYA_USER_STACK_GUARD);

    test_demand_brk();
    test_demand_mmap();
    test_shm_local();
    test_shm_cross();
    test_guard_and_invalid();

    g_finished = 1;
    if (g_ok) {
        kaya_logf("[M7] PASS");
    } else {
        kaya_logf("[M7] FAIL reason=%s", g_reason);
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

        kaya_vm_stats_t vs;
        kaya_vm_stats(&vs);
        char line[110];

        kaya_win_begin(win);
        kaya_win_rect(win, 0, 0, CONTENT_W, CONTENT_H, COL_BG);
        kaya_win_rect(win, 0, 0, CONTENT_W, 2, COL_ACCENT);
        kaya_win_rect(win, 10, 10, CONTENT_W - 20, 52, COL_PANEL);
        kaya_win_text_ft(win, 16, 14, "M7 -- demand paging + guard + shm",
                         COL_INK, COL_BG, 180);
        kaya_win_text_ft(win, 17, 39, "brk/mmap tembel; guard oldurur; shm paylasilir",
                         COL_DIM, COL_BG, 100);
        kaya_win_line(win, 10, 70, CONTENT_W - 11, 70, COL_ACCENT);

        kaya_snprintf(line, sizeof(line), "user pages=%u  demand pages=%u  faults=%u",
                      (unsigned)vs.user_pages, (unsigned)vs.demand_pages,
                      (unsigned)vs.demand_faults);
        kaya_win_text_ft(win, 16, 82, line, COL_INK, COL_BG, 105);

        kaya_snprintf(line, sizeof(line), "VMA=%u  mmap=%u B  shm obj=%u map=%u",
                      (unsigned)vs.vma_count, (unsigned)vs.mmap_bytes,
                      (unsigned)vs.shm_objects, (unsigned)vs.shm_mappings);
        kaya_win_text_ft(win, 16, 106, line, COL_DIM, COL_BG, 105);

        kaya_snprintf(line, sizeof(line), "guard=0x%x  stack=0x%x..0x%x",
                      (unsigned)KAYA_USER_STACK_GUARD,
                      (unsigned)KAYA_USER_STACK_BOTTOM,
                      (unsigned)KAYA_USER_STACK_TOP);
        kaya_win_text_ft(win, 16, 130, line, COL_DIM, COL_BG, 100);

        if (!g_finished) {
            kaya_win_text_ft(win, 16, 162, "testler calisiyor...",
                             COL_YELLOW, COL_BG, 110);
        } else if (g_ok) {
            kaya_win_text_ft(win, 16, 162, "TUM M7 TESTLERI PASS",
                             COL_GREEN, COL_BG, 110);
        } else {
            kaya_snprintf(line, sizeof(line), "FAIL: %s", g_reason);
            kaya_win_text_ft(win, 16, 162, line, COL_RED, COL_BG, 105);
        }

        kaya_win_text_ft(win, 16, 194,
                         "demand: brk ve anonim mmap ilk erisimde sifir sayfa",
                         COL_DIM, COL_BG, 100);
        kaya_win_text_ft(win, 16, 212,
                         "guard: heap limiti ile yigin arasindaki koruma sayfasi",
                         COL_DIM, COL_BG, 100);
        kaya_win_text_ft(win, 16, 230,
                         "shm: adlandirilmis nesne, refcount, PAGE_SHARED PTE",
                         COL_DIM, COL_BG, 100);
        kaya_win_text_ft(win, 16, 248,
                         "kill: guard/gecersiz erisim -> kod -11 (PANIC yok)",
                         COL_DIM, COL_BG, 100);
        kaya_win_text_ft(win, 16, 274, "q = cikis", COL_DIM, COL_BG, 100);
        kaya_win_end(win);

        kaya_sleep_ms(16);
    }
}
