#include "kernel/gui.h"
#include "kernel/graphics.h"
#include "kernel/kstring.h"
#include "kernel/apic.h"
#include "kernel/bmp.h"
#include "src/kernel/net/socket.h"
#include <png.h>
#include "zlib.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

extern size_t k_strlcat(char *dest, const char *src, size_t size);
extern int https_get_raw(const uint8_t ip_bytes[4], int port, const char *path,
                          const char *host_header, uint8_t *out_buf, size_t out_buf_size);
extern void *kmalloc(size_t size);
extern void kfree(void *ptr);

#define BR_COLS         100
#define BR_LINE_COUNT   500
#define BR_ADDR_MAX     128
#define BR_RAW_BUF_SIZE 16384
#define BR_IMG_BUF_SIZE 65536
#define BR_MAX_LINKS    64
#define BR_MAX_URL      160
#define BR_MAX_IMAGES   4
#define BR_HISTORY_MAX  32
#define BR_MAX_TITLE    48
#define BR_IMG_ROW_H    16   /* resim satirinin metin satiri cinsinden yuksekligi */

typedef struct {
    char href[BR_MAX_URL];
} br_link_t;

typedef struct {
    char url[BR_MAX_URL];
    bool requested;
    bool loaded;
    bool is_png;
    uint8_t  raw_bmp_copy[BR_IMG_BUF_SIZE]; /* BMP: ham bayt, her frame bmp_draw ile tekrar cizilir */
    uint32_t raw_bmp_len;
    uint32_t *rgba;      /* PNG: decode edilmis piksel verisi (kmalloc) */
    int width, height;
} br_image_t;

typedef struct {
    int win_id;
    char addr_buf[BR_ADDR_MAX];
    int addr_len;

    char current_host[64];
    int  current_port;
    bool current_is_https;

    char status[80];
    uint32_t status_color;

    char page_title[BR_MAX_TITLE];

    char lines[BR_LINE_COUNT][BR_COLS];
    uint8_t line_link_id[BR_LINE_COUNT][BR_COLS]; /* 0 = link yok, N = links[N-1] */
    int8_t  line_image_id[BR_LINE_COUNT];         /* -1 = resim degil, N = images[N] */
    int line_count;
    int scroll_offset;

    br_link_t links[BR_MAX_LINKS];
    int link_count;

    br_image_t images[BR_MAX_IMAGES];
    int image_count;

    char history[BR_HISTORY_MAX][BR_ADDR_MAX];
    int history_count;
    int history_pos;

    int redirect_count; /* mevcut navigasyon zincirinde takip edilen yonlendirme sayisi */

    char favicon_url[BR_MAX_URL]; /* <link rel="icon"> ile bulunursa doldurulur */
    br_image_t favicon;
} kbrowser_state_t;

static kbrowser_state_t g_browser;
static bool g_browser_active = false;

/* ===================== Kucuk Yardimcilar ===================== */

static void u32_to_str_br(uint32_t val, char *buf) {
    if (val == 0) { buf[0] = '0'; buf[1] = '\0'; return; }
    char temp[12];
    int i = 0;
    while (val > 0) { temp[i++] = (char)('0' + (val % 10)); val /= 10; }
    int j = 0;
    while (i > 0) buf[j++] = temp[--i];
    buf[j] = '\0';
}

