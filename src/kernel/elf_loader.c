#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "kernel/ramfs.h"
#include "kernel/paging.h"
#include "kernel/process.h"
#include "kernel/elf_loader.h"

/* --- ELF32 Yapıları --- */
#define ELF_MAGIC 0x464C457F // "\x7FELF"

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint32_t e_entry;     // Program Başlangıç Adresi
    uint32_t e_phoff;     // Program Header Tablosu Offset
    uint32_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;     // Program Header Sayısı
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} __attribute__((packed)) elf32_header_t;

typedef struct {
    uint32_t p_type;   // 1 = PT_LOAD
    uint32_t p_offset; // Dosyadaki konumu
    uint32_t p_vaddr;  // Yükleneceği Sanal Adres
    uint32_t p_paddr;
    uint32_t p_filesz; // Dosyadaki boyutu
    uint32_t p_memsz;  // Bellekteki boyutu (BSS dahil)
    uint32_t p_flags;
    uint32_t p_align;
} __attribute__((packed)) elf32_ph_t;

#define PT_LOAD 1

/* Kullanici yigini: USER_SPACE_TOP'un (0xF0000000) altinda, guvenli,
 * sabit bir konum. 16KB (4 sayfa) -- basit bir Ring3 test programi icin
 * fazlasiyla yeterli. */
#define USER_STACK_TOP    USER_STACK_TOP_ADDR
/* M5: kapp_loader ile ayni taban -- 256 KB kullanici yigini. */
#define USER_STACK_PAGES  (USER_STACK_SIZE / PAGE_SIZE_LOCAL)
#define PAGE_SIZE_LOCAL   4096u

extern void kserial_write(const char *s);

static void kserial_write_hex(uint32_t v) {
    static const char digits[] = "0123456789ABCDEF";
    char buf[11] = "0x00000000";
    for (int i = 0; i < 8; i++) {
        buf[9 - i] = digits[v & 0xF];
        v >>= 4;
    }
    kserial_write(buf);
}

