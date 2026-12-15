#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "kernel/ramfs.h"
#include "kernel/paging.h"
#include "kernel/process.h"
#include "kernel/kapp.h"

/* --- Sabitler (elf_loader.c ile ayni kullanici alani varsayimlari) --- */
#define USER_SPACE_TOP_LOCAL   0xF0000000u
/* M7: yigin/guard yerlesimi process.h'de tek kaynaktan tanimli. */
#define USER_STACK_TOP         USER_STACK_TOP_ADDR
#define USER_STACK_PAGES       (USER_STACK_SIZE / PAGE_SIZE_LOCAL)
#define PAGE_SIZE_LOCAL        4096u

extern void kserial_write(const char *s);
extern uint32_t paging_identity_map_limit(void);

static void kapp_log_hex(uint32_t v) {
    static const char digits[] = "0123456789ABCDEF";
    char buf[11] = "0x00000000";
    for (int i = 0; i < 8; i++) { buf[9 - i] = digits[v & 0xF]; v >>= 4; }
    kserial_write(buf);
}

static void kapp_log_uint(uint32_t v) {
    char buf[11];
    int i = 10;
    buf[10] = '\0';
    if (v == 0) buf[--i] = '0';
    while (v > 0 && i > 0) { buf[--i] = (char)('0' + (v % 10)); v /= 10; }
    kserial_write(&buf[i]);
}

/* Bir sanal araligi kapsayan tum sayfalari kullanici adres alaninda haritalar.
 * Sayfa zaten haritaliysa paging_map_user_page yeni bir fiziksel frame
 * ayiracagi icin ayni sayfayi iki kez haritalamaktan kacinmak adina
 * segmentler arasi cakisma olmadigini varsayiyoruz (linker sayfa hizali). */
static bool kapp_map_range(uint32_t dir_phys, uint32_t vaddr, uint32_t memsz) {
    if (memsz == 0) return true;
    uint32_t start = vaddr & ~(PAGE_SIZE_LOCAL - 1u);
    uint32_t end = (vaddr + memsz + PAGE_SIZE_LOCAL - 1u) & ~(PAGE_SIZE_LOCAL - 1u);
    for (uint32_t page = start; page < end; page += PAGE_SIZE_LOCAL) {
        if (!paging_map_user_page(dir_phys, page, true)) return false;
    }
    return true;
}

