/*
 * kbrowser.c - KayaOS tarayici: ag + gezinme + GUI katmani
 * ---------------------------------------------------------------------
 * HTML/CSS motoru src/kernel/kbrowser/ altindaki modullerde:
 *   kb_html.c   : HTML tokenizer/DOM, CSS cascade, stil hesabi
 *   kb_layout.c : kutu modeli, satir akisi, tablo, display list
 *   kb_image.c  : PNG/BMP/JPEG/ICO cozumleme, olcekli RGBA blit
 * Bu dosya HTTP(S) getirme, gzip/deflate + chunked cozumleme, yonlendirme,
 * gecmis, adres cubugu, cizim ve olay yonetimini ustlenir.
 * Tum calisma tamponlari statiktir; kmalloc/kfree kullanilmaz.
 */
#include "kernel/gui.h"
#include "kernel/graphics.h"
#include "kernel/kstring.h"
#include "kernel/apic.h"
#include "src/kernel/net/socket.h"
#include "kbrowser/kb_internal.h"
#include "zlib.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

extern void apic_delay_ms(uint32_t ms);
extern size_t k_strlcat(char *dest, const char *src, size_t size);
extern int https_get_raw(const uint8_t ip_bytes[4], int port, const char *path,
                         const char *host_header, uint8_t *out_buf, size_t out_buf_size);

#define BR_HISTORY_MAX      32
#define BR_STATUS_MAX       160
#define BR_REQUEST_MAX      1024
#define BR_IMG_MAX_W        1600
#define BR_IMG_MAX_H        1200

/* ---- Arayuz olculeri (pencere icerigi yerel koordinatlari) ---- */
#define BR_MARGIN           8
#define BR_ADDR_H           24
#define BR_BTN_W            20
#define BR_BTN_H            20
#define BR_NAV_W            (BR_BTN_W * 2 + 6)
#define BR_STATUS_H         20
#define BR_SCROLL_W         6
#define BR_SCROLL_GAP       4
#define BR_WHEEL_STEP       60

/* ---- Statik calisma tamponlari ---- */
static uint8_t g_page_raw[KB_PAGE_RAW_SIZE];
static uint8_t g_page_decode[KB_PAGE_DECODE_SIZE];
static uint8_t g_img_raw[KB_IMG_RAW_SIZE];
static uint8_t g_img_decode[KB_IMG_DECODE_SIZE];
static uint8_t g_icon_raw[KB_ICON_RAW_SIZE];

typedef struct {
    int win_id;
    char addr_buf[KB_ADDR_MAX];
    int  addr_len;

    char status[BR_STATUS_MAX];
    uint32_t status_color;

    char history[BR_HISTORY_MAX][KB_ADDR_MAX];
    int  history_count;
    int  history_pos;

    int  scroll_y;
    int  client_w, client_h;
    int  content_h;
    int  layout_w, layout_h;
    bool doc_valid;
    bool layout_valid;

    bool     favicon_loaded;
    uint32_t *favicon_pixels;
    int      favicon_w, favicon_h;
} kbrowser_state_t;

static kbrowser_state_t g_browser;
static bool g_browser_active = false;

typedef struct {
    int btn1_x, btn1_y, btn_w, btn_h;
    int btn2_x;
    int addr_x, addr_y, addr_w, addr_h;
    int status_x, status_y, status_w;
    int content_x, content_top, content_w, content_h;
    int scroll_x, scroll_w;
} br_geom_t;

/* =====================================================================
 * KUCUK DIZE / DEGER YARDIMCILARI
 * ===================================================================== */

static char br_low(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static bool br_prefix_ci(const char *s, const char *prefix) {
    if (!s || !prefix) return false;
    while (*prefix) {
        if (br_low(*s) != br_low(*prefix)) return false;
        s++;
        prefix++;
    }
    return true;
}

static bool br_ci_contains(const char *s, const char *needle) {
    if (!s || !needle || !*needle) return false;
    int nl = (int)k_strlen(needle);
    int sl = (int)k_strlen(s);
    for (int i = 0; i + nl <= sl; i++) {
        int j = 0;
        while (j < nl && br_low(s[i + j]) == br_low(needle[j])) j++;
        if (j == nl) return true;
    }
    return false;
}

static void br_u32_to_str(uint32_t val, char *buf) {
    char rev[12];
    int n = 0;
    if (val == 0) {
        buf[0] = '0';
        buf[1] = '\0';
        return;
    }
    while (val > 0 && n < 11) {
        rev[n++] = (char)('0' + (val % 10u));
        val /= 10u;
    }
    int o = 0;
    while (n > 0) buf[o++] = rev[--n];
    buf[o] = '\0';
}

static void br_str_append(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0 || !src) return;
    size_t len = k_strlen(dst);
    if (len + 1 >= cap) return;
    k_strlcpy(dst + len, src, cap - len);
}

static void br_str_append_u32(char *dst, size_t cap, uint32_t v) {
    char nb[12];
    br_u32_to_str(v, nb);
    br_str_append(dst, cap, nb);
}

static void br_strip_fragment(char *s) {
    if (!s) return;
    for (; *s; s++) {
        if (*s == '#') {
            *s = '\0';
            return;
        }
    }
}

static bool br_parse_ipv4(const char *s, uint8_t out[4]) {
    int part = 0, val = 0, digits = 0;
    for (int i = 0;; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            val = val * 10 + (c - '0');
            digits++;
            if (val > 255) return false;
        } else if (c == '.' || c == '\0') {
            if (digits == 0 || part >= 4) return false;
            out[part++] = (uint8_t)val;
            val = 0;
            digits = 0;
            if (c == '\0') break;
        } else {
            return false;
        }
    }
    return part == 4;
}

static int br_parse_uint(const char *s) {
    if (!s || s[0] == '\0') return -1;
    int val = 0;
    for (int i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        val = val * 10 + (s[i] - '0');
        if (val > 1000000) return -1;
    }
    return val;
}

