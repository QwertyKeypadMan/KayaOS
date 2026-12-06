#ifndef KERNEL_KZIP_H
#define KERNEL_KZIP_H

/* ============================================================================
 * KayaOS - Bellek-icinden .zip okuma modulu (kzip)
 * ============================================================================
 * PKZIP End-Of-Central-Directory + Central Directory + Local File Header
 * ayristirir. Sikistirma yontemi olarak "stored" (0) ve "deflate" (8)
 * desteklenir (ikisi de gercek dunyadaki zip'lerin buyuk cogunlugu).
 *
 * DESTEKLENMEYEN durumlar (bu durumdaki girdiler atlanir, hata sayisi
 * kzip_open()'in dondugu archive->skipped_count alaninda raporlanir):
 *   - ZIP64 (4GB+ dosyalar / 65535+ girdi) -- comp/uncomp size 0xFFFFFFFF
 *   - Sifreli girdiler (general purpose flag bit 0)
 *   - deflate/stored disindaki sikistirma yontemleri (bzip2, lzma vb.)
 *   - RAMFS_NAME_MAX'i asan yol bilesenleri
 * ============================================================================ */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define KZIP_MAX_ENTRIES   256
#define KZIP_NAME_MAX      128

typedef struct {
    char     name[KZIP_NAME_MAX];   /* zip icindeki tam yol, ornegin "assets/img/logo.png" */
    uint32_t comp_method;           /* 0 = stored, 8 = deflate */
    uint32_t comp_size;
    uint32_t uncomp_size;
    uint32_t crc32;
    uint32_t local_header_offset;
    bool     is_dir;
} kzip_entry_t;

typedef struct {
    const uint8_t *data;   /* zip dosyasinin tamami (bellekte, sahiplik caller'da) */
    size_t         size;
    kzip_entry_t   entries[KZIP_MAX_ENTRIES];
    int            entry_count;
    int            skipped_count;   /* desteklenmeyen/hatali girdi sayisi */
} kzip_archive_t;

/* Bellekteki bir .zip arsivini acar, merkezi dizini (central directory)
 * ayristirip archive->entries[] icine doldurur.
 * Donus: >=0 basariyla ayristirilan girdi sayisi, <0 hata (EOCD bulunamadi vb). */
int kzip_open(const uint8_t *data, size_t size, kzip_archive_t *archive);

/* index'inci girdiyi cozup out_buf'a yazar (deflate ya da stored).
 * out_cap yeterli degilse -2 doner. Basarili olursa *out_len'e yazilan
 * bayt sayisini yazar ve 0 doner. */
int kzip_extract_entry(const kzip_archive_t *archive, int index,
                        uint8_t *out_buf, size_t out_cap, size_t *out_len);

/* Tum arsivi verilen RAMFS dizinine (dest_cwd + dest_path) cikartir;
 * alt klasorleri otomatik olusturur (var olanlari atlar).
 * Donus: basariyla cikartilan dosya sayisi (>=0), hata durumunda <0. */
int kzip_extract_all_to_ramfs(const kzip_archive_t *archive, int dest_cwd, const char *dest_path);

#endif /* KERNEL_KZIP_H */
