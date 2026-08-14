/* k_socket/k_connect/k_send/k_recv -- lwIP raw TCP API uzerine kurulu
 * "engellemeli (blocking)" tarzda bir cephe (facade).
 *
 * lwIP'nin raw API'si tamamen callback tabanli/asenkron calisir. Bu dosya,
 * eski socket.c'nin disariya sundugu ayni basit (blocking-style) arayuzu
 * korumak icin callback'leri bir durum makinesine yazip, cagiran tarafta
 * kayaos_lwip_poll() + apic_delay_ms() ile bekleyen kucuk bir sarmalayici
 * saglar -- boylece kbrowser.c ve kterm.c hic degismeden calismaya devam
 * eder. */

#include "socket.h"
#include "kernel/kstring.h"
#include "kernel/apic.h"

#include "lwip/tcp.h"
#include "lwip/dns.h"
#include "lwip/ip4_addr.h"

#include <stdbool.h>

extern void kayaos_lwip_poll(void);

#define MAX_SOCKETS      16
#define SOCK_RX_BUF_SIZE 16384

typedef enum {
    SOCK_STATE_FREE,
    SOCK_STATE_CREATED,
    SOCK_STATE_CONNECTING,
    SOCK_STATE_CONNECTED,
    SOCK_STATE_PEER_CLOSED, /* karsi taraf FIN gonderdi, kalan veri okunabilir */
    SOCK_STATE_ERROR
} kaya_sock_state_t;

typedef struct {
    int id;
    int type;
    kaya_sock_state_t state;
    struct tcp_pcb *pcb;

    uint8_t  rx_buffer[SOCK_RX_BUF_SIZE];
    uint16_t rx_head;
    uint16_t rx_tail;
} kaya_socket_t;

static kaya_socket_t g_sockets[MAX_SOCKETS];

/* =====================================================================
 * lwIP RAW TCP GERI CAGIRMALARI (CALLBACKS)
 * ===================================================================== */

static void sock_rx_push(kaya_socket_t *sock, const uint8_t *data, uint16_t len) {
    for (uint16_t i = 0; i < len; i++) {
        if (sock->rx_head < SOCK_RX_BUF_SIZE) {
            sock->rx_buffer[sock->rx_head++] = data[i];
        } else {
            break; /* tampon dolu -- fazlasi (nadir durumda) dusurulur */
        }
    }
}

