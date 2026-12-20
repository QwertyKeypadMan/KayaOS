/* libkaya -- KayaOS Ring3 kullanici kutuphanesi (uygulama ile birlikte derlenir) */
#include "kaya/libkaya.h"
#include <stdarg.h>

#define KAYA_SYS_EXIT 1u

static inline int32_t kaya_int80(uint32_t handle, uint32_t action, void *arg) {
    int32_t ret;
    __asm__ __volatile__(
        "int $0x80"
        : "=a"(ret)
        : "a"(handle), "b"(action), "c"(arg)
        : "memory"
    );
    return ret;
}

int kaya_syscall(uint32_t handle, uint32_t action, void *arg) {
    return kaya_int80(handle, action, arg);
}

void kaya_exit(int code) {
    __asm__ __volatile__(
        "int $0x80"
        :
        : "a"(KAYA_SYS_EXIT), "b"((uint32_t)code)
        : "memory"
    );
    for (;;) { }
}

size_t kaya_strlen(const char *s) {
    size_t n = 0;
    if (s == 0) return 0;
    while (s[n] != '\0') n++;
    return n;
}

__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *kaya_memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *kaya_memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) d[i] = (uint8_t)c;
    return dst;
}

/* Freestanding ortamda gcc'nin uretebilecegi libc bagimliliklarini karsila. */
void *memcpy(void *dst, const void *src, size_t n) { return kaya_memcpy(dst, src, n); }
void *memset(void *dst, int c, size_t n) { return kaya_memset(dst, c, n); }

/* GCC, ust uste binen struct kopyalarinda memmove, karsilastirmalarda memcmp cagirabilir.
 * Zayif (weak) tanimlanir: baska bir libc varsa onunki gecerli olur. */
__attribute__((weak, optimize("no-tree-loop-distribute-patterns")))
void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d == s || n == 0) return dst;
    if (d < s) {
        for (size_t i = 0; i < n; i++) d[i] = s[i];
    } else {
        for (size_t i = n; i > 0; i--) d[i - 1] = s[i - 1];
    }
    return dst;
}

__attribute__((weak, optimize("no-tree-loop-distribute-patterns")))
int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = (const uint8_t *)a;
    const uint8_t *y = (const uint8_t *)b;
    for (size_t i = 0; i < n; i++) {
        if (x[i] != y[i]) return (int)x[i] - (int)y[i];
    }
    return 0;
}

int kaya_printn(const char *s, int len) {
    if (s == 0 || len <= 0) return 0;
    kaya_fs_io_t msg;
    msg.fd = 1;
    msg.buffer = (char *)s;
    msg.length = (size_t)len;
    return kaya_syscall(KAYA_HANDLE_CONSOLE, KAYA_CON_WRITE_TEXT, &msg);
}

int kaya_print(const char *s) {
    return kaya_printn(s, (int)kaya_strlen(s));
}

void kaya_move_to(int x, int y) {
    kaya_cursor_t c;
    c.x = x;
    c.y = y;
    kaya_syscall(KAYA_HANDLE_CONSOLE, KAYA_CON_SET_CURSOR, &c);
}

void kaya_clear(void) {
    kaya_syscall(KAYA_HANDLE_CONSOLE, KAYA_CON_CLEAR, 0);
}

int kaya_draw_text(int x, int y, const char *text, unsigned int color) {
    kaya_draw_text_t m;
    m.text = text;
    m.x = x;
    m.y = y;
    m.color = color;
    return kaya_syscall(KAYA_HANDLE_CONSOLE, KAYA_CON_DRAW_TEXT, &m);
}

int kaya_print_line(const char *text) {
    return kaya_syscall(KAYA_HANDLE_CONSOLE, KAYA_CON_PRINT_LINE, (void *)text);
}

int kaya_get_stats(system_stats_t *out) {
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_GET_STATS, out);
}

int kaya_get_time(kaya_timeval_t *out) {
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_GET_TIME, out);
}

int kaya_get_process_list(process_info_t *buf, uint32_t max_count) {
    kaya_proc_list_t m;
    m.user_buf = buf;
    m.max_count = max_count;
    return kaya_syscall(KAYA_HANDLE_PROCESS, KAYA_PROC_GET_LIST, &m);
}

void kaya_sleep_ms(uint32_t ms) {
    kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_SLEEP_MS, &ms);
}

/* --- Pencere (M3) --- */
int kaya_win_create(const char *title, int width, int height) {
    kwin_create_t m;
    m.title = title;
    m.width = width;
    m.height = height;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_CREATE, &m);
}

int kaya_win_destroy(int win) {
    kwin_win_t m;
    m.win = win;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_DESTROY, &m);
}

int kaya_win_set_title(int win, const char *title) {
    kwin_title_t m;
    m.win = win;
    m.title = title;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_SET_TITLE, &m);
}

int kaya_win_begin(int win) {
    kwin_win_t m;
    m.win = win;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_BEGIN, &m);
}

int kaya_win_rect(int win, int x, int y, int w, int h, unsigned int color) {
    kwin_rect_t m;
    m.win = win;
    m.x = x; m.y = y; m.w = w; m.h = h;
    m.color = color;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_RECT, &m);
}

int kaya_win_text(int win, int x, int y, const char *text,
                  unsigned int color, unsigned int bg, int scale) {
    kwin_text_t m;
    m.win = win;
    m.x = x; m.y = y;
    m.text = text;
    m.color = color;
    m.bg = bg;
    m.scale = scale;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_TEXT, &m);
}

int kaya_win_end(int win) {
    kwin_win_t m;
    m.win = win;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_END, &m);
}

int kaya_win_poll(int win, kwin_event_t *event) {
    kwin_poll_t m;
    m.win = win;
    m.event = event;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_POLL_EVENT, &m);
}

int kaya_win_alive(int win) {
    kwin_win_t m;
    m.win = win;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_ALIVE, &m);
}

int kaya_win_get_size(int win, int *w, int *h) {
    kwin_size_t m;
    m.win = win;
    m.w = 0;
    m.h = 0;
    int rc = kaya_syscall(HANDLE_WINDOW, WIN_ACT_GET_SIZE, &m);
    if (rc != 0) return rc;
    if (w != 0) *w = m.w;
    if (h != 0) *h = m.h;
    return 0;
}

