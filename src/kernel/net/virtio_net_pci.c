#include <stdint.h>
#include "virtio_net.h"
#include "kernel/pci/pci.h"

extern void kserial_write(const char* str);

/* VirtIO-Net cihazini PCI veri yolunda tarar.
 * Bulursa BAR0'dan okunan I/O port adresini dondurur, bulamazsa -1 doner. */
int virtio_net_pci_probe(void) {
    for (uint16_t bus = 0; bus < 256; bus++) {
        for (uint8_t slot = 0; slot < 32; slot++) {
            uint32_t vendor_device = pci_read_config32((uint8_t)bus, slot, 0, 0x00);
            uint16_t vendor = vendor_device & 0xFFFF;
            uint16_t device = (vendor_device >> 16) & 0xFFFF;

            if (vendor == 0xFFFF) continue; /* bos slot */

            if (vendor == VIRTIO_VENDOR_ID &&
                (device == VIRTIO_NET_DEVICE_ID_LEGACY || device == VIRTIO_NET_DEVICE_ID_MODERN)) {

                uint32_t bar0 = pci_read_config32((uint8_t)bus, slot, 0, 0x10);
                if (bar0 & 1) {
                    kserial_write("[NET] VirtIO-Net PCI cihazi bulundu (I/O port modu).\r\n");
                    return (int)(bar0 & 0xFFFC);
                }
                kserial_write("[NET] VirtIO-Net bulundu ama MMIO modunda; bu surucu sadece legacy I/O portu destekliyor.\r\n");
                return -1;
            }
        }
    }
    return -1;
}
