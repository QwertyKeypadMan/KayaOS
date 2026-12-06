#ifndef KERNEL_DRIVER_GRAPHICS_SVGA2_H
#define KERNEL_DRIVER_GRAPHICS_SVGA2_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "kernel/pci/pci.h"

/* =========================================================================
 * PCI AYGIT BILGILERI
 * ========================================================================= */
#define PCI_VENDOR_VMWARE         0x15AD
#define PCI_DEVICE_VMWARE_SVGA2   0x0405

/* =========================================================================
 * SVGA-II I/O PORT OFSETLERI (BAR0)
 * ========================================================================= */
#define SVGA_INDEX_PORT           0x00
#define SVGA_VALUE_PORT           0x01
#define SVGA_BIOS_PORT            0x02
#define SVGA_IRQ_STATUS_PORT      0x08

/* =========================================================================
 * SVGA-II REGISTER INDEKSLERI (SVGA_INDEX_PORT uzerinden yazilir)
 * ========================================================================= */
#define SVGA_REG_ID               0
#define SVGA_REG_ENABLE           1
#define SVGA_REG_WIDTH            2
#define SVGA_REG_HEIGHT           3
#define SVGA_REG_MAX_WIDTH        4
#define SVGA_REG_MAX_HEIGHT       5
#define SVGA_REG_DEPTH            6
#define SVGA_REG_BITS_PER_PIXEL   7
#define SVGA_REG_PSEUDOCOLOR      8
#define SVGA_REG_RED_MASK         9
#define SVGA_REG_GREEN_MASK       10
#define SVGA_REG_BLUE_MASK        11
#define SVGA_REG_BYTES_PER_LINE   14
#define SVGA_REG_FB_START         15
#define SVGA_REG_FB_OFFSET        16
#define SVGA_REG_VRAM_SIZE        17
#define SVGA_REG_FB_SIZE          18
#define SVGA_REG_CAPABILITIES     19
#define SVGA_REG_MEM_START        20
#define SVGA_REG_MEM_SIZE         21
#define SVGA_REG_CONFIG_DONE      22
#define SVGA_REG_SYNC             23
#define SVGA_REG_BUSY             24
#define SVGA_REG_GUEST_ID         25
#define SVGA_REG_CURSOR_ID        26
#define SVGA_REG_CURSOR_X         27
#define SVGA_REG_CURSOR_Y         28
#define SVGA_REG_CURSOR_ON        29

/* =========================================================================
 * SVGA MAGIC & VERSION NUMARALARI
 * ========================================================================= */
#define SVGA_MAGIC                0x900000
#define SVGA_MAKE_ID(ver)         (SVGA_MAGIC << 8 | (ver))

#define SVGA_VERSION_2            2
#define SVGA_ID_2                 SVGA_MAKE_ID(SVGA_VERSION_2)   /* 0x90000002 */

#define SVGA_VERSION_1            1
#define SVGA_ID_1                 SVGA_MAKE_ID(SVGA_VERSION_1)   /* 0x90000001 */

#define SVGA_VERSION_0            0
#define SVGA_ID_0                 SVGA_MAKE_ID(SVGA_VERSION_0)   /* 0x90000000 */

/* =========================================================================
 * FIFO REGISTER OFSETLERI (BAR2 / FIFO Memory icinde 32-bit dwords)
 * ========================================================================= */
#define SVGA_FIFO_MIN             0   /* Komut baslangic ofseti (byte cinsinden) */
#define SVGA_FIFO_MAX             1   /* FIFO boyutu (byte cinsinden) */
#define SVGA_FIFO_NEXT_CMD        2   /* Siradaki yazilacak komut ofseti */
#define SVGA_FIFO_STOP            3   /* Host'un en son okudugu ofset */
#define SVGA_FIFO_CAPABILITIES    4   /* FIFO Yetenek bayraklari */
#define SVGA_FIFO_FLAGS           5

#define SVGA_FIFO_RESERVED        16  /* Standart FIFO baslangic kaymasi */

/* =========================================================================
 * FIFO KOMUTLARI
 * ========================================================================= */
#define SVGA_CMD_INVALID_CMD      0
#define SVGA_CMD_UPDATE           1   /* SVGA_CMD_UPDATE (x, y, w, h) */
#define SVGA_CMD_RECT_FILL        2   /* SVGA_CMD_RECT_FILL (color, x, y, w, h) */
#define SVGA_CMD_RECT_COPY        3   /* SVGA_CMD_RECT_COPY (src_x, src_y, dst_x, dst_y, w, h) */
#define SVGA_CMD_DEFINE_BITMAP    4
#define SVGA_CMD_DEFINE_BITMAP_SCANLINE 5
#define SVGA_CMD_DEFINE_PIXMAP    6
#define SVGA_CMD_DEFINE_PIXMAP_SCANLINE 7
#define SVGA_CMD_UPDATE_VERBOSE   8
#define SVGA_CMD_DEFINE_CURSOR    19  /* SVGA_CMD_DEFINE_CURSOR (id, hx, hy, w, h, depth, bpp, data...) */

/* =========================================================================
 * SVGA2 SURUCU BILGI VE DURUM YAPISI
 * ========================================================================= */
typedef struct {
    bool present;
    bool enabled;
    uint32_t version;

    uint16_t io_base;         /* BAR0 I/O Port Temeli */
    uint32_t fb_phys;         /* BAR1 Framebuffer Fiziksel Adresi */
    uint32_t fb_size;         /* VRAM Boyutu (Bytes) */
    uint8_t *fb_virt;         /* Framebuffer Sanal / Kernel Adresi */

    uint32_t fifo_phys;       /* BAR2 FIFO Fiziksel Adresi */
    uint32_t fifo_size;       /* FIFO Boyutu (Bytes) */
    volatile uint32_t *fifo_virt; /* FIFO Sanal Adresi */

    uint32_t width;
    uint32_t height;
    uint32_t bpp;
    uint32_t pitch;

    uint32_t capabilities;
    bool has_fifo;
    bool has_hw_cursor;
} svga2_device_t;

/* =========================================================================
 * PUBLIC API
 * ========================================================================= */

/**
 * @brief PCI veriyolunu tarayip VMware SVGA-II / VirtualBox VBoxSVGA kartini bulur ve ilklendirir.
 */
bool svga2_driver_register(void);

/**
 * @brief SVGA2 aygitinin bulunup basariyla aktif edilip edilmedigini doner.
 */
bool svga2_is_present(void);

/**
 * @brief SVGA2 durum yapisina erisim saglar.
 */
const svga2_device_t *svga2_get_device(void);

/**
 * @brief Belirtilen cozunurluk ve renk derinligini donanimsal olarak aktif eder.
 */
bool svga2_set_mode(uint32_t width, uint32_t height, uint32_t bpp);

/**
 * @brief Belirtilen dikdortgen alanini donanima bildirerek (SVGA_CMD_UPDATE) host tarafinda aninda cizdirir.
 */
void svga2_update_rect(int32_t x, int32_t y, int32_t width, int32_t height);

/**
 * @brief Donanimsal ekran senkronizasyonu yapar (Host FIFO'yu tamamen isleyene kadar bekler).
 */
void svga2_sync(void);

/**
 * @brief Donanimsal fare imleci konumunu gunceller (CPU tarafindan cizim yukunu sifirlar).
 */
void svga2_set_cursor_position(int32_t x, int32_t y, bool visible);

#endif /* KERNEL_DRIVER_GRAPHICS_SVGA2_H */
