#include "kernel/process.h"
#include "kernel/gdt.h"
#include "kernel/paging.h"
#include "kernel/kstring.h"
#include "kernel/kwin.h"
#include "kernel/shm.h"

extern void *kmalloc(size_t size);
extern void *kmalloc_aligned(size_t size, size_t alignment);
extern void kfree(void *ptr);
extern void kserial_write(const char *s);

#define DEFAULT_TIME_SLICE 10 /* 10 milisaniye (10 tick) kuantum süresi */
#define KERNEL_THREAD_STACK_SIZE 8192 /* 8 KB yığın */

uint64_t g_system_ticks = 0;
process_t process_table[MAX_PROCESSES];
process_t *current_process = NULL;
static uint32_t g_next_pid = 1;

/* M5: cikis kodu kayit defteri. Zombie surec bir sonraki tick'te
 * temizlendigi icin ebeveyn wait() cagrisini kacirabilir; cikis kodu
 * burada ayri tutulur ve wait() tarafindan tuketilir. */
#define EXIT_RECORD_COUNT 32
typedef struct {
    int used;
    uint32_t pid;
    int code;
} exit_record_t;

static exit_record_t g_exit_records[EXIT_RECORD_COUNT];
static int g_exit_record_next = 0;

/* M6: anonim mmap bolgesi asagi dogru buyur. Adresler 0x80000000'in
 * altinda tutulur ki syscall donus degeri (int) negatif gorunmesin. */
#define USER_MMAP_TOP_ADDR 0x70000000u

static void process_record_exit(uint32_t pid, int code) {
    int slot = -1;
    for (int i = 0; i < EXIT_RECORD_COUNT; i++) {
        if (!g_exit_records[i].used) { slot = i; break; }
    }
    if (slot < 0) {
        slot = g_exit_record_next;
        g_exit_record_next = (g_exit_record_next + 1) % EXIT_RECORD_COUNT;
    }
    g_exit_records[slot].used = 1;
    g_exit_records[slot].pid = pid;
    g_exit_records[slot].code = code;
}

/* Su an CR3'e yuklu olan sayfa dizini. scheduler_tick her tick'te
 * gereksiz CR3 yuklememek icin bunu takip eder; PID 0'a donerken
 * cekirdek dizinine geri donmeyi de garanti eder. */
static uint32_t g_active_page_directory = 0;

static void process_reap_zombies(void);

/* Bir surec kapandiginda kaynaklarini GERCEKTEN geri topla. Bu fonksiyon
 * yalnizca o surecin yiginini kullanmayan bir baglamda (bir sonraki
 * scheduler tick'inde) cagrilmalidir; bu yuzden current_process
 * ZOMBIE ise atlanir. */
static void process_reap_zombies(void) {
    for (int i = 1; i < MAX_PROCESSES; i++) {
        process_t *p = &process_table[i];
        if (p->state != PROC_STATE_ZOMBIE || p == current_process) continue;

        /* M7: paylasimli bellek referanslarini birak. Frame'ler shm
         * nesnesinde kalir; adres alani yok edilirken serbest birakilmaz. */
        shm_release_process(p);

        if (p->page_directory != 0 &&
            p->page_directory != paging_kernel_directory_phys()) {
            paging_destroy_address_space(p->page_directory);
        }
        if (p->stack_base != NULL) {
            kfree(p->stack_base);
        }

        /* M3: surec olurken sahip oldugu Ring3 pencerelerini kapat. */
        kwin_close_owner(p->pid);

        p->pid = 0;
        p->state = PROC_STATE_UNUSED;
        p->page_directory = 0;
        p->esp = 0;
        p->stack_base = NULL;
        p->kernel_stack_top = 0;
        p->time_slice = 0;
        p->associated_win_id = -1;
        p->args[0] = '\0';
        p->exit_code = 0;
        p->heap_start = 0;
        p->heap_brk = 0;
        p->heap_limit = 0;
        p->mmap_top = 0;
        p->mmap_bytes = 0;
        p->user_pages = 0;
        p->vma_count = 0;
        p->demand_faults = 0;
        p->demand_pages = 0;
        p->shm_ref_count = 0;
        for (int j = 0; j < MAX_PROCESS_SHM; j++) {
            p->shm_refs[j].id = 0;
            p->shm_refs[j].refs = 0;
        }

        kserial_write("[SCHEDULER] Zombie surec temizlendi (slot ");
        char s[4]; int n = i; int k = 3; s[3] = '\0';
        if (n == 0) s[--k] = '0';
        while (n > 0 && k > 0) { s[--k] = (char)('0' + (n % 10)); n /= 10; }
        kserial_write(&s[k]);
        kserial_write(")\n");
    }
}

