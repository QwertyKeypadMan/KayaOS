#include "kernel/kstring.h"
#include <stdint.h>
#include <stdbool.h>

/* ============================================================================
 * SSE2 DESTEKLİ HIZLI BELLEK OPERASYONLARI
 * ============================================================================ */


void *k_memset(void *dest, int value, size_t count)
{
    uint8_t *bytes = (uint8_t *)dest;
    uint8_t v8 = (uint8_t)value;

    /* 16 Baytlık (128-bit) SSE2 Blok Doldurma */
    if (count >= 16) {
        /* 32-bitlik maske oluştur (Örn: 0xAA -> 0xAAAAAA) */
        uint32_t v32 = (uint32_t)v8 | ((uint32_t)v8 << 8) | ((uint32_t)v8 << 16) | ((uint32_t)v8 << 24);

        /* 
         * Hiç dizi/stack KULLANMADAN doğrudan XMM0 yazmacına yükle:
         * 1. movd   -> v32 değerini XMM0'ın alt 32 bitine atar.
         * 2. pshufd -> Alt 32 biti XMM0'ın 4 parçasına da kopyalar (128-bit doldu).
         */
        __asm__ __volatile__(
            "movd %0, %%xmm0 \n\t"
            "pshufd $0x00, %%xmm0, %%xmm0"
            :
            : "r"(v32)
            : "xmm0"
        );

        size_t blocks = count / 16;
        while (blocks--) {
            __asm__ __volatile__(
                "movdqu %%xmm0, (%0)"
                :
                : "r"(bytes)
                : "memory"
            );
            bytes += 16;
        }
        count %= 16;
    }

    /* Kalan 0-15 bayt arası klasik doldurma */
    while (count--) {
        *bytes++ = v8;
    }

    return dest;
}

void *k_memcpy(void *dest, const void *src, size_t count)
{
    uint8_t *to = (uint8_t *)dest;
    const uint8_t *from = (const uint8_t *)src;

    /* 64 Baytlık Bloklar Halinde SSE2 Kopyalama */
    size_t blocks64 = count / 64;
    while (blocks64--) {
        __asm__ __volatile__(
            "movdqu (%0), %%xmm0 \n\t"
            "movdqu 16(%0), %%xmm1 \n\t"
            "movdqu 32(%0), %%xmm2 \n\t"
            "movdqu 48(%0), %%xmm3 \n\t"
            "movdqu %%xmm0, (%1) \n\t"
            "movdqu %%xmm1, 16(%1) \n\t"
            "movdqu %%xmm2, 32(%1) \n\t"
            "movdqu %%xmm3, 48(%1) \n\t"
            :
            : "r"(from), "r"(to)
            : "xmm0", "xmm1", "xmm2", "xmm3", "memory"
        );
        from += 64;
        to += 64;
    }

    count %= 64;

    /* Kalan 16 Baytlık Bloklar */
    size_t blocks16 = count / 16;
    while (blocks16--) {
        __asm__ __volatile__(
            "movdqu (%0), %%xmm0 \n\t"
            "movdqu %%xmm0, (%1) \n\t"
            :
            : "r"(from), "r"(to)
            : "xmm0", "memory"
        );
        from += 16;
        to += 16;
    }

    count %= 16;

    /* Kalan Baytlar */
    while (count--) {
        *to++ = *from++;
    }

    return dest;
}


void *k_memmove(void *dest, const void *src, size_t count)
{
    uint8_t *to = (uint8_t *)dest;
    const uint8_t *from = (const uint8_t *)src;

    if (to == from || count == 0) {
        return dest;
    }

    /* Örtüşmeyen veya ileriye doğru kopyalama -> Hızlı k_memcpy kullan */
    if (to < from) {
        return k_memcpy(dest, src, count);
    } else {
        /* Geriye doğru kopyalama (Overlapping Memory) */
        to += count;
        from += count;

        /* 16 Baytlık SSE2 Blokları İle Tersten Kopyalama */
        size_t blocks16 = count / 16;
        while (blocks16--) {
            to -= 16;
            from -= 16;
            __asm__ __volatile__(
                "movdqu (%0), %%xmm0 \n\t"
                "movdqu %%xmm0, (%1) \n\t"
                :
                : "r"(from), "r"(to)
                : "xmm0", "memory"
            );
        }

        count %= 16;
        while (count--) {
            *(--to) = *(--from);
        }
    }

    return dest;
}