static err_t sock_on_recv(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err) {
    kaya_socket_t *sock = (kaya_socket_t *)arg;

    if (err != ERR_OK) {
        if (p != NULL) pbuf_free(p);
        sock->state = SOCK_STATE_ERROR;
        return ERR_OK;
    }

    if (p == NULL) {
        /* Karsi taraf baglantiyi kapatti (FIN). */
        sock->state = SOCK_STATE_PEER_CLOSED;
        tcp_close(tpcb);
        sock->pcb = NULL;
        return ERR_OK;
    }

    for (struct pbuf *q = p; q != NULL; q = q->next) {
        sock_rx_push(sock, (const uint8_t *)q->payload, q->len);
    }
    tcp_recved(tpcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static void sock_on_err(void *arg, err_t err) {
    (void)err;
    kaya_socket_t *sock = (kaya_socket_t *)arg;
    /* lwIP bu geri cagirma tetiklendiginde pcb'yi KENDISI serbest birakir,
     * bir daha ona dokunmamak gerekir. */
    sock->pcb = NULL;
    sock->state = SOCK_STATE_ERROR;
}

static err_t sock_on_connected(void *arg, struct tcp_pcb *tpcb, err_t err) {
    (void)tpcb;
    kaya_socket_t *sock = (kaya_socket_t *)arg;
    sock->state = (err == ERR_OK) ? SOCK_STATE_CONNECTED : SOCK_STATE_ERROR;
    return ERR_OK;
}

/* =====================================================================
 * DISARIYA BAKAN (BLOCKING-STYLE) SOCKET API
 * ===================================================================== */

int k_socket(int domain, int type, int protocol) {
    (void)protocol;
    if (domain != AF_INET) return -1;

    for (int i = 0; i < MAX_SOCKETS; i++) {
        if (g_sockets[i].state == SOCK_STATE_FREE) {
            kaya_socket_t *sock = &g_sockets[i];

            if (type == SOCK_STREAM) {
                sock->pcb = tcp_new();
                if (sock->pcb == NULL) return -1;
                tcp_arg(sock->pcb, sock);
                tcp_recv(sock->pcb, sock_on_recv);
                tcp_err(sock->pcb, sock_on_err);
            } else {
                sock->pcb = NULL; /* SOCK_DGRAM su an desteklenmiyor */
            }

            sock->id = i + 1;
            sock->type = type;
            sock->state = SOCK_STATE_CREATED;
            sock->rx_head = 0;
            sock->rx_tail = 0;
            return sock->id;
        }
    }
    return -1;
}

int k_connect(int sockfd, const struct sockaddr *addr, uint32_t addrlen) {
    (void)addrlen;
    if (sockfd <= 0 || sockfd > MAX_SOCKETS) return -1;

    kaya_socket_t *sock = &g_sockets[sockfd - 1];
    if (sock->state != SOCK_STATE_CREATED || sock->pcb == NULL) return -1;

    const struct sockaddr_in *in_addr = (const struct sockaddr_in *)addr;
    uint32_t ip_raw = in_addr->sin_addr.s_addr; /* zaten host-order 4 bayt olarak geliyor */
    uint16_t port = (uint16_t)(((in_addr->sin_port & 0xFF) << 8) | ((in_addr->sin_port >> 8) & 0xFF));

    ip_addr_t dest;
    IP4_ADDR(&dest, (ip_raw) & 0xFF, (ip_raw >> 8) & 0xFF, (ip_raw >> 16) & 0xFF, (ip_raw >> 24) & 0xFF);

    sock->state = SOCK_STATE_CONNECTING;
    tcp_sent(sock->pcb, NULL);

    if (tcp_connect(sock->pcb, &dest, port, sock_on_connected) != ERR_OK) {
        sock->state = SOCK_STATE_ERROR;
        return -1;
    }

    /* Baglanti tamamlanana kadar (SYN/SYN-ACK/ACK) agi yokla -- basit
     * engellemeli (blocking) bekleme, ~5 saniye zaman asimi. */
    for (int tries = 0; tries < 500; tries++) {
        kayaos_lwip_poll();
        if (sock->state == SOCK_STATE_CONNECTED) return 0;
        if (sock->state == SOCK_STATE_ERROR) return -1;
        apic_delay_ms(10);
    }

    /* Zaman asimi: bekleyen baglantiyi iptal et */
    if (sock->pcb != NULL) {
        tcp_abort(sock->pcb);
        sock->pcb = NULL;
    }
    sock->state = SOCK_STATE_ERROR;
    return -1;
}

int k_send(int sockfd, const void *buf, size_t len, int flags) {
    (void)flags;
    if (sockfd <= 0 || sockfd > MAX_SOCKETS) return -1;

    kaya_socket_t *sock = &g_sockets[sockfd - 1];
    if (sock->state != SOCK_STATE_CONNECTED || sock->pcb == NULL) return -1;

    uint16_t avail = tcp_sndbuf(sock->pcb);
    size_t to_send = (len < avail) ? len : avail;
    if (to_send == 0) return 0;

    if (tcp_write(sock->pcb, buf, (u16_t)to_send, TCP_WRITE_FLAG_COPY) != ERR_OK) {
        return -1;
    }
    tcp_output(sock->pcb);

    /* Cikis kuyruguna itmek icin bir kac yoklama */
    for (int i = 0; i < 5; i++) kayaos_lwip_poll();

    return (int)to_send;
}

int k_recv(int sockfd, void *buf, size_t len, int flags) {
    (void)flags;
    if (sockfd <= 0 || sockfd > MAX_SOCKETS) return -1;

    kaya_socket_t *sock = &g_sockets[sockfd - 1];
    if (sock->state != SOCK_STATE_CONNECTED && sock->state != SOCK_STATE_PEER_CLOSED) return -1;

    kayaos_lwip_poll();

    uint16_t available = sock->rx_head - sock->rx_tail;
    if (available == 0) return 0;

    size_t to_read = (len < available) ? len : available;
    k_memcpy(buf, sock->rx_buffer + sock->rx_tail, to_read);
    sock->rx_tail = (uint16_t)(sock->rx_tail + to_read);

    if (sock->rx_tail == sock->rx_head) {
        sock->rx_head = 0;
        sock->rx_tail = 0;
    }

    return (int)to_read;
}

int k_close_socket(int sockfd) {
    if (sockfd <= 0 || sockfd > MAX_SOCKETS) return -1;

    kaya_socket_t *sock = &g_sockets[sockfd - 1];
    if (sock->pcb != NULL) {
        tcp_arg(sock->pcb, NULL);
        tcp_recv(sock->pcb, NULL);
        tcp_err(sock->pcb, NULL);
        tcp_close(sock->pcb);
        sock->pcb = NULL;
    }
    sock->state = SOCK_STATE_FREE;
    return 0;
}

/* =====================================================================
 * DNS COZUMLEME (lwIP istemcisi uzerinden)
 * ===================================================================== */

static volatile bool g_dns_done = false;
static ip_addr_t g_dns_result;
static volatile bool g_dns_ok = false;

static void dns_found_cb(const char *name, const ip_addr_t *ipaddr, void *arg) {
    (void)name; (void)arg;
    if (ipaddr != NULL) {
        g_dns_result = *ipaddr;
        g_dns_ok = true;
    }
    g_dns_done = true;
}

extern void kserial_write(const char *s);
static void dbg_hex_socket(uint32_t v) {
    const char hx[] = "0123456789ABCDEF";
    char buf[9];
    for (int i = 7; i >= 0; i--) buf[7 - i] = hx[(v >> (i * 4)) & 0xF];
    buf[8] = '\0';
    kserial_write(buf);
}

int k_resolve_hostname(const char *hostname, uint8_t out_ip[4]) {
    ip_addr_t addr;

    g_dns_done = false;
    g_dns_ok = false;

    kserial_write("[DNS-DBG] cozumleniyor: ");
    kserial_write(hostname);
    kserial_write("\r\n");

    err_t err = dns_gethostbyname(hostname, &addr, dns_found_cb, NULL);

    kserial_write("[DNS-DBG] dns_gethostbyname donus kodu (err_t, hex): ");
    dbg_hex_socket((uint32_t)err);
    kserial_write("\r\n");

    if (err == ERR_OK) {
        /* zaten onbellekte vardi, hemen sonuclandi */
        g_dns_result = addr;
        g_dns_ok = true;
        g_dns_done = true;
    } else if (err != ERR_INPROGRESS) {
        return -1;
    }

    for (int tries = 0; tries < 500 && !g_dns_done; tries++) {
        kayaos_lwip_poll();
        apic_delay_ms(10);
    }

    kserial_write("[DNS-DBG] g_dns_done=");
    kserial_write(g_dns_done ? "1" : "0");
    kserial_write(" g_dns_ok=");
    kserial_write(g_dns_ok ? "1" : "0");
    kserial_write("\r\n");

    if (!g_dns_ok) return -1;

    uint32_t raw = ip4_addr_get_u32(ip_2_ip4(&g_dns_result));
    out_ip[0] = (uint8_t)(raw & 0xFF);
    out_ip[1] = (uint8_t)((raw >> 8) & 0xFF);
    out_ip[2] = (uint8_t)((raw >> 16) & 0xFF);
    out_ip[3] = (uint8_t)((raw >> 24) & 0xFF);
    return 0;
}
