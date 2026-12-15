#ifndef KERNEL_PROCESS_H
#define KERNEL_PROCESS_H

#include <stdint.h>
#include <stddef.h>

#define MAX_PROCESSES        64
#define MAX_PROCESS_NAME_LEN 32
/* M5: kapp calisma zamani -- baslatma komut satiri (argv icin). */
#define MAX_PROCESS_ARGS_LEN 255
/* M6: kullanici sanal bellek -- brk/mmap bolgeleri. */
#define MAX_USER_VMAS        16

/* M7: kullanici yigini ve guard page yerlesimi.
 *   [heap ... 0x0FEBF000)  heap (brk)
 *   [0x0FEBF000, 0x0FEC0000) guard page  <- erisim sureci oldurur
 *   [0x0FEC0000, 0x0FF00000) 256 KB kullanici yigini
 * Guard sayfasi heap limitinin hemen ustunde, yiginin hemen altindadir. */
#define USER_STACK_TOP_ADDR    0x0FF00000u
#define USER_STACK_SIZE        (256u * 1024u)
#define USER_STACK_BOTTOM_ADDR (USER_STACK_TOP_ADDR - USER_STACK_SIZE)
#define USER_STACK_GUARD_ADDR  (USER_STACK_BOTTOM_ADDR - 0x1000u)

/* M7: VMA turleri. */
#define USER_VMA_F_ANON       0x01u   /* brk/mmap anonim bolge */
#define USER_VMA_F_SHARED     0x02u   /* paylasimli shm bolgesi */
#define USER_VMA_F_SHM        0x04u   /* shm_id gecerli */

typedef struct {
    uint32_t addr;   /* bolge baslangici (sayfa hizali) */
    uint32_t size;   /* bayt cinsinden bolge boyu (sayfa hizali) */
    uint32_t flags;  /* USER_VMA_F_* */
    uint32_t shm_id; /* paylasimli bolge icin shm nesnesi (0 = yok) */
} user_vma_t;

/* M7: surec basina paylasimli bellek referanslari. */
#define MAX_PROCESS_SHM      8

typedef struct {
    uint32_t id;
    uint32_t refs;
} user_shm_ref_t;

// Süreç Durumları
typedef enum {
    PROC_STATE_UNUSED = 0,
    PROC_STATE_RUNNING,    // Şu an CPU'da çalışan
    PROC_STATE_READY,      // Çalışmaya hazır (Kuyrukta)
    PROC_STATE_SLEEPING,   // Timer/Sleep bekleyen
    PROC_STATE_WAITING,    // I/O, IPC veya Event bekleyen
    PROC_STATE_SUSPENDED,  // Kullanıcı tarafından dondurulmuş/askıda
    PROC_STATE_ZOMBIE      // Sonlanmış ama temizlenmemiş
} process_state_t;