static bool parse_ipv4_br(const char *s, uint8_t out[4]) {
    int part = 0, val = 0, digits = 0;
    for (int i = 0; ; i++) {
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

static int parse_uint_br(const char *s) {
    if (s[0] == '\0') return -1;
    int val = 0;
    for (int i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        val = val * 10 + (s[i] - '0');
    }
    return val;
}

static bool parse_address(const char *addr_in, uint8_t ip_out[4], char *host_out, size_t host_out_size,
                           int *port_out, char *path_out, size_t path_out_size, bool *is_https_out) {
    const char *p = addr_in;
    bool is_https = false;

    if (k_strncmp(p, "https://", 8) == 0) {
        p += 8;
        is_https = true;
    } else if (k_strncmp(p, "http://", 7) == 0) {
        p += 7;
    }

    char host_buf[64];
    int hi = 0;
    while (*p != '\0' && *p != ':' && *p != '/' && hi < (int)sizeof(host_buf) - 1) {
        host_buf[hi++] = *p++;
    }
    host_buf[hi] = '\0';

    if (hi == 0) return false;
    k_strlcpy(host_out, host_buf, host_out_size);

    if (!parse_ipv4_br(host_buf, ip_out)) {
        if (k_resolve_hostname(host_buf, ip_out) != 0) return false;
    }

    int port = is_https ? 443 : 80;
    if (*p == ':') {
        p++;
        char port_buf[8];
        int pi = 0;
        while (*p != '\0' && *p != '/' && pi < (int)sizeof(port_buf) - 1) {
            port_buf[pi++] = *p++;
        }
        port_buf[pi] = '\0';
        int parsed = parse_uint_br(port_buf);
        if (parsed <= 0 || parsed > 65535) return false;
        port = parsed;
    }
    *port_out = port;

    k_strlcpy(path_out, (*p == '\0') ? "/" : p, path_out_size);
    if (is_https_out) *is_https_out = is_https;
    return true;
}

/* href/src'yi (mutlak/gorece) su anki host+port'a gore tam bir "adres
 * cubugu" dizesine cevirir. MVP basitlestirmesi: gorece (relative,
 * bassiz-egik-cizgisiz) yollar her zaman KOKE (root) gore cozulur, mevcut
 * dizine gore degil -- gercek bir URL kutuphanesi kadar dogru degil ama
 * cogu basit sayfada isini gorur. */
static void resolve_url(const char *href, char *out, size_t out_size) {
    if (k_strncmp(href, "http://", 7) == 0) {
        k_strlcpy(out, href + 7, out_size);
        return;
    }
    if (k_strncmp(href, "https://", 8) == 0) {
        k_strlcpy(out, href, out_size);
        return;
    }
    /* protokol-goreceli "//host/yol" -- "/" kontrolunden ONCE olmali,
     * yoksa asla tetiklenmez (eskiden boyle bir sira hatasi vardi). */
    if (href[0] == '/' && href[1] == '/') {
        k_strlcpy(out, (g_browser.current_is_https ? "https://" : ""), out_size);
        k_strlcat(out, href + 2, out_size);
        return;
    }
    if (href[0] == '/') {
        k_strlcpy(out, (g_browser.current_is_https ? "https://" : ""), out_size);
        k_strlcat(out, g_browser.current_host, out_size);
        {
            int default_port = g_browser.current_is_https ? 443 : 80;
            if (g_browser.current_port != default_port) {
                char portbuf[8];
                u32_to_str_br((uint32_t)g_browser.current_port, portbuf);
                k_strlcat(out, ":", out_size);
                k_strlcat(out, portbuf, out_size);
            }
        }
        k_strlcat(out, href, out_size);
        return;
    }
    /* diger her sey: koke gore goreceli varsayilir */
    k_strlcpy(out, (g_browser.current_is_https ? "https://" : ""), out_size);
    k_strlcat(out, g_browser.current_host, out_size);
    if (g_browser.current_port != (g_browser.current_is_https ? 443 : 80)) {
        char portbuf[8];
        u32_to_str_br((uint32_t)g_browser.current_port, portbuf);
        k_strlcat(out, ":", out_size);
        k_strlcat(out, portbuf, out_size);
    }
    k_strlcat(out, "/", out_size);
    k_strlcat(out, href, out_size);
}

/* ===================== Gecmis (History) ===================== */

static void history_push(const char *addr) {
    /* Su anki konumdan sonrasini (Ileri gecmisini) at, yeni girisi ekle */
    g_browser.history_count = g_browser.history_pos + 1;
    if (g_browser.history_count >= BR_HISTORY_MAX) {
        /* Tampon dolduysa en eskiyi at (basit kaydirma) */
        for (int i = 1; i < BR_HISTORY_MAX; i++) {
            k_strlcpy(g_browser.history[i - 1], g_browser.history[i], BR_ADDR_MAX);
        }
        g_browser.history_count = BR_HISTORY_MAX - 1;
        g_browser.history_pos = g_browser.history_count - 1;
    }
    k_strlcpy(g_browser.history[g_browser.history_count], addr, BR_ADDR_MAX);
    g_browser.history_count++;
    g_browser.history_pos = g_browser.history_count - 1;
}

static void kbrowser_fetch(void); /* ileri bildirim */

static void history_go(int delta) {
    int new_pos = g_browser.history_pos + delta;
    if (new_pos < 0 || new_pos >= g_browser.history_count) return;
    g_browser.history_pos = new_pos;
    k_strlcpy(g_browser.addr_buf, g_browser.history[new_pos], BR_ADDR_MAX);
    g_browser.addr_len = (int)k_strlen(g_browser.addr_buf);
    g_browser.redirect_count = 0;
    kbrowser_fetch();
}

/* ===================== Minimal HTML -> Metin (linkler + resimler dahil) ===================== */

/* rel="icon" / "shortcut icon" / "apple-touch-icon" -- hepsini "icon"
 * alt dizesini buyuk/kucuk harf duyarsiz arayarak yakalar. */
static bool ci_contains_icon(const char *s) {
    size_t len = k_strlen(s);
    for (size_t i = 0; i + 4 <= len; i++) {
        bool match = true;
        static const char needle[4] = {'i', 'c', 'o', 'n'};
        for (int j = 0; j < 4; j++) {
            char a = s[i + j];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (a != needle[j]) { match = false; break; }
        }
        if (match) return true;
    }
    return false;
}

static bool tag_is_closing(const char *tag) { return tag[0] == '/'; }

static bool tag_name_is(const char *tag, const char *name) {
    int i = tag_is_closing(tag) ? 1 : 0;
    int j = 0;
    while (name[j] != '\0') {
        char a = tag[i + j];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (a != name[j]) return false;
        j++;
    }
    char after = tag[i + j];
    return after == '\0' || after == ' ' || after == '>' || after == '/';
}

/* tag_buf icinden bir ozniteligin (attr="deger") degerini cikarir. */
static bool extract_attr(const char *tag_buf, const char *attr_name, char *out, size_t out_size) {
    size_t name_len = k_strlen(attr_name);
    const char *p = tag_buf;

    while (*p != '\0') {
        while (*p == ' ') p++;
        if (k_strncmp(p, attr_name, name_len) == 0 && p[name_len] == '=') {
            p += name_len + 1;
            char quote = '\0';
            if (*p == '"' || *p == '\'') { quote = *p; p++; }
            size_t oi = 0;
            while (*p != '\0' && (quote ? (*p != quote) : (*p != ' ' && *p != '>')) && oi < out_size - 1) {
                out[oi++] = *p++;
            }
            out[oi] = '\0';
            return oi > 0;
        }
        while (*p != '\0' && *p != ' ') p++;
    }
    return false;
}

static void br_push_line(kbrowser_state_t *br, char *cur_line, uint8_t *cur_link_ids, int *cur_len,
                          uint8_t active_link_id) {
    if (*cur_len <= 0) return;
    cur_line[*cur_len] = '\0';
    if (br->line_count < BR_LINE_COUNT) {
        k_strlcpy(br->lines[br->line_count], cur_line, BR_COLS);
        k_memcpy(br->line_link_id[br->line_count], cur_link_ids, (size_t)(*cur_len));
        for (int i = *cur_len; i < BR_COLS; i++) br->line_link_id[br->line_count][i] = 0;
        br->line_image_id[br->line_count] = -1;
        br->line_count++;
    }
    (void)active_link_id;
    *cur_len = 0;
}

static void html_to_lines(kbrowser_state_t *br, const char *body) {
    br->line_count = 0;
    br->link_count = 0;
    br->image_count = 0;
    br->page_title[0] = '\0';

    char cur_line[BR_COLS];
    uint8_t cur_link_ids[BR_COLS];
    int cur_len = 0;

    bool in_tag = false;
    char tag_buf[256];
    int tag_len = 0;

    char skip_tag[16];
    skip_tag[0] = '\0';

    bool in_title = false;
    int title_len = 0;

    uint8_t current_link_id = 0; /* 0 = su an bir <a> icinde degiliz */
    bool in_ordered_list = false;
    int  list_item_counter = 0;
    bool in_blockquote = false;

    for (const char *p = body; *p != '\0'; p++) {
        char c = *p;

        if (c == '<') {
            in_tag = true;
            tag_len = 0;
            continue;
        }

        if (in_tag) {
            if (c == '>') {
                in_tag = false;
                if (tag_len >= (int)sizeof(tag_buf)) tag_len = (int)sizeof(tag_buf) - 1;
                tag_buf[tag_len] = '\0';

                if (skip_tag[0] != '\0') {
                    if (tag_is_closing(tag_buf) && tag_name_is(tag_buf, skip_tag)) skip_tag[0] = '\0';
                    continue;
                }

                if (!tag_is_closing(tag_buf) &&
                    (tag_name_is(tag_buf, "script") || tag_name_is(tag_buf, "style"))) {
                    k_strlcpy(skip_tag, tag_name_is(tag_buf, "script") ? "script" : "style", sizeof(skip_tag));
                    continue;
                }

                if (tag_name_is(tag_buf, "title")) {
                    if (!tag_is_closing(tag_buf)) { in_title = true; title_len = 0; }
                    else { in_title = false; br->page_title[title_len] = '\0'; }
                    continue;
                }

                if (tag_name_is(tag_buf, "link") && !tag_is_closing(tag_buf)) {
                    char rel[24];
                    char href[BR_MAX_URL];
                    if (extract_attr(tag_buf, "rel", rel, sizeof(rel)) && ci_contains_icon(rel) &&
                        extract_attr(tag_buf, "href", href, sizeof(href))) {
                        resolve_url(href, br->favicon_url, BR_MAX_URL);
                    }
                    continue;
                }

                if (tag_name_is(tag_buf, "a")) {
                    if (!tag_is_closing(tag_buf)) {
                        char href[BR_MAX_URL];
                        if (extract_attr(tag_buf, "href", href, sizeof(href)) &&
                            br->link_count < BR_MAX_LINKS) {
                            k_strlcpy(br->links[br->link_count].href, href, BR_MAX_URL);
                            br->link_count++;
                            current_link_id = (uint8_t)br->link_count; /* 1-index */
                        }
                    } else {
                        current_link_id = 0;
                    }
                    continue;
                }

                if (tag_name_is(tag_buf, "img")) {
                    char src[BR_MAX_URL];
                    if (extract_attr(tag_buf, "src", src, sizeof(src)) &&
                        br->image_count < BR_MAX_IMAGES) {
                        br_push_line(br, cur_line, cur_link_ids, &cur_len, current_link_id);
                        resolve_url(src, br->images[br->image_count].url, BR_MAX_URL);
                        br->images[br->image_count].requested = false;
                        br->images[br->image_count].loaded = false;
                        if (br->line_count < BR_LINE_COUNT) {
                            br->lines[br->line_count][0] = '\0';
                            br->line_image_id[br->line_count] = (int8_t)br->image_count;
                            br->line_count++;
                        }
                        br->image_count++;
                    }
                    continue;
                }

                if (tag_name_is(tag_buf, "ul")) {
                    br_push_line(br, cur_line, cur_link_ids, &cur_len, current_link_id);
                    if (!tag_is_closing(tag_buf)) { in_ordered_list = false; list_item_counter = 0; }
                    continue;
                }

                if (tag_name_is(tag_buf, "ol")) {
                    br_push_line(br, cur_line, cur_link_ids, &cur_len, current_link_id);
                    if (!tag_is_closing(tag_buf)) { in_ordered_list = true; list_item_counter = 0; }
                    continue;
                }

                if (tag_name_is(tag_buf, "li")) {
                    br_push_line(br, cur_line, cur_link_ids, &cur_len, current_link_id);
                    if (!tag_is_closing(tag_buf)) {
                        char prefix[8];
                        int pn = 0;
                        if (in_ordered_list) {
                            list_item_counter++;
                            int n = list_item_counter;
                            if (n >= 10) prefix[pn++] = (char)('0' + (n / 10) % 10);
                            prefix[pn++] = (char)('0' + n % 10);
                            prefix[pn++] = '.';
                            prefix[pn++] = ' ';
                        } else {
                            prefix[pn++] = '-';
                            prefix[pn++] = ' ';
                        }
                        for (int pi = 0; pi < pn && cur_len < BR_COLS - 1; pi++) {
                            cur_line[cur_len] = prefix[pi];
                            cur_link_ids[cur_len] = 0;
                            cur_len++;
                        }
                    }
                    continue;
                }

                if (tag_name_is(tag_buf, "hr")) {
                    br_push_line(br, cur_line, cur_link_ids, &cur_len, current_link_id);
                    if (br->line_count < BR_LINE_COUNT) {
                        char *dst = br->lines[br->line_count];
                        int n = BR_COLS - 1;
                        for (int k = 0; k < n; k++) dst[k] = '-';
                        dst[n] = '\0';
                        for (int k = 0; k < BR_COLS; k++) br->line_link_id[br->line_count][k] = 0;
                        br->line_image_id[br->line_count] = -1;
                        br->line_count++;
                    }
                    continue;
                }

                if (tag_name_is(tag_buf, "blockquote")) {
                    br_push_line(br, cur_line, cur_link_ids, &cur_len, current_link_id);
                    in_blockquote = !tag_is_closing(tag_buf);
                    continue;
                }

                if (tag_name_is(tag_buf, "br")    || tag_name_is(tag_buf, "p")  ||
                    tag_name_is(tag_buf, "div")   ||
                    tag_name_is(tag_buf, "tr")    ||
                    tag_name_is(tag_buf, "h1") || tag_name_is(tag_buf, "h2") ||
                    tag_name_is(tag_buf, "h3") || tag_name_is(tag_buf, "h4")) {
                    br_push_line(br, cur_line, cur_link_ids, &cur_len, current_link_id);
                }
            } else if (tag_len < (int)sizeof(tag_buf) - 1) {
                tag_buf[tag_len++] = c;
            }
            continue;
        }

        if (skip_tag[0] != '\0') continue;

        if (c == '&') {
            if (k_strncmp(p, "&nbsp;", 6) == 0)      { c = ' '; p += 5; }
            else if (k_strncmp(p, "&amp;", 5) == 0)  { c = '&'; p += 4; }
            else if (k_strncmp(p, "&lt;", 4) == 0)   { c = '<'; p += 3; }
            else if (k_strncmp(p, "&gt;", 4) == 0)   { c = '>'; p += 3; }
            else if (k_strncmp(p, "&quot;", 6) == 0) { c = '"'; p += 5; }
        }

        if (in_title) {
            if (title_len < BR_MAX_TITLE - 1 && c != '\n' && c != '\r' && c != '\t') {
                br->page_title[title_len++] = c;
            }
            continue;
        }

        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        if (c == ' ' && (cur_len == 0 || cur_line[cur_len - 1] == ' ')) continue;

        if (in_blockquote && cur_len == 0 && BR_COLS > 3) {
            cur_line[cur_len] = '>'; cur_link_ids[cur_len] = 0; cur_len++;
            cur_line[cur_len] = ' '; cur_link_ids[cur_len] = 0; cur_len++;
        }

        if (cur_len >= BR_COLS - 1) br_push_line(br, cur_line, cur_link_ids, &cur_len, current_link_id);
        cur_line[cur_len] = c;
        cur_link_ids[cur_len] = current_link_id;
        cur_len++;
    }

    br_push_line(br, cur_line, cur_link_ids, &cur_len, current_link_id);
}

/* ===================== Ham HTTP GET (sayfa + resimler icin ortak) ===================== */

static int http_get_raw(const uint8_t ip_bytes[4], int port, const char *path,
                         const char *host_header, uint8_t *out_buf, size_t out_buf_size) {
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

    char request[256];
    k_strlcpy(request, "GET ", sizeof(request));
    k_strlcat(request, path, sizeof(request));
    k_strlcat(request, " HTTP/1.0\r\nHost: ", sizeof(request));
    k_strlcat(request, host_header, sizeof(request));
    k_strlcat(request, "\r\nConnection: close\r\nAccept-Encoding: gzip\r\n\r\n", sizeof(request));

    k_send(sock, request, k_strlen(request), 0);

    int total = 0;
    int empty_tries = 0;
    for (int tries = 0; tries < 500; tries++) {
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

/* HTTP yanit tamponundan govdeyi (basliklardan sonrasi) bulup dondurur. */
static uint8_t* http_find_body(uint8_t *raw, int total, int *out_body_len) {
    for (int i = 0; i + 3 < total; i++) {
        if (raw[i] == '\r' && raw[i + 1] == '\n' && raw[i + 2] == '\r' && raw[i + 3] == '\n') {
            *out_body_len = total - (i + 4);
            return raw + i + 4;
        }
    }
    *out_body_len = 0;
    return raw;
}

/* "HTTP/1.x NNN ..." durum satirindan 3 haneli kodu okur, hata varsa -1. */
static int http_parse_status_code(const uint8_t *raw, int total) {
    int i = 0;
    while (i < total && raw[i] != ' ') i++;
    i++;
    if (i + 3 > total) return -1;
    if (raw[i] < '0' || raw[i] > '9') return -1;
    return (raw[i] - '0') * 100 + (raw[i + 1] - '0') * 10 + (raw[i + 2] - '0');
}

/* Basliklar bolgesinde (header_len bayt) verilen ismi (buyuk/kucuk harf
 * duyarsiz) arar, degerini out'a yazar. */
static bool http_find_header(const uint8_t *raw, int header_len, const char *name, char *out, size_t out_size) {
    size_t name_len = k_strlen(name);
    int i = 0;
    while (i < header_len) {
        int line_start = i;
        while (i < header_len && raw[i] != '\r' && raw[i] != '\n') i++;
        int line_len = i - line_start;

        if (line_len > (int)name_len) {
            bool match = true;
            for (size_t k = 0; k < name_len; k++) {
                char a = (char)raw[line_start + k];
                char b = name[k];
                if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
                if (a != b) { match = false; break; }
            }
            if (match) {
                int val_start = line_start + (int)name_len;
                while (val_start < i && raw[val_start] == ' ') val_start++;
                int val_len = i - val_start;
                if (val_len >= (int)out_size) val_len = (int)out_size - 1;
                if (val_len > 0) k_memcpy(out, raw + val_start, (size_t)val_len);
                out[val_len > 0 ? val_len : 0] = '\0';
                return true;
            }
        }
        while (i < header_len && (raw[i] == '\r' || raw[i] == '\n')) i++;
    }
    return false;
}

/* ===================== Gzip Icerik Cozumleme (Content-Encoding: gzip) ===================== */

#define BR_GZIP_OUT_CAP (128 * 1024)

/* Buyuk/kucuk harf duyarsiz "gzip" alt-dize kontrolu (basit, k_strstr yok). */
static bool br_header_value_has_gzip(const char *val) {
    size_t len = k_strlen(val);
    for (size_t i = 0; i + 4 <= len; i++) {
        char c0 = val[i], c1 = val[i+1], c2 = val[i+2], c3 = val[i+3];
        if (c0 >= 'A' && c0 <= 'Z') c0 = (char)(c0 - 'A' + 'a');
        if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 - 'A' + 'a');
        if (c2 >= 'A' && c2 <= 'Z') c2 = (char)(c2 - 'A' + 'a');
        if (c3 >= 'A' && c3 <= 'Z') c3 = (char)(c3 - 'A' + 'a');
        if (c0 == 'g' && c1 == 'z' && c2 == 'i' && c3 == 'p') return true;
    }
    return false;
}

/* gzip/deflate ile sikistirilmis govdeyi acar. Basarili olursa yeni
 * kmalloc'lanmis, null-sonlandirilmis bir buffer dondurur (caller kfree
 * etmeli). Basarisiz olursa NULL doner (caller ham govdeyi kullanmaya
 * devam edebilir). */
static char *br_gzip_decompress(const uint8_t *src, int src_len) {
    if (src_len <= 0) return NULL;

    char *out = (char *)kmalloc(BR_GZIP_OUT_CAP);
    if (!out) return NULL;

    z_stream strm;
    k_memset(&strm, 0, sizeof(strm));
    strm.next_in = (Bytef *)src;
    strm.avail_in = (uInt)src_len;
    strm.next_out = (Bytef *)out;
    strm.avail_out = (uInt)(BR_GZIP_OUT_CAP - 1);

    /* windowBits = 15 + 32 -> zlib ve gzip basliklarini otomatik algila */
    if (inflateInit2(&strm, 15 + 32) != Z_OK) {
        kfree(out);
        return NULL;
    }

    int ret = inflate(&strm, Z_FINISH);
    size_t total_out = strm.total_out;
    inflateEnd(&strm);

    if (ret != Z_STREAM_END && ret != Z_OK) {
        kfree(out);
        return NULL;
    }
    if (total_out >= BR_GZIP_OUT_CAP) total_out = BR_GZIP_OUT_CAP - 1;

    out[total_out] = '\0';
    return out;
}


/* ===================== Resim Getirme + Cozumleme ===================== */

typedef struct {
    const uint8_t *data;
    size_t size;
    size_t offset;
} png_mem_reader_t;

static void png_read_from_mem(png_structp png_ptr, png_bytep out, png_size_t count) {
    png_mem_reader_t *r = (png_mem_reader_t *)png_get_io_ptr(png_ptr);
    if (!r) return;
    if (r->offset + count > r->size) count = r->size - r->offset;
    if (count > 0) {
        k_memcpy(out, r->data + r->offset, count);
        r->offset += count;
    }
}

/* PNG baytlarini RGBA piksel arabellegine coder (kmalloc ile ayrilir). */
static bool decode_png_to_rgba(const uint8_t *data, size_t size, uint32_t **out_pixels, int *out_w, int *out_h) {
    png_mem_reader_t reader = { data, size, 0 };

    png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png_ptr) return false;

    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) { png_destroy_read_struct(&png_ptr, NULL, NULL); return false; }

    if (setjmp(png_jmpbuf(png_ptr))) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return false;
    }

    png_set_read_fn(png_ptr, (void *)&reader, png_read_from_mem);
    png_read_info(png_ptr, info_ptr);

    uint32_t width  = png_get_image_width(png_ptr, info_ptr);
    uint32_t height = png_get_image_height(png_ptr, info_ptr);
    png_byte color_type = png_get_color_type(png_ptr, info_ptr);
    png_byte bit_depth  = png_get_bit_depth(png_ptr, info_ptr);

    if (bit_depth == 16) png_set_strip_16(png_ptr);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png_ptr);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png_ptr);
    if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png_ptr);
    if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_add_alpha(png_ptr, 0xFF, PNG_FILLER_AFTER);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png_ptr);
    }

    png_read_update_info(png_ptr, info_ptr);

    size_t row_bytes = png_get_rowbytes(png_ptr, info_ptr);
    uint32_t *pixels = (uint32_t *)kmalloc(width * height * sizeof(uint32_t));
    png_bytep row_tmp = (png_bytep)kmalloc(row_bytes);

    if (!pixels || !row_tmp) {
        if (pixels) kfree(pixels);
        if (row_tmp) kfree(row_tmp);
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return false;
    }

    for (uint32_t y = 0; y < height; y++) {
        png_read_row(png_ptr, row_tmp, NULL);
        for (uint32_t x = 0; x < width; x++) {
            png_bytep px = &(row_tmp[x * 4]);
            pixels[y * width + x] = ((uint32_t)px[3] << 24) | ((uint32_t)px[0] << 16) |
                                     ((uint32_t)px[1] << 8) | (uint32_t)px[2];
        }
    }

    kfree(row_tmp);
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

    *out_pixels = pixels;
    *out_w = (int)width;
    *out_h = (int)height;
    return true;
}

