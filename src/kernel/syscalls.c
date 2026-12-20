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
#include "kernel/shm.h"
#include "kernel/kzip.h"
#include "kernel/kclock.h"
#include "kernel/audio/audio.h"
#include "kernel/driver/audio/ac97.h"
#include "src/kernel/net/socket.h"

/* M8b: kterm.kapp birebir terminal icin cekirdek servisleri. */
extern int run_elf_from_ramfs(const char *filename);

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
extern void graphics_reset_clip(void);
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
/* M8b: kapp uyumluluk katmani icin ses ve ag nesneleri. */
#define HANDLE_AUDIO    ((handle_t)6)
#define HANDLE_NET      ((handle_t)7)

// 1. System Actions (HANDLE_SYSTEM)
#define SYS_ACT_GET_STATS     101
#define SYS_ACT_GET_TIME      102
#define SYS_ACT_SLEEP_MS      103
#define SYS_ACT_GET_ARGS      104   /* M5 */
#define SYS_ACT_GET_PID       105   /* M5 */
#define SYS_ACT_BRK           106   /* M6: program break (heap) */
#define SYS_ACT_MMAP          107   /* M6: anonim mmap */
#define SYS_ACT_MUNMAP        108   /* M6: mmap geri alma */
#define SYS_ACT_MEM_INFO      109   /* M6: bellek yerlesim bilgisi */
/* M7: paylasimli bellek + sanal bellek istatistikleri. */
#define SYS_ACT_SHM_CREATE    110
#define SYS_ACT_SHM_OPEN      111
#define SYS_ACT_SHM_MAP       112
#define SYS_ACT_SHM_UNMAP     113
#define SYS_ACT_SHM_DESTROY   114
#define SYS_ACT_VM_STATS      115
/* M8b: kterm.kapp birebir terminal servisleri. */
#define SYS_ACT_UPTIME_MS     116
#define SYS_ACT_RUN_ELF       117
#define SYS_ACT_POWER         118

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
#define FS_ACT_MKDIR          408   /* M8: dizin olustur */
#define FS_ACT_REMOVE         409   /* M8: dosya/dizin sil */
#define FS_ACT_INFO           410   /* M8b: RAMFS istatistikleri */
#define FS_ACT_UNZIP          411   /* M9: zip'i RAMFS'e cikart */

/* M8b: ses action'lari. */
#define AUDIO_ACT_INFO        601
#define AUDIO_ACT_BEEP        602
#define AUDIO_ACT_PLAY        603
#define AUDIO_ACT_SET_VOLUME  604
#define AUDIO_ACT_STOP        605

/* M8b: nettest icin TCP action'lari. */
#define NET_ACT_SOCKET        701
#define NET_ACT_CONNECT       702
#define NET_ACT_SEND          703
#define NET_ACT_RECV          704
#define NET_ACT_CLOSE         705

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

/* M8: yol tabanli RAMFS islemleri (mkdir/remove). */
typedef struct {
    const char *path;
} sys_msg_fs_path_t;

/* M8b: kterm.kapp birebir terminal mesajlari. */
typedef struct {
    uint32_t used_nodes;
    uint32_t total_nodes;
    uint32_t used_bytes;
    uint32_t total_bytes;
} sys_msg_fs_info_t;

/* M9: filemanager.kapp icin zip cikartma (yol tabanli).
 * zip_path  : RAMFS icindeki .zip dosyasinin tam yolu
 * dest_name : zip'in yaninda olusturulacak klasor adi
 * skipped   : desteklenmeyen girdi sayisi (cikis, NULL olabilir) */
typedef struct {
    const char *zip_path;
    const char *dest_name;
    int *skipped;
} sys_msg_fs_unzip_t;

typedef struct {
    bool present;
    bool playing;
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t nambar;
    uint16_t nabmbar;
    uint32_t sample_rate;
    uint8_t master_volume;
    uint8_t pcm_volume;
    bool vra_supported;
    uint32_t queued_bytes;
    uint32_t total_samples_played;
} sys_msg_audio_info_t;

typedef struct {
    uint32_t freq;
    uint32_t duration_ms;
    uint32_t volume_pct;
} sys_msg_audio_beep_t;

typedef struct {
    const char *path;
} sys_msg_audio_play_t;

typedef struct {
    uint32_t master;
    uint32_t pcm;
} sys_msg_audio_volume_t;

