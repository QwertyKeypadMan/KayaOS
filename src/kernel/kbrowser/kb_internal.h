/*
 * kb_internal.h - KayaOS hafif HTML/CSS tarayici motoru (ic basliklar)
 * ----------------------------------------------------------------------
 * kbrowser.c'nin kullandigi DOM, CSS, yerlesim (layout), cizim ve resim
 * cozumleme katmanlarinin ortak sozlesmesi. Tum tamponlar statiktir;
 * sayfa gecislerinde sifirlanir, kmalloc ile sizinti olusturmaz.
 */
#ifndef KB_INTERNAL_H
#define KB_INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* ---- Kapasiteler ---- */
#define KB_MAX_NODES            2048
#define KB_MAX_IMAGES           16
#define KB_MAX_LINKS            256
#define KB_MAX_RULES            512
#define KB_MAX_DECLS            3072
#define KB_URL_MAX              384
#define KB_ADDR_MAX             384
#define KB_PATH_MAX             256
#define KB_TEXT_POOL_SIZE       (192 * 1024)
#define KB_ATTR_POOL_SIZE       (160 * 1024)
#define KB_LAYOUT_TEXT_SIZE     (128 * 1024)
#define KB_MAX_OPS              12288
#define KB_MAX_DEPTH            64
#define KB_MAX_LINE_ITEMS       256
#define KB_MAX_TABLE_ROWS       128
#define KB_MAX_TABLE_COLS       16
#define KB_MAX_IMAGE_PIXELS     (1024 * 1024)   /* 4 MB statik piksel havuzu */
#define KB_MAX_FAVICON_PIXELS   (64 * 64)

/* ---- HTTP tampon boyutlari (kbrowser.c ve resim katmani ortak kullanir) ---- */
#define KB_PAGE_RAW_SIZE        (384 * 1024)
#define KB_PAGE_DECODE_SIZE     (768 * 1024)
#define KB_IMG_RAW_SIZE         (256 * 1024)
#define KB_IMG_DECODE_SIZE      (512 * 1024)
#define KB_ICON_RAW_SIZE        (64 * 1024)

/* ---- Yonler ---- */
enum {
    KB_SIDE_TOP = 0,
    KB_SIDE_RIGHT = 1,
    KB_SIDE_BOTTOM = 2,
    KB_SIDE_LEFT = 3
};

/* ---- Gorunum (display) turleri ---- */
enum {
    KB_DISP_NONE = 0,
    KB_DISP_BLOCK,
    KB_DISP_INLINE,
    KB_DISP_INLINE_BLOCK,
    KB_DISP_LIST_ITEM,
    KB_DISP_TABLE,
    KB_DISP_TABLE_ROW,
    KB_DISP_TABLE_CELL
};