static void blit_rgba(const uint32_t *src, int w, int h, int dest_x, int dest_y) {
    uint32_t *backbuffer = graphics_get_backbuffer();
    if (!backbuffer) return;
    int screen_w = (int)graphics_width();
    int screen_h = (int)graphics_height();

    for (int y = 0; y < h; y++) {
        int py = dest_y + y;
        if (py < 0 || py >= screen_h) continue;
        for (int x = 0; x < w; x++) {
            int px = dest_x + x;
            if (px < 0 || px >= screen_w) continue;
            uint32_t color = src[y * w + x];
            uint8_t a = (uint8_t)(color >> 24);
            if (a == 0) continue;
            uint32_t *dst = &backbuffer[py * screen_w + px];
            if (a == 255) {
                *dst = color;
            } else {
                uint32_t bg = *dst;
                uint32_t rb = (((color & 0x00FF00FF) * a) + ((bg & 0x00FF00FF) * (255 - a))) >> 8;
                uint32_t g  = (((color & 0x0000FF00) * a) + ((bg & 0x0000FF00) * (255 - a))) >> 8;
                *dst = (color & 0xFF000000) | (rb & 0x00FF00FF) | (g & 0x0000FF00);
            }
        }
    }
}

static bool is_png_signature(const uint8_t *data, int len) {
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (len < 8) return false;
    for (int i = 0; i < 8; i++) if (data[i] != sig[i]) return false;
    return true;
}