/* --- M4: pencere cizim altyapisi ----------------------------------------- */
int kaya_win_text_ft(int win, int x, int y, const char *text,
                     unsigned int color, unsigned int bg, int font_size_x10) {
    kwin_text_ft_t m;
    m.win = win;
    m.x = x; m.y = y;
    m.text = text;
    m.color = color;
    m.bg = bg;
    m.size_x10 = font_size_x10;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_TEXT_FT, &m);
}

int kaya_win_text_ft_width(const char *text, int font_size_x10) {
    kwin_text_width_t m;
    m.text = text;
    m.size_x10 = font_size_x10;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_TEXT_FT_WIDTH, &m);
}

int kaya_win_line(int win, int x0, int y0, int x1, int y1, unsigned int color) {
    kwin_line_t m;
    m.win = win;
    m.x0 = x0; m.y0 = y0;
    m.x1 = x1; m.y1 = y1;
    m.color = color;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_LINE, &m);
}

int kaya_win_pixels(int win, int x, int y, int w, int h, const uint32_t *pixels) {
    kwin_pixels_t m;
    m.win = win;
    m.x = x; m.y = y;
    m.w = w; m.h = h;
    m.pixels = pixels;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_PIXELS, &m);
}

/* --- M9: filemanager.kapp icin zengin cizim / kopruler ------------------- */
int kaya_win_png(int win, int x, int y, const char *asset) {
    kwin_png_t m;
    m.win = win;
    m.x = x; m.y = y;
    m.asset = asset;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_PNG, &m);
}

int kaya_win_round(int win, int x, int y, int w, int h, int radius,
                   unsigned int color) {
    kwin_round_t m;
    m.win = win;
    m.x = x; m.y = y; m.w = w; m.h = h;
    m.radius = radius;
    m.color = color;
    m.alpha = -1;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_ROUND, &m);
}

int kaya_win_round_alpha(int win, int x, int y, int w, int h, int radius,
                         unsigned int color, int alpha) {
    kwin_round_t m;
    m.win = win;
    m.x = x; m.y = y; m.w = w; m.h = h;
    m.radius = radius;
    m.color = color;
    m.alpha = alpha;
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_ROUND_ALPHA, &m);
}

int kaya_notify(const char *text) {
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_NOTIFY, (void *)text);
}

int kaya_open_notepad(const char *path) {
    return kaya_syscall(HANDLE_WINDOW, WIN_ACT_OPEN_NOTEPAD, (void *)path);
}

int kaya_fs_unzip(const char *zip_path, const char *dest_name, int *skipped) {
    kaya_fs_unzip_t m;
    m.zip_path = zip_path;
    m.dest_name = dest_name;
    m.skipped = skipped;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_UNZIP, &m);
}

int kaya_open(const char *name, int flags) {
    kaya_fs_open_t m;
    m.name = name;
    m.flags = flags;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_OPEN, &m);
}

int kaya_read(int fd, void *buf, int len) {
    if (len < 0) return -1;
    kaya_fs_io_t m;
    m.fd = fd;
    m.buffer = (char *)buf;
    m.length = (size_t)len;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_READ, &m);
}

int kaya_write(int fd, const void *buf, int len) {
    if (len < 0) return -1;
    kaya_fs_io_t m;
    m.fd = fd;
    m.buffer = (char *)buf;
    m.length = (size_t)len;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_WRITE, &m);
}

int kaya_close(int fd) {
    int v = fd;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_CLOSE, &v);
}

int kaya_seek(int fd, int offset, int whence) {
    int args[3];
    args[0] = fd;
    args[1] = offset;
    args[2] = whence;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_SEEK, args);
}

/* --- kucuk bicimlendirme motoru --- */
static int fmt_putc(char *buf, int cap, int pos, char c) {
    if (pos < cap - 1) buf[pos] = c;
    return pos + 1;
}

static int fmt_puts(char *buf, int cap, int pos, const char *s) {
    while (s != 0 && *s != '\0') {
        pos = fmt_putc(buf, cap, pos, *s++);
    }
    return pos;
}

char *kaya_utoa(uint32_t v, char *out) {
    char tmp[11];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    int i = 0;
    while (n > 0) out[i++] = tmp[--n];
    out[i] = '\0';
    return out;
}

char *kaya_xtoa(uint32_t v, char *out) {
    static const char digits[] = "0123456789ABCDEF";
    for (int i = 0; i < 8; i++) {
        out[7 - i] = digits[v & 0xFu];
        v >>= 4;
    }
    out[8] = '\0';
    return out;
}

/* Genislik/dolgu uygulayarak bir dizgeyi yazar. is_num: sayi mi (sifir dolgu isaretten sonra gelir). */
static int fmt_pad_str(char *buf, int cap, int pos, const char *str, int width, int zero, int left, int is_num) {
    int len = 0;
    while (str[len]) len++;
    int pad = (width > len) ? (width - len) : 0;

    if (left) {
        pos = fmt_puts(buf, cap, pos, str);
        for (int k = 0; k < pad; k++) pos = fmt_putc(buf, cap, pos, ' ');
        return pos;
    }
    if (zero && is_num) {
        int skip = 0;
        if (str[0] == '-') { pos = fmt_putc(buf, cap, pos, '-'); skip = 1; }
        for (int k = 0; k < pad; k++) pos = fmt_putc(buf, cap, pos, '0');
        return fmt_puts(buf, cap, pos, str + skip);
    }
    for (int k = 0; k < pad; k++) pos = fmt_putc(buf, cap, pos, ' ');
    return fmt_puts(buf, cap, pos, str);
}