/* ---- Tag kimlikleri (X-macro: hem enum hem isim tablosu) ---- */
#define KB_TAG_LIST(X) \
    X(UNKNOWN, "") \
    X(HTML, "html") X(HEAD, "head") X(BODY, "body") X(TITLE, "title") \
    X(STYLE, "style") X(SCRIPT, "script") X(META, "meta") X(LINK, "link") \
    X(BASE, "base") X(NOSCRIPT, "noscript") X(TEMPLATE, "template") \
    X(DIV, "div") X(P, "p") X(SPAN, "span") X(A, "a") X(IMG, "img") \
    X(BR, "br") X(HR, "hr") \
    X(H1, "h1") X(H2, "h2") X(H3, "h3") X(H4, "h4") X(H5, "h5") X(H6, "h6") \
    X(UL, "ul") X(OL, "ol") X(LI, "li") X(DL, "dl") X(DT, "dt") X(DD, "dd") \
    X(STRONG, "strong") X(B, "b") X(EM, "em") X(I, "i") X(U, "u") X(S, "s") \
    X(STRIKE, "strike") X(DEL, "del") X(INS, "ins") X(SMALL, "small") X(BIG, "big") \
    X(SUB, "sub") X(SUP, "sup") X(CODE, "code") X(PRE, "pre") X(BLOCKQUOTE, "blockquote") \
    X(Q, "q") X(CITE, "cite") X(ABBR, "abbr") X(DFN, "dfn") X(KBD, "kbd") \
    X(SAMP, "samp") X(VAR, "var") X(MARK, "mark") X(TIME, "time") \
    X(TABLE, "table") X(THEAD, "thead") X(TBODY, "tbody") X(TFOOT, "tfoot") \
    X(TR, "tr") X(TD, "td") X(TH, "th") X(CAPTION, "caption") X(COLGROUP, "colgroup") X(COL, "col") \
    X(HEADER, "header") X(FOOTER, "footer") X(MAIN, "main") X(SECTION, "section") \
    X(ARTICLE, "article") X(ASIDE, "aside") X(NAV, "nav") X(FIGURE, "figure") \
    X(FIGCAPTION, "figcaption") \
    X(FORM, "form") X(LABEL, "label") X(INPUT, "input") X(BUTTON, "button") \
    X(TEXTAREA, "textarea") X(SELECT, "select") X(OPTION, "option") X(OPTGROUP, "optgroup") \
    X(FIELDSET, "fieldset") X(LEGEND, "legend") \
    X(VIDEO, "video") X(AUDIO, "audio") X(SOURCE, "source") X(CANVAS, "canvas") \
    X(SVG, "svg") X(IFRAME, "iframe") X(OBJECT, "object") X(EMBED, "embed") X(PARAM, "param") \
    X(WBR, "wbr") X(CENTER, "center") X(FONT, "font") X(ADDRESS, "address") \
    X(DETAILS, "details") X(SUMMARY, "summary") X(DIALOG, "dialog") X(MENU, "menu") \
    X(DIR, "dir") X(MAP, "map") X(AREA, "area") X(PROGRESS, "progress") X(METER, "meter") \
    X(OUTPUT, "output") X(SEARCH, "search") X(HGROUP, "hgroup") X(DATA, "data") \
    X(BDI, "bdi") X(BDO, "bdo") X(RUBY, "ruby") X(RT, "rt") X(RP, "rp")

enum {
#define KB_X_TAG_ENUM(e, n) KB_TAG_##e,
    KB_TAG_LIST(KB_X_TAG_ENUM)
#undef KB_X_TAG_ENUM
    KB_TAG_COUNT
};

/* ---- CSS deger turleri ---- */
enum {
    KB_VAL_NONE = 0,
    KB_VAL_PX,
    KB_VAL_PCT,
    KB_VAL_EM,
    KB_VAL_REM,
    KB_VAL_PT,
    KB_VAL_NUM,
    KB_VAL_KEYWORD,
    KB_VAL_COLOR,
    KB_VAL_AUTO,
    KB_VAL_TRANSPARENT
};

/* ---- CSS ozellik kimlikleri ---- */
enum {
    KB_P_COLOR = 1,
    KB_P_BACKGROUND,
    KB_P_BG_COLOR,
    KB_P_FONT_SIZE,
    KB_P_FONT_WEIGHT,
    KB_P_FONT_STYLE,
    KB_P_LINE_HEIGHT,
    KB_P_TEXT_ALIGN,
    KB_P_TEXT_DECORATION,
    KB_P_TEXT_TRANSFORM,
    KB_P_DISPLAY,
    KB_P_VISIBILITY,
    KB_P_WHITE_SPACE,
    KB_P_WIDTH,
    KB_P_MAX_WIDTH,
    KB_P_HEIGHT,
    KB_P_MIN_HEIGHT,
    KB_P_MARGIN_TOP,
    KB_P_MARGIN_RIGHT,
    KB_P_MARGIN_BOTTOM,
    KB_P_MARGIN_LEFT,
    KB_P_PADDING_TOP,
    KB_P_PADDING_RIGHT,
    KB_P_PADDING_BOTTOM,
    KB_P_PADDING_LEFT,
    KB_P_BORDER_TOP_W,
    KB_P_BORDER_RIGHT_W,
    KB_P_BORDER_BOTTOM_W,
    KB_P_BORDER_LEFT_W,
    KB_P_BORDER_COLOR,
    KB_P_BORDER_RADIUS,
    KB_P_BOX_SIZING,
    KB_P_LIST_STYLE_TYPE,
    KB_P_OVERFLOW
};