static bool is_bmp_signature(const uint8_t *data, int len) {
    return len > 2 && data[0] == 'B' && data[1] == 'M';
}

static void fetch_one_image(int idx) {
    br_image_t *img = &g_browser.images[idx];
    img->requested = true;

    uint8_t ip_bytes[4];
    int port = 80;
    char host[64];
    char path[128];
    bool is_https = false;

    if (!parse_address(img->url, ip_bytes, host, sizeof(host), &port, path, sizeof(path), &is_https)) return;

    static uint8_t img_raw[BR_IMG_BUF_SIZE];
    int total = is_https
        ? https_get_raw(ip_bytes, port, path, host, img_raw, sizeof(img_raw))
        : http_get_raw(ip_bytes, port, path, host, img_raw, sizeof(img_raw));
    if (total <= 0) return;

    int body_len = 0;
    uint8_t *body = http_find_body(img_raw, total, &body_len);
    if (body_len <= 0) return;

    if (is_png_signature(body, body_len)) {
        img->is_png = true;
        if (decode_png_to_rgba(body, (size_t)body_len, &img->rgba, &img->width, &img->height)) {
            img->loaded = true;
        }
    } else if (is_bmp_signature(body, body_len)) {
        img->is_png = false;
        uint32_t copy_len = (uint32_t)body_len;
        if (copy_len > sizeof(img->raw_bmp_copy)) copy_len = sizeof(img->raw_bmp_copy);
        k_memcpy(img->raw_bmp_copy, body, copy_len);
        img->raw_bmp_len = copy_len;
        img->loaded = true;
    }
}

