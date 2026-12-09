#include "kernel/kclock.h"
#include "kernel/io.h"
#include <stdint.h>
#include <stdbool.h>

static uint64_t s_tsc_start = 0;
static uint64_t s_tsc_per_ms = 0;
static bool     s_calibrated = false;

static inline uint64_t kclock_rdtsc(void) {
    uint32_t lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

/* PIT Kanal 2 ile tam 10ms bekler (kesme kullanmaz). */
static void kclock_pit_wait_10ms(void) {
    uint16_t count = 11931; /* 1193180 Hz / 100 */
    uint8_t port61 = inb(0x61);
    outb(0x61, (port61 & 0xFD) | 0x01);
    outb(0x43, 0xB0);
    outb(0x42, (uint8_t)(count & 0xFF));
    outb(0x42, (uint8_t)((count >> 8) & 0xFF));
    while ((inb(0x61) & 0x20) == 0) {
        __asm__ __volatile__("pause");
    }
    outb(0x61, port61);
}

static void kclock_calibrate(void) {
    /* Uc olcumun en kucugunu al: QEMU'da arada gelen takilmalar sonucu bozmasin. */
    uint64_t best = 0;
    for (int i = 0; i < 3; i++) {
        uint64_t a = kclock_rdtsc();
        kclock_pit_wait_10ms();
        uint64_t b = kclock_rdtsc();
        uint64_t d = b - a;
        if (best == 0 || d < best) best = d;
    }
    s_tsc_per_ms = best / 10;
    if (s_tsc_per_ms == 0) s_tsc_per_ms = 1;
    s_tsc_start = kclock_rdtsc();
    s_calibrated = true;
}

uint32_t kclock_ms(void) {
    if (!s_calibrated) kclock_calibrate();
    return (uint32_t)((kclock_rdtsc() - s_tsc_start) / s_tsc_per_ms);
}
