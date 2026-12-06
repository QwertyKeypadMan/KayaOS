#include "virtio_gpu.h"
#include "virtio_gpu_debug.h"
#include "kernel/io.h"

bool virtio_gpu_queue_setup(virtio_gpu_device_t *dev, uint16_t queue_index, virtqueue_t *vq) {
    if (!dev || !vq || queue_index >= VIRTIO_GPU_MAX_QUEUES) return false;

    /* Descriptor tablosunu ve ring yapılarını sıfırla */
    for (int i = 0; i < VIRTIO_GPU_QUEUE_SIZE; i++) {
        vq->desc[i].addr = 0;
        vq->desc[i].len = 0;
        vq->desc[i].flags = 0;
        vq->desc[i].next = 0;
    }
    vq->avail.flags = 0;
    vq->avail.idx = 0;
    vq->used.flags = 0;
    vq->used.idx = 0;

    if (!dev->is_mmio && dev->io_base) {
        /* Legacy VirtIO PCI Queue Ayarları */
        outw(dev->io_base + 0x0E, queue_index); // Queue Select
        uint16_t qsize = inw(dev->io_base + 0x0C); // Queue Size
        if (qsize == 0) {
            virtio_gpu_log(VIRTIO_LOG_PREFIX_VQ, "HATA: Kuyruk %d aygıt tarafından desteklenmiyor!", queue_index);
            return false;
        }

        /* 4KB Sayfa Numarası (PFN) olarak donanıma bildir */
        uint32_t pfn = ((uint32_t)(uintptr_t)vq) / 4096;
        outl(dev->io_base + 0x08, pfn);
    }

    virtio_gpu_log(VIRTIO_LOG_PREFIX_VQ, "VirtQueue %d basariyla kuruldu (Adres: 0x%x)", queue_index, (uintptr_t)vq);
    return true;
}

void virtio_gpu_queue_send_cmd(virtio_gpu_device_t *dev, void *cmd, uint32_t cmd_size, void *resp, uint32_t resp_size) {
    if (!dev || !dev->vq_control || !cmd || !resp) return;

    virtqueue_t *vq = dev->vq_control;

    /* Descriptor 0: Giden Komut (Host Read-Only) */
    vq->desc[0].addr = (uint64_t)(uintptr_t)cmd;
    vq->desc[0].len = cmd_size;
    vq->desc[0].flags = VIRTQ_DESC_F_NEXT;
    vq->desc[0].next = 1;

    /* Descriptor 1: Gelen Yanıt (Host Write-Only) */
    vq->desc[1].addr = (uint64_t)(uintptr_t)resp;
    vq->desc[1].len = resp_size;
    vq->desc[1].flags = VIRTQ_DESC_F_WRITE;
    vq->desc[1].next = 0;

    /* Avail Ring'e ekle */
    uint16_t avail_slot = vq->avail.idx % VIRTIO_GPU_QUEUE_SIZE;
    vq->avail.ring[avail_slot] = 0;
    
    __asm__ __volatile__("" : : : "memory");
    vq->avail.idx++;

    /* Cihaza Bildir (Doorbell) */
    if (!dev->is_mmio && dev->io_base) {
        outw(dev->io_base + 0x10, VIRTIO_GPU_QUEUE_CONTROL);
    }

    /* Yanıtın gelmesini bekle (Poll with timeout) */
    uint16_t last_used = dev->last_used_ctrl_idx;
    uint32_t timeout = 500000;
    while (vq->used.idx == last_used && --timeout > 0) {
        __asm__ __volatile__("pause");
    }
    dev->last_used_ctrl_idx = vq->used.idx;
}