/* ---- Hesaplanmis (computed) stil ---- */
typedef struct {
    uint32_t color;             /* 0x00RRGGBB */
    uint32_t bg_color;
    uint32_t border_color;
    float    font_size;         /* px */
    float    line_height;       /* carpan (1.35 = normal) */
    int32_t  margin[4];
    int32_t  padding[4];
    int32_t  border_w[4];
    int32_t  margin_pct[4];
    int32_t  padding_pct[4];
    int32_t  width_px;
    int32_t  width_pct;
    int32_t  max_width_px;
    int32_t  max_width_pct;
    int32_t  height_px;
    int32_t  min_height_px;
    int32_t  radius;
    uint8_t  width_mode;        /* 0 auto, 1 px, 2 pct */
    uint8_t  max_width_mode;
    uint8_t  height_mode;       /* 0 yok, 1 px */
    uint8_t  margin_is_pct[4];
    uint8_t  padding_is_pct[4];
    uint8_t  margin_auto_l;
    uint8_t  margin_auto_r;
    uint8_t  display;           /* KB_DISP_* */
    uint8_t  text_align;        /* 0 sol, 1 orta, 2 sag */
    uint8_t  font_weight;       /* 0 normal, 1 bold */
    uint8_t  font_style;        /* 0 normal, 1 italic */
    uint8_t  text_deco;         /* bit0 alt cizgi, bit1 ustu cizili */
    uint8_t  white_space;       /* 0 normal, 1 pre, 2 pre-wrap */
    uint8_t  text_transform;    /* 0 yok, 1 buyuk, 2 kucuk, 3 baslik */
    uint8_t  has_bg;
    uint8_t  border_box;
    uint8_t  list_style;        /* 0 yok, 1 madde, 2 sayi */
    uint8_t  visibility_hidden;
} kb_style_t;

typedef struct kb_node {
    kb_style_t  style;
    const char *tag_custom;
    const char *text;           /* metin dugumleri */
    int32_t     text_len;
    const char *id;
    const char *classes;
    const char *style_attr;
    const char *href;
    const char *src;
    const char *alt;
    const char *rel_attr;
    const char *color_attr;
    const char *bgcolor_attr;
    const char *width_attr;
    const char *height_attr;
    const char *value_attr;
    const char *placeholder_attr;
    int32_t     parent;
    int32_t     first_child;
    int32_t     last_child;
    int32_t     next_sibling;
    int16_t     image_id;       /* IMG icin kb_doc.images indeksi, yoksa -1 */
    int16_t     link_id;        /* A icin kb_doc.links indeksi (1-tabanli), yoksa 0 */
    uint16_t    inline_start;   /* style attr bildirimleri kb_doc.decls icinde */
    uint16_t    inline_count;
    uint16_t    tag;            /* KB_TAG_* */
    uint8_t     type;           /* 0 kok, 1 eleman, 2 metin */
    uint8_t     is_void;
    uint8_t     colspan;
    uint8_t     hidden_attr;
} kb_node_t;

/* ---- CSS secicileri ---- */
typedef struct {
    uint16_t    tag_known;      /* 0: herhangi; KB_TAG_*; 0xFFFF: tag_str */
    const char *tag_str;
    const char *id;
    const char *cls[4];
    uint8_t     cls_count;
} kb_compound_t;

typedef struct {
    kb_compound_t comp[4];      /* soldan saga */
    uint8_t       comb[3];      /* 0: torun (bosluk), 1: cocuk (>) */
    uint8_t       count;
    uint8_t       spec_id;
    uint8_t       spec_class;
    uint8_t       spec_tag;
    uint16_t      order;
    uint16_t      decl_start;
    uint16_t      decl_count;
} kb_rule_t;

typedef struct {
    uint16_t prop;
    uint8_t  kind;
    uint8_t  flags;
    int32_t  ival;              /* renk, px, yuzde, keyword kodu */
    float    fval;              /* em/rem/oran/sayi */
} kb_decl_t;

