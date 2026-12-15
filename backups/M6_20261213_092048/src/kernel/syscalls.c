#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <fcntl.h>   // O_CREAT, O_RDONLY gibi bayraklar için
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdarg.h>
#include "kernel/io.h"
#include <sys/time.h>
#include "kernel/rtc.h"
#include "kernel/process.h"
#include <stdlib.h>
#include <errno.h>

#define OPT_LOG_COM1 0x3F8

// --- RamFS ve Sayfalama Başlık Dosyaları ---
#include "kernel/ramfs.h"
#include "kernel/paging.h"
#include "kernel/kstring.h"
#include "kernel/kwin.h"
#include "kernel/kapp.h"

int _open(const char *name, int flags, ...);
int _read(int file, char *ptr, int len);
int _write(int file, char *ptr, int len);
int _close(int file);
int _lseek(int file, int ptr, int dir);

// --- Terminal Yazdırma Fonksiyonları ---
/* KRITIK DUZELTME: gercek graphics_draw_text() imzasi (graphics.c)
 * (x, y, text, fg, bg, scale) seklinde -- burada yanlis sirada
 * bildirilmisti (text, x, y, color). Bu duzeltilmeden CON_ACT_DRAW_TEXT
 * ve _write() syscall'lari argumanlari yanlis registerlerden okuyup
 * cop veri/cokme uretiyordu. */
extern void graphics_draw_text(int x, int y, const char* text, unsigned int foreground, unsigned int background, int scale);
extern uint32_t paging_identity_map_limit(void);

// --- Terminal Ayarları ---
static int cursor_x = 10;
static int cursor_y = 10;
#define FONT_WIDTH      8
#define FONT_HEIGHT     16
#define SCREEN_WIDTH    800
#define SCREEN_HEIGHT   600
#define TEXT_COLOR      0xFFFFFF

// --- KERNEL HEAP SINIRI ---
#define KERNEL_HEAP_MAX_SIZE (64 * 1024 * 1024)

extern process_t process_table[MAX_PROCESSES];
extern uint64_t g_system_ticks;
extern size_t get_total_system_ram(void);
extern size_t get_used_system_ram(void);

/* ==============================================================================
 * KAYAOS NESNE & MESAJ TABANLI HANDLE TANIMLARI
 * ============================================================================== */

typedef int32_t handle_t;

// Sabit Sistem Handle'ları
#define HANDLE_SYSTEM   ((handle_t)0)  // Sistem Bilgisi ve Saat
#define HANDLE_PROCESS  ((handle_t)1)  // Görev ve Süreç Yöneticisi (çekirdek içi)
#define HANDLE_CONSOLE  ((handle_t)2)  // Ekran Çıktısı ve Terminal
#define HANDLE_RAMFS    ((handle_t)3)  // Sanal Dosya Sistemi
/* int 0x80 ABI'sinde eax==1 SYS_EXIT için ayrılmıştır. Bu yüzden Ring3
 * uygulamaları süreç nesnesine bu takma handle ile erişir; çekirdek
 * aşağıdaki switch'te 1 ve 4'ü aynı işleve yönlendirir. */
#define HANDLE_PROCESS_USER ((handle_t)4)

// 1. System Actions (HANDLE_SYSTEM)
#define SYS_ACT_GET_STATS     101
#define SYS_ACT_GET_TIME      102
#define SYS_ACT_SLEEP_MS      103
#define SYS_ACT_GET_ARGS      104   /* M5 */
#define SYS_ACT_GET_PID       105   /* M5 */

// 2. Process Actions (HANDLE_PROCESS)
#define PROC_ACT_GET_LIST     201
#define PROC_ACT_CONTROL      202
#define PROC_ACT_SPAWN        203   /* M5 */
#define PROC_ACT_WAIT         204   /* M5 */

// 3. Console Actions (HANDLE_CONSOLE)
#define CON_ACT_WRITE_TEXT    301
#define CON_ACT_DRAW_TEXT     302
#define CON_ACT_CLEAR         303
#define CON_ACT_SET_CURSOR    304
#define CON_ACT_PRINT_LINE    305
#define CON_ACT_SERIAL_LOG    306   /* M5 */