/* Mutlak (veya semasiz) URL'yi host/port/yol/is_https'e ayirir. */
static bool br_parse_url(const char *url_in, uint8_t ip_out[4],
                         char *host_out, size_t host_cap,
                         int *port_out, char *path_out, size_t path_cap,
                         bool *https_out) {
    if (!url_in) return false;
    const char *p = url_in;
    while (*p && (unsigned char)*p <= ' ') p++;

    bool is_https = false;
    if (br_prefix_ci(p, "https://")) {
        p += 8;
        is_https = true;
    } else if (br_prefix_ci(p, "http://")) {
        p += 7;
    }

    char host_buf[160];
    int hi = 0;
    while (*p && *p != ':' && *p != '/' && *p != '?' && *p != '#' &&
           hi < (int)sizeof(host_buf) - 1) {
        host_buf[hi++] = *p++;
    }
    host_buf[hi] = '\0';
    if (hi == 0) return false;
    if (host_out && host_cap > 0) k_strlcpy(host_out, host_buf, host_cap);

    if (!br_parse_ipv4(host_buf, ip_out)) {
        if (k_resolve_hostname(host_buf, ip_out) != 0) return false;
    }

    int port = is_https ? 443 : 80;
    if (*p == ':') {
        p++;
        char port_buf[10];
        int pi = 0;
        while (*p >= '0' && *p <= '9' && pi < (int)sizeof(port_buf) - 1) {
            port_buf[pi++] = *p++;
        }
        port_buf[pi] = '\0';
        int parsed = br_parse_uint(port_buf);
        if (parsed <= 0 || parsed > 65535) return false;
        port = parsed;
    }
    *port_out = port;

    if (*p == '\0') {
        k_strlcpy(path_out, "/", path_cap);
    } else if (*p == '?') {
        k_strlcpy(path_out, "/", path_cap);
        k_strlcat(path_out, p, path_cap);
    } else if (*p == '#') {
        k_strlcpy(path_out, "/", path_cap);
    } else if (*p == '/') {
        k_strlcpy(path_out, p, path_cap);
    } else {
        k_strlcpy(path_out, "/", path_cap);
        k_strlcat(path_out, p, path_cap);
    }
    br_strip_fragment(path_out);
    if (path_out[0] == '\0') k_strlcpy(path_out, "/", path_cap);

    if (https_out) *https_out = is_https;
    return true;
}

static void br_build_host_header(const char *host, int port, bool is_https,
                                 char *out, size_t cap) {
    k_strlcpy(out, host ? host : "", cap);
    int def_port = is_https ? 443 : 80;
    if (port > 0 && port != def_port) {
        char pb[12];
        br_u32_to_str((uint32_t)port, pb);
        k_strlcat(out, ":", cap);
        k_strlcat(out, pb, cap);
    }
}

/* Kullanici girdisini (adres cubugu / link) mutlak http(s) URL'ye cevirir.
 * Fragment (#...) atilir; desteklenmeyen semalar reddedilir. */
static bool br_normalize_address(const char *input, char *out, size_t cap) {
    if (!input || cap == 0) return false;
    char raw[KB_ADDR_MAX + 32];
    int n = 0;
    const char *p = input;
    while (*p && (unsigned char)*p <= ' ') p++;
    while (*p && n < (int)sizeof(raw) - 1) raw[n++] = *p++;
    while (n > 0 && (unsigned char)raw[n - 1] <= ' ') n--;
    raw[n] = '\0';
    if (n == 0) return false;

    char tmp[KB_ADDR_MAX + 32];
    if (br_prefix_ci(raw, "https://")) {
        k_strlcpy(tmp, "https://", sizeof(tmp));
        k_strlcat(tmp, raw + 8, sizeof(tmp));
    } else if (br_prefix_ci(raw, "http://")) {
        k_strlcpy(tmp, "http://", sizeof(tmp));
        k_strlcat(tmp, raw + 7, sizeof(tmp));
    } else if (raw[0] == '/' && raw[1] == '/') {
        k_strlcpy(tmp, "http:", sizeof(tmp));
        k_strlcat(tmp, raw, sizeof(tmp));
    } else {
        /* "ftp://" gibi acik bir sema varsa kabul etme. */
        const char *sep = NULL;
        for (int i = 0; raw[i] && i < 16; i++) {
            if (raw[i] == ':' && raw[i + 1] == '/' && raw[i + 2] == '/') {
                sep = raw + i;
                break;
            }
        }
        if (sep) return false;
        if (br_prefix_ci(raw, "mailto:") || br_prefix_ci(raw, "javascript:") ||
            br_prefix_ci(raw, "data:") || br_prefix_ci(raw, "tel:")) {
            return false;
        }
        k_strlcpy(tmp, "http://", sizeof(tmp));
        k_strlcat(tmp, raw, sizeof(tmp));
    }

    br_strip_fragment(tmp);
    /* Sema sonrasi bos ise gecersiz. */
    const char *auth = tmp;
    if (br_prefix_ci(auth, "https://")) auth += 8;
    else if (br_prefix_ci(auth, "http://")) auth += 7;
    if (auth[0] == '\0') return false;

    if (k_strlen(tmp) >= cap) k_strlcpy(out, tmp, cap);
    else k_strlcpy(out, tmp, cap);
    return out[0] != '\0';
}

/* =====================================================================
 * HTTP GET (HTTP/1.1 + Host + User-Agent + Accept + gzip/deflate)
 * ===================================================================== */

static int br_http_get_raw(const uint8_t ip_bytes[4], int port, const char *path,
                           const char *host_header, uint8_t *out_buf, size_t out_buf_size) {
    if (!out_buf || out_buf_size < 2) return -1;
    int sock = k_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0) return -1;

    struct sockaddr_in dest_addr;
    k_memset(&dest_addr, 0, sizeof(dest_addr));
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

    char request[BR_REQUEST_MAX];
    request[0] = '\0';
    k_strlcat(request, "GET ", sizeof(request));
    k_strlcat(request, path ? path : "/", sizeof(request));
    k_strlcat(request, " HTTP/1.1\r\nHost: ", sizeof(request));
    k_strlcat(request, host_header ? host_header : "", sizeof(request));
    k_strlcat(request, "\r\nUser-Agent: KayaOS-Browser/2.0\r\n", sizeof(request));
    k_strlcat(request, "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,"
                       "image/avif,image/webp,image/apng,image/*,*/*;q=0.8\r\n",
              sizeof(request));
    k_strlcat(request, "Accept-Encoding: gzip, deflate\r\n"
                       "Connection: close\r\n\r\n", sizeof(request));

    k_send(sock, request, k_strlen(request), 0);

    int total = 0;
    int empty_tries = 0;
    for (int tries = 0; tries < 500; tries++) {
        if ((size_t)total >= out_buf_size - 1) break;
        int n = k_recv(sock, out_buf + total, out_buf_size - 1 - (size_t)total, 0);
        if (n > 0) {
            total += n;
            empty_tries = 0;
            if ((size_t)total >= out_buf_size - 1) break;
        } else {
            empty_tries++;
            if (total > 0 && empty_tries > 30) break;
        }
        apic_delay_ms(10);
    }
    out_buf[total] = '\0';
    k_close_socket(sock);
    return total;
}