typedef struct {
    sys_msg_audio_info_t *out;
} sys_msg_audio_info_req_t;

typedef struct {
    int domain;
    int type;
    int protocol;
} sys_msg_net_socket_t;

typedef struct {
    int sock;
    uint32_t ip;
    uint32_t port;
} sys_msg_net_connect_t;

typedef struct {
    int sock;
    void *buf;
    int len;
} sys_msg_net_io_t;

typedef struct {
    int sock;
} sys_msg_net_close_t;

typedef struct {
    const char *path;
} sys_msg_run_elf_t;

typedef struct {
    int cmd;
    const char *reason;
} sys_msg_power_t;

/* M6 bellek mesaj yapilari (libkaya.h ile ayni duzen). */
typedef struct {
    uint32_t new_brk;      /* 0 = sorgu */
} sys_msg_brk_t;

typedef struct {
    uint32_t size;
    uint32_t flags;        /* 0 veya anonim */
} sys_msg_mmap_t;

typedef struct {
    uint32_t addr;
    uint32_t size;
} sys_msg_munmap_t;

typedef struct {
    uint32_t heap_start;
    uint32_t heap_brk;
    uint32_t heap_limit;
    uint32_t mmap_top;
    uint32_t mmap_bytes;
    uint32_t user_pages;
} sys_msg_mem_info_t;

/* M7: yeni mesaj yapilari (libkaya.h ile ayni duzen). */
typedef struct {
    const char *name;
    uint32_t size;
} sys_msg_shm_create_t;

typedef struct {
    const char *name;
} sys_msg_shm_open_t;

typedef struct {
    uint32_t id;
} sys_msg_shm_id_t;

typedef struct {
    uint32_t addr;
    uint32_t size;
} sys_msg_shm_unmap_t;

typedef struct {
    uint32_t user_pages;
    uint32_t demand_faults;
    uint32_t demand_pages;
    uint32_t vma_count;
    uint32_t mmap_bytes;
    uint32_t shm_objects;
    uint32_t shm_mappings;
} sys_msg_vm_stats_t;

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

/* M8: dizin olusturma / silme. Basarili: 0, hata: negatif RAMFS kodu. */
static int sys_fs_mkdir(const char *path) {
    if (path == NULL || path[0] == '\0') return -1;
    int node = ramfs_mkdir(0, path);
    return (node >= 0) ? 0 : node;
}

static int sys_fs_remove(const char *path) {
    if (path == NULL || path[0] == '\0') return -1;
    return ramfs_remove(0, path);
}

/* M8b: kterm.kapp birebir terminal icin ek cekirdek servisleri. */
static int sys_fs_info(sys_msg_fs_info_t *out) {
    if (out == NULL) return -1;
    out->used_nodes = (uint32_t)ramfs_used_nodes();
    out->total_nodes = (uint32_t)ramfs_total_nodes();
    out->used_bytes = (uint32_t)ramfs_used_bytes();
    out->total_bytes = (uint32_t)ramfs_total_bytes();
    return 0;
}

/* M9: filemanager.kapp -- .zip dosyasini RAMFS icinde cikartir.
 * zip_path'in bulundugu dizin hedef alinir ve dest_name adinda bir klasor
 * olusturulur (kzip_extract_all_to_ramfs davranisi). Donus: cikarilan
 * dosya sayisi (>=0) veya negatif hata. */
static int sys_fs_unzip(sys_msg_fs_unzip_t *msg) {
    extern void *kmalloc(size_t size);
    extern void kfree(void *ptr);

    if (msg == NULL || msg->zip_path == NULL || msg->dest_name == NULL) return -1;
    if (msg->dest_name[0] == '\0') return -1;

    int znode = ramfs_resolve(ramfs_root(), msg->zip_path);
    if (znode < 0) return -1;
    const ramfs_node_t *zn = ramfs_get(znode);
    if (zn == NULL || zn->type != RAMFS_NODE_FILE) return -1;
    if (zn->size == 0) return -1;

    /* zip'in bulundugu dizini bul (yolun son '/' karakterine kadar). */
    char parent_path[256];
    int last_slash = 0;
    int len = (int)k_strlen(msg->zip_path);
    for (int i = 0; i < len; i++) {
        if (msg->zip_path[i] == '/') last_slash = i;
    }
    if (last_slash <= 0) {
        k_strlcpy(parent_path, "/", sizeof(parent_path));
    } else {
        int n = last_slash;
        if (n >= (int)sizeof(parent_path)) n = (int)sizeof(parent_path) - 1;
        for (int i = 0; i < n; i++) parent_path[i] = msg->zip_path[i];
        parent_path[n] = '\0';
    }
    int parent_node = ramfs_resolve(ramfs_root(), parent_path);
    if (parent_node < 0) parent_node = ramfs_root();

    kzip_archive_t *archive = (kzip_archive_t *)kmalloc(sizeof(kzip_archive_t));
    if (archive == NULL) return -1;

    int entries = kzip_open((const uint8_t *)zn->data, zn->size, archive);
    if (entries < 0) {
        kfree(archive);
        return -2;
    }

    int extracted = kzip_extract_all_to_ramfs(archive, parent_node, msg->dest_name);
    if (msg->skipped != NULL) *msg->skipped = archive->skipped_count;
    kfree(archive);
    return extracted;
}

