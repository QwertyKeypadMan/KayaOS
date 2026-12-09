#ifndef KERNEL_KCLOCK_H
#define KERNEL_KCLOCK_H
#include <stdint.h>

/* Gercek zamanli milisaniye sayaci (RDTSC + PIT kalibrasyonu).
 * Islemci/FPS hizindan bagimsizdir. Ilk cagrida ~10ms kalibre eder. */
uint32_t kclock_ms(void);

#endif