/* =====================================================================
 * HTTP YANIT AYRISTIRMA + CHUNKED + GZIP/DEFLATE
 * ===================================================================== */

static int br_parse_status_code(const uint8_t *raw, int total) {
    int i = 0;
    while (i < total && raw[i] != ' ' && raw[i] != '\r' && raw[i] != '\n') i++;
    if (i >= total || raw[i] != ' ') return -1;
    i++;
    while (i < total && raw[i] == ' ') i++;
    if (i + 3 > total) return -1;
    if (raw[i] < '0' || raw[i] > '9' || raw[i + 1] < '0' || raw[i + 1] > '9' ||
        raw[i + 2] < '0' || raw[i + 2] > '9') return -1;
    return (raw[i] - '0') * 100 + (raw[i + 1] - '0') * 10 + (raw[i + 2] - '0');
}

static int br_find_header_end(const uint8_t *raw, int total) {
    for (int i = 0; i + 3 < total; i++) {
        if (raw[i] == '\r' && raw[i + 1] == '\n' &&
            raw[i + 2] == '\r' && raw[i + 3] == '\n') {
            return i + 4;
        }
    }
    return -1;
}

/* header_len: basliklar bolgesinin uzunlugu ("\r\n\r\n" haric). */
static bool br_find_header(const uint8_t *raw, int header_len, const char *name,
                           char *out, size_t out_size) {
    if (!raw || !out || out_size == 0) return false;
    size_t name_len = k_strlen(name);
    int i = 0;
    while (i < header_len) {
        int line_start = i;
        while (i < header_len && raw[i] != '\r' && raw[i] != '\n') i++;
        int line_len = i - line_start;
        if (line_len > (int)name_len) {
            bool match = true;
            for (size_t k = 0; k < name_len; k++) {
                if (br_low((char)raw[line_start + (int)k]) != br_low(name[k])) {
                    match = false;
                    break;
                }
            }
            if (match) {
                int vs = line_start + (int)name_len;
                while (vs < i && (raw[vs] == ' ' || raw[vs] == '\t')) vs++;
                int ve = i;
                while (ve > vs && (raw[ve - 1] == ' ' || raw[ve - 1] == '\t')) ve--;
                int vl = ve - vs;
                if (vl >= (int)out_size) vl = (int)out_size - 1;
                if (vl > 0) k_memcpy(out, raw + vs, (size_t)vl);
                out[vl > 0 ? vl : 0] = '\0';
                return true;
            }
        }
        while (i < header_len && (raw[i] == '\r' || raw[i] == '\n')) i++;
    }
    return false;
}

