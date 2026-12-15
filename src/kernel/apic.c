#include <stdint.h>
#include "kernel/io.h"

/* LAPIC Register Offsetleri */
#define LAPIC_TPR            0x080
#define LAPIC_EOI            0x0B0
#define LAPIC_SVR            0x0F0
#define LAPIC_LVT_TIMER      0x320
#define LAPIC_TIMER_ICR      0x380
#define LAPIC_TIMER_CCR      0x390
#define LAPIC_TIMER_DIV      0x3E0

#define APIC_SW_ENABLE       0x100

/* LVT Timer Modları */
#define LVT_TIMER_MASKED     0x10000    /* Kesmeleri sustur (Sadece sayac olarak kullan) */
#define LVT_TIMER_PERIODIC   0x20000    /* Surekli mod */
#define TIMER_INTERRUPT_VEC  0x20       /* Kesme vektoru (Ornegin 32) */

#define DIVIDER_16           0x03


/* Her yere erisebilmesi icin global kalibrasyon degiskenimiz */
uint32_t apic_ticks_per_ms = 0;
volatile uint32_t g_ticks_ms = 0;

extern void kserial_write(const char *s);
static void apic_log_uint(uint32_t v) {
    char buf[11];
    int i = 10; buf[10] = '\0';
    if (v == 0) buf[--i] = '0';
    while (v > 0 && i > 0) { buf[--i] = (char)('0' + (v % 10)); v /= 10; }
    kserial_write(&buf[i]);
}

static void apic_log_hex(uint32_t v) {
    static const char digits[] = "0123456789ABCDEF";
    char buf[11] = "0x00000000";
    for (int i = 0; i < 8; i++) { buf[9 - i] = digits[v & 0xF]; v >>= 4; }
    kserial_write(buf);
}

/* apic.c dosyasının en üstüne ekle */

/* Bazi firmware/GRUB durumlarinda LAPIC taban adresi 0xFEE00000'dan
 * farkli olabilir. Baslangicta IA32_APIC_BASE MSR'inden ogreniyoruz. */
static uint32_t g_lapic_base = 0xFEE00000u;

static inline void lapic_write(uint32_t offset, uint32_t value) {
    *((volatile uint32_t *)(g_lapic_base + offset)) = value;
}

static inline uint32_t lapic_read(uint32_t offset) {
    return *((volatile uint32_t *)(g_lapic_base + offset));
}

void lapic_eoi(void) {
    lapic_write(LAPIC_EOI, 0);
}

/* Eski 8259 PIC'i sustur: Aksi takdirde IRQ 0 (Timer) unmapped haliyle Vektör 8'e (Double Fault) düşer! */
void disable_legacy_pic(void) {
    /* ICW1: Başlatma dizisi */
    outb(0x20, 0x11);
    outb(0xA0, 0x11);
    /* ICW2: Master PIC'i 0x20'ye, Slave'i 0x28'e taşı (İstisnalarla çakışmasın) */
    outb(0x21, 0x20);
    outb(0xA1, 0x28);
    /* ICW3: Cascade bağlantısı */
    outb(0x21, 0x04);
    outb(0xA1, 0x02);
    /* ICW4: 8086 modu */
    outb(0x21, 0x01);
    outb(0xA1, 0x01);
    /* Tüm PIC hatlarını maskele (Tamamen sustur) */
    outb(0x21, 0xFF);
    outb(0xA1, 0xFF);
}

