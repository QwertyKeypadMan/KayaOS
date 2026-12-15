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
#define USER_STACK_TOP    0x0FF00000u
#define USER_STACK_PAGES  4u
#define PAGE_SIZE_LOCAL   4096u

extern void kserial_write(const char *s);
extern void enter_usermode(uint32_t entry, uint32_t user_stack_top, uint32_t user_cr3);

extern process_t process_table[MAX_PROCESSES];
extern process_t *current_process;
extern uint64_t g_system_ticks;

static void kserial_write_hex(uint32_t v) {
    static const char digits[] = "0123456789ABCDEF";
    char buf[11] = "0x00000000";
    for (int i = 0; i < 8; i++) {
        buf[9 - i] = digits[v & 0xF];
        v >>= 4;
    }
    kserial_write(buf);
}

/* Bosta (PROC_STATE_UNUSED) bir process_table slotu ayirir. */
static process_t *alloc_process_slot(const char *name) {
    static uint32_t next_pid = 1;

    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].state == PROC_STATE_UNUSED) {
            process_t *p = &process_table[i];

            /* k_memset yerine elle sifirlama -- kstring.h'ye bagimliligi
             * azaltmak icin (bu dosya minimal bagimlilikla yazildi). */
            uint8_t *raw = (uint8_t *)p;
            for (size_t b = 0; b < sizeof(process_t); b++) raw[b] = 0;

            p->pid = next_pid++;
            p->ppid = 0;
            p->state = PROC_STATE_RUNNING;
            p->priority = 15;
            p->start_tick = g_system_ticks;
            p->associated_win_id = -1;

            int i2 = 0;
            while (name[i2] != '\0' && i2 < MAX_PROCESS_NAME_LEN - 1) {
                p->name[i2] = name[i2];
                i2++;
            }
            p->name[i2] = '\0';

            return p;
        }
    }
    return NULL;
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

    /* 5) Process tablosuna kaydet. */
    process_t *proc = alloc_process_slot(filename);
    if (proc == NULL) {
        kserial_write("[ELF] Process tablosu dolu.\n");
        paging_destroy_address_space(dir_phys);
        return -1;
    }
    proc->page_directory = dir_phys;
    current_process = proc;

    kserial_write("[ELF] '");
    kserial_write(filename);
    kserial_write("' Ring3'te baslatiliyor (PID ");
    kserial_write_hex(proc->pid);
    kserial_write(", giris noktasi ");
    kserial_write_hex(header->e_entry);
    kserial_write(")...\n");

    /* 6) Ring3'e atla. BASARILI olursa BURADAN SONRAKI KOD HIC CALISMAZ --
     * "donus", syscall_do_exit()'in cagirdigi sonsuz hlt donguesuyle olur
     * (henuz gercek bir scheduler yok). */
    enter_usermode(header->e_entry, USER_STACK_TOP - 16, dir_phys);

    /* Buraya asla ulasilmamali. */
    return 0;
}
