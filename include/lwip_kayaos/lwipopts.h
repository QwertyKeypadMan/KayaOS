#ifndef LWIP_LWIPOPTS_H
#define LWIP_LWIPOPTS_H

/* KayaOS lwIP yapilandirmasi
 * -------------------------------------------------------------
 * NO_SYS=1: isletim sistemi/thread soyutlamasi yok. Ana kernel
 * dongusu periyodik olarak ethernetif_poll() ve sys_check_timeouts()
 * cagirarak lwIP'yi calistirir (cooperative/polling model). */

#define NO_SYS                     1
#define SYS_LIGHTWEIGHT_PROT       0   /* tek "thread" -- ek korumaya gerek yok */

/* ---- Bellek ---- */
#define MEM_ALIGNMENT              4
#define MEM_SIZE                   (64 * 1024)   /* lwip'in kendi statik yigini (heap) */

#define MEMP_NUM_PBUF              32
#define MEMP_NUM_TCP_PCB           8
#define MEMP_NUM_TCP_PCB_LISTEN    2
#define MEMP_NUM_TCP_SEG           32
#define MEMP_NUM_UDP_PCB           4
#define MEMP_NUM_SYS_TIMEOUT       10

#define PBUF_POOL_SIZE             16
#define PBUF_POOL_BUFSIZE          1600  /* ~Ethernet MTU + basliklar */

/* ---- Protokoller ---- */
#define LWIP_ARP                   1
#define LWIP_ICMP                  1
#define LWIP_RAW                   0
#define LWIP_UDP                   1
#define LWIP_TCP                   1
#define LWIP_DHCP                  0   /* su an icin statik IP (10.0.2.15) kullaniyoruz */
#define LWIP_AUTOIP                0
#define LWIP_IGMP                  0
#define LWIP_IPV6                  0

#define LWIP_DNS                   1
#define DNS_TABLE_SIZE              4
#define DNS_MAX_NAME_LENGTH        128

/* ---- TCP ayarlari ---- */
#define TCP_MSS                    1460
#define TCP_WND                    (4 * TCP_MSS)
#define TCP_SND_BUF                (4 * TCP_MSS)
#define TCP_SND_QUEUELEN           ((4 * (TCP_SND_BUF) + (TCP_MSS - 1)) / (TCP_MSS))

/* ---- API katmani ---- */
#define LWIP_NETCONN               0   /* netconn/sockets API kullanmiyoruz, raw API yeterli */
#define LWIP_SOCKET                0

/* ---- Checksum ---- */
/* Donanim/QEMU checksum offload varsayimi yok -- hepsini yazilimda hesapla/dogrula. */
#define CHECKSUM_GEN_IP            1
#define CHECKSUM_GEN_UDP           1
#define CHECKSUM_GEN_TCP           1
#define CHECKSUM_GEN_ICMP          1
#define CHECKSUM_CHECK_IP          1
#define CHECKSUM_CHECK_UDP         1
#define CHECKSUM_CHECK_TCP         1
#define CHECKSUM_CHECK_ICMP        1

/* ---- Istatistik / Hata Ayiklama ---- */
#define LWIP_STATS                 0
#define LWIP_STATS_DISPLAY         0
#define LWIP_DEBUG                 0

/* ---- Diger ---- */
#define LWIP_NETIF_HOSTNAME        0
#define LWIP_NETIF_STATUS_CALLBACK 0
#define LWIP_NETIF_LINK_CALLBACK   0
#define LWIP_TCPIP_TIMEOUT         1

#endif /* LWIP_LWIPOPTS_H */
