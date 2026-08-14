#ifndef KERNEL_NET_INIT_H
#define KERNEL_NET_INIT_H

/* Ag yiginini (virtio-net + ethernet + arp + ipv4 + tcp) baslatir.
 * PCI uzerinde uyumlu bir virtio-net cihazi bulamazsa sessizce devre disi kalir. */
void net_init(void);

/* Ana kernel donguesunde HER turda cagrilmasi gereken, gelen paketleri
 * isleyen yoklama (polling) fonksiyonu. */
void net_poll(void);

#endif /* KERNEL_NET_INIT_H */
