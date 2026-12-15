#ifndef KERNEL_SHM_H
#define KERNEL_SHM_H

#include <stdint.h>
#include "kernel/process.h"

/* M7: adlandirilmis paylasimli bellek nesneleri.
 *
 * Nesne basina en fazla 512 sayfa (2 MB), sistemde en fazla 16 nesne.
 * Frame'ler nesne olusturulurken ayrilir ve sifirlanir; surecler bu
 * frame'leri kendi adres alanlarina PAGE_SHARED isaretli PTE ile
 * haritalar. Adres alani yok edilirken paylasimli frame'ler serbest
 * birakilmaz; sahiplik shm nesnesindedir.
 */

#define SHM_MAX_OBJECTS   16
#define SHM_MAX_PAGES     512
#define SHM_NAME_MAX      31

/* Basarili: nesne id'si (>0). Hata: negatif. */
int shm_create(const char *name, uint32_t size);
int shm_open(const char *name);

/* id ile belirtilen nesneyi cagiran surecin adres alanina haritalar.
 * Basarili: kullanici sanal adresi (>0), hata: negatif. */
int shm_map(process_t *p, uint32_t id);
/* addr/size tam VMA eslesmesiyle kaldirir. */
int shm_unmap(process_t *p, uint32_t addr, uint32_t size);
/* Yalnizca refcount == 0 iken frame'leri serbest birakir. */
int shm_destroy(uint32_t id);

/* Surec olurken (reap) cagrilir: bu surecin tum shm referanslarini
 * birakir. Frame'ler nesnede kalir; destroy acikca cagrilmalidir. */
void shm_release_process(process_t *p);

uint32_t shm_object_count(void);
uint32_t shm_mapping_count(void);

#endif