int kaya_vsnprintf(char *buf, int cap, const char *fmt, __builtin_va_list ap) {
    int pos = 0;
    if (cap <= 0) return 0;

    for (const char *p = fmt; p != 0 && *p != '\0'; p++) {
        if (*p != '%') {
            pos = fmt_putc(buf, cap, pos, *p);
            continue;
        }

        p++;
        if (*p == '\0') break;

        /* bayraklar: '0' (sifir dolgu), '-' (sola yasla) */
        int zero = 0, left = 0;
        for (;; p++) {
            if (*p == '0') zero = 1;
            else if (*p == '-') left = 1;
            else break;
        }
        /* genislik */
        int width = 0;
        while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); p++; }
        /* uzunluk belirteci (32-bit hedefte long == int): l, ll, h, hh yoksayilir */
        while (*p == 'l' || *p == 'h') p++;
        if (*p == '\0') break;

        if (*p == '%') {
            pos = fmt_putc(buf, cap, pos, '%');
        } else if (*p == 's') {
            const char *str = va_arg(ap, const char *);
            if (str == 0) str = "(null)";
            pos = fmt_pad_str(buf, cap, pos, str, width, 0, left, 0);
        } else if (*p == 'c') {
            char one[2];
            one[0] = (char)va_arg(ap, int);
            one[1] = '\0';
            pos = fmt_pad_str(buf, cap, pos, one, width, 0, left, 0);
        } else if (*p == 'u') {
            char num[12];
            kaya_utoa((uint32_t)va_arg(ap, unsigned int), num);
            pos = fmt_pad_str(buf, cap, pos, num, width, zero, left, 1);
        } else if (*p == 'd' || *p == 'i') {
            int v = va_arg(ap, int);
            char num[13];
            int n = 0;
            if (v < 0) {
                num[n++] = '-';
                kaya_utoa((uint32_t)(-(int64_t)v), num + n);
            } else {
                kaya_utoa((uint32_t)v, num);
            }
            pos = fmt_pad_str(buf, cap, pos, num, width, zero, left, 1);
        } else if (*p == 'x' || *p == 'X' || *p == 'p') {
            char num8[12];
            kaya_xtoa((uint32_t)va_arg(ap, unsigned int), num8);
            char *num = num8;
            while (num[0] == '0' && num[1] != '\0') num++;   /* bastaki sifirlar: standart %x gibi */
            if (*p != 'X') {   /* x ve p: kucuk harf */
                for (char *q = num; *q; q++) if (*q >= 'A' && *q <= 'F') *q = (char)(*q - 'A' + 'a');
            }
            if (*p == 'p') {   /* 0x + 8 basamak */
                pos = fmt_putc(buf, cap, pos, '0');
                pos = fmt_putc(buf, cap, pos, 'x');
                pos = fmt_pad_str(buf, cap, pos, num, 8, 1, 0, 1);
            } else {
                pos = fmt_pad_str(buf, cap, pos, num, width, zero, left, 1);
            }
        } else {
            pos = fmt_putc(buf, cap, pos, '%');
            pos = fmt_putc(buf, cap, pos, *p);
        }
    }

    if (pos < cap) buf[pos] = '\0';
    else buf[cap - 1] = '\0';
    return pos;
}

int kaya_snprintf(char *buf, int cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = kaya_vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    return n;
}

int kaya_printf(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = kaya_vsnprintf(buf, (int)sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(buf) - 1) n = (int)sizeof(buf) - 1;
    return kaya_printn(buf, n);
}

/* ==============================================================================
 * M4 -- Yazilim piksel canvas'i
 * ============================================================================== */

