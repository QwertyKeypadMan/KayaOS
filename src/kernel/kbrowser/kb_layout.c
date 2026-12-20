/*
 * kb_layout.c - KayaOS tarayici: kutu modeli + satir duzeni + display list
 * ------------------------------------------------------------------------
 * DOM agacini kb_internal.h'deki kb_op_t cizim listesine cevirir:
 *   - blok kutular: margin / padding / border / arka plan / width / max-width
 *   - satir ici akis: kelime sarma, uzun kelime kirma, text-align, pre
 *   - inline-block / resim / form bilesenleri (shrink-to-fit + dry-run olcum)
 *   - listeler (madde/sayi isaretleri), tablolar (tercih edilen sutun genisligi)
 *   - baglanti (link) tablosu ve isabet testi
 * Tum tamponlar statiktir; g_dry_run=true iken op/ metin havuzu tuketilmez.
 */
#include "kb_internal.h"
#include "kernel/kstring.h"
#include "kernel/gui.h"

static kb_doc_t *g_doc;
static kb_op_t g_ops[KB_MAX_OPS];
static kb_layout_result_t g_result;
static char g_text_pool[KB_LAYOUT_TEXT_SIZE];
static size_t g_text_used;
static bool g_dry_run;
static int g_cur_depth;
static char g_link_urls[KB_MAX_LINKS][KB_URL_MAX];

static int kb_f2i(float v) { return (int)(v < 0.0f ? v - 0.5f : v + 0.5f); }

static int kb_measure_n(const char *s, int len, float fs) {
    static char mb[768];
    if (!s || len <= 0) return 0;
    int n = len;
    if (n > (int)sizeof(mb) - 1) n = (int)sizeof(mb) - 1;
    k_memcpy(mb, s, (size_t)n);
    mb[n] = '\0';
    int w = ui_text_width(mb, fs);
    return w < 0 ? 0 : w;
}

static uint8_t kb_style_flags(const kb_style_t *st) {
    uint8_t f = 0;
    if (st->font_weight) f |= KB_OPF_BOLD;
    if (st->font_style) f |= KB_OPF_ITALIC;
    if (st->text_deco & 1) f |= KB_OPF_UNDERLINE;
    if (st->text_deco & 2) f |= KB_OPF_STRIKE;
    return f;
}

static int kb_pad_px(const kb_style_t *st, int side, int base) {
    if (st->padding_is_pct[side]) return st->padding_pct[side] * base / 100;
    return st->padding[side];
}

static int kb_mar_px(const kb_style_t *st, int side, int base) {
    if (st->margin_is_pct[side]) return st->margin_pct[side] * base / 100;
    return st->margin[side];
}

static void kb_line_metrics(const kb_style_t *st, int *out_h) {
    float lh = st->font_size * st->line_height;
    int h = kb_f2i(lh);
    int fs = kb_f2i(st->font_size);
    if (h < fs) h = fs;
    if (h < 1) h = 1;
    *out_h = h;
}

/* =====================================================================
 * OP YARDIMCILARI
 * ===================================================================== */

static kb_op_t *kb_op_new(uint8_t kind) {
    if (g_dry_run) return NULL;
    if (g_result.op_count >= KB_MAX_OPS) return NULL;
    kb_op_t *op = &g_ops[g_result.op_count++];
    k_memset(op, 0, sizeof(*op));
    op->kind = kind;
    return op;
}

static void kb_emit_fill_rect(int x, int y, int w, int h, uint32_t color, int radius) {
    if (g_dry_run || w <= 0 || h <= 0) return;
    kb_op_t *op = kb_op_new(KB_OP_RECT);
    if (!op) return;
    op->x = x; op->y = y; op->w = w; op->h = h;
    op->fill = color; op->color = color;
    op->flags = KB_OPF_HAS_FILL;
    op->radius = (int16_t)radius;
}

static void kb_emit_border_rect(int x, int y, int w, int h, uint32_t color,
                                int bw, int radius) {
    if (g_dry_run || w <= 0 || h <= 0 || bw <= 0) return;
    kb_op_t *op = kb_op_new(KB_OP_RECT);
    if (!op) return;
    op->x = x; op->y = y; op->w = w; op->h = h;
    op->color = color;
    op->flags = KB_OPF_BORDER;
    op->border_w = (int16_t)bw;
    op->radius = (int16_t)radius;
}

static void kb_emit_text_op(int x, int y, int w, int h, const char *s, int len,
                            uint32_t color, float fs, uint8_t flags, int link_id) {
    if (g_dry_run || !s || len <= 0) return;
    /* Ayni satirda ayni stilli komsu parcalari tek op'ta birlestir. */
    if (g_result.op_count > 0) {
        kb_op_t *prev = &g_ops[g_result.op_count - 1];
        if (prev->kind == KB_OP_TEXT && prev->link_id == (int16_t)link_id &&
            prev->flags == flags && prev->color == color && prev->font_size == fs &&
            prev->y == y && prev->x + prev->w == x && prev->text) {
            size_t plen = k_strlen(prev->text);
            size_t off = (size_t)(prev->text - g_text_pool);
            if (off + plen + 1 == g_text_used &&
                g_text_used + (size_t)len + 1 <= sizeof(g_text_pool)) {
                char *dst = g_text_pool + g_text_used - 1;
                k_memcpy(dst, s, (size_t)len);
                dst[len] = '\0';
                g_text_used += (size_t)len;
                prev->w += w;
                return;
            }
        }
    }
    if (g_text_used + (size_t)len + 1 > sizeof(g_text_pool)) return;
    kb_op_t *op = kb_op_new(KB_OP_TEXT);
    if (!op) return;
    char *dst = g_text_pool + g_text_used;
    k_memcpy(dst, s, (size_t)len);
    dst[len] = '\0';
    g_text_used += (size_t)len + 1;
    op->x = x; op->y = y; op->w = w; op->h = h;
    op->color = color; op->font_size = fs; op->flags = flags;
    op->link_id = (int16_t)link_id;
    op->text = dst;
}

/* =====================================================================
 * SATIR ICI OGE VE AKIS
 * ===================================================================== */

enum {
    KB_IT_TEXT = 0,
    KB_IT_SPACE,
    KB_IT_BOXEL,
    KB_IT_IMAGE,
    KB_IT_WIDGET,
    KB_IT_BR
};

typedef struct {
    uint8_t  kind;
    uint8_t  flags;
    int16_t  link_id;
    int16_t  image_id;
    int      node_id;
    int      w, h;
    int      xoff, yoff;
    int      inner_w;
    int      box_h;
    uint8_t  len;
    uint32_t color;
    float    fs;
    char     text[64];
} kb_item_t;

typedef struct {
    int content_x, content_y, content_w;
    int cursor_y;
    int prev_mb;
    int ol_counter;
    int base_lh;
    uint8_t text_align;
    uint8_t no_wrap;
    kb_item_t items[KB_MAX_LINE_ITEMS];
    int item_count;
} kb_flow_t;

static int lay_element(int id, int bx, int by, int content_w, int pct_base,
                       const char *marker, int16_t inh_link);
static int lay_table(int id, int cx, int cy, int cw);
static void flow_lay_block(kb_flow_t *flow, int id, int16_t link_id);
static void flow_walk_node(kb_flow_t *flow, int id, int16_t link_id);
static int measure_content_max(int id);
static int measure_outer_width(int id);
void kb_layout_widget_emit(int node_id, int x, int y, int w, int h, int link_id);