/* İş parçacığı bittiğinde güvenle kapanmasını sağlayan sarmalayıcı */
static void thread_exit_wrapper(void) {
    process_exit(0);
    while (1) {
        __asm__ __volatile__("hlt");
    }
}

process_t* process_get_current(void) {
    return current_process;
}

process_t* process_get(uint32_t pid) {
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid && process_table[i].state != PROC_STATE_UNUSED) {
            return &process_table[i];
        }
    }
    return NULL;
}

void scheduler_init(void) {
    for (int i = 0; i < MAX_PROCESSES; i++) {
        process_table[i].pid = 0;
        process_table[i].state = PROC_STATE_UNUSED;
        process_table[i].stack_base = NULL;
        process_table[i].kernel_stack_top = 0;
        process_table[i].esp = 0;
        process_table[i].next = NULL;
        process_table[i].args[0] = '\0';
        process_table[i].exit_code = 0;
        process_table[i].heap_start = 0;
        process_table[i].heap_brk = 0;
        process_table[i].heap_limit = 0;
        process_table[i].mmap_top = 0;
        process_table[i].mmap_bytes = 0;
        process_table[i].user_pages = 0;
        process_table[i].vma_count = 0;
        process_table[i].demand_faults = 0;
        process_table[i].demand_pages = 0;
        process_table[i].shm_ref_count = 0;
        for (int j = 0; j < MAX_PROCESS_SHM; j++) {
            process_table[i].shm_refs[j].id = 0;
            process_table[i].shm_refs[j].refs = 0;
        }
    }

    /* PID 0: Şu an çalışan ana Çekirdek & GUI döngüsü */
    process_table[0].pid = 0;
    process_table[0].ppid = 0;
    k_strlcpy(process_table[0].name, "Kernel_GUI", MAX_PROCESS_NAME_LEN);
    process_table[0].state = PROC_STATE_RUNNING;
    process_table[0].priority = 0;
    process_table[0].time_slice = DEFAULT_TIME_SLICE;
    process_table[0].start_tick = 0;
    process_table[0].total_ticks_used = 0;
    process_table[0].page_directory = paging_kernel_directory_phys();
    process_table[0].kernel_stack_top = gdt_get_syscall_stack_top();
    process_table[0].associated_win_id = -1;
    process_table[0].args[0] = '\0';
    process_table[0].exit_code = 0;
    process_table[0].heap_start = 0;
    process_table[0].heap_brk = 0;
    process_table[0].heap_limit = 0;
    process_table[0].mmap_top = 0;
    process_table[0].mmap_bytes = 0;
    process_table[0].user_pages = 0;
    process_table[0].vma_count = 0;
    process_table[0].demand_faults = 0;
    process_table[0].demand_pages = 0;
    process_table[0].shm_ref_count = 0;
    for (int j = 0; j < MAX_PROCESS_SHM; j++) {
        process_table[0].shm_refs[j].id = 0;
        process_table[0].shm_refs[j].refs = 0;
    }

    current_process = &process_table[0];
    g_active_page_directory = paging_kernel_directory_phys();

    kserial_write("[SCHEDULER] Preemptive Scheduler baslatildi. PID 0 (Kernel_GUI)\n");
}