// Çekirdek İçi Tam PCB (Process Control Block)
typedef struct process {
    uint32_t pid;                       // Süreç ID
    uint32_t ppid;                      // Ebeveyn Süreç ID
    char name[MAX_PROCESS_NAME_LEN];    // Süreç Adı (ör: "terminal.opa")
    process_state_t state;              // Mevcut Durum
    uint32_t priority;                  // Öncelik (0: En Yüksek, 31: En Düşük)
    
    // CPU Accounting (Metrikler)
    uint64_t start_tick;                // Başlatıldığı donanım tick'i
    uint64_t total_ticks_used;          // Başlangıçtan beri harcadığı toplam tick
    
    // Bellek İstatistikleri
    uint32_t page_directory;            // CR3 (Virtual Memory)
    size_t allocated_ram_bytes;         // kmalloc / user alloc ile aldığı RAM
    
    // Thread & GUI Entegrasyonu
    uint32_t thread_count;              // İçerdiği thread sayısı
    int associated_win_id;              // KayaOS Window Manager ID (-1 ise GUI'siz)
    
    // Stack & Context
    uint32_t esp;                       // Kernel Stack Pointer
    uint8_t* stack_base;                // Stack Allocation Base (kfree için)
    uint32_t kernel_stack_top;          // TSS.esp0 için yığın tepesi
    
    uint64_t wake_tick;                 // Uyku bitiş tick'i (SLEEPING için)
    uint32_t time_slice;                // Kalan zaman dilimi (Quantum)

    /* M5: kapp Runtime v2 */
    char args[MAX_PROCESS_ARGS_LEN + 1]; /* "/app.kapp arg1 arg2" */
    int exit_code;                       /* sonlanma kodu (kayit defteri) */

    /* M6: dinamik kullanici bellegi (brk + anonim mmap) */
    uint32_t heap_start;                 /* ilk heap adresi (sayfa hizali) */
    uint32_t heap_brk;                   /* guncel program break */
    uint32_t heap_limit;                 /* heap'in buyuyebilecegi ust sinir */
    uint32_t mmap_top;                   /* anonim mmap ust siniri (asagi buyur) */
    uint32_t mmap_bytes;                 /* aktif mmap bolgelerinin toplami */
    uint32_t user_pages;                 /* bu surece ait haritali sayfa sayisi */
    uint32_t vma_count;
    user_vma_t vmas[MAX_USER_VMAS];

    /* M7: demand paging muhasebesi + paylasimli bellek. */
    uint32_t demand_faults;              /* karsilanan talep sayfa hatasi */
    uint32_t demand_pages;               /* talep uzerine haritalanan sayfa */
    uint32_t shm_ref_count;
    user_shm_ref_t shm_refs[MAX_PROCESS_SHM];

    struct process* next;               // Linked list bağlantısı
} process_t;

// Kullanıcı Alanına (Userland / OPA) Aktarılan Güvenli Snapshot Yapısı
typedef struct {
    uint32_t pid;
    uint32_t ppid;
    char name[MAX_PROCESS_NAME_LEN];
    process_state_t state;
    uint32_t priority;
    
    uint64_t total_ticks_used;          // CPU % hesabı için ham tick verisi
    size_t ram_usage_bytes;             // Harcanan RAM (Bytes)
    
    uint32_t thread_count;
    int win_id;
    uint64_t uptime_ticks;              // Ne kadar süredir açık
} process_info_t;

// Sistem Genel İstatistik Yapısı
typedef struct {
    uint64_t total_system_ticks;        // Sistem açıldığından beri geçen toplam tick
    size_t total_ram_bytes;             // Toplam Fiziksel RAM
    size_t used_ram_bytes;              // Kullanılan Toplam RAM
    uint32_t total_processes;           // Aktif süreç sayısı
} system_stats_t;

/* Preemptive Scheduler & Process API */
void scheduler_init(void);
uint32_t scheduler_tick(uint32_t current_esp);
int process_create_kernel_thread(const char *name, void (*entry_point)(void));
int process_create_user(const char *name, uint32_t entry_point, uint32_t user_stack_top, uint32_t page_directory);
/* M5: argumanlar ve ebeveyn PID, surec READY olmadan once yazilir; boylece
 * yeni surec ilk zamanlamada bos komut satiri gormez. */
int process_create_user_ex(const char *name, uint32_t entry_point, uint32_t user_stack_top,
                           uint32_t page_directory, const char *args, uint32_t ppid,
                           uint32_t heap_start, uint32_t heap_limit);

void process_yield(void);
void process_sleep(uint32_t ms);
void process_exit(int code);

process_t* process_get_current(void);
process_t* process_get(uint32_t pid);
int kprocess_kill(uint32_t pid);
int kprocess_suspend(uint32_t pid);
int kprocess_resume(uint32_t pid);
int kprocess_set_priority(uint32_t pid, uint32_t new_priority);

/* M5: baslatma argumanlari, ebeveyn ve bekleme (wait) API'si. */
void process_set_args(uint32_t pid, const char *cmdline);
void process_set_parent(uint32_t pid, uint32_t ppid);
/* 1 = cocuk bitti (kodu *code'a yazildi), 0 = hala calisiyor,
 * -1 = gecersiz pid, -2 = bilinmeyen/sona ermis kayit yok. */
int kprocess_wait(uint32_t pid, int *code);

#endif