#include "kernel/driver/graphics/svga2.h"
#include "kernel/pci/pci.h"
#include "kernel/io.h"
#include "kernel/paging.h"
#include "kernel/graphics.h"
#include "kernel/kstring.h"

extern void kserial_write(const char *str);

static void svga2_log(const char *msg) {
    kserial_write("[SVGA2] ");
    kserial_write(msg);
    kserial_write("\n");
}

static void svga2_log_hex(const char *prefix, uint32_t val) {
    static const char hex_chars[] = "0123456789ABCDEF";
    char buf[11];
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < 8; i++) {
        buf[9 - i] = hex_chars[val & 0xF];
        val >>= 4;
    }
    buf[10] = '\0';
    kserial_write("[SVGA2] ");
    kserial_write(prefix);
    kserial_write(": ");
    kserial_write(buf);
    kserial_write("\n");
}

static svga2_device_t g_svga2 = {0};

/* =========================================================================
 * LOW-LEVEL I/O PORT ERISIMI
 * ========================================================================= */

static inline void svga2_write_reg(uint32_t index, uint32_t value) {
    outl(g_svga2.io_base + SVGA_INDEX_PORT, index);
    outl(g_svga2.io_base + SVGA_VALUE_PORT, value);
}

static inline uint32_t svga2_read_reg(uint32_t index) {
    outl(g_svga2.io_base + SVGA_INDEX_PORT, index);
    return inl(g_svga2.io_base + SVGA_VALUE_PORT);
}

/* =========================================================================
 * FIFO YONETIMI VE KOMUT KUYRUGU
 * ========================================================================= */

void svga2_sync(void) {
    if (!g_svga2.present || !g_svga2.has_fifo) return;
    svga2_write_reg(SVGA_REG_SYNC, 1);
}

static volatile uint32_t *svga2_fifo_reserve(size_t bytes) {
    if (!g_svga2.has_fifo || g_svga2.fifo_virt == NULL) return NULL;

    volatile uint32_t *fifo = g_svga2.fifo_virt;
    uint32_t min = fifo[SVGA_FIFO_MIN];
    uint32_t max = fifo[SVGA_FIFO_MAX];
    uint32_t next_cmd = fifo[SVGA_FIFO_NEXT_CMD];

    /* Bos alan kontrolu */
    while (1) {
        uint32_t stop = fifo[SVGA_FIFO_STOP];
        bool reserve_ok = false;

        if (next_cmd >= stop) {
            if (next_cmd + bytes < max || (next_cmd + bytes == max && stop > min)) {
                reserve_ok = true;
            } else if ((min + bytes) < stop) {
                /* FIFO basa sar (wrap around) */
                fifo[SVGA_FIFO_NEXT_CMD] = min;
                next_cmd = min;
                reserve_ok = true;
            }
        } else {
            if (next_cmd + bytes < stop) {
                reserve_ok = true;
            }
        }

        if (reserve_ok) break;

        /* FIFO dolduysa Host'un komutlari eritmesini bekle */
        svga2_write_reg(SVGA_REG_SYNC, 1);
    }

    return (volatile uint32_t *)((uintptr_t)fifo + next_cmd);
}

static void svga2_fifo_commit(size_t bytes) {
    if (!g_svga2.has_fifo || g_svga2.fifo_virt == NULL) return;

    volatile uint32_t *fifo = g_svga2.fifo_virt;
    uint32_t min = fifo[SVGA_FIFO_MIN];
    uint32_t max = fifo[SVGA_FIFO_MAX];
    uint32_t next_cmd = fifo[SVGA_FIFO_NEXT_CMD];

    next_cmd += (uint32_t)bytes;
    if (next_cmd >= max) {
        next_cmd = min;
    }

    __asm__ __volatile__("" : : : "memory");
    fifo[SVGA_FIFO_NEXT_CMD] = next_cmd;
}

/* =========================================================================
 * EKRAN GUNCELLEME (DIRTY RECT UPDATE)
 * ========================================================================= */