int run_kapp_from_ramfs_args(const char *filename, const char *args) {
    if (filename == NULL) return -1;

    int node_id = ramfs_resolve(0, filename);
    if (node_id < 0) {
        kserial_write("[KAPP] Dosya bulunamadi: ");
        kserial_write(filename);
        kserial_write("\n");
        return -1;
    }

    const ramfs_node_t *node = ramfs_get(node_id);
    if (!node || node->type != RAMFS_NODE_FILE) {
        kserial_write("[KAPP] Gecersiz dosya (dizin mi?).\n");
        return -1;
    }

    if (node->size < sizeof(kapp_header_t)) {
        kserial_write("[KAPP] Dosya basligi icin cok kucuk.\n");
        return -1;
    }

    const uint8_t *data = (const uint8_t *)node->data;
    const kapp_header_t *hdr = (const kapp_header_t *)data;

    if (hdr->magic != KAPP_MAGIC) {
        kserial_write("[KAPP] Gecersiz imza (KAPP bekleniyordu).\n");
        return -1;
    }
    if (hdr->version != KAPP_VERSION || hdr->abi != KAPP_ABI) {
        kserial_write("[KAPP] Desteklenmeyen surum/ABI.\n");
        return -1;
    }
    if (hdr->segment_count == 0 || hdr->segment_count > KAPP_MAX_SEGMENTS) {
        kserial_write("[KAPP] Gecersiz segment sayisi.\n");
        return -1;
    }

    uint32_t seg_table_size = hdr->segment_count * (uint32_t)sizeof(kapp_segment_t);
    if (sizeof(kapp_header_t) + seg_table_size > node->size) {
        kserial_write("[KAPP] Segment tablosu dosya sinirlarini asiyor.\n");
        return -1;
    }

    const kapp_segment_t *segs = (const kapp_segment_t *)(data + sizeof(kapp_header_t));

    /* Uygulama adini guvenli bicimde kopyala. */
    char name[33];
    for (int i = 0; i < 32; i++) name[i] = hdr->name[i];
    name[32] = '\0';
    if (name[0] == '\0') {
        int i = 0;
        while (filename[i] != '\0' && i < 32) { name[i] = filename[i]; i++; }
        name[i] = '\0';
    }

    /* 1) Adres alani. */
    uint32_t dir_phys = paging_create_address_space();
    if (dir_phys == 0) {
        kserial_write("[KAPP] Adres alani olusturulamadi.\n");
        return -1;
    }

    uint32_t user_base = paging_identity_map_limit();
    uint32_t image_end = 0;

    /* 2) Tum segmentleri dogrula ve sayfalarini haritala. */
    for (uint32_t i = 0; i < hdr->segment_count; i++) {
        const kapp_segment_t *s = &segs[i];

        if (s->memsz < s->filesz) {
            kserial_write("[KAPP] Segment boyutu tutarsiz (memsz < filesz).\n");
            paging_destroy_address_space(dir_phys);
            return -1;
        }
        if ((uint64_t)s->offset + s->filesz > (uint64_t)node->size) {
            kserial_write("[KAPP] Segment dosya sinirlarini asiyor.\n");
            paging_destroy_address_space(dir_phys);
            return -1;
        }
        if (s->vaddr < user_base || s->vaddr >= USER_SPACE_TOP_LOCAL ||
            (uint64_t)s->vaddr + s->memsz > (uint64_t)USER_SPACE_TOP_LOCAL) {
            kserial_write("[KAPP] Segment adresi kullanici alani disinda: ");
            kapp_log_hex(s->vaddr);
            kserial_write("\n");
            paging_destroy_address_space(dir_phys);
            return -1;
        }
        if (!kapp_map_range(dir_phys, s->vaddr, s->memsz)) {
            kserial_write("[KAPP] Sayfa haritalama basarisiz.\n");
            paging_destroy_address_space(dir_phys);
            return -1;
        }
        if (s->memsz > 0) {
            uint32_t seg_end =
                (s->vaddr + s->memsz + PAGE_SIZE_LOCAL - 1u) & ~(PAGE_SIZE_LOCAL - 1u);
            if (seg_end > image_end) image_end = seg_end;
        }
    }

    /* 3) Kullanici yigini. */
    uint32_t stack_bottom = USER_STACK_TOP - (USER_STACK_PAGES * PAGE_SIZE_LOCAL);
    for (uint32_t page = stack_bottom; page < USER_STACK_TOP; page += PAGE_SIZE_LOCAL) {
        if (!paging_map_user_page(dir_phys, page, true)) {
            kserial_write("[KAPP] Yigin haritalama basarisiz.\n");
            paging_destroy_address_space(dir_phys);
            return -1;
        }
    }

    /* M6: brk heap'i segmentlerin bittigi ilk sayfadan baslar; yiginin
     * altindaki son sayfaya kadar buyuyebilir (1 sayfa guvenlik payi). */
    uint32_t heap_start = (image_end == 0)
        ? ((user_base + PAGE_SIZE_LOCAL - 1u) & ~(PAGE_SIZE_LOCAL - 1u))
        : ((image_end + PAGE_SIZE_LOCAL - 1u) & ~(PAGE_SIZE_LOCAL - 1u));
    uint32_t heap_limit = USER_STACK_GUARD_ADDR; /* guard page'in basi */
    if (heap_start >= heap_limit) {
        kserial_write("[KAPP] Heap icin adres alani kalmadi.\n");
        paging_destroy_address_space(dir_phys);
        return -1;
    }
    kserial_write("[KAPP] heap ");
    kapp_log_hex(heap_start);
    kserial_write(" - ");
    kapp_log_hex(heap_limit);
    kserial_write(" guard=");
    kapp_log_hex(USER_STACK_GUARD_ADDR);
    kserial_write("\n");

    /* 4) Segment verisini yeni adres alanina kopyala. */
    uint32_t old_cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(old_cr3));
    __asm__ __volatile__("mov %0, %%cr3" : : "r"(dir_phys) : "memory");

    for (uint32_t i = 0; i < hdr->segment_count; i++) {
        const kapp_segment_t *s = &segs[i];
        uint8_t *dest = (uint8_t *)(uintptr_t)s->vaddr;
        const uint8_t *src = data + s->offset;
        for (uint32_t b = 0; b < s->filesz; b++) dest[b] = src[b];
        for (uint32_t b = s->filesz; b < s->memsz; b++) dest[b] = 0;
    }

    __asm__ __volatile__("mov %0, %%cr3" : : "r"(old_cr3) : "memory");

    /* M5: komut satiri: argv[0] uygulama yolu. Argumanlar surec
     * zamanlanabilir hale gelmeden once yazilir. */
    char cmdline[MAX_PROCESS_ARGS_LEN + 1];
    int n = 0;
    for (int i = 0; filename[i] != '\0' && n < MAX_PROCESS_ARGS_LEN; i++)
        cmdline[n++] = filename[i];
    if (args != NULL && args[0] != '\0') {
        if (n < MAX_PROCESS_ARGS_LEN) cmdline[n++] = ' ';
        for (int i = 0; args[i] != '\0' && n < MAX_PROCESS_ARGS_LEN; i++)
            cmdline[n++] = args[i];
    }
    cmdline[n] = '\0';

    process_t *parent = process_get_current();
    uint32_t ppid = (parent != NULL) ? parent->pid : 0;

    /* 5) Ring3 surecini olustur. */
    int pid = process_create_user_ex(name, hdr->entry, USER_STACK_TOP - 16,
                                     dir_phys, cmdline, ppid, heap_start, heap_limit);
    if (pid < 0) {
        kserial_write("[KAPP] Surec olusturulamadi (slot/yigin yok).\n");
        paging_destroy_address_space(dir_phys);
        return -1;
    }

    kserial_write("[KAPP] '");
    kserial_write(filename);
    kserial_write("' kuyruga alindi (PID ");
    kapp_log_hex((uint32_t)pid);
    kserial_write(", giris ");
    kapp_log_hex(hdr->entry);
    kserial_write(", segment ");
    kapp_log_uint(hdr->segment_count);
    kserial_write(").\n");

    process_yield();
    return pid;
}

int run_kapp_from_ramfs(const char *filename) {
    int rc = run_kapp_from_ramfs_args(filename, NULL);
    return (rc < 0) ? rc : 0;
}
