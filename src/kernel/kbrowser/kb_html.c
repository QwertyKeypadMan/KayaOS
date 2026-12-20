/*
 * kb_html.c - KayaOS tarayici: HTML ayristirma, DOM, CSS ve stil hesabi
 * ---------------------------------------------------------------------
 * Bagimsiz kucuk HTML + CSS motoru:
 *  - Toleransli HTML tokenizer/DOM kurucu (entity, yorum, raw-text,
 *    otomatik kapanan p/li/tr/td etiketleri)
 *  - CSS kural ayristirici (tag/.sinif/#id, torun/cocuk secicileri)
 *  - Kutu modeli stilleri (renk, font, margin/padding, border, width,
 *    text-align, display, list-style, white-space, text-decoration...)
 */
#include "kb_internal.h"
#include "kernel/kstring.h"

kb_doc_t g_kb_doc;

/* =====================================================================
 * KUCUK METIN YARDIMCILARI
 * ===================================================================== */

static bool kb_ws(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

static char kb_low(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static bool kb_ci_eq(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (kb_low(*a) != kb_low(*b)) return false;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static bool kb_ci_starts(const char *s, const char *prefix) {
    while (*prefix) {
        if (kb_low(*s) != kb_low(*prefix)) return false;
        s++; prefix++;
    }
    return true;
}

/* Sinirli uzunlukta buyuk/kucuk harf duyarsiz "needle" aramasi. */
static bool kb_ci_contains_n(const char *s, int slen, const char *needle) {
    int nl = (int)k_strlen(needle);
    if (nl == 0) return true;
    for (int i = 0; i + nl <= slen; i++) {
        int j = 0;
        while (j < nl && kb_low(s[i + j]) == kb_low(needle[j])) j++;
        if (j == nl) return true;
    }
    return false;
}

/* "abc..." ile baslayan, buyuk/kucuk harf duyarsiz karsilastirma (n bayt). */
static bool kb_ci_prefix_n(const char *a, const char *lit, int n) {
    for (int i = 0; i < n; i++) {
        if (kb_low(a[i]) != kb_low(lit[i])) return false;
    }
    return true;
}

/* UTF-8 kod noktasini yazar, yazilan bayt sayisini dondurur. */
static int kb_utf8_put(char *out, uint32_t cp) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    if (cp <= 0x10FFFF) {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        return 4;
    }
    out[0] = '?';
    return 1;
}

/* HTML entity adi -> kod noktasi (0 = bilinmiyor). */
static uint32_t kb_named_entity(const char *name, int len) {
    struct { const char *n; uint32_t cp; } tab[] = {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''},
        {"nbsp", 0xA0}, {"copy", 0xA9}, {"reg", 0xAE}, {"trade", 0x2122},
        {"mdash", 0x2014}, {"ndash", 0x2013}, {"hellip", 0x2026},
        {"laquo", 0xAB}, {"raquo", 0xBB}, {"lsquo", 0x2018}, {"rsquo", 0x2019},
        {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"bull", 0x2022}, {"middot", 0xB7},
        {"deg", 0xB0}, {"euro", 0x20AC}, {"pound", 0xA3}, {"yen", 0xA5},
        {"sect", 0xA7}, {"para", 0xB6}, {"times", 0xD7}, {"divide", 0xF7},
        {"plusmn", 0xB1}, {"frac12", 0xBD}, {"frac14", 0xBC}, {"frac34", 0xBE},
        {"sup2", 0xB2}, {"sup3", 0xB3}, {"micro", 0xB5}, {"cent", 0xA2},
        {"alpha", 0x3B1}, {"beta", 0x3B2}, {"gamma", 0x3B3}, {"pi", 0x3C0},
        {"larr", 0x2190}, {"rarr", 0x2192}, {"uarr", 0x2191}, {"darr", 0x2193},
        {"check", 0x2713}, {"hearts", 0x2665}, {"star", 0x2606},
        {"szlig", 0xDF}, {"ouml", 0xF6}, {"uuml", 0xFC}, {"auml", 0xE4},
        {"Ouml", 0xD6}, {"Uuml", 0xDC}, {"Auml", 0xC4}, {"ccedil", 0xE7},
        {"Ccedil", 0xC7}, {"nbsp;", 0xA0}
    };
    for (unsigned i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        int tl = (int)k_strlen(tab[i].n);
        if (tl == len) {
            int j = 0;
            while (j < len && tab[i].n[j] == name[j]) j++;
            if (j == len) return tab[i].cp;
        }
    }
    return 0;
}

/* Entity'yi cozup out'a yazar; kaynaktan tuketilen bayt sayisini dondurur.
 * Cozulemezse 1 dondurur ve '&' yazar. */
static int kb_decode_entity(const char *s, int remain, char *out, int out_cap, int *out_len) {
    if (remain < 3 || s[0] != '&') { out[(*out_len)++] = '&'; return 1; }
    if (s[1] == '#') {
        int v = 2, cp = 0, digits = 0, base = 10;
        if (v < remain && (s[v] == 'x' || s[v] == 'X')) { base = 16; v++; }
        while (v < remain && digits < 8) {
            char c = s[v];
            int d = -1;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (base == 16 && c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (base == 16 && c >= 'A' && c <= 'F') d = c - 'A' + 10;
            if (d < 0 || d >= base) break;
            cp = cp * base + d;
            digits++;
            v++;
        }
        if (digits > 0 && v < remain && s[v] == ';') {
            char tmp[4];
            int n = kb_utf8_put(tmp, (uint32_t)cp);
            for (int i = 0; i < n && *out_len < out_cap; i++) out[(*out_len)++] = tmp[i];
            return v + 1;
        }
        if (*out_len < out_cap) out[(*out_len)++] = '&';
        return 1;
    }
    int e = 1;
    while (e < remain && e < 20) {
        char c = s[e];
        if (c == ';') break;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
            e = 0; break;
        }
        e++;
    }
    if (e > 1 && e < remain && s[e] == ';') {
        uint32_t cp = kb_named_entity(s + 1, e - 1);
        if (cp != 0) {
            char tmp[4];
            int n = kb_utf8_put(tmp, cp);
            for (int i = 0; i < n && *out_len < out_cap; i++) out[(*out_len)++] = tmp[i];
            return e + 1;
        }
    }
    if (*out_len < out_cap) out[(*out_len)++] = '&';
    return 1;
}

/* Entity cozumleyerek [src, src+len) araligini out'a yazar; uzunluk dondurur. */
static int kb_decode_text(const char *src, int len, char *out, int out_cap) {
    int o = 0, i = 0;
    while (i < len && o < out_cap) {
        if (src[i] == '&') i += kb_decode_entity(src + i, len - i, out, out_cap, &o);
        else out[o++] = src[i++];
    }
    return o;
}

/* =====================================================================
 * TAG ISIMLERI
 * ===================================================================== */

static const char *const kb_tag_names[] = {
#define KB_X_TAG_NAME(e, n) n,
    KB_TAG_LIST(KB_X_TAG_NAME)
#undef KB_X_TAG_NAME
};

const char *kb_node_tag_name(const kb_node_t *node) {
    if (!node) return "";
    if (node->tag < KB_TAG_COUNT && node->tag != KB_TAG_UNKNOWN) return kb_tag_names[node->tag];
    return node->tag_custom ? node->tag_custom : "";
}

static uint16_t kb_tag_lookup(const char *name) {
    for (int i = 1; i < KB_TAG_COUNT; i++) {
        if (kb_ci_eq(name, kb_tag_names[i])) return (uint16_t)i;
    }
    return KB_TAG_UNKNOWN;
}

bool kb_tag_is_void(uint16_t tag) {
    switch (tag) {
        case KB_TAG_BR: case KB_TAG_HR: case KB_TAG_IMG: case KB_TAG_INPUT:
        case KB_TAG_META: case KB_TAG_LINK: case KB_TAG_BASE: case KB_TAG_COL:
        case KB_TAG_SOURCE: case KB_TAG_PARAM: case KB_TAG_AREA: case KB_TAG_EMBED: case KB_TAG_WBR:
            return true;
        default: return false;
    }
}

bool kb_attr_has_class(const char *classes, const char *cls) {
    if (!classes || !cls || !*cls) return false;
    size_t cl = k_strlen(cls);
    const char *p = classes;
    while (*p) {
        while (*p && kb_ws(*p)) p++;
        const char *start = p;
        while (*p && !kb_ws(*p)) p++;
        if ((size_t)(p - start) == cl) {
            size_t i = 0;
            while (i < cl && start[i] == cls[i]) i++;
            if (i == cl) return true;
        }
    }
    return false;
}

/* =====================================================================
 * URL COZUMLEME
 * ===================================================================== */

static void kb_copy(char *dst, size_t cap, const char *src) {
    if (cap == 0) return;
    size_t i = 0;
    while (src && src[i] && i + 1 < cap) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void kb_cat(char *dst, size_t cap, const char *src) {
    size_t l = k_strlen(dst);
    if (l + 1 >= cap) return;
    size_t i = 0;
    while (src && src[i] && l + i + 1 < cap) { dst[l + i] = src[i]; i++; }
    dst[l + i] = '\0';
}

/* Yol uzerindeki ./ ve ../ parcalarini sadelestirir. */
static void kb_normalize_path(const char *in, char *out, size_t out_cap) {
    if (!in || in[0] != '/') { kb_copy(out, out_cap, in ? in : "/"); return; }
    const char *seg[64];
    int seglen[64];
    int sc = 0;
    const char *p = in;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != '/') p++;
        int len = (int)(p - start);
        if (len == 1 && start[0] == '.') continue;
        if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (sc > 0) sc--;
            continue;
        }
        if (sc < 64) { seg[sc] = start; seglen[sc] = len; sc++; }
    }
    size_t o = 0;
    if (out_cap == 0) return;
    out[o++] = '/';
    for (int i = 0; i < sc; i++) {
        if (o + (size_t)seglen[i] + 1 >= out_cap) break;
        for (int j = 0; j < seglen[i]; j++) out[o++] = seg[i][j];
        if (i + 1 < sc && o + 1 < out_cap) out[o++] = '/';
    }
    out[o] = '\0';
}

/* base (mutlak http/https URL) + href -> out. */
bool kb_url_resolve(const char *base, const char *href, char *out, size_t out_size) {
    if (!href) href = "";
    if (!base) base = "";
    while (*href && (unsigned char)*href <= ' ') href++;
    int hl = (int)k_strlen(href);
    while (hl > 0 && (unsigned char)href[hl - 1] <= ' ') hl--;
    if (hl == 0) { kb_copy(out, out_size, base); return true; }

    char scheme[8] = "http";
    char authority[160] = "";
    char base_path[KB_PATH_MAX] = "/";
    const char *bp = base;
    bool base_https = false;
    if (k_strncmp(bp, "https://", 8) == 0) { base_https = true; bp += 8; }
    else if (k_strncmp(bp, "http://", 7) == 0) { bp += 7; }
    kb_copy(scheme, sizeof(scheme), base_https ? "https" : "http");
    int ai = 0;
    while (*bp && *bp != '/' && *bp != '?' && *bp != '#' && ai < (int)sizeof(authority) - 1) {
        authority[ai++] = *bp++;
    }
    authority[ai] = '\0';
    if (*bp == '/') {
        int pi = 0;
        while (*bp && *bp != '?' && *bp != '#' && pi < (int)sizeof(base_path) - 1) {
            base_path[pi++] = *bp++;
        }
        base_path[pi] = '\0';
    }

    /* ozel semalar: oldugu gibi birak */
    if (k_strncmp(href, "http://", 7) == 0 || k_strncmp(href, "https://", 8) == 0 ||
        k_strncmp(href, "mailto:", 7) == 0 || k_strncmp(href, "data:", 5) == 0 ||
        k_strncmp(href, "javascript:", 11) == 0 || href[0] == '#') {
        kb_copy(out, out_size, href);
        return true;
    }

    char tmp[KB_PATH_MAX + KB_URL_MAX];
    if (hl >= 2 && href[0] == '/' && href[1] == '/') {
        /* protokol-goreceli */
        tmp[0] = '\0';
        kb_copy(tmp, sizeof(tmp), scheme);
        kb_cat(tmp, sizeof(tmp), ":");
        char h2[KB_URL_MAX];
        int n = hl < (int)sizeof(h2) - 1 ? hl : (int)sizeof(h2) - 1;
        k_memcpy(h2, href, (size_t)n); h2[n] = '\0';
        kb_cat(tmp, sizeof(tmp), h2);
        kb_copy(out, out_size, tmp);
        return true;
    }
    if (href[0] == '/') {
        tmp[0] = '\0';
        kb_copy(tmp, sizeof(tmp), scheme);
        kb_cat(tmp, sizeof(tmp), "://");
        kb_cat(tmp, sizeof(tmp), authority);
        char suffix[KB_URL_MAX];
        int n = hl < (int)sizeof(suffix) - 1 ? hl : (int)sizeof(suffix) - 1;
        k_memcpy(suffix, href, (size_t)n); suffix[n] = '\0';
        /* yol ? query # frag ayir */
        char pathpart[KB_PATH_MAX];
        int pi = 0, si = 0;
        while (suffix[si] && suffix[si] != '?' && suffix[si] != '#' && pi < (int)sizeof(pathpart) - 1) {
            pathpart[pi++] = suffix[si++];
        }
        pathpart[pi] = '\0';
        char norm[KB_PATH_MAX];
        kb_normalize_path(pathpart, norm, sizeof(norm));
        kb_cat(tmp, sizeof(tmp), norm);
        kb_cat(tmp, sizeof(tmp), suffix + si);
        kb_copy(out, out_size, tmp);
        return true;
    }
    if (href[0] == '?') {
        tmp[0] = '\0';
        kb_copy(tmp, sizeof(tmp), scheme);
        kb_cat(tmp, sizeof(tmp), "://");
        kb_cat(tmp, sizeof(tmp), authority);
        kb_cat(tmp, sizeof(tmp), base_path);
        char suffix[KB_URL_MAX];
        int n = hl < (int)sizeof(suffix) - 1 ? hl : (int)sizeof(suffix) - 1;
        k_memcpy(suffix, href, (size_t)n); suffix[n] = '\0';
        kb_cat(tmp, sizeof(tmp), suffix);
        kb_copy(out, out_size, tmp);
        return true;
    }

    /* gorece yol: base dizini + href */
    char dir[KB_PATH_MAX];
    int last = -1;
    for (int i = 0; base_path[i]; i++) if (base_path[i] == '/') last = i;
    if (last < 0) { kb_copy(dir, sizeof(dir), "/"); }
    else {
        int n = last + 1;
        if (n >= (int)sizeof(dir)) n = (int)sizeof(dir) - 1;
        k_memcpy(dir, base_path, (size_t)n);
        dir[n] = '\0';
    }
    char rel[KB_URL_MAX];
    int n = hl < (int)sizeof(rel) - 1 ? hl : (int)sizeof(rel) - 1;
    k_memcpy(rel, href, (size_t)n); rel[n] = '\0';
    char joined[KB_PATH_MAX + KB_URL_MAX];
    int ji = 0;
    for (int i = 0; dir[i] && ji < (int)sizeof(joined) - 1; i++) joined[ji++] = dir[i];
    int rsi = 0;
    while (rel[rsi] && rel[rsi] != '?' && rel[rsi] != '#' && ji < (int)sizeof(joined) - 1) joined[ji++] = rel[rsi++];
    joined[ji] = '\0';
    char norm[KB_PATH_MAX];
    kb_normalize_path(joined, norm, sizeof(norm));
    tmp[0] = '\0';
    kb_copy(tmp, sizeof(tmp), scheme);
    kb_cat(tmp, sizeof(tmp), "://");
    kb_cat(tmp, sizeof(tmp), authority);
    kb_cat(tmp, sizeof(tmp), norm);
    kb_cat(tmp, sizeof(tmp), rel + rsi);
    kb_copy(out, out_size, tmp);
    return true;
}
/* =====================================================================
 * HAVUZLAR, DOM KURUCULARI
 * ===================================================================== */

