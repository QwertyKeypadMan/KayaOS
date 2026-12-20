/* ============================================================================
 * KayaOS - ktls.c: mbedTLS uzerine kurulu HTTPS istemci katmani
 * ============================================================================
 * kbrowser.c'nin http_get_raw() fonksiyonuna paralel calisan https_get_raw()
 * fonksiyonunu saglar. Platform glue (entropy, ms_time) ve BIO (k_send/
 * k_recv uzerine) burada tanimlanir.
 *
 * GUVENLIK NOTU (entropy fallback): RDRAND CPU komutu mevcut degilse
 * (QEMU'nun bazi varsayilan CPU modellerinde kapali olabilir), yazilim
 * tabanli bir yedek entropy kaynagina dusulur. Bu yedek KRIPTOGRAFIK
 * OLARAK GUCLU DEGILDIR -- hobi isletim sistemi baglaminda kabul edilebilir
 * bir baslangic ama gercek/hassas kullanim icin RDRAND'in QEMU'da acik
 * olmasi (`-cpu qemu64,+rdrand` veya `-cpu host`) siddetle onerilir.
 * ============================================================================ */

#include "kernel/ca_bundle.h"
#include "kernel/rtc.h"
#include "kernel/kstring.h"
#include "kernel/io.h"
#include "src/kernel/net/socket.h"

#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/error.h"
#include "mbedtls/platform_time.h"

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <time.h>
#include <sys/time.h>

extern void apic_delay_ms(uint32_t ms);
extern void kserial_write(const char *s);
extern void kserial_write_dec(uint32_t value);
extern size_t k_strlcat(char *dest, const char *src, size_t size);
extern int gettimeofday(struct timeval *tv, void *tz);

/* ===================== time() -- gettimeofday() uzerine, garanti calisir ===================== */
/* mbedTLS (MBEDTLS_HAVE_TIME acikken) X.509 sertifika tarih kontrolu icin
 * standart time() fonksiyonunu dogrudan cagiriyor. Bu Newlib derlemesinde
 * time()'in kendisi linke girmiyordu (sebebi tam netlesmedi), o yuzden
 * zaten calisan gettimeofday() (syscalls.c, RTC tabanli) uzerine kendi
 * garanti-calisan implementasyonumuzu koyuyoruz. */
time_t time(time_t *tloc) {
    struct timeval tv;
    if (gettimeofday(&tv, NULL) != 0) {
        if (tloc) *tloc = 0;
        return 0;
    }
    if (tloc) *tloc = tv.tv_sec;
    return tv.tv_sec;
}

/* ===================== mbedtls_ms_time() -- RDTSC tabanli, PIT kalibreli ===================== */
/* g_ticks_ms (apic.c) su an hicbir yerde artirilmiyor (henuz bir IRQ
 * handler'a baglanmamis) -- ona guvenmek yerine kendi basina, kesme
 * gerektirmeyen bir RDTSC kalibrasyonu kullaniyoruz. Boylece IDT/ISR
 * tarafina hic dokunmadan guvenilir bir ms sayaci elde ediyoruz. */

static uint64_t g_tsc_calib_start = 0;
static uint64_t g_tsc_per_ms = 0;
static bool     g_tsc_calibrated = false;