static int flow_line_used(const kb_flow_t *flow) {
    int used = 0;
    for (int i = 0; i < flow->item_count; i++) used += flow->items[i].w;
    return used;
}

static void flow_clear_pending_space(kb_flow_t *flow) {
    while (flow->item_count > 0 && flow->items[flow->item_count - 1].kind == KB_IT_SPACE)
        flow->item_count--;
}

static void flow_flush_line(kb_flow_t *flow, bool force) {
    int n = flow->item_count;
    while (n > 0 && flow->items[n - 1].kind == KB_IT_SPACE) n--;
    if (n <= 0) {
        flow->item_count = 0;
        if (force) flow->cursor_y += flow->base_lh > 0 ? flow->base_lh : 16;
        return;
    }
    int line_h = 0, total_w = 0;
    for (int i = 0; i < n; i++) {
        if (flow->items[i].h > line_h) line_h = flow->items[i].h;
        total_w += flow->items[i].w;
    }
    if (line_h <= 0) line_h = flow->base_lh > 0 ? flow->base_lh : 16;
    int off = 0;
    if (flow->text_align == 1) off = (flow->content_w - total_w) / 2;
    else if (flow->text_align == 2) off = flow->content_w - total_w;
    if (off < 0) off = 0;

    int x = flow->content_x + off;
    int top = flow->cursor_y;
    for (int i = 0; i < n; i++) {
        kb_item_t *it = &flow->items[i];
        if (it->kind == KB_IT_SPACE) { x += it->w; continue; }
        int iy = top + (line_h - it->h) / 2;
        if (it->kind == KB_IT_TEXT) {
            int fs_i = kb_f2i(it->fs);
            int draw_y = iy + kb_f2i((float)(it->h - fs_i) * 0.35f);
            if (draw_y < iy) draw_y = iy;
            kb_emit_text_op(x, draw_y, it->w, it->h, it->text, (int)it->len,
                            it->color, it->fs, it->flags, it->link_id);
        } else if (it->kind == KB_IT_IMAGE) {
            if (!g_dry_run) {
                kb_op_t *op = kb_op_new(KB_OP_IMAGE);
                if (op) {
                    op->x = x; op->y = iy + it->yoff;
                    op->w = it->inner_w; op->h = it->box_h;
                    op->image_id = it->image_id;
                    op->link_id = it->link_id;
                }
            }
        } else if (it->kind == KB_IT_BOXEL) {
            lay_element(it->node_id, x + it->xoff, iy + it->yoff,
                        it->inner_w, flow->content_w, NULL, it->link_id);
        } else if (it->kind == KB_IT_WIDGET) {
            kb_layout_widget_emit(it->node_id, x, iy + it->yoff,
                                  it->inner_w, it->box_h, it->link_id);
        }
        x += it->w;
    }
    flow->cursor_y = top + line_h;
    flow->item_count = 0;
}

static void flow_add_long_text(kb_flow_t *flow, const kb_item_t *item) {
    const char *s = item->text;
    int len = (int)item->len;
    int maxw = flow->content_w > 0 ? flow->content_w : 1;
    while (len > 0) {
        int take = 0;
        for (int i = 1; i <= len; i++) {
            if (i < len && ((unsigned char)s[i] & 0xC0) == 0x80) continue;
            int w = kb_measure_n(s, i, item->fs);
            if (i == 1 || w <= maxw) take = i;
            if (w > maxw) break;
        }
        if (take <= 0) take = 1;
        if (take > 63) take = 63;
        kb_item_t part = *item;
        part.len = (uint8_t)take;
        k_memcpy(part.text, s, (size_t)take);
        part.text[take] = '\0';
        part.w = kb_measure_n(part.text, take, part.fs);
        if (flow->item_count >= KB_MAX_LINE_ITEMS) flow_flush_line(flow, false);
        flow->items[flow->item_count++] = part;
        s += take;
        len -= take;
        if (len > 0) {
            flow_flush_line(flow, false);
            if (flow->prev_mb > 0) { flow->cursor_y += flow->prev_mb; flow->prev_mb = 0; }
        }
    }
}

static void flow_add_item(kb_flow_t *flow, const kb_item_t *item) {
    if (item->kind == KB_IT_BR) {
        flow_flush_line(flow, true);
        return;
    }
    if (item->kind == KB_IT_SPACE) {
        if (flow->item_count == 0) return;
        if (flow->items[flow->item_count - 1].kind == KB_IT_SPACE) return;
    }
    if (flow->item_count == 0 && flow->prev_mb > 0) {
        flow->cursor_y += flow->prev_mb;
        flow->prev_mb = 0;
    }
    if (flow->item_count >= KB_MAX_LINE_ITEMS) flow_flush_line(flow, false);

    if (flow->item_count > 0 && !flow->no_wrap) {
        int used = flow_line_used(flow);
        if (used + item->w > flow->content_w) {
            flow_flush_line(flow, false);
            if (flow->prev_mb > 0) { flow->cursor_y += flow->prev_mb; flow->prev_mb = 0; }
            if (item->kind == KB_IT_SPACE) return;
        }
    }
    if (item->kind == KB_IT_TEXT && flow->item_count == 0 &&
        item->w > flow->content_w && item->len > 1) {
        flow_add_long_text(flow, item);
        return;
    }
    if (flow->item_count < KB_MAX_LINE_ITEMS) flow->items[flow->item_count++] = *item;
}