static char *kb_text_alloc(kb_doc_t *doc, const char *s, int len) {
    if (len < 0) len = (int)k_strlen(s);
    if (doc->text_used + (size_t)len + 1 > sizeof(doc->text_pool)) return NULL;
    char *dst = doc->text_pool + doc->text_used;
    k_memcpy(dst, s, (size_t)len);
    dst[len] = '\0';
    doc->text_used += (size_t)len + 1;
    return dst;
}

static const char *kb_attr_alloc(kb_doc_t *doc, const char *s, int len) {
    if (len < 0) len = (int)k_strlen(s);
    if (doc->attr_used + (size_t)len + 1 > sizeof(doc->attr_pool)) return NULL;
    char *dst = doc->attr_pool + doc->attr_used;
    k_memcpy(dst, s, (size_t)len);
    dst[len] = '\0';
    doc->attr_used += (size_t)len + 1;
    return dst;
}

const char *kb_intern(kb_doc_t *doc, const char *s, int len) {
    return kb_attr_alloc(doc, s, len);
}

static int kb_node_new(kb_doc_t *doc, uint8_t type, uint16_t tag) {
    if (doc->node_count >= KB_MAX_NODES) return -1;
    int id = doc->node_count++;
    kb_node_t *n = &doc->nodes[id];
    k_memset(n, 0, sizeof(*n));
    n->type = type;
    n->tag = tag;
    n->parent = -1;
    n->first_child = -1;
    n->last_child = -1;
    n->next_sibling = -1;
    n->image_id = -1;
    n->link_id = 0;
    return id;
}

static void kb_node_append(kb_doc_t *doc, int parent, int child) {
    if (parent < 0 || child < 0) return;
    kb_node_t *p = &doc->nodes[parent];
    kb_node_t *c = &doc->nodes[child];
    c->parent = parent;
    c->next_sibling = -1;
    if (p->last_child >= 0) {
        doc->nodes[p->last_child].next_sibling = child;
    } else {
        p->first_child = child;
    }
    p->last_child = child;
}

static int kb_append_text(kb_doc_t *doc, int parent, const char *s, int len) {
    if (parent < 0 || len <= 0) return -1;
    static char tmp[8192];
    int n = kb_decode_text(s, len, tmp, (int)sizeof(tmp) - 1);
    if (n <= 0) return -1;
    const char *stored = kb_text_alloc(doc, tmp, n);
    if (!stored) return -1;
    int id = kb_node_new(doc, 2, KB_TAG_UNKNOWN);
    if (id < 0) return -1;
    doc->nodes[id].text = stored;
    doc->nodes[id].text_len = n;
    kb_node_append(doc, parent, id);
    return id;
}

/* =====================================================================
 * CSS DEGER AYRISTIRICILARI
 * ===================================================================== */

#define KB_KW_INHERIT       1
#define KB_KW_INITIAL       2
#define KB_KW_CURRENTCOLOR  3
#define KB_KW_NORMAL        4
#define KB_KW_BOLD          5
#define KB_KW_ITALIC        6
#define KB_KW_AUTO          7
#define KB_KW_NONE          8
#define KB_KW_TRANSPARENT   9
#define KB_KW_SMALLER       10
#define KB_KW_LARGER        11
/* Numaralandirilmis ozelliklerde (display, text-align...) inherit/initial
 * degerleri normal degerlerle cakismasin diye yuksek kodlar kullanilir. */
#define KB_KWI_INHERIT      1000
#define KB_KWI_INITIAL      1001

#define KB_DECLF_IMPORTANT  1

enum {
    SH_MARGIN = 100,
    SH_PADDING,
    SH_BORDER,
    SH_BORDER_TOP,
    SH_BORDER_RIGHT,
    SH_BORDER_BOTTOM,
    SH_BORDER_LEFT,
    SH_BORDER_WIDTH,
    SH_BORDER_COLOR,
    SH_BACKGROUND,
    SH_FONT,
    SH_LIST_STYLE
};

typedef struct { const char *name; uint16_t prop; } kb_prop_name_t;

static const kb_prop_name_t kb_prop_names[] = {
    {"color", KB_P_COLOR},
    {"background", SH_BACKGROUND},
    {"background-color", KB_P_BG_COLOR},
    {"font-size", KB_P_FONT_SIZE},
    {"font-weight", KB_P_FONT_WEIGHT},
    {"font-style", KB_P_FONT_STYLE},
    {"line-height", KB_P_LINE_HEIGHT},
    {"text-align", KB_P_TEXT_ALIGN},
    {"text-decoration", KB_P_TEXT_DECORATION},
    {"text-decoration-line", KB_P_TEXT_DECORATION},
    {"text-transform", KB_P_TEXT_TRANSFORM},
    {"display", KB_P_DISPLAY},
    {"visibility", KB_P_VISIBILITY},
    {"white-space", KB_P_WHITE_SPACE},
    {"width", KB_P_WIDTH},
    {"max-width", KB_P_MAX_WIDTH},
    {"height", KB_P_HEIGHT},
    {"min-height", KB_P_MIN_HEIGHT},
    {"margin", SH_MARGIN},
    {"margin-top", KB_P_MARGIN_TOP},
    {"margin-right", KB_P_MARGIN_RIGHT},
    {"margin-bottom", KB_P_MARGIN_BOTTOM},
    {"margin-left", KB_P_MARGIN_LEFT},
    {"padding", SH_PADDING},
    {"padding-top", KB_P_PADDING_TOP},
    {"padding-right", KB_P_PADDING_RIGHT},
    {"padding-bottom", KB_P_PADDING_BOTTOM},
    {"padding-left", KB_P_PADDING_LEFT},
    {"border", SH_BORDER},
    {"border-top", SH_BORDER_TOP},
    {"border-right", SH_BORDER_RIGHT},
    {"border-bottom", SH_BORDER_BOTTOM},
    {"border-left", SH_BORDER_LEFT},
    {"border-width", SH_BORDER_WIDTH},
    {"border-color", SH_BORDER_COLOR},
    {"border-top-width", KB_P_BORDER_TOP_W},
    {"border-right-width", KB_P_BORDER_RIGHT_W},
    {"border-bottom-width", KB_P_BORDER_BOTTOM_W},
    {"border-left-width", KB_P_BORDER_LEFT_W},
    {"border-radius", KB_P_BORDER_RADIUS},
    {"box-sizing", KB_P_BOX_SIZING},
    {"list-style", SH_LIST_STYLE},
    {"list-style-type", KB_P_LIST_STYLE_TYPE},
    {"font", SH_FONT},
    {"overflow", KB_P_OVERFLOW}
};

static uint16_t kb_prop_lookup(const char *name) {
    for (unsigned i = 0; i < sizeof(kb_prop_names) / sizeof(kb_prop_names[0]); i++) {
        if (kb_ci_eq(name, kb_prop_names[i].name)) return kb_prop_names[i].prop;
    }
    return 0;
}

static void kb_decl_add(kb_doc_t *doc, uint16_t prop, uint8_t kind, int32_t ival,
                        float fval, bool important) {
    if (doc->decl_count >= KB_MAX_DECLS || prop == 0) return;
    kb_decl_t *d = &doc->decls[doc->decl_count++];
    d->prop = prop;
    d->kind = kind;
    d->flags = important ? KB_DECLF_IMPORTANT : 0;
    d->ival = ival;
    d->fval = fval;
}

static int kb_low_len(const char *s, int len, char *out, int cap) {
    int n = len < cap - 1 ? len : cap - 1;
    for (int i = 0; i < n; i++) out[i] = kb_low(s[i]);
    out[n] = '\0';
    return n;
}

/* Ondalikli sayi oku: basariliysa tuketilen karakter sayisini dondurur. */
static int kb_parse_num(const char *s, int len, float *out) {
    int i = 0;
    bool neg = false;
    if (i < len && (s[i] == '+' || s[i] == '-')) { neg = s[i] == '-'; i++; }
    float v = 0.0f;
    int digits = 0;
    while (i < len && s[i] >= '0' && s[i] <= '9') { v = v * 10.0f + (float)(s[i] - '0'); i++; digits++; }
    if (i < len && s[i] == '.') {
        i++;
        float frac = 0.1f;
        while (i < len && s[i] >= '0' && s[i] <= '9') { v += (float)(s[i] - '0') * frac; frac *= 0.1f; i++; digits++; }
    }
    if (digits == 0) return 0;
    *out = neg ? -v : v;
    return i;
}

/* Uzunluk degeri: kind=KB_VAL_*, ival=px/yuzde, fval=em/rem/pt. */
static bool kb_parse_length_n(const char *s, int len, uint8_t *kind, int32_t *ival, float *fval) {
    while (len > 0 && kb_ws(s[0])) { s++; len--; }
    while (len > 0 && kb_ws(s[len - 1])) len--;
    if (len <= 0) return false;
    char buf[32];
    int n = kb_low_len(s, len, buf, sizeof(buf));
    if (kb_ci_eq(buf, "auto")) { *kind = KB_VAL_AUTO; *ival = 0; *fval = 0; return true; }
    if (kb_ci_eq(buf, "none")) { *kind = KB_VAL_KEYWORD; *ival = KB_KW_NONE; *fval = 0; return true; }
    if (kb_ci_eq(buf, "normal")) { *kind = KB_VAL_KEYWORD; *ival = KB_KW_NORMAL; *fval = 0; return true; }
    if (kb_ci_eq(buf, "inherit")) { *kind = KB_VAL_KEYWORD; *ival = KB_KW_INHERIT; *fval = 0; return true; }
    float v = 0.0f;
    int used = kb_parse_num(buf, n, &v);
    if (used <= 0) return false;
    const char *unit = buf + used;
    int ul = n - used;
    if (ul == 0) {
        if (v == 0.0f) { *kind = KB_VAL_PX; *ival = 0; *fval = 0; return true; }
        *kind = KB_VAL_NUM; *fval = v; *ival = (int32_t)v; return true;
    }
    if (ul == 2 && unit[0] == 'p' && unit[1] == 'x') { *kind = KB_VAL_PX; *ival = (int32_t)(v + (v < 0 ? -0.5f : 0.5f)); *fval = v; return true; }
    if (ul == 2 && unit[0] == 'p' && unit[1] == 't') { *kind = KB_VAL_PT; *fval = v; *ival = (int32_t)(v * 4.0f / 3.0f + 0.5f); return true; }
    if (ul == 2 && unit[0] == 'e' && unit[1] == 'm') { *kind = KB_VAL_EM; *fval = v; *ival = (int32_t)v; return true; }
    if (ul == 3 && unit[0] == 'r' && unit[1] == 'e' && unit[2] == 'm') { *kind = KB_VAL_REM; *fval = v; *ival = (int32_t)v; return true; }
    if (ul == 1 && unit[0] == '%') { *kind = KB_VAL_PCT; *ival = (int32_t)(v + (v < 0 ? -0.5f : 0.5f)); *fval = v; return true; }
    if (ul == 2 && unit[0] == 'c' && unit[1] == 'h') { *kind = KB_VAL_PX; *ival = (int32_t)(v * 7.5f + 0.5f); *fval = v; return true; }
    if ((ul == 2 && unit[0] == 'v' && (unit[1] == 'w' || unit[1] == 'h'))) { *kind = KB_VAL_PX; *ival = (int32_t)(v * 6.0f + 0.5f); *fval = v; return true; }
    return false;
}

static int kb_hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Renk cozumleme: basariliysa true; out=0xRRGGBB, transparent/currentcolor bayraklari. */
static bool kb_parse_color_n(const char *s, int len, uint32_t *out, bool *transparent, bool *current) {
    while (len > 0 && kb_ws(s[0])) { s++; len--; }
    while (len > 0 && kb_ws(s[len - 1])) len--;
    *transparent = false; *current = false;
    if (len <= 0) return false;
    if (s[0] == '#') {
        int digits = len - 1;
        if (digits != 3 && digits != 6) return false;
        uint32_t v = 0;
        for (int i = 1; i < len; i++) {
            int h = kb_hexval(s[i]);
            if (h < 0) return false;
            v = (v << 4) | (uint32_t)h;
        }
        if (digits == 3) {
            uint32_t r = (v >> 8) & 0xF, g = (v >> 4) & 0xF, b = v & 0xF;
            v = ((r << 4 | r) << 16) | ((g << 4 | g) << 8) | (b << 4 | b);
        }
        *out = v & 0xFFFFFF;
        return true;
    }
    char buf[40];
    int n = kb_low_len(s, len, buf, sizeof(buf));
    if (kb_ci_starts(buf, "rgb(") || kb_ci_starts(buf, "rgba(")) {
        int r = 0, g = 0, b = 0, a = 255, part = 0, val = 0, digits = 0;
        for (int i = 0; i <= n; i++) {
            char c = buf[i];
            if (c >= '0' && c <= '9') { val = val * 10 + (c - '0'); digits++; continue; }
            if (c == ',' || c == ')' || c == '\0') {
                if (digits != 0) {
                    if (part == 0) r = val; else if (part == 1) g = val; else if (part == 2) b = val; else if (part == 3) a = val;
                    part++;
                }
                val = 0; digits = 0;
                if (c == ')' || c == '\0') break;
            }
        }
        if (part < 3) return false;
        if (r < 0) r = 0;
        if (r > 255) r = 255;
        if (g < 0) g = 0;
        if (g > 255) g = 255;
        if (b < 0) b = 0;
        if (b > 255) b = 255;
        if (part >= 4 && a == 0) { *transparent = true; *out = 0; return true; }
        *out = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        return true;
    }
    if (kb_ci_eq(buf, "transparent")) { *transparent = true; *out = 0; return true; }
    if (kb_ci_eq(buf, "currentcolor")) { *current = true; *out = 0; return true; }
    struct { const char *n; uint32_t v; } names[] = {
        {"black", 0x000000}, {"white", 0xFFFFFF}, {"red", 0xFF0000}, {"green", 0x008000},
        {"lime", 0x00FF00}, {"blue", 0x0000FF}, {"yellow", 0xFFFF00}, {"cyan", 0x00FFFF},
        {"aqua", 0x00FFFF}, {"magenta", 0xFF00FF}, {"fuchsia", 0xFF00FF}, {"gray", 0x808080},
        {"grey", 0x808080}, {"silver", 0xC0C0C0}, {"maroon", 0x800000}, {"olive", 0x808000},
        {"teal", 0x008080}, {"navy", 0x000080}, {"purple", 0x800080}, {"orange", 0xFFA500},
        {"pink", 0xFFC0CB}, {"brown", 0xA52A2A}, {"gold", 0xFFD700}, {"lightgray", 0xD3D3D3},
        {"lightgrey", 0xD3D3D3}, {"darkgray", 0xA9A9A9}, {"darkgrey", 0xA9A9A9},
        {"whitesmoke", 0xF5F5F5}, {"gainsboro", 0xDCDCDC}, {"beige", 0xF5F5DC},
        {"ivory", 0xFFFFF0}, {"khaki", 0xF0E68C}, {"lavender", 0xE6E6FA}, {"salmon", 0xFA8072},
        {"tomato", 0xFF6347}, {"coral", 0xFF7F50}, {"crimson", 0xDC143C}, {"indigo", 0x4B0082},
        {"violet", 0xEE82EE}, {"plum", 0xDDA0DD}, {"orchid", 0xDA70D6}, {"tan", 0xD2B48C},
        {"turquoise", 0x40E0D0}, {"skyblue", 0x87CEEB}, {"steelblue", 0x4682B4},
        {"royalblue", 0x4169E1}, {"dodgerblue", 0x1E90FF}, {"firebrick", 0xB22222},
        {"forestgreen", 0x228B22}, {"seagreen", 0x2E8B57}, {"midnightblue", 0x191970},
        {"aliceblue", 0xF0F8FF}, {"mintcream", 0xF5FFFA}, {"snow", 0xFFFAFA},
        {"linen", 0xFAF0E6}, {"wheat", 0xF5DEB3}, {"chocolate", 0xD2691E},
        {"sienna", 0xA0522D}, {"peru", 0xCD853F}, {"slategray", 0x708090},
        {"dimgray", 0x696969}, {"darkslategray", 0x2F4F4F}, {"lightblue", 0xADD8E6},
        {"lightgreen", 0x90EE90}, {"lightyellow", 0xFFFFE0}, {"lightcyan", 0xE0FFFF},
        {"lightpink", 0xFFB6C1}, {"palegreen", 0x98FB98}, {"powderblue", 0xB0E0E6},
        {"mediumblue", 0x0000CD}, {"darkblue", 0x00008B}, {"darkred", 0x8B0000},
        {"darkgreen", 0x006400}, {"darkorange", 0xFF8C00}, {"darkviolet", 0x9400D3}
    };
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (kb_ci_eq(buf, names[i].n)) { *out = names[i].v; return true; }
    }
    return false;
}