static inline uint64_t ktls_rdtsc(void) {
    uint32_t lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

/* PIT Kanal 2 ile tam 10ms bekleten yardimci (apic.c'deki pit_wait_10ms'in
 * bagimsiz bir kopyasi -- apic.c'ye dokunmamak icin kasitli olarak
 * tekrarlandi, iki dosya da ayni, kanitlanmis teknigi kullaniyor). */
static void ktls_pit_wait_10ms(void) {
    uint16_t count = 11931; /* 1193180 Hz / 100 */
    uint8_t port61 = inb(0x61);
    outb(0x61, (port61 & 0xFD) | 0x01);
    outb(0x43, 0xB0);
    outb(0x42, (uint8_t)(count & 0xFF));
    outb(0x42, (uint8_t)((count >> 8) & 0xFF));
    while ((inb(0x61) & 0x20) == 0) {
        __asm__ __volatile__("pause");
    }
    outb(0x61, port61);
}

static void ktls_calibrate_tsc(void) {
    if (g_tsc_calibrated) return;

    uint64_t start = ktls_rdtsc();
    ktls_pit_wait_10ms();
    uint64_t end = ktls_rdtsc();

    uint64_t ticks_in_10ms = end - start;
    g_tsc_per_ms = ticks_in_10ms / 10;
    if (g_tsc_per_ms == 0) g_tsc_per_ms = 1; /* sifira bolme koruma */

    g_tsc_calib_start = end;
    g_tsc_calibrated = true;
}

mbedtls_time_t mbedtls_ms_time(void) {
    if (!g_tsc_calibrated) {
        ktls_calibrate_tsc();
    }
    uint64_t now = ktls_rdtsc();
    uint64_t elapsed_ticks = now - g_tsc_calib_start;
    return (mbedtls_time_t)(elapsed_ticks / g_tsc_per_ms);
}

/* ===================== mbedtls_hardware_poll() -- entropy kaynagi ===================== */

static bool ktls_has_rdrand(void) {
    uint32_t eax, ebx, ecx, edx;
    __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1));
    (void)eax; (void)ebx; (void)edx;
    return (ecx & (1u << 30)) != 0;
}

static bool ktls_rdrand32(uint32_t *out) {
    uint8_t ok = 0;
    for (int retry = 0; retry < 10; retry++) {
        __asm__ __volatile__("rdrand %0; setc %1" : "=r"(*out), "=qm"(ok));
        if (ok) return true;
    }
    return false;
}

/* RDRAND yoksa dusulen yazilim yedegi -- kriptografik olarak GUCLU
 * DEGILDIR (dosya basindaki notu oku). RDTSC'nin dusuk-anlamli
 * bitlerini (donanim/emulasyon zamanlama sapmasi) ve RTC saatini
 * xorshift benzeri bir havuzla karistirir. */
static uint32_t g_entropy_pool = 0;
static bool     g_entropy_pool_seeded = false;

static uint32_t ktls_xorshift32(uint32_t x) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

static void ktls_seed_fallback_pool(void) {
    rtc_time_t t;
    rtc_get_time(&t);
    uint32_t seed = ((uint32_t)t.year << 20) ^ ((uint32_t)t.month << 16) ^
                     ((uint32_t)t.day << 11) ^ ((uint32_t)t.hour << 6) ^
                     ((uint32_t)t.minute << 3) ^ (uint32_t)t.second;
    seed ^= (uint32_t)ktls_rdtsc();
    if (seed == 0) seed = 0xA5A5A5A5u; /* xorshift sifirda kilitlenir, koru */
    g_entropy_pool = seed;
    g_entropy_pool_seeded = true;
}

static uint32_t ktls_fallback_rand32(void) {
    if (!g_entropy_pool_seeded) ktls_seed_fallback_pool();
    /* Her cagrida RDTSC'nin dusuk bitlerini de karistirmaya katarak
     * ardisik cagrilarin ayni degeri uretmesini oncelikle engelliyoruz. */
    g_entropy_pool ^= (uint32_t)ktls_rdtsc();
    g_entropy_pool = ktls_xorshift32(g_entropy_pool);
    return g_entropy_pool;
}

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen) {
    (void)data;
    static bool rdrand_checked = false;
    static bool rdrand_available = false;

    if (!rdrand_checked) {
        rdrand_available = ktls_has_rdrand();
        rdrand_checked = true;
        kserial_write("[KTLS] Entropy kaynagi: ");
        kserial_write(rdrand_available ? "RDRAND (donanim)\n" : "yazilim yedegi (RDRAND yok -- guclu degil, bkz. ktls.c notu)\n");
    }

    size_t produced = 0;
    while (produced < len) {
        uint32_t word;
        bool got = false;

        if (rdrand_available) {
            got = ktls_rdrand32(&word);
        }
        if (!got) {
            word = ktls_fallback_rand32();
        }

        size_t chunk = (len - produced < 4) ? (len - produced) : 4;
        for (size_t i = 0; i < chunk; i++) {
            output[produced + i] = (unsigned char)(word >> (8 * i));
        }
        produced += chunk;
    }

    if (olen) *olen = produced;
    return 0;
}