/* APIC Timer kesmesi (0x20) tarafından her 1ms'de bir çağrılır */
uint32_t scheduler_tick(uint32_t current_esp) {
    g_system_ticks++;

    if (current_process == NULL) {
        return current_esp;
    }

    /* 0. Onceki tick'lerde ZOMBIE kalan sureclerin adres alanlarini ve
     * yiginlarini geri topla. current_process'e dokunmuyoruz: onun
     * yigini hala bu interrupt tarafindan kullaniliyor olabilir. */
    process_reap_zombies();

    /* 1. Uyuyan süreçleri kontrol et ve uyandır */
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].state == PROC_STATE_SLEEPING) {
            if (g_system_ticks >= process_table[i].wake_tick) {
                process_table[i].state = PROC_STATE_READY;
            }
        }
    }

    current_process->total_ticks_used++;

    /* 2. Aktif sürecin zaman dilimini (Quantum) kontrol et */
    if (current_process->state == PROC_STATE_RUNNING) {
        if (current_process->time_slice > 0) {
            current_process->time_slice--;
            if (current_process->time_slice > 0) {
                return current_esp; /* Henüz kuantumu dolmadı, devam et */
            }
        }
        current_process->state = PROC_STATE_READY;
        current_process->time_slice = DEFAULT_TIME_SLICE;
    }

    /* Mevcut sürecin yığın durumunu sakla */
    current_process->esp = current_esp;

    /* 3. Sıradaki READY süreci seç (Round-Robin) */
    int current_idx = 0;
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (&process_table[i] == current_process) {
            current_idx = i;
            break;
        }
    }

    int next_idx = -1;
    for (int i = 1; i <= MAX_PROCESSES; i++) {
        int idx = (current_idx + i) % MAX_PROCESSES;
        if (process_table[idx].state == PROC_STATE_READY) {
            next_idx = idx;
            break;
        }
    }

    if (next_idx == -1) {
        /* Başka hazır süreç yoksa ve mevcut süreç hala READY ise devam et */
        if (current_process->state == PROC_STATE_READY) {
            current_process->state = PROC_STATE_RUNNING;
            return current_esp;
        }
        /* Aksi halde PID 0 (Kernel_GUI)'e dön */
        next_idx = 0;
    }

    process_t *next_proc = &process_table[next_idx];
    next_proc->state = PROC_STATE_RUNNING;
    next_proc->time_slice = DEFAULT_TIME_SLICE;
    current_process = next_proc;

    /* 4. Sayfa dizini (CR3) degisimi: PID 0'a donerken cekirdek
     * dizinini GERI YUKLEMEK de dahil, her zaman hedef dizini yukle.
     * (Eski kod yalnizca kullanici dizinlerine gecerken CR3
     * degistiriyordu; bu yuzden GUI, son kullanici surecinin adres
     * alaniyla calismaya devam ediyordu.) */
    uint32_t next_dir = (next_proc->page_directory != 0)
        ? next_proc->page_directory
        : paging_kernel_directory_phys();
    if (next_dir != g_active_page_directory) {
        paging_switch_directory(next_dir);
        g_active_page_directory = next_dir;
    }

    /* 5. TSS esp0 (Ring3'ten Ring0'a dönüş stack'i) güncelle */
    if (next_proc->kernel_stack_top != 0) {
        tss_set_kernel_stack(next_proc->kernel_stack_top);
    }

    return next_proc->esp;
}

