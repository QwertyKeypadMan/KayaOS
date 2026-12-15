/* KayaOS <-> lwIP Baglanti Katmani
 * ---------------------------------------------------------------
 * Bu dosya lwIP'nin ihtiyac duydugu platform fonksiyonlarini
 * (sys_now, LWIP_RAND, panik) ve virtio-net surucusune baglanan
 * netif ("network interface") surucusunu icerir.
 *
 * NO_SYS=1 modunda calisiyoruz: thread/RTOS yok, kernel'in ana
 * dongusu periyodik olarak kayaos_lwip_poll() cagirir. */

#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/timeouts.h"
#include "lwip/pbuf.h"
#include "lwip/ip4_addr.h"
#include "lwip/dns.h"
#include "netif/etharp.h"

#include "kernel/kstring.h"
#include "src/kernel/net/virtio_net.h"

#include <stdint.h>
#include <stdbool.h>

extern void kserial_write(const char *s);
extern void kernel_panic(const char *reason);

/* apic.c icinde tanimli, extern olarak burada da kullaniyoruz */
extern uint32_t apic_ticks_per_ms;

/* =====================================================================
 * LAPIC TABANLI SERBEST CALISAN (FREE-RUNNING) MS SAYACI
 * (sys_now() icin -- ayri bir kesme/IRQ gerektirmez, periyodik modda
 *  sayacin kendisi donanimsal olarak surekli geri sayar/yeniden yuklenir,
 *  biz sadece CCR'yi okuyup gecen suреyi hesapliyoruz.)
 * ===================================================================== */
#define LAPIC_BASE            0xFEE00000u
#define LAPIC_LVT_TIMER       0x320
#define LAPIC_TIMER_ICR       0x380
#define LAPIC_TIMER_CCR       0x390
#define LAPIC_TIMER_DIV       0x3E0
#define LVT_TIMER_MASKED      0x10000u
#define LVT_TIMER_PERIODIC    0x20000u
#define DIVIDER_16            0x03u
#define LWIP_TIMER_ICR_VALUE  0xFFFFFFFFu

static inline void lp_write(uint32_t off, uint32_t val) {
    *((volatile uint32_t *)(LAPIC_BASE + off)) = val;
}
static inline uint32_t lp_read(uint32_t off) {
    return *((volatile uint32_t *)(LAPIC_BASE + off));
}

static bool g_lwip_timer_ready = false;

static void kayaos_lwip_timer_init(void) {
    if (apic_ticks_per_ms == 0) {
        kserial_write("[lwIP] UYARI: APIC kalibre edilmemis, sys_now() 0 donecek.\r\n");
        g_lwip_timer_ready = false;
        return;
    }
    lp_write(LAPIC_TIMER_DIV, DIVIDER_16);
    lp_write(LAPIC_LVT_TIMER, LVT_TIMER_PERIODIC | LVT_TIMER_MASKED);
    lp_write(LAPIC_TIMER_ICR, LWIP_TIMER_ICR_VALUE);
    g_lwip_timer_ready = true;
}

u32_t sys_now(void) {
    if (!g_lwip_timer_ready) return 0;
    uint32_t ccr = lp_read(LAPIC_TIMER_CCR);
    uint32_t elapsed_ticks = LWIP_TIMER_ICR_VALUE - ccr;
    return elapsed_ticks / apic_ticks_per_ms;
}

u32_t sys_jiffies(void) {
    return sys_now();
}

/* =====================================================================
 * BASIT PRNG (gercek rastgelelik onemli degil, sadece baslangic
 * TCP sira numaralari ve efemeral portlar icin cesitlilik yeterli)
 * ===================================================================== */
static uint32_t g_rand_state = 0x2463A1B9u;

unsigned int kayaos_lwip_rand(void) {
    g_rand_state ^= g_rand_state << 13;
    g_rand_state ^= g_rand_state >> 17;
    g_rand_state ^= g_rand_state << 5;
    return g_rand_state;
}

void kayaos_lwip_panic(const char *msg, const char *file, int line) {
    (void)file; (void)line;
    kserial_write("[lwIP PANIC] ");
    kserial_write(msg);
    kserial_write("\r\n");
    kernel_panic(msg);
}

/* =====================================================================
 * NETIF SURUCUSU (virtio-net <-> lwIP koprusu)
 * ===================================================================== */
static struct netif g_kayaos_netif;
static bool g_netif_ready = false;

static uint32_t g_tx_count = 0;
static uint32_t g_rx_count = 0;

static void dbg_hex_lwip(uint32_t v) {
    const char hx[] = "0123456789ABCDEF";
    char buf[9];
    for (int i = 7; i >= 0; i--) buf[7 - i] = hx[(v >> (i * 4)) & 0xF];
    buf[8] = '\0';
    kserial_write(buf);
}

