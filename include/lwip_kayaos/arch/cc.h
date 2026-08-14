#ifndef LWIP_ARCH_CC_H
#define LWIP_ARCH_CC_H

/* KayaOS: bare-metal, freestanding derleyici/platform soyutlamasi.
 * printf/abort/rand gibi libc fonksiyonlarina bagimli olmayan, kendi
 * seri port loglama ve kendi PRNG'imizi kullanan bir surum. */

#include <stdint.h>
#include <stddef.h>

/* ctype.h freestanding garantili degil -- lwip'in kendi private
 * lwip_isdigit() vb. tanimlarini kullanmasini sagla. */
#define LWIP_NO_CTYPE_H 1

extern void kserial_write(const char *s);
extern void kayaos_lwip_panic(const char *msg, const char *file, int line);

/* printf/abort gerektiren varsayilan yerine kendi seri-port tabanli
 * loglama/panik fonksiyonlarimizi kullaniyoruz. */
#define LWIP_PLATFORM_DIAG(x) do { kserial_write("[lwIP] "); } while (0)
#define LWIP_PLATFORM_ASSERT(x) kayaos_lwip_panic((x), __FILE__, __LINE__)

/* stdlib rand() yok -- kendi PRNG'imiz (kayaos_lwip_port.c icinde) */
extern unsigned int kayaos_lwip_rand(void);
#define LWIP_RAND() (kayaos_lwip_rand())

typedef uintptr_t mem_ptr_t;

#endif /* LWIP_ARCH_CC_H */
