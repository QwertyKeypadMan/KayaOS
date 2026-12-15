#ifndef KERNEL_KAPP_H
#define KERNEL_KAPP_H

#include <stdint.h>

/* ==============================================================================
 * KayaOS Uygulama Paketi (.kapp) -- Surum 1
 * ------------------------------------------------------------------------------
 * .kapp, ELF'e bagimli olmayan basit ve duz (flat) bir yuklenebilir dosya
 * bicimidir. Dosya yapisi:
 *
 *   [ kapp_header_t ]            (56 bayt)
 *   [ kapp_segment_t * N ]       (her biri 20 bayt)
 *   [ segment verileri ... ]      (offset'ler dosya basindan itibaren)
 *
 * Tum alanlar little-endian'dir. Segment'ler PT_LOAD benzeri: sanal adres,
 * dosya offset'i, dosyadaki boyut, bellekteki boyut (BSS dahil) ve bayraklar.
 * ============================================================================== */

#define KAPP_MAGIC          0x5050414Bu   /* "KAPP" (little-endian) */
#define KAPP_VERSION        1u
#define KAPP_ABI            1u
#define KAPP_MAX_SEGMENTS   8u

/* Segment bayraklari (ELF p_flags ile ayni anlamda tutuluyor) */
#define KAPP_SEG_X          0x1u
#define KAPP_SEG_W          0x2u
#define KAPP_SEG_R          0x4u

typedef struct __attribute__((packed)) {
    uint32_t magic;           /* KAPP_MAGIC */
    uint16_t version;         /* KAPP_VERSION */
    uint16_t abi;             /* KAPP_ABI */
    uint32_t entry;           /* Sanal giris noktasi */
    uint32_t segment_count;   /* 1..KAPP_MAX_SEGMENTS */
    uint32_t flags;           /* Rezerve (0) */
    char     name[32];        /* NUL ile sonlandirilmis uygulama adi */
    uint32_t reserved;        /* Rezerve (0) */
} kapp_header_t;

typedef struct __attribute__((packed)) {
    uint32_t vaddr;           /* Sanal adres */
    uint32_t offset;          /* Dosya basindan segment verisi offset'i */
    uint32_t filesz;          /* Dosyadaki bayt sayisi */
    uint32_t memsz;           /* Bellekteki bayt sayisi (>= filesz, BSS dahil) */
    uint32_t flags;           /* KAPP_SEG_* */
} kapp_segment_t;

/* Bir .kapp dosyasini RAMFS'ten yukleyip READY bir Ring3 sureci olusturur.
 * Basarili olursa 0, hata durumunda negatif deger dondurur. Fonksiyon
 * surecin calismasini beklemez; scheduler bir sonraki tick'te baslatir. */
int run_kapp_from_ramfs(const char *filename);

/* M5: ayni islev, ancak baslatma argumanlarini da surece tasir.
 * args NULL/"" olabilir; surecin komut satiri "<filename> <args>" olur.
 * Basarili olursa yeni surecin PID'sini (>=1), hata durumunda negatif
 * deger dondurur. */
int run_kapp_from_ramfs_args(const char *filename, const char *args);

#endif /* KERNEL_KAPP_H */