static void fetch_all_images(void) {
    for (int i = 0; i < g_browser.image_count; i++) {
        if (!g_browser.images[i].requested) {
            fetch_one_image(i);
        }
    }
}

/* Favicon'u getirir: <link rel="icon"> ile bulunan adres varsa onu,
 * yoksa "/favicon.ico"'yu dener. PNG ise dogrudan, .ico konteyneri ise
 * icindeki ilk gorseli (PNG veya eski stil ham DIB) cikarir. */
static void fetch_favicon(void) {
    char url[BR_MAX_URL];
    if (g_browser.favicon_url[0] != '\0') {
        k_strlcpy(url, g_browser.favicon_url, sizeof(url));
    } else {
        k_strlcpy(url, g_browser.current_host, sizeof(url));
        if (g_browser.current_port != 80) {
            char portbuf[8];
            u32_to_str_br((uint32_t)g_browser.current_port, portbuf);
            k_strlcat(url, ":", sizeof(url));
            k_strlcat(url, portbuf, sizeof(url));
        }
        k_strlcat(url, "/favicon.ico", sizeof(url));
    }

    uint8_t ip_bytes[4];
    int port = 80;
    char host[64];
    char path[128];
    bool is_https = false;
    if (!parse_address(url, ip_bytes, host, sizeof(host), &port, path, sizeof(path), &is_https)) return;

    static uint8_t fav_raw[BR_IMG_BUF_SIZE];
    int total = is_https
        ? https_get_raw(ip_bytes, port, path, host, fav_raw, sizeof(fav_raw))
        : http_get_raw(ip_bytes, port, path, host, fav_raw, sizeof(fav_raw));
    if (total <= 0) return;

    int body_len = 0;
    uint8_t *body = http_find_body(fav_raw, total, &body_len);
    if (body_len <= 0) return;

    br_image_t *fav = &g_browser.favicon;

    if (is_png_signature(body, body_len)) {
        if (decode_png_to_rgba(body, (size_t)body_len, &fav->rgba, &fav->width, &fav->height)) {
            fav->is_png = true;
            fav->loaded = true;
        }
        return;
    }

    /* .ico konteyneri: ICONDIR (6 bayt) + ICONDIRENTRY dizisi (16 bayt/adet) */
    if (body_len < 6 + 16) return;
    uint16_t count = (uint16_t)(body[4] | (body[5] << 8));
    if (count == 0) return;

    const uint8_t *e = body + 6; /* ilk ICONDIRENTRY */
    uint32_t img_size   = (uint32_t)(e[8]  | (e[9]  << 8) | (e[10] << 16) | (e[11] << 24));
    uint32_t img_offset = (uint32_t)(e[12] | (e[13] << 8) | (e[14] << 16) | (e[15] << 24));

    if (img_offset + img_size > (uint32_t)body_len) return;
    const uint8_t *img_data = body + img_offset;

    if (is_png_signature(img_data, (int)img_size)) {
        if (decode_png_to_rgba(img_data, img_size, &fav->rgba, &fav->width, &fav->height)) {
            fav->is_png = true;
            fav->loaded = true;
        }
    } else if (img_size + 14 <= sizeof(fav->raw_bmp_copy)) {
        /* Eski stil .ico: BITMAPINFOHEADER + piksel verisi var ama
         * BITMAPFILEHEADER (14 bayt) yok -- bmp_draw icin sahte bir tane
         * ekliyoruz. NOT: ICO'daki DIB yuksekligi genelde AND maskesi
         * icin 2 katidir; bu basit donusum bunu hesaba katmiyor, bu
         * yuzden bazi eski-stil ikonlar hafif bozuk gorunebilir -- modern
         * PNG tabanli favicon'larda bu sorun yok. */
        uint8_t *dst = fav->raw_bmp_copy;
        dst[0] = 'B'; dst[1] = 'M';
        uint32_t filesize = img_size + 14;
        dst[2] = (uint8_t)(filesize); dst[3] = (uint8_t)(filesize >> 8);
        dst[4] = (uint8_t)(filesize >> 16); dst[5] = (uint8_t)(filesize >> 24);
        dst[6] = 0; dst[7] = 0; dst[8] = 0; dst[9] = 0;
        uint32_t pixel_offset = 14 + 40;
        dst[10] = (uint8_t)(pixel_offset); dst[11] = (uint8_t)(pixel_offset >> 8);
        dst[12] = (uint8_t)(pixel_offset >> 16); dst[13] = (uint8_t)(pixel_offset >> 24);
        k_memcpy(dst + 14, img_data, img_size);
        fav->raw_bmp_len = img_size + 14;
        fav->is_png = false;
        fav->loaded = true;
    }
}