static int sys_audio_info(sys_msg_audio_info_t *out) {
    if (out == NULL) return -1;
    ac97_info_t info;
    ac97_get_info(&info);
    out->present = info.present;
    out->playing = info.playing;
    out->vendor_id = info.vendor_id;
    out->device_id = info.device_id;
    out->nambar = info.nambar;
    out->nabmbar = info.nabmbar;
    out->sample_rate = info.sample_rate;
    out->master_volume = info.master_volume;
    out->pcm_volume = info.pcm_volume;
    out->vra_supported = info.vra_supported;
    out->queued_bytes = info.queued_bytes;
    out->total_samples_played = info.total_samples_played;
    return 0;
}

static int sys_net_connect(sys_msg_net_connect_t *msg) {
    if (msg == NULL) return -1;
    struct sockaddr_in dest;
    k_memset(&dest, 0, sizeof(dest));
    dest.sin_family = AF_INET;
    dest.sin_port = (uint16_t)(((msg->port & 0xFFu) << 8) | ((msg->port >> 8) & 0xFFu));
    dest.sin_addr.s_addr = msg->ip;
    return k_connect(msg->sock, (struct sockaddr *)&dest, sizeof(dest));
}

static bool sys_power_allowed(void) {
    process_t *p = process_get_current();
    if (p == NULL) return false;
    /* M8b: reboot/halt yalnizca birebir kterm.kapp surecine acik. */
    return k_streq(p->name, "kterm");
}

static int sys_power(sys_msg_power_t *msg) {
    if (msg == NULL) return -1;
    if (!sys_power_allowed()) return -1;
    if (msg->cmd == 1) {
        outb(0x64, 0xFE);
        for (;;) { __asm__ __volatile__("hlt"); }
    }
    if (msg->cmd == 2) {
        extern void kernel_panic(const char *reason);
        /* GUI cizim klibi aktifken panic cagrilirsa ekran yalnizca pencere
         * icerigine boyanir; tam ekran panic icin klibi sifirla. */
        graphics_reset_clip();
        kernel_panic((msg->reason != NULL) ? msg->reason : "Kullanici istegi ile sistem durduruldu.");
        for (;;) { __asm__ __volatile__("cli; hlt"); }
    }
    return -1;
}

/* ==============================================================================
 * M6 -- dinamik kullanici bellegi: brk + anonim mmap
 * ============================================================================== */

#define M6_PAGE_SIZE     4096u
#define M6_PAGE_MASK     (M6_PAGE_SIZE - 1u)
#define M6_PAGE_UP(x)    (((x) + M6_PAGE_MASK) & ~M6_PAGE_MASK)
#define M6_MAP_ANON      0x1u
/* mmap asagi dogru buyur; yiginin (0x0FF00000) uzerinde kalir. */
#define M6_MMAP_FLOOR    0x10000000u

static process_t *m6_current_user(void) {
    process_t *p = process_get_current();
    if (p == NULL || p->page_directory == 0) return NULL;
    return p;
}