static err_t kayaos_low_level_output(struct netif *netif, struct pbuf *p) {
    (void)netif;
    static uint8_t tx_buf[1600];
    uint16_t total_len = 0;

    for (struct pbuf *q = p; q != NULL; q = q->next) {
        if ((size_t)(total_len + q->len) > sizeof(tx_buf)) {
            break; /* guvenlik siniri -- olmasi beklenmez (MTU 1500) */
        }
        k_memcpy(tx_buf + total_len, q->payload, q->len);
        total_len = (uint16_t)(total_len + q->len);
    }

    g_tx_count++;
    int send_result = virtio_net_send_packet(tx_buf, total_len);
    kserial_write("[LWIP-IO] GONDER #");
    dbg_hex_lwip(g_tx_count);
    kserial_write(" len=");
    dbg_hex_lwip(total_len);
    kserial_write(" sonuc=");
    dbg_hex_lwip((uint32_t)send_result);
    if (total_len >= 14) {
        kserial_write(" ethertype=");
        dbg_hex_lwip(((uint32_t)tx_buf[12] << 8) | tx_buf[13]);
    }
    if (total_len >= 34 && tx_buf[12] == 0x08 && tx_buf[13] == 0x00) {
        kserial_write(" ip_proto=");
        dbg_hex_lwip(tx_buf[23]);
        kserial_write(" dst_ip=");
        dbg_hex_lwip(tx_buf[30]); kserial_write(".");
        dbg_hex_lwip(tx_buf[31]); kserial_write(".");
        dbg_hex_lwip(tx_buf[32]); kserial_write(".");
        dbg_hex_lwip(tx_buf[33]);
    }
    kserial_write("\r\n");

    if (send_result < 0) {
        return ERR_IF;
    }
    return ERR_OK;
}

static err_t kayaos_netif_init(struct netif *netif) {
    netif->linkoutput = kayaos_low_level_output;
    netif->output = etharp_output;
    netif->mtu = 1500;
    netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_LINK_UP;

    netif->hwaddr_len = 6;
    virtio_net_get_mac(netif->hwaddr);

    netif->name[0] = 'k';
    netif->name[1] = 'y';

    return ERR_OK;
}

/* Kernel acilisinda BIR KEZ cagrilir. */
void kayaos_lwip_init(void) {
    kayaos_lwip_timer_init();

    lwip_init();

    ip4_addr_t ipaddr, netmask, gw;
    IP4_ADDR(&ipaddr, 10, 0, 2, 15);
    IP4_ADDR(&netmask, 255, 255, 255, 0);
    IP4_ADDR(&gw, 10, 0, 2, 2);

    netif_add(&g_kayaos_netif, &ipaddr, &netmask, &gw, NULL,
              kayaos_netif_init, netif_input);
    netif_set_default(&g_kayaos_netif);
    netif_set_up(&g_kayaos_netif);
    netif_set_link_up(&g_kayaos_netif);

    /* QEMU kullanici-modu agi (slirp) varsayilan DNS sunucusu: 10.0.2.3
     * (gateway'den (10.0.2.2) farkli bir adres!). DNS sunucusu ayarlanmadan
     * dns_gethostbyname() sorguyu kime gonderecegini bilemez ve basarisiz olur. */
    ip_addr_t dns_server;
    IP4_ADDR(&dns_server, 10, 0, 2, 3);
    dns_setserver(0, &dns_server);

    g_netif_ready = true;
    kserial_write("[lwIP] Baslatildi. IP: 10.0.2.15\r\n");
}

/* Ana kernel dongusunde HER turda cagrilmasi gereken yoklama fonksiyonu:
 * gelen ham Ethernet cercevelerini lwIP'ye besler ve lwIP'nin ic
 * zamanlayicilarini (retransmisyon vb.) tetikler. */
void kayaos_lwip_poll(void) {
    if (!g_netif_ready) return;

    static uint8_t rx_buf[1600];

    for (;;) {
        int len = virtio_net_receive_packet(rx_buf, sizeof(rx_buf));
        if (len <= 0) break;

        g_rx_count++;
        kserial_write("[LWIP-IO] ALINDI #");
        dbg_hex_lwip(g_rx_count);
        kserial_write(" len=");
        dbg_hex_lwip((uint32_t)len);
        if (len >= 14) {
            kserial_write(" ethertype=");
            dbg_hex_lwip(((uint32_t)rx_buf[12] << 8) | rx_buf[13]);
        }
        if (len >= 34 && rx_buf[12] == 0x08 && rx_buf[13] == 0x00) {
            kserial_write(" ip_proto=");
            dbg_hex_lwip(rx_buf[23]);
            kserial_write(" src_ip=");
            dbg_hex_lwip(rx_buf[26]); kserial_write(".");
            dbg_hex_lwip(rx_buf[27]); kserial_write(".");
            dbg_hex_lwip(rx_buf[28]); kserial_write(".");
            dbg_hex_lwip(rx_buf[29]);
        }
        kserial_write("\r\n");

        struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)len, PBUF_POOL);
        if (p != NULL) {
            pbuf_take(p, rx_buf, (u16_t)len);
            err_t input_err = g_kayaos_netif.input(p, &g_kayaos_netif);
            if (input_err != ERR_OK) {
                kserial_write("[LWIP-IO] netif->input HATA verdi: ");
                dbg_hex_lwip((uint32_t)input_err);
                kserial_write("\r\n");
                pbuf_free(p);
            }
        } else {
            kserial_write("[LWIP-IO] pbuf_alloc basarisiz oldu!\r\n");
        }
    }

    sys_check_timeouts();
}