static const uint8_t kaya_font8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* space */
    {0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x00}, /* ! */
    {0x24,0x24,0x24,0x00,0x00,0x00,0x00,0x00}, /* " */
    {0x24,0x24,0x7E,0x24,0x7E,0x24,0x24,0x00}, /* # */
    {0x08,0x3E,0x1C,0x08,0x18,0x3E,0x08,0x00}, /* $ */
    {0x62,0x66,0x0C,0x18,0x30,0x66,0x46,0x00}, /* % */
    {0x38,0x6C,0x38,0x6C,0x6C,0x6C,0x3A,0x00}, /* & */
    {0x18,0x18,0x08,0x00,0x00,0x00,0x00,0x00}, /* ' */
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, /* ( */
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00}, /* ) */
    {0x00,0x24,0x18,0x7E,0x18,0x24,0x00,0x00}, /* * */
    {0x00,0x10,0x10,0x7C,0x10,0x10,0x00,0x00}, /* + */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x08}, /* , */
    {0x00,0x00,0x00,0x3E,0x00,0x00,0x00,0x00}, /* - */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, /* . */
    {0x00,0x04,0x08,0x10,0x20,0x40,0x00,0x00}, /* / */
    {0x3C,0x46,0x4A,0x52,0x62,0x62,0x3C,0x00}, /* 0 */
    {0x18,0x28,0x08,0x08,0x08,0x08,0x3E,0x00}, /* 1 */
    {0x3C,0x42,0x02,0x3C,0x40,0x40,0x7E,0x00}, /* 2 */
    {0x3C,0x42,0x02,0x1C,0x02,0x42,0x3C,0x00}, /* 3 */
    {0x08,0x18,0x28,0x48,0x7E,0x08,0x08,0x00}, /* 4 */
    {0x7E,0x40,0x40,0x7C,0x02,0x42,0x3C,0x00}, /* 5 */
    {0x3C,0x40,0x40,0x7C,0x42,0x42,0x3C,0x00}, /* 6 */
    {0x7E,0x02,0x04,0x08,0x10,0x10,0x10,0x00}, /* 7 */
    {0x3C,0x42,0x42,0x3C,0x42,0x42,0x3C,0x00}, /* 8 */
    {0x3C,0x42,0x42,0x3E,0x02,0x02,0x3C,0x00}, /* 9 */
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, /* : */
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x08}, /* ; */
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, /* < */
    {0x00,0x00,0x3E,0x00,0x3E,0x00,0x00,0x00}, /* = */
    {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00}, /* > */
    {0x3C,0x42,0x02,0x0C,0x10,0x00,0x10,0x00}, /* ? */
    {0x3C,0x42,0x5A,0x5A,0x5A,0x40,0x3C,0x00}, /* @ */
    {0x18,0x24,0x42,0x42,0x7E,0x42,0x42,0x00}, /* A */
    {0x7C,0x42,0x42,0x7C,0x40,0x40,0x40,0x00}, /* B */
    {0x3C,0x42,0x40,0x40,0x40,0x42,0x3C,0x00}, /* C */
    {0x78,0x44,0x42,0x42,0x42,0x44,0x78,0x00}, /* D */
    {0x7E,0x40,0x40,0x78,0x40,0x40,0x7E,0x00}, /* E */
    {0x7E,0x40,0x40,0x78,0x40,0x40,0x40,0x00}, /* F */
    {0x3C,0x42,0x40,0x4E,0x42,0x42,0x3C,0x00}, /* G */
    {0x42,0x42,0x42,0x7E,0x42,0x42,0x42,0x00}, /* H */
    {0x3E,0x08,0x08,0x08,0x08,0x08,0x3E,0x00}, /* I */
    {0x02,0x02,0x02,0x02,0x02,0x42,0x3C,0x00}, /* J */
    {0x44,0x48,0x50,0x60,0x50,0x48,0x44,0x00}, /* K */
    {0x40,0x40,0x40,0x40,0x40,0x40,0x7E,0x00}, /* L */
    {0x42,0x66,0x5A,0x42,0x42,0x42,0x42,0x00}, /* M */
    {0x42,0x62,0x52,0x4A,0x46,0x42,0x42,0x00}, /* N */
    {0x3C,0x42,0x42,0x42,0x42,0x42,0x3C,0x00}, /* O */
    {0x7C,0x42,0x42,0x7C,0x40,0x40,0x40,0x00}, /* P */
    {0x3C,0x42,0x42,0x42,0x42,0x4A,0x3C,0x02}, /* Q */
    {0x7C,0x42,0x42,0x7C,0x48,0x44,0x42,0x00}, /* R */
    {0x3C,0x42,0x40,0x3C,0x02,0x42,0x3C,0x00}, /* S */
    {0x7E,0x08,0x08,0x08,0x08,0x08,0x08,0x00}, /* T */
    {0x42,0x42,0x42,0x42,0x42,0x42,0x3C,0x00}, /* U */
    {0x42,0x42,0x42,0x42,0x42,0x24,0x18,0x00}, /* V */
    {0x42,0x42,0x42,0x4A,0x5A,0x66,0x42,0x00}, /* W */
    {0x42,0x42,0x24,0x18,0x24,0x42,0x42,0x00}, /* X */
    {0x42,0x42,0x24,0x18,0x08,0x08,0x08,0x00}, /* Y */
    {0x7E,0x02,0x04,0x08,0x10,0x20,0x7E,0x00}, /* Z */
    {0x3C,0x20,0x20,0x20,0x20,0x20,0x3C,0x00}, /* [ */
    {0x00,0x40,0x20,0x10,0x08,0x04,0x00,0x00}, /* \ */
    {0x3C,0x02,0x02,0x02,0x02,0x02,0x3C,0x00}, /* ] */
    {0x08,0x14,0x22,0x00,0x00,0x00,0x00,0x00}, /* ^ */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}, /* _ */
    {0x10,0x08,0x04,0x00,0x00,0x00,0x00,0x00}, /* ` */
    {0x00,0x00,0x3C,0x02,0x3E,0x42,0x3E,0x00}, /* a */
    {0x40,0x40,0x7C,0x42,0x42,0x42,0x7C,0x00}, /* b */
    {0x00,0x00,0x3C,0x40,0x40,0x42,0x3C,0x00}, /* c */
    {0x02,0x02,0x3E,0x42,0x42,0x42,0x3E,0x00}, /* d */
    {0x00,0x00,0x3C,0x42,0x7E,0x40,0x3C,0x00}, /* e */
    {0x1C,0x22,0x20,0x78,0x20,0x20,0x20,0x00}, /* f */
    {0x00,0x00,0x3E,0x42,0x42,0x3E,0x02,0x3C}, /* g */
    {0x40,0x40,0x7C,0x42,0x42,0x42,0x42,0x00}, /* h */
    {0x08,0x00,0x18,0x08,0x08,0x08,0x1C,0x00}, /* i */
    {0x02,0x00,0x06,0x02,0x02,0x42,0x3C,0x00}, /* j */
    {0x40,0x44,0x48,0x70,0x48,0x44,0x42,0x00}, /* k */
    {0x18,0x08,0x08,0x08,0x08,0x08,0x1C,0x00}, /* l */
    {0x00,0x00,0x66,0x5A,0x42,0x42,0x42,0x00}, /* m */
    {0x00,0x00,0x7C,0x42,0x42,0x42,0x42,0x00}, /* n */
    {0x00,0x00,0x3C,0x42,0x42,0x42,0x3C,0x00}, /* o */
    {0x00,0x00,0x7C,0x42,0x42,0x7C,0x40,0x40}, /* p */
    {0x00,0x00,0x3E,0x42,0x42,0x3E,0x02,0x02}, /* q */
    {0x00,0x00,0x5C,0x62,0x40,0x40,0x40,0x00}, /* r */
    {0x00,0x00,0x3E,0x40,0x3C,0x02,0x3E,0x00}, /* s */
    {0x20,0x20,0x78,0x20,0x20,0x22,0x1C,0x00}, /* t */
    {0x00,0x00,0x42,0x42,0x42,0x42,0x3E,0x00}, /* u */
    {0x00,0x00,0x42,0x42,0x42,0x24,0x18,0x00}, /* v */
    {0x00,0x00,0x42,0x42,0x5A,0x5A,0x24,0x00}, /* w */
    {0x00,0x00,0x42,0x24,0x18,0x24,0x42,0x00}, /* x */
    {0x00,0x00,0x42,0x42,0x42,0x3E,0x02,0x3C}, /* y */
    {0x00,0x00,0x7E,0x04,0x08,0x10,0x7E,0x00}, /* z */
    {0x0E,0x10,0x10,0x30,0x10,0x10,0x0E,0x00}, /* { */
    {0x08,0x08,0x08,0x00,0x08,0x08,0x08,0x00}, /* | */
    {0x70,0x08,0x08,0x0C,0x08,0x08,0x70,0x00}, /* } */
    {0x00,0x00,0x34,0x58,0x00,0x00,0x00,0x00}  /* ~ */
};

uint32_t kaya_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

void kaya_canvas_init(kaya_canvas_t *c, int w, int h, uint32_t *buffer) {
    if (c == 0) return;
    c->w = (w > 0) ? w : 0;
    c->h = (h > 0) ? h : 0;
    c->px = buffer;
}

