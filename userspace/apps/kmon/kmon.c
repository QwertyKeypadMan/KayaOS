/* ==============================================================================
 * kmon -- KayaOS Ring3 Sistem Izleyicisi
 * ------------------------------------------------------------------------------
 * Ilk gercek libkaya uygulamasi. Cekirdekten sistem istatistiklerini ve surec
 * listesini alir; ekrana bir rapor cizer ve ayni raporu /kmon.txt dosyasina
 * yazar. Boylece console + system + process + RAMFS syscall zincirinin tamami
 * Ring3'ten dogrulanmis olur.
 * ============================================================================== */
#include "kaya/libkaya.h"
#include <stdarg.h>

#define MAX_PROCS 32
#define REPORT_CAP 4096

static process_info_t g_procs[MAX_PROCS];
static char g_report[REPORT_CAP];
static int  g_report_len = 0;

static const char *state_name(uint32_t state) {
    switch (state) {
        case PROC_STATE_UNUSED:    return "UNUSED";
        case PROC_STATE_RUNNING:   return "RUNNING";
        case PROC_STATE_READY:     return "READY";
        case PROC_STATE_SLEEPING:  return "SLEEPING";
        case PROC_STATE_WAITING:   return "WAITING";
        case PROC_STATE_SUSPENDED: return "SUSPENDED";
        case PROC_STATE_ZOMBIE:    return "ZOMBIE";
        default:                   return "?";
    }
}

static void rputs(const char *s) {
    size_t n = kaya_strlen(s);
    if (g_report_len + (int)n < REPORT_CAP - 1) {
        kaya_memcpy(g_report + g_report_len, s, n);
        g_report_len += (int)n;
        g_report[g_report_len] = '\0';
    }
}

static void rprintf(const char *fmt, ...) {
    char tmp[256];
    va_list ap;
    va_start(ap, fmt);
    int n = kaya_vsnprintf(tmp, (int)sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    if (n > (int)sizeof(tmp) - 1) n = (int)sizeof(tmp) - 1;
    if (g_report_len + n < REPORT_CAP - 1) {
        kaya_memcpy(g_report + g_report_len, tmp, (size_t)n);
        g_report_len += n;
        g_report[g_report_len] = '\0';
    }
}

int main(void) {
    system_stats_t stats;
    if (kaya_get_stats(&stats) < 0) return 10;

    int count = kaya_get_process_list(g_procs, MAX_PROCS);
    if (count < 0) return 11;

    rputs("=== KayaOS Monitor (Ring3 / libkaya) ===\n");
    rprintf("Uptime_ms   : %u\n", (unsigned)(uint32_t)stats.total_system_ticks);
    rprintf("RAM_used_KB : %u\n", (unsigned)(stats.used_ram_bytes / 1024u));
    rprintf("RAM_total_KB: %u\n", (unsigned)(stats.total_ram_bytes / 1024u));
    rprintf("Processes   : %u\n", (unsigned)stats.total_processes);
    rputs("\n");
    rputs("PID  NAME                 STATE      RAM_KB  UPTIME_MS\n");

    for (int i = 0; i < count; i++) {
        rprintf("%u  %s", (unsigned)g_procs[i].pid, g_procs[i].name);
        rputs("  ");
        rputs(state_name((uint32_t)g_procs[i].state));
        rprintf("  %u", (unsigned)(g_procs[i].ram_usage_bytes / 1024u));
        rprintf("  %u\n", (unsigned)(uint32_t)g_procs[i].uptime_ticks);
    }

    rputs("\nRapor /kmon.txt dosyasina yazildi.\n");

    /* Ayni raporu RAMFS'e yaz. */
    int fd = kaya_open("/kmon.txt", KAYA_O_CREAT | KAYA_O_TRUNC | KAYA_O_WRONLY);
    if (fd < 0) return 12;

    int written = kaya_write(fd, g_report, g_report_len);
    kaya_close(fd);
    if (written != g_report_len) return 13;

    /* Yazilan dosyayi Ring3'ten geri okuyup bayt bayt dogrula. */
    fd = kaya_open("/kmon.txt", KAYA_O_RDONLY);
    if (fd < 0) return 14;

    char verify[REPORT_CAP];
    int got = kaya_read(fd, verify, REPORT_CAP - 1);
    kaya_close(fd);
    if (got != g_report_len) return 15;
    for (int i = 0; i < got; i++) {
        if (verify[i] != g_report[i]) return 16;
    }

    /* Raporu terminal gecmisine satir satir yaz (kalici, kaydirmali). */
    int start = 0;
    for (int i = 0; i <= g_report_len; i++) {
        if (i == g_report_len || g_report[i] == '\n') {
            g_report[i] = '\0';
            kaya_print_line(g_report + start);
            start = i + 1;
        }
    }
    kaya_print_line("Rapor /kmon.txt dosyasina yazildi ve geri okunarak dogrulandi.");

    return 0;
}
