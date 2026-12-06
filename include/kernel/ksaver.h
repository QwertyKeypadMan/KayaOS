#ifndef KERNEL_KSAVER_H
#define KERNEL_KSAVER_H

#include <stdbool.h>

/* KayaOS Matrix yagmuru ekran koruyucu.
 * KSAVER_IDLE_SECONDS saniye boyunca fare/klavye hareketi olmazsa devreye girer. */
#define KSAVER_IDLE_SECONDS 60

/* Fare paketi / tus geldiginde cagrilir (ucuz: sadece bayrak koyar). */
void ksaver_poke(void);

/* Ekran koruyucu su an aktif mi? */
bool ksaver_active(void);

/* Ana donguden her karede cagrilir. Aktifken ekrani cizer ve true doner
 * (caller o kare icin gui_update/gui_draw'i atlamali). Uyanma aninda
 * tiklamalar sifirlanir ki uyandiran tik arkadaki pencereye gecmesin. */
bool ksaver_frame(bool *left_click, bool *right_click);

#endif