/* ===================== BIO: k_send/k_recv uzerine mbedTLS koprusu ===================== */

static int ktls_bio_send(void *ctx, const unsigned char *buf, size_t len) {
    int sockfd = (int)(intptr_t)ctx;
    int ret = k_send(sockfd, buf, len, 0);
    /* MBEDTLS_ERR_NET_* kodlari net_sockets.h'da tanimli (MBEDTLS_NET_C
     * kapali oldugu icin bize acik degil) -- kendi BIO'muzda herhangi bir
     * negatif "fatal hata" kodu kullanmak yeterli, mbedTLS sadece WANT_READ/
     * WANT_WRITE'i ozel isliyor, digerlerini oldugu gibi yukari tasiyor. */
    if (ret < 0) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    if (ret == 0 && len != 0) return MBEDTLS_ERR_SSL_WANT_WRITE;
    return ret;
}

static int ktls_bio_recv(void *ctx, unsigned char *buf, size_t len) {
    int sockfd = (int)(intptr_t)ctx;
    int ret = k_recv(sockfd, buf, len, 0);
    if (ret < 0) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    if (ret == 0) return MBEDTLS_ERR_SSL_WANT_READ;
    return ret;
}

/* ===================== Kalici TLS altyapisi (bir kere kurulur, tekrar kullanilir) ===================== */

static mbedtls_entropy_context  g_entropy;
static mbedtls_ctr_drbg_context g_ctr_drbg;
static mbedtls_x509_crt         g_cacert;
static bool                     g_ktls_ready = false;

/* kbrowser_init() gibi bir yerden kernel baslangicinda BIR KEZ cagrilmali. */
bool ktls_init(void) {
    if (g_ktls_ready) return true;

    mbedtls_entropy_init(&g_entropy);
    mbedtls_ctr_drbg_init(&g_ctr_drbg);
    mbedtls_x509_crt_init(&g_cacert);

    static const unsigned char pers[] = "kayaos_ktls";
    int ret = mbedtls_ctr_drbg_seed(&g_ctr_drbg, mbedtls_entropy_func, &g_entropy,
                                     pers, sizeof(pers) - 1);
    if (ret != 0) {
        kserial_write("[KTLS] ctr_drbg_seed basarisiz\n");
        return false;
    }

    ret = mbedtls_x509_crt_parse(&g_cacert, ca_bundle_pem, ca_bundle_pem_len);
    if (ret < 0) {
        kserial_write("[KTLS] CA bundle ayristirma basarisiz\n");
        return false;
    }
    if (ret > 0) {
        kserial_write("[KTLS] CA bundle icinde ");
        kserial_write_dec((uint32_t)ret);
        kserial_write(" sertifika ayristirilamadi (yine de devam ediliyor)\n");
    }

    g_ktls_ready = true;
    kserial_write("[KTLS] TLS altyapisi hazir.\n");
    return true;
}

/* ===================== https_get_raw -- http_get_raw'a paralel ===================== */
/* http_get_raw ile AYNI imza/davranis: basari -> alinan bayt sayisi,
 * hata -> -1. out_buf'a HTTP yaniti (header+govde) coz ulmus olarak yazilir
 * (TLS katmani seffaf -- caller icin http_get_raw'dan farksiz gorunur). */