static int br_hex_val(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Transfer-Encoding: chunked govdeyi yerinde (kuculterek) cozer. */
static int br_dechunk_inplace(uint8_t *buf, int len) {
    if (!buf || len <= 0) return -1;
    int in = 0, out = 0;
    while (in < len) {
        int line_start = in;
        while (in < len && buf[in] != '\r' && buf[in] != '\n') in++;
        if (in <= line_start) return -1;
        int hex = 0, digits = 0;
        for (int i = line_start; i < in; i++) {
            uint8_t c = buf[i];
            if (c == ';' || c == ' ' || c == '\t') break;
            int d = br_hex_val(c);
            if (d < 0) return -1;
            hex = hex * 16 + d;
            digits++;
            if (hex > 16 * 1024 * 1024) return -1;
        }
        if (digits == 0) return -1;
        if (in < len && buf[in] == '\r') in++;
        if (in < len && buf[in] == '\n') in++;
        if (hex == 0) {
            buf[out] = '\0';
            return out;
        }
        if (in + hex > len) return -1;
        if (out != in) k_memmove(buf + out, buf + in, (size_t)hex);
        out += hex;
        in += hex;
        if (in < len && buf[in] == '\r') in++;
        if (in < len && buf[in] == '\n') in++;
    }
    buf[out] = '\0';
    return out;
}

static int br_inflate_try(const uint8_t *src, size_t src_len, uint8_t *dst,
                          size_t dst_cap, int window_bits) {
    if (!src || src_len == 0 || !dst || dst_cap < 2) return -1;
    z_stream strm;
    k_memset(&strm, 0, sizeof(strm));
    strm.next_in = (Bytef *)src;
    strm.avail_in = (uInt)src_len;
    strm.next_out = (Bytef *)dst;
    strm.avail_out = (uInt)(dst_cap - 1);
    if (inflateInit2(&strm, window_bits) != Z_OK) return -1;

    int ret = Z_OK;
    while (ret == Z_OK && strm.avail_out > 0 && strm.avail_in > 0) {
        ret = inflate(&strm, Z_NO_FLUSH);
    }
    size_t total = strm.total_out;
    inflateEnd(&strm);

    bool ok = (ret == Z_STREAM_END) ||
              (total > 0 && (ret == Z_OK || ret == Z_BUF_ERROR));
    if (!ok) return -1;
    if (total >= dst_cap) total = dst_cap - 1;
    dst[total] = '\0';
    return (int)total;
}

/* URL'yi (yonlendirmeleri takip ederek) getirir. Govdeyi ya raw ya da decode
 * tamponunda dondurur; uzunlugu out_len'e yazar. Basarisizsa NULL. */
static const uint8_t *br_http_fetch_final(const char *start_url,
                                          uint8_t *raw, size_t raw_cap,
                                          uint8_t *decode, size_t decode_cap,
                                          char *final_url, size_t final_cap,
                                          int *out_status, int *out_len) {
    if (!start_url || !raw || raw_cap < 2) return NULL;
    char cur[KB_URL_MAX];
    k_strlcpy(cur, start_url, sizeof(cur));
    br_strip_fragment(cur);

    for (int hop = 0; hop <= 5; hop++) {
        uint8_t ip_bytes[4];
        char host[160];
        char path[KB_URL_MAX];
        int port = 80;
        bool is_https = false;
        if (!br_parse_url(cur, ip_bytes, host, sizeof(host), &port,
                          path, sizeof(path), &is_https)) {
            return NULL;
        }

        char host_hdr[192];
        br_build_host_header(host, port, is_https, host_hdr, sizeof(host_hdr));
        int total;
        if (is_https) {
            /* TLS SNI/sertifika dogrulamasi icin port'suz host gerekir. */
            total = https_get_raw(ip_bytes, port, path, host, raw, raw_cap);
        } else {
            total = br_http_get_raw(ip_bytes, port, path, host_hdr, raw, raw_cap);
        }
        if (total <= 0) return NULL;
        raw[total] = '\0';

        int status = br_parse_status_code(raw, total);
        if (status < 0) return NULL;
        int hdr_end = br_find_header_end(raw, total);
        if (hdr_end < 4) return NULL;
        int hdr_len = hdr_end - 4;

        if (status >= 300 && status < 400) {
            char location[KB_ADDR_MAX];
            if (br_find_header(raw, hdr_len, "location:", location, sizeof(location)) &&
                location[0]) {
                if (hop >= 5) return NULL;
                char next[KB_URL_MAX];
                if (!kb_url_resolve(cur, location, next, sizeof(next))) return NULL;
                k_strlcpy(cur, next, sizeof(cur));
                br_strip_fragment(cur);
                continue;
            }
        }

        char te[64];
        char ce[64];
        te[0] = '\0';
        ce[0] = '\0';
        br_find_header(raw, hdr_len, "transfer-encoding:", te, sizeof(te));
        br_find_header(raw, hdr_len, "content-encoding:", ce, sizeof(ce));

        const uint8_t *body = raw + hdr_end;
        int body_len = total - hdr_end;

        if (br_ci_contains(te, "chunked")) {
            int dlen = br_dechunk_inplace((uint8_t *)body, body_len);
            if (dlen >= 0) body_len = dlen;
        }

        if ((br_ci_contains(ce, "gzip") || br_ci_contains(ce, "deflate")) &&
            body_len > 0 && decode && decode_cap > 1) {
            int dlen = br_inflate_try(body, (size_t)body_len, decode, decode_cap, 15 + 32);
            if (dlen < 0) {
                /* Bazi sunucular "deflate" icin ham deflate (zlib basligi yok) yollar. */
                dlen = br_inflate_try(body, (size_t)body_len, decode, decode_cap, -15);
            }
            if (dlen >= 0) {
                body = decode;
                body_len = dlen;
            }
        }

        if (final_url && final_cap > 0) k_strlcpy(final_url, cur, final_cap);
        if (out_status) *out_status = status;
        if (out_len) *out_len = body_len;
        return body;
    }
    return NULL;
}

/* =====================================================================
 * GECMIS + DURUM
 * ===================================================================== */

static void br_set_status(const char *text, uint32_t color) {
    k_strlcpy(g_browser.status, text ? text : "", sizeof(g_browser.status));
    g_browser.status_color = color;
}

static void br_history_push(const char *addr) {
    if (!addr || !addr[0]) return;
    int new_count = g_browser.history_pos + 1;
    if (new_count < 0) new_count = 0;
    if (new_count >= BR_HISTORY_MAX) {
        for (int i = 1; i < BR_HISTORY_MAX; i++) {
            k_strlcpy(g_browser.history[i - 1], g_browser.history[i], KB_ADDR_MAX);
        }
        new_count = BR_HISTORY_MAX - 1;
    }
    g_browser.history_count = new_count;
    k_strlcpy(g_browser.history[g_browser.history_count], addr, KB_ADDR_MAX);
    g_browser.history_count++;
    g_browser.history_pos = g_browser.history_count - 1;
}

static void br_history_update_current(const char *addr) {
    if (!addr || !addr[0]) return;
    if (g_browser.history_pos < 0 || g_browser.history_pos >= g_browser.history_count) {
        br_history_push(addr);
        return;
    }
    k_strlcpy(g_browser.history[g_browser.history_pos], addr, KB_ADDR_MAX);
}

/* =====================================================================
 * YERLESIM / KAYDIRMA
 * ===================================================================== */

static void br_compute_geom(int cw, int ch, br_geom_t *g) {
    if (!g) return;
    k_memset(g, 0, sizeof(*g));
    if (cw < 0) cw = 0;
    if (ch < 0) ch = 0;
    g->btn_w = BR_BTN_W;
    g->btn_h = BR_BTN_H;
    g->btn1_x = BR_MARGIN;
    g->btn1_y = BR_MARGIN;
    g->btn2_x = BR_MARGIN + BR_BTN_W + 4;

    g->addr_x = BR_MARGIN + BR_NAV_W;
    g->addr_y = BR_MARGIN;
    g->addr_w = cw - BR_MARGIN * 2 - BR_NAV_W;
    if (g->addr_w < 0) g->addr_w = 0;
    g->addr_h = BR_ADDR_H;

    g->status_x = BR_MARGIN;
    g->status_y = BR_MARGIN + BR_ADDR_H + 6;
    g->status_w = cw - BR_MARGIN * 2;
    if (g->status_w < 0) g->status_w = 0;

    g->content_x = BR_MARGIN;
    g->content_top = g->status_y + BR_STATUS_H;
    g->scroll_w = BR_SCROLL_W;
    g->scroll_x = cw - BR_MARGIN - g->scroll_w;
    g->content_w = g->scroll_x - BR_SCROLL_GAP - g->content_x;
    if (g->content_w < 0) g->content_w = 0;
    g->content_h = ch - g->content_top - BR_MARGIN;
    if (g->content_h < 0) g->content_h = 0;
}

static void br_client_size(int *cw, int *ch) {
    int w = 0, h = 0;
    if (g_browser.win_id >= 0 &&
        gui_window_content_size(g_browser.win_id, &w, &h) == 0 && w > 0 && h > 0) {
        *cw = w;
        *ch = h;
        return;
    }
    *cw = g_browser.client_w > 0 ? g_browser.client_w : 778;
    *ch = g_browser.client_h > 0 ? g_browser.client_h : 505;
}

static void br_clamp_scroll(void) {
    if (!g_browser.layout_valid) {
        g_browser.scroll_y = 0;
        return;
    }
    const kb_layout_result_t *lr = kb_layout_result();
    int ch = g_browser.content_h;
    if (ch < 1) ch = 1;
    int max_scroll = lr->page_height - ch;
    if (max_scroll < 0) max_scroll = 0;
    if (g_browser.scroll_y > max_scroll) g_browser.scroll_y = max_scroll;
    if (g_browser.scroll_y < 0) g_browser.scroll_y = 0;
}

static void br_scroll_by(int dy) {
    g_browser.scroll_y += dy;
    br_clamp_scroll();
}

static void br_scroll_to(int y) {
    g_browser.scroll_y = y;
    br_clamp_scroll();
}

static int br_page_step(void) {
    int ch = g_browser.content_h;
    return ch > 80 ? ch - 40 : 120;
}

/* =====================================================================
 * SAYFA YUKLEME
 * ===================================================================== */

static uint32_t br_color_error(void) { return graphics_rgb(230, 90, 90); }
static uint32_t br_color_warn(void)  { return graphics_rgb(230, 185, 75); }
static uint32_t br_color_ok(void)    { return graphics_rgb(80, 220, 120); }

static void br_load(const char *url) {
    if (!g_browser_active || !url || !url[0]) return;
    br_set_status("Baglaniliyor...", br_color_warn());

    int cw = 0, ch = 0;
    br_client_size(&cw, &ch);
    br_geom_t geom;
    br_compute_geom(cw, ch, &geom);
    int view_w = geom.content_w > 0 ? geom.content_w : 1;
    int view_h = geom.content_h > 0 ? geom.content_h : 1;

    char final_url[KB_ADDR_MAX];
    final_url[0] = '\0';
    int status_code = 0;
    int body_len = 0;
    const uint8_t *body = br_http_fetch_final(url, g_page_raw, sizeof(g_page_raw),
                                              g_page_decode, sizeof(g_page_decode),
                                              final_url, sizeof(final_url),
                                              &status_code, &body_len);
    if (!body) {
        if (br_prefix_ci(url, "http://") || br_prefix_ci(url, "https://")) {
            br_set_status("Baglanti hatasi ya da yanit yok", br_color_error());
        } else {
            br_set_status("Adres cozulumlenemedi (DNS basarisiz olabilir)", br_color_error());
        }
        return;
    }
    if (final_url[0] == '\0') k_strlcpy(final_url, url, sizeof(final_url));

    /* Yeni sayfa: statik resim havuzlarini sifirla ve eski favicon'u kaldir. */
    kb_images_reset();
    g_browser.favicon_loaded = false;
    g_browser.favicon_pixels = NULL;
    g_browser.favicon_w = 0;
    g_browser.favicon_h = 0;

    kb_doc_parse(&g_kb_doc, (const char *)body, body_len, final_url, view_w);
    g_browser.doc_valid = (g_kb_doc.root >= 0 && g_kb_doc.html >= 0 &&
                           g_kb_doc.body >= 0 && g_kb_doc.node_count > 0);
    if (!g_browser.doc_valid) {
        g_browser.layout_valid = false;
        br_set_status("HTML islenemedi", br_color_error());
        return;
    }

    /* Adres cubugu + gecmis kaydini nihai (yonlendirme sonrasi) adresle guncelle. */
    k_strlcpy(g_browser.addr_buf, g_kb_doc.page_url, sizeof(g_browser.addr_buf));
    g_browser.addr_len = (int)k_strlen(g_browser.addr_buf);
    br_history_update_current(g_browser.addr_buf);
    const char *title = g_kb_doc.title[0] ? g_kb_doc.title : g_browser.addr_buf;
    gui_window_set_title(g_browser.win_id, title);

    /* 1. gecis: gorunur resim listesini ve baglantilari kesfet. */
    g_browser.layout_valid = kb_layout_page(&g_kb_doc, view_w, view_h);
    g_browser.layout_w = view_w;
    g_browser.layout_h = view_h;
    g_browser.content_h = view_h;
    g_browser.scroll_y = 0;

    /* Resimleri sirayla getir + coz. */
    for (int i = 0; i < g_kb_doc.image_count; i++) {
        kb_image_t *img = &g_kb_doc.images[i];
        if (!img->url[0]) continue;
        int ilen = 0;
        const uint8_t *ibody = br_http_fetch_final(img->url, g_img_raw, sizeof(g_img_raw),
                                                   g_img_decode, sizeof(g_img_decode),
                                                   NULL, 0, NULL, &ilen);
        if (ibody && ilen > 0) {
            kb_image_decode(img, ibody, (size_t)ilen, BR_IMG_MAX_W, BR_IMG_MAX_H);
        }
    }

    /* 2. gecis: cozulen resimlerle nihai display list. */
    g_browser.layout_valid = kb_layout_page(&g_kb_doc, view_w, view_h);
    g_browser.layout_w = view_w;
    g_browser.layout_h = view_h;
    g_browser.content_h = view_h;
    br_clamp_scroll();

    /* Favicon: <link rel=icon> varsa onu, yoksa /favicon.ico dene. */
    {
        char fav_url[KB_URL_MAX];
        if (g_kb_doc.favicon_url[0]) {
            k_strlcpy(fav_url, g_kb_doc.favicon_url, sizeof(fav_url));
        } else {
            kb_url_resolve(g_kb_doc.base_url, "/favicon.ico", fav_url, sizeof(fav_url));
        }
        int flen = 0;
        const uint8_t *fbody = br_http_fetch_final(fav_url, g_icon_raw, sizeof(g_icon_raw),
                                                   g_img_decode, sizeof(g_img_decode),
                                                   NULL, 0, NULL, &flen);
        if (fbody && flen > 0) {
            uint32_t *fpix = NULL;
            int fw = 0, fh = 0;
            if (kb_favicon_decode(fbody, (size_t)flen, 32, 32, &fpix, &fw, &fh) &&
                fpix && fw > 0 && fh > 0) {
                g_browser.favicon_pixels = fpix;
                g_browser.favicon_w = fw;
                g_browser.favicon_h = fh;
                g_browser.favicon_loaded = true;
            }
        }
    }

    /* Durum cubugu ozeti. */
    int loaded = 0;
    for (int i = 0; i < g_kb_doc.image_count; i++) {
        if (g_kb_doc.images[i].loaded) loaded++;
    }
    char st[BR_STATUS_MAX];
    st[0] = '\0';
    if (status_code >= 400) {
        br_str_append(st, sizeof(st), "HTTP ");
        br_str_append_u32(st, sizeof(st), (uint32_t)status_code);
        br_str_append(st, sizeof(st), " - ");
    }
    br_str_append(st, sizeof(st), "Yuklendi - ");
    br_str_append_u32(st, sizeof(st), (uint32_t)loaded);
    if (loaded != g_kb_doc.image_count) {
        br_str_append(st, sizeof(st), "/");
        br_str_append_u32(st, sizeof(st), (uint32_t)g_kb_doc.image_count);
    }
    br_str_append(st, sizeof(st), " resim, ");
    br_str_append_u32(st, sizeof(st), (uint32_t)g_kb_doc.link_count);
    br_str_append(st, sizeof(st), " baglanti");
    br_set_status(st, status_code >= 400 ? br_color_warn() : br_color_ok());
}

static void br_navigate(const char *input) {
    if (!g_browser_active) return;
    char target[KB_ADDR_MAX];
    if (!br_normalize_address(input, target, sizeof(target))) {
        br_set_status("Gecersiz adres", br_color_error());
        return;
    }

    bool same = false;
    if (g_browser.doc_valid && g_kb_doc.page_url[0]) {
        char cur[KB_ADDR_MAX];
        k_strlcpy(cur, g_kb_doc.page_url, sizeof(cur));
        br_strip_fragment(cur);
        same = (k_strcmp(cur, target) == 0);
    }
    k_strlcpy(g_browser.addr_buf, target, sizeof(g_browser.addr_buf));
    g_browser.addr_len = (int)k_strlen(g_browser.addr_buf);
    if (!same) br_history_push(target);
    br_load(target);
}

static void br_history_go(int delta) {
    if (!g_browser_active) return;
    int np = g_browser.history_pos + delta;
    if (np < 0 || np >= g_browser.history_count) return;
    g_browser.history_pos = np;
    k_strlcpy(g_browser.addr_buf, g_browser.history[np], sizeof(g_browser.addr_buf));
    g_browser.addr_len = (int)k_strlen(g_browser.addr_buf);
    br_load(g_browser.addr_buf);
}

static void br_reload(void) {
    if (!g_browser_active) return;
    char url[KB_ADDR_MAX];
    if (g_browser.doc_valid && g_kb_doc.page_url[0]) {
        k_strlcpy(url, g_kb_doc.page_url, sizeof(url));
    } else if (g_browser.addr_buf[0]) {
        k_strlcpy(url, g_browser.addr_buf, sizeof(url));
    } else {
        return;
    }
    br_load(url);
}

static void br_follow_link(const char *href) {
    if (!href || !href[0]) return;
    if (href[0] == '#') return; /* ayni sayfa ici baglanti: atla */
    if (br_prefix_ci(href, "mailto:") || br_prefix_ci(href, "javascript:") ||
        br_prefix_ci(href, "data:") || br_prefix_ci(href, "tel:")) {
        br_set_status("Desteklenmeyen baglanti turu", br_color_warn());
        return;
    }

    char target[KB_ADDR_MAX];
    if (!br_normalize_address(href, target, sizeof(target))) {
        br_set_status("Gecersiz baglanti adresi", br_color_error());
        return;
    }
    br_strip_fragment(target);

    if (g_browser.doc_valid && g_kb_doc.page_url[0]) {
        char cur[KB_ADDR_MAX];
        k_strlcpy(cur, g_kb_doc.page_url, sizeof(cur));
        br_strip_fragment(cur);
        if (k_strcmp(cur, target) == 0) return;
    }
    k_strlcpy(g_browser.addr_buf, target, sizeof(g_browser.addr_buf));
    g_browser.addr_len = (int)k_strlen(g_browser.addr_buf);
    br_history_push(target);
    br_load(target);
}

/* =====================================================================
 * CIZIM
 * ===================================================================== */

static void br_draw_button_text(const char *sym, int bx, int by, int bw, int bh,
                                uint32_t fg, uint32_t bg) {
    int tw = ui_text_width(sym, 13.0f);
    if (tw < 0) tw = 0;
    ui_draw_text(sym, bx + (bw - tw) / 2, by + 3, fg, bg, 13.0f);
    (void)bh;
}

static void br_draw_scrollbar(int cx, int cy, const br_geom_t *g) {
    if (!g_browser.layout_valid || g->content_h <= 0) return;
    const kb_layout_result_t *lr = kb_layout_result();
    int total_h = lr->page_height;
    if (total_h <= g->content_h) return;

    int tx = cx + g->scroll_x;
    int ty = cy + g->content_top;
    int tw = g->scroll_w;
    int th = g->content_h;

    graphics_fill_rect(tx, ty, tw, th, graphics_rgb(28, 30, 36));

    int thumb_h = (int)((long long)g->content_h * g->content_h / total_h);
    if (thumb_h < 24) thumb_h = 24;
    if (thumb_h > th) thumb_h = th;
    int max_scroll = total_h - g->content_h;
    if (max_scroll < 1) max_scroll = 1;
    int max_thumb_y = th - thumb_h;
    if (max_thumb_y < 0) max_thumb_y = 0;
    int thumb_y = ty + (int)((long long)g_browser.scroll_y * max_thumb_y / max_scroll);
    graphics_draw_rounded_rect(tx, thumb_y, tw, thumb_h, 3, graphics_rgb(110, 120, 140));
}

static void br_render_ops(int clip_x, int clip_y, int clip_w, int clip_h, uint32_t page_bg) {
    const kb_layout_result_t *lr = kb_layout_result();
    if (!lr || !lr->ops) return;
    int scroll = g_browser.scroll_y;
    int clip_x1 = clip_x + clip_w;
    int clip_y1 = clip_y + clip_h;

    for (int i = 0; i < lr->op_count; i++) {
        const kb_op_t *op = &lr->ops[i];
        if (op->w <= 0 || op->h <= 0) continue;
        int sx = clip_x + op->x;
        int sy = clip_y + op->y - scroll;
        if (sx >= clip_x1 || sx + op->w <= clip_x ||
            sy >= clip_y1 || sy + op->h <= clip_y) {
            continue;
        }

        if (op->kind == KB_OP_RECT) {
            if (op->flags & KB_OPF_HAS_FILL) {
                if (op->radius > 0) {
                    graphics_draw_rounded_rect(sx, sy, op->w, op->h, op->radius, op->fill);
                } else {
                    graphics_fill_rect(sx, sy, op->w, op->h, op->fill);
                }
            }
            if (op->flags & KB_OPF_BORDER) {
                int bw = op->border_w;
                if (bw < 1) bw = 1;
                if (op->radius > 0) {
                    graphics_stroke_rounded_rect(sx, sy, op->w, op->h,
                                                 op->radius, bw, op->color, 255);
                } else {
                    graphics_fill_rect(sx, sy, op->w, bw, op->color);
                    graphics_fill_rect(sx, sy + op->h - bw, op->w, bw, op->color);
                    if (op->h > 2 * bw) {
                        graphics_fill_rect(sx, sy + bw, bw, op->h - 2 * bw, op->color);
                        graphics_fill_rect(sx + op->w - bw, sy + bw, bw,
                                           op->h - 2 * bw, op->color);
                    }
                }
            }
        } else if (op->kind == KB_OP_TEXT) {
            if (!op->text || !op->text[0]) continue;
            uint32_t fg = op->color ? op->color : 0x202124u;
            float fs = op->font_size;
            if (op->flags & KB_OPF_BOLD) {
                ui_draw_text_bold(op->text, sx, sy, fg, page_bg, fs);
            } else if (op->flags & KB_OPF_ITALIC) {
                ui_draw_text_italic(op->text, sx, sy, fg, page_bg, fs);
            } else {
                ui_draw_text(op->text, sx, sy, fg, page_bg, fs);
            }
            int fsi = (int)(fs + 0.5f);
            if (fsi < 1) fsi = 1;
            if (op->flags & KB_OPF_STRIKE) {
                graphics_fill_rect(sx, sy + fsi / 2 + 1, op->w, 1, fg);
            }
            if (op->flags & KB_OPF_UNDERLINE) {
                graphics_fill_rect(sx, sy + fsi + 1, op->w, 1, fg);
            }
        } else if (op->kind == KB_OP_IMAGE) {
            if (op->image_id < 0 || op->image_id >= g_kb_doc.image_count) continue;
            kb_image_t *img = &g_kb_doc.images[op->image_id];
            if (!img->loaded || !img->pixels || img->width <= 0 || img->height <= 0) continue;
            kb_blit_rgba_scaled(img->pixels, img->width, img->height,
                                sx, sy, op->w, op->h,
                                clip_x, clip_y, clip_w, clip_h);
            int dx0 = sx < clip_x ? clip_x : sx;
            int dy0 = sy < clip_y ? clip_y : sy;
            int dx1 = sx + op->w > clip_x1 ? clip_x1 : sx + op->w;
            int dy1 = sy + op->h > clip_y1 ? clip_y1 : sy + op->h;
            if (dx0 < dx1 && dy0 < dy1) {
                graphics_mark_dirty_rect(dx0, dy0, dx1 - dx0, dy1 - dy0);
            }
        }
    }
}

void kbrowser_draw_cb(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win;
    g_browser.client_w = cw;
    g_browser.client_h = ch;

    br_geom_t g;
    br_compute_geom(cw, ch, &g);
    g_browser.content_h = g.content_h;

    int view_w = g.content_w > 0 ? g.content_w : 1;
    int view_h = g.content_h > 0 ? g.content_h : 1;
    if (g_browser.doc_valid &&
        (!g_browser.layout_valid || g_browser.layout_w != view_w || g_browser.layout_h != view_h)) {
        if (kb_layout_page(&g_kb_doc, view_w, view_h)) {
            g_browser.layout_valid = true;
            g_browser.layout_w = view_w;
            g_browser.layout_h = view_h;
            br_clamp_scroll();
        }
    }

    uint32_t bg_color     = graphics_rgb(24, 26, 32);
    uint32_t addrbar_bg   = graphics_rgb(40, 42, 50);
    uint32_t addr_fg      = graphics_rgb(255, 255, 255);
    uint32_t btn_bg       = graphics_rgb(55, 58, 68);
    uint32_t btn_disabled = graphics_rgb(35, 36, 40);
    uint32_t btn_fg       = graphics_rgb(238, 241, 248);
    uint32_t btn_fg_dis   = graphics_rgb(110, 114, 124);
    uint32_t cursor_color = graphics_rgb(0, 255, 150);

    graphics_set_clip(cx, cy, cw, ch);
    graphics_fill_rect(cx, cy, cw, ch, bg_color);

    /* ---- Geri / Ileri dugmeleri ---- */
    bool can_back = g_browser.history_pos > 0;
    bool can_fwd  = g_browser.history_pos >= 0 &&
                    g_browser.history_pos < g_browser.history_count - 1;
    int b1x = cx + g.btn1_x, b1y = cy + g.btn1_y;
    int b2x = cx + g.btn2_x, b2y = b1y;
    uint32_t b1bg = can_back ? btn_bg : btn_disabled;
    uint32_t b2bg = can_fwd ? btn_bg : btn_disabled;
    graphics_fill_rect(b1x, b1y, g.btn_w, g.btn_h, b1bg);
    graphics_fill_rect(b2x, b2y, g.btn_w, g.btn_h, b2bg);
    br_draw_button_text("<", b1x, b1y, g.btn_w, g.btn_h,
                        can_back ? btn_fg : btn_fg_dis, b1bg);
    br_draw_button_text(">", b2x, b2y, g.btn_w, g.btn_h,
                        can_fwd ? btn_fg : btn_fg_dis, b2bg);

    /* ---- Adres cubugu ---- */
    int ax = cx + g.addr_x, ay = cy + g.addr_y;
    if (g.addr_w > 0) {
        graphics_fill_rect(ax, ay, g.addr_w, g.addr_h, addrbar_bg);
        int text_off = 6;
        if (g_browser.favicon_loaded && g_browser.favicon_pixels &&
            g_browser.favicon_w > 0 && g_browser.favicon_h > 0) {
            int ix = ax + 4, iy = ay + 4;
            kb_blit_rgba_scaled(g_browser.favicon_pixels,
                                g_browser.favicon_w, g_browser.favicon_h,
                                ix, iy, 16, 16, ix, iy, 16, 16);
            graphics_mark_dirty_rect(ix, iy, 16, 16);
            text_off = 24;
        }
        int tx = ax + text_off;
        if (g.addr_w > text_off + 2 && g.addr_h > 2) {
            graphics_set_clip(ax + 1, ay + 1, g.addr_w - 2, g.addr_h - 2);
            ui_draw_text(g_browser.addr_buf, tx, ay + 4, addr_fg, addrbar_bg, 14.0f);
            int cursor_x = tx + ui_text_width(g_browser.addr_buf, 14.0f) + 1;
            graphics_fill_rect(cursor_x, ay + 5, 2, 14, cursor_color);
        }
    }

    /* ---- Durum satiri ---- */
    graphics_set_clip(cx, cy, cw, ch);
    if (g.status_w > 0) {
        graphics_set_clip(cx + g.status_x, cy + g.status_y, g.status_w, BR_STATUS_H - 2);
        ui_draw_text(g_browser.status, cx + g.status_x, cy + g.status_y,
                     g_browser.status_color, bg_color, 12.0f);
        graphics_set_clip(cx, cy, cw, ch);
    }

    /* ---- Sayfa icerigi ---- */
    if (g.content_w > 0 && g.content_h > 0) {
        int clip_x = cx + g.content_x;
        int clip_y = cy + g.content_top;
        graphics_set_clip(clip_x, clip_y, g.content_w, g.content_h);

        uint32_t page_bg = g_browser.layout_valid ? kb_layout_result()->page_bg : bg_color;
        graphics_fill_rect(clip_x, clip_y, g.content_w, g.content_h, page_bg);

        if (g_browser.layout_valid) {
            br_render_ops(clip_x, clip_y, g.content_w, g.content_h, page_bg);
        } else if (!g_browser.doc_valid) {
            const char *hint = "Henuz sayfa yuklenmedi";
            int tw = ui_text_width(hint, 16.0f);
            if (tw < 0) tw = 0;
            int hx = clip_x + (g.content_w - tw) / 2;
            if (hx < clip_x) hx = clip_x;
            int hy = clip_y + g.content_h / 3;
            ui_draw_text(hint, hx, hy, graphics_rgb(120, 126, 138), page_bg, 16.0f);
        }

        graphics_set_clip(cx, cy, cw, ch);
        br_draw_scrollbar(cx, cy, &g);
    }

    graphics_reset_clip();
}

/* =====================================================================
 * OLAYLAR
 * ===================================================================== */

static void kbrowser_on_key(int win_id, char ch, uint8_t scancode) {
    if (!g_browser_active || win_id != g_browser.win_id) return;

    int cw = 0, chh = 0;
    br_client_size(&cw, &chh);
    br_geom_t g;
    br_compute_geom(cw, chh, &g);
    g_browser.content_h = g.content_h;

    switch (scancode) {
        case 0x48: br_scroll_by(-BR_WHEEL_STEP); return;          /* Up */
        case 0x50: br_scroll_by(BR_WHEEL_STEP); return;           /* Down */
        case 0x49: br_scroll_by(-br_page_step()); return;         /* PageUp */
        case 0x51: br_scroll_by(br_page_step()); return;          /* PageDown */
        case 0x47: br_scroll_to(0); return;                       /* Home */
        case 0x4F: br_scroll_to(0x7fffffff); return;              /* End */
        case 0x3F: br_reload(); return;                           /* F5 */
        default: break;
    }

    if (ch == '\r' || ch == '\n') {
        if (g_browser.addr_len > 0) br_navigate(g_browser.addr_buf);
        return;
    }
    if (ch == '\b' || ch == 0x7F) {
        if (g_browser.addr_len > 0) {
            g_browser.addr_buf[--g_browser.addr_len] = '\0';
        }
        return;
    }
    if ((unsigned char)ch >= 32 && (unsigned char)ch < 127) {
        if (g_browser.addr_len < KB_ADDR_MAX - 1) {
            g_browser.addr_buf[g_browser.addr_len++] = ch;
            g_browser.addr_buf[g_browser.addr_len] = '\0';
        }
    }
}

static void kbrowser_on_mouse(int win_id, int x, int y, uint8_t buttons) {
    (void)buttons;
    if (!g_browser_active || win_id != g_browser.win_id) return;

    int cw = 0, chh = 0;
    br_client_size(&cw, &chh);
    br_geom_t g;
    br_compute_geom(cw, chh, &g);

    /* Geri / Ileri dugmeleri */
    if (y >= g.btn1_y && y < g.btn1_y + g.btn_h) {
        if (x >= g.btn1_x && x < g.btn1_x + g.btn_w) {
            br_history_go(-1);
            return;
        }
        if (x >= g.btn2_x && x < g.btn2_x + g.btn_w) {
            br_history_go(1);
            return;
        }
    }

    /* Sayfa icerigi: baglanti isabet testi */
    if (x < g.content_x || x >= g.content_x + g.content_w) return;
    if (y < g.content_top || y >= g.content_top + g.content_h) return;
    if (!g_browser.layout_valid) return;

    g_browser.content_h = g.content_h;
    int doc_x = x - g.content_x;
    int doc_y = (y - g.content_top) + g_browser.scroll_y;
    const char *url = kb_layout_hit_link(doc_x, doc_y);
    if (url && url[0]) br_follow_link(url);
}

static void kbrowser_on_wheel(int win_id, int x, int y, int delta) {
    (void)x;
    (void)y;
    if (!g_browser_active || win_id != g_browser.win_id) return;
    int cw = 0, chh = 0;
    br_client_size(&cw, &chh);
    br_geom_t g;
    br_compute_geom(cw, chh, &g);
    g_browser.content_h = g.content_h;
    br_scroll_by(-delta * BR_WHEEL_STEP);
}

static void kbrowser_on_close(int win_id) {
    if (win_id != g_browser.win_id) return;
    kb_images_reset();
    g_browser.favicon_loaded = false;
    g_browser.favicon_pixels = NULL;
    g_browser.doc_valid = false;
    g_browser.layout_valid = false;
    g_browser.win_id = -1;
    g_browser_active = false;
}

void kbrowser_open(void) {
    if (g_browser_active) return;

    int win = opa_window_create("Tarayici", 780, 540, kbrowser_draw_cb);
    if (win < 0) return;

    k_memset(&g_browser, 0, sizeof(g_browser));
    g_browser.win_id = win;
    g_browser.history_pos = -1;
    g_browser.history_count = 0;

    br_set_status("Adres girip Enter'a basin (ornek: example.com)", graphics_rgb(150, 150, 160));

    gui_set_key_callback(win, kbrowser_on_key);
    gui_set_mouse_callback(win, kbrowser_on_mouse);
    gui_set_wheel_callback(win, kbrowser_on_wheel);
    gui_set_close_callback(win, kbrowser_on_close);

    g_browser_active = true;
}