// 4. Storage / RamFS Actions (HANDLE_RAMFS)
#define FS_ACT_OPEN           401
#define FS_ACT_READ           402
#define FS_ACT_WRITE          403
#define FS_ACT_SEEK           404
#define FS_ACT_CLOSE          405
#define FS_ACT_STAT           406   /* M5 */
#define FS_ACT_LIST           407   /* M5 */

// Mesaj Paket Yapıları (Yapılandırılmış Argümanlar)
typedef struct {
    process_info_t* user_buf;
    uint32_t max_count;
} sys_msg_proc_list_t;

typedef struct {
    uint32_t command;
    uint32_t pid;
    uint32_t arg;
} sys_msg_proc_ctrl_t;

typedef struct {
    const char* text;
    int x;
    int y;
    unsigned int color;
} sys_msg_draw_text_t;

typedef struct {
    int x;
    int y;
} sys_msg_set_cursor_t;

typedef struct {
    const char* name;
    int flags;
} sys_msg_fs_open_t;

typedef struct {
    int fd;
    char* buffer;
    size_t length;
} sys_msg_fs_io_t;

/* M5 mesaj yapilari (kullanici tarafi libkaya.h ile ayni duzen). */
typedef struct {
    char *buf;
    int cap;
} sys_msg_args_t;

typedef struct {
    const char *path;
    const char *args;
} sys_msg_spawn_t;

typedef struct {
    uint32_t pid;
    int *code;
} sys_msg_wait_t;

typedef struct {
    uint32_t size;
    int type;
    int node;
} sys_msg_stat_t;

typedef struct {
    char name[32];
    int type;
    uint32_t size;
} sys_msg_dirent_t;

typedef struct {
    const char *path;
    sys_msg_stat_t *out;
} sys_msg_fs_stat_t;

typedef struct {
    const char *path;
    int index;
    sys_msg_dirent_t *out;
} sys_msg_fs_list_t;

/* ==============================================================================
 * ESKİ İÇ SİSTEM ÇAĞRILARI (İÇ FONKSİYONLAR)
 * ============================================================================== */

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

/* ==============================================================================
 * M5 -- kapp Runtime v2 sistem cagrisi yardimcilari
 * ============================================================================== */

static int sys_get_args(char *buf, int cap) {
    if (buf == NULL || cap <= 0) return -1;
    process_t *p = process_get_current();
    if (p == NULL) return -1;

    int i = 0;
    while (p->args[i] != '\0' && i < cap - 1) {
        buf[i] = p->args[i];
        i++;
    }
    buf[i] = '\0';
    return i;
}

static int sys_fs_stat(const char *path, sys_msg_stat_t *out) {
    if (path == NULL || out == NULL) return -1;
    int node_id = ramfs_resolve(0, path);
    if (node_id < 0) return node_id;
    const ramfs_node_t *node = ramfs_get(node_id);
    if (node == NULL || !node->used) return -1;

    out->size = (uint32_t)node->size;
    out->type = (int)node->type;
    out->node = node_id;
    return 0;
}

static int sys_fs_list(const char *path, int index, sys_msg_dirent_t *out) {
    if (path == NULL || out == NULL || index < 0) return -1;
    int node_id = ramfs_resolve(0, path);
    if (node_id < 0) return node_id;
    const ramfs_node_t *dir = ramfs_get(node_id);
    if (dir == NULL || !dir->used) return -1;
    if (dir->type != RAMFS_NODE_DIR) return RAMFS_ERR_NOT_DIR;

    int seen = 0;
    for (int child = dir->first_child; child >= 0; ) {
        const ramfs_node_t *node = ramfs_get(child);
        if (node == NULL || !node->used) break;

        /* "." / ".." gibi sentetik girdileri atla (ramfs'de yok ama emniyet). */
        bool dot = (node->name[0] == '.' &&
                    (node->name[1] == '\0' ||
                     (node->name[1] == '.' && node->name[2] == '\0')));
        if (!dot) {
            if (seen == index) {
                int i = 0;
                while (node->name[i] != '\0' && i < (int)sizeof(out->name) - 1) {
                    out->name[i] = node->name[i];
                    i++;
                }
                out->name[i] = '\0';
                out->type = (int)node->type;
                out->size = (uint32_t)node->size;
                return 1;
            }
            seen++;
        }
        child = node->next_sibling;
    }
    return 0;
}