void svga2_update_rect(int32_t x, int32_t y, int32_t width, int32_t height) {
    if (!g_svga2.present || !g_svga2.enabled) return;

    if (x < 0) { width += x; x = 0; }
    if (y < 0) { height += y; y = 0; }
    if (width <= 0 || height <= 0) return;

    if (x + width > (int32_t)g_svga2.width) width = (int32_t)g_svga2.width - x;
    if (y + height > (int32_t)g_svga2.height) height = (int32_t)g_svga2.height - y;
    if (width <= 0 || height <= 0) return;

    if (g_svga2.has_fifo) {
        size_t cmd_size = sizeof(uint32_t) * 5;
        volatile uint32_t *cmd = svga2_fifo_reserve(cmd_size);
        if (cmd != NULL) {
            cmd[0] = SVGA_CMD_UPDATE;
            cmd[1] = (uint32_t)x;
            cmd[2] = (uint32_t)y;
            cmd[3] = (uint32_t)width;
            cmd[4] = (uint32_t)height;
            svga2_fifo_commit(cmd_size);
        }
    } else {
        /* Fallback: Direct register update */
        svga2_write_reg(SVGA_REG_SYNC, 1);
    }
}

/* =========================================================================
 * DONANIMSAL FARE IMLECI (HARDWARE CURSOR)
 * ========================================================================= */

void svga2_set_cursor_position(int32_t x, int32_t y, bool visible) {
    if (!g_svga2.present || !g_svga2.has_hw_cursor) return;

    svga2_write_reg(SVGA_REG_CURSOR_X, (uint32_t)x);
    svga2_write_reg(SVGA_REG_CURSOR_Y, (uint32_t)y);
    svga2_write_reg(SVGA_REG_CURSOR_ON, visible ? 1 : 0);
}

/* =========================================================================
 * COZUNURLUK VE MOD AYARLAMA
 * ========================================================================= */

bool svga2_set_mode(uint32_t width, uint32_t height, uint32_t bpp) {
    if (!g_svga2.present) return false;

    svga2_log("Cozunurluk ayarlaniyor...");
    svga2_log_hex("Genislik", width);
    svga2_log_hex("Yukseklik", height);

    svga2_write_reg(SVGA_REG_ENABLE, 0);
    svga2_write_reg(SVGA_REG_WIDTH, width);
    svga2_write_reg(SVGA_REG_HEIGHT, height);
    svga2_write_reg(SVGA_REG_BITS_PER_PIXEL, bpp);
    svga2_write_reg(SVGA_REG_ENABLE, 1);

    g_svga2.width  = svga2_read_reg(SVGA_REG_WIDTH);
    g_svga2.height = svga2_read_reg(SVGA_REG_HEIGHT);
    g_svga2.bpp    = svga2_read_reg(SVGA_REG_BITS_PER_PIXEL);
    g_svga2.pitch  = svga2_read_reg(SVGA_REG_BYTES_PER_LINE);

    if (g_svga2.pitch == 0) {
        g_svga2.pitch = g_svga2.width * (g_svga2.bpp / 8);
    }

    g_svga2.enabled = (g_svga2.width == width && g_svga2.height == height);
    
    if (g_svga2.enabled) {
        svga2_log("SVGA2 Modu Basariyla Aktif Edildi (1024x768x32)!");
    } else {
        svga2_log("HATA: SVGA2 modu aktif edilemedi!");
    }

    return g_svga2.enabled;
}

/* =========================================================================
 * SURUCU KAYIT VE ILKLENDIRME
 * ========================================================================= */