/* ===================== Sayfa Getirme ===================== */

static char g_raw_response[BR_RAW_BUF_SIZE];

static void kbrowser_fetch(void) {
    uint8_t ip_bytes[4];
    int port = 80;
    char host[64];
    char path[128];

    g_browser.status_color = graphics_rgb(220, 200, 80);
    k_strlcpy(g_browser.status, "Baglaniliyor...", sizeof(g_browser.status));

    /* Onceki sayfanin resim belleklerini serbest birak */
    for (int i = 0; i < g_browser.image_count; i++) {
        if (g_browser.images[i].rgba != NULL) {
            kfree(g_browser.images[i].rgba);
            g_browser.images[i].rgba = NULL;
        }
    }
    if (g_browser.favicon.rgba != NULL) {
        kfree(g_browser.favicon.rgba);
        g_browser.favicon.rgba = NULL;
    }
    k_memset(&g_browser.favicon, 0, sizeof(g_browser.favicon));
    g_browser.favicon_url[0] = '\0';

    bool is_https = false;
    if (!parse_address(g_browser.addr_buf, ip_bytes, host, sizeof(host), &port, path, sizeof(path), &is_https)) {
        g_browser.status_color = graphics_rgb(220, 80, 80);
        k_strlcpy(g_browser.status, "Adres cozumlenemedi (gecersiz adres ya da DNS basarisiz)", sizeof(g_browser.status));
        return;
    }

    k_strlcpy(g_browser.current_host, host, sizeof(g_browser.current_host));
    g_browser.current_port = port;
    g_browser.current_is_https = is_https;

    int total = is_https
        ? https_get_raw(ip_bytes, port, path, host, (uint8_t *)g_raw_response, sizeof(g_raw_response))
        : http_get_raw(ip_bytes, port, path, host, (uint8_t *)g_raw_response, sizeof(g_raw_response));
    if (total <= 0) {
        g_browser.status_color = graphics_rgb(220, 80, 80);
        k_strlcpy(g_browser.status, "Baglanti hatasi ya da yanit yok", sizeof(g_browser.status));
        return;
    }

    /* HTTP yonlendirme (3xx + Location) takibi */
    int status_code = http_parse_status_code((const uint8_t *)g_raw_response, total);
    if (status_code >= 300 && status_code < 400) {
        int body_len_tmp = 0;
        uint8_t *body_tmp = http_find_body((uint8_t *)g_raw_response, total, &body_len_tmp);
        int header_len = (int)((uint8_t *)body_tmp - (uint8_t *)g_raw_response) - 4;
        if (header_len < 0) header_len = total;

        char location[BR_MAX_URL];
        if (g_browser.redirect_count < 5 &&
            http_find_header((const uint8_t *)g_raw_response, header_len, "location:", location, sizeof(location))) {

            char resolved[BR_MAX_URL];
            resolve_url(location, resolved, sizeof(resolved));

            g_browser.redirect_count++;
            k_strlcpy(g_browser.addr_buf, resolved, sizeof(g_browser.addr_buf));
            g_browser.addr_len = (int)k_strlen(g_browser.addr_buf);
            kbrowser_fetch(); /* yonlendirme zincirini takip et (max 5) */
            return;
        }
        if (g_browser.redirect_count >= 5) {
            g_browser.status_color = graphics_rgb(220, 80, 80);
            k_strlcpy(g_browser.status, "Cok fazla yonlendirme (dongu olabilir)", sizeof(g_browser.status));
            return;
        }
    }

    int body_len = 0;
    uint8_t *body = http_find_body((uint8_t *)g_raw_response, total, &body_len);

    /* Content-Encoding: gzip kontrolu ve gerekiyorsa cozme */
    int header_len_ce = (int)((uint8_t *)body - (uint8_t *)g_raw_response) - 4;
    if (header_len_ce < 0) header_len_ce = total;

    char content_encoding[32];
    char *decompressed_body = NULL;
    if (http_find_header((const uint8_t *)g_raw_response, header_len_ce,
                          "content-encoding:", content_encoding, sizeof(content_encoding)) &&
        br_header_value_has_gzip(content_encoding)) {
        decompressed_body = br_gzip_decompress(body, body_len);
    }

    html_to_lines(&g_browser, decompressed_body != NULL ? decompressed_body : (const char *)body);

    if (decompressed_body != NULL) {
        kfree(decompressed_body);
    }

    g_browser.scroll_offset = 0;

    if (g_browser.page_title[0] != '\0') {
        gui_window_set_title(g_browser.win_id, g_browser.page_title);
    } else {
        gui_window_set_title(g_browser.win_id, g_browser.addr_buf);
    }

    char numbuf[12];
    u32_to_str_br((uint32_t)g_browser.line_count, numbuf);
    g_browser.status_color = graphics_rgb(80, 220, 120);
    k_strlcpy(g_browser.status, numbuf, sizeof(g_browser.status));
    k_strlcat(g_browser.status, " satir yuklendi", sizeof(g_browser.status));

    fetch_all_images();
    fetch_favicon();
}