/* ==============================================================================
 * KAYAOS TEK VE GÜÇLÜ NESNE MESAJ DAĞITICISI: sys_invoke()
 * ============================================================================== */

int sys_invoke(handle_t handle, uint32_t action, void *arg) {
    if (!arg && action != CON_ACT_CLEAR && action != SYS_ACT_GET_PID) return -EINVAL;

    switch (handle) {
        /* -------------------------------------------------------------
         * 1. SİSTEM VE ZAMAN NESNESİ
         * ------------------------------------------------------------- */
        case HANDLE_SYSTEM:
            if (action == SYS_ACT_GET_STATS) {
                return sys_get_system_stats((system_stats_t*)arg);
            }
            if (action == SYS_ACT_GET_TIME) {
                return gettimeofday((struct timeval*)arg, NULL);
            }
            if (action == SYS_ACT_SLEEP_MS) {
                uint32_t ms = *(const uint32_t*)arg;
                process_sleep(ms);
                return 0;
            }
            if (action == SYS_ACT_GET_ARGS) {
                sys_msg_args_t *msg = (sys_msg_args_t*)arg;
                return sys_get_args(msg->buf, msg->cap);
            }
            if (action == SYS_ACT_GET_PID) {
                process_t *p = process_get_current();
                return (p != NULL) ? (int)p->pid : -1;
            }
            break;

        /* -------------------------------------------------------------
         * 2. SÜREÇ VE GÖREV YÖNETİCİSİ NESNESİ
         * ------------------------------------------------------------- */
        case HANDLE_PROCESS:
        case HANDLE_PROCESS_USER:
            if (action == PROC_ACT_GET_LIST) {
                sys_msg_proc_list_t *msg = (sys_msg_proc_list_t*)arg;
                return sys_get_process_list(msg->user_buf, msg->max_count);
            }
            if (action == PROC_ACT_CONTROL) {
                sys_msg_proc_ctrl_t *msg = (sys_msg_proc_ctrl_t*)arg;
                return sys_process_control(msg->command, msg->pid, msg->arg);
            }
            if (action == PROC_ACT_SPAWN) {
                sys_msg_spawn_t *msg = (sys_msg_spawn_t*)arg;
                return run_kapp_from_ramfs_args(msg->path, msg->args);
            }
            if (action == PROC_ACT_WAIT) {
                sys_msg_wait_t *msg = (sys_msg_wait_t*)arg;
                return kprocess_wait(msg->pid, msg->code);
            }
            break;

        /* -------------------------------------------------------------
         * 3. KONSOL VE EKRAN ÇIKTI NESNESİ
         * ------------------------------------------------------------- */
        case HANDLE_CONSOLE:
            if (action == CON_ACT_WRITE_TEXT) {
                sys_msg_fs_io_t *msg = (sys_msg_fs_io_t*)arg;
                return _write(1, msg->buffer, msg->length);
            }
            if (action == CON_ACT_DRAW_TEXT) {
                sys_msg_draw_text_t *msg = (sys_msg_draw_text_t*)arg;
                graphics_draw_text(msg->x, msg->y, msg->text, msg->color, 0x000000u, 1);
                return 0;
            }
            if (action == CON_ACT_CLEAR) {
                cursor_x = 10;
                cursor_y = 10;
                return 0;
            }
            if (action == CON_ACT_SET_CURSOR) {
                sys_msg_set_cursor_t *msg = (sys_msg_set_cursor_t*)arg;
                if (msg->x >= 0 && msg->x < SCREEN_WIDTH) cursor_x = msg->x;
                if (msg->y >= 0 && msg->y < SCREEN_HEIGHT) cursor_y = msg->y;
                return 0;
            }
            if (action == CON_ACT_PRINT_LINE) {
                extern void kterm_print_line(const char *text);
                kterm_print_line((const char *)arg);
                return 0;
            }
            if (action == CON_ACT_SERIAL_LOG) {
                extern void kserial_write(const char *s);
                kserial_write((const char *)arg);
                kserial_write("\n");
                return 0;
            }
            break;

        /* -------------------------------------------------------------
         * 4. SANAL DOSYA SİSTEMİ (RAMFS) NESNESİ
         * ------------------------------------------------------------- */
        case HANDLE_RAMFS:
            if (action == FS_ACT_OPEN) {
                sys_msg_fs_open_t *msg = (sys_msg_fs_open_t*)arg;
                return _open(msg->name, msg->flags);
            }
            if (action == FS_ACT_READ) {
                sys_msg_fs_io_t *msg = (sys_msg_fs_io_t*)arg;
                return _read(msg->fd, msg->buffer, msg->length);
            }
            if (action == FS_ACT_WRITE) {
                sys_msg_fs_io_t *msg = (sys_msg_fs_io_t*)arg;
                return _write(msg->fd, msg->buffer, msg->length);
            }
            if (action == FS_ACT_SEEK) {
                int *a = (int*)arg;
                return _lseek(a[0], a[1], a[2]);
            }
            if (action == FS_ACT_CLOSE) {
                int *fd = (int*)arg;
                return _close(*fd);
            }
            if (action == FS_ACT_STAT) {
                sys_msg_fs_stat_t *msg = (sys_msg_fs_stat_t*)arg;
                return sys_fs_stat(msg->path, msg->out);
            }
            if (action == FS_ACT_LIST) {
                sys_msg_fs_list_t *msg = (sys_msg_fs_list_t*)arg;
                return sys_fs_list(msg->path, msg->index, msg->out);
            }
            break;

        /* -------------------------------------------------------------
         * 5. RING3 PENCERE (KWIN) NESNESİ -- M3
         * ------------------------------------------------------------- */
        case HANDLE_WINDOW:
            if (action == WIN_ACT_CREATE) {
                kwin_create_t *msg = (kwin_create_t*)arg;
                return kwin_create(msg->title, msg->width, msg->height);
            }
            if (action == WIN_ACT_DESTROY) {
                kwin_win_t *msg = (kwin_win_t*)arg;
                return kwin_destroy(msg->win);
            }
            if (action == WIN_ACT_SET_TITLE) {
                kwin_title_t *msg = (kwin_title_t*)arg;
                return kwin_set_title(msg->win, msg->title);
            }
            if (action == WIN_ACT_BEGIN) {
                kwin_win_t *msg = (kwin_win_t*)arg;
                return kwin_begin(msg->win);
            }
            if (action == WIN_ACT_RECT) {
                kwin_rect_t *msg = (kwin_rect_t*)arg;
                return kwin_rect(msg->win, msg->x, msg->y,
                                 msg->w, msg->h, msg->color);
            }
            if (action == WIN_ACT_TEXT) {
                kwin_text_t *msg = (kwin_text_t*)arg;
                return kwin_text(msg->win, msg->x, msg->y, msg->text,
                                 msg->color, msg->bg, msg->scale);
            }
            if (action == WIN_ACT_END) {
                kwin_win_t *msg = (kwin_win_t*)arg;
                return kwin_end(msg->win);
            }
            if (action == WIN_ACT_POLL_EVENT) {
                kwin_poll_t *msg = (kwin_poll_t*)arg;
                return kwin_poll(msg->win, msg->event);
            }
            if (action == WIN_ACT_ALIVE) {
                kwin_win_t *msg = (kwin_win_t*)arg;
                return kwin_alive(msg->win);
            }
            if (action == WIN_ACT_PIXELS) {
                kwin_pixels_t *msg = (kwin_pixels_t*)arg;
                return kwin_pixels(msg->win, msg->x, msg->y,
                                   msg->w, msg->h, msg->pixels);
            }
            if (action == WIN_ACT_TEXT_FT) {
                kwin_text_ft_t *msg = (kwin_text_ft_t*)arg;
                return kwin_text_ft(msg->win, msg->x, msg->y, msg->text,
                                    msg->color, msg->bg, msg->size_x10);
            }
            if (action == WIN_ACT_LINE) {
                kwin_line_t *msg = (kwin_line_t*)arg;
                return kwin_line(msg->win, msg->x0, msg->y0,
                                 msg->x1, msg->y1, msg->color);
            }
            if (action == WIN_ACT_TEXT_FT_WIDTH) {
                kwin_text_width_t *msg = (kwin_text_width_t*)arg;
                return kwin_text_ft_width(msg->text, msg->size_x10);
            }
            break;

        default:
            break;
    }

    return -ENOSYS; // Bilinmeyen Handle veya Eylem
}