int process_create_kernel_thread(const char *name, void (*entry_point)(void)) {
    int slot = -1;
    for (int i = 1; i < MAX_PROCESSES; i++) {
        if (process_table[i].state == PROC_STATE_UNUSED) {
            slot = i;
            break;
        }
    }

    if (slot == -1) return -1; /* Tablo dolu */

    uint8_t *stack = (uint8_t *)kmalloc_aligned(KERNEL_THREAD_STACK_SIZE, 16);
    if (!stack) return -2;

    k_memset(stack, 0, KERNEL_THREAD_STACK_SIZE);
    uint32_t stack_top = (uint32_t)(stack + KERNEL_THREAD_STACK_SIZE);

    /*
     * Sahte kesme çerçevesi oluştur:
     * isr_timer.asm'in beklediği ters sıra:
     * [EFLAGS] [CS] [EIP] [EAX..EDI (pushad: 8 dwords)] [DS, ES, FS, GS (4 dwords)]
     */
    uint32_t *sp = (uint32_t *)stack_top;

    /* Eğer fonksiyon dönerse thread_exit_wrapper'a gitsin */
    *(--sp) = (uint32_t)thread_exit_wrapper;

    /* iret donanım çerçevesi */
    *(--sp) = 0x0202;                /* EFLAGS (IF=1, Reserved Bit 1=1) */
    *(--sp) = 0x08;                  /* CS (Kernel Code Segment) */
    *(--sp) = (uint32_t)entry_point; /* EIP (Başlangıç adresi) */

    /* pushad çerçevesi (8 dwords: EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI) */
    for (int i = 0; i < 8; i++) {
        *(--sp) = 0;
    }

    /* Segmentler: DS, ES, FS, GS (0x10 = Kernel Data Segment) */
    *(--sp) = 0x10; /* DS */
    *(--sp) = 0x10; /* ES */
    *(--sp) = 0x10; /* FS */
    *(--sp) = 0x10; /* GS */

    process_t *proc = &process_table[slot];
    proc->pid = g_next_pid++;
    proc->ppid = 0;
    k_strlcpy(proc->name, (name != NULL) ? name : "kthread", MAX_PROCESS_NAME_LEN);
    proc->state = PROC_STATE_READY;
    proc->priority = 0;
    proc->time_slice = DEFAULT_TIME_SLICE;
    proc->start_tick = g_system_ticks;
    proc->total_ticks_used = 0;
    proc->page_directory = paging_kernel_directory_phys();
    proc->stack_base = stack;
    proc->kernel_stack_top = stack_top;
    proc->esp = (uint32_t)sp;
    proc->associated_win_id = -1;
    proc->args[0] = '\0';
    proc->exit_code = 0;
    proc->heap_start = 0;
    proc->heap_brk = 0;
    proc->heap_limit = 0;
    proc->mmap_top = 0;
    proc->mmap_bytes = 0;
    proc->user_pages = 0;
    proc->vma_count = 0;
    proc->demand_faults = 0;
    proc->demand_pages = 0;
    proc->shm_ref_count = 0;
    for (int j = 0; j < MAX_PROCESS_SHM; j++) {
        proc->shm_refs[j].id = 0;
        proc->shm_refs[j].refs = 0;
    }

    kserial_write("[SCHEDULER] Yeni Kernel Thread olusturuldu: ");
    kserial_write(proc->name);
    kserial_write("\n");

    return (int)proc->pid;
}

