#ifndef ELF_LOADER_H
#define ELF_LOADER_H

#include <stdint.h>

/* RAMFS uzerindeki bir ELF32 Ring3 programini yukler, kendi izole adres
 * alanini olusturur ve sureci READY olarak scheduler kuyruguna ekler.
 *
 * Fonksiyon, surecin calismasini beklemeden doner; bir sonraki timer
 * tick'inde scheduler sureci Ring3'te baslatir. Sadece YUKLEME/OLUSTURMA
 * asamasinda bir hata olursa (dosya bulunamadi, gecersiz ELF, bellek
 * yetersiz vb.) negatif bir deger doner. */
int run_elf_from_ramfs(const char *filename);

#endif