/* ==============================================================================
 * SERİ PORT VE LOGLAMA
 * ============================================================================== */

void opt_log(const char *s) {
    if (!s) return;
    while (*s) {
        if (*s == '\n') {
            while ((inb(OPT_LOG_COM1 + 5) & 0x20) == 0) { }
            outb(OPT_LOG_COM1, '\r');
        }
        while ((inb(OPT_LOG_COM1 + 5) & 0x20) == 0) { }
        outb(OPT_LOG_COM1, (uint8_t)*s++);
    }
}

int unlink(const char *pathname) {
    (void)pathname;
    errno = ENOSYS;
    return -1;
}

/* ==============================================================================
 * DOSYA TANIMLAYICI (FD) TABLOSU VE POSIX KÖPRÜLERİ
 * ============================================================================== */

typedef struct {
    bool open;
    int node_id;    
    size_t offset;  
} open_file_t;

#define MAX_OPEN_FILES 16
static open_file_t fd_table[MAX_OPEN_FILES];

static int get_free_fd(void) {
    for (int i = 0; i < MAX_OPEN_FILES; i++) {
        if (!fd_table[i].open) return i;
    }
    return -1;
}

int _open(const char *name, int flags, ...) {
    if (!name) return -1;

    const char *target_name = name;
    bool is_tccdefs = false;

    for (const char *p = name; *p; p++) {
        if (p[0]=='t' && p[1]=='c' && p[2]=='c' && p[3]=='d' && 
            p[4]=='e' && p[5]=='f' && p[6]=='s' && p[7]=='.' && p[8]=='h') {
            is_tccdefs = true;
            break;
        }
    }

    if (is_tccdefs) {
        target_name = "tccdefs.h";
    } else {
        const char *last_slash = name;
        for (const char *p = name; *p; p++) {
            if (*p == '/') last_slash = p + 1;
        }
        if (*last_slash != '\0') target_name = last_slash;
    }

    int node_id = ramfs_resolve(0, target_name);

    if (node_id < 0 && is_tccdefs) {
        node_id = ramfs_touch(0, "tccdefs.h");
        if (node_id >= 0) {
            ramfs_node_t *node = (ramfs_node_t *)ramfs_get(node_id);
            if (node) {
                const char *default_tccdefs = 
                    "#ifndef _TCCDEFS_H\n"
                    "#define _TCCDEFS_H\n"
                    "typedef unsigned int size_t;\n"
                    "typedef int ptrdiff_t;\n"
                    "typedef int wchar_t;\n"
                    "typedef int intptr_t;\n"
                    "typedef unsigned int uintptr_t;\n"
                    "#define NULL ((void*)0)\n"
                    "#endif\n";
                
                int len = 0;
                while (default_tccdefs[len]) len++;
                for (int i = 0; i < len; i++) node->data[i] = default_tccdefs[i];
                node->size = len;
                node->type = RAMFS_NODE_FILE;
            }
        }
    }

    if (node_id < 0 && (flags & O_CREAT)) {
        node_id = ramfs_touch(0, target_name);
    }

    if (node_id < 0) return -1;

    /* O_TRUNC: mevcut dosyayi sifirla (yeni olusturulan zaten bos). */
    if (flags & O_TRUNC) {
        ramfs_node_t *tr = (ramfs_node_t *)ramfs_get(node_id);
        if (tr && tr->type == RAMFS_NODE_FILE) {
            tr->size = 0;
            if (tr->data != NULL) tr->data[0] = '\0';
        }
    }

    int fd_slot = get_free_fd();
    if (fd_slot < 0) return -1;

    fd_table[fd_slot].open = true;
    fd_table[fd_slot].node_id = node_id;
    
    const ramfs_node_t *node = ramfs_get(node_id);
    if (node && (flags & O_APPEND)) {
        fd_table[fd_slot].offset = node->size;
    } else {
        fd_table[fd_slot].offset = 0;
    }

    return fd_slot + 3;
}

