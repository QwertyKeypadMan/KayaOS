/* ==============================================================================
 * KayaOS M7 -- adlandirilmis paylasimli bellek (shm)
 * ------------------------------------------------------------------------------
 * Model:
 *   - Nesne olusturulurken sayfalari icin fiziksel frame'ler ayrilir ve
 *     sifirlanir (paging_zero_frame, paylasimli scratch VA uzerinden).
 *   - Her surec nesneyi kendi mmap alanina ayri bir VMA olarak haritalar;
 *     PTE'ler PAGE_SHARED yazilim biti ile isaretlenir.
 *   - Adres alani yok edilirken paylasimli frame'ler serbest birakilmaz.
 *   - Nesne, refcount 0 iken shm_destroy ile frame'lerini iade eder.
 * ============================================================================== */
#include "kernel/shm.h"
#include "kernel/paging.h"
#include "kernel/kstring.h"
#include <stddef.h>

#define SHM_PAGE          4096u
#define SHM_PAGE_MASK     (SHM_PAGE - 1u)
#define SHM_PAGE_UP(x)    (((x) + SHM_PAGE_MASK) & ~SHM_PAGE_MASK)
/* Anonim mmap ile ayni taban; adresler 0x80000000 altinda kalir. */
#define SHM_MMAP_FLOOR    0x10000000u

typedef struct {
    int      used;
    uint32_t id;
    char     name[SHM_NAME_MAX + 1];
    uint32_t size;                       /* sayfa hizali bayt */
    uint32_t pages;
    uint32_t refcount;                   /* aktif haritalama sayisi */
    uint32_t frames[SHM_MAX_PAGES];
} shm_object_t;

static shm_object_t g_shm[SHM_MAX_OBJECTS];
static uint32_t g_shm_next_id = 1;

/* Kullanici isaretcisinden sinirli isim kopyasi. Okuma sirasinda olusan
 * bir sayfa hatasi #PF dagitucusu tarafindan cozulur (talep sayfasi ise)
 * veya surec sonlandirilir; bu dongu yalnizca gecerli bellekte ilerler. */
static int copy_name(char *dst, const char *src) {
    if (src == NULL) return 0;
    for (int i = 0; i <= SHM_NAME_MAX; i++) {
        char c = src[i];
        if (c == '\0') {
            dst[i] = '\0';
            return i > 0;
        }
        dst[i] = c;
    }
    dst[SHM_NAME_MAX] = '\0';
    return 0;
}

static shm_object_t *find_name(const char *name) {
    for (int i = 0; i < SHM_MAX_OBJECTS; i++) {
        if (g_shm[i].used && k_streq(g_shm[i].name, name)) return &g_shm[i];
    }
    return NULL;
}

static shm_object_t *find_id(uint32_t id) {
    if (id == 0) return NULL;
    for (int i = 0; i < SHM_MAX_OBJECTS; i++) {
        if (g_shm[i].used && g_shm[i].id == id) return &g_shm[i];
    }
    return NULL;
}

int shm_create(const char *name, uint32_t size) {
    char nm[SHM_NAME_MAX + 1];
    if (!copy_name(nm, name)) return -1;
    if (size == 0) return -2;

    uint32_t pages = (size + SHM_PAGE_MASK) / SHM_PAGE;
    if (pages > SHM_MAX_PAGES) return -2;
    if (find_name(nm) != NULL) return -3;

    int slot = -1;
    for (int i = 0; i < SHM_MAX_OBJECTS; i++) {
        if (!g_shm[i].used) { slot = i; break; }
    }
    if (slot < 0) return -4;

    shm_object_t *o = &g_shm[slot];
    k_memset(o, 0, sizeof(*o));

    uint32_t allocated = 0;
    for (; allocated < pages; allocated++) {
        uint32_t fr = paging_alloc_frame();
        if (fr == 0) break;
        o->frames[allocated] = fr;
        paging_zero_frame(fr);
    }
    if (allocated != pages) {
        for (uint32_t i = 0; i < allocated; i++) paging_free_frame(o->frames[i]);
        k_memset(o, 0, sizeof(*o));
        return -5;
    }

    o->used = 1;
    o->id = g_shm_next_id++;
    if (g_shm_next_id == 0) g_shm_next_id = 1;
    k_strlcpy(o->name, nm, sizeof(o->name));
    o->size = pages * SHM_PAGE;
    o->pages = pages;
    o->refcount = 0;
    return (int)o->id;
}

int shm_open(const char *name) {
    char nm[SHM_NAME_MAX + 1];
    if (!copy_name(nm, name)) return -1;
    shm_object_t *o = find_name(nm);
    if (o == NULL) return -2;
    return (int)o->id;
}

/* m6_mmap_find_gap ile ayni algoritma: VMA'lar azalan adres sirasinda. */
static uint32_t find_gap(process_t *p, uint32_t bytes) {
    uint32_t cand = p->mmap_top;
    for (uint32_t i = 0; i < p->vma_count; i++) {
        const user_vma_t *v = &p->vmas[i];
        if (cand >= v->addr + v->size + bytes) return cand - bytes;
        cand = v->addr;
    }
    if (cand >= SHM_MMAP_FLOOR + bytes) return cand - bytes;
    return 0;
}