static void kbrowser_navigate(const char *new_addr) {
    k_strlcpy(g_browser.addr_buf, new_addr, sizeof(g_browser.addr_buf));
    g_browser.addr_len = (int)k_strlen(g_browser.addr_buf);
    history_push(g_browser.addr_buf);
    g_browser.redirect_count = 0;
    kbrowser_fetch();
}

/* ===================== GUI: Cizim ===================== */

#define BR_NAV_BTN_W 20
#define BR_NAV_BTN_H 20

void kbrowser_draw_cb(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win;

    uint32_t bg_color     = graphics_rgb(24, 26, 32);
    uint32_t addrbar_bg   = graphics_rgb(40, 42, 50);
    uint32_t addr_color   = graphics_rgb(255, 255, 255);
    uint32_t text_color   = graphics_rgb(220, 225, 235);
    uint32_t link_color   = graphics_rgb(100, 170, 255);
    uint32_t cursor_color = graphics_rgb(0, 255, 150);
    uint32_t btn_bg       = graphics_rgb(55, 58, 68);
    uint32_t btn_disabled = graphics_rgb(35, 36, 40);

    graphics_set_clip(cx, cy, cw, ch);
    graphics_fill_rect(cx, cy, cw, ch, bg_color);

    int margin = 8;
    int nav_w = BR_NAV_BTN_W * 2 + 6;
    int addr_bar_h = 24;

    /* Geri / Ileri butonlari */
    bool can_back = g_browser.history_pos > 0;
    bool can_fwd  = g_browser.history_pos < g_browser.history_count - 1;
    graphics_fill_rect(cx + margin, cy + margin, BR_NAV_BTN_W, BR_NAV_BTN_H, can_back ? btn_bg : btn_disabled);
    ui_draw_text("<", cx + margin + 7, cy + margin + 3, text_color, can_back ? btn_bg : btn_disabled, 13.0f);
    graphics_fill_rect(cx + margin + BR_NAV_BTN_W + 4, cy + margin, BR_NAV_BTN_W, BR_NAV_BTN_H, can_fwd ? btn_bg : btn_disabled);
    ui_draw_text(">", cx + margin + BR_NAV_BTN_W + 4 + 7, cy + margin + 3, text_color, can_fwd ? btn_bg : btn_disabled, 13.0f);

    /* Adres cubugu */
    int addr_x = cx + margin + nav_w;
    int addr_w = cw - margin * 2 - nav_w;
    graphics_fill_rect(addr_x, cy + margin, addr_w, addr_bar_h, addrbar_bg);

    int addr_text_x = addr_x + 6;
    if (g_browser.favicon.loaded) {
        int fx = addr_x + 3;
        int fy = cy + margin + 3;
        if (g_browser.favicon.is_png && g_browser.favicon.rgba != NULL) {
            blit_rgba(g_browser.favicon.rgba, g_browser.favicon.width, g_browser.favicon.height, fx, fy);
        } else if (!g_browser.favicon.is_png && g_browser.favicon.raw_bmp_len > 0) {
            bmp_draw(g_browser.favicon.raw_bmp_copy, g_browser.favicon.raw_bmp_len, fx, fy, true);
        }
        addr_text_x = addr_x + 24;
    }

    ui_draw_text(g_browser.addr_buf, addr_text_x, cy + margin + 5, addr_color, addrbar_bg, 14.0f);
    int cursor_x = addr_text_x + (g_browser.addr_len * 8);
    graphics_fill_rect(cursor_x, cy + margin + 5, 2, 14, cursor_color);

    int status_y = cy + margin + addr_bar_h + 6;
    ui_draw_text(g_browser.status, cx + margin, status_y, g_browser.status_color, bg_color, 12.0f);

    int content_y = status_y + 20;
    int line_height = 14;

    int y = content_y;
    for (int i = g_browser.scroll_offset; i < g_browser.line_count; i++) {
        if (y >= cy + ch) break;

        if (g_browser.line_image_id[i] >= 0) {
            br_image_t *img = &g_browser.images[g_browser.line_image_id[i]];
            if (img->loaded) {
                if (img->is_png && img->rgba != NULL) {
                    blit_rgba(img->rgba, img->width, img->height, cx + margin, y);
                    y += img->height + 4;
                } else if (!img->is_png && img->raw_bmp_len > 0) {
                    bmp_draw(img->raw_bmp_copy, img->raw_bmp_len, cx + margin, y, false);
                    y += 80; /* BMP boyutunu onceden bilmiyoruz, sabit bosluk ayir */
                } else {
                    y += line_height;
                }
            } else {
                ui_draw_text("[resim yukleniyor]", cx + margin, y, graphics_rgb(140, 140, 150), bg_color, 12.0f);
                y += line_height;
            }
            continue;
        }

        bool line_has_link = g_browser.line_link_id[i][0] != 0;
        ui_draw_text(g_browser.lines[i], cx + margin, y,
                     line_has_link ? link_color : text_color, bg_color, 14.0f);
        y += line_height;
    }

    graphics_reset_clip();
}