int k_memcmp(const void *s1, const void *s2, size_t n)
{
    const unsigned char *p1 = (const unsigned char *)s1;
    const unsigned char *p2 = (const unsigned char *)s2;
    for (size_t i = 0; i < n; i++) {
        if (p1[i] != p2[i]) {
            return p1[i] - p2[i];
        }
    }
    return 0;
}

/* ============================================================================
 * SİSTEM VE SÜREÇ BİLGİSİ
 * ============================================================================ */

size_t get_total_system_ram(void) {
    return 128 * 1024 * 1024; 
}

size_t get_used_system_ram(void) {
    return 64 * 1024 * 1024;
}

#include "kernel/process.h"

extern process_t process_table[MAX_PROCESSES];
extern uint64_t g_system_ticks;
extern size_t get_total_system_ram(void);
extern size_t get_used_system_ram(void);

int sys_get_process_list(process_info_t* user_buf, uint32_t max_count) {
    if (!user_buf) return -1;

    uint32_t count = 0;

    for (int i = 0; i < MAX_PROCESSES && count < max_count; i++) {
        if (process_table[i].state != PROC_STATE_UNUSED) {
            
            user_buf[count].pid = process_table[i].pid;
            user_buf[count].ppid = process_table[i].ppid;
            user_buf[count].state = process_table[i].state;
            user_buf[count].priority = process_table[i].priority;
            user_buf[count].total_ticks_used = process_table[i].total_ticks_used;
            user_buf[count].ram_usage_bytes = process_table[i].allocated_ram_bytes;
            user_buf[count].thread_count = process_table[i].thread_count;
            user_buf[count].win_id = process_table[i].associated_win_id;
            user_buf[count].uptime_ticks = g_system_ticks - process_table[i].start_tick;

            for (int j = 0; j < MAX_PROCESS_NAME_LEN; j++) {
                user_buf[count].name[j] = process_table[i].name[j];
                if (process_table[i].name[j] == '\0') break;
            }

            count++;
        }
    }

    return count;
}

int sys_get_system_stats(system_stats_t* stats) {
    if (!stats) return -1;

    stats->total_system_ticks = g_system_ticks;
    stats->total_ram_bytes = get_total_system_ram();
    stats->used_ram_bytes = get_used_system_ram();
    
    uint32_t active_count = 0;
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].state != PROC_STATE_UNUSED) active_count++;
    }
    stats->total_processes = active_count;

    return 0;
}

int sys_process_control(uint32_t command, uint32_t pid, uint32_t arg) {
    switch (command) {
        case 1: return kprocess_kill(pid);
        case 2: return kprocess_suspend(pid);
        case 3: return kprocess_resume(pid);
        case 4: return kprocess_set_priority(pid, arg);
        default: return -1;
    }
}

/* ============================================================================
 * METİN (STRING) FONKSİYONLARI
 * ============================================================================ */

size_t k_strlen(const char *str)
{
    size_t length = 0;
    while (str[length] != '\0') {
        length++;
    }
    return length;
}

int k_strcmp(const char *left, const char *right)
{
    while (*left != '\0' && *left == *right) {
        left++;
        right++;
    }
    return (unsigned char)*left - (unsigned char)*right;
}

int k_strncmp(const char *left, const char *right, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        unsigned char lc = (unsigned char)left[i];
        unsigned char rc = (unsigned char)right[i];
        if (lc != rc || lc == '\0' || rc == '\0') {
            return lc - rc;
        }
    }
    return 0;
}

char *k_strcpy(char *dest, const char *src)
{
    char *start = dest;
    while ((*dest++ = *src++) != '\0') {
    }
    return start;
}

size_t k_strlcpy(char *dest, const char *src, size_t size)
{
    size_t src_length = k_strlen(src);

    if (size != 0) {
        size_t copy_length = src_length;
        if (copy_length >= size) {
            copy_length = size - 1;
        }
        k_memcpy(dest, src, copy_length);
        dest[copy_length] = '\0';
    }

    return src_length;
}