void kaya_canvas_put(kaya_canvas_t *c, int x, int y, unsigned int color) {
    if (c == 0 || c->px == 0) return;
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    c->px[(size_t)y * (size_t)c->w + (size_t)x] = (uint32_t)color & 0x00FFFFFFu;
}

unsigned int kaya_canvas_get(const kaya_canvas_t *c, int x, int y) {
    if (c == 0 || c->px == 0) return 0;
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return 0;
    return (unsigned int)c->px[(size_t)y * (size_t)c->w + (size_t)x];
}

void kaya_canvas_fill_rect(kaya_canvas_t *c, int x, int y, int w, int h,
                           unsigned int color) {
    if (c == 0 || c->px == 0 || w <= 0 || h <= 0) return;
    int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    if (x0 >= x1 || y0 >= y1) return;
    uint32_t col = (uint32_t)color & 0x00FFFFFFu;
    for (int row = y0; row < y1; row++) {
        uint32_t *p = c->px + (size_t)row * (size_t)c->w + (size_t)x0;
        for (int col_i = x0; col_i < x1; col_i++) *p++ = col;
    }
}

void kaya_canvas_clear(kaya_canvas_t *c, unsigned int color) {
    if (c == 0) return;
    kaya_canvas_fill_rect(c, 0, 0, c->w, c->h, color);
}

void kaya_canvas_hline(kaya_canvas_t *c, int x, int y, int w, unsigned int color) {
    kaya_canvas_fill_rect(c, x, y, w, 1, color);
}

void kaya_canvas_vline(kaya_canvas_t *c, int x, int y, int h, unsigned int color) {
    kaya_canvas_fill_rect(c, x, y, 1, h, color);
}

void kaya_canvas_frame_rect(kaya_canvas_t *c, int x, int y, int w, int h,
                            unsigned int color) {
    if (w <= 0 || h <= 0) return;
    kaya_canvas_hline(c, x, y, w, color);
    kaya_canvas_hline(c, x, y + h - 1, w, color);
    kaya_canvas_vline(c, x, y, h, color);
    kaya_canvas_vline(c, x + w - 1, y, h, color);
}

void kaya_canvas_line(kaya_canvas_t *c, int x0, int y0, int x1, int y1,
                      unsigned int color) {
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int dy = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        kaya_canvas_put(c, x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx)  { err += dx; y0 += sy; }
    }
}