/* Boslukla ayrilmis token'lara boler; parantez ici bosluklar korunur. */
static int kb_split_tokens(const char *v, int len, char toks[][64], int max_toks, int *tlens) {
    int count = 0, i = 0;
    while (i < len && count < max_toks) {
        while (i < len && kb_ws(v[i])) i++;
        if (i >= len) break;
        int o = 0, depth = 0;
        while (i < len && o < 63) {
            char c = v[i];
            if (c == '(') depth++;
            else if (c == ')' && depth > 0) depth--;
            if (depth == 0 && (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '/' || c == ',')) break;
            toks[count][o++] = c;
            i++;
        }
        toks[count][o] = '\0';
        tlens[count] = o;
        if (o > 0) count++;
        if (i < len && v[i] == '/') i++;
        if (i < len && v[i] == ',') i++;
    }
    return count;
}
/* =====================================================================
 * CSS BILDIRIM DEGERLERI -> kb_decl_t
 * ===================================================================== */

static bool kb_kw_is(const char *buf, const char *kw) { return kb_ci_eq(buf, kw); }

static void kb_add_color_prop(kb_doc_t *doc, uint16_t prop, const char *v, int len, bool imp) {
    uint32_t rgb = 0; bool tr = false, cur = false;
    if (kb_parse_color_n(v, len, &rgb, &tr, &cur)) {
        if (tr) kb_decl_add(doc, prop, KB_VAL_TRANSPARENT, 0, 0, imp);
        else if (cur) kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KW_CURRENTCOLOR, 0, imp);
        else kb_decl_add(doc, prop, KB_VAL_COLOR, (int32_t)rgb, 0, imp);
        return;
    }
    char buf[24];
    kb_low_len(v, len, buf, sizeof(buf));
    /* basit trim */
    int bl = (int)k_strlen(buf);
    int a = 0; while (a < bl && kb_ws(buf[a])) a++;
    while (bl > a && kb_ws(buf[bl - 1])) bl--;
    if (bl - a == 7 && kb_ci_prefix_n(buf + a, "inherit", 7)) kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KW_INHERIT, 0, imp);
    else if (bl - a == 7 && kb_ci_prefix_n(buf + a, "initial", 7)) kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KW_INITIAL, 0, imp);
}

static void kb_add_length_prop(kb_doc_t *doc, uint16_t prop, const char *v, int len, bool imp, bool allow_auto) {
    uint8_t kind = KB_VAL_NONE; int32_t iv = 0; float fv = 0;
    if (!kb_parse_length_n(v, len, &kind, &iv, &fv)) return;
    if (kind == KB_VAL_KEYWORD) {
        if (iv == KB_KW_INHERIT || iv == KB_KW_NONE || iv == KB_KW_AUTO) kb_decl_add(doc, prop, kind, iv, fv, imp);
        return;
    }
    if (kind == KB_VAL_AUTO && !allow_auto) return;
    if (kind == KB_VAL_NUM) return;
    kb_decl_add(doc, prop, kind, iv, fv, imp);
}

static void kb_add_font_size(kb_doc_t *doc, const char *v, int len, bool imp) {
    char buf[24];
    kb_low_len(v, len, buf, sizeof(buf));
    /* trim */
    int bl = (int)k_strlen(buf), a = 0;
    while (a < bl && kb_ws(buf[a])) a++;
    while (bl > a && kb_ws(buf[bl - 1])) bl--;
    struct { const char *n; float px; } kws[] = {
        {"xx-small", 9}, {"x-small", 10}, {"small", 13}, {"medium", 15},
        {"large", 18}, {"x-large", 24}, {"xx-large", 32}
    };
    for (unsigned i = 0; i < sizeof(kws) / sizeof(kws[0]); i++) {
        if (kb_ci_eq(buf + a, kws[i].n)) { kb_decl_add(doc, KB_P_FONT_SIZE, KB_VAL_PX, (int32_t)kws[i].px, kws[i].px, imp); return; }
    }
    if (kb_ci_eq(buf + a, "smaller")) { kb_decl_add(doc, KB_P_FONT_SIZE, KB_VAL_EM, 0, 0.85f, imp); return; }
    if (kb_ci_eq(buf + a, "larger")) { kb_decl_add(doc, KB_P_FONT_SIZE, KB_VAL_EM, 0, 1.2f, imp); return; }
    if (kb_ci_eq(buf + a, "inherit")) { kb_decl_add(doc, KB_P_FONT_SIZE, KB_VAL_KEYWORD, KB_KW_INHERIT, 0, imp); return; }
    uint8_t kind = KB_VAL_NONE; int32_t iv = 0; float fv = 0;
    if (kb_parse_length_n(v, len, &kind, &iv, &fv) && kind != KB_VAL_AUTO && kind != KB_VAL_KEYWORD)
        kb_decl_add(doc, KB_P_FONT_SIZE, kind, iv, fv, imp);
}

static void kb_expand_4(kb_doc_t *doc, const uint16_t props[4], const char *v, int len, bool imp, bool allow_auto) {
    char toks[4][64]; int tl[4];
    int n = kb_split_tokens(v, len, toks, 4, tl);
    if (n <= 0) return;
    for (int side = 0; side < 4; side++) {
        int idx = 0;
        if (n == 1) idx = 0;
        else if (n == 2) idx = (side == 0 || side == 2) ? 0 : 1;
        else if (n == 3) idx = (side == 0) ? 0 : ((side == 2) ? 2 : 1);
        else idx = side;
        kb_add_length_prop(doc, props[side], toks[idx], tl[idx], imp, allow_auto);
    }
}

static const uint16_t kb_margin_props[4] = { KB_P_MARGIN_TOP, KB_P_MARGIN_RIGHT, KB_P_MARGIN_BOTTOM, KB_P_MARGIN_LEFT };
static const uint16_t kb_padding_props[4] = { KB_P_PADDING_TOP, KB_P_PADDING_RIGHT, KB_P_PADDING_BOTTOM, KB_P_PADDING_LEFT };
static const uint16_t kb_border_props[4] = { KB_P_BORDER_TOP_W, KB_P_BORDER_RIGHT_W, KB_P_BORDER_BOTTOM_W, KB_P_BORDER_LEFT_W };

/* border / border-top gibi kisaltmalar: genislik, renk, stil token'lari. */
static void kb_add_border_shorthand(kb_doc_t *doc, const uint16_t props[4], int prop_count,
                                    const char *v, int len, bool imp) {
    char toks[6][64]; int tl[6];
    int n = kb_split_tokens(v, len, toks, 6, tl);
    uint8_t wkind = KB_VAL_PX; int32_t wiv = 0; float wfv = 0; bool has_w = false;
    bool has_style = false, style_none = false;
    uint32_t c_rgb = 0; bool c_tr = false, c_cur = false, has_color = false, has_custom_color = false;
    for (int i = 0; i < n; i++) {
        if (kb_ci_eq(toks[i], "none") || kb_ci_eq(toks[i], "hidden")) { has_style = true; style_none = true; continue; }
        if (kb_ci_eq(toks[i], "solid") || kb_ci_eq(toks[i], "dashed") || kb_ci_eq(toks[i], "dotted") ||
            kb_ci_eq(toks[i], "double") || kb_ci_eq(toks[i], "groove") || kb_ci_eq(toks[i], "ridge") ||
            kb_ci_eq(toks[i], "inset") || kb_ci_eq(toks[i], "outset")) { has_style = true; continue; }
        if (kb_ci_eq(toks[i], "thin") || kb_ci_eq(toks[i], "medium") || kb_ci_eq(toks[i], "thick")) {
            has_w = true; wkind = KB_VAL_PX;
            wiv = kb_ci_eq(toks[i], "thin") ? 1 : (kb_ci_eq(toks[i], "medium") ? 3 : 5);
            continue;
        }
        uint8_t k = KB_VAL_NONE; int32_t iv = 0; float fv = 0;
        if (!has_w && kb_parse_length_n(toks[i], tl[i], &k, &iv, &fv) &&
            (k == KB_VAL_PX || k == KB_VAL_PT || k == KB_VAL_EM || k == KB_VAL_REM)) {
            has_w = true; wkind = k; wiv = iv; wfv = fv; continue;
        }
        if (kb_parse_color_n(toks[i], tl[i], &c_rgb, &c_tr, &c_cur)) {
            has_color = true; has_custom_color = c_tr || c_cur || (c_rgb != 0); continue;
        }
    }
    (void)has_color;
    if (style_none) { wkind = KB_VAL_PX; wiv = 0; wfv = 0; has_w = true; }
    else if (!has_w && has_style) { wkind = KB_VAL_PX; wiv = 3; }
    if (has_w) {
        for (int i = 0; i < prop_count; i++)
            kb_decl_add(doc, props[i], wkind, wiv, wfv, imp);
    }
    if (has_custom_color) {
        if (c_tr) kb_decl_add(doc, KB_P_BORDER_COLOR, KB_VAL_TRANSPARENT, 0, 0, imp);
        else if (c_cur) kb_decl_add(doc, KB_P_BORDER_COLOR, KB_VAL_KEYWORD, KB_KW_CURRENTCOLOR, 0, imp);
        else kb_decl_add(doc, KB_P_BORDER_COLOR, KB_VAL_COLOR, (int32_t)c_rgb, 0, imp);
    }
}

