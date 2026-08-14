#ifndef TASKMANAGER_H
#define TASKMANAGER_H

#include <stdint.h>
#include <stddef.h>
#include "kernel/process.h" // process_info_t ve system_stats_t için

#define MAX_UI_PROCESSES    64
#define GRAPH_HISTORY_SIZE  60  // Son 60 saniyelik grafik verisi

// Sütun Sıralama Türleri
typedef enum {
    SORT_BY_PID = 0,
    SORT_BY_NAME,
    SORT_BY_STATE,
    SORT_BY_CPU,
    SORT_BY_RAM,
    SORT_BY_PRIORITY
} sort_column_t;

// Kullanıcı Alanında (OPA) İşlenmiş Süreç Yapısı
typedef struct {
    process_info_t info;
    uint32_t cpu_usage_percent;  // %0 - %100 hesaplanmış değer
    uint64_t last_ticks;         // Bir önceki periyottaki harcanan tick
} ui_process_t;

// Görev Yöneticisi GUI Durumu (State Management)
typedef struct {
    ui_process_t processes[MAX_UI_PROCESSES];
    uint32_t process_count;
    
    // Sistem Geçmiş Grafik Tamponları (Dairesel)
    uint8_t cpu_history[GRAPH_HISTORY_SIZE];
    uint8_t ram_history[GRAPH_HISTORY_SIZE];
    uint32_t history_head;
    
    // Ölçüm Mantığı Değişkenleri
    uint64_t last_system_ticks;
    
    // GUI Etkileşim Durumları
    int selected_pid;            // Seçili süreç (-1 ise seçim yok)
    char search_filter[32];      // Arama filtresi metni
    uint32_t search_len;
    
    sort_column_t sort_col;
    int sort_ascending;          // 1: Küçükten büyüğe, 0: Büyükten küçüğe
    
    // Sağ Tık Bağlam Menüsü (Context Menu)
    int show_context_menu;
    int context_menu_x;
    int context_menu_y;
    int context_target_pid;
} taskmanager_state_t;

void taskmanager_init(taskmanager_state_t* state);
void taskmanager_update_data(taskmanager_state_t* state);
void taskmanager_sort(taskmanager_state_t* state);

#endif