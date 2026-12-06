#ifndef ELF_LOADER_H
#define ELF_LOADER_H

#include <stdint.h>

/* RAMFS uzerindeki bir ELF32 Ring3 programini yukler, kendi izole adres
 * alanini olusturur ve Ring3'te calistirir.
 *
 * NOT: Bu fonksiyon BASARILI olursa NORMAL SEKILDE GERI DONMEZ -- Ring3
 * programi calismaya baslar ve "cikis" (SYS_EXIT), henuz gercek bir
 * scheduler olmadigi icin sistemi guvenle durdurur (bkz. syscall_do_exit).
 * Sadece YUKLEME asamasinda bir hata olursa (dosya bulunamadi, gecersiz
 * ELF, bellek yetersiz vb.) negatif bir deger donerek cagirana bildirir. */
int run_elf_from_ramfs(const char *filename);

#endif
