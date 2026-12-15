#ifndef PAGING_H
#define PAGING_H
#include <stdint.h>
#include <stdbool.h>
#include "kernel/multiboot.h" // Multiboot yapının olduğu dosya yolu

/* ---- Eski API (geriye uyumluluk) ---- */
void map_page(uint32_t virt, uint32_t phys, uint32_t flags);
void map_range(uint32_t start_addr, uint32_t size, uint32_t flags);

/* ---- Yeni ring3/user-mode paging API'si ---- */
bool init_paging(multiboot_info_t *mboot_ptr);
uint32_t paging_create_address_space(void);
void paging_destroy_address_space(uint32_t dir_phys);
bool paging_map_user_page(uint32_t dir_phys, uint32_t virt, bool writable);
/* M7: var olan fiziksel frame'i kullanici adres alanina haritalar.
 * shared=true ise PTE yazilim biti 9 isaretlenir; adres alani yok
 * edilirken frame serbest birakilmaz (sahibi shm nesnesidir). */
bool paging_map_user_phys(uint32_t dir_phys, uint32_t virt, uint32_t phys,
                          bool writable, bool shared);
bool paging_user_page_present(uint32_t dir_phys, uint32_t virt);
bool paging_user_page_shared(uint32_t dir_phys, uint32_t virt);
void paging_unmap_user_page(uint32_t dir_phys, uint32_t virt);
void paging_switch_directory(uint32_t dir_phys);
uint32_t paging_kernel_directory_phys(void);
void paging_page_fault(uint32_t error_code, uint32_t faulting_addr);
/* M7: #PF dagitucusu. 1 = sayfa haritalandi (iret ile devam), 0 = hata
 * (cagiran surec sonlandirildi; geri donulmez). cekirdek hatasinda panic. */
int paging_page_fault_dispatch(uint32_t error_code, uint32_t faulting_addr,
                               uint32_t cs);
/* M7: shm frame'lerini sifirlamak icin kullanilan cekirdek scratch VA'si. */
uint32_t paging_scratch_va(void);
void paging_zero_frame(uint32_t phys);
/* M7: shm nesneleri icin fiziksel frame ayir/geri ver. */
uint32_t paging_alloc_frame(void);
void paging_free_frame(uint32_t phys);

#endif