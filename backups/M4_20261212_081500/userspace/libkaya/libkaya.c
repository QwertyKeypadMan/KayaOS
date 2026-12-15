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

void *kaya_memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void *kaya_memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) d[i] = (uint8_t)c;
    return dst;
}

/* Freestanding ortamda gcc'nin uretebilecegi libc bagimliliklarini karsila. */
void *memcpy(void *dst, const void *src, size_t n) { return kaya_memcpy(dst, src, n); }
void *memset(void *dst, int c, size_t n) { return kaya_memset(dst, c, n); }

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

int kaya_open(const char *name, int flags) {
    kaya_fs_open_t m;
    m.name = name;
    m.flags = flags;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_OPEN, &m);
}

int kaya_read(int fd, void *buf, int len) {
    kaya_fs_io_t m;
    m.fd = fd;
    m.buffer = (char *)buf;
    m.length = (size_t)len;
    return kaya_syscall(KAYA_HANDLE_RAMFS, KAYA_FS_READ, &m);
}

int kaya_write(int fd, const void *buf, int len) {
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
        out[i] = digits[v & 0xFu];
        v >>= 4;
    }
    out[8] = '\0';
    return out;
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

        if (*p == '%') {
            pos = fmt_putc(buf, cap, pos, '%');
        } else if (*p == 's') {
            const char *s = va_arg(ap, const char *);
            if (s == 0) s = "(null)";
            pos = fmt_puts(buf, cap, pos, s);
        } else if (*p == 'c') {
            char c = (char)va_arg(ap, int);
            pos = fmt_putc(buf, cap, pos, c);
        } else if (*p == 'u') {
            char num[12];
            kaya_utoa((uint32_t)va_arg(ap, unsigned int), num);
            pos = fmt_puts(buf, cap, pos, num);
        } else if (*p == 'd') {
            int v = va_arg(ap, int);
            if (v < 0) {
                pos = fmt_putc(buf, cap, pos, '-');
                char num[12];
                kaya_utoa((uint32_t)(-(int64_t)v), num);
                pos = fmt_puts(buf, cap, pos, num);
            } else {
                char num[12];
                kaya_utoa((uint32_t)v, num);
                pos = fmt_puts(buf, cap, pos, num);
            }
        } else if (*p == 'x' || *p == 'X') {
            char num[9];
            kaya_xtoa((uint32_t)va_arg(ap, unsigned int), num);
            pos = fmt_puts(buf, cap, pos, num);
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