int process_create_user_ex(const char *name, uint32_t entry_point,
                           uint32_t user_stack_top, uint32_t page_directory,
                           const char *args, uint32_t ppid,
                           uint32_t heap_start, uint32_t heap_limit) {
    if (entry_point == 0 || page_directory == 0) return -1;

    int slot = -1;
    for (int i = 1; i < MAX_PROCESSES; i++) {
        if (process_table[i].state == PROC_STATE_UNUSED) {
            slot = i;
            break;
        }
    }
    if (slot == -1) return -2;

    uint8_t *stack = (uint8_t *)kmalloc_aligned(KERNEL_THREAD_STACK_SIZE, 16);
    if (!stack) return -3;

    k_memset(stack, 0, KERNEL_THREAD_STACK_SIZE);
    uint32_t stack_top = (uint32_t)(stack + KERNEL_THREAD_STACK_SIZE) & ~0xFu;

    /* isr_timer.asm'in bekledigi cerceveyi kur. Bu surec ilk kez
     * secildiginde scheduler_tick esp'sini dondurecek, isr_timer
     * segmentleri/pushad'i geri yukleyip iret ile Ring3'e inecek. */
    uint32_t *sp = (uint32_t *)stack_top;

    /* iret donanim cercevesi (Ring3'e donus oldugu icin SS:ESP de var):
     * push sirasi: SS, ESP, EFLAGS, CS, EIP  ->  bellek: EIP en altta */
    *(--sp) = 0x23;                 /* SS  : user data, RPL=3 */
    *(--sp) = user_stack_top;       /* ESP : kullanici yigin tepesi */
    *(--sp) = 0x0202;               /* EFLAGS: IF=1, rezerve bit=1 */
    *(--sp) = 0x1B;                 /* CS  : user code, RPL=3 */
    *(--sp) = entry_point;          /* EIP : ELF giris noktasi */

    /* pushad cercevesi (8 dword) */
    for (int i = 0; i < 8; i++) *(--sp) = 0;

    /* Segmentler: isr_timer pop sirasi gs, fs, es, ds */
    *(--sp) = 0x23; /* DS */
    *(--sp) = 0x23; /* ES */
    *(--sp) = 0x23; /* FS */
    *(--sp) = 0x23; /* GS */

    process_t *proc = &process_table[slot];
    proc->pid = g_next_pid++;
    proc->ppid = ppid;
    k_strlcpy(proc->name, (name != NULL) ? name : "user", MAX_PROCESS_NAME_LEN);
    proc->priority = 10;
    proc->time_slice = DEFAULT_TIME_SLICE;
    proc->start_tick = g_system_ticks;
    proc->total_ticks_used = 0;
    proc->page_directory = page_directory;
    proc->stack_base = stack;
    proc->kernel_stack_top = stack_top;
    proc->esp = (uint32_t)sp;
    proc->associated_win_id = -1;
    proc->wake_tick = 0;
    proc->thread_count = 1;
    proc->allocated_ram_bytes = 0;
    proc->next = NULL;
    proc->args[0] = '\0';
    if (args != NULL) {
        int i = 0;
        while (args[i] != '\0' && i < MAX_PROCESS_ARGS_LEN) {
            proc->args[i] = args[i];
            i++;
        }
        proc->args[i] = '\0';
    }
    proc->exit_code = 0;
    proc->heap_start = heap_start;
    proc->heap_brk = heap_start;
    proc->heap_limit = heap_limit;
    proc->mmap_top = USER_MMAP_TOP_ADDR;
    proc->mmap_bytes = 0;
    proc->user_pages = 0;
    proc->vma_count = 0;
    proc->demand_faults = 0;
    proc->demand_pages = 0;
    proc->shm_ref_count = 0;
    for (int j = 0; j < MAX_PROCESS_SHM; j++) {
        proc->shm_refs[j].id = 0;
        proc->shm_refs[j].refs = 0;
    }

    kserial_write("[SCHEDULER] Yeni kullanici sureci (Ring3): ");
    kserial_write(proc->name);
    kserial_write("\n");

    /* M5: ancak argumanlar hazir olduktan sonra zamanlanabilir yap. */
    proc->state = PROC_STATE_READY;

    return (int)proc->pid;
}

int process_create_user(const char *name, uint32_t entry_point,
                        uint32_t user_stack_top, uint32_t page_directory) {
    return process_create_user_ex(name, entry_point, user_stack_top,
                                  page_directory, NULL, 0, 0, 0);
}

void process_yield(void) {
    if (current_process != NULL) {
        current_process->time_slice = 0;
    }
    /* Donanımsal veya yazılımsal timer kesmesini tetikle */
    __asm__ __volatile__("int $0x20");
}

void process_sleep(uint32_t ms) {
    if (current_process == NULL) return;

    current_process->wake_tick = g_system_ticks + ms;
    current_process->state = PROC_STATE_SLEEPING;
    process_yield();
}

void process_exit(int code) {
    if (current_process == NULL) return;

    /* PID 0 (Kernel_GUI) kapanamaz */
    if (current_process->pid == 0) {
        while (1) {
            __asm__ __volatile__("hlt");
        }
    }

    /* M3: surec kendi penceresini kapatmadan cikiyorsa temizle. */
    kwin_close_owner(current_process->pid);

    current_process->state = PROC_STATE_ZOMBIE;
    process_record_exit(current_process->pid, code);
    current_process->exit_code = code;
    kserial_write("[SCHEDULER] Surec sonlandi (PID: ");
    char buf[12];
    int i = 11;
    buf[11] = '\0';
    uint32_t p = current_process->pid;
    if (p == 0) {
        kserial_write("0");
    } else {
        while (p > 0 && i > 0) { buf[--i] = (char)('0' + (p % 10)); p /= 10; }
        kserial_write(&buf[i]);
    }

    /* Cikis kodunu da logla: Ring3 uygulamasinin syscall zincirini
     * tamamladigini otomatik testlerde dogrulamak icin kullanilir. */
    kserial_write(", kod: ");
    int32_t exit_code = code;
    if (exit_code < 0) {
        kserial_write("-");
        exit_code = -exit_code;
    }
    {
        char cbuf[12];
        int j = 11;
        cbuf[11] = '\0';
        uint32_t cv = (uint32_t)exit_code;
        if (cv == 0) cbuf[--j] = '0';
        while (cv > 0 && j > 0) { cbuf[--j] = (char)('0' + (cv % 10)); cv /= 10; }
        kserial_write(&cbuf[j]);
    }
    kserial_write(")\n");

    (void)code;
    process_yield();
}