static int sys_brk(sys_msg_brk_t *msg) {
    if (msg == NULL) return -1;
    process_t *p = m6_current_user();
    if (p == NULL || p->heap_start == 0 || p->heap_limit == 0) return -1;

    uint32_t old = p->heap_brk;
    uint32_t want = msg->new_brk;
    if (want == 0) return (int)old;
    if (want < p->heap_start || want > p->heap_limit) return -2;

    if (want > old) {
        /* M7: demand paging -- sayfalar simdi haritalanmaz. Ilk erisimde
         * #PF dagitucusu frame ayirip sifirlayarak haritalar. */
    } else if (want < old) {
        uint32_t first = M6_PAGE_UP(want);
        uint32_t last = M6_PAGE_UP(old);
        for (uint32_t page = first; page < last; page += M6_PAGE_SIZE) {
            if (paging_user_page_present(p->page_directory, page)) {
                paging_unmap_user_page(p->page_directory, page);
                if (p->user_pages > 0) p->user_pages--;
            }
        }
    }

    p->heap_brk = want;
    return (int)want;
}

static uint32_t m6_mmap_find_gap(process_t *p, uint32_t bytes) {
    uint32_t cand = p->mmap_top;
    /* vmas azalan adres sirasinda tutulur. */
    for (uint32_t i = 0; i < p->vma_count; i++) {
        const user_vma_t *v = &p->vmas[i];
        if (cand >= v->addr + v->size + bytes) return cand - bytes;
        cand = v->addr;
    }
    if (cand >= M6_MMAP_FLOOR + bytes) return cand - bytes;
    return 0;
}

static int m6_vma_insert(process_t *p, uint32_t addr, uint32_t size) {
    if (p->vma_count >= MAX_USER_VMAS) return -1;
    int idx = 0;
    while (idx < (int)p->vma_count && p->vmas[idx].addr > addr) idx++;
    for (int j = (int)p->vma_count; j > idx; j--) p->vmas[j] = p->vmas[j - 1];
    p->vmas[idx].addr = addr;
    p->vmas[idx].size = size;
    p->vmas[idx].flags = USER_VMA_F_ANON;
    p->vmas[idx].shm_id = 0;
    p->vma_count++;
    return 0;
}

static int m6_vma_remove(process_t *p, uint32_t addr, uint32_t size) {
    for (uint32_t i = 0; i < p->vma_count; i++) {
        if (p->vmas[i].addr == addr && p->vmas[i].size == size &&
            !(p->vmas[i].flags & USER_VMA_F_SHM)) {
            for (uint32_t j = i; j + 1 < p->vma_count; j++) p->vmas[j] = p->vmas[j + 1];
            p->vma_count--;
            return 0;
        }
    }
    return -1;
}

static int sys_mmap(sys_msg_mmap_t *msg) {
    if (msg == NULL) return -1;
    process_t *p = m6_current_user();
    if (p == NULL) return -1;
    if (msg->size == 0 || msg->size > 0x10000000u) return -2;
    if (msg->flags & ~M6_MAP_ANON) return -2;

    uint32_t bytes = M6_PAGE_UP(msg->size);
    uint32_t base = m6_mmap_find_gap(p, bytes);
    if (base == 0) return -3;

    /* M7: yalnizca VMA kaydi; sayfalar ilk erisimde #PF ile haritalanir. */
    if (m6_vma_insert(p, base, bytes) != 0) {
        return -5;
    }

    p->mmap_bytes += bytes;
    return (int)base;
}

static int sys_munmap(sys_msg_munmap_t *msg) {
    if (msg == NULL) return -1;
    process_t *p = m6_current_user();
    if (p == NULL) return -1;
    if (msg->size == 0) return -2;

    uint32_t bytes = M6_PAGE_UP(msg->size);
    if ((msg->addr & M6_PAGE_MASK) != 0) return -2;
    if (m6_vma_remove(p, msg->addr, bytes) != 0) return -3;

    for (uint32_t page = msg->addr; page < msg->addr + bytes; page += M6_PAGE_SIZE) {
        if (paging_user_page_present(p->page_directory, page)) {
            paging_unmap_user_page(p->page_directory, page);
            if (p->user_pages > 0) p->user_pages--;
        }
    }
    if (p->mmap_bytes >= bytes) p->mmap_bytes -= bytes;
    else p->mmap_bytes = 0;
    return 0;
}

static int sys_mem_info(sys_msg_mem_info_t *msg) {
    if (msg == NULL) return -1;
    process_t *p = m6_current_user();
    if (p == NULL) return -1;
    msg->heap_start = p->heap_start;
    msg->heap_brk = p->heap_brk;
    msg->heap_limit = p->heap_limit;
    msg->mmap_top = p->mmap_top;
    msg->mmap_bytes = p->mmap_bytes;
    msg->user_pages = p->user_pages;
    return 0;
}