void lapic_init(void) {
    /* IA32_APIC_BASE MSR (0x1B): taban adresi ve global enable biti.
     * APIC bazi platformlarda firmware tarafindan kapatilmis olabilir;
     * bit 11'i set edip TPR'yi sifirliyoruz. */
    uint32_t lo = 0, hi = 0;
    __asm__ __volatile__("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0x1Bu));
    uint32_t base = lo & 0xFFFFF000u;
    if (base != 0) g_lapic_base = base;

    if (!(lo & (1u << 11))) {
        lo |= (1u << 11);
        __asm__ __volatile__("wrmsr" : : "a"(lo), "d"(hi), "c"(0x1Bu));
    }

    kserial_write("[APIC] base=");
    apic_log_hex(g_lapic_base);
    kserial_write(" msr_lo=");
    apic_log_hex(lo);
    kserial_write("\n");

    /* Tum kesme onceliklerine izin ver (TPR=0). */
    lapic_write(LAPIC_TPR, 0);

    /* Spurious Interrupt Vector Register (SVR): Bit 8 = 1 (APIC Yazilimsal Aktif) */
    lapic_write(LAPIC_SVR, APIC_SW_ENABLE | 0xFF);
}

/* PIT Kanal 2'yi kullanarak IRQ tetiklemeden tam 10ms bekleten fonksiyon */
static void pit_wait_10ms(void) {
    /* 
     * PIT'in temel frekansi: 1193180 Hz. 
     * 10 milisaniye beklemek icin: 1193180 / 100 = 11931 (0x2E9B) tick lazim.
     */
    uint16_t count = 11931;

    /* Port 0x61: Hoparlor ve PIT Kanal 2 kontrol portu */
    uint8_t port61 = inb(0x61);
    
    /* Hoparloru kapali (Bit 1 = 0), Timer Gate'i acik (Bit 0 = 1) yapiyoruz */
    outb(0x61, (port61 & 0xFD) | 0x01);

    /* PIT Komutu: Kanal 2, LSB/MSB erisimi, Mod 0 (Geri sayim bitince sinyal ver) */
    outb(0x43, 0xB0);
    
    /* Geri sayim degerini (11931) yolla: Once alt 8 bit, sonra ust 8 bit */
    outb(0x42, (uint8_t)(count & 0xFF));
    outb(0x42, (uint8_t)((count >> 8) & 0xFF));

    /* 
     * Mod 0'da geri sayim bittiginde, Port 0x61'in 5. Biti (0x20) 1 olur. 
     * O bit 1 olana kadar islemciyi dongude bekletiyoruz (Polling).
     */
    while ((inb(0x61) & 0x20) == 0) {
        __asm__ __volatile__("pause");
    }
    
    /* Isimiz bitti, Port 0x61'i eski haline dondur (Temizlik) */
    outb(0x61, port61);
}

void apic_delay_ms(uint32_t ms) {
    if (ms == 0) {
        return;
    }

    /* APIC henuz kalibre edilmediyse veya devre disiysa PIT ile yedek bekleme yapiyoruz */
    if (apic_ticks_per_ms == 0) {
        for (uint32_t i = 0; i < ms / 10; i++) {
            pit_wait_10ms(); /*[cite: 12] */
        }
        return;
    }

    /* Bu fonksiyon LAPIC timer'ini tek-atimlik sayac olarak kullanir.
     * net_init/audio_init gibi acilis adimlarindan cagrildigi icin, periodic
     * scheduler tick yapilandirmasini kalici olarak bozmamak adina mevcut
     * LVT/ICR/DIV durumunu saklayip is bitince aynen geri yukluyoruz. */
    uint32_t saved_lvt = lapic_read(LAPIC_LVT_TIMER);
    uint32_t saved_icr = lapic_read(LAPIC_TIMER_ICR);
    uint32_t saved_div = lapic_read(LAPIC_TIMER_DIV);

    /* 1. Timer'i kesme uretmeyecek (LVT_TIMER_MASKED) moda aliyoruz. */
    lapic_write(LAPIC_LVT_TIMER, LVT_TIMER_MASKED);
    lapic_write(LAPIC_TIMER_DIV, DIVIDER_16);

    /* 2. Toplam milisaniye icin gereken tick sayisini yukleyip sayaci baslatiyoruz. */
    lapic_write(LAPIC_TIMER_ICR, ms * apic_ticks_per_ms);

    /* 3. Sayac sifirlanana kadar islemciyi bekletiyoruz. */
    while (lapic_read(LAPIC_TIMER_CCR) > 0) {
        __asm__ __volatile__("pause");
    }

    /* 4. Onceki timer yapilandirmasini geri yukle (periodic scheduler tick). */
    lapic_write(LAPIC_TIMER_DIV, saved_div);
    lapic_write(LAPIC_LVT_TIMER, saved_lvt);
    lapic_write(LAPIC_TIMER_ICR, saved_icr);
}

/* APIC Timer'i kalibre edip baslatan Ana Fonksiyon */
void apic_timer_init(void) {
    /* 0. Eski 8259 PIC'i tamamen sustur ve APIC'i aktif et */
    disable_legacy_pic();
    lapic_init();

    /* 1. Timer hizini 16'ya bol */
    lapic_write(LAPIC_TIMER_DIV, DIVIDER_16);

    /* 2. Timer'i gecici olarak "Maskeli (Kesmesiz)" moda al. Sadece sayac lazim. */
    lapic_write(LAPIC_LVT_TIMER, LVT_TIMER_MASKED);

    /* 3. Geri sayimi maksimum 32-bit sayidan (0xFFFFFFFF) baslat */
    lapic_write(LAPIC_TIMER_ICR, 0xFFFFFFFF);

    /* 4. PIT yardimiyla tam 10 milisaniye bekle */
    pit_wait_10ms();

    /* 5. 10 milisaniye doldu. Hemen APIC'in anlik degerini oku */
    uint32_t current_count = lapic_read(LAPIC_TIMER_CCR);

    /* 6. APIC Timer'i durdur */
    lapic_write(LAPIC_TIMER_ICR, 0);

    /* 
     * 7. Matematik zamani! Kac tick eksilmis? 
     * Maksimum degerden, okudugumuz degeri cikariyoruz.
     */
    uint32_t ticks_in_10ms = 0xFFFFFFFF - current_count;

    /* 10 milisaniyedeki degeri 10'a bolerek 1 milisaniyelik gercek kalibrasyon degerimizi buluyoruz */
    apic_ticks_per_ms = ticks_in_10ms / 10;

    kserial_write("[APIC] ticks_in_10ms=");
    apic_log_uint(ticks_in_10ms);
    kserial_write(" ticks_per_ms=");
    apic_log_uint(apic_ticks_per_ms);
    kserial_write("\n");

    /* 
     * HARIKA! Artik donanimimizin gercek hizini biliyoruz. 
     * 8. Simdi Timer'i uyanik ve Periodic (Surekli) moda alip 1ms'lik hiziyla atesliyoruz! 
     */
    lapic_write(LAPIC_LVT_TIMER, LVT_TIMER_PERIODIC | TIMER_INTERRUPT_VEC);
    lapic_write(LAPIC_TIMER_ICR, apic_ticks_per_ms);
}