bool svga2_driver_register(void) {
    svga2_log("PCI taraniyor (0x15AD:0x0405 - VMware SVGA-II / VBoxSVGA)...");

    int dev_count = pci_get_device_count();
    pci_device_t *pci_dev = NULL;

    for (int i = 0; i < dev_count; i++) {
        pci_device_t *dev = pci_get_device(i);
        if (dev != NULL && dev->vendor_id == PCI_VENDOR_VMWARE && dev->device_id == PCI_DEVICE_VMWARE_SVGA2) {
            pci_dev = dev;
            break;
        }
    }

    if (pci_dev == NULL) {
        svga2_log("VMware SVGA-II / VBoxSVGA karti bulunamadi (Standart VESA/Multiboot kullanilacak).");
        g_svga2.present = false;
        return false;
    }

    svga2_log("VMware SVGA-II / VBoxSVGA tespit edildi!");

    /* PCI Bus Master & Memory/IO Space ac */
    uint16_t pci_cmd = pci_read_config16(pci_dev->bus, pci_dev->device, pci_dev->function, 0x04);
    pci_write_config16(pci_dev->bus, pci_dev->device, pci_dev->function, 0x04, pci_cmd | 0x07);

    /* BAR0 (I/O Port) */
    pci_bar_t bar0, bar1, bar2;
    pci_get_bar(pci_dev, 0, &bar0);
    pci_get_bar(pci_dev, 1, &bar1);
    pci_get_bar(pci_dev, 2, &bar2);

    g_svga2.io_base   = (uint16_t)bar0.base_address;
    g_svga2.fb_phys   = (uint32_t)bar1.base_address;
    g_svga2.fifo_phys = (uint32_t)bar2.base_address;

    svga2_log_hex("BAR0 (I/O Base)", g_svga2.io_base);
    svga2_log_hex("BAR1 (FB Phys)",  g_svga2.fb_phys);
    svga2_log_hex("BAR2 (FIFO Phys)", g_svga2.fifo_phys);

    /* Versiyon Dogrulamasi (Version Negotiation) */
    svga2_write_reg(SVGA_REG_ID, SVGA_ID_2);
    uint32_t read_id = svga2_read_reg(SVGA_REG_ID);

    if (read_id == SVGA_ID_2) {
        g_svga2.version = 2;
        svga2_log("SVGA Sürümü: Version 2 (SVGA-II) destekleniyor.");
    } else {
        svga2_write_reg(SVGA_REG_ID, SVGA_ID_1);
        read_id = svga2_read_reg(SVGA_REG_ID);
        if (read_id == SVGA_ID_1) {
            g_svga2.version = 1;
            svga2_log("SVGA Sürümü: Version 1 destekleniyor.");
        } else {
            g_svga2.version = 0;
            svga2_log("SVGA Sürümü: Version 0 (Legacy).");
        }
    }

    g_svga2.fb_size      = svga2_read_reg(SVGA_REG_FB_SIZE);
    g_svga2.fifo_size    = svga2_read_reg(SVGA_REG_MEM_SIZE);
    g_svga2.capabilities = svga2_read_reg(SVGA_REG_CAPABILITIES);

    if (g_svga2.fb_size == 0) g_svga2.fb_size = 16 * 1024 * 1024;   /* 16 MB varsayilan */
    if (g_svga2.fifo_size == 0) g_svga2.fifo_size = 2 * 1024 * 1024; /* 2 MB varsayilan */

    svga2_log_hex("VRAM Boyutu (Bytes)", g_svga2.fb_size);
    svga2_log_hex("FIFO Boyutu (Bytes)", g_svga2.fifo_size);

    /* Paging: VRAM ve FIFO alanlarini sanal bellekte haritala */
    map_range(g_svga2.fb_phys, g_svga2.fb_size, 0x03);     /* Present | RW (Write-Through/Cached) */
    map_range(g_svga2.fifo_phys, g_svga2.fifo_size, 0x03); /* Present | RW */

    g_svga2.fb_virt   = (uint8_t *)(uintptr_t)g_svga2.fb_phys;
    g_svga2.fifo_virt = (volatile uint32_t *)(uintptr_t)g_svga2.fifo_phys;

    /* FIFO'yu Ilklendir */
    if (g_svga2.fifo_virt != NULL && g_svga2.fifo_size >= SVGA_FIFO_RESERVED * 4) {
        g_svga2.fifo_virt[SVGA_FIFO_MIN]      = SVGA_FIFO_RESERVED * 4;
        g_svga2.fifo_virt[SVGA_FIFO_MAX]      = g_svga2.fifo_size;
        g_svga2.fifo_virt[SVGA_FIFO_NEXT_CMD] = SVGA_FIFO_RESERVED * 4;
        g_svga2.fifo_virt[SVGA_FIFO_STOP]     = SVGA_FIFO_RESERVED * 4;

        svga2_write_reg(SVGA_REG_CONFIG_DONE, 1);
        g_svga2.has_fifo = true;
        svga2_log("FIFO Kuyruğu Başarıyla Aktifleştirildi!");
    } else {
        g_svga2.has_fifo = false;
        svga2_log("UYARI: FIFO hafızası yetersiz veya geçersiz!");
    }

    g_svga2.present = true;

    /* Cozunurlugu 1024x768x32 olarak ayarla */
    svga2_set_mode(1024, 768, 32);

    return true;
}

bool svga2_is_present(void) {
    return g_svga2.present && g_svga2.enabled;
}

const svga2_device_t *svga2_get_device(void) {
    return &g_svga2;
}