/* ==============================================================================
 * M7 -- demand paging istatistikleri + paylasimli bellek sistem cagrilari
 * ============================================================================== */

static int sys_vm_stats(sys_msg_vm_stats_t *msg) {
    if (msg == NULL) return -1;
    process_t *p = m6_current_user();
    if (p == NULL) return -1;
    msg->user_pages    = p->user_pages;
    msg->demand_faults = p->demand_faults;
    msg->demand_pages  = p->demand_pages;
    msg->vma_count     = p->vma_count;
    msg->mmap_bytes    = p->mmap_bytes;
    msg->shm_objects   = shm_object_count();
    msg->shm_mappings  = shm_mapping_count();
    return 0;
}

static int sys_shm_create(sys_msg_shm_create_t *msg) {
    if (msg == NULL) return -1;
    return shm_create(msg->name, msg->size);
}

static int sys_shm_open(sys_msg_shm_open_t *msg) {
    if (msg == NULL) return -1;
    return shm_open(msg->name);
}

static int sys_shm_map(sys_msg_shm_id_t *msg) {
    if (msg == NULL) return -1;
    process_t *p = m6_current_user();
    if (p == NULL) return -1;
    return shm_map(p, msg->id);
}

static int sys_shm_unmap(sys_msg_shm_unmap_t *msg) {
    if (msg == NULL) return -1;
    process_t *p = m6_current_user();
    if (p == NULL) return -1;
    return shm_unmap(p, msg->addr, msg->size);
}

static int sys_shm_destroy(sys_msg_shm_id_t *msg) {
    if (msg == NULL) return -1;
    return shm_destroy(msg->id);
}

/* ==============================================================================
 * KAYAOS TEK VE GÜÇLÜ NESNE MESAJ DAĞITICISI: sys_invoke()
 * ============================================================================== */