typedef struct {
    char     url[KB_URL_MAX];
    bool     loaded;
    int      width;
    int      height;
    uint32_t *pixels;           /* statik piksel havuzuna isaret eder */
} kb_image_t;

typedef struct {
    kb_node_t  nodes[KB_MAX_NODES];
    int        node_count;
    int        root;
    int        html;
    int        head;
    int        body;

    char       text_pool[KB_TEXT_POOL_SIZE];
    size_t     text_used;
    char       attr_pool[KB_ATTR_POOL_SIZE];
    size_t     attr_used;

    kb_rule_t  rules[KB_MAX_RULES];
    int        rule_count;
    kb_decl_t  decls[KB_MAX_DECLS];
    int        decl_count;

    char       title[160];
    char       page_url[KB_URL_MAX];      /* kanonik sayfa adresi */
    char       base_url[KB_URL_MAX];      /* <base href> veya page_url */
    char       favicon_url[KB_URL_MAX];
    char       base_href_raw[KB_URL_MAX];
    char       favicon_href_raw[KB_URL_MAX];

    kb_image_t images[KB_MAX_IMAGES];
    int        image_count;

    const char *links[KB_MAX_LINKS];      /* attr_pool icindeki href'ler */
    int        link_count;
} kb_doc_t;

extern kb_doc_t g_kb_doc;

/* ---- Cizim listesi (display list) ---- */
enum {
    KB_OP_RECT = 1,
    KB_OP_TEXT = 2,
    KB_OP_IMAGE = 3
};

#define KB_OPF_HAS_FILL   (1u << 0)
#define KB_OPF_BOLD       (1u << 1)
#define KB_OPF_ITALIC     (1u << 2)
#define KB_OPF_UNDERLINE  (1u << 3)
#define KB_OPF_STRIKE     (1u << 4)
#define KB_OPF_BORDER     (1u << 5)

typedef struct {
    uint8_t     kind;
    uint8_t     flags;
    int16_t     link_id;        /* 0 yok, 1.. link tablosu */
    int16_t     image_id;       /* KB_OP_IMAGE icin */
    int16_t     radius;
    int16_t     border_w;
    int32_t     x, y, w, h;     /* belge koordinatlari */
    uint32_t    color;          /* metin / cerceve rengi */
    uint32_t    fill;           /* dolgu rengi */
    float       font_size;
    const char *text;           /* KB_OP_TEXT */
} kb_op_t;

typedef struct {
    kb_op_t *ops;
    int      op_count;
    int      op_cap;
    int      page_height;
    uint32_t page_bg;
    int      view_w;
    bool     valid;
} kb_layout_result_t;

/* ===================== kb_html.c API ===================== */
void kb_doc_parse(kb_doc_t *doc, const char *html, int html_len,
                  const char *page_url, int view_w);
const char *kb_node_tag_name(const kb_node_t *node);
const char *kb_intern(kb_doc_t *doc, const char *s, int len);
bool kb_tag_is_void(uint16_t tag);
bool kb_attr_has_class(const char *classes, const char *cls);
bool kb_url_resolve(const char *base, const char *href, char *out, size_t out_size);

/* ===================== kb_layout.c API ===================== */
bool kb_layout_page(kb_doc_t *doc, int view_w, int view_h);
const kb_layout_result_t *kb_layout_result(void);
const char *kb_layout_hit_link(int doc_x, int doc_y);

/* ===================== kb_image.c API ===================== */
void kb_images_reset(void);
bool kb_image_decode(kb_image_t *img, const uint8_t *data, size_t len,
                     int max_w, int max_h);
bool kb_favicon_decode(const uint8_t *data, size_t len, int max_w, int max_h,
                       uint32_t **out_pixels, int *out_w, int *out_h);
void kb_blit_rgba_scaled(const uint32_t *src, int sw, int sh,
                         int dx, int dy, int dw, int dh,
                         int clip_x, int clip_y, int clip_w, int clip_h);

#endif /* KB_INTERNAL_H */