void kaya_canvas_circle(kaya_canvas_t *c, int cx, int cy, int r,
                        unsigned int color) {
    if (r < 0) return;
    int x = r, y = 0;
    int err = 1 - r;
    while (x >= y) {
        kaya_canvas_put(c, cx + x, cy + y, color);
        kaya_canvas_put(c, cx + y, cy + x, color);
        kaya_canvas_put(c, cx - y, cy + x, color);
        kaya_canvas_put(c, cx - x, cy + y, color);
        kaya_canvas_put(c, cx - x, cy - y, color);
        kaya_canvas_put(c, cx - y, cy - x, color);
        kaya_canvas_put(c, cx + y, cy - x, color);
        kaya_canvas_put(c, cx + x, cy - y, color);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

void kaya_canvas_fill_circle(kaya_canvas_t *c, int cx, int cy, int r,
                             unsigned int color) {
    if (r < 0) return;
    for (int dy = -r; dy <= r; dy++) {
        int span = r * r - dy * dy;
        int dx = 0;
        while ((dx + 1) * (dx + 1) <= span) dx++;
        kaya_canvas_hline(c, cx - dx, cy + dy, 2 * dx + 1, color);
    }
}

void kaya_canvas_gradient_v(kaya_canvas_t *c, int x, int y, int w, int h,
                            unsigned int top, unsigned int bottom) {
    if (c == 0 || w <= 0 || h <= 0) return;
    uint32_t t = (uint32_t)top & 0x00FFFFFFu;
    uint32_t b = (uint32_t)bottom & 0x00FFFFFFu;
    int tr = (int)((t >> 16) & 0xFF), tg = (int)((t >> 8) & 0xFF), tb = (int)(t & 0xFF);
    int br = (int)((b >> 16) & 0xFF), bg = (int)((b >> 8) & 0xFF), bb = (int)(b & 0xFF);
    for (int row = 0; row < h; row++) {
        int num = (h > 1) ? row : 0;
        int den = (h > 1) ? (h - 1) : 1;
        uint32_t rr = (uint32_t)(tr + (br - tr) * num / den);
        uint32_t gg = (uint32_t)(tg + (bg - tg) * num / den);
        uint32_t bl = (uint32_t)(tb + (bb - tb) * num / den);
        kaya_canvas_hline(c, x, y + row, w, (rr << 16) | (gg << 8) | bl);
    }
}

void kaya_canvas_blit(kaya_canvas_t *dst, int dx, int dy,
                      const kaya_canvas_t *src) {
    if (dst == 0 || dst->px == 0 || src == 0 || src->px == 0) return;
    for (int row = 0; row < src->h; row++) {
        int ty = dy + row;
        if (ty < 0 || ty >= dst->h) continue;
        for (int col = 0; col < src->w; col++) {
            int tx = dx + col;
            if (tx < 0 || tx >= dst->w) continue;
            dst->px[(size_t)ty * (size_t)dst->w + (size_t)tx] =
                src->px[(size_t)row * (size_t)src->w + (size_t)col] & 0x00FFFFFFu;
        }
    }
}

void kaya_canvas_text(kaya_canvas_t *c, int x, int y, const char *text,
                      unsigned int fg, unsigned int bg, int scale) {
    if (c == 0 || text == 0) return;
    if (scale < 1) scale = 1;
    if (scale > 4) scale = 4;
    int cursor_x = x;
    for (int i = 0; text[i] != '\0'; i++) {
        char ch = text[i];
        if (ch == '\n') {
            cursor_x = x;
            y += 8 * scale;
            continue;
        }
        if (ch < 32 || ch > 126) ch = ' ';
        const uint8_t *glyph = kaya_font8x8[ch - 32];
        for (int row = 0; row < 8; row++) {
            uint8_t bits = glyph[row];
            for (int col = 0; col < 8; col++) {
                unsigned int color = (bits & (0x80u >> col)) ? fg : bg;
                if ((color & 0x01000000u) == 0)   /* ust bayt 1 = seffaf */
                    kaya_canvas_fill_rect(c, cursor_x + col * scale,
                                          y + row * scale, scale, scale, color);
            }
        }
        cursor_x += 8 * scale;
    }
}

int kaya_canvas_present(int win, const kaya_canvas_t *c, int x, int y) {
    if (c == 0 || c->px == 0) return -1;
    return kaya_win_pixels(win, x, y, c->w, c->h, c->px);
}

/* ==============================================================================
 * M5 -- kapp Runtime v2
 * ============================================================================== */

/* --- Heap: 1 MB statik arena uzerinde ilk-uygun ayirici ------------------- */
typedef struct kaya_heap_block {
    size_t size;                    /* yuk (payload) boyutu, 16'nin kati */
    struct kaya_heap_block *next;   /* adres sirali liste */
    uint32_t free;
    uint32_t magic;
} kaya_heap_block_t;

#define KAYA_HEAP_MAGIC 0x4B415941u  /* "KAYA" */

/* M6: arena artik statik degil. Ilk malloc'ta mevcut brk taban olur;
 * heap_grow() kaya_brk() ile 64 KB'lik dilimler ekler. */
static uint8_t *g_heap_base = 0;
static uint8_t *g_heap_end = 0;
static kaya_heap_block_t *g_heap_head = 0;
static kaya_heap_block_t *g_heap_tail = 0;
static int g_heap_ready = 0;
static int g_heap_ok = 0;

static size_t heap_align(size_t n) {
    size_t a = (n + 15u) & ~(size_t)15u;
    return (a < 16u) ? 16u : a;
}

static void heap_init(void) {
    if (g_heap_ready) return;
    g_heap_ready = 1;

    int cur = kaya_brk(0);
    if (cur < 0) {
        g_heap_ok = 0;
        return;
    }
    g_heap_base = (uint8_t *)(uintptr_t)(uint32_t)cur;
    g_heap_end = g_heap_base;
    g_heap_head = 0;
    g_heap_tail = 0;
    g_heap_ok = 1;
}

/* En az `need` baytlik yuk icin yer acacak sekilde brk'yi buyut ve
 * sona yeni bir bos blok ekle (veya son bos blogu genislet). */
static int heap_grow(size_t need) {
    if (!g_heap_ok || g_heap_base == 0) return 0;

    size_t grow = KAYA_HEAP_GROW;
    if (need + sizeof(kaya_heap_block_t) > grow) {
        grow = need + sizeof(kaya_heap_block_t);
    }
    grow = heap_align(grow);

    uint32_t old_end = (uint32_t)(uintptr_t)g_heap_end;
    uint32_t new_end = old_end + (uint32_t)grow;
    if (new_end <= old_end) return 0;

    if (kaya_brk(new_end) < 0) return 0;

    uint32_t delta = new_end - old_end;
    if (g_heap_tail != 0 && g_heap_tail->free) {
        g_heap_tail->size += delta;
    } else {
        if (delta <= sizeof(kaya_heap_block_t)) {
            /* Cok kucuk bir dilim: geri al. */
            kaya_brk(old_end);
            return 0;
        }
        kaya_heap_block_t *b = (kaya_heap_block_t *)(void *)g_heap_end;
        b->size = delta - sizeof(kaya_heap_block_t);
        b->next = 0;
        b->free = 1;
        b->magic = KAYA_HEAP_MAGIC;
        if (g_heap_tail != 0) g_heap_tail->next = b;
        else g_heap_head = b;
        g_heap_tail = b;
    }

    g_heap_end = (uint8_t *)(uintptr_t)new_end;
    return 1;
}

static void heap_split(kaya_heap_block_t *b, size_t want) {
    if (b->size < want + sizeof(kaya_heap_block_t) + 16u) return;

    kaya_heap_block_t *rest =
        (kaya_heap_block_t *)(void *)((uint8_t *)b + sizeof(kaya_heap_block_t) + want);
    rest->size = b->size - want - sizeof(kaya_heap_block_t);
    rest->next = b->next;
    rest->free = 1;
    rest->magic = KAYA_HEAP_MAGIC;

    b->size = want;
    b->next = rest;
    if (g_heap_tail == b) g_heap_tail = rest;
}

void *kaya_malloc(size_t size) {
    if (size == 0) return 0;
    heap_init();
    if (!g_heap_ok) return 0;

    size_t want = heap_align(size);
    for (int attempt = 0; attempt < 2; attempt++) {
        for (kaya_heap_block_t *b = g_heap_head; b != 0; b = b->next) {
            if (!b->free || b->magic != KAYA_HEAP_MAGIC) continue;
            if (b->size < want) continue;

            heap_split(b, want);
            b->free = 0;
            return (void *)((uint8_t *)b + sizeof(kaya_heap_block_t));
        }
        if (!heap_grow(want)) return 0;
    }
    return 0;
}

void *kaya_calloc(size_t count, size_t size) {
    if (count != 0 && size > (size_t)-1 / count) return 0;
    size_t total = count * size;
    void *p = kaya_malloc(total);
    if (p != 0) kaya_memset(p, 0, total);
    return p;
}

void kaya_free(void *ptr) {
    if (ptr == 0) return;
    heap_init();
    if (!g_heap_ok) return;

    kaya_heap_block_t *b =
        (kaya_heap_block_t *)(void *)((uint8_t *)ptr - sizeof(kaya_heap_block_t));
    if (b->magic != KAYA_HEAP_MAGIC) return;   /* gecersiz isaretci */
    b->free = 1;

    /* Adres sirali listede komsu bos bloklari birlestir. */
    for (kaya_heap_block_t *cur = g_heap_head; cur != 0; cur = cur->next) {
        while (cur->free && cur->next != 0 && cur->next->free) {
            cur->size += sizeof(kaya_heap_block_t) + cur->next->size;
            if (g_heap_tail == cur->next) g_heap_tail = cur;
            cur->next = cur->next->next;
        }
    }
}

void *kaya_realloc(void *ptr, size_t size) {
    if (ptr == 0) return kaya_malloc(size);
    if (size == 0) { kaya_free(ptr); return 0; }

    heap_init();
    if (!g_heap_ok) return 0;
    kaya_heap_block_t *b =
        (kaya_heap_block_t *)(void *)((uint8_t *)ptr - sizeof(kaya_heap_block_t));
    if (b->magic != KAYA_HEAP_MAGIC) return 0;

    size_t want = heap_align(size);
    if (b->size >= want) {
        heap_split(b, want);
        b->free = 0;
        return ptr;
    }

    void *np = kaya_malloc(size);
    if (np == 0) return 0;
    kaya_memcpy(np, ptr, b->size);
    kaya_free(ptr);
    return np;
}

size_t kaya_heap_used(void) {
    heap_init();
    if (!g_heap_ok) return 0;
    size_t used = 0;
    for (kaya_heap_block_t *b = g_heap_head; b != 0; b = b->next) {
        if (!b->free && b->magic == KAYA_HEAP_MAGIC) used += b->size;
    }
    return used;
}

size_t kaya_heap_total(void) {
    heap_init();
    if (!g_heap_ok || g_heap_base == 0) return 0;
    return (size_t)(g_heap_end - g_heap_base);
}

int kaya_heap_blocks(void) {
    heap_init();
    if (!g_heap_ok) return 0;
    int n = 0;
    for (kaya_heap_block_t *b = g_heap_head; b != 0; b = b->next) n++;
    return n;
}

int kaya_heap_trim(void) {
    heap_init();
    if (!g_heap_ok || g_heap_base == 0) return -1;

    /* Son blok bos degilse yapacak bir sey yok. */
    if (g_heap_tail == 0 || !g_heap_tail->free) return 0;

    uint32_t tail_addr = (uint32_t)(uintptr_t)g_heap_tail;
    uint32_t trailing = (uint32_t)(uintptr_t)g_heap_end - tail_addr;
    if (trailing < KAYA_HEAP_TRIM_MIN) return 0;

    if (kaya_brk(tail_addr) < 0) return -1;

    /* Son blok artik heap'in parcasi degil; listeden cikar. */
    kaya_heap_block_t *prev = 0;
    for (kaya_heap_block_t *b = g_heap_head; b != 0 && b != g_heap_tail; b = b->next) {
        prev = b;
    }
    if (prev != 0) prev->next = 0;
    else g_heap_head = 0;
    g_heap_tail = prev;
    g_heap_end = (uint8_t *)(uintptr_t)tail_addr;
    return (int)trailing;
}

int kaya_brk(uint32_t new_brk) {
    kaya_brk_t m;
    m.new_brk = new_brk;
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_BRK, &m);
}

void *kaya_mmap(size_t size) {
    kaya_mmap_t m;
    m.size = (uint32_t)size;
    m.flags = KAYA_MAP_ANON;
    int r = kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_MMAP, &m);
    return (r > 0) ? (void *)(uintptr_t)(uint32_t)r : 0;
}

