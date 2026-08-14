#include "kernel/taskmanager.h"

// KayaOS Syscall Tanımları
extern int sys_get_process_list(process_info_t* buf, uint32_t max_count);
extern int sys_get_system_stats(system_stats_t* stats);

void taskmanager_init(taskmanager_state_t* state) {
    for (int i = 0; i < MAX_UI_PROCESSES; i++) {
        state->processes[i].info.pid = 0;
        state->processes[i].cpu_usage_percent = 0;
        state->processes[i].last_ticks = 0;
    }
    
    for (int i = 0; i < GRAPH_HISTORY_SIZE; i++) {
        state->cpu_history[i] = 0;
        state->ram_history[i] = 0;
    }
    
    state->history_head = 0;
    state->last_system_ticks = 0;
    state->selected_pid = -1;
    state->search_filter[0] = '\0';
    state->search_len = 0;
    state->sort_col = SORT_BY_PID;
    state->sort_ascending = 1;
    state->show_context_menu = 0;
}

void taskmanager_update_data(taskmanager_state_t* state) {
    system_stats_t sys_stats;
    if (sys_get_system_stats(&sys_stats) < 0) return;
    
    uint64_t delta_sys_ticks = sys_stats.total_system_ticks - state->last_system_ticks;
    if (delta_sys_ticks == 0) delta_sys_ticks = 1; // Sıfıra bölünme koruması
    
    process_info_t raw_list[MAX_UI_PROCESSES];
    int count = sys_get_process_list(raw_list, MAX_UI_PROCESSES);
    if (count < 0) return;
    
    uint32_t total_cpu_percent_sum = 0;
    
    for (int i = 0; i < count; i++) {
        int found = -1;
        
        // Önceki süreç listesinde eşleşen PID'yi bul
        for (uint32_t j = 0; j < state->process_count; j++) {
            if (state->processes[j].info.pid == raw_list[i].pid) {
                found = j;
                break;
            }
        }
        
        uint64_t proc_delta_ticks = 0;
        if (found != -1) {
            if (raw_list[i].total_ticks_used >= state->processes[found].info.total_ticks_used) {
                proc_delta_ticks = raw_list[i].total_ticks_used - state->processes[found].info.total_ticks_used;
            }
        }
        
        // Tamsayı Aritmetiği ile CPU % Hesabı: (Delta Proc / Delta Sys) * 100
        uint32_t cpu_pct = (uint32_t)((proc_delta_ticks * 100) / delta_sys_ticks);
        if (cpu_pct > 100) cpu_pct = 100;
        
        state->processes[i].info = raw_list[i];
        state->processes[i].cpu_usage_percent = cpu_pct;
        total_cpu_percent_sum += cpu_pct;
    }
    
    state->process_count = count;
    state->last_system_ticks = sys_stats.total_system_ticks;
    
    // Toplam RAM Yüzdesi Hesabı
    uint32_t ram_pct = 0;
    if (sys_stats.total_ram_bytes > 0) {
        ram_pct = (uint32_t)((sys_stats.used_ram_bytes * 100) / sys_stats.total_ram_bytes);
    }
    
    // Grafik Tamponunu Güncelle (Dairesel Tampon)
    state->cpu_history[state->history_head] = (total_cpu_percent_sum > 100) ? 100 : total_cpu_percent_sum;
    state->ram_history[state->history_head] = (ram_pct > 100) ? 100 : ram_pct;
    state->history_head = (state->history_head + 1) % GRAPH_HISTORY_SIZE;
    
    // Verileri mevcut sıralama tercihine göre sırala
    taskmanager_sort(state);
}

// Basit Kabarcık Sıralaması (Bubble Sort)
void taskmanager_sort(taskmanager_state_t* state) {
    for (uint32_t i = 0; i < state->process_count - 1; i++) {
        for (uint32_t j = 0; j < state->process_count - i - 1; j++) {
            int swap = 0;
            ui_process_t* a = &state->processes[j];
            ui_process_t* b = &state->processes[j + 1];
            
            switch (state->sort_col) {
                case SORT_BY_PID:      swap = a->info.pid > b->info.pid; break;
                case SORT_BY_CPU:      swap = a->cpu_usage_percent > b->cpu_usage_percent; break;
                case SORT_BY_RAM:      swap = a->info.ram_usage_bytes > b->info.ram_usage_bytes; break;
                case SORT_BY_PRIORITY: swap = a->info.priority > b->info.priority; break;
                default: break;
            }
            
            if (!state->sort_ascending) swap = !swap;
            
            if (swap) {
                ui_process_t temp = *a;
                *a = *b;
                *b = temp;
            }
        }
    }
}