bool k_streq(const char *left, const char *right)
{
    return k_strcmp(left, right) == 0;
}

bool k_isspace(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r';
}

bool k_isalpha(char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

char k_toupper(char ch)
{
    if (ch >= 'a' && ch <= 'z') {
        return (char)(ch - ('a' - 'A'));
    }
    return ch;
}

char *k_strchr(const char *s, int c)
{
    while (*s != (char)c) {
        if (!*s) {
            return NULL;
        }
        s++;
    }
    return (char *)s;
}

char *k_strrchr(const char *s, int c)
{
    char *last = NULL;
    do {
        if (*s == (char)c) {
            last = (char *)s;
        }
    } while (*s++);
    return last;
}

char *k_strstr(const char *haystack, const char *needle)
{
    if (!*needle) {
        return (char *)haystack;
    }
    for (; *haystack; haystack++) {
        if (*haystack == *needle) {
            const char *h = haystack;
            const char *n = needle;
            while (*h && *n && *h == *n) {
                h++;
                n++;
            }
            if (!*n) {
                return (char *)haystack;
            }
        }
    }
    return NULL;
}

/* ============================================================================
 * STATİK KERNEL HEAP ALTYAPISI
 * ============================================================================ */

#define KERNEL_HEAP_SIZE (16 * 1024 * 1024)
static unsigned char kernel_heap[KERNEL_HEAP_SIZE] __attribute__((aligned(16)));
static size_t heap_offset = 0;

void *k_malloc(size_t size)
{
    if (size == 0) return NULL;

    /* Strict 16-byte alignment (Lua ve SSE2 için şart) */
    size = (size + 15) & ~15;

    if (heap_offset + size > KERNEL_HEAP_SIZE) {
        return NULL;
    }

    void *ptr = &kernel_heap[heap_offset];
    heap_offset += size;
    return ptr;
}

void k_free(void *ptr)
{
    (void)ptr;
}

void kfree(void *ptr)
{
    (void)ptr;
}

void *k_realloc_sized(void *ptr, size_t old_size, size_t new_size)
{
    if (!ptr) return k_malloc(new_size);
    if (new_size == 0) return NULL;

    void *new_ptr = k_malloc(new_size);
    if (new_ptr) {
        size_t copy_size = (old_size < new_size) ? old_size : new_size;
        k_memcpy(new_ptr, ptr, copy_size);
    }
    return new_ptr;
}

size_t k_strlcat(char *dest, const char *src, size_t size)
{
    size_t dest_length = k_strlen(dest);
    size_t src_length = k_strlen(src);

    if (dest_length >= size) {
        return size + src_length;
    }

    size_t copy_length = size - dest_length - 1;
    if (copy_length > src_length) {
        copy_length = src_length;
    }

    k_memcpy(dest + dest_length, src, copy_length);
    dest[dest_length + copy_length] = '\0';

    return dest_length + src_length;
}

/* ============================================================================
 * KMALLOC / LUA KÖPRÜLERİ
 * ============================================================================ */

void *kmalloc(size_t size) {
    return k_malloc(size);
}

void* kmalloc_aligned(size_t size, size_t alignment) {
    if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
        return NULL;
    }

    size_t total_size = size + alignment + sizeof(void*);
    void* raw_ptr = kmalloc(total_size);

    if (!raw_ptr) return NULL;

    uintptr_t raw_addr = (uintptr_t)raw_ptr + sizeof(void*);
    uintptr_t aligned_addr = (raw_addr + (alignment - 1)) & ~(alignment - 1);

    ((void**)aligned_addr)[-1] = raw_ptr;

    return (void*)aligned_addr;
}

void *krealloc(void *ptr, size_t size) {
    return k_realloc_sized(ptr, 0, size);
}

void *kayaos_lua_alloc(void *ud, void *ptr, size_t osize, size_t nsize) {
    (void)ud;
    if (nsize == 0) {
        k_free(ptr);
        return NULL;
    }
    return k_realloc_sized(ptr, osize, nsize);
}