int sys_invoke(handle_t handle, uint32_t action, void *arg) {
    if (!arg && action != CON_ACT_CLEAR && action != SYS_ACT_GET_PID &&
        action != SYS_ACT_UPTIME_MS) return -EINVAL;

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
            if (action == SYS_ACT_BRK) {
                return sys_brk((sys_msg_brk_t*)arg);
            }
            if (action == SYS_ACT_MMAP) {
                return sys_mmap((sys_msg_mmap_t*)arg);
            }
            if (action == SYS_ACT_MUNMAP) {
                return sys_munmap((sys_msg_munmap_t*)arg);
            }
            if (action == SYS_ACT_MEM_INFO) {
                return sys_mem_info((sys_msg_mem_info_t*)arg);
            }
            if (action == SYS_ACT_VM_STATS) {
                return sys_vm_stats((sys_msg_vm_stats_t*)arg);
            }
            if (action == SYS_ACT_SHM_CREATE) {
                return sys_shm_create((sys_msg_shm_create_t*)arg);
            }
            if (action == SYS_ACT_SHM_OPEN) {
                return sys_shm_open((sys_msg_shm_open_t*)arg);
            }
            if (action == SYS_ACT_SHM_MAP) {
                return sys_shm_map((sys_msg_shm_id_t*)arg);
            }
            if (action == SYS_ACT_SHM_UNMAP) {
                return sys_shm_unmap((sys_msg_shm_unmap_t*)arg);
            }
            if (action == SYS_ACT_SHM_DESTROY) {
                return sys_shm_destroy((sys_msg_shm_id_t*)arg);
            }
            if (action == SYS_ACT_UPTIME_MS) {
                return (int)kclock_ms();
            }
            if (action == SYS_ACT_RUN_ELF) {
                sys_msg_run_elf_t *msg = (sys_msg_run_elf_t*)arg;
                if (msg->path == NULL || msg->path[0] == '\0') return -1;
                return run_elf_from_ramfs(msg->path);
            }
            if (action == SYS_ACT_POWER) {
                return sys_power((sys_msg_power_t*)arg);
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
            if (action == FS_ACT_MKDIR) {
                sys_msg_fs_path_t *msg = (sys_msg_fs_path_t*)arg;
                return sys_fs_mkdir(msg->path);
            }
            if (action == FS_ACT_REMOVE) {
                sys_msg_fs_path_t *msg = (sys_msg_fs_path_t*)arg;
                return sys_fs_remove(msg->path);
            }
            if (action == FS_ACT_INFO) {
                return sys_fs_info((sys_msg_fs_info_t*)arg);
            }
            if (action == FS_ACT_UNZIP) {
                return sys_fs_unzip((sys_msg_fs_unzip_t*)arg);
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
            if (action == WIN_ACT_PNG) {
                kwin_png_t *msg = (kwin_png_t*)arg;
                return kwin_png(msg->win, msg->x, msg->y, msg->asset);
            }
            if (action == WIN_ACT_ROUND) {
                kwin_round_t *msg = (kwin_round_t*)arg;
                return kwin_round(msg->win, msg->x, msg->y, msg->w, msg->h,
                                  msg->radius, msg->color);
            }
            if (action == WIN_ACT_ROUND_ALPHA) {
                kwin_round_t *msg = (kwin_round_t*)arg;
                return kwin_round_alpha(msg->win, msg->x, msg->y, msg->w, msg->h,
                                        msg->radius, msg->color, msg->alpha);
            }
            if (action == WIN_ACT_NOTIFY) {
                return kwin_notify((const char *)arg);
            }
            if (action == WIN_ACT_OPEN_NOTEPAD) {
                return kwin_open_notepad((const char *)arg);
            }
            if (action == WIN_ACT_GET_SIZE) {
                kwin_size_t *msg = (kwin_size_t*)arg;
                return kwin_get_size(msg->win, &msg->w, &msg->h);
            }
            break;

        /* -------------------------------------------------------------
         * 6. SES (AC97) NESNESI -- M8b (kterm.kapp uyumluluk katmani)
         * ------------------------------------------------------------- */
        case HANDLE_AUDIO:
            if (action == AUDIO_ACT_INFO) {
                sys_msg_audio_info_req_t *msg = (sys_msg_audio_info_req_t*)arg;
                return sys_audio_info(msg->out);
            }
            if (action == AUDIO_ACT_BEEP) {
                sys_msg_audio_beep_t *msg = (sys_msg_audio_beep_t*)arg;
                if (!ac97_is_present()) return -1;
                audio_beep(msg->freq, msg->duration_ms, (uint8_t)msg->volume_pct);
                return 0;
            }
            if (action == AUDIO_ACT_PLAY) {
                sys_msg_audio_play_t *msg = (sys_msg_audio_play_t*)arg;
                if (msg->path == NULL || msg->path[0] == '\0') return -1;
                if (!ac97_is_present()) return -1;
                return audio_play_wav_file(msg->path) ? 0 : -1;
            }
            if (action == AUDIO_ACT_SET_VOLUME) {
                sys_msg_audio_volume_t *msg = (sys_msg_audio_volume_t*)arg;
                audio_set_volume((uint8_t)msg->master, (uint8_t)msg->pcm);
                return 0;
            }
            if (action == AUDIO_ACT_STOP) {
                audio_stop();
                return 0;
            }
            break;

        /* -------------------------------------------------------------
         * 7. AG (TCP) NESNESI -- M8b (kterm.kapp nettest)
         * ------------------------------------------------------------- */
        case HANDLE_NET:
            if (action == NET_ACT_SOCKET) {
                sys_msg_net_socket_t *msg = (sys_msg_net_socket_t*)arg;
                return k_socket(msg->domain, msg->type, msg->protocol);
            }
            if (action == NET_ACT_CONNECT) {
                return sys_net_connect((sys_msg_net_connect_t*)arg);
            }
            if (action == NET_ACT_SEND) {
                sys_msg_net_io_t *msg = (sys_msg_net_io_t*)arg;
                return k_send(msg->sock, msg->buf, (size_t)msg->len, 0);
            }
            if (action == NET_ACT_RECV) {
                sys_msg_net_io_t *msg = (sys_msg_net_io_t*)arg;
                return k_recv(msg->sock, msg->buf, (size_t)msg->len, 0);
            }
            if (action == NET_ACT_CLOSE) {
                sys_msg_net_close_t *msg = (sys_msg_net_close_t*)arg;
                return k_close_socket(msg->sock);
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
        /* M8 denemesi: tam yol destegi. Once yalnizca dosya adi
         * kullaniliyordu; bu, /dizin/dosya bicimindeki yollarin kokten
         * aranmasina ve acilamamasina yol aciyordu. ramfs_resolve zaten
         * cok seviyeli yollari destekler. */
        target_name = name;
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