/* Sonunda !important varsa ayirir; yorumlari temizleyip degeri val'e kopyalar. */
static int kb_clean_css_value(const char *v, int len, char *out, int cap, bool *important) {
    int o = 0, i = 0;
    *important = false;
    while (i < len) {
        if (i + 1 < len && v[i] == '/' && v[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(v[i] == '*' && v[i + 1] == '/')) i++;
            i += 2;
            continue;
        }
        if (o < cap - 1) out[o++] = v[i];
        i++;
    }
    out[o] = '\0';
    while (o > 0 && kb_ws(out[o - 1])) o--;
    /* !important */
    int p = o;
    while (p > 0 && ((out[p - 1] >= 'a' && out[p - 1] <= 'z') || (out[p - 1] >= 'A' && out[p - 1] <= 'Z'))) p--;
    if (p > 0 && p < o && kb_ci_eq(out + p, "important")) {
        int q = p - 1;
        while (q > 0 && kb_ws(out[q - 1])) q--;
        if (q >= 0 && out[q] == '!') {
            *important = true;
            o = q;
            while (o > 0 && kb_ws(out[o - 1])) o--;
        }
    }
    out[o] = '\0';
    int a = 0;
    while (a < o && kb_ws(out[a])) a++;
    if (a > 0) k_memmove(out, out + a, (size_t)(o - a + 1));
    return o - a;
}
static void kb_add_decl_from_value(kb_doc_t *doc, uint16_t prop, const char *raw, int rawlen) {
    char val[512];
    bool imp = false;
    int n = kb_clean_css_value(raw, rawlen, val, (int)sizeof(val), &imp);
    if (n <= 0) return;

    switch (prop) {
        case SH_MARGIN:
            kb_expand_4(doc, kb_margin_props, val, n, imp, true); return;
        case SH_PADDING:
            kb_expand_4(doc, kb_padding_props, val, n, imp, false); return;
        case SH_BORDER:
            kb_add_border_shorthand(doc, kb_border_props, 4, val, n, imp); return;
        case SH_BORDER_TOP: {
            static const uint16_t p[1] = { KB_P_BORDER_TOP_W };
            kb_add_border_shorthand(doc, p, 1, val, n, imp); return;
        }
        case SH_BORDER_RIGHT: {
            static const uint16_t p[1] = { KB_P_BORDER_RIGHT_W };
            kb_add_border_shorthand(doc, p, 1, val, n, imp); return;
        }
        case SH_BORDER_BOTTOM: {
            static const uint16_t p[1] = { KB_P_BORDER_BOTTOM_W };
            kb_add_border_shorthand(doc, p, 1, val, n, imp); return;
        }
        case SH_BORDER_LEFT: {
            static const uint16_t p[1] = { KB_P_BORDER_LEFT_W };
            kb_add_border_shorthand(doc, p, 1, val, n, imp); return;
        }
        case SH_BORDER_WIDTH: {
            char toks[4][64]; int tl[4];
            int c = kb_split_tokens(val, n, toks, 4, tl);
            if (c <= 0) return;
            for (int side = 0; side < 4; side++) {
                int idx = (c == 1) ? 0 : (c == 2 ? ((side == 0 || side == 2) ? 0 : 1)
                          : (c == 3 ? (side == 0 ? 0 : (side == 2 ? 2 : 1)) : side));
                const char *t = toks[idx];
                if (kb_ci_eq(t, "thin")) kb_add_length_prop(doc, kb_border_props[side], "1px", 3, imp, false);
                else if (kb_ci_eq(t, "medium")) kb_add_length_prop(doc, kb_border_props[side], "3px", 3, imp, false);
                else if (kb_ci_eq(t, "thick")) kb_add_length_prop(doc, kb_border_props[side], "5px", 3, imp, false);
                else kb_add_length_prop(doc, kb_border_props[side], toks[idx], tl[idx], imp, false);
            }
            return;
        }
        case SH_BORDER_COLOR:
            kb_add_color_prop(doc, KB_P_BORDER_COLOR, val, n, imp); return;
        case SH_BACKGROUND: {
            char toks[8][64]; int tl[8];
            int c = kb_split_tokens(val, n, toks, 8, tl);
            for (int i = 0; i < c; i++) {
                uint32_t rgb; bool tr, cur;
                if (kb_parse_color_n(toks[i], tl[i], &rgb, &tr, &cur)) {
                    if (tr) kb_decl_add(doc, KB_P_BG_COLOR, KB_VAL_TRANSPARENT, 0, 0, imp);
                    else if (!cur) kb_decl_add(doc, KB_P_BG_COLOR, KB_VAL_COLOR, (int32_t)rgb, 0, imp);
                    return;
                }
            }
            return;
        }
        case SH_FONT: {
            char toks[8][64]; int tl[8];
            int c = kb_split_tokens(val, n, toks, 8, tl);
            float lh = 0; bool has_lh = false;
            for (int i = 0; i < c; i++) {
                char *t = toks[i];
                int tlen = tl[i];
                if (kb_ci_eq(t, "bold") || kb_ci_eq(t, "bolder")) { kb_decl_add(doc, KB_P_FONT_WEIGHT, KB_VAL_NUM, 700, 700, imp); continue; }
                if (kb_ci_eq(t, "italic") || kb_ci_eq(t, "oblique")) { kb_decl_add(doc, KB_P_FONT_STYLE, KB_VAL_KEYWORD, 1, 0, imp); continue; }
                float wnum = 0;
                if (kb_parse_num(t, tlen, &wnum) == tlen && wnum >= 100 && wnum <= 900) {
                    kb_decl_add(doc, KB_P_FONT_WEIGHT, KB_VAL_NUM, (int32_t)wnum, wnum, imp); continue;
                }
                /* 14px/1.5 gibi birlesik olabilir */
                char *slash = NULL;
                for (int k = 0; k < tlen; k++) if (t[k] == '/') { slash = t + k; break; }
                int szlen = slash ? (int)(slash - t) : tlen;
                if (kb_ci_eq(t, "normal") || kb_ci_eq(t, "small-caps")) continue;
                uint8_t k = KB_VAL_NONE; int32_t iv = 0; float fv = 0;
                if (kb_parse_length_n(t, szlen, &k, &iv, &fv) &&
                    (k == KB_VAL_PX || k == KB_VAL_PT || k == KB_VAL_EM || k == KB_VAL_REM || k == KB_VAL_PCT)) {
                    kb_add_font_size(doc, t, szlen, imp);
                    if (slash) {
                        int llen = tlen - szlen - 1;
                        uint8_t lk = KB_VAL_NONE; int32_t liv = 0; float lfv = 0;
                        if (kb_parse_length_n(slash + 1, llen, &lk, &liv, &lfv)) {
                            kb_decl_add(doc, KB_P_LINE_HEIGHT, lk, liv, lfv, imp);
                        }
                    }
                    break;
                }
            }
            (void)lh; (void)has_lh;
            return;
        }
        case SH_LIST_STYLE: {
            char toks[4][64]; int tl[4];
            int c = kb_split_tokens(val, n, toks, 4, tl);
            for (int i = 0; i < c; i++) {
                if (kb_ci_eq(toks[i], "none")) { kb_decl_add(doc, KB_P_LIST_STYLE_TYPE, KB_VAL_KEYWORD, 0, 0, imp); return; }
                if (kb_ci_eq(toks[i], "decimal") || kb_ci_eq(toks[i], "decimal-leading-zero")) { kb_decl_add(doc, KB_P_LIST_STYLE_TYPE, KB_VAL_KEYWORD, 2, 0, imp); return; }
                if (kb_ci_eq(toks[i], "disc") || kb_ci_eq(toks[i], "circle") || kb_ci_eq(toks[i], "square")) { kb_decl_add(doc, KB_P_LIST_STYLE_TYPE, KB_VAL_KEYWORD, 1, 0, imp); return; }
            }
            return;
        }
        case KB_P_FONT_SIZE: kb_add_font_size(doc, val, n, imp); return;
        case KB_P_COLOR:
        case KB_P_BG_COLOR:
        case KB_P_BORDER_COLOR:
            kb_add_color_prop(doc, prop, val, n, imp); return;
        case KB_P_MARGIN_TOP: case KB_P_MARGIN_RIGHT: case KB_P_MARGIN_BOTTOM: case KB_P_MARGIN_LEFT:
            kb_add_length_prop(doc, prop, val, n, imp, true); return;
        case KB_P_PADDING_TOP: case KB_P_PADDING_RIGHT: case KB_P_PADDING_BOTTOM: case KB_P_PADDING_LEFT:
            kb_add_length_prop(doc, prop, val, n, imp, false); return;
        case KB_P_BORDER_TOP_W: case KB_P_BORDER_RIGHT_W: case KB_P_BORDER_BOTTOM_W: case KB_P_BORDER_LEFT_W:
            kb_add_length_prop(doc, prop, val, n, imp, false); return;
        case KB_P_WIDTH: case KB_P_MAX_WIDTH: case KB_P_HEIGHT: case KB_P_MIN_HEIGHT:
        case KB_P_BORDER_RADIUS:
            kb_add_length_prop(doc, prop, val, n, imp, true); return;
        case KB_P_LINE_HEIGHT: {
            if (kb_ci_eq(val, "normal")) { kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KW_NORMAL, 0, imp); return; }
            if (kb_ci_eq(val, "inherit")) { kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KW_INHERIT, 0, imp); return; }
            uint8_t k = KB_VAL_NONE; int32_t iv = 0; float fv = 0;
            if (kb_parse_length_n(val, n, &k, &iv, &fv) && (k == KB_VAL_NUM || k == KB_VAL_PX || k == KB_VAL_PCT || k == KB_VAL_EM || k == KB_VAL_REM))
                kb_decl_add(doc, prop, k, iv, fv, imp);
            return;
        }
        case KB_P_FONT_WEIGHT: {
            if (kb_ci_eq(val, "normal")) { kb_decl_add(doc, prop, KB_VAL_NUM, 400, 400, imp); return; }
            if (kb_ci_eq(val, "bold") || kb_ci_eq(val, "bolder")) { kb_decl_add(doc, prop, KB_VAL_NUM, 700, 700, imp); return; }
            if (kb_ci_eq(val, "lighter")) { kb_decl_add(doc, prop, KB_VAL_NUM, 300, 300, imp); return; }
            if (kb_ci_eq(val, "inherit")) { kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KW_INHERIT, 0, imp); return; }
            float fv = 0;
            if (kb_parse_num(val, n, &fv) == n) kb_decl_add(doc, prop, KB_VAL_NUM, (int32_t)fv, fv, imp);
            return;
        }
        case KB_P_FONT_STYLE: {
            int v = kb_ci_eq(val, "italic") || kb_ci_eq(val, "oblique") ? 1 : 0;
            if (kb_ci_eq(val, "inherit")) kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KWI_INHERIT, 0, imp);
            else kb_decl_add(doc, prop, KB_VAL_KEYWORD, v, 0, imp);
            return;
        }
        case KB_P_TEXT_ALIGN: {
            int v = 0;
            if (kb_ci_eq(val, "center")) v = 1;
            else if (kb_ci_eq(val, "right") || kb_ci_eq(val, "end")) v = 2;
            else if (kb_ci_eq(val, "justify")) v = 0;
            if (kb_ci_eq(val, "inherit")) kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KWI_INHERIT, 0, imp);
            else kb_decl_add(doc, prop, KB_VAL_KEYWORD, v, 0, imp);
            return;
        }
        case KB_P_TEXT_TRANSFORM: {
            int v = 0;
            if (kb_ci_eq(val, "uppercase")) v = 1;
            else if (kb_ci_eq(val, "lowercase")) v = 2;
            else if (kb_ci_eq(val, "capitalize")) v = 3;
            if (kb_ci_eq(val, "inherit")) kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KWI_INHERIT, 0, imp);
            else kb_decl_add(doc, prop, KB_VAL_KEYWORD, v, 0, imp);
            return;
        }
        case KB_P_TEXT_DECORATION: {
            int v = 0;
            if (kb_ci_contains_n(val, n, "underline")) v |= 1;
            if (kb_ci_contains_n(val, n, "line-through")) v |= 2;
            if (kb_ci_eq(val, "inherit")) kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KWI_INHERIT, 0, imp);
            else kb_decl_add(doc, prop, KB_VAL_KEYWORD, v, 0, imp);
            return;
        }
        case KB_P_DISPLAY: {
            int v = KB_DISP_BLOCK;
            if (kb_ci_eq(val, "none")) v = KB_DISP_NONE;
            else if (kb_ci_eq(val, "inline")) v = KB_DISP_INLINE;
            else if (kb_ci_eq(val, "inline-block") || kb_ci_eq(val, "inline-flex") || kb_ci_eq(val, "inline-grid")) v = KB_DISP_INLINE_BLOCK;
            else if (kb_ci_eq(val, "list-item")) v = KB_DISP_LIST_ITEM;
            else if (kb_ci_eq(val, "table")) v = KB_DISP_TABLE;
            else if (kb_ci_eq(val, "table-row")) v = KB_DISP_TABLE_ROW;
            else if (kb_ci_eq(val, "table-cell") || kb_ci_eq(val, "table-header-group") || kb_ci_eq(val, "table-row-group")) v = KB_DISP_BLOCK;
            else if (kb_ci_eq(val, "flex")) v = KB_DISP_BLOCK;
            else if (kb_ci_eq(val, "inline-table")) v = KB_DISP_TABLE;
            if (kb_ci_eq(val, "inherit")) kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KWI_INHERIT, 0, imp);
            else kb_decl_add(doc, prop, KB_VAL_KEYWORD, v, 0, imp);
            return;
        }
        case KB_P_VISIBILITY: {
            int v = kb_ci_eq(val, "hidden") || kb_ci_eq(val, "collapse") ? 1 : 0;
            if (kb_ci_eq(val, "inherit")) kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KWI_INHERIT, 0, imp);
            else kb_decl_add(doc, prop, KB_VAL_KEYWORD, v, 0, imp);
            return;
        }
        case KB_P_WHITE_SPACE: {
            int v = 0;
            if (kb_ci_eq(val, "pre")) v = 1;
            else if (kb_ci_eq(val, "pre-wrap") || kb_ci_eq(val, "break-spaces")) v = 2;
            else if (kb_ci_eq(val, "nowrap")) v = 3;
            else if (kb_ci_eq(val, "pre-line")) v = 4;
            if (kb_ci_eq(val, "inherit")) kb_decl_add(doc, prop, KB_VAL_KEYWORD, KB_KWI_INHERIT, 0, imp);
            else kb_decl_add(doc, prop, KB_VAL_KEYWORD, v, 0, imp);
            return;
        }
        case KB_P_BOX_SIZING: {
            kb_decl_add(doc, prop, KB_VAL_KEYWORD, kb_ci_eq(val, "border-box") ? 1 : 0, 0, imp); return;
        }
        case KB_P_LIST_STYLE_TYPE: {
            int v = 1;
            if (kb_ci_eq(val, "none")) v = 0;
            else if (kb_ci_eq(val, "decimal") || kb_ci_eq(val, "decimal-leading-zero")) v = 2;
            else if (kb_ci_eq(val, "disc") || kb_ci_eq(val, "circle") || kb_ci_eq(val, "square")) v = 1;
            kb_decl_add(doc, prop, KB_VAL_KEYWORD, v, 0, imp); return;
        }
        default:
            return;
    }
}

/* CSS bildirim listesini [s, s+len) araligindan ayristirir. */
static void kb_parse_decls(kb_doc_t *doc, const char *s, int len, uint16_t *start, uint16_t *count) {
    *start = (uint16_t)doc->decl_count;
    int i = 0;
    while (i < len) {
        while (i < len && (kb_ws(s[i]) || s[i] == ';')) i++;
        if (i + 1 < len && s[i] == '/' && s[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++;
            i += 2; continue;
        }
        if (i >= len) break;
        int p0 = i;
        while (i < len && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') ||
                           (s[i] >= '0' && s[i] <= '9') || s[i] == '-' || s[i] == '_')) i++;
        int plen = i - p0;
        while (i < len && kb_ws(s[i])) i++;
        if (i >= len || s[i] != ':') {
            while (i < len && s[i] != ';') i++;
            continue;
        }
        i++;
        int v0 = i, depth = 0;
        char quote = 0;
        while (i < len) {
            char c = s[i];
            if (quote) { if (c == quote) quote = 0; i++; continue; }
            if (c == '"' || c == '\'') { quote = c; i++; continue; }
            if (c == '(') depth++;
            else if (c == ')' && depth > 0) depth--;
            else if (c == ';' && depth == 0) break;
            i++;
        }
        int vlen = i - v0;
        if (i < len && s[i] == ';') i++;
        if (plen <= 0) continue;
        char pname[32];
        kb_low_len(s + p0, plen, pname, sizeof(pname));
        uint16_t prop = kb_prop_lookup(pname);
        if (prop != 0 && vlen > 0) kb_add_decl_from_value(doc, prop, s + v0, vlen);
    }
    *count = (uint16_t)(doc->decl_count - *start);
}
/* =====================================================================
 * CSS SECICILERI VE KURAL AYRISTIRICI
 * ===================================================================== */

static const char *kb_css_intern(kb_doc_t *doc, const char *s, int len) {
    char buf[64];
    int n = 0;
    for (int i = 0; i < len && n < (int)sizeof(buf) - 1; i++) {
        if (s[i] == '\\' && i + 1 < len) { i++; buf[n++] = s[i]; }
        else buf[n++] = s[i];
    }
    buf[n] = '\0';
    return kb_attr_alloc(doc, buf, n);
}

static int kb_css_ident(const char *s, int len, int *ip, char *out, int cap) {
    int i = *ip, o = 0;
    while (i < len && o < cap - 1) {
        char c = s[i];
        if (c == '\\' && i + 1 < len) { out[o++] = s[i + 1]; i += 2; continue; }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || (unsigned char)c >= 0x80) {
            out[o++] = c; i++;
        } else break;
    }
    out[o] = '\0';
    *ip = i;
    return o;
}