int kaya_munmap(void *addr, size_t size) {
    kaya_munmap_t m;
    m.addr = (uint32_t)(uintptr_t)addr;
    m.size = (uint32_t)size;
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_MUNMAP, &m);
}

int kaya_mem_info(kaya_mem_info_t *out) {
    if (out == 0) return -1;
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_MEM_INFO, out);
}

int kaya_vm_stats(kaya_vm_stats_t *out) {
    if (out == 0) return -1;
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_VM_STATS, out);
}

int kaya_shm_create(const char *name, size_t size) {
    kaya_shm_create_t m;
    m.name = name;
    m.size = (uint32_t)size;
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_SHM_CREATE, &m);
}

int kaya_shm_open(const char *name) {
    kaya_shm_open_t m;
    m.name = name;
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_SHM_OPEN, &m);
}

void *kaya_shm_map(int id) {
    kaya_shm_id_t m;
    m.id = (uint32_t)id;
    int r = kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_SHM_MAP, &m);
    return (r > 0) ? (void *)(uintptr_t)(uint32_t)r : 0;
}

int kaya_shm_unmap(void *addr, size_t size) {
    kaya_shm_unmap_t m;
    m.addr = (uint32_t)(uintptr_t)addr;
    m.size = (uint32_t)size;
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_SHM_UNMAP, &m);
}

int kaya_shm_destroy(int id) {
    kaya_shm_id_t m;
    m.id = (uint32_t)id;
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_SHM_DESTROY, &m);
}

/* --- Baslatma argumanlari ------------------------------------------------ */
static char g_cmdline[KAYA_ARGS_MAX + 1];
static char g_argbuf[KAYA_ARGS_MAX + 1];
static char *g_argv[KAYA_MAX_ARGS];
static int g_argc = -1;
static int g_args_loaded = 0;

static void args_load(void) {
    if (g_args_loaded) return;
    g_args_loaded = 1;

    kaya_args_t m;
    m.buf = g_cmdline;
    m.cap = (int)sizeof(g_cmdline);
    int n = kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_GET_ARGS, &m);
    if (n < 0) g_cmdline[0] = '\0';
    g_cmdline[KAYA_ARGS_MAX] = '\0';

    /* Tokenize a copy so kaya_cmdline() keeps the original text. */
    for (int k = 0; k <= KAYA_ARGS_MAX; k++) g_argbuf[k] = g_cmdline[k];

    g_argc = 0;
    int i = 0;
    while (g_argbuf[i] != '\0' && g_argc < KAYA_MAX_ARGS) {
        while (g_argbuf[i] == ' ' || g_argbuf[i] == '\t') i++;
        if (g_argbuf[i] == '\0') break;
        g_argv[g_argc++] = &g_argbuf[i];
        while (g_argbuf[i] != '\0' && g_argbuf[i] != ' ' && g_argbuf[i] != '\t') i++;
        if (g_argbuf[i] != '\0') g_argbuf[i++] = '\0';
    }
}

const char *kaya_cmdline(void) {
    args_load();
    return g_cmdline;
}

int kaya_argc(void) {
    args_load();
    return g_argc;
}

const char *kaya_argv(int index) {
    args_load();
    if (index < 0 || index >= g_argc) return "";
    return g_argv[index];
}

/* --- Surec ---------------------------------------------------------------- */
int kaya_getpid(void) {
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_GET_PID, (void *)0);
}