static int vma_insert(process_t *p, uint32_t addr, uint32_t size,
                      uint32_t flags, uint32_t shm_id) {
    if (p->vma_count >= MAX_USER_VMAS) return -1;
    int idx = 0;
    while (idx < (int)p->vma_count && p->vmas[idx].addr > addr) idx++;
    for (int j = (int)p->vma_count; j > idx; j--) p->vmas[j] = p->vmas[j - 1];
    p->vmas[idx].addr = addr;
    p->vmas[idx].size = size;
    p->vmas[idx].flags = flags;
    p->vmas[idx].shm_id = shm_id;
    p->vma_count++;
    return 0;
}

int shm_map(process_t *p, uint32_t id) {
    if (p == NULL || p->page_directory == 0) return -1;
    shm_object_t *o = find_id(id);
    if (o == NULL) return -2;
    if (p->vma_count >= MAX_USER_VMAS) return -3;

    int refslot = -1;
    for (int i = 0; i < MAX_PROCESS_SHM; i++) {
        if (p->shm_refs[i].refs > 0 && p->shm_refs[i].id == id) { refslot = i; break; }
    }
    if (refslot < 0) {
        for (int i = 0; i < MAX_PROCESS_SHM; i++) {
            if (p->shm_refs[i].refs == 0) { refslot = i; break; }
        }
    }
    if (refslot < 0) return -3;

    uint32_t bytes = o->size;
    uint32_t base = find_gap(p, bytes);
    if (base == 0) return -4;

    for (uint32_t i = 0; i < o->pages; i++) {
        if (!paging_map_user_phys(p->page_directory, base + i * SHM_PAGE,
                                  o->frames[i], true, true)) {
            for (uint32_t j = 0; j < i; j++) {
                paging_unmap_user_page(p->page_directory, base + j * SHM_PAGE);
            }
            return -5;
        }
    }

    if (vma_insert(p, base, bytes, USER_VMA_F_SHARED | USER_VMA_F_SHM, id) != 0) {
        for (uint32_t i = 0; i < o->pages; i++) {
            paging_unmap_user_page(p->page_directory, base + i * SHM_PAGE);
        }
        return -6;
    }

    if (p->shm_refs[refslot].refs == 0) {
        p->shm_refs[refslot].id = id;
        p->shm_ref_count++;
    }
    p->shm_refs[refslot].refs++;
    o->refcount++;

    p->mmap_bytes += bytes;
    p->user_pages += o->pages;
    return (int)base;
}

int shm_unmap(process_t *p, uint32_t addr, uint32_t size) {
    if (p == NULL || size == 0) return -1;
    if ((addr & SHM_PAGE_MASK) != 0) return -1;

    uint32_t bytes = SHM_PAGE_UP(size);
    int idx = -1;
    for (uint32_t i = 0; i < p->vma_count; i++) {
        if (p->vmas[i].addr == addr && p->vmas[i].size == bytes &&
            (p->vmas[i].flags & USER_VMA_F_SHM)) {
            idx = (int)i;
            break;
        }
    }
    if (idx < 0) return -2;

    uint32_t id = p->vmas[idx].shm_id;
    shm_object_t *o = find_id(id);

    for (uint32_t page = addr; page < addr + bytes; page += SHM_PAGE) {
        if (paging_user_page_present(p->page_directory, page)) {
            paging_unmap_user_page(p->page_directory, page);
            if (p->user_pages > 0) p->user_pages--;
        }
    }

    for (uint32_t j = (uint32_t)idx; j + 1 < p->vma_count; j++) {
        p->vmas[j] = p->vmas[j + 1];
    }
    p->vma_count--;

    if (p->mmap_bytes >= bytes) p->mmap_bytes -= bytes;
    else p->mmap_bytes = 0;

    for (int i = 0; i < MAX_PROCESS_SHM; i++) {
        if (p->shm_refs[i].refs > 0 && p->shm_refs[i].id == id) {
            p->shm_refs[i].refs--;
            if (p->shm_refs[i].refs == 0) {
                p->shm_refs[i].id = 0;
                if (p->shm_ref_count > 0) p->shm_ref_count--;
            }
            break;
        }
    }

    if (o != NULL && o->refcount > 0) o->refcount--;
    return 0;
}

int shm_destroy(uint32_t id) {
    shm_object_t *o = find_id(id);
    if (o == NULL) return -1;
    if (o->refcount != 0) return -2;

    for (uint32_t i = 0; i < o->pages; i++) {
        paging_free_frame(o->frames[i]);
    }
    k_memset(o, 0, sizeof(*o));
    return 0;
}

void shm_release_process(process_t *p) {
    if (p == NULL) return;

    for (int i = 0; i < MAX_PROCESS_SHM; i++) {
        if (p->shm_refs[i].refs == 0) continue;
        shm_object_t *o = find_id(p->shm_refs[i].id);
        if (o != NULL) {
            if (o->refcount >= p->shm_refs[i].refs) {
                o->refcount -= p->shm_refs[i].refs;
            } else {
                o->refcount = 0;
            }
        }
        p->shm_refs[i].id = 0;
        p->shm_refs[i].refs = 0;
    }
    p->shm_ref_count = 0;
}

uint32_t shm_object_count(void) {
    uint32_t n = 0;
    for (int i = 0; i < SHM_MAX_OBJECTS; i++) {
        if (g_shm[i].used) n++;
    }
    return n;
}

uint32_t shm_mapping_count(void) {
    uint32_t n = 0;
    for (int i = 0; i < SHM_MAX_OBJECTS; i++) {
        if (g_shm[i].used) n += g_shm[i].refcount;
    }
    return n;
}
