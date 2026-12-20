/* ==============================================================================
 * kcompat.c -- cekirdek API uyumluluk katmani (Ring3 .kapp)
 * ============================================================================== */
#include "kaya/kcompat.h"

#define KC_NODES 128
#define KC_PATH  192

typedef struct {
    ramfs_node_t pub;
    char path[KC_PATH];
} kc_node_t;

static kc_node_t g_nodes[KC_NODES];
static int g_win = -1;
static gui_draw_cb_t g_draw_cb = NULL;
static gui_key_cb_t g_key_cb = NULL;
static gui_close_cb_t g_close_cb = NULL;
static gui_mouse_cb_t g_mouse_cb = NULL;
static gui_wheel_cb_t g_wheel_cb = NULL;
static int g_mouse_repeat = 1;
static int g_content_w = 438;
static int g_content_h = 250;
static int g_quit = 0;
static char g_empty[1] = { 0 };

/* --- kstring ------------------------------------------------------------- */
size_t k_strlen(const char *s) {
    size_t n = 0;
    if (s == NULL) return 0;
    while (s[n] != '\0') n++;
    return n;
}

size_t k_strlcpy(char *dst, const char *src, size_t cap) {
    size_t i = 0;
    if (dst == NULL || cap == 0) return 0;
    if (src != NULL) {
        while (src[i] != '\0' && i + 1 < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
    return i;
}

size_t k_strlcat(char *dst, const char *src, size_t cap) {
    size_t d = k_strlen(dst);
    if (d >= cap) return d;
    return d + k_strlcpy(dst + d, src, cap - d);
}

bool k_streq(const char *a, const char *b) {
    if (a == NULL || b == NULL) return false;
    while (*a != '\0' && *b != '\0') {
        if (*a != *b) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

int k_strncmp(const char *a, const char *b, size_t n) {
    while (n > 0 && *a != '\0' && *b != '\0') {
        if (*a != *b) return (unsigned char)*a - (unsigned char)*b;
        a++;
        b++;
        n--;
    }
    if (n == 0) return 0;
    return (unsigned char)*a - (unsigned char)*b;
}

bool k_isspace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

void *k_memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void *k_memset(void *dst, int c, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    for (size_t i = 0; i < n; i++) d[i] = (unsigned char)c;
    return dst;
}

/* --- Cizim --------------------------------------------------------------- */
uint32_t graphics_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

void graphics_fill_rect(int x, int y, int w, int h, uint32_t color) {
    if (g_win >= 0) kaya_win_rect(g_win, x, y, w, h, color);
}

void graphics_draw_rounded_rect(int x, int y, int w, int h, int r, uint32_t color) {
    if (g_win >= 0) kaya_win_round(g_win, x, y, w, h, r, color);
}

void fill_rounded_rect_alpha(int x, int y, int w, int h, int r,
                             uint32_t color, uint8_t alpha) {
    if (g_win >= 0) kaya_win_round_alpha(g_win, x, y, w, h, r, color, (int)alpha);
}

int gui_draw_png(const char *asset_name, int dest_x, int dest_y) {
    if (g_win < 0 || asset_name == NULL) return -1;
    return kaya_win_png(g_win, dest_x, dest_y, asset_name);
}

int graphics_width(void) { return g_content_w; }
int graphics_height(void) { return g_content_h; }
void graphics_present(void) { }

int gui_window_content_size(int win_id, int *out_w, int *out_h) {
    if (win_id != g_win) return -1;
    int cw = g_content_w;
    int ch = g_content_h;
    if (kaya_win_get_size(g_win, &cw, &ch) == 0) {
        if (cw > 0) g_content_w = cw;
        if (ch > 0) g_content_h = ch;
    }
    if (out_w != NULL) *out_w = g_content_w;
    if (out_h != NULL) *out_h = g_content_h;
    return 0;
}

/* --- GUI ----------------------------------------------------------------- */
int opa_window_create(const char *title, int custom_w, int custom_h,
                      gui_draw_cb_t draw_cb) {
    int win = kaya_win_create(title, custom_w, custom_h);
    if (win < 0) return -1;
    g_win = win;
    g_draw_cb = draw_cb;
    g_key_cb = NULL;
    g_close_cb = NULL;
    g_mouse_cb = NULL;
    g_wheel_cb = NULL;
    g_content_w = ((custom_w > 0) ? custom_w : 400) - 2;
    g_content_h = ((custom_h > 0) ? custom_h : 280) - 30;
    g_quit = 0;
    return win;
}

void gui_set_key_callback(int win, gui_key_cb_t cb) {
    if (win == g_win) g_key_cb = cb;
}

void gui_set_close_callback(int win, gui_close_cb_t cb) {
    if (win == g_win) g_close_cb = cb;
}

void gui_set_mouse_callback(int win, gui_mouse_cb_t cb) {
    if (win == g_win) g_mouse_cb = cb;
}

void gui_set_wheel_callback(int win, gui_wheel_cb_t cb) {
    if (win == g_win) g_wheel_cb = cb;
}

void kcompat_set_mouse_repeat(int count) {
    g_mouse_repeat = (count > 1) ? count : 1;
}

int close_window(int win) {
    /* Pencereyi olay geri cagrigi icinde yikmak yerine dongunun bir
     * sonraki adiminda kapatmayi isaretle. */
    if (win == g_win) g_quit = 1;
    return 0;
}

void ui_draw_text(const char *text, int x, int y, uint32_t fg, uint32_t bg,
                  float font_size) {
    if (g_win < 0 || text == NULL) return;
    int size_x10 = (int)(font_size * 10.0f + 0.5f);
    kaya_win_text_ft(g_win, x, y, text, fg, bg, size_x10);
}

void gui_notify(const char *text) {
    if (text != NULL) kaya_notify(text);
}

void notepad_open(const char *path) {
    kaya_open_notepad(path != NULL ? path : "");
}

int kcompat_pump(void) {
    if (g_win < 0) return 0;

    kwin_event_t ev;
    while (kaya_win_poll(g_win, &ev) == 1) {
        if (ev.type == KWIN_EV_KEY && ev.pressed) {
            if (g_key_cb != NULL) g_key_cb(g_win, (char)ev.ch, (uint8_t)ev.scancode);
        } else if (ev.type == KWIN_EV_MOUSE) {
            if (g_mouse_cb != NULL) {
                /* kwin, x'i icerik alanina gore 1 px sola kaydirir; cekirdek
                 * gui.c ise callback'e win->x'e gore x verir. Aradaki farki
                 * kapatmak icin +1. */
                int mx = ev.x + 1;
                for (int i = 0; i < g_mouse_repeat; i++) {
                    g_mouse_cb(g_win, mx, ev.y, (uint8_t)ev.buttons);
                }
            }
        } else if (ev.type == KWIN_EV_CLOSE) {
            if (g_close_cb != NULL) g_close_cb(g_win);
            g_quit = 1;
        } else if (ev.type == KWIN_EV_WHEEL) {
            if (g_wheel_cb != NULL && ev.wheel != 0) {
                g_wheel_cb(g_win, ev.x + 1, ev.y, ev.wheel);
            }
        }
    }

    if (g_quit || !kaya_win_alive(g_win)) return 0;

    /* Pencere buyutuldugunde/kucultuldugunde icerik alani degisir; her
     * karede guncel boyutu al ki uygulama cizimini yeni alana yaysin. */
    {
        int cw = g_content_w;
        int ch = g_content_h;
        if (kaya_win_get_size(g_win, &cw, &ch) == 0) {
            if (cw > 0) g_content_w = cw;
            if (ch > 0) g_content_h = ch;
        }
    }

    if (g_draw_cb != NULL) {
        if (kaya_win_begin(g_win) == 0) {
            g_draw_cb(NULL, 0, 0, g_content_w, g_content_h);
            kaya_win_end(g_win);
        }
    }
    return 1;
}

void kcompat_shutdown(void) {
    if (g_win >= 0) {
        kaya_win_destroy(g_win);
        g_win = -1;
    }
}

/* --- Zaman --------------------------------------------------------------- */
uint32_t kclock_ms(void) {
    return kaya_uptime_ms();
}

void apic_delay_ms(uint32_t ms) {
    kaya_sleep_ms(ms);
}

/* --- Panic / guc --------------------------------------------------------- */
void kcompat_reboot(void) {
    kaya_logf("[KCOMPAT] reboot istegi");
    kaya_power(1, NULL);
    kaya_logf("[KCOMPAT] reboot reddedildi");
}

void kcompat_halt(const char *reason) {
    kaya_logf("[KCOMPAT] halt istegi");
    kaya_power(2, reason);
    kaya_logf("[KCOMPAT] halt reddedildi");
}

void kernel_panic(const char *reason) {
    kcompat_halt(reason);
}

void outb(uint16_t port, uint8_t value) {
    (void)port;
    (void)value;
}

/* --- RAMFS aynasi -------------------------------------------------------- */
static void kc_free_data(kc_node_t *n) {
    if (n->pub.data != NULL && n->pub.data != g_empty) {
        kaya_free(n->pub.data);
    }
    n->pub.data = NULL;
}

static void kc_reset(void) {
    for (int i = 0; i < KC_NODES; i++) {
        if (g_nodes[i].pub.used) kc_free_data(&g_nodes[i]);
    }
    k_memset(g_nodes, 0, sizeof(g_nodes));
    g_nodes[0].pub.used = true;
    g_nodes[0].pub.type = RAMFS_NODE_DIR;
    k_strlcpy(g_nodes[0].pub.name, "/", sizeof(g_nodes[0].pub.name));
    g_nodes[0].pub.parent = 0;
    g_nodes[0].pub.first_child = -1;
    g_nodes[0].pub.next_sibling = -1;
    g_nodes[0].pub.size = 0;
    g_nodes[0].pub.data = NULL;
    k_strlcpy(g_nodes[0].path, "/", sizeof(g_nodes[0].path));
}

static kc_node_t *kc_alloc(void) {
    for (int i = 0; i < KC_NODES; i++) {
        if (!g_nodes[i].pub.used) {
            k_memset(&g_nodes[i], 0, sizeof(g_nodes[i]));
            g_nodes[i].pub.used = true;
            g_nodes[i].pub.first_child = -1;
            g_nodes[i].pub.next_sibling = -1;
            g_nodes[i].pub.data = NULL;
            return &g_nodes[i];
        }
    }
    return NULL;
}

static void kc_link_child(int parent, int child) {
    kc_node_t *p = &g_nodes[parent];
    g_nodes[child].pub.parent = parent;
    if (p->pub.first_child < 0) {
        p->pub.first_child = child;
        return;
    }
    int cur = p->pub.first_child;
    while (g_nodes[cur].pub.next_sibling >= 0) {
        cur = g_nodes[cur].pub.next_sibling;
    }
    g_nodes[cur].pub.next_sibling = child;
}

static int kc_find_child_name(int parent, const char *name) {
    if (parent < 0 || parent >= KC_NODES || !g_nodes[parent].pub.used) return -1;
    int cur = g_nodes[parent].pub.first_child;
    while (cur >= 0) {
        if (k_streq(g_nodes[cur].pub.name, name)) return cur;
        cur = g_nodes[cur].pub.next_sibling;
    }
    return -1;
}

static void kc_build_dir(int dir, const char *path) {
    kaya_dirent_t de;
    int idx = 0;
    while (kaya_readdir(path, idx, &de) == 1) {
        kc_node_t *n = kc_alloc();
        if (n == NULL) return;

        n->pub.type = (de.type == KAYA_FS_NODE_DIR) ? RAMFS_NODE_DIR : RAMFS_NODE_FILE;
        k_strlcpy(n->pub.name, de.name, sizeof(n->pub.name));
        n->pub.size = de.size;
        if (k_streq(path, "/")) {
            k_strlcpy(n->path, "/", sizeof(n->path));
            k_strlcat(n->path, de.name, sizeof(n->path));
        } else {
            k_strlcpy(n->path, path, sizeof(n->path));
            k_strlcat(n->path, "/", sizeof(n->path));
            k_strlcat(n->path, de.name, sizeof(n->path));
        }

        int child = (int)(n - g_nodes);
        kc_link_child(dir, child);
        if (n->pub.type == RAMFS_NODE_DIR) {
            kc_build_dir(child, n->path);
        }
        idx++;
    }
}

void ramfs_init(void) {
    kc_reset();
    kc_build_dir(0, "/");
}

int ramfs_root(void) { return 0; }

int ramfs_load_file(int node_id) {
    if (node_id < 0 || node_id >= KC_NODES || !g_nodes[node_id].pub.used) return -1;
    kc_node_t *n = &g_nodes[node_id];
    if (n->pub.type != RAMFS_NODE_FILE) return -1;
    if (n->pub.data != NULL) return 0;
    if (n->pub.size == 0) {
        n->pub.data = g_empty;
        return 0;
    }

    char *buf = (char *)kaya_malloc(n->pub.size + 1);
    if (buf == NULL) return -1;

    int fd = kaya_open(n->path, KAYA_O_RDONLY);
    if (fd < 0) {
        kaya_free(buf);
        return -1;
    }

    size_t total = 0;
    while (total < n->pub.size) {
        int got = kaya_read(fd, buf + total, (int)(n->pub.size - total));
        if (got <= 0) break;
        total += (size_t)got;
    }
    kaya_close(fd);
    buf[total] = '\0';
    n->pub.size = total;
    n->pub.data = buf;
    return 0;
}

int ramfs_refresh(const char *keep_path) {
    kc_reset();
    kc_build_dir(0, "/");
    if (keep_path != NULL && keep_path[0] != '\0') {
        int node = ramfs_resolve(0, keep_path);
        if (node >= 0) return node;
    }
    return 0;
}

const ramfs_node_t *ramfs_get(int node_id) {
    if (node_id < 0 || node_id >= KC_NODES || !g_nodes[node_id].pub.used) return NULL;
    return &g_nodes[node_id].pub;
}

static int kc_normalize(int cwd, const char *in, char *out, size_t cap) {
    char tmp[KC_PATH];
    char segs[16][40];
    int n = 0;

    if (in == NULL || in[0] == '\0') return RAMFS_ERR_BAD_NAME;

    if (in[0] == '/') {
        k_strlcpy(tmp, in, sizeof(tmp));
    } else {
        if (cwd < 0 || cwd >= KC_NODES || !g_nodes[cwd].pub.used) return RAMFS_ERR_BAD_NAME;
        k_strlcpy(tmp, g_nodes[cwd].path, sizeof(tmp));
        if (!k_streq(tmp, "/")) k_strlcat(tmp, "/", sizeof(tmp));
        k_strlcat(tmp, in, sizeof(tmp));
    }

    int i = 0;
    while (tmp[i] != '\0') {
        char seg[40];
        int j = 0;
        while (tmp[i] == '/') i++;
        if (tmp[i] == '\0') break;
        while (tmp[i] != '\0' && tmp[i] != '/') {
            if (j >= (int)sizeof(seg) - 1) return RAMFS_ERR_BAD_NAME;
            seg[j++] = tmp[i++];
        }
        seg[j] = '\0';
        if (k_streq(seg, ".")) continue;
        if (k_streq(seg, "..")) {
            if (n > 0) n--;
            continue;
        }
        if (n >= 16) return RAMFS_ERR_BAD_NAME;
        k_strlcpy(segs[n], seg, sizeof(segs[n]));
        n++;
    }

    out[0] = '\0';
    if (n == 0) {
        k_strlcpy(out, "/", cap);
    } else {
        for (int k = 0; k < n; k++) {
            k_strlcat(out, "/", cap);
            k_strlcat(out, segs[k], cap);
        }
    }
    return 0;
}

int ramfs_resolve(int cwd, const char *path) {
    char abs[KC_PATH];
    int rc = kc_normalize(cwd, path, abs, sizeof(abs));
    if (rc < 0) return rc;
    if (k_streq(abs, "/")) return 0;

    int cur = 0;
    int i = 0;
    while (abs[i] != '\0') {
        char comp[40];
        int j = 0;
        while (abs[i] == '/') i++;
        if (abs[i] == '\0') break;
        while (abs[i] != '\0' && abs[i] != '/') {
            if (j >= (int)sizeof(comp) - 1) return RAMFS_ERR_BAD_NAME;
            comp[j++] = abs[i++];
        }
        comp[j] = '\0';
        int child = kc_find_child_name(cur, comp);
        if (child < 0) return RAMFS_ERR_NOT_FOUND;
        cur = child;
        while (abs[i] == '/') i++;
        if (abs[i] != '\0' && g_nodes[cur].pub.type != RAMFS_NODE_DIR) {
            return RAMFS_ERR_NOT_DIR;
        }
    }
    return cur;
}

static int kc_split(int cwd, const char *path, char *abs_out, size_t abs_cap,
                    int *parent_out, char *name_out, size_t name_cap) {
    char abs[KC_PATH];
    int rc = kc_normalize(cwd, path, abs, sizeof(abs));
    if (rc < 0) return rc;
    if (k_streq(abs, "/")) return RAMFS_ERR_BAD_NAME;

    int last = -1;
    for (int i = 0; abs[i] != '\0'; i++) {
        if (abs[i] == '/') last = i;
    }
    if (last < 0) return RAMFS_ERR_BAD_NAME;

    k_strlcpy(name_out, abs + last + 1, name_cap);
    if (name_out[0] == '\0') return RAMFS_ERR_BAD_NAME;

    char parent_path[KC_PATH];
    if (last == 0) {
        k_strlcpy(parent_path, "/", sizeof(parent_path));
    } else {
        for (int i = 0; i < last; i++) parent_path[i] = abs[i];
        parent_path[last] = '\0';
    }

    int parent = ramfs_resolve(0, parent_path);
    if (parent < 0) return parent;
    if (g_nodes[parent].pub.type != RAMFS_NODE_DIR) return RAMFS_ERR_NOT_DIR;

    k_strlcpy(abs_out, abs, abs_cap);
    *parent_out = parent;
    return 0;
}

static int kc_add_child(int parent, const char *name, ramfs_node_type_t type, size_t size) {
    int existing = kc_find_child_name(parent, name);
    if (existing >= 0) return existing;

    kc_node_t *n = kc_alloc();
    if (n == NULL) return RAMFS_ERR_FULL;
    int child = (int)(n - g_nodes);

    n->pub.type = type;
    k_strlcpy(n->pub.name, name, sizeof(n->pub.name));
    n->pub.parent = parent;
    n->pub.size = size;

    k_strlcpy(n->path, g_nodes[parent].path, sizeof(n->path));
    if (!k_streq(n->path, "/")) k_strlcat(n->path, "/", sizeof(n->path));
    k_strlcat(n->path, name, sizeof(n->path));

    kc_link_child(parent, child);
    return child;
}

static void kc_unlink(int node_id) {
    int parent = g_nodes[node_id].pub.parent;
    if (parent < 0 || parent >= KC_NODES) return;

    int cur = g_nodes[parent].pub.first_child;
    int prev = -1;
    while (cur >= 0) {
        if (cur == node_id) {
            if (prev < 0) g_nodes[parent].pub.first_child = g_nodes[cur].pub.next_sibling;
            else g_nodes[prev].pub.next_sibling = g_nodes[cur].pub.next_sibling;
            break;
        }
        prev = cur;
        cur = g_nodes[cur].pub.next_sibling;
    }

    kc_free_data(&g_nodes[node_id]);
    k_memset(&g_nodes[node_id], 0, sizeof(g_nodes[node_id]));
}

int ramfs_mkdir(int cwd, const char *path) {
    char abs[KC_PATH];
    char name[40];
    int parent = -1;
    int rc = kc_split(cwd, path, abs, sizeof(abs), &parent, name, sizeof(name));
    if (rc < 0) return rc;

    int existing = kc_find_child_name(parent, name);
    if (existing >= 0) return RAMFS_ERR_EXISTS;

    rc = kaya_mkdir(abs);
    if (rc < 0) return rc;

    int node = kc_add_child(parent, name, RAMFS_NODE_DIR, 0);
    kaya_logf("[KCOMPAT] mkdir %s -> %d", abs, node);
    return node;
}

int ramfs_touch(int cwd, const char *path) {
    char abs[KC_PATH];
    char name[40];
    int parent = -1;
    int rc = kc_split(cwd, path, abs, sizeof(abs), &parent, name, sizeof(name));
    if (rc < 0) return rc;

    int existing = kc_find_child_name(parent, name);
    if (existing >= 0) return existing;

    int fd = kaya_open(abs, KAYA_O_WRONLY | KAYA_O_CREAT);
    if (fd < 0) return -1;
    kaya_close(fd);

    int node = kc_add_child(parent, name, RAMFS_NODE_FILE, 0);
    kaya_logf("[KCOMPAT] touch %s -> %d", abs, node);
    return node;
}

int ramfs_write_file(int cwd, const char *path, const char *data, bool append) {
    char abs[KC_PATH];
    char name[40];
    int parent = -1;
    int rc = kc_split(cwd, path, abs, sizeof(abs), &parent, name, sizeof(name));
    if (rc < 0) return rc;

    size_t len = k_strlen(data);
    int flags = KAYA_O_WRONLY | KAYA_O_CREAT | (append ? KAYA_O_APPEND : KAYA_O_TRUNC);
    int fd = kaya_open(abs, flags);
    if (fd < 0) return RAMFS_ERR_IS_DIR;
    int written = (len > 0) ? kaya_write(fd, data, (int)len) : 0;
    kaya_close(fd);
    if (written < 0) return RAMFS_ERR_TOO_BIG;

    kaya_stat_t st;
    size_t size = len;
    if (kaya_stat(abs, &st) == 0) size = st.size;

    int node = kc_find_child_name(parent, name);
    if (node < 0) {
        node = kc_add_child(parent, name, RAMFS_NODE_FILE, size);
    } else {
        kc_free_data(&g_nodes[node]);
        g_nodes[node].pub.size = size;
    }
    kaya_logf("[KCOMPAT] write %s size=%u", abs, (unsigned)size);
    return node;
}

int ramfs_remove(int cwd, const char *path) {
    int node = ramfs_resolve(cwd, path);
    if (node < 0) return node;
    if (node == 0) return RAMFS_ERR_ROOT;
    if (g_nodes[node].pub.type == RAMFS_NODE_DIR && g_nodes[node].pub.first_child >= 0) {
        return RAMFS_ERR_NOT_EMPTY;
    }

    int rc = kaya_remove(g_nodes[node].path);
    if (rc < 0) return rc;

    char abs[KC_PATH];
    k_strlcpy(abs, g_nodes[node].path, sizeof(abs));
    kc_unlink(node);
    kaya_logf("[KCOMPAT] rm %s", abs);
    return 0;
}

int ramfs_find_child(int parent, const char *name) {
    return kc_find_child_name(parent, name);
}

size_t ramfs_used_nodes(void) {
    kaya_fs_info_t info;
    if (kaya_fs_info(&info) != 0) return 0;
    return info.used_nodes;
}

size_t ramfs_total_nodes(void) {
    kaya_fs_info_t info;
    if (kaya_fs_info(&info) != 0) return RAMFS_MAX_NODES;
    return info.total_nodes;
}

size_t ramfs_used_bytes(void) {
    kaya_fs_info_t info;
    if (kaya_fs_info(&info) != 0) return 0;
    return info.used_bytes;
}

size_t ramfs_total_bytes(void) {
    kaya_fs_info_t info;
    if (kaya_fs_info(&info) != 0) return (size_t)RAMFS_MAX_NODES * RAMFS_FILE_CAPACITY;
    return info.total_bytes;
}

const char *ramfs_error(int error) {
    switch (error) {
        case RAMFS_ERR_NOT_FOUND: return "not found";
        case RAMFS_ERR_EXISTS: return "already exists";
        case RAMFS_ERR_FULL: return "filesystem is full";
        case RAMFS_ERR_BAD_NAME: return "bad name";
        case RAMFS_ERR_NOT_DIR: return "not a directory";
        case RAMFS_ERR_IS_DIR: return "is a directory";
        case RAMFS_ERR_NOT_EMPTY: return "directory is not empty";
        case RAMFS_ERR_TOO_BIG: return "file is too large";
        case RAMFS_ERR_ROOT: return "cannot remove root";
        default: return "unknown error";
    }
}

/* --- Uygulama baslatma --------------------------------------------------- */
int run_kapp_from_ramfs_args(const char *filename, const char *args) {
    return kaya_spawn(filename, args);
}

int run_elf_from_ramfs(const char *filename) {
    return kaya_run_elf(filename);
}

/* --- Zip (kernel kzip koprusu) ------------------------------------------- */
int kzip_extract_path(const char *zip_path, const char *dest_name, int *skipped) {
    if (zip_path == NULL || dest_name == NULL) return -1;
    return kaya_fs_unzip(zip_path, dest_name, skipped);
}

/* --- Ses ----------------------------------------------------------------- */
bool ac97_is_present(void) {
    kaya_audio_info_t info;
    if (kaya_audio_info(&info) != 0) return false;
    return info.present != 0;
}

void ac97_get_info(ac97_info_t *out_info) {
    if (out_info == NULL) return;
    kaya_audio_info_t info;
    k_memset(out_info, 0, sizeof(*out_info));
    if (kaya_audio_info(&info) != 0) return;
    out_info->present = info.present != 0;
    out_info->playing = info.playing != 0;
    out_info->vendor_id = info.vendor_id;
    out_info->device_id = info.device_id;
    out_info->nambar = info.nambar;
    out_info->nabmbar = info.nabmbar;
    out_info->sample_rate = info.sample_rate;
    out_info->master_volume = info.master_volume;
    out_info->pcm_volume = info.pcm_volume;
    out_info->vra_supported = info.vra_supported != 0;
    out_info->queued_bytes = info.queued_bytes;
    out_info->total_samples_played = info.total_samples_played;
}

void audio_beep(uint32_t freq_hz, uint32_t duration_ms, uint8_t volume_pct) {
    kaya_audio_beep(freq_hz, duration_ms, volume_pct);
}

void audio_set_volume(uint8_t master_pct, uint8_t pcm_pct) {
    kaya_audio_set_volume(master_pct, pcm_pct);
}

bool audio_play_wav_file(const char *path) {
    return kaya_audio_play(path) == 0;
}

void audio_stop(void) {
    kaya_audio_stop();
}

/* --- Ag ------------------------------------------------------------------ */
int k_socket(int domain, int type, int protocol) {
    return kaya_net_socket(domain, type, protocol);
}

int k_connect(int sockfd, const struct sockaddr *addr, uint32_t addrlen) {
    (void)addrlen;
    if (addr == NULL || addr->sa_family != AF_INET) return -1;
    const struct sockaddr_in *in = (const struct sockaddr_in *)addr;
    uint16_t p = in->sin_port;
    uint32_t host_port = (uint32_t)(((p & 0xFFu) << 8) | ((p >> 8) & 0xFFu));
    return kaya_net_connect(sockfd, in->sin_addr.s_addr, host_port);
}

int k_send(int sockfd, const void *buf, size_t len, int flags) {
    (void)flags;
    return kaya_net_send(sockfd, buf, (int)len);
}

int k_recv(int sockfd, void *buf, size_t len, int flags) {
    (void)flags;
    return kaya_net_recv(sockfd, buf, (int)len);
}

int k_close_socket(int sockfd) {
    return kaya_net_close(sockfd);
}