static bool kb_parse_compound(kb_doc_t *doc, const char *s, int len, int *ip, kb_compound_t *c) {
    k_memset(c, 0, sizeof(*c));
    int i = *ip;
    char buf[64];
    if (i < len && s[i] == '*') { c->tag_known = 0; i++; }
    else if (i < len && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') || s[i] == '\\')) {
        int n = kb_css_ident(s, len, &i, buf, sizeof(buf));
        if (n <= 0) return false;
        char low[64];
        kb_low_len(buf, n, low, sizeof(low));
        uint16_t tag = kb_tag_lookup(low);
        if (tag != KB_TAG_UNKNOWN) c->tag_known = tag;
        else { c->tag_known = 0xFFFF; c->tag_str = kb_css_intern(doc, buf, n); }
    }
    bool any = (c->tag_known != 0);
    while (i < len && (s[i] == '.' || s[i] == '#')) {
        char kind = s[i++];
        int n = kb_css_ident(s, len, &i, buf, sizeof(buf));
        if (n <= 0) return false;
        const char *in = kb_css_intern(doc, buf, n);
        if (!in) return false;
        if (kind == '#') { c->id = in; any = true; }
        else if (c->cls_count < 4) { c->cls[c->cls_count++] = in; any = true; }
        else return false;
    }
    if (i < len && (s[i] == ':' || s[i] == '[' || s[i] == '+' || s[i] == '~' || s[i] == '(' || s[i] == '|')) return false;
    *ip = i;
    return any;
}

/* Tek secici (virgulsuz) -> kural. Basarisizsa false. */
static bool kb_parse_selector(kb_doc_t *doc, const char *s, int len, kb_rule_t *rule) {
    k_memset(rule, 0, sizeof(*rule));
    int i = 0;
    while (i < len && kb_ws(s[i])) i++;
    if (i >= len) return false;
    int count = 0;
    if (!kb_parse_compound(doc, s, len, &i, &rule->comp[0])) return false;
    count = 1;
    while (i < len) {
        int ws_start = i;
        while (i < len && kb_ws(s[i])) i++;
        if (i >= len) break;
        bool had_ws = i > ws_start;
        uint8_t comb = 0;
        if (s[i] == '>') { comb = 1; i++; while (i < len && kb_ws(s[i])) i++; }
        else if (s[i] == '+' || s[i] == '~') return false;
        else if (!had_ws) return false;
        if (count >= 4) return false;
        if (!kb_parse_compound(doc, s, len, &i, &rule->comp[count])) return false;
        rule->comb[count - 1] = comb;
        count++;
    }
    rule->count = (uint8_t)count;
    uint32_t sid = 0, scl = 0, stag = 0;
    for (int k = 0; k < count; k++) {
        if (rule->comp[k].id) sid++;
        scl += rule->comp[k].cls_count;
        if (rule->comp[k].tag_known != 0) stag++;
    }
    rule->spec_id = (uint8_t)(sid > 255 ? 255 : sid);
    rule->spec_class = (uint8_t)(scl > 255 ? 255 : scl);
    rule->spec_tag = (uint8_t)(stag > 255 ? 255 : stag);
    return true;
}

/* At-rule blogunu ( varsa ic ice suslu parantezlerle ) atlar. */
static int kb_skip_at_rule(const char *css, int len, int i) {
    while (i < len && css[i] != ';' && css[i] != '{') i++;
    if (i < len && css[i] == ';') return i + 1;
    if (i >= len) return len;
    int depth = 0; char quote = 0;
    for (; i < len; i++) {
        char c = css[i];
        if (quote) { if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') { quote = c; continue; }
        if (c == '{') depth++;
        else if (c == '}') { depth--; if (depth <= 0) return i + 1; }
    }
    return len;
}

static void kb_parse_css(kb_doc_t *doc, const char *css, int len) {
    int i = 0;
    while (i < len) {
        while (i < len && kb_ws(css[i])) i++;
        if (i + 1 < len && css[i] == '/' && css[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(css[i] == '*' && css[i + 1] == '/')) i++;
            i = (i + 1 < len) ? i + 2 : len;
            continue;
        }
        if (i >= len) break;
        if (css[i] == '@') { i = kb_skip_at_rule(css, len, i); continue; }
        int sel0 = i;
        while (i < len && css[i] != '{' && css[i] != '}') i++;
        if (i >= len) break;
        if (css[i] == '}') { i++; continue; }
        int sel_len = i - sel0;
        i++; /* '{' */
        int body0 = i;
        char quote = 0;
        while (i < len) {
            char c = css[i];
            if (quote) { if (c == quote) quote = 0; i++; continue; }
            if (c == '"' || c == '\'') { quote = c; i++; continue; }
            if (c == '}') break;
            i++;
        }
        int body_len = i - body0;
        if (i < len && css[i] == '}') i++;
        if (sel_len <= 0 || body_len <= 0) continue;

        uint16_t dstart = 0, dcount = 0;
        kb_parse_decls(doc, css + body0, body_len, &dstart, &dcount);
        if (dcount == 0) continue;

        int sep = 0;
        while (sep <= sel_len) {
            int e = sep;
            while (e < sel_len && css[sel0 + e] != ',') e++;
            int a = sep, b = e;
            while (a < b && kb_ws(css[sel0 + a])) a++;
            while (b > a && kb_ws(css[sel0 + b - 1])) b--;
            if (b > a && doc->rule_count < KB_MAX_RULES) {
                kb_rule_t r;
                if (kb_parse_selector(doc, css + sel0 + a, b - a, &r)) {
                    r.decl_start = dstart;
                    r.decl_count = dcount;
                    r.order = (uint16_t)doc->rule_count;
                    doc->rules[doc->rule_count++] = r;
                }
            }
            if (e >= sel_len) break;
            sep = e + 1;
        }
    }
}
/* =====================================================================
 * HTML AYRISTIRICI
 * ===================================================================== */

static void kb_parse_attrs(kb_doc_t *doc, const char *s, int len, int *ip,
                           kb_node_t *node, bool *self_close) {
    int i = *ip;
    while (i < len) {
        while (i < len && kb_ws(s[i])) i++;
        if (i >= len) break;
        if (s[i] == '>') { i++; break; }
        if (s[i] == '/') {
            if (i + 1 < len && s[i + 1] == '>') { *self_close = true; i += 2; break; }
            i++; continue;
        }
        char name[32];
        k_memset(name, 0, sizeof(name));
        int n = 0;
        while (i < len && !kb_ws(s[i]) && s[i] != '=' && s[i] != '>' && s[i] != '/' && n < 31) {
            name[n++] = kb_low(s[i]); i++;
        }
        name[n] = '\0';
        while (i < len && kb_ws(s[i])) i++;
        char val[512];
        int vl = 0;
        if (i < len && s[i] == '=') {
            i++;
            while (i < len && kb_ws(s[i])) i++;
            char q = 0;
            if (i < len && (s[i] == '"' || s[i] == '\'')) q = s[i++];
            while (i < len) {
                char c = s[i];
                if (q) { if (c == q) { i++; break; } }
                else { if (c == '>' || kb_ws(c)) break; }
                if (c == '&') {
                    int used = kb_decode_entity(s + i, len - i, val, 511, &vl);
                    i += used;
                } else {
                    if (vl < 511) val[vl++] = c;
                    i++;
                }
            }
            val[vl] = '\0';
        } else val[0] = '\0';
        if (n == 0) continue;
        const char *stored = (vl > 0) ? kb_attr_alloc(doc, val, vl) : NULL;
        if (n == 2 && name[0] == 'i' && name[1] == 'd') node->id = stored;
        else if (name[0] == 'c' && name[1] == 'l' && name[2] == 'a' && name[3] == 's' && name[4] == 's' && name[5] == '\0') node->classes = stored;
        else if (name[0] == 's' && name[1] == 't' && name[2] == 'y' && name[3] == 'l' && name[4] == 'e' && name[5] == '\0') node->style_attr = stored;
        else if (name[0] == 'h' && name[1] == 'r' && name[2] == 'e' && name[3] == 'f' && name[4] == '\0') node->href = stored;
        else if (name[0] == 's' && name[1] == 'r' && name[2] == 'c' && name[3] == '\0') node->src = stored;
        else if (name[0] == 'a' && name[1] == 'l' && name[2] == 't' && name[3] == '\0') node->alt = stored;
        else if (name[0] == 'r' && name[1] == 'e' && name[2] == 'l' && name[3] == '\0') node->rel_attr = stored;
        else if (name[0] == 'c' && name[1] == 'o' && name[2] == 'l' && name[3] == 'o' && name[4] == 'r' && name[5] == '\0') node->color_attr = stored;
        else if (name[0] == 'b' && name[1] == 'g' && name[2] == 'c' && name[3] == 'o' && name[4] == 'l' && name[5] == 'o' && name[6] == 'r' && name[7] == '\0') node->bgcolor_attr = stored;
        else if (name[0] == 'w' && name[1] == 'i' && name[2] == 'd' && name[3] == 't' && name[4] == 'h' && name[5] == '\0') node->width_attr = stored;
        else if (name[0] == 'h' && name[1] == 'e' && name[2] == 'i' && name[3] == 'g' && name[4] == 'h' && name[5] == 't' && name[6] == '\0') node->height_attr = stored;
        else if (name[0] == 'v' && name[1] == 'a' && name[2] == 'l' && name[3] == 'u' && name[4] == 'e' && name[5] == '\0') node->value_attr = stored;
        else if (name[0] == 'p' && name[1] == 'l' && name[2] == 'a' && name[3] == 'c' && name[4] == 'e' && name[5] == 'h' && name[6] == 'o' && name[7] == 'l' && name[8] == 'd' && name[9] == 'e' && name[10] == 'r' && name[11] == '\0') node->placeholder_attr = stored;
        else if (name[0] == 'c' && name[1] == 'o' && name[2] == 'l' && name[3] == 's' && name[4] == 'p' && name[5] == 'a' && name[6] == 'n' && name[7] == '\0') {
            int v = 0;
            for (int k = 0; k < vl && val[k] >= '0' && val[k] <= '9'; k++) v = v * 10 + (val[k] - '0');
            if (v < 1) v = 1;
            if (v > KB_MAX_TABLE_COLS) v = KB_MAX_TABLE_COLS;
            node->colspan = (uint8_t)v;
        }
        else if (name[0] == 'h' && name[1] == 'i' && name[2] == 'd' && name[3] == 'd' && name[4] == 'e' && name[5] == 'n' && name[6] == '\0') node->hidden_attr = 1;
    }
    *ip = i;
}

/* Acik etiket yigininda tag'i bulursa onu ve ustundekileri kapatir. */
static bool kb_close_in_scope(kb_doc_t *doc, int *sp, const int stack[],
                              uint16_t tag, uint16_t tag2, const uint16_t *stops, int stop_count) {
    for (int i = *sp - 1; i >= 3; i--) {
        uint16_t t = doc->nodes[stack[i]].tag;
        if (t == tag || (tag2 != 0 && t == tag2)) { *sp = i; return true; }
        for (int k = 0; k < stop_count; k++) if (t == stops[k]) return false;
    }
    return false;
}

static bool kb_mode_is_body_tag(uint16_t tag) {
    switch (tag) {
        case KB_TAG_HTML: case KB_TAG_HEAD: case KB_TAG_BODY:
        case KB_TAG_TITLE: case KB_TAG_STYLE: case KB_TAG_SCRIPT: case KB_TAG_META:
        case KB_TAG_LINK: case KB_TAG_BASE: case KB_TAG_NOSCRIPT: case KB_TAG_TEMPLATE:
            return false;
        default: return true;
    }
}

static bool kb_tag_closes_p(uint16_t tag) {
    switch (tag) {
        case KB_TAG_P: case KB_TAG_DIV: case KB_TAG_H1: case KB_TAG_H2: case KB_TAG_H3:
        case KB_TAG_H4: case KB_TAG_H5: case KB_TAG_H6: case KB_TAG_UL: case KB_TAG_OL:
        case KB_TAG_LI: case KB_TAG_DL: case KB_TAG_DT: case KB_TAG_DD: case KB_TAG_BLOCKQUOTE:
        case KB_TAG_PRE: case KB_TAG_HR: case KB_TAG_TABLE: case KB_TAG_FORM:
        case KB_TAG_FIELDSET: case KB_TAG_ADDRESS: case KB_TAG_ARTICLE: case KB_TAG_ASIDE:
        case KB_TAG_FOOTER: case KB_TAG_HEADER: case KB_TAG_MAIN: case KB_TAG_NAV:
        case KB_TAG_SECTION: case KB_TAG_FIGURE: case KB_TAG_FIGCAPTION: case KB_TAG_CENTER:
        case KB_TAG_DETAILS: case KB_TAG_SUMMARY: case KB_TAG_MENU: case KB_TAG_DIR:
            return true;
        default: return false;
    }
}

static int kb_find_raw_close(const char *s, int len, int i, const char *name) {
    int nl = (int)k_strlen(name);
    for (; i + nl + 2 <= len; i++) {
        if (s[i] == '<' && s[i + 1] == '/' && kb_ci_prefix_n(s + i + 2, name, nl)) {
            int after = i + 2 + nl;
            if (after >= len || s[after] == '>' || kb_ws(s[after]) || s[after] == '/') return i;
        }
    }
    return len;
}
static void kb_compute_all_styles(kb_doc_t *doc);

static bool kb_is_name_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == ':' || c == '_';
}

static void kb_copy_node_attrs(kb_node_t *dst, const kb_node_t *src) {
    dst->id = src->id;
    dst->classes = src->classes;
    dst->style_attr = src->style_attr;
    dst->href = src->href;
    dst->src = src->src;
    dst->alt = src->alt;
    dst->rel_attr = src->rel_attr;
    dst->color_attr = src->color_attr;
    dst->bgcolor_attr = src->bgcolor_attr;
    dst->width_attr = src->width_attr;
    dst->height_attr = src->height_attr;
    dst->value_attr = src->value_attr;
    dst->placeholder_attr = src->placeholder_attr;
    dst->colspan = src->colspan;
    dst->hidden_attr = src->hidden_attr;
}