int kprocess_kill(uint32_t pid) {
    if (pid == 0) return -1; /* Kernel sonlandırılamaz */

    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid && process_table[i].state != PROC_STATE_UNUSED) {
            /* Kaynaklari burada serbest BIRAKMA: hedef su an calisiyor
             * olabilir ve yigini bu kesme tarafindan kullaniliyor
             * olabilir. Zombie isaretle; bir sonraki scheduler tick'i
             * process_reap_zombies() ile guvenle temizler. */
            if (process_table[i].state != PROC_STATE_ZOMBIE) {
                process_record_exit(pid, -9);   /* M5: sinyal/oldurme kodu */
            }
            process_table[i].state = PROC_STATE_ZOMBIE;
            if (current_process && current_process->pid == pid) {
                process_yield();
            }
            return 0;
        }
    }
    return -2;
}

int kprocess_suspend(uint32_t pid) {
    if (pid == 0) return -1;

    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid && 
            (process_table[i].state == PROC_STATE_RUNNING || process_table[i].state == PROC_STATE_READY)) {
            process_table[i].state = PROC_STATE_SUSPENDED;
            if (current_process && current_process->pid == pid) {
                process_yield();
            }
            return 0;
        }
    }
    return -2;
}

int kprocess_resume(uint32_t pid) {
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid && process_table[i].state == PROC_STATE_SUSPENDED) {
            process_table[i].state = PROC_STATE_READY;
            return 0;
        }
    }
    return -2;
}

int kprocess_set_priority(uint32_t pid, uint32_t new_priority) {
    if (new_priority > 31) return -1;

    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid && process_table[i].state != PROC_STATE_UNUSED) {
            process_table[i].priority = new_priority;
            return 0;
        }
    }
    return -2;
}

/* ==============================================================================
 * M5 -- kapp Runtime v2 yardimcilari
 * ============================================================================== */

void process_set_args(uint32_t pid, const char *cmdline) {
    process_t *p = process_get(pid);
    if (p == NULL) return;

    int i = 0;
    if (cmdline != NULL) {
        while (cmdline[i] != '\0' && i < MAX_PROCESS_ARGS_LEN) {
            p->args[i] = cmdline[i];
            i++;
        }
    }
    p->args[i] = '\0';
}

void process_set_parent(uint32_t pid, uint32_t ppid) {
    process_t *p = process_get(pid);
    if (p != NULL) p->ppid = ppid;
}

int kprocess_wait(uint32_t pid, int *code) {
    if (pid == 0) return -1;

    /* Once cikis kaydina bak: zombie bir sonraki tick'te silinmis olabilir. */
    for (int i = 0; i < EXIT_RECORD_COUNT; i++) {
        if (g_exit_records[i].used && g_exit_records[i].pid == pid) {
            int c = g_exit_records[i].code;
            g_exit_records[i].used = 0;
            if (code != NULL) *code = c;
            return 1;
        }
    }

    process_t *p = process_get(pid);
    if (p == NULL) return -2;
    if (p->state == PROC_STATE_ZOMBIE) {
        /* Kayit henuz yazilmadiysa (ornegin disaridan oldurme) -1 don. */
        if (code != NULL) *code = p->exit_code;
        return 1;
    }
    return 0;
}

void syscall_do_exit(uint32_t exit_code) {
    process_exit((int)exit_code);
}
