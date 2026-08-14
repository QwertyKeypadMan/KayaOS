#include <stdbool.h>
#include "kernel/net_init.h"
#include "virtio_net.h"

extern void kserial_write(const char* str);
extern int virtio_net_pci_probe(void);
extern void kayaos_lwip_init(void);
extern void kayaos_lwip_poll(void);

static bool g_net_ready = false;

void net_init(void) {
    int io_base = virtio_net_pci_probe();
    if (io_base < 0) {
        kserial_write("[NET] Uyumlu bir ag karti bulunamadi, ag yigini devre disi kalacak.\r\n");
        return;
    }

    virtio_net_init((uint16_t)io_base);
    kayaos_lwip_init();

    g_net_ready = true;
    kserial_write("[NET] Ag yigini (lwIP) hazir.\r\n");
}

void net_poll(void) {
    if (!g_net_ready) return;
    kayaos_lwip_poll();
}