void kb_doc_parse(kb_doc_t *doc, const char *html, int len,
                  const char *page_url, int view_w) {
    (void)view_w;
    k_memset(doc, 0, sizeof(*doc));
    if (!html) html = "";
    if (len < 0) len = (int)k_strlen(html);
    kb_copy(doc->page_url, sizeof(doc->page_url), page_url ? page_url : "");

    doc->root = kb_node_new(doc, 0, KB_TAG_UNKNOWN);
    doc->html = kb_node_new(doc, 1, KB_TAG_HTML);
    doc->head = kb_node_new(doc, 1, KB_TAG_HEAD);
    doc->body = kb_node_new(doc, 1, KB_TAG_BODY);
    if (doc->root < 0 || doc->html < 0 || doc->head < 0 || doc->body < 0) return;
    kb_node_append(doc, doc->root, doc->html);
    kb_node_append(doc, doc->html, doc->head);
    kb_node_append(doc, doc->html, doc->body);

    int stack[KB_MAX_DEPTH];
    int sp = 2;
    stack[0] = doc->root;
    stack[1] = doc->html;
    int mode = 0; /* 0: before body, 1: head, 2: body, 3: after body */

    static const uint16_t p_stops[] = { KB_TAG_TABLE, KB_TAG_TD, KB_TAG_TH, KB_TAG_CAPTION, KB_TAG_BUTTON };
    static const uint16_t li_stops[] = { KB_TAG_UL, KB_TAG_OL, KB_TAG_MENU, KB_TAG_DIR, KB_TAG_TD, KB_TAG_TH, KB_TAG_TABLE };
    static const uint16_t dl_stops[] = { KB_TAG_DL, KB_TAG_TD, KB_TAG_TH, KB_TAG_TABLE };
    static const uint16_t tr_stops[] = { KB_TAG_TABLE, KB_TAG_THEAD, KB_TAG_TBODY, KB_TAG_TFOOT };
    static const uint16_t cell_stops[] = { KB_TAG_TR, KB_TAG_TABLE };
    static const uint16_t opt_stops[] = { KB_TAG_SELECT, KB_TAG_OPTGROUP };

    int i = 0;
    while (i < len) {
        if (html[i] != '<') {
            int j = i;
            while (j < len && html[j] != '<') j++;
            if (mode == 3) { i = j; continue; }
            if (mode != 2) {
                bool nonspace = false;
                for (int k = i; k < j; k++) if (!kb_ws(html[k])) { nonspace = true; break; }
                if (!nonspace) { i = j; continue; }
                mode = 2; sp = 3; stack[2] = doc->body;
            }
            int parent = stack[sp - 1];
            for (int off = i; off < j; off += 4000) {
                int chunk = j - off;
                if (chunk > 4000) chunk = 4000;
                kb_append_text(doc, parent, html + off, chunk);
            }
            i = j;
            continue;
        }
        /* yorum */
        if (i + 3 < len && html[i + 1] == '!' && html[i + 2] == '-' && html[i + 3] == '-') {
            i += 4;
            while (i + 2 < len && !(html[i] == '-' && html[i + 1] == '-' && html[i + 2] == '>')) i++;
            i = (i + 2 < len) ? i + 3 : len;
            continue;
        }
        if (i + 1 < len && (html[i + 1] == '!' || html[i + 1] == '?')) {
            i += 2;
            while (i < len && html[i] != '>') i++;
            if (i < len) i++;
            continue;
        }
        /* kapanis etiketi */
        if (i + 1 < len && html[i + 1] == '/') {
            int p = i + 2;
            while (p < len && kb_ws(html[p])) p++;
            char nm[24]; int nl = 0;
            while (p < len && kb_is_name_char(html[p]) && nl < 23) nm[nl++] = kb_low(html[p++]);
            nm[nl] = '\0';
            while (p < len && html[p] != '>') p++;
            if (p < len) p++;
            i = p;
            uint16_t tag = kb_tag_lookup(nm);
            if (mode == 3) continue;
            if (tag == KB_TAG_HEAD) { if (mode == 1) { mode = 0; sp = 2; } continue; }
            if (tag == KB_TAG_BODY || tag == KB_TAG_HTML) { mode = 3; sp = 2; continue; }
            if (mode != 2) continue;
            if (tag == KB_TAG_P) {
                kb_close_in_scope(doc, &sp, stack, KB_TAG_P, 0, p_stops, 5);
                continue;
            }
            if (tag == KB_TAG_BR) continue;
            for (int k = sp - 1; k >= 3; k--) {
                if (doc->nodes[stack[k]].tag == tag) { sp = k; break; }
            }
            continue;
        }
        /* acilis etiketi */
        int p = i + 1;
        char nm[24]; int nl = 0;
        while (p < len && kb_is_name_char(html[p]) && nl < 23) nm[nl++] = kb_low(html[p++]);
        nm[nl] = '\0';
        if (nl == 0) {
            if (mode == 2) kb_append_text(doc, stack[sp - 1], "<", 1);
            i++;
            continue;
        }
        uint16_t tag = kb_tag_lookup(nm);
        kb_node_t tmp;
        k_memset(&tmp, 0, sizeof(tmp));
        tmp.image_id = -1;
        bool self_close = false;
        kb_parse_attrs(doc, html, len, &p, &tmp, &self_close);
        i = p;

        if (tag == KB_TAG_HTML) {
            kb_node_t *h = &doc->nodes[doc->html];
            kb_copy_node_attrs(h, &tmp);
            if (tmp.style_attr) kb_parse_decls(doc, tmp.style_attr, (int)k_strlen(tmp.style_attr), &h->inline_start, &h->inline_count);
            continue;
        }
        if (tag == KB_TAG_HEAD) {
            if (mode == 0) { mode = 1; sp = 3; stack[2] = doc->head; }
            continue;
        }
        if (tag == KB_TAG_BODY) {
            if (mode != 3) {
                kb_node_t *b = &doc->nodes[doc->body];
                kb_copy_node_attrs(b, &tmp);
                if (tmp.style_attr) kb_parse_decls(doc, tmp.style_attr, (int)k_strlen(tmp.style_attr), &b->inline_start, &b->inline_count);
                mode = 2; sp = 3; stack[2] = doc->body;
            }
            continue;
        }
        if (tag == KB_TAG_BASE) {
            if (tmp.href && !doc->base_href_raw[0]) kb_copy(doc->base_href_raw, sizeof(doc->base_href_raw), tmp.href);
            continue;
        }
        if (tag == KB_TAG_LINK) {
            if (tmp.href && tmp.rel_attr && kb_ci_contains_n(tmp.rel_attr, (int)k_strlen(tmp.rel_attr), "icon") &&
                !doc->favicon_href_raw[0]) {
                kb_copy(doc->favicon_href_raw, sizeof(doc->favicon_href_raw), tmp.href);
            }
            continue;
        }
        if (tag == KB_TAG_META) continue;
        if (tag == KB_TAG_TITLE) {
            int close = kb_find_raw_close(html, len, i, "title");
            if (mode != 3) {
                char tbuf[256];
                int tn = 0;
                for (int k = i; k < close && tn < 250; k++) {
                    if (html[k] == '&') {
                        int used = kb_decode_entity(html + k, close - k, tbuf, 250, &tn);
                        k += used - 1;
                    } else if (!kb_ws(html[k]) || (tn > 0 && tbuf[tn - 1] != ' ')) {
                        tbuf[tn++] = kb_ws(html[k]) ? ' ' : html[k];
                    }
                }
                while (tn > 0 && tbuf[tn - 1] == ' ') tn--;
                tbuf[tn] = '\0';
                if (tn > 0) kb_copy(doc->title, sizeof(doc->title), tbuf);
            }
            i = close;
            while (i < len && html[i] != '>') i++;
            if (i < len) i++;
            continue;
        }
        if (tag == KB_TAG_STYLE) {
            int close = kb_find_raw_close(html, len, i, "style");
            if (mode != 3) kb_parse_css(doc, html + i, close - i);
            i = close;
            while (i < len && html[i] != '>') i++;
            if (i < len) i++;
            continue;
        }
        if (tag == KB_TAG_SCRIPT || tag == KB_TAG_NOSCRIPT || tag == KB_TAG_TEMPLATE || tag == KB_TAG_TEXTAREA) {
            const char *rn = (tag == KB_TAG_SCRIPT) ? "script" : (tag == KB_TAG_NOSCRIPT ? "noscript"
                             : (tag == KB_TAG_TEMPLATE ? "template" : "textarea"));
            int close = kb_find_raw_close(html, len, i, rn);
            i = close;
            while (i < len && html[i] != '>') i++;
            if (i < len) i++;
            continue;
        }
        if (mode == 3) continue;
        if (mode != 2) {
            if (tag == KB_TAG_STYLE || tag == KB_TAG_LINK || tag == KB_TAG_META || tag == KB_TAG_BASE) continue;
            mode = 2; sp = 3; stack[2] = doc->body;
        }

        /* otomatik kapanmalar */
        if (kb_tag_closes_p(tag)) kb_close_in_scope(doc, &sp, stack, KB_TAG_P, 0, p_stops, 5);
        if (tag == KB_TAG_LI) kb_close_in_scope(doc, &sp, stack, KB_TAG_LI, 0, li_stops, 7);
        if (tag == KB_TAG_DT || tag == KB_TAG_DD) kb_close_in_scope(doc, &sp, stack, KB_TAG_DT, KB_TAG_DD, dl_stops, 4);
        if (tag == KB_TAG_TR) kb_close_in_scope(doc, &sp, stack, KB_TAG_TR, 0, tr_stops, 4);
        if (tag == KB_TAG_TD || tag == KB_TAG_TH) kb_close_in_scope(doc, &sp, stack, KB_TAG_TD, KB_TAG_TH, cell_stops, 2);
        if (tag == KB_TAG_OPTION) kb_close_in_scope(doc, &sp, stack, KB_TAG_OPTION, 0, opt_stops, 2);
        if (tag == KB_TAG_BODY || tag == KB_TAG_HTML || tag == KB_TAG_HEAD) continue;

        int id = kb_node_new(doc, 1, tag);
        if (id >= 0) {
            kb_node_t *nd = &doc->nodes[id];
            kb_copy_node_attrs(nd, &tmp);
            if (tag == KB_TAG_UNKNOWN) nd->tag_custom = kb_attr_alloc(doc, nm, nl);
            nd->is_void = (uint8_t)(kb_tag_is_void(tag) || self_close);
            if (tmp.style_attr) {
                kb_parse_decls(doc, tmp.style_attr, (int)k_strlen(tmp.style_attr), &nd->inline_start, &nd->inline_count);
            }
            kb_node_append(doc, stack[sp - 1], id);
            if (!nd->is_void && sp < KB_MAX_DEPTH) stack[sp++] = id;
        }
    }

    const char *base = doc->page_url;
    if (doc->base_href_raw[0]) {
        kb_url_resolve(doc->page_url, doc->base_href_raw, doc->base_url, sizeof(doc->base_url));
        base = doc->base_url;
    } else {
        kb_copy(doc->base_url, sizeof(doc->base_url), doc->page_url);
    }
    if (doc->favicon_href_raw[0]) {
        kb_url_resolve(base, doc->favicon_href_raw, doc->favicon_url, sizeof(doc->favicon_url));
    }

    kb_compute_all_styles(doc);
}
/* =====================================================================
 * STIL HESABI (CSS cascade + UA varsayilanlari)
 * ===================================================================== */

#define KB_P_COUNT  48

static void kb_style_base(kb_style_t *s) {
    k_memset(s, 0, sizeof(*s));
    s->color = 0x202124;
    s->bg_color = 0;
    s->border_color = 0x202124;
    s->font_size = 16.0f;
    s->line_height = 1.35f;
    s->font_weight = 0;
    s->font_style = 0;
    s->text_align = 0;
    s->text_deco = 0;
    s->white_space = 0;
    s->text_transform = 0;
    s->display = KB_DISP_BLOCK;
    s->list_style = 0;
}

static uint8_t kb_ua_display(uint16_t tag) {
    switch (tag) {
        case KB_TAG_HEAD: case KB_TAG_TITLE: case KB_TAG_STYLE: case KB_TAG_SCRIPT:
        case KB_TAG_META: case KB_TAG_LINK: case KB_TAG_BASE: case KB_TAG_NOSCRIPT:
        case KB_TAG_TEMPLATE: case KB_TAG_OPTION: case KB_TAG_OPTGROUP: case KB_TAG_PARAM:
        case KB_TAG_SOURCE: case KB_TAG_AREA: case KB_TAG_COL: case KB_TAG_COLGROUP:
        case KB_TAG_VIDEO: case KB_TAG_AUDIO: case KB_TAG_CANVAS: case KB_TAG_SVG:
        case KB_TAG_IFRAME: case KB_TAG_OBJECT: case KB_TAG_EMBED: case KB_TAG_DIALOG:
            return KB_DISP_NONE;
        case KB_TAG_TABLE: return KB_DISP_TABLE;
        case KB_TAG_TR: return KB_DISP_TABLE_ROW;
        case KB_TAG_TD: case KB_TAG_TH: return KB_DISP_TABLE_CELL;
        case KB_TAG_LI: return KB_DISP_LIST_ITEM;
        case KB_TAG_IMG: case KB_TAG_INPUT: case KB_TAG_BUTTON: case KB_TAG_SELECT:
        case KB_TAG_TEXTAREA: case KB_TAG_PROGRESS: case KB_TAG_METER:
            return KB_DISP_INLINE_BLOCK;
        case KB_TAG_HTML: case KB_TAG_BODY: case KB_TAG_DIV: case KB_TAG_P:
        case KB_TAG_H1: case KB_TAG_H2: case KB_TAG_H3: case KB_TAG_H4:
        case KB_TAG_H5: case KB_TAG_H6: case KB_TAG_UL: case KB_TAG_OL:
        case KB_TAG_DL: case KB_TAG_DT: case KB_TAG_DD: case KB_TAG_BLOCKQUOTE:
        case KB_TAG_PRE: case KB_TAG_HR: case KB_TAG_ADDRESS: case KB_TAG_ARTICLE:
        case KB_TAG_ASIDE: case KB_TAG_FOOTER: case KB_TAG_HEADER: case KB_TAG_MAIN:
        case KB_TAG_NAV: case KB_TAG_SECTION: case KB_TAG_FIGURE: case KB_TAG_FIGCAPTION:
        case KB_TAG_FORM: case KB_TAG_FIELDSET: case KB_TAG_LEGEND: case KB_TAG_DETAILS:
        case KB_TAG_SUMMARY: case KB_TAG_CENTER: case KB_TAG_MENU: case KB_TAG_DIR:
        case KB_TAG_HGROUP: case KB_TAG_SEARCH: case KB_TAG_CAPTION:
        case KB_TAG_THEAD: case KB_TAG_TBODY: case KB_TAG_TFOOT:
            return KB_DISP_BLOCK;
        default: return KB_DISP_INLINE;
    }
}

static bool kb_compound_match(const kb_doc_t *doc, const kb_compound_t *c, int node) {
    if (node < 0) return false;
    const kb_node_t *n = &doc->nodes[node];
    if (n->type != 1) return false;
    if (c->tag_known != 0) {
        if (c->tag_known == 0xFFFF) {
            const char *tn = kb_node_tag_name(n);
            if (!c->tag_str || !kb_ci_eq(tn, c->tag_str)) return false;
        } else if (n->tag != c->tag_known) return false;
    }
    if (c->id) {
        if (!n->id || k_strcmp(n->id, c->id) != 0) return false;
    }
    for (int i = 0; i < c->cls_count; i++) {
        if (!kb_attr_has_class(n->classes, c->cls[i])) return false;
    }
    return true;
}

static bool kb_rule_match(const kb_doc_t *doc, const kb_rule_t *r, int node) {
    if (r->count == 0) return false;
    if (!kb_compound_match(doc, &r->comp[r->count - 1], node)) return false;
    int cur = node;
    for (int ci = r->count - 1; ci > 0; ci--) {
        uint8_t comb = r->comb[ci - 1];
        if (comb == 1) {
            cur = doc->nodes[cur].parent;
            if (cur < 0 || !kb_compound_match(doc, &r->comp[ci - 1], cur)) return false;
        } else {
            int a = doc->nodes[cur].parent;
            bool found = false;
            while (a >= 0) {
                if (kb_compound_match(doc, &r->comp[ci - 1], a)) { cur = a; found = true; break; }
                a = doc->nodes[a].parent;
            }
            if (!found) return false;
        }
    }
    return true;
}

