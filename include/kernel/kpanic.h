/* kpanic.c - KayaOS Kernel Panic Handler */

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>

/* Kernel grafik ve string extern'leri */
extern uint32_t graphics_width(void);
extern uint32_t graphics_height(void);
extern void graphics_reset_clip(void);
extern void graphics_fill_rect(int x, int y, int w, int h, uint32_t color);
extern void graphics_swap_buffers(void); /* Varsa backbuffer'i ekrana basar */
extern void kayaos_ft_draw_text(int font_handle, const char *text, int x, int y,
                                uint32_t fg, uint32_t bg, float size);

/* CPU Interrupt'larini kapatma ve Halt */
static inline void kpanic_halt(void) {
    __asm__ volatile ("cli");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

/* Basit internal vsprintf / snprintf yoksa kütüphanenden bağla */
extern int k_vsnprintf(char *buf, size_t size, const char *fmt, va_list args);

void kpanic(const char *fmt, ...) {
    /* 1. Ilk is olarak CPU Interrupt'larini kapat */
    __asm__ volatile ("cli");

    /* 2. Grafik Clipping'i resetle ki tum ekrana yazabilelim */
    graphics_reset_clip();

    uint32_t screen_w = graphics_width();
    uint32_t screen_h = graphics_height();

    /* Catppuccin Red / Koyu Kirmizi Panik Arka Plani (0xFF1E1E2E yerine Kirmizi) */
    uint32_t panic_bg   = 0xFFB42222; /* Koyu Kirmizi */
    uint32_t panic_box  = 0xFF1E1E2E; /* Catppuccin Base (Kutu icin) */
    uint32_t text_white = 0xFFFFFFFF;
    uint32_t text_yellow= 0xFFF9E2AF;

    /* 3. Ekrani Panik Rengiyle Kapla */
    graphics_fill_rect(0, 0, (int)screen_w, (int)screen_h, panic_bg);

    /* 4. Ortada Sık Bir Bilgilendirme Kutusu Ciz */
    int box_w = 700;
    int box_h = 400;
    int box_x = ((int)screen_w - box_w) / 2;
    int box_y = ((int)screen_h - box_h) / 2;

    graphics_fill_rect(box_x, box_y, box_w, box_h, panic_box);

    /* 5. Baslik ve Alt Bilgileri Yazdır */
    int default_font = 0; /* Ana TTF font handle */

    kayaos_ft_draw_text(default_font, "KERNEL PANIC !", 
                        box_x + 30, box_y + 30, 
                        panic_bg, panic_box, 24.0f);

    kayaos_ft_draw_text(default_font, "KayaOS kritik bir hata nedeniyle durduruldu.", 
                        box_x + 30, box_y + 70, 
                        text_white, panic_box, 14.0f);

    /* 6. Hata Mesajini Formatla (va_list) */
    char message_buf[512];
    va_list args;
    va_start(args, fmt);
    k_vsnprintf(message_buf, sizeof(message_buf), fmt, args);
    va_end(args);

    /* Hata Detayini Sarı Renkle Ekrana Bas */
    kayaos_ft_draw_text(default_font, "Sebep:", box_x + 30, box_y + 120, text_yellow, panic_box, 14.0f);
    kayaos_ft_draw_text(default_font, message_buf, box_x + 30, box_y + 145, text_yellow, panic_box, 14.0f);

    /* Sistem Talimati */
    kayaos_ft_draw_text(default_font, "Sistemi yeniden başlatmak için bilgisayarı resetleyin.", 
                        box_x + 30, box_y + box_h - 40, 
                        0xFF89DCEB, panic_box, 12.0f);

    /* 7. Double Buffering kullaniyorsak ekranı guncelle */
    graphics_swap_buffers();

    /* 8. Sonsuz Halt Döngüsüne Gir */
    kpanic_halt();
}