/* ===================== GUI: Klavye / Fare / Kapatma ===================== */

static void kbrowser_on_key(int win_id, char ch, uint8_t scancode) {
    (void)win_id;

    if (scancode == 0x48) { if (g_browser.scroll_offset > 0) g_browser.scroll_offset--; return; }
    if (scancode == 0x50) { if (g_browser.scroll_offset < g_browser.line_count - 1) g_browser.scroll_offset++; return; }

    if (ch == '\n' || ch == '\r') {
        kbrowser_navigate(g_browser.addr_buf);
    } else if (ch == '\b') {
        if (g_browser.addr_len > 0) g_browser.addr_buf[--g_browser.addr_len] = '\0';
    } else if (ch >= 32 && ch <= 126 && g_browser.addr_len < BR_ADDR_MAX - 1) {
        g_browser.addr_buf[g_browser.addr_len++] = ch;
        g_browser.addr_buf[g_browser.addr_len] = '\0';
    }
}

static void kbrowser_on_mouse(int win_id, int x, int y, uint8_t buttons) {
    (void)win_id; (void)buttons;

    int margin = 8;
    int nav_w = BR_NAV_BTN_W * 2 + 6;
    (void)nav_w;

    /* Geri / Ileri butonlarina tiklama (yaklasik yerel koordinat) */
    if (y >= margin - 1 && y <= margin + BR_NAV_BTN_H) {
        if (x >= margin && x <= margin + BR_NAV_BTN_W) { history_go(-1); return; }
        if (x >= margin + BR_NAV_BTN_W + 4 && x <= margin + BR_NAV_BTN_W * 2 + 4) { history_go(1); return; }
    }

    int addr_bar_h = 24;
    int status_y = margin + addr_bar_h + 6;
    int content_y = status_y + 20;
    int line_height = 14;

    if (y < content_y) return;

    int row = (y - content_y) / line_height;
    int line_idx = g_browser.scroll_offset + row;
    if (line_idx < 0 || line_idx >= g_browser.line_count) return;
    if (g_browser.line_image_id[line_idx] >= 0) return;

    int col = (x - margin) / 8;
    if (col < 0 || col >= BR_COLS) return;

    uint8_t link_id = g_browser.line_link_id[line_idx][col];
    if (link_id == 0 || link_id > g_browser.link_count) return;

    char full_addr[BR_MAX_URL];
    resolve_url(g_browser.links[link_id - 1].href, full_addr, sizeof(full_addr));
    kbrowser_navigate(full_addr);
}

static void kbrowser_on_close(int win_id) {
    (void)win_id;
    for (int i = 0; i < g_browser.image_count; i++) {
        if (g_browser.images[i].rgba != NULL) {
            kfree(g_browser.images[i].rgba);
            g_browser.images[i].rgba = NULL;
        }
    }
    if (g_browser.favicon.rgba != NULL) {
        kfree(g_browser.favicon.rgba);
        g_browser.favicon.rgba = NULL;
    }
    g_browser_active = false;
}

void kbrowser_open(void) {
    if (g_browser_active) return;

    int win = opa_window_create("Tarayici", 780, 540, (void*)kbrowser_draw_cb);
    if (win < 0) return;

    k_memset(&g_browser, 0, sizeof(g_browser));
    g_browser.win_id = win;
    g_browser.current_port = 80;

    g_browser.status_color = graphics_rgb(150, 150, 160);
    k_strlcpy(g_browser.status,
              "Adres girip Enter'a basin (ornek: example.com veya 10.0.2.2:8080/)",
              sizeof(g_browser.status));

    gui_set_key_callback(win, kbrowser_on_key);
    gui_set_mouse_callback(win, kbrowser_on_mouse);
    gui_set_close_callback(win, kbrowser_on_close);

    g_browser_active = true;
}