static uint64_t kb_rule_key(const kb_rule_t *r) {
    return ((uint64_t)r->spec_id << 48) | ((uint64_t)r->spec_class << 32) |
           ((uint64_t)r->spec_tag << 16) | (uint64_t)r->order;
}

static int kb_len_resolve(const kb_decl_t *d, float fs, float rem, int *pct,
                          bool *is_pct, bool *is_auto, bool *is_inherit) {
    *pct = 0; *is_pct = false; *is_auto = false; *is_inherit = false;
    if (!d) return 0;
    switch (d->kind) {
        case KB_VAL_PX: case KB_VAL_PT: return d->ival;
        case KB_VAL_PCT: *is_pct = true; *pct = d->ival; return 0;
        case KB_VAL_EM: { float v = d->fval * fs; return (int)(v < 0 ? v - 0.5f : v + 0.5f); }
        case KB_VAL_REM: { float v = d->fval * rem; return (int)(v < 0 ? v - 0.5f : v + 0.5f); }
        case KB_VAL_AUTO: *is_auto = true; return 0;
        case KB_VAL_KEYWORD: if (d->ival == KB_KW_INHERIT) *is_inherit = true; return 0;
        default: return 0;
    }
}

static int kb_parse_html_dim_attr(const char *s, bool *is_pct) {
    *is_pct = false;
    if (!s || !*s) return -1;
    while (*s && kb_ws(*s)) s++;
    int v = 0, digits = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; digits++; }
    if (digits == 0) return -1;
    if (*s == '%') { *is_pct = true; return v; }
    while (*s && kb_ws(*s)) s++;
    if (s[0] == 'p' && s[1] == 'x') return v;
    return v;
}

static void kb_compute_node(kb_doc_t *doc, int id, float *rem_ptr);

static void kb_compute_all_styles(kb_doc_t *doc) {
    kb_style_base(&doc->nodes[doc->root].style);
    doc->nodes[doc->root].style.display = KB_DISP_BLOCK;
    float rem = 16.0f;
    for (int c = doc->nodes[doc->root].first_child; c >= 0; c = doc->nodes[c].next_sibling)
        kb_compute_node(doc, c, &rem);
}

/* Matched kural listesine anahtar sirali ekler (kucukten buyuge). */
static void kb_matched_add(uint64_t *keys, int *rids, int *count, uint64_t key, int rid) {
    if (*count < 64) {
        int i = *count;
        while (i > 0 && keys[i - 1] > key) { keys[i] = keys[i - 1]; rids[i] = rids[i - 1]; i--; }
        keys[i] = key; rids[i] = rid;
        (*count)++;
    } else if (key > keys[0]) {
        int i = 0;
        while (i < 63 && keys[i + 1] < key) { keys[i] = keys[i + 1]; rids[i] = rids[i + 1]; i++; }
        keys[i] = key; rids[i] = rid;
    }
}

static void kb_win_add(kb_decl_t **wins, uint64_t *wkeys, uint16_t prop, const kb_decl_t *d, uint64_t key) {
    if (prop == 0 || prop >= KB_P_COUNT) return;
    if (wins[prop] == NULL || key >= wkeys[prop]) {
        wins[prop] = (kb_decl_t *)d;
        wkeys[prop] = key;
    }
}
static kb_decl_t *kb_pick(kb_decl_t **iw, kb_decl_t **nw, uint16_t prop) {
    if (prop >= KB_P_COUNT) return NULL;
    return iw[prop] ? iw[prop] : nw[prop];
}