int _read(int file, char *ptr, int len) {
    if (file < 3) return 0;

    int idx = file - 3;
    if (idx >= MAX_OPEN_FILES || !fd_table[idx].open) return -1;

    int node_id = fd_table[idx].node_id;
    const ramfs_node_t *node = ramfs_get(node_id);
    if (!node || node->type != RAMFS_NODE_FILE) return -1;

    if (len <= 0) return 0;

    size_t available = node->size - fd_table[idx].offset;
    size_t to_read = ((size_t)len < available) ? (size_t)len : available;

    if (to_read <= 0) return 0;

    for (size_t i = 0; i < to_read; i++) {
        ptr[i] = node->data[fd_table[idx].offset + i];
    }

    fd_table[idx].offset += to_read;
    return to_read;
}

static char *empty_environ[] = { NULL };
char **environ = empty_environ;

int _write(int file, char *ptr, int len) {
    if (file == 1 || file == 2) {
        for (int i = 0; i < len; i++) {
            if (ptr[i] == '\n') {
                cursor_x = 10;
                cursor_y += FONT_HEIGHT;
                continue;
            }
            if (ptr[i] == '\r') {
                cursor_x = 10;
                continue;
            }

            char temp_str[2] = { ptr[i], '\0' };
            graphics_draw_text(cursor_x, cursor_y, temp_str, TEXT_COLOR, 0x000000u, 1);
            cursor_x += FONT_WIDTH;

            if (cursor_x >= SCREEN_WIDTH - 10) {
                cursor_x = 10;
                cursor_y += FONT_HEIGHT;
            }
            if (cursor_y >= SCREEN_HEIGHT - FONT_HEIGHT) {
                cursor_x = 10;
                cursor_y = 10;
            }
        }
        return len;
    }

    if (file >= 3) {
        int idx = file - 3;
        if (idx >= MAX_OPEN_FILES || !fd_table[idx].open) return -1;

        int node_id = fd_table[idx].node_id;
        ramfs_node_t *node = (ramfs_node_t *)ramfs_get(node_id);
        if (!node || node->type != RAMFS_NODE_FILE) return -1;

        if (fd_table[idx].offset + len > RAMFS_FILE_CAPACITY) return -1; 

        for (int i = 0; i < len; i++) {
            node->data[fd_table[idx].offset + i] = ptr[i];
        }

        fd_table[idx].offset += len;
        if (fd_table[idx].offset > node->size) {
            node->size = fd_table[idx].offset;
        }
        node->data[node->size] = '\0';

        return len;
    }

    return -1;
}

