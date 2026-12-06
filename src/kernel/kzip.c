/* ============================================================================
 * KayaOS - kzip.c: Bellek-icinden .zip okuma/cikartma
 * ============================================================================
 * Bagimliliklar: zlib (raw deflate icin inflateInit2 negatif windowBits),
 * ramfs (cikartma hedefinde dosya/klasor olusturma), k_str ve k_memcpy ailesi.
 * ============================================================================ */

#include "kernel/kzip.h"
#include "kernel/ramfs.h"
#include "kernel/kstring.h"
#include "zlib.h"

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

extern void *kmalloc(size_t size);
extern void kfree(void *ptr);
extern void kserial_write(const char *s);
extern void kserial_write_dec(uint32_t value);
extern size_t k_strlcat(char *dest, const char *src, size_t size);

/* ---- ZIP imzalari ---- */
#define KZIP_SIG_EOCD          0x06054b50u
#define KZIP_SIG_CENTRAL       0x02014b50u
#define KZIP_SIG_LOCAL         0x04034b50u

#define KZIP_EOCD_MIN_SIZE     22
#define KZIP_EOCD_MAX_COMMENT  65535

/* ---- Kucuk-endian bayt okuma yardimcilari (hizalama guvenli) ---- */
static uint16_t rd_u16le(const uint8_t *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t rd_u32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* EOCD kaydini sondan geriye dogru arar (zip yorumu -comment- son alanda
 * degisken uzunlukta olabilir, o yuzden ileri dogru degil geriye dogru
 * taraniyor). */
static int64_t find_eocd(const uint8_t *data, size_t size) {
    if (size < KZIP_EOCD_MIN_SIZE) return -1;

    size_t max_back = KZIP_EOCD_MAX_COMMENT + KZIP_EOCD_MIN_SIZE;
    size_t scan_start = (size > max_back) ? (size - max_back) : 0;

    for (int64_t i = (int64_t)size - KZIP_EOCD_MIN_SIZE; i >= (int64_t)scan_start; i--) {
        if (rd_u32le(&data[i]) == KZIP_SIG_EOCD) {
            return i;
        }
    }
    return -1;
}

int kzip_open(const uint8_t *data, size_t size, kzip_archive_t *archive) {
    if (!data || !archive || size < KZIP_EOCD_MIN_SIZE) return -1;

    k_memset(archive, 0, sizeof(*archive));
    archive->data = data;
    archive->size = size;

    int64_t eocd_off = find_eocd(data, size);
    if (eocd_off < 0) {
        kserial_write("[KZIP] EOCD bulunamadi -- gecerli bir .zip degil.\n");
        return -2;
    }

    uint16_t total_entries = rd_u16le(&data[eocd_off + 10]);
    uint32_t central_dir_off = rd_u32le(&data[eocd_off + 16]);

    if (central_dir_off >= size) {
        kserial_write("[KZIP] Merkezi dizin ofseti gecersiz.\n");
        return -3;
    }

    size_t pos = central_dir_off;
    int parsed = 0;

    for (int i = 0; i < total_entries && pos + 46 <= size; i++) {
        if (rd_u32le(&data[pos]) != KZIP_SIG_CENTRAL) {
            /* Beklenmeyen bir bayt dizisi -- dizin bozuk, dur. */
            break;
        }

        uint16_t gp_flag       = rd_u16le(&data[pos + 8]);
        uint16_t comp_method   = rd_u16le(&data[pos + 10]);
        uint32_t crc32_val     = rd_u32le(&data[pos + 16]);
        uint32_t comp_size     = rd_u32le(&data[pos + 20]);
        uint32_t uncomp_size   = rd_u32le(&data[pos + 24]);
        uint16_t name_len      = rd_u16le(&data[pos + 28]);
        uint16_t extra_len     = rd_u16le(&data[pos + 30]);
        uint16_t comment_len   = rd_u16le(&data[pos + 32]);
        uint32_t local_off     = rd_u32le(&data[pos + 42]);

        const uint8_t *name_ptr = &data[pos + 46];
        size_t next_pos = pos + 46 + name_len + extra_len + comment_len;

        bool skip = false;

        /* ZIP64 (boyut alanlari 0xFFFFFFFF ile isaretlenmis) desteklenmiyor */
        if (comp_size == 0xFFFFFFFFu || uncomp_size == 0xFFFFFFFFu) skip = true;

        /* Sifreli girdi (genel amac bayraginda bit 0) desteklenmiyor */
        if (gp_flag & 0x1) skip = true;

        /* Sadece stored (0) ve deflate (8) destekleniyor */
        if (comp_method != 0 && comp_method != 8) skip = true;

        if (name_len == 0 || name_len >= KZIP_NAME_MAX) skip = true;

        if (!skip && parsed < KZIP_MAX_ENTRIES) {
            kzip_entry_t *e = &archive->entries[parsed];
            k_memcpy(e->name, name_ptr, name_len);
            e->name[name_len] = '\0';
            e->comp_method = comp_method;
            e->comp_size = comp_size;
            e->uncomp_size = uncomp_size;
            e->crc32 = crc32_val;
            e->local_header_offset = local_off;
            e->is_dir = (name_len > 0 && name_ptr[name_len - 1] == '/');
            parsed++;
        } else {
            archive->skipped_count++;
        }

        pos = next_pos;
    }

    archive->entry_count = parsed;

    if (parsed == 0 && archive->skipped_count == 0) {
        kserial_write("[KZIP] Arsivde okunabilir girdi bulunamadi.\n");
        return -4;
    }

    return parsed;
}

int kzip_extract_entry(const kzip_archive_t *archive, int index,
                        uint8_t *out_buf, size_t out_cap, size_t *out_len) {
    if (!archive || index < 0 || index >= archive->entry_count || !out_buf) return -1;

    const kzip_entry_t *e = &archive->entries[index];
    if (e->is_dir) {
        if (out_len) *out_len = 0;
        return 0;
    }

    if (e->uncomp_size > out_cap) return -2;

    size_t lh = e->local_header_offset;
    if (lh + 30 > archive->size) return -3;
    if (rd_u32le(&archive->data[lh]) != KZIP_SIG_LOCAL) return -4;

    uint16_t lh_name_len  = rd_u16le(&archive->data[lh + 26]);
    uint16_t lh_extra_len = rd_u16le(&archive->data[lh + 28]);

    size_t data_off = lh + 30 + lh_name_len + lh_extra_len;
    if (data_off + e->comp_size > archive->size) return -5;

    const uint8_t *comp_data = &archive->data[data_off];

    if (e->comp_method == 0) {
        /* Stored: sikistirma yok, direkt kopya */
        k_memcpy(out_buf, comp_data, e->uncomp_size);
        if (out_len) *out_len = e->uncomp_size;
        return 0;
    }

    /* Deflate (method 8): ZIP girdileri "raw deflate" kullanir, zlib/gzip
     * baslik/trailer'i YOK -- bu yuzden windowBits negatif verilir. */
    z_stream strm;
    k_memset(&strm, 0, sizeof(strm));
    strm.next_in = (Bytef *)comp_data;
    strm.avail_in = (uInt)e->comp_size;
    strm.next_out = (Bytef *)out_buf;
    strm.avail_out = (uInt)out_cap;

    if (inflateInit2(&strm, -15) != Z_OK) return -6;

    int ret = inflate(&strm, Z_FINISH);
    size_t produced = strm.total_out;
    inflateEnd(&strm);

    if (ret != Z_STREAM_END) return -7;

    if (out_len) *out_len = produced;
    return 0;
}

/* entry->name icindeki '/' ayraclarina gore ara dizinleri (varsa) olusturur.
 * Son bilesen (dosya adi) haric her seviyede ramfs_mkdir cagirir. */
static void kzip_ensure_parent_dirs(int dest_cwd, const char *dest_path, const char *entry_name) {
    char full[384];
    k_strlcpy(full, dest_path, sizeof(full));
    k_strlcat(full, "/", sizeof(full));

    size_t base_len = k_strlen(full);
    size_t name_len = k_strlen(entry_name);

    for (size_t i = 0; i < name_len; i++) {
        if (entry_name[i] == '/') {
            size_t copy_len = i;
            if (base_len + copy_len >= sizeof(full)) return; /* yol cok uzun, vazgec */
            k_memcpy(full + base_len, entry_name, copy_len);
            full[base_len + copy_len] = '\0';
            ramfs_mkdir(dest_cwd, full); /* zaten varsa RAMFS_ERR_EXISTS doner, sorun degil */
        }
    }
}

int kzip_extract_all_to_ramfs(const kzip_archive_t *archive, int dest_cwd, const char *dest_path) {
    if (!archive || !dest_path) return -1;

    ramfs_mkdir(dest_cwd, dest_path); /* hedef kok klasoru (varsa hata sessizce gecilir) */

    int extracted = 0;

    for (int i = 0; i < archive->entry_count; i++) {
        const kzip_entry_t *e = &archive->entries[i];

        char full_path[384];
        k_strlcpy(full_path, dest_path, sizeof(full_path));
        k_strlcat(full_path, "/", sizeof(full_path));
        k_strlcat(full_path, e->name, sizeof(full_path));

        if (e->is_dir) {
            kzip_ensure_parent_dirs(dest_cwd, dest_path, e->name);
            ramfs_mkdir(dest_cwd, full_path);
            continue;
        }

        kzip_ensure_parent_dirs(dest_cwd, dest_path, e->name);

        if (e->uncomp_size > RAMFS_FILE_CAPACITY) {
            kserial_write("[KZIP] Atlaniyor (RAMFS_FILE_CAPACITY asildi): ");
            kserial_write(e->name);
            kserial_write("\n");
            continue;
        }

        uint8_t *buf = (uint8_t *)kmalloc(e->uncomp_size > 0 ? e->uncomp_size : 1);
        if (!buf) {
            kserial_write("[KZIP] kmalloc basarisiz, cikartma durduruldu.\n");
            break;
        }

        size_t out_len = 0;
        int ret = kzip_extract_entry(archive, i, buf, e->uncomp_size, &out_len);
        if (ret == 0) {
            int wret = ramfs_write_binary(dest_cwd, full_path, buf, out_len, false);
            if (wret >= 0) {
                extracted++;
            } else {
                kserial_write("[KZIP] RAMFS yazma hatasi: ");
                kserial_write(e->name);
                kserial_write("\n");
            }
        } else {
            kserial_write("[KZIP] Cozme hatasi: ");
            kserial_write(e->name);
            kserial_write("\n");
        }

        kfree(buf);
    }

    return extracted;
}