int https_get_raw(const uint8_t ip_bytes[4], int port, const char *path,
                   const char *host_header, uint8_t *out_buf, size_t out_buf_size) {
    if (!g_ktls_ready) {
        if (!ktls_init()) return -1;
    }

    int sock = k_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0) return -1;

    struct sockaddr_in dest_addr;
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = (uint16_t)(((port & 0xFF) << 8) | ((port >> 8) & 0xFF));
    dest_addr.sin_addr.s_addr = ((uint32_t)ip_bytes[0]) |
                                 ((uint32_t)ip_bytes[1] << 8)  |
                                 ((uint32_t)ip_bytes[2] << 16) |
                                 ((uint32_t)ip_bytes[3] << 24);

    if (k_connect(sock, (struct sockaddr *)&dest_addr, sizeof(dest_addr)) != 0) {
        k_close_socket(sock);
        return -1;
    }

    mbedtls_ssl_context ssl;
    mbedtls_ssl_config  conf;
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);

    int ret = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                           MBEDTLS_SSL_TRANSPORT_STREAM,
                                           MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) goto fail_ssl;

    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&conf, &g_cacert, NULL);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &g_ctr_drbg);

    ret = mbedtls_ssl_setup(&ssl, &conf);
    if (ret != 0) goto fail_ssl;

    ret = mbedtls_ssl_set_hostname(&ssl, host_header);
    if (ret != 0) goto fail_ssl;

    mbedtls_ssl_set_bio(&ssl, (void *)(intptr_t)sock, ktls_bio_send, ktls_bio_recv, NULL);

    /* ---- El sikisma (handshake) -- WANT_READ/WANT_WRITE'da tekrar dener ---- */
    for (int tries = 0; tries < 500; tries++) {
        ret = mbedtls_ssl_handshake(&ssl);
        if (ret == 0) break;
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
            goto fail_handshake;
        }
        apic_delay_ms(10);
    }
    if (ret != 0) goto fail_handshake;

    /* ---- Sertifika dogrulama sonucunu kontrol et (VERIFY_REQUIRED zaten
     * handshake'i basarisiz kilar ama acik kontrol ekstra netlik saglar) ---- */
    uint32_t verify_flags = mbedtls_ssl_get_verify_result(&ssl);
    if (verify_flags != 0) {
        kserial_write("[KTLS] Sertifika dogrulama basarisiz\n");
        goto fail_handshake;
    }

    /* ---- HTTP istegini TLS uzerinden gonder ---- */
    char request[1024];
    k_strlcpy(request, "GET ", sizeof(request));
    k_strlcat(request, path, sizeof(request));
    k_strlcat(request, " HTTP/1.1\r\nHost: ", sizeof(request));
    k_strlcat(request, host_header, sizeof(request));
    k_strlcat(request, "\r\nUser-Agent: KayaOS-Browser/2.0\r\n"
                       "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,"
                       "image/avif,image/webp,image/apng,image/*,*/*;q=0.8\r\n"
                       "Accept-Encoding: gzip, deflate\r\n"
                       "Connection: close\r\n\r\n", sizeof(request));

    size_t req_len = k_strlen(request);
    size_t sent = 0;
    while (sent < req_len) {
        ret = mbedtls_ssl_write(&ssl, (const unsigned char *)request + sent, req_len - sent);
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            apic_delay_ms(10);
            continue;
        }
        if (ret < 0) goto fail_handshake;
        sent += (size_t)ret;
    }

    /* ---- Yaniti oku (TLS katmani coz ulmus duz metin HTTP olarak) ---- */
    int total = 0;
    int empty_tries = 0;
    for (int tries = 0; tries < 500; tries++) {
        ret = mbedtls_ssl_read(&ssl, out_buf + total, out_buf_size - 1 - (size_t)total);
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            empty_tries++;
            if (total > 0 && empty_tries > 30) break;
            apic_delay_ms(10);
            continue;
        }
        if (ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || ret == 0) {
            break; /* karsi taraf duzgunce kapatti */
        }
        if (ret < 0) break; /* baska bir hata -- ne aldiysak onunla devam */

        total += ret;
        empty_tries = 0;
        if ((size_t)total >= out_buf_size - 1) break;
    }

    out_buf[total] = '\0';

    mbedtls_ssl_close_notify(&ssl);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    k_close_socket(sock);
    return total;

fail_handshake:
    mbedtls_ssl_free(&ssl);
fail_ssl:
    mbedtls_ssl_config_free(&conf);
    k_close_socket(sock);
    return -1;
}