int _lseek(int file, int ptr, int dir) {
    if (file < 3) return 0;

    int idx = file - 3;
    if (idx >= MAX_OPEN_FILES || !fd_table[idx].open) return -1;

    int node_id = fd_table[idx].node_id;
    const ramfs_node_t *node = ramfs_get(node_id);
    if (!node) return -1;

    int new_offset = fd_table[idx].offset;

    switch (dir) {
        case SEEK_SET: new_offset = ptr; break;
        case SEEK_CUR: new_offset = fd_table[idx].offset + ptr; break;
        case SEEK_END: new_offset = node->size + ptr; break;
        default: return -1;
    }

    if (new_offset < 0 || new_offset > (int)node->size) return -1;

    fd_table[idx].offset = new_offset;
    return new_offset;
}

int _close(int file) {
    if (file < 3) return -1;

    int idx = file - 3;
    if (idx >= MAX_OPEN_FILES || !fd_table[idx].open) return -1;

    fd_table[idx].open = false;
    fd_table[idx].node_id = -1;
    fd_table[idx].offset = 0;
    return 0;
}

caddr_t _sbrk(int incr) {
    extern char _end;
    static char *heap_end = 0;

    if (heap_end == 0) heap_end = &_end;

    uintptr_t current_addr = (uintptr_t)heap_end;
    if (current_addr & 3) {
        heap_end = (char *)((current_addr + 3) & ~3);
    }

    uint32_t mapped_limit = paging_identity_map_limit();
    uint32_t safe_limit = (mapped_limit > (1u * 1024u * 1024u))
        ? (mapped_limit - (1u * 1024u * 1024u))
        : mapped_limit;

    if ((uint32_t)((uintptr_t)heap_end + (uintptr_t)incr) > safe_limit) {
        opt_log("[SYS_SBRK] HATA: Heap, identity-map tavanina ulasti!\n");
        return (caddr_t) -1;
    }

    char *prev_heap = heap_end;
    heap_end += incr;
    return (caddr_t) prev_heap;
}