int run_elf_from_ramfs(const char *filename) {
    int node_id = ramfs_resolve(0, filename);
    if (node_id < 0) {
        kserial_write("[ELF] Dosya bulunamadi: ");
        kserial_write(filename);
        kserial_write("\n");
        return -1;
    }

    const ramfs_node_t *node = ramfs_get(node_id);
    if (!node || node->type != RAMFS_NODE_FILE) {
        kserial_write("[ELF] Gecersiz dosya (dizin mi?).\n");
        return -1;
    }

    const uint8_t *file_data = (const uint8_t *)node->data;
    const elf32_header_t *header = (const elf32_header_t *)file_data;

    if (node->size < sizeof(elf32_header_t) || *(const uint32_t *)header->e_ident != ELF_MAGIC) {
        kserial_write("[ELF] Gecersiz ELF imzasi.\n");
        return -1;
    }

    if (header->e_phoff + (uint32_t)header->e_phnum * sizeof(elf32_ph_t) > node->size) {
        kserial_write("[ELF] Program header tablosu dosya sinirlarini asiyor.\n");
        return -1;
    }

    /* 1) Bu process icin izole bir adres alani (sayfa dizini) olustur. */
    uint32_t dir_phys = paging_create_address_space();
    if (dir_phys == 0) {
        kserial_write("[ELF] Adres alani olusturulamadi (bellek yetersiz).\n");
        return -1;
    }

    const elf32_ph_t *ph = (const elf32_ph_t *)(file_data + header->e_phoff);
    uint32_t image_end = 0;

    /* 2) TUM PT_LOAD segmentleri icin gereken sayfalari haritala (henuz
     * veri kopyalanmiyor -- once TUM sayfalarin basariyla ayrilabildigini
     * dogruluyoruz, boylece yari yolda kalip tutarsiz bir durum
     * birakmiyoruz). paging_map_user_page() adresin kullanici alaninda
     * (USER_SPACE_BASE..USER_SPACE_TOP) olup olmadigini zaten kendi
     * icinde dogruluyor -- adres alan disindaysa burada basitce false
     * donup asagida temizlik yapip hata ile cikacagiz. */
    for (int i = 0; i < header->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) continue;

        uint32_t seg_start = ph[i].p_vaddr & ~(PAGE_SIZE_LOCAL - 1u);
        uint32_t seg_end   = (ph[i].p_vaddr + ph[i].p_memsz + PAGE_SIZE_LOCAL - 1u) & ~(PAGE_SIZE_LOCAL - 1u);
        if (seg_end > image_end) image_end = seg_end;

        for (uint32_t page = seg_start; page < seg_end; page += PAGE_SIZE_LOCAL) {
            /* NOT: butun sayfalar simdilik yazilabilir haritalaniyor --
             * kopyalama asamasinda (adim 3) buna ihtiyacimiz var. Salt-okunur
             * .text/.rodata korumasi ileride ayri bir gelistirme olarak
             * eklenebilir. */
            if (!paging_map_user_page(dir_phys, page, true)) {
                kserial_write("[ELF] Sayfa haritalama basarisiz (adres kullanici alani disinda olabilir): ");
                kserial_write_hex(page);
                kserial_write("\n");
                paging_destroy_address_space(dir_phys);
                return -1;
            }
        }
    }

    /* 3) Kullanici yigini icin sayfalari haritala. */
    uint32_t stack_bottom = USER_STACK_TOP - (USER_STACK_PAGES * PAGE_SIZE_LOCAL);
    for (uint32_t page = stack_bottom; page < USER_STACK_TOP; page += PAGE_SIZE_LOCAL) {
        if (!paging_map_user_page(dir_phys, page, true)) {
            kserial_write("[ELF] Yigin haritalama basarisiz.\n");
            paging_destroy_address_space(dir_phys);
            return -1;
        }
    }

    /* M6: ELF imajinin bittigi yerden baslayan dinamik heap. */
    uint32_t heap_start = (image_end + PAGE_SIZE_LOCAL - 1u) & ~(PAGE_SIZE_LOCAL - 1u);
    uint32_t heap_limit = USER_STACK_GUARD_ADDR; /* guard page'in basi */
    if (image_end == 0 || heap_start >= heap_limit) {
        kserial_write("[ELF] Heap icin adres alani kalmadi.\n");
        paging_destroy_address_space(dir_phys);
        return -1;
    }

    /* 4) CR3'u GECICI olarak yeni adres alanina cevirip segment verisini
     * kopyala. Kernel'in kendi kodu/verisi (0..160MB identity-map) HER
     * adres alaninda ortak oldugu icin (paging_create_address_space bunu
     * kopyaladigi icin), bu kod parcasinin calismaya devam etmesi
     * guvenlidir -- create_user_process()'daki ile ayni teknik. */
    uint32_t old_cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(old_cr3));
    __asm__ __volatile__("mov %0, %%cr3" : : "r"(dir_phys) : "memory");

    for (int i = 0; i < header->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) continue;

        uint8_t *dest = (uint8_t *)(uintptr_t)ph[i].p_vaddr;
        const uint8_t *src = file_data + ph[i].p_offset;

        for (uint32_t b = 0; b < ph[i].p_filesz; b++) dest[b] = src[b];
        for (uint32_t b = ph[i].p_filesz; b < ph[i].p_memsz; b++) dest[b] = 0;
    }

    __asm__ __volatile__("mov %0, %%cr3" : : "r"(old_cr3) : "memory");

    /* 5) Process tablosuna READY olarak kaydet. Artik Ring3'e buradan
     * dogrudan atlanmiyor: scheduler bir sonraki tick'te sureci secer,
     * isr_timer sentetik cerceveyi geri yukleyip iret ile Ring3'e iner. */
    int pid = process_create_user_ex(filename, header->e_entry,
                                     USER_STACK_TOP - 16, dir_phys,
                                     NULL, 0, heap_start, heap_limit);
    if (pid < 0) {
        kserial_write("[ELF] Surec olusturulamadi (slot/yigin yok).\n");
        paging_destroy_address_space(dir_phys);
        return -1;
    }

    kserial_write("[ELF] '");
    kserial_write(filename);
    kserial_write("' kuyruga alindi (PID ");
    kserial_write_hex((uint32_t)pid);
    kserial_write(", giris noktasi ");
    kserial_write_hex(header->e_entry);
    kserial_write(").\n");

    /* 6) Zamanlayiciyi calistir; bir sonraki tick bu sureci baslatir. */
    process_yield();

    return 0;
}