static void kb_compute_node(kb_doc_t *doc, int id, float *rem_ptr) {
    kb_node_t *node = &doc->nodes[id];
    if (node->type == 2) {
        int pid = node->parent;
        if (pid >= 0) node->style = doc->nodes[pid].style;
        node->style.display = KB_DISP_INLINE;
        return;
    }
    if (id == doc->root) return;
    int pid = node->parent;
    const kb_style_t *ps = (pid >= 0) ? &doc->nodes[pid].style : &doc->nodes[doc->root].style;
    kb_style_t *st = &node->style;
    uint16_t tag = node->tag;

    uint64_t keys[64]; int rids[64]; int mc = 0;
    for (int ri = 0; ri < doc->rule_count; ri++) {
        kb_rule_t *r = &doc->rules[ri];
        if (kb_rule_match(doc, r, id)) kb_matched_add(keys, rids, &mc, kb_rule_key(r), ri);
    }
    kb_decl_t *nw[KB_P_COUNT], *iw[KB_P_COUNT];
    uint64_t nk[KB_P_COUNT], ik[KB_P_COUNT];
    k_memset(nw, 0, sizeof(nw)); k_memset(iw, 0, sizeof(iw));
    k_memset(nk, 0, sizeof(nk)); k_memset(ik, 0, sizeof(ik));
    for (int mi = 0; mi < mc; mi++) {
        const kb_rule_t *r = &doc->rules[rids[mi]];
        uint64_t key = keys[mi];
        for (int di = 0; di < r->decl_count; di++) {
            int idx = r->decl_start + di;
            if (idx < 0 || idx >= doc->decl_count) continue;
            kb_decl_t *d = &doc->decls[idx];
            if (d->flags & KB_DECLF_IMPORTANT) kb_win_add(iw, ik, d->prop, d, key);
            else kb_win_add(nw, nk, d->prop, d, key);
        }
    }
    for (int di = 0; di < node->inline_count; di++) {
        int idx = node->inline_start + di;
        if (idx < 0 || idx >= doc->decl_count) continue;
        kb_decl_t *d = &doc->decls[idx];
        uint64_t key = (1ULL << 60) | (uint64_t)(unsigned)idx;
        if (d->flags & KB_DECLF_IMPORTANT) kb_win_add(iw, ik, d->prop, d, key);
        else kb_win_add(nw, nk, d->prop, d, key);
    }

    k_memset(st, 0, sizeof(*st));
    st->color = ps->color;
    st->font_size = ps->font_size;
    st->line_height = ps->line_height;
    st->font_weight = ps->font_weight;
    st->font_style = ps->font_style;
    st->text_align = ps->text_align;
    st->text_deco = ps->text_deco;
    st->white_space = ps->white_space;
    st->text_transform = ps->text_transform;
    st->list_style = ps->list_style;
    st->visibility_hidden = ps->visibility_hidden;
    st->border_color = ps->color;

    /* ---- font-size ---- */
    float fs = ps->font_size;
    switch (tag) {
        case KB_TAG_H1: fs *= 2.0f; break;
        case KB_TAG_H2: fs *= 1.5f; break;
        case KB_TAG_H3: fs *= 1.17f; break;
        case KB_TAG_H4: fs *= 1.0f; break;
        case KB_TAG_H5: fs *= 0.83f; break;
        case KB_TAG_H6: fs *= 0.67f; break;
        case KB_TAG_SMALL: fs *= 0.85f; break;
        case KB_TAG_BIG: fs *= 1.2f; break;
        case KB_TAG_SUB: case KB_TAG_SUP: fs *= 0.8f; break;
        case KB_TAG_CODE: case KB_TAG_KBD: case KB_TAG_SAMP: case KB_TAG_PRE: fs *= 0.92f; break;
        default: break;
    }
    {
        kb_decl_t *d = kb_pick(iw, nw, KB_P_FONT_SIZE);
        if (d) {
            if (d->kind == KB_VAL_PX || d->kind == KB_VAL_PT) fs = (float)d->ival;
            else if (d->kind == KB_VAL_PCT) fs = ps->font_size * (float)d->ival / 100.0f;
            else if (d->kind == KB_VAL_EM) fs = ps->font_size * d->fval;
            else if (d->kind == KB_VAL_REM) fs = *rem_ptr * d->fval;
            else if (d->kind == KB_VAL_KEYWORD) {
                if (d->ival == KB_KW_INHERIT) fs = ps->font_size;
                else if (d->ival == KB_KW_INITIAL) fs = 16.0f;
            }
        }
    }
    if (fs < 7.0f) fs = 7.0f;
    if (fs > 48.0f) fs = 48.0f;
    fs = (float)(int)(fs + 0.5f);
    st->font_size = fs;
    if (id == doc->html) *rem_ptr = fs;

    /* ---- line-height ---- */
    st->line_height = ps->line_height;
    {
        kb_decl_t *d = kb_pick(iw, nw, KB_P_LINE_HEIGHT);
        if (d) {
            float lh = ps->line_height;
            if (d->kind == KB_VAL_NUM) lh = d->fval;
            else if (d->kind == KB_VAL_PX || d->kind == KB_VAL_PT) lh = (float)d->ival / fs;
            else if (d->kind == KB_VAL_PCT) lh = (float)d->ival / 100.0f;
            else if (d->kind == KB_VAL_EM) lh = d->fval;
            else if (d->kind == KB_VAL_REM) lh = d->fval * (*rem_ptr) / fs;
            else if (d->kind == KB_VAL_KEYWORD) {
                if (d->ival == KB_KW_NORMAL) lh = 1.25f;
                else if (d->ival == KB_KW_INHERIT) lh = ps->line_height;
            }
            if (lh < 0.8f) lh = 0.8f;
            if (lh > 4.0f) lh = 4.0f;
            st->line_height = lh;
        }
    }

    /* ---- color ---- */
    {
        bool set = false;
        kb_decl_t *d = kb_pick(iw, nw, KB_P_COLOR);
        if (d) {
            if (d->kind == KB_VAL_COLOR) { st->color = (uint32_t)d->ival & 0xFFFFFF; set = true; }
            else if (d->kind == KB_VAL_KEYWORD) {
                if (d->ival == KB_KW_CURRENTCOLOR) { st->color = ps->color; set = true; }
                else if (d->ival == KB_KW_INHERIT) { st->color = ps->color; set = true; }
                else if (d->ival == KB_KW_INITIAL) { st->color = 0x202124; set = true; }
            }
        }
        if (!set && node->color_attr) {
            uint32_t rgb; bool tr, cur;
            if (kb_parse_color_n(node->color_attr, (int)k_strlen(node->color_attr), &rgb, &tr, &cur) && !tr && !cur) {
                st->color = rgb; set = true;
            }
        }
        if (!set && tag == KB_TAG_A && node->href) st->color = 0x1a4fd6;
    }

    /* ---- background-color ---- */
    st->has_bg = 0; st->bg_color = 0;
    if (tag == KB_TAG_MARK) { st->has_bg = 1; st->bg_color = 0xFFF3A0; }
    else if (tag == KB_TAG_INPUT || tag == KB_TAG_BUTTON || tag == KB_TAG_SELECT || tag == KB_TAG_TEXTAREA) {
        st->has_bg = 1; st->bg_color = 0xE9ECEF;
    }
    {
        kb_decl_t *d = kb_pick(iw, nw, KB_P_BG_COLOR);
        if (d) {
            if (d->kind == KB_VAL_COLOR) { st->bg_color = (uint32_t)d->ival & 0xFFFFFF; st->has_bg = 1; }
            else if (d->kind == KB_VAL_TRANSPARENT) { st->has_bg = 0; }
            else if (d->kind == KB_VAL_KEYWORD) {
                if (d->ival == KB_KW_CURRENTCOLOR) { st->bg_color = st->color; st->has_bg = 1; }
                else if (d->ival == KB_KW_INHERIT) { st->bg_color = ps->bg_color; st->has_bg = ps->has_bg; }
            }
        } else if (node->bgcolor_attr) {
            uint32_t rgb; bool tr, cur;
            if (kb_parse_color_n(node->bgcolor_attr, (int)k_strlen(node->bgcolor_attr), &rgb, &tr, &cur) && !tr && !cur) {
                st->bg_color = rgb; st->has_bg = 1;
            }
        }
    }

    /* ---- border-color ---- */
    {
        bool widget = (tag == KB_TAG_INPUT || tag == KB_TAG_BUTTON || tag == KB_TAG_SELECT || tag == KB_TAG_TEXTAREA);
        uint32_t bc = widget ? 0x8A9099 : st->color;
        kb_decl_t *d = kb_pick(iw, nw, KB_P_BORDER_COLOR);
        if (d) {
            if (d->kind == KB_VAL_COLOR) bc = (uint32_t)d->ival & 0xFFFFFF;
            else if (d->kind == KB_VAL_KEYWORD) {
                if (d->ival == KB_KW_CURRENTCOLOR) bc = st->color;
                else if (d->ival == KB_KW_INHERIT) bc = ps->border_color;
            }
        }
        st->border_color = bc;
    }

    /* ---- font weight / style ---- */
    {
        bool ua_bold = (tag == KB_TAG_B || tag == KB_TAG_STRONG || tag == KB_TAG_TH ||
                        tag == KB_TAG_H1 || tag == KB_TAG_H2 || tag == KB_TAG_H3 ||
                        tag == KB_TAG_H4 || tag == KB_TAG_H5 || tag == KB_TAG_H6);
        st->font_weight = ua_bold ? 1 : ps->font_weight;
        kb_decl_t *d = kb_pick(iw, nw, KB_P_FONT_WEIGHT);
        if (d) {
            if (d->kind == KB_VAL_NUM) st->font_weight = d->fval >= 600.0f ? 1 : 0;
            else if (d->kind == KB_VAL_KEYWORD) {
                if (d->ival == KB_KW_INHERIT) st->font_weight = ps->font_weight;
                else if (d->ival == KB_KW_INITIAL) st->font_weight = 0;
            }
        }
    }
    {
        bool ua_italic = (tag == KB_TAG_EM || tag == KB_TAG_I || tag == KB_TAG_CITE ||
                          tag == KB_TAG_DFN || tag == KB_TAG_VAR || tag == KB_TAG_ADDRESS);
        st->font_style = ua_italic ? 1 : ps->font_style;
        kb_decl_t *d = kb_pick(iw, nw, KB_P_FONT_STYLE);
        if (d && d->kind == KB_VAL_KEYWORD) {
            if (d->ival == KB_KWI_INHERIT) st->font_style = ps->font_style;
            else if (d->ival == KB_KWI_INITIAL) st->font_style = 0;
            else st->font_style = d->ival ? 1 : 0;
        }
    }
    /* ---- text-decoration (ebeveynden yayilir + UA kendi cizgileri) ---- */
    {
        int own = 0;
        if ((tag == KB_TAG_A && node->href) || tag == KB_TAG_U || tag == KB_TAG_INS) own |= 1;
        if (tag == KB_TAG_S || tag == KB_TAG_STRIKE || tag == KB_TAG_DEL) own |= 2;
        kb_decl_t *d = kb_pick(iw, nw, KB_P_TEXT_DECORATION);
        if (d && d->kind == KB_VAL_KEYWORD) {
            if (d->ival == KB_KWI_INHERIT) own = 0;
            else if (d->ival == KB_KWI_INITIAL) own = 0;
            else own = d->ival;
        }
        st->text_deco = (uint8_t)((ps->text_deco | own) & 3);
    }
    /* ---- text-align ---- */
    {
        int ta = ps->text_align;
        if (tag == KB_TAG_CENTER || tag == KB_TAG_CAPTION || tag == KB_TAG_TH) ta = 1;
        kb_decl_t *d = kb_pick(iw, nw, KB_P_TEXT_ALIGN);
        if (d && d->kind == KB_VAL_KEYWORD) {
            if (d->ival == KB_KWI_INHERIT) ta = ps->text_align;
            else if (d->ival == KB_KWI_INITIAL) ta = 0;
            else if (d->ival >= 0 && d->ival <= 2) ta = d->ival;
        }
        st->text_align = (uint8_t)ta;
    }
    /* ---- text-transform ---- */
    {
        int tt = ps->text_transform;
        kb_decl_t *d = kb_pick(iw, nw, KB_P_TEXT_TRANSFORM);
        if (d && d->kind == KB_VAL_KEYWORD) {
            if (d->ival == KB_KWI_INHERIT) tt = ps->text_transform;
            else if (d->ival == KB_KWI_INITIAL) tt = 0;
            else if (d->ival >= 0 && d->ival <= 3) tt = d->ival;
        }
        st->text_transform = (uint8_t)tt;
    }
    /* ---- white-space ---- */
    {
        int ws = ps->white_space;
        if (tag == KB_TAG_PRE) ws = 1;
        kb_decl_t *d = kb_pick(iw, nw, KB_P_WHITE_SPACE);
        if (d && d->kind == KB_VAL_KEYWORD) {
            if (d->ival == KB_KWI_INHERIT) ws = ps->white_space;
            else if (d->ival == KB_KWI_INITIAL) ws = 0;
            else if (d->ival >= 0 && d->ival <= 4) ws = d->ival;
        }
        st->white_space = (uint8_t)ws;
    }
    /* ---- visibility ---- */
    {
        int vh = ps->visibility_hidden;
        kb_decl_t *d = kb_pick(iw, nw, KB_P_VISIBILITY);
        if (d && d->kind == KB_VAL_KEYWORD) {
            if (d->ival == KB_KWI_INHERIT) vh = ps->visibility_hidden;
            else if (d->ival == KB_KWI_INITIAL) vh = 0;
            else vh = d->ival ? 1 : 0;
        }
        st->visibility_hidden = (uint8_t)vh;
    }
    /* ---- list-style ---- */
    {
        int ls = ps->list_style;
        if (tag == KB_TAG_UL || tag == KB_TAG_MENU || tag == KB_TAG_DIR) ls = 1;
        else if (tag == KB_TAG_OL) ls = 2;
        kb_decl_t *d = kb_pick(iw, nw, KB_P_LIST_STYLE_TYPE);
        if (d && d->kind == KB_VAL_KEYWORD) {
            if (d->ival >= 0 && d->ival <= 2) ls = d->ival;
        }
        st->list_style = (uint8_t)ls;
    }
    /* ---- display ---- */
    {
        uint8_t disp = kb_ua_display(tag);
        if (node->hidden_attr) disp = KB_DISP_NONE;
        kb_decl_t *d = kb_pick(iw, nw, KB_P_DISPLAY);
        if (d && d->kind == KB_VAL_KEYWORD) {
            if (d->ival == KB_KWI_INHERIT) disp = ps->display;
            else if (d->ival == KB_KWI_INITIAL) disp = KB_DISP_INLINE;
            else if (d->ival >= 0 && d->ival <= KB_DISP_TABLE_CELL) disp = (uint8_t)d->ival;
        }
        st->display = disp;
    }
    st->border_box = 0;
    {
        kb_decl_t *d = kb_pick(iw, nw, KB_P_BOX_SIZING);
        if (d && d->kind == KB_VAL_KEYWORD && d->ival == 1) st->border_box = 1;
    }

    /* ---- kutu modeli: margin / padding / border ---- */
    int m[4] = {0, 0, 0, 0}, mp[4] = {0, 0, 0, 0};
    int pad[4] = {0, 0, 0, 0}, pp[4] = {0, 0, 0, 0};
    int bw[4] = {0, 0, 0, 0};
    uint8_t mip[4] = {0, 0, 0, 0}, pip[4] = {0, 0, 0, 0};
    uint8_t auto_l = 0, auto_r = 0;
    float em = fs;

    switch (tag) {
        case KB_TAG_BODY: m[0] = m[1] = m[2] = m[3] = 8; break;
        case KB_TAG_P: m[0] = m[2] = (int)(em + 0.5f); break;
        case KB_TAG_H1: m[0] = m[2] = (int)(em * 0.67f + 0.5f); break;
        case KB_TAG_H2: m[0] = m[2] = (int)(em * 0.75f + 0.5f); break;
        case KB_TAG_H3: m[0] = m[2] = (int)(em * 0.83f + 0.5f); break;
        case KB_TAG_H4: m[0] = m[2] = (int)(em * 1.12f + 0.5f); break;
        case KB_TAG_H5: m[0] = m[2] = (int)(em * 1.5f + 0.5f); break;
        case KB_TAG_H6: m[0] = m[2] = (int)(em * 1.67f + 0.5f); break;
        case KB_TAG_UL: case KB_TAG_OL: case KB_TAG_MENU: case KB_TAG_DIR:
            m[0] = m[2] = (int)(em + 0.5f); pad[3] = 40; break;
        case KB_TAG_DL: m[0] = m[2] = (int)(em + 0.5f); break;
        case KB_TAG_DD: pad[3] = 40; break;
        case KB_TAG_BLOCKQUOTE: m[0] = m[2] = (int)(em + 0.5f); m[1] = m[3] = 40; break;
        case KB_TAG_PRE: m[0] = m[2] = (int)(em + 0.5f); break;
        case KB_TAG_FIGURE: m[0] = m[2] = (int)(em + 0.5f); m[1] = m[3] = 40; break;
        case KB_TAG_HR: m[0] = m[2] = (int)(em * 0.5f + 0.5f); auto_l = auto_r = 1; bw[0] = 1; break;
        case KB_TAG_FIELDSET: pad[0] = pad[2] = 5; pad[1] = pad[3] = 8; bw[0] = bw[1] = bw[2] = bw[3] = 1; m[1] = m[3] = 2; break;
        case KB_TAG_LEGEND: pad[1] = pad[3] = 2; break;
        case KB_TAG_TD: case KB_TAG_TH: pad[0] = pad[2] = 3; pad[1] = pad[3] = 4; break;
        case KB_TAG_INPUT: pad[0] = pad[2] = 3; pad[1] = pad[3] = 6; bw[0] = bw[1] = bw[2] = bw[3] = 1; break;
        case KB_TAG_BUTTON: pad[0] = pad[2] = 4; pad[1] = pad[3] = 9; bw[0] = bw[1] = bw[2] = bw[3] = 1; break;
        case KB_TAG_SELECT: pad[0] = pad[2] = 2; pad[1] = pad[3] = 4; bw[0] = bw[1] = bw[2] = bw[3] = 1; break;
        case KB_TAG_TEXTAREA: pad[0] = pad[1] = pad[2] = pad[3] = 4; bw[0] = bw[1] = bw[2] = bw[3] = 1; break;
        default: break;
    }
    {
        const kb_decl_t *md[4] = { kb_pick(iw, nw, KB_P_MARGIN_TOP), kb_pick(iw, nw, KB_P_MARGIN_RIGHT),
                                   kb_pick(iw, nw, KB_P_MARGIN_BOTTOM), kb_pick(iw, nw, KB_P_MARGIN_LEFT) };
        const kb_decl_t *pd[4] = { kb_pick(iw, nw, KB_P_PADDING_TOP), kb_pick(iw, nw, KB_P_PADDING_RIGHT),
                                   kb_pick(iw, nw, KB_P_PADDING_BOTTOM), kb_pick(iw, nw, KB_P_PADDING_LEFT) };
        const kb_decl_t *bd[4] = { kb_pick(iw, nw, KB_P_BORDER_TOP_W), kb_pick(iw, nw, KB_P_BORDER_RIGHT_W),
                                   kb_pick(iw, nw, KB_P_BORDER_BOTTOM_W), kb_pick(iw, nw, KB_P_BORDER_LEFT_W) };
        for (int i = 0; i < 4; i++) {
            if (md[i]) {
                int pct; bool ip, ia, ii;
                int v = kb_len_resolve(md[i], em, *rem_ptr, &pct, &ip, &ia, &ii);
                if (ip) { m[i] = 0; mp[i] = pct; mip[i] = 1; }
                else if (ii) { m[i] = ps->margin[i]; mp[i] = ps->margin_pct[i]; mip[i] = ps->margin_is_pct[i]; }
                else { m[i] = v; mp[i] = 0; mip[i] = 0; }
                if (ia) { if (i == 3) auto_l = 1; else if (i == 1) auto_r = 1; }
            }
            if (pd[i]) {
                int pct; bool ip, ia, ii;
                int v = kb_len_resolve(pd[i], em, *rem_ptr, &pct, &ip, &ia, &ii);
                if (ip) { pad[i] = 0; pp[i] = pct; pip[i] = 1; }
                else if (ii) { pad[i] = ps->padding[i]; pp[i] = ps->padding_pct[i]; pip[i] = ps->padding_is_pct[i]; }
                else { pad[i] = v; pp[i] = 0; pip[i] = 0; }
            }
            if (bd[i]) {
                int pct; bool ip, ia, ii;
                int v = kb_len_resolve(bd[i], em, *rem_ptr, &pct, &ip, &ia, &ii);
                if (ip) v = 0;
                if (!ii && !ip) bw[i] = v;
                if (bw[i] < 0) bw[i] = 0;
                if (bw[i] > 16) bw[i] = 16;
            }
        }
    }
    for (int i = 0; i < 4; i++) {
        st->margin[i] = m[i]; st->margin_pct[i] = mp[i]; st->margin_is_pct[i] = mip[i];
        st->padding[i] = pad[i]; st->padding_pct[i] = pp[i]; st->padding_is_pct[i] = pip[i];
        st->border_w[i] = bw[i];
    }
    st->margin_auto_l = auto_l;
    st->margin_auto_r = auto_r;

    /* ---- border-radius ---- */
    st->radius = 0;
    if (tag == KB_TAG_INPUT || tag == KB_TAG_BUTTON || tag == KB_TAG_SELECT || tag == KB_TAG_TEXTAREA) st->radius = 3;
    {
        kb_decl_t *d = kb_pick(iw, nw, KB_P_BORDER_RADIUS);
        if (d) {
            if (d->kind == KB_VAL_PCT) st->radius = 8;
            else {
                int pct; bool ip, ia, ii;
                int v = kb_len_resolve(d, em, *rem_ptr, &pct, &ip, &ia, &ii);
                if (!ii && !ip) st->radius = v;
            }
        }
        if (st->radius < 0) st->radius = 0;
        if (st->radius > 64) st->radius = 64;
    }

    /* ---- width / max-width / height / min-height ---- */
    st->width_mode = 0; st->width_px = 0; st->width_pct = 0;
    st->max_width_mode = 0; st->max_width_px = 0; st->max_width_pct = 0;
    st->height_mode = 0; st->height_px = 0;
    st->min_height_px = 0;
    {
        kb_decl_t *d = kb_pick(iw, nw, KB_P_WIDTH);
        if (d) {
            if (d->kind == KB_VAL_PX || d->kind == KB_VAL_PT) { st->width_mode = 1; st->width_px = d->ival; }
            else if (d->kind == KB_VAL_PCT) { st->width_mode = 2; st->width_pct = d->ival; }
            else if (d->kind == KB_VAL_EM || d->kind == KB_VAL_REM) {
                int pct; bool ip, ia, ii;
                st->width_px = kb_len_resolve(d, em, *rem_ptr, &pct, &ip, &ia, &ii);
                st->width_mode = 1;
            } else if (d->kind == KB_VAL_AUTO) { st->width_mode = 0; }
            else if (d->kind == KB_VAL_KEYWORD && d->ival == KB_KW_INHERIT) {
                st->width_mode = ps->width_mode; st->width_px = ps->width_px; st->width_pct = ps->width_pct;
            }
        } else if (node->width_attr) {
            bool pc = false;
            int v = kb_parse_html_dim_attr(node->width_attr, &pc);
            if (v >= 0) { if (pc) { st->width_mode = 2; st->width_pct = v; } else { st->width_mode = 1; st->width_px = v; } }
        }
        d = kb_pick(iw, nw, KB_P_MAX_WIDTH);
        if (d) {
            if (d->kind == KB_VAL_PX || d->kind == KB_VAL_PT) { st->max_width_mode = 1; st->max_width_px = d->ival; }
            else if (d->kind == KB_VAL_PCT) { st->max_width_mode = 2; st->max_width_pct = d->ival; }
            else if (d->kind == KB_VAL_EM || d->kind == KB_VAL_REM) {
                int pct; bool ip, ia, ii;
                st->max_width_px = kb_len_resolve(d, em, *rem_ptr, &pct, &ip, &ia, &ii);
                st->max_width_mode = 1;
            } else if (d->kind == KB_VAL_KEYWORD && d->ival == KB_KW_INHERIT) {
                st->max_width_mode = ps->max_width_mode; st->max_width_px = ps->max_width_px; st->max_width_pct = ps->max_width_pct;
            }
        }
        d = kb_pick(iw, nw, KB_P_HEIGHT);
        if (d) {
            if (d->kind == KB_VAL_PX || d->kind == KB_VAL_PT) { st->height_mode = 1; st->height_px = d->ival; }
            else if (d->kind == KB_VAL_EM || d->kind == KB_VAL_REM) {
                int pct; bool ip, ia, ii;
                st->height_px = kb_len_resolve(d, em, *rem_ptr, &pct, &ip, &ia, &ii);
                st->height_mode = 1;
            } else if (d->kind == KB_VAL_KEYWORD && d->ival == KB_KW_INHERIT) {
                st->height_mode = ps->height_mode; st->height_px = ps->height_px;
            }
        } else if (node->height_attr) {
            bool pc = false;
            int v = kb_parse_html_dim_attr(node->height_attr, &pc);
            if (v >= 0 && !pc) { st->height_mode = 1; st->height_px = v; }
        }
        d = kb_pick(iw, nw, KB_P_MIN_HEIGHT);
        if (d) {
            if (d->kind == KB_VAL_PX || d->kind == KB_VAL_PT) st->min_height_px = d->ival;
            else if (d->kind == KB_VAL_EM || d->kind == KB_VAL_REM) {
                int pct; bool ip, ia, ii;
                st->min_height_px = kb_len_resolve(d, em, *rem_ptr, &pct, &ip, &ia, &ii);
            }
        }
        if (st->min_height_px < 0) st->min_height_px = 0;
    }

    for (int c = node->first_child; c >= 0; c = doc->nodes[c].next_sibling)
        kb_compute_node(doc, c, rem_ptr);
}
/*__KB_END__*/
