#include "kernel/process.h"

extern process_t process_table[MAX_PROCESSES];
extern process_t* current_process;
// src/kernel/process.c (veya ana process dosyan)

#include "kernel/process.h"

// LINKER HATALARINI ÇÖZEN GERÇEK TANIMLAMALAR:
uint64_t g_system_ticks = 0;                  // System tick sayacı
process_t process_table[MAX_PROCESSES];       // Tüm süreçlerin tutulduğu ana tablo
process_t* current_process = NULL;            // O an çalışan süreç

// Süreci Güvenle Sonlandırma (Kill)
int kprocess_kill(uint32_t pid) {
    // Kernel (PID 0) sonlandırılamaz!
    if (pid == 0) return -1;

    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid && process_table[i].state != PROC_STATE_UNUSED) {
            
            // Eğer bağlı bir GUI Penceresi varsa WM'ye bildirim at
            if (process_table[i].associated_win_id != -1) {
                // wm_destroy_window(process_table[i].associated_win_id);
            }

            // Belleğini serbest bırak
            if (process_table[i].stack_base) {
                // kfree(process_table[i].stack_base);
                process_table[i].stack_base = NULL;
            }

            process_table[i].state = PROC_STATE_ZOMBIE;
            
            // Eğer aktif çalışan süreç buysa hemen scheduler'ı çağır
            if (current_process->pid == pid) {
                // process_yield();
            }
            return 0; // Başarılı
        }
    }
    return -2; // PID Bulunamadı
}

// Süreci Askıya Alma (Suspend)
int kprocess_suspend(uint32_t pid) {
    if (pid == 0) return -1; // Kernel dondurulamaz

    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid && process_table[i].state == PROC_STATE_RUNNING || process_table[i].state == PROC_STATE_READY) {
            process_table[i].state = PROC_STATE_SUSPENDED;
            
            if (current_process->pid == pid) {
                // process_yield();
            }
            return 0;
        }
    }
    return -2;
}

// Dondurulmuş Süreci Devam Ettirme (Resume)
int kprocess_resume(uint32_t pid) {
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid && process_table[i].state == PROC_STATE_SUSPENDED) {
            process_table[i].state = PROC_STATE_READY;
            // Scheduler Ready Queue'suna ekle
            return 0;
        }
    }
    return -2;
}

// Öncelik Değiştirme (Change Priority)
int kprocess_set_priority(uint32_t pid, uint32_t new_priority) {
    if (new_priority > 31) return -1; // Sınır kontrolü

    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid && process_table[i].state != PROC_STATE_UNUSED) {
            process_table[i].priority = new_priority;
            return 0;
        }
    }
    return -2;
}