int kaya_spawn(const char *path, const char *args) {
    kaya_spawn_t m;
    m.path = path;
    m.args = args;
    return kaya_syscall(KAYA_HANDLE_PROCESS, KAYA_PROC_SPAWN, &m);
}

int kaya_wait(int pid, int *code) {
    kaya_wait_t m;
    m.pid = (uint32_t)pid;
    m.code = code;
    return kaya_syscall(KAYA_HANDLE_PROCESS, KAYA_PROC_WAIT, &m);
}

int kaya_wait_blocking(int pid) {
    for (;;) {
        int code = 0;
        int r = kaya_wait(pid, &code);
        if (r == 1) return code;
        if (r < 0) return r;
        kaya_sleep_ms(10);
    }
}

static int kaya_proc_ctrl(uint32_t command, int pid) {
    struct {
        uint32_t command;
        uint32_t pid;
        uint32_t arg;
    } m;
    m.command = command;
    m.pid = (uint32_t)pid;
    m.arg = 0;
    return kaya_syscall(KAYA_HANDLE_PROCESS, KAYA_PROC_CONTROL, &m);
}

int kaya_kill(int pid) { return kaya_proc_ctrl(1, pid); }
int kaya_suspend(int pid) { return kaya_proc_ctrl(2, pid); }
int kaya_resume(int pid) { return kaya_proc_ctrl(3, pid); }

/* --- Seri teshis logu ---------------------------------------------------- */
int kaya_log(const char *text) {
    if (text == 0) return -1;
    return kaya_syscall(KAYA_HANDLE_CONSOLE, KAYA_CON_SERIAL_LOG, (void *)text);
}

int kaya_logf(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = kaya_vsnprintf(buf, (int)sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(buf) - 1) n = (int)sizeof(buf) - 1;
    if (n > 0) kaya_log(buf);
    return n;
}

/* --- Dosya metaverisi ---------------------------------------------------- */
int kaya_stat(const char *path, kaya_stat_t *out) {
    struct {
        const char *path;
        kaya_stat_t *out;
    } m;
    m.path = path;
    m.out = out;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_STAT, &m);
}

int kaya_readdir(const char *path, int index, kaya_dirent_t *out) {
    struct {
        const char *path;
        int index;
        kaya_dirent_t *out;
    } m;
    m.path = path;
    m.index = index;
    m.out = out;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_LIST, &m);
}

int kaya_mkdir(const char *path) {
    struct {
        const char *path;
    } m;
    m.path = path;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_MKDIR, &m);
}

int kaya_remove(const char *path) {
    struct {
        const char *path;
    } m;
    m.path = path;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_REMOVE, &m);
}

/* --- M8b: kterm.kapp birebir terminal servisleri --- */
int kaya_fs_info(kaya_fs_info_t *out) {
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_INFO, out);
}

uint32_t kaya_uptime_ms(void) {
    return (uint32_t)kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_UPTIME_MS, NULL);
}

int kaya_run_elf(const char *path) {
    struct {
        const char *path;
    } m;
    m.path = path;
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_RUN_ELF, &m);
}

int kaya_power(int cmd, const char *reason) {
    struct {
        int cmd;
        const char *reason;
    } m;
    m.cmd = cmd;
    m.reason = reason;
    return kaya_syscall(KAYA_HANDLE_SYSTEM, KAYA_SYS_POWER, &m);
}

int kaya_audio_info(kaya_audio_info_t *out) {
    struct {
        kaya_audio_info_t *out;
    } m;
    m.out = out;
    return kaya_syscall(KAYA_HANDLE_AUDIO, KAYA_AUDIO_INFO, &m);
}

int kaya_audio_beep(uint32_t freq, uint32_t duration_ms, uint32_t volume_pct) {
    struct {
        uint32_t freq;
        uint32_t duration_ms;
        uint32_t volume_pct;
    } m;
    m.freq = freq;
    m.duration_ms = duration_ms;
    m.volume_pct = volume_pct;
    return kaya_syscall(KAYA_HANDLE_AUDIO, KAYA_AUDIO_BEEP, &m);
}

int kaya_audio_play(const char *path) {
    struct {
        const char *path;
    } m;
    m.path = path;
    return kaya_syscall(KAYA_HANDLE_AUDIO, KAYA_AUDIO_PLAY, &m);
}

int kaya_audio_set_volume(uint32_t master, uint32_t pcm) {
    struct {
        uint32_t master;
        uint32_t pcm;
    } m;
    m.master = master;
    m.pcm = pcm;
    return kaya_syscall(KAYA_HANDLE_AUDIO, KAYA_AUDIO_SET_VOLUME, &m);
}

int kaya_audio_stop(void) {
    int dummy = 0;
    return kaya_syscall(KAYA_HANDLE_AUDIO, KAYA_AUDIO_STOP, &dummy);
}

int kaya_net_socket(int domain, int type, int protocol) {
    struct {
        int domain;
        int type;
        int protocol;
    } m;
    m.domain = domain;
    m.type = type;
    m.protocol = protocol;
    return kaya_syscall(KAYA_HANDLE_NET, KAYA_NET_SOCKET, &m);
}

int kaya_net_connect(int sock, uint32_t ip, uint32_t port) {
    struct {
        int sock;
        uint32_t ip;
        uint32_t port;
    } m;
    m.sock = sock;
    m.ip = ip;
    m.port = port;
    return kaya_syscall(KAYA_HANDLE_NET, KAYA_NET_CONNECT, &m);
}

int kaya_net_send(int sock, const void *buf, int len) {
    struct {
        int sock;
        const void *buf;
        int len;
    } m;
    m.sock = sock;
    m.buf = buf;
    m.len = len;
    return kaya_syscall(KAYA_HANDLE_NET, KAYA_NET_SEND, &m);
}

int kaya_net_recv(int sock, void *buf, int len) {
    struct {
        int sock;
        void *buf;
        int len;
    } m;
    m.sock = sock;
    m.buf = buf;
    m.len = len;
    return kaya_syscall(KAYA_HANDLE_NET, KAYA_NET_RECV, &m);
}

int kaya_net_close(int sock) {
    struct {
        int sock;
    } m;
    m.sock = sock;
    return kaya_syscall(KAYA_HANDLE_NET, KAYA_NET_CLOSE, &m);
}
