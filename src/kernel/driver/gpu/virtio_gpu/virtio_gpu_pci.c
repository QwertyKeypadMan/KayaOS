#include "virtio_gpu.h"
#include "virtio_gpu_debug.h"
#include "kernel/pci/pci.h"
#include "kernel/io.h"
#include "kernel/kstring.h"

extern void *kmalloc_aligned(size_t size, size_t alignment);

static virtio_gpu_device_t g_virtio_gpu = {0};
static virtqueue_t g_vq_ctrl __attribute__((aligned(4096)));
static virtqueue_t g_vq_cursor __attribute__((aligned(4096)));

virtio_gpu_device_t* virtio_gpu_get_device(void) {
    return &g_virtio_gpu;
}

bool virtio_gpu_is_present(void) {
    return g_virtio_gpu.initialized;
}

bool virtio_gpu_pci_probe(virtio_gpu_device_t *dev) {
    if (!dev) return false;

    int dev_count = pci_get_device_count();
    pci_device_t *pci_dev = NULL;

    for (int i = 0; i < dev_count; i++) {
        pci_device_t *d = pci_get_device(i);
        if (d != NULL && d->vendor_id == VIRTIO_VENDOR_ID &&
            (d->device_id == VIRTIO_GPU_DEVICE_ID || d->class_code == 0x03)) {
            pci_dev = d;
            break;
        }
    }

    if (pci_dev == NULL) {
        virtio_gpu_log(VIRTIO_LOG_PREFIX_MAIN, "PCI Tarama Tamamlandi. VirtIO GPU Bulunamadi.");
        return false;
    }

    virtio_gpu_log(VIRTIO_LOG_PREFIX_MAIN, "VirtIO GPU tespit edildi! [Bus:%d Dev:%d Func:%d]",
                   pci_dev->bus, pci_dev->device, pci_dev->function);

    /* PCI Bus Master, I/O Space ve Memory Space ac */
    uint16_t cmd = pci_read_config16(pci_dev->bus, pci_dev->device, pci_dev->function, 0x04);
    pci_write_config16(pci_dev->bus, pci_dev->device, pci_dev->function, 0x04, cmd | 0x07);

    pci_bar_t bar0;
    pci_get_bar(pci_dev, 0, &bar0);

    if (bar0.type == BAR_TYPE_IO) {
        dev->io_base = (uint32_t)bar0.base_address;
        dev->is_mmio = false;
        virtio_gpu_log(VIRTIO_LOG_PREFIX_MAIN, "I/O Port Base: 0x%x", dev->io_base);
    } else {
        dev->mmio_base = (uintptr_t)bar0.base_address;
        dev->is_mmio = true;
        virtio_gpu_log(VIRTIO_LOG_PREFIX_MAIN, "MMIO Base: 0x%x", dev->mmio_base);
    }

    dev->irq = pci_dev->interrupt_line;

    /* 1. VirtIO Reset */
    outb(dev->io_base + 0x12, 0);

    /* 2. Acknowledge */
    outb(dev->io_base + 0x12, VIRTIO_STATUS_ACKNOWLEDGE);

    /* 3. Driver */
    outb(dev->io_base + 0x12, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);

    /* 4. Queue Kurulumları */
    dev->vq_control = &g_vq_ctrl;
    dev->vq_cursor = &g_vq_cursor;
    dev->last_used_ctrl_idx = 0;

    if (!virtio_gpu_queue_setup(dev, VIRTIO_GPU_QUEUE_CONTROL, dev->vq_control)) {
        outb(dev->io_base + 0x12, VIRTIO_STATUS_FAILED);
        return false;
    }
    if (!virtio_gpu_queue_setup(dev, VIRTIO_GPU_QUEUE_CURSOR, dev->vq_cursor)) {
        outb(dev->io_base + 0x12, VIRTIO_STATUS_FAILED);
        return false;
    }

    /* 5. Driver OK */
    outb(dev->io_base + 0x12, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_DRIVER_OK);
    virtio_gpu_log(VIRTIO_LOG_PREFIX_MAIN, "VirtIO GPU Donanım Durumu: DRIVER_OK");

    return true;
}

bool virtio_gpu_driver_register(void) {
    if (!virtio_gpu_pci_probe(&g_virtio_gpu)) {
        return false;
    }

    uint32_t width = 1024;
    uint32_t height = 768;
    g_virtio_gpu.width = width;
    g_virtio_gpu.height = height;
    g_virtio_gpu.primary_resource_id = 1;

    /* 1. 2D Resource Olustur */
    if (!virtio_gpu_resource_create(&g_virtio_gpu, 1, width, height)) {
        virtio_gpu_log(VIRTIO_LOG_PREFIX_MAIN, "HATA: 2D Resource olusturulamadi!");
        return false;
    }

    /* 2. Framebuffer Backing Memory Ayir (3 MB, 4KB aligned) */
    uint32_t fb_size = width * height * 4;
    g_virtio_gpu.framebuffer_host_mem = kmalloc_aligned(fb_size, 4096);
    if (!g_virtio_gpu.framebuffer_host_mem) {
        virtio_gpu_log(VIRTIO_LOG_PREFIX_MAIN, "HATA: Framebuffer hafizasi ayrilamadi!");
        return false;
    }
    k_memset(g_virtio_gpu.framebuffer_host_mem, 0, fb_size);

    /* 3. Memory'yi Resource'a Bagla */
    if (!virtio_gpu_resource_attach(&g_virtio_gpu, 1, g_virtio_gpu.framebuffer_host_mem, fb_size)) {
        virtio_gpu_log(VIRTIO_LOG_PREFIX_MAIN, "HATA: Resource attach basarisiz!");
        return false;
    }

    /* 4. Scanout 0'a Bagla */
    if (!virtio_gpu_display_set_scanout(&g_virtio_gpu, 0, 1, width, height)) {
        virtio_gpu_log(VIRTIO_LOG_PREFIX_MAIN, "HATA: Scanout baglanamadi!");
        return false;
    }

    /* 5. Ilk Flush */
    virtio_gpu_resource_transfer(&g_virtio_gpu, 1, 0, 0, width, height);
    virtio_gpu_resource_flush(&g_virtio_gpu, 1, 0, 0, width, height);

    g_virtio_gpu.initialized = true;
    virtio_gpu_log(VIRTIO_LOG_PREFIX_MAIN, "VirtIO GPU 1024x768x32 Modunda Basariyla Baslatildi!");
    return true;
}

void virtio_gpu_present(int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!g_virtio_gpu.initialized) return;

    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (w <= 0 || h <= 0) return;
    if (x + w > (int32_t)g_virtio_gpu.width) w = (int32_t)g_virtio_gpu.width - x;
    if (y + h > (int32_t)g_virtio_gpu.height) h = (int32_t)g_virtio_gpu.height - y;
    if (w <= 0 || h <= 0) return;

    virtio_gpu_resource_transfer(&g_virtio_gpu, g_virtio_gpu.primary_resource_id, x, y, w, h);
    virtio_gpu_resource_flush(&g_virtio_gpu, g_virtio_gpu.primary_resource_id, x, y, w, h);
}