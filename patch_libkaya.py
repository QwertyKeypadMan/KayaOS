#!/usr/bin/env python3
# libkaya.c duzeltmeleri:
#  1) %x ters basiyordu ("0x1234ABCD" -> "DCBA4321") -- duzeltildi; %x kucuk harf, %X buyuk harf
#  2) printf: genislik / sifir dolgu / sola yasla (%08x, %5d, %-5d, %05d), 'l' ve 'h' uzunluk
#     belirteci, %p, %i
#  3) kaya_read/kaya_write: negatif len artik (size_t) ile 4GB'a donusmuyor
#  4) kaya_memcpy/kaya_memset: GCC dongu->memcpy donusumu (kendi kendini cagirma) kapatildi;
#     memmove / memcmp (zayif sembol) eklendi
#  5) KAYA_HEAP_SIZE 16'nin kati degilse derleme hatasi
import os, sys, shutil
P = sys.argv[1] if len(sys.argv) > 1 else "libkaya.c"
with open(P, encoding="utf-8", newline="") as f: s = f.read()
crlf = "\r\n" in s
if crlf: s = s.replace("\r\n", "\n")
if "fmt_pad_str" in s:
    print("ATLA: libkaya.c zaten duzeltilmis"); sys.exit(0)

def rep(old, new, tag):
    global s
    if s.count(old) != 1:
        print("HATA [%s]: eslesme=%d -> %r" % (tag, s.count(old), old[:60])); sys.exit(1)
    s = s.replace(old, new)

# --- 1) xtoa: dogru sira, ogeye gore minimum basamak ---
rep('''char *kaya_xtoa(uint32_t v, char *out) {
    static const char digits[] = "0123456789ABCDEF";
    for (int i = 0; i < 8; i++) {
        out[i] = digits[v & 0xFu];
        v >>= 4;
    }
    out[8] = '\\0';
    return out;
}''', '''char *kaya_xtoa(uint32_t v, char *out) {
    /* BUYUK harfli, bastaki sifirlar olmadan (0 -> "0"). out en az 9 bayt. */
    static const char digits[] = "0123456789ABCDEF";
    char tmp[8];
    int n = 0;
    do { tmp[n++] = digits[v & 0xFu]; v >>= 4; } while (v != 0 && n < 8);
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    out[n] = '\\0';
    return out;
}''', "xtoa")

# --- 2) vsnprintf: genislik/bayrak/uzunluk ---
a = s.index("int kaya_vsnprintf(char *buf, int cap, const char *fmt, __builtin_va_list ap) {")
b = s.index("    return pos;\n}\n", a) + len("    return pos;\n}\n")
NEWFMT = '''/* Genislik/dolgu uygulayarak bir dizgeyi yazar. is_num: sayi mi (sifir dolgu isaretten sonra gelir). */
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

    for (const char *p = fmt; p != 0 && *p != '\\0'; p++) {
        if (*p != '%') {
            pos = fmt_putc(buf, cap, pos, *p);
            continue;
        }

        p++;
        if (*p == '\\0') break;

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
        if (*p == '\\0') break;

        if (*p == '%') {
            pos = fmt_putc(buf, cap, pos, '%');
        } else if (*p == 's') {
            const char *str = va_arg(ap, const char *);
            if (str == 0) str = "(null)";
            pos = fmt_pad_str(buf, cap, pos, str, width, 0, left, 0);
        } else if (*p == 'c') {
            char one[2];
            one[0] = (char)va_arg(ap, int);
            one[1] = '\\0';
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
            char num[12];
            kaya_xtoa((uint32_t)va_arg(ap, unsigned int), num);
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

    if (pos < cap) buf[pos] = '\\0';
    else buf[cap - 1] = '\\0';
    return pos;
}
'''
s = s[:a] + NEWFMT + s[b:]

# --- 3) negatif uzunluk korumasi ---
rep('''int kaya_read(int fd, void *buf, int len) {
    kaya_fs_io_t m;''', '''int kaya_read(int fd, void *buf, int len) {
    if (len < 0) return -1;
    kaya_fs_io_t m;''', "read")
rep('''int kaya_write(int fd, const void *buf, int len) {
    kaya_fs_io_t m;''', '''int kaya_write(int fd, const void *buf, int len) {
    if (len < 0) return -1;
    kaya_fs_io_t m;''', "write")

# --- 4) memcpy/memset ozyineleme korumasi + memmove/memcmp ---
rep("void *kaya_memcpy(void *dst, const void *src, size_t n) {",
    '__attribute__((optimize("no-tree-loop-distribute-patterns")))\nvoid *kaya_memcpy(void *dst, const void *src, size_t n) {', "memcpy-attr")
rep("void *kaya_memset(void *dst, int c, size_t n) {",
    '__attribute__((optimize("no-tree-loop-distribute-patterns")))\nvoid *kaya_memset(void *dst, int c, size_t n) {', "memset-attr")
rep("void *memset(void *dst, int c, size_t n) { return kaya_memset(dst, c, n); }",
'''void *memset(void *dst, int c, size_t n) { return kaya_memset(dst, c, n); }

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
}''', "memmove")

# --- 5) heap boyutu hizasi ---
rep("static uint8_t g_kaya_heap[KAYA_HEAP_SIZE] __attribute__((aligned(16)));",
    """_Static_assert((KAYA_HEAP_SIZE % 16) == 0, "KAYA_HEAP_SIZE must be a multiple of 16");
static uint8_t g_kaya_heap[KAYA_HEAP_SIZE] __attribute__((aligned(16)));""", "heap-assert")

shutil.copyfile(P, P + ".bak_fix")
with open(P, "w", encoding="utf-8", newline="") as f: f.write(s.replace("\n", "\r\n") if crlf else s)
print("OK:", P)