int _fstat(int file, struct stat *st) {
    if (!st) return -1;

    if (file < 3) {
        st->st_mode = S_IFCHR;
        st->st_size = 0;
        return 0;
    }

    int idx = file - 3;
    if (idx >= MAX_OPEN_FILES || !fd_table[idx].open) return -1;

    int node_id = fd_table[idx].node_id;
    const ramfs_node_t *node = ramfs_get(node_id);
    if (!node) return -1;

    st->st_mode = S_IFREG;
    st->st_size = node->size;
    return 0;
}

int _isatty(int file) {
    return (file == 0 || file == 1 || file == 2) ? 1 : 0;
}

void _exit(int status) {
    (void)status;
    while (1) { __asm__ __volatile__("cli; hlt"); }
}

void kprintf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
}

int _getpid(void) { return 1; }
int _kill(int pid, int sig) { (void)pid; (void)sig; _exit(0); return -1; }

/* Standard Wrappers */
ssize_t write(int file, const void *ptr, size_t len) { return (ssize_t)_write(file, (char *)ptr, (int)len); }
ssize_t read(int file, void *ptr, size_t len) { return (ssize_t)_read(file, (char *)ptr, (int)len); }
int open(const char *name, int flags, ...) { return _open(name, flags); }
int close(int file) { return _close(file); }
off_t lseek(int file, off_t ptr, int dir) { return (off_t)_lseek(file, (int)ptr, dir); }
void *sbrk(ptrdiff_t incr) { return (void *)_sbrk((int)incr); }
int fstat(int file, struct stat *st) { return _fstat(file, st); }
int isatty(int file) { return _isatty(file); }
int getpid(void) { return _getpid(); }
int kill(int pid, int sig) { return _kill(pid, sig); }

int __swrite64(void *cookie, const char *buf, int n) { return _write((int)(uintptr_t)cookie, (char *)buf, n); }
int __sseek64(void *cookie, long long offset, int whence) { (void)cookie; (void)offset; (void)whence; return -1; }

/* TCC MMAP KÖPRÜSÜ */
static void *mmap_common(size_t length) {
    if (length == 0) return (void *)-1;
    void *ptr = malloc(length);
    if (!ptr) return (void *)-1;
    uint8_t *b = (uint8_t *)ptr;
    for (size_t i = 0; i < length; i++) b[i] = 0;
    return ptr;
}

void *mmap(void *addr, size_t length, int prot, int flags, int fd, long offset) { (void)addr;(void)prot;(void)flags;(void)fd;(void)offset; return mmap_common(length); }
void *mmap64(void *addr, size_t length, int prot, int flags, int fd, long long offset) { (void)addr;(void)prot;(void)flags;(void)fd;(void)offset; return mmap_common(length); }
void *__mmap(void *addr, size_t length, int prot, int flags, int fd, long offset) { return mmap(addr, length, prot, flags, fd, offset); }
void *__mmap64(void *addr, size_t length, int prot, int flags, int fd, long long offset) { return mmap64(addr, length, prot, flags, fd, offset); }

int munmap(void *addr, size_t length) { (void)length; if (addr && addr != (void *)-1) free(addr); return 0; }
int mprotect(void *addr, size_t len, int prot) { (void)addr; (void)len; (void)prot; return 0; }

static const uint16_t days_before_month[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
static bool is_leap_year(uint16_t year) { return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0); }

int gettimeofday(struct timeval *tv, void *tz) {
    (void)tz;
    if (!tv) return -1;

    rtc_time_t t;
    rtc_get_time(&t);

    uint16_t full_year = (t.year < 70) ? (uint16_t)(2000 + t.year) : (uint16_t)(1900 + t.year);

    uint32_t days = 0;
    for (uint16_t y = 1970; y < full_year; y++) {
        days += is_leap_year(y) ? 366 : 365;
    }
    days += days_before_month[(t.month >= 1 && t.month <= 12) ? t.month - 1 : 0];
    if (t.month > 2 && is_leap_year(full_year)) days += 1;
    days += (t.day > 0 ? t.day - 1 : 0);

    uint32_t seconds = days * 86400u + (uint32_t)t.hour * 3600u +
                        (uint32_t)t.minute * 60u + (uint32_t)t.second;

    tv->tv_sec = (long)seconds;
    tv->tv_usec = 0;
    return 0;
}