static void kb_emit_word(kb_flow_t *flow, const char *w, int wl,
                         const kb_style_t *st, int16_t link_id) {
    uint8_t flags = kb_style_flags(st);
    int lh = 1;
    kb_line_metrics(st, &lh);
    while (wl > 0) {
        int chunk = wl;
        if (chunk > 60) {
            chunk = 60;
            while (chunk > 0 && ((unsigned char)w[chunk] & 0xC0) == 0x80) chunk--;
            if (chunk <= 0) chunk = 60;
        }
        kb_item_t it;
        k_memset(&it, 0, sizeof(it));
        it.kind = KB_IT_TEXT;
        it.flags = flags;
        it.link_id = link_id;
        it.color = st->color;
        it.fs = st->font_size;
        it.h = lh;
        for (int i = 0; i < chunk; i++) {
            char c = w[i];
            if (st->text_transform == 1 && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            else if (st->text_transform == 2 && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            else if (st->text_transform == 3 && i == 0 && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            it.text[i] = c;
        }
        it.text[chunk] = '\0';
        it.len = (uint8_t)chunk;
        it.w = kb_measure_n(it.text, chunk, it.fs);
        flow_add_item(flow, &it);
        w += chunk;
        wl -= chunk;
    }
}

static void kb_emit_space(kb_flow_t *flow, const kb_style_t *st, int16_t link_id) {
    kb_item_t it;
    k_memset(&it, 0, sizeof(it));
    it.kind = KB_IT_SPACE;
    it.flags = kb_style_flags(st);
    it.link_id = link_id;
    it.color = st->color;
    it.fs = st->font_size;
    kb_line_metrics(st, &it.h);
    it.w = kb_measure_n(" ", 1, it.fs);
    flow_add_item(flow, &it);
}

static bool kb_is_ws_c(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

static void kb_tokenize_text(kb_flow_t *flow, const char *text, int len,
                             const kb_style_t *st, int16_t link_id) {
    if (!text || len <= 0) return;
    int ws_mode = st->white_space;
    bool preserve = (ws_mode == 1 || ws_mode == 2);
    bool pre_line = (ws_mode == 4);

    if (preserve) {
        int i = 0;
        while (i < len) {
            int seg0 = i;
            while (i < len && text[i] != '\n') i++;
            int seglen = i - seg0;
            int p = seg0;
            while (p < seg0 + seglen) {
                if (text[p] == ' ' || text[p] == '\t') {
                    int r0 = p;
                    while (p < seg0 + seglen && (text[p] == ' ' || text[p] == '\t')) p++;
                    char spbuf[64];
                    int rl = p - r0;
                    while (rl > 0) {
                        int n = rl > 60 ? 60 : rl;
                        for (int k = 0; k < n; k++) spbuf[k] = ' ';
                        spbuf[n] = '\0';
                        kb_item_t it;
                        k_memset(&it, 0, sizeof(it));
                        it.kind = KB_IT_TEXT;
                        it.flags = kb_style_flags(st);
                        it.link_id = link_id;
                        it.color = st->color;
                        it.fs = st->font_size;
                        kb_line_metrics(st, &it.h);
                        k_memcpy(it.text, spbuf, (size_t)n);
                        it.text[n] = '\0';
                        it.len = (uint8_t)n;
                        it.w = kb_measure_n(it.text, n, it.fs);
                        flow_add_item(flow, &it);
                        rl -= n;
                    }
                } else {
                    int r0 = p;
                    while (p < seg0 + seglen && text[p] != ' ' && text[p] != '\t') p++;
                    kb_emit_word(flow, text + r0, p - r0, st, link_id);
                }
            }
            if (i < len && text[i] == '\n') {
                i++;
                if (ws_mode == 1) {
                    /* pre: sabit satir sonu */
                    flow_flush_line(flow, true);
                } else {
                    flow_flush_line(flow, true);
                }
            }
        }
        return;
    }

    char word[64];
    int wl = 0;
    bool space_pending = false;
    for (int i = 0; i < len; i++) {
        char c = text[i];
        if (kb_is_ws_c(c)) {
            if (wl > 0) { kb_emit_word(flow, word, wl, st, link_id); wl = 0; }
            if (pre_line && (c == '\n' || c == '\r')) {
                if (c == '\r' && i + 1 < len && text[i + 1] == '\n') i++;
                space_pending = false;
                kb_item_t br;
                k_memset(&br, 0, sizeof(br));
                br.kind = KB_IT_BR;
                flow_add_item(flow, &br);
            } else {
                space_pending = true;
            }
        } else {
            if (space_pending) {
                kb_emit_space(flow, st, link_id);
                space_pending = false;
            }
            if (wl >= 60) {
                kb_emit_word(flow, word, wl, st, link_id);
                wl = 0;
            }
            word[wl++] = c;
        }
    }
    if (wl > 0) kb_emit_word(flow, word, wl, st, link_id);
}
/* =====================================================================
 * RESIM / FORM BILESENI OLCEKLERI
 * ===================================================================== */

static bool kb_is_widget_node(const kb_node_t *n) {
    return n && n->type == 1 &&
           (n->tag == KB_TAG_INPUT || n->tag == KB_TAG_SELECT || n->tag == KB_TAG_TEXTAREA);
}

static bool kb_img_box_size(int node_id, int cb_w, int *ow, int *oh) {
    kb_node_t *n = &g_doc->nodes[node_id];
    if (n->image_id < 0 || n->image_id >= g_doc->image_count) return false;
    kb_image_t *img = &g_doc->images[n->image_id];
    if (!img->loaded || !img->pixels || img->width <= 0 || img->height <= 0) return false;
    kb_style_t *st = &n->style;
    int nw = img->width, nh = img->height;
    int w = 0, h = 0;
    if (st->width_mode == 1) w = st->width_px;
    else if (st->width_mode == 2) w = cb_w * st->width_pct / 100;
    if (st->height_mode == 1) h = st->height_px;
    if (w <= 0 && h <= 0) { w = nw; h = nh; }
    else if (w > 0 && h <= 0) h = (int)((long long)nh * w / nw);
    else if (h > 0 && w <= 0) w = (int)((long long)nw * h / nh);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    int maxw = 0;
    if (st->max_width_mode == 1) maxw = st->max_width_px;
    else if (st->max_width_mode == 2) maxw = cb_w * st->max_width_pct / 100;
    if (maxw > 0 && w > maxw) { h = (int)((long long)h * maxw / w); w = maxw; if (h < 1) h = 1; }
    if (st->width_mode == 0 && cb_w > 0 && w > cb_w) {
        h = (int)((long long)h * cb_w / w);
        w = cb_w;
        if (h < 1) h = 1;
    }
    *ow = w;
    *oh = h;
    return true;
}

static int kb_find_option(int id) {
    kb_node_t *n = &g_doc->nodes[id];
    for (int c = n->first_child; c >= 0; c = g_doc->nodes[c].next_sibling) {
        kb_node_t *cn = &g_doc->nodes[c];
        if (cn->type != 1) continue;
        if (cn->tag == KB_TAG_OPTION) return c;
        if (cn->tag == KB_TAG_OPTGROUP) {
            int r = kb_find_option(c);
            if (r >= 0) return r;
        }
    }
    return -1;
}

static void kb_collect_text_rec(int id, char *out, int cap, int *len) {
    kb_node_t *n = &g_doc->nodes[id];
    for (int c = n->first_child; c >= 0 && *len < cap; c = g_doc->nodes[c].next_sibling) {
        kb_node_t *cn = &g_doc->nodes[c];
        if (cn->type == 2) {
            for (int i = 0; i < cn->text_len && *len < cap; i++) {
                char ch = cn->text[i];
                if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
                out[(*len)++] = ch;
            }
        } else if (cn->type == 1) {
            kb_collect_text_rec(c, out, cap, len);
        }
    }
}

static void kb_options_max_w(int id, float fs, int *best) {
    kb_node_t *n = &g_doc->nodes[id];
    for (int c = n->first_child; c >= 0; c = g_doc->nodes[c].next_sibling) {
        kb_node_t *cn = &g_doc->nodes[c];
        if (cn->type != 1) continue;
        if (cn->tag == KB_TAG_OPTION) {
            char t[64]; int tl = 0;
            kb_collect_text_rec(c, t, 63, &tl);
            t[tl] = '\0';
            int w = kb_measure_n(t, tl, fs);
            if (w > *best) *best = w;
        } else if (cn->tag == KB_TAG_OPTGROUP) {
            kb_options_max_w(c, fs, best);
        }
    }
}

static void kb_widget_size(int id, int cb_w, int *out_w, int *out_h) {
    kb_node_t *n = &g_doc->nodes[id];
    kb_style_t *st = &n->style;
    int pad[4], bw[4];
    for (int i = 0; i < 4; i++) {
        pad[i] = kb_pad_px(st, i, cb_w);
        bw[i] = st->border_w[i] > 0 ? st->border_w[i] : 0;
    }
    int padb = bw[3] + pad[3] + bw[1] + pad[1];
    int padtb = bw[0] + pad[0] + bw[2] + pad[2];
    float fs = st->font_size;
    int fs_i = kb_f2i(fs);
    int lh = kb_f2i(fs * 1.2f);
    if (lh < fs_i) lh = fs_i;
    if (lh < 1) lh = 1;
    int inner_w = 160, inner_h = lh;
    if (n->tag == KB_TAG_INPUT) {
        inner_w = 160;
    } else if (n->tag == KB_TAG_SELECT) {
        int best = 0;
        kb_options_max_w(id, fs, &best);
        inner_w = best + 24;
        if (inner_w < 48) inner_w = 48;
    } else if (n->tag == KB_TAG_TEXTAREA) {
        inner_w = 220;
        inner_h = lh * 2 + 4;
    }
    int total_w;
    if (st->width_mode == 1) {
        total_w = st->border_box ? st->width_px : st->width_px + padb;
        if (total_w < padb) total_w = padb;
        inner_w = total_w - padb;
    } else if (st->width_mode == 2) {
        int spec = cb_w * st->width_pct / 100;
        total_w = st->border_box ? spec : spec + padb;
        if (total_w < padb) total_w = padb;
        inner_w = total_w - padb;
    } else {
        total_w = inner_w + padb;
        if (cb_w > 0 && total_w > cb_w && cb_w > padb) { total_w = cb_w; inner_w = total_w - padb; }
    }
    int maxw = 0;
    if (st->max_width_mode == 1) maxw = st->max_width_px;
    else if (st->max_width_mode == 2) maxw = cb_w * st->max_width_pct / 100;
    if (maxw > 0 && total_w > maxw) { total_w = maxw; inner_w = total_w - padb; if (inner_w < 0) inner_w = 0; }
    int total_h;
    if (n->tag == KB_TAG_TEXTAREA && st->height_mode == 1) {
        int ih = st->border_box ? st->height_px - padtb : st->height_px;
        if (ih < lh) ih = lh;
        total_h = ih + padtb;
    } else {
        total_h = inner_h + padtb;
    }
    if (total_h < 1) total_h = 1;
    *out_w = total_w;
    *out_h = total_h;
}

void kb_layout_widget_emit(int node_id, int x, int y, int w, int h, int link_id) {
    if (g_dry_run) return;
    kb_node_t *n = &g_doc->nodes[node_id];
    kb_style_t *st = &n->style;
    int pad[4], bw[4];
    for (int i = 0; i < 4; i++) {
        pad[i] = kb_pad_px(st, i, w > 0 ? w : 160);
        bw[i] = st->border_w[i] > 0 ? st->border_w[i] : 0;
    }
    if (st->has_bg) kb_emit_fill_rect(x, y, w, h, st->bg_color, st->radius);
    int maxb = 0;
    for (int i = 0; i < 4; i++) if (bw[i] > maxb) maxb = bw[i];
    if (maxb > 0) kb_emit_border_rect(x, y, w, h, st->border_color, maxb, st->radius);

    char txt[128];
    int tl = 0;
    bool placeholder = false;
    if (n->tag == KB_TAG_SELECT) {
        int oi = kb_find_option(node_id);
        if (oi >= 0) kb_collect_text_rec(oi, txt, 120, &tl);
    } else if (n->tag == KB_TAG_INPUT) {
        const char *v = n->value_attr;
        if (!v || !*v) { v = n->placeholder_attr; placeholder = true; }
        if (v) while (v[tl] && tl < 120) { txt[tl] = v[tl]; tl++; }
    } else {
        const char *v = n->value_attr;
        if (!v || !*v) { v = n->placeholder_attr; placeholder = true; }
        if (v) while (v[tl] && tl < 120) { txt[tl] = v[tl]; tl++; }
    }
    txt[tl] = '\0';
    if (tl > 0) {
        float fs = st->font_size;
        int fs_i = kb_f2i(fs);
        int ty = y + (h - fs_i) / 2;
        if (ty < y + 1) ty = y + 1;
        int tx = x + bw[3] + pad[3] + 2;
        int tw = kb_measure_n(txt, tl, fs);
        uint32_t color = placeholder ? 0x8A9099 : st->color;
        kb_emit_text_op(tx, ty, tw, fs_i, txt, tl, color, fs, 0, link_id);
    }
}

/* =====================================================================
 * TERCİH EDİLEN GENISLIK OLCUMU (shrink-to-fit / tablo sutunlari)
 * ===================================================================== */

static int kb_padb_px(const kb_style_t *st, int base) {
    int v = 0;
    for (int i = 0; i < 4; i++) if (i == 1 || i == 3) v += kb_pad_px(st, i, base);
    v += st->border_w[1] > 0 ? st->border_w[1] : 0;
    v += st->border_w[3] > 0 ? st->border_w[3] : 0;
    return v;
}

static int measure_outer_width(int id);

static int measure_content_max(int id) {
    kb_node_t *n = &g_doc->nodes[id];
    if (n->type == 2) {
        if (!n->text || n->text_len <= 0) return 0;
        return kb_measure_n(n->text, n->text_len, n->style.font_size);
    }
    kb_style_t *st = &n->style;
    if (st->display == KB_DISP_NONE) return 0;
    int padb = kb_padb_px(st, 500);
    if (st->width_mode == 1) {
        int cw = st->width_px;
        if (st->border_box) cw -= padb;
        if (cw < 0) cw = 0;
        return cw;
    }
    if (st->max_width_mode == 1 && st->max_width_px > 0) {
        /* asagida uygulanir */
    }
    if (n->tag == KB_TAG_IMG) {
        int w = 0, h = 0;
        if (kb_img_box_size(id, 500, &w, &h)) return w;
        return 80;
    }
    if (kb_is_widget_node(n)) {
        int w = 0, h = 0;
        kb_widget_size(id, 500, &w, &h);
        return w > padb ? w - padb : 0;
    }
    if (n->tag == KB_TAG_TABLE || st->display == KB_DISP_TABLE) {
        int cols = 1;
        for (int c = n->first_child; c >= 0; c = g_doc->nodes[c].next_sibling)
            if (g_doc->nodes[c].tag == KB_TAG_TR) cols++;
        return cols * 60;
    }
    int cur = 0, best = 0;
    int spw = kb_measure_n(" ", 1, st->font_size);
    for (int c = n->first_child; c >= 0; c = g_doc->nodes[c].next_sibling) {
        kb_node_t *cn = &g_doc->nodes[c];
        if (cn->type == 2) {
            if (cn->style.display == KB_DISP_NONE) continue;
            if (!cn->text || cn->text_len <= 0) continue;
            /* bosluk yogunlastirmasi: tek bosluga indirgenmis kaba genislik */
            int w = kb_measure_n(cn->text, cn->text_len, cn->style.font_size);
            if (cur > 0) cur += spw;
            cur += w;
            continue;
        }
        if (cn->style.display == KB_DISP_NONE) continue;
        uint8_t d = cn->style.display;
        int ml = kb_mar_px(&cn->style, 3, 500), mr = kb_mar_px(&cn->style, 1, 500);
        int cw = measure_outer_width(c) + ml + mr;
        if (d == KB_DISP_BLOCK || d == KB_DISP_LIST_ITEM || d == KB_DISP_TABLE ||
            d == KB_DISP_TABLE_ROW || d == KB_DISP_TABLE_CELL) {
            if (cur > best) best = cur;
            cur = 0;
            if (cw > best) best = cw;
        } else {
            if (cur > 0) cur += spw;
            if (cw < 0) cw = 0;
            cur += cw;
        }
    }
    if (cur > best) best = cur;
    if (st->max_width_mode == 1 && st->max_width_px > 0) {
        int lim = st->max_width_px;
        if (st->border_box) lim -= padb;
        if (lim < 0) lim = 0;
        if (best > lim) best = lim;
    }
    return best;
}

static int measure_outer_width(int id) {
    kb_node_t *n = &g_doc->nodes[id];
    if (n->type == 2) return kb_measure_n(n->text, n->text_len, n->style.font_size);
    if (n->style.display == KB_DISP_NONE) return 0;
    int padb = kb_padb_px(&n->style, 500);
    int cw = measure_content_max(id);
    if (n->tag == KB_TAG_IMG || kb_is_widget_node(n)) {
        int w = 0, h = 0;
        if (n->tag == KB_TAG_IMG) { if (kb_img_box_size(id, 500, &w, &h)) return w; return cw; }
        kb_widget_size(id, 500, &w, &h);
        return w;
    }
    return cw + padb;
}

/* =====================================================================
 * TABLO YERLESIMI
 * ===================================================================== */

#define KB_TABLE_DEPTH      4
#define KB_TC_MAX_CELLS     512
#define KB_TC_MAX_ROWS      128

typedef struct {
    int16_t node;
    uint8_t col;
    uint8_t colspan;
} kb_tcell_t;

typedef struct {
    int16_t first;
    int16_t count;
} kb_trow_t;

typedef struct {
    kb_tcell_t cells[KB_TC_MAX_CELLS];
    kb_trow_t  rows[KB_TC_MAX_ROWS];
    int cell_count, row_count, col_count;
    int caption;
} kb_table_ctx_t;

static kb_table_ctx_t g_tctx[KB_TABLE_DEPTH];

static bool kb_is_cell_node(const kb_node_t *n) {
    return n->type == 1 && (n->tag == KB_TAG_TD || n->tag == KB_TAG_TH ||
                            n->style.display == KB_DISP_TABLE_CELL);
}

static void table_collect_cells(kb_table_ctx_t *tc, int tr_id, int *col_cursor) {
    kb_node_t *tr = &g_doc->nodes[tr_id];
    for (int c = tr->first_child; c >= 0; c = g_doc->nodes[c].next_sibling) {
        kb_node_t *cn = &g_doc->nodes[c];
        if (cn->type != 1 || cn->style.display == KB_DISP_NONE) continue;
        if (!kb_is_cell_node(cn)) continue;
        if (tc->cell_count >= KB_TC_MAX_CELLS) break;
        int cs = cn->colspan ? (int)cn->colspan : 1;
        if (cs < 1) cs = 1;
        if (cs > KB_MAX_TABLE_COLS) cs = KB_MAX_TABLE_COLS;
        kb_tcell_t *cell = &tc->cells[tc->cell_count++];
        cell->node = (int16_t)c;
        cell->col = (uint8_t)(*col_cursor > 255 ? 255 : *col_cursor);
        cell->colspan = (uint8_t)cs;
        *col_cursor += cs;
        if (*col_cursor > tc->col_count) tc->col_count = *col_cursor;
    }
}

static void table_collect(kb_table_ctx_t *tc, int id) {
    kb_node_t *n = &g_doc->nodes[id];
    for (int c = n->first_child; c >= 0; c = g_doc->nodes[c].next_sibling) {
        kb_node_t *cn = &g_doc->nodes[c];
        if (cn->type != 1 || cn->style.display == KB_DISP_NONE) continue;
        if (cn->tag == KB_TAG_TR || cn->style.display == KB_DISP_TABLE_ROW) {
            if (tc->row_count >= KB_TC_MAX_ROWS) break;
            int col = 0;
            int first = tc->cell_count;
            table_collect_cells(tc, c, &col);
            int cnt = tc->cell_count - first;
            if (cnt > 0) {
                kb_trow_t *row = &tc->rows[tc->row_count++];
                row->first = (int16_t)first;
                row->count = (int16_t)cnt;
            }
        } else if (kb_is_cell_node(cn)) {
            if (tc->row_count >= KB_TC_MAX_ROWS) break;
            int col = 0;
            int first = tc->cell_count;
            if (tc->cell_count < KB_TC_MAX_CELLS) {
                int cs = cn->colspan ? (int)cn->colspan : 1;
                if (cs < 1) cs = 1;
                if (cs > KB_MAX_TABLE_COLS) cs = KB_MAX_TABLE_COLS;
                kb_tcell_t *cell = &tc->cells[tc->cell_count++];
                cell->node = (int16_t)c;
                cell->col = 0;
                cell->colspan = (uint8_t)cs;
                col = cs;
                if (col > tc->col_count) tc->col_count = col;
            }
            int cnt = tc->cell_count - first;
            if (cnt > 0) {
                kb_trow_t *row = &tc->rows[tc->row_count++];
                row->first = (int16_t)first;
                row->count = (int16_t)cnt;
            }
            (void)col;
        } else if (cn->tag == KB_TAG_CAPTION) {
            if (tc->caption < 0) tc->caption = c;
        } else if (cn->tag == KB_TAG_THEAD || cn->tag == KB_TAG_TBODY || cn->tag == KB_TAG_TFOOT) {
            table_collect(tc, c);
        }
    }
}

static void table_compute_col_widths(kb_table_ctx_t *tc, int cols,
                                     int col_w[KB_MAX_TABLE_COLS], int *out_sum) {
    for (int i = 0; i < cols; i++) col_w[i] = 0;
    for (int i = 0; i < tc->cell_count; i++) {
        kb_tcell_t *cell = &tc->cells[i];
        int col = cell->col;
        if (col >= cols) continue;
        kb_node_t *cn = &g_doc->nodes[cell->node];
        int pref = measure_content_max(cell->node) + kb_padb_px(&cn->style, 600);
        int cs = cell->colspan ? cell->colspan : 1;
        if (col + cs > cols) cs = cols - col;
        if (cs <= 1) {
            if (pref > col_w[col]) col_w[col] = pref;
        } else {
            int have = 0;
            for (int j = 0; j < cs; j++) have += col_w[col + j];
            if (have < pref) {
                int add = (pref - have) / cs;
                int rem = (pref - have) - add * cs;
                for (int j = 0; j < cs; j++) {
                    col_w[col + j] += add + (j < rem ? 1 : 0);
                }
            }
        }
    }
    int sum = 0;
    for (int i = 0; i < cols; i++) {
        if (col_w[i] < 12) col_w[i] = 12;
        sum += col_w[i];
    }
    *out_sum = sum;
}

static int table_pref_width(int id) {
    if (g_cur_depth >= KB_TABLE_DEPTH) return 300;
    kb_table_ctx_t *tc = &g_tctx[g_cur_depth];
    k_memset(tc, 0, sizeof(*tc));
    tc->caption = -1;
    table_collect(tc, id);
    int cols = tc->col_count;
    if (cols <= 0) return 0;
    if (cols > KB_MAX_TABLE_COLS) cols = KB_MAX_TABLE_COLS;
    int col_w[KB_MAX_TABLE_COLS];
    int sum = 0;
    table_compute_col_widths(tc, cols, col_w, &sum);
    return sum;
}

static int lay_table(int id, int cx, int cy, int cw) {
    if (g_cur_depth >= KB_TABLE_DEPTH) return 0;
    int slot = g_cur_depth++;
    kb_table_ctx_t *tc = &g_tctx[slot];
    k_memset(tc, 0, sizeof(*tc));
    tc->caption = -1;
    table_collect(tc, id);
    int y = cy;
    if (tc->caption >= 0) {
        y += lay_element(tc->caption, cx, y, cw, cw, NULL, 0);
    }
    int cols = tc->col_count;
    if (cols > KB_MAX_TABLE_COLS) cols = KB_MAX_TABLE_COLS;
    if (cols <= 0 || tc->row_count <= 0) { g_cur_depth--; return y - cy; }
    int col_w[KB_MAX_TABLE_COLS];
    int sum = 0;
    table_compute_col_widths(tc, cols, col_w, &sum);
    if (cw < 1) cw = 1;
    if (sum < cw) {
        int extra = cw - sum;
        int rem = extra;
        if (sum > 0) {
            for (int i = 0; i < cols; i++) {
                int add = (int)((long long)extra * col_w[i] / sum);
                col_w[i] += add;
                rem -= add;
            }
        } else {
            rem = 0;
        }
        if (rem > 0) col_w[cols - 1] += rem;
    } else if (sum > cw) {
        for (int i = 0; i < cols; i++) {
            int nw = (int)((long long)col_w[i] * cw / sum);
            if (nw < 12) nw = 12;
            col_w[i] = nw;
        }
    }
    for (int r = 0; r < tc->row_count; r++) {
        kb_trow_t *row = &tc->rows[r];
        int row_h = 0;
        for (int k = 0; k < row->count; k++) {
            kb_tcell_t *cell = &tc->cells[row->first + k];
            int col = cell->col;
            if (col >= cols) continue;
            int cs = cell->colspan ? cell->colspan : 1;
            if (col + cs > cols) cs = cols - col;
            int x = cx;
            for (int j = 0; j < col; j++) x += col_w[j];
            int cwid = 0;
            for (int j = 0; j < cs; j++) cwid += col_w[col + j];
            kb_node_t *cn = &g_doc->nodes[cell->node];
            int padb = kb_padb_px(&cn->style, cwid);
            int inner = cwid - padb;
            if (inner < 0) inner = 0;
            int ch = lay_element(cell->node, x, y, inner, cw, NULL, 0);
            if (ch > row_h) row_h = ch;
        }
        if (row_h < 1) row_h = 1;
        y += row_h;
    }
    g_cur_depth--;
    return y - cy;
}

/* =====================================================================
 * SATIR ICI OGE URETICILERI
 * ===================================================================== */

static void flow_inline_image(kb_flow_t *flow, int id, const kb_style_t *st, int16_t link_id) {
    kb_node_t *n = &g_doc->nodes[id];
    int w = 0, h = 0;
    if (kb_img_box_size(id, flow->content_w, &w, &h)) {
        kb_item_t it;
        k_memset(&it, 0, sizeof(it));
        it.kind = KB_IT_IMAGE;
        it.link_id = link_id;
        it.image_id = n->image_id;
        it.node_id = id;
        it.w = w;
        it.h = h;
        it.inner_w = w;
        it.box_h = h;
        flow_add_item(flow, &it);
        return;
    }
    const char *alt = (n->alt && n->alt[0]) ? n->alt : "[resim]";
    int al = (int)k_strlen(alt);
    if (al > 60) al = 60;
    char tmp[64];
    k_memcpy(tmp, alt, (size_t)al);
    tmp[al] = '\0';
    kb_tokenize_text(flow, tmp, al, st, link_id);
}

static void flow_inline_widget(kb_flow_t *flow, int id, int16_t link_id) {
    int ww = 0, wh = 0;
    kb_widget_size(id, flow->content_w, &ww, &wh);
    kb_item_t it;
    k_memset(&it, 0, sizeof(it));
    it.kind = KB_IT_WIDGET;
    it.link_id = link_id;
    it.node_id = id;
    it.w = ww;
    it.h = wh;
    it.inner_w = ww;
    it.box_h = wh;
    flow_add_item(flow, &it);
}

static void flow_inline_block(kb_flow_t *flow, int id, int16_t link_id) {
    kb_node_t *n = &g_doc->nodes[id];
    kb_style_t *st = &n->style;
    int base = flow->content_w;
    int padb = kb_padb_px(st, base);
    int inner_w = 0, total_w = 0;
    if (st->width_mode == 1) {
        total_w = st->border_box ? st->width_px : st->width_px + padb;
        if (total_w < padb) total_w = padb;
        inner_w = total_w - padb;
    } else if (st->width_mode == 2) {
        int spec = base * st->width_pct / 100;
        total_w = st->border_box ? spec : spec + padb;
        if (total_w < padb) total_w = padb;
        inner_w = total_w - padb;
    } else {
        inner_w = measure_content_max(id);
        total_w = inner_w + padb;
        if (base > 0 && total_w > base) {
            total_w = base;
            inner_w = total_w - padb;
            if (inner_w < 0) inner_w = 0;
        }
    }
    if (st->max_width_mode == 1 && st->max_width_px > 0 && total_w > st->max_width_px) {
        total_w = st->max_width_px;
        inner_w = total_w - padb;
        if (inner_w < 0) inner_w = 0;
    }
    int ml = kb_mar_px(st, 3, base), mr = kb_mar_px(st, 1, base);
    int mt = kb_mar_px(st, 0, base), mb = kb_mar_px(st, 2, base);
    bool saved = g_dry_run;
    g_dry_run = true;
    int bh = lay_element(id, 0, 0, inner_w, base, NULL, link_id);
    g_dry_run = saved;
    kb_item_t it;
    k_memset(&it, 0, sizeof(it));
    it.kind = KB_IT_BOXEL;
    it.node_id = id;
    it.link_id = link_id;
    it.w = total_w + ml + mr;
    it.h = bh + mt + mb;
    it.xoff = ml;
    it.yoff = mt;
    it.inner_w = inner_w;
    it.box_h = bh;
    if (it.w < 0) it.w = 0;
    if (it.h <= 0) it.h = 1;
    flow_add_item(flow, &it);
}
/* =====================================================================
 * AKIS: BLOK YERLESTIRME + SATIR ICI GEZINME
 * ===================================================================== */

static void flow_lay_block(kb_flow_t *flow, int id, int16_t link_id) {
    flow_flush_line(flow, false);
    kb_node_t *n = &g_doc->nodes[id];
    kb_style_t *st = &n->style;
    if (st->display == KB_DISP_NONE || st->visibility_hidden) return;
    int base = flow->content_w;
    int ml = kb_mar_px(st, 3, base), mr = kb_mar_px(st, 1, base);
    int mt = kb_mar_px(st, 0, base), mb = kb_mar_px(st, 2, base);
    int padb = kb_padb_px(st, base);

    char marker[16];
    const char *mkp = NULL;
    if (st->display == KB_DISP_LIST_ITEM && st->list_style != 0) {
        int parent = n->parent;
        uint16_t ptag = (parent >= 0) ? g_doc->nodes[parent].tag : 0;
        if (ptag == KB_TAG_OL) {
            flow->ol_counter++;
            int num = flow->ol_counter;
            int mi = 0;
            if (num >= 100) marker[mi++] = (char)('0' + (num / 100) % 10);
            if (num >= 10) marker[mi++] = (char)('0' + (num / 10) % 10);
            marker[mi++] = (char)('0' + num % 10);
            marker[mi++] = '.';
            marker[mi] = '\0';
            mkp = marker;
        } else {
            mkp = (st->list_style == 2) ? "1." : "\xE2\x80\xA2";
        }
    }

    int gap = flow->prev_mb > mt ? flow->prev_mb : mt;
    int border_y = flow->cursor_y + gap;

    if (n->tag == KB_TAG_IMG) {
        int w = 0, h = 0;
        if (!kb_img_box_size(id, base, &w, &h)) {
            const char *alt = (n->alt && n->alt[0]) ? n->alt : "[resim]";
            int al = (int)k_strlen(alt);
            if (al > 100) al = 100;
            int lh = 1;
            kb_line_metrics(st, &lh);
            int tw = kb_measure_n(alt, al, st->font_size);
            int tx = flow->content_x + ml;
            kb_emit_text_op(tx, border_y, tw, lh, alt, al, st->color, st->font_size,
                            kb_style_flags(st), link_id);
            flow->cursor_y = border_y + lh;
            flow->prev_mb = mb;
            return;
        }
        int bx;
        if (st->margin_auto_l && st->margin_auto_r) bx = flow->content_x + (base - w) / 2;
        else if (st->margin_auto_l) bx = flow->content_x + base - w - mr;
        else bx = flow->content_x + ml;
        if (bx < flow->content_x) bx = flow->content_x;
        if (!g_dry_run) {
            kb_op_t *op = kb_op_new(KB_OP_IMAGE);
            if (op) {
                op->x = bx; op->y = border_y; op->w = w; op->h = h;
                op->image_id = n->image_id;
                op->link_id = link_id;
            }
        }
        flow->cursor_y = border_y + h;
        flow->prev_mb = mb;
        return;
    }

    if (kb_is_widget_node(n)) {
        int ww = 0, wh = 0;
        kb_widget_size(id, base, &ww, &wh);
        int bx;
        if (st->margin_auto_l && st->margin_auto_r) bx = flow->content_x + (base - ww) / 2;
        else if (st->margin_auto_l) bx = flow->content_x + base - ww - mr;
        else bx = flow->content_x + ml;
        if (bx < flow->content_x) bx = flow->content_x;
        kb_layout_widget_emit(id, bx, border_y, ww, wh, link_id);
        flow->cursor_y = border_y + wh;
        flow->prev_mb = mb;
        return;
    }

    bool is_tbl = (n->tag == KB_TAG_TABLE || st->display == KB_DISP_TABLE);
    int content_w = 0, total_w = 0;
    if (st->width_mode == 1) {
        content_w = st->border_box ? st->width_px - padb : st->width_px;
        if (content_w < 0) content_w = 0;
        total_w = content_w + padb;
    } else if (st->width_mode == 2) {
        int spec = base * st->width_pct / 100;
        content_w = st->border_box ? spec - padb : spec;
        if (content_w < 0) content_w = 0;
        total_w = content_w + padb;
    } else if (is_tbl) {
        int pref = table_pref_width(id);
        int avail = base - ml - mr - padb;
        if (avail < 0) avail = 0;
        content_w = pref < avail ? pref : avail;
        if (content_w < 0) content_w = 0;
        total_w = content_w + padb;
    } else {
        content_w = base - ml - mr - padb;
        if (content_w < 0) content_w = 0;
        total_w = content_w + padb;
    }
    int maxw = 0;
    if (st->max_width_mode == 1) maxw = st->max_width_px;
    else if (st->max_width_mode == 2) maxw = base * st->max_width_pct / 100;
    if (maxw > 0 && content_w + padb > maxw) {
        content_w = maxw - padb;
        if (content_w < 0) content_w = 0;
        total_w = content_w + padb;
    }
    int bx;
    if (st->width_mode == 1 || st->width_mode == 2) {
        if (st->margin_auto_l && st->margin_auto_r) bx = flow->content_x + (base - total_w) / 2;
        else if (st->margin_auto_l) bx = flow->content_x + base - total_w - mr;
        else bx = flow->content_x + ml;
    } else {
        bx = flow->content_x + ml;
    }
    int h = lay_element(id, bx, border_y, content_w, base, mkp, link_id);
    flow->cursor_y = border_y + h;
    flow->prev_mb = mb;
}

static void flow_walk_node(kb_flow_t *flow, int id, int16_t link_id) {
    kb_node_t *n = &g_doc->nodes[id];
    kb_style_t *st = &n->style;
    if (st->display == KB_DISP_NONE || st->visibility_hidden) return;
    if (n->type == 2) {
        kb_tokenize_text(flow, n->text, n->text_len, st, link_id);
        return;
    }
    if (n->type != 1) return;
    if (n->tag == KB_TAG_A && n->link_id > 0) link_id = n->link_id;
    if (n->tag == KB_TAG_BR) {
        kb_item_t br;
        k_memset(&br, 0, sizeof(br));
        br.kind = KB_IT_BR;
        flow_add_item(flow, &br);
        return;
    }
    uint8_t d = st->display;
    if (d == KB_DISP_BLOCK || d == KB_DISP_LIST_ITEM || d == KB_DISP_TABLE ||
        d == KB_DISP_TABLE_ROW || d == KB_DISP_TABLE_CELL) {
        flow_lay_block(flow, id, link_id);
        return;
    }
    if (n->tag == KB_TAG_IMG) { flow_inline_image(flow, id, st, link_id); return; }
    if (kb_is_widget_node(n)) { flow_inline_widget(flow, id, link_id); return; }
    if (d == KB_DISP_INLINE_BLOCK) { flow_inline_block(flow, id, link_id); return; }
    for (int c = n->first_child; c >= 0; c = g_doc->nodes[c].next_sibling)
        flow_walk_node(flow, c, link_id);
}

/* =====================================================================
 * KUTU YERLESIMI (arka plan + cerceve + icerik)
 * ===================================================================== */

static int lay_element(int id, int bx, int by, int content_w, int pct_base,
                       const char *marker, int16_t inh_link) {
    kb_node_t *n = &g_doc->nodes[id];
    kb_style_t *st = &n->style;
    int pad[4], bw[4];
    for (int i = 0; i < 4; i++) {
        pad[i] = kb_pad_px(st, i, pct_base);
        bw[i] = st->border_w[i] > 0 ? st->border_w[i] : 0;
    }
    int inl = bw[3] + pad[3], inr = bw[1] + pad[1];
    int intop = bw[0] + pad[0], inb = bw[2] + pad[2];
    int total_w = content_w + inl + inr;
    if (total_w < 0) total_w = 0;
    int cx = bx + inl;
    int cy = by + intop;

    kb_op_t *bg_op = NULL, *bd_op = NULL;
    if (st->has_bg) {
        bg_op = kb_op_new(KB_OP_RECT);
        if (bg_op) {
            bg_op->x = bx; bg_op->y = by; bg_op->w = total_w; bg_op->h = 0;
            bg_op->fill = st->bg_color;
            bg_op->flags = KB_OPF_HAS_FILL;
            bg_op->radius = (int16_t)st->radius;
        }
    }
    bool uniform = true;
    int maxb = 0;
    for (int i = 0; i < 4; i++) {
        if (bw[i] != bw[0]) uniform = false;
        if (bw[i] > maxb) maxb = bw[i];
    }
    bool border_early = (maxb > 0 && uniform);
    if (border_early) {
        bd_op = kb_op_new(KB_OP_RECT);
        if (bd_op) {
            bd_op->x = bx; bd_op->y = by; bd_op->w = total_w; bd_op->h = 0;
            bd_op->color = st->border_color;
            bd_op->flags = KB_OPF_BORDER;
            bd_op->border_w = (int16_t)maxb;
            bd_op->radius = (int16_t)st->radius;
        }
    }
    if (marker && marker[0]) {
        int ml = (int)k_strlen(marker);
        int mw = kb_measure_n(marker, ml, st->font_size);
        int mx = cx - mw - 8;
        if (mx < bx + 1) mx = bx + 1;
        int lh = 1;
        kb_line_metrics(st, &lh);
        int fs_i = kb_f2i(st->font_size);
        int ty = cy + kb_f2i((float)(lh - fs_i) * 0.35f);
        kb_emit_text_op(mx, ty, mw, lh, marker, ml, st->color, st->font_size, 0, 0);
    }

    int content_h = 0;
    bool is_tbl = (n->tag == KB_TAG_TABLE || st->display == KB_DISP_TABLE);
    if (is_tbl) {
        content_h = lay_table(id, cx, cy, content_w);
    } else {
        kb_flow_t flow;
        k_memset(&flow, 0, sizeof(flow));
        flow.content_x = cx;
        flow.content_y = cy;
        flow.content_w = content_w;
        flow.cursor_y = cy;
        kb_line_metrics(st, &flow.base_lh);
        flow.text_align = st->text_align;
        flow.no_wrap = (st->white_space == 3) ? 1 : 0;
        for (int c = n->first_child; c >= 0; c = g_doc->nodes[c].next_sibling)
            flow_walk_node(&flow, c, inh_link);
        flow_flush_line(&flow, false);
        content_h = (flow.cursor_y + flow.prev_mb) - cy;
        if (content_h < 0) content_h = 0;
    }
    if (st->min_height_px > content_h) content_h = st->min_height_px;
    if (st->height_mode == 1) {
        int target = st->height_px;
        if (st->border_box) target -= intop + inb;
        if (target > content_h) content_h = target;
    }
    int total_h = intop + content_h + inb;
    if (total_h < 0) total_h = 0;
    if (bg_op) { bg_op->h = total_h; bg_op->w = total_w; }
    if (bd_op) { bd_op->h = total_h; bd_op->w = total_w; }
    if (maxb > 0 && !border_early) {
        if (bw[0] > 0) kb_emit_fill_rect(bx, by, total_w, bw[0], st->border_color, 0);
        if (bw[2] > 0) kb_emit_fill_rect(bx, by + total_h - bw[2], total_w, bw[2], st->border_color, 0);
        int side_h = total_h - bw[0] - bw[2];
        if (side_h < 0) side_h = 0;
        if (bw[3] > 0 && side_h > 0) kb_emit_fill_rect(bx, by + bw[0], bw[3], side_h, st->border_color, 0);
        if (bw[1] > 0 && side_h > 0) kb_emit_fill_rect(bx + total_w - bw[1], by + bw[0], bw[1], side_h, st->border_color, 0);
    }
    return total_h;
}

/* =====================================================================
 * GENEL API: LINK TABLOSU, SAYFA YERLESIMI, ISABET TESTI
 * ===================================================================== */

static void kb_scan_images(kb_doc_t *doc) {
    for (int i = 0; i < doc->node_count; i++) {
        kb_node_t *n = &doc->nodes[i];
        if (n->type != 1 || n->tag != KB_TAG_IMG) continue;
        if (n->image_id >= 0 || !n->src || !n->src[0]) continue;
        if (doc->image_count >= KB_MAX_IMAGES) continue;
        kb_image_t *img = &doc->images[doc->image_count];
        k_memset(img, 0, sizeof(*img));
        kb_url_resolve(doc->base_url, n->src, img->url, sizeof(img->url));
        n->image_id = (int16_t)doc->image_count;
        doc->image_count++;
    }
}

static void kb_collect_links(kb_doc_t *doc) {
    for (int i = 0; i < doc->node_count; i++) doc->nodes[i].link_id = 0;
    doc->link_count = 0;
    for (int i = 0; i < doc->node_count; i++) {
        kb_node_t *n = &doc->nodes[i];
        if (n->type != 1 || n->tag != KB_TAG_A) continue;
        if (!n->href || !n->href[0]) continue;
        if (doc->link_count >= KB_MAX_LINKS) break;
        char resolved[KB_URL_MAX];
        kb_url_resolve(doc->base_url, n->href, resolved, sizeof(resolved));
        k_strlcpy(g_link_urls[doc->link_count], resolved, KB_URL_MAX);
        doc->links[doc->link_count] = g_link_urls[doc->link_count];
        doc->link_count++;
        n->link_id = (int16_t)doc->link_count;
    }
}

bool kb_layout_page(kb_doc_t *doc, int view_w, int view_h) {
    if (!doc || doc->root < 0 || doc->body < 0 || doc->html < 0) return false;
    if (view_w < 1) view_w = 1;
    g_doc = doc;
    g_result.ops = g_ops;
    g_result.op_count = 0;
    g_result.op_cap = KB_MAX_OPS;
    g_result.view_w = view_w;
    g_result.valid = false;
    g_text_used = 0;
    g_dry_run = false;
    g_cur_depth = 0;

    kb_scan_images(doc);
    kb_collect_links(doc);

    kb_node_t *hn = &doc->nodes[doc->html];
    kb_node_t *bn = &doc->nodes[doc->body];
    uint32_t bg = 0xFFFFFF;
    if (hn->style.has_bg) bg = hn->style.bg_color & 0xFFFFFF;
    if (bn->style.has_bg) bg = bn->style.bg_color & 0xFFFFFF;
    g_result.page_bg = bg;

    kb_style_t *bst = &bn->style;
    int bml = kb_mar_px(bst, 3, view_w), bmr = kb_mar_px(bst, 1, view_w);
    int bmt = kb_mar_px(bst, 0, view_w), bmb = kb_mar_px(bst, 2, view_w);
    int bpadb = kb_padb_px(bst, view_w);
    int bx = bml;
    int content_w = view_w - bml - bmr - bpadb;
    if (content_w < 0) content_w = 0;
    if (bst->width_mode == 1) {
        content_w = bst->border_box ? bst->width_px - bpadb : bst->width_px;
        if (content_w < 0) content_w = 0;
        if (bst->margin_auto_l && bst->margin_auto_r)
            bx = (view_w - (content_w + bpadb)) / 2;
        if (bx < 0) bx = 0;
    } else if (bst->width_mode == 2) {
        content_w = view_w * bst->width_pct / 100;
        if (bst->border_box) content_w -= bpadb;
        if (content_w < 0) content_w = 0;
    }
    if (bmt < 0) bmt = 0;
    if (bmb < 0) bmb = 0;
    int body_h = lay_element(doc->body, bx, bmt, content_w, view_w, NULL, 0);
    int page_h = bmt + body_h + bmb;
    if (page_h < view_h) page_h = view_h;
    g_result.page_height = page_h;
    g_result.valid = true;
    return true;
}

const kb_layout_result_t *kb_layout_result(void) {
    return &g_result;
}

const char *kb_layout_hit_link(int doc_x, int doc_y) {
    if (!g_result.valid) return NULL;
    for (int i = g_result.op_count - 1; i >= 0; i--) {
        kb_op_t *op = &g_ops[i];
        if (op->link_id <= 0 || op->kind == KB_OP_RECT) continue;
        if (doc_x >= op->x && doc_x < op->x + op->w &&
            doc_y >= op->y && doc_y < op->y + op->h) {
            if (op->link_id <= g_doc->link_count)
                return g_link_urls[op->link_id - 1];
            return NULL;
        }
    }
    return NULL;
}
/*__KB_LAYOUT_END__*/
