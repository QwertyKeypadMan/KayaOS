; KayaOS - APIC Timer Kesmesi ve Preemptive Scheduler Girisi
; -------------------------------------------------------------------
; Vektor 0x20 tetiklendiginde buraya dallanilir.
; Calisan gorevin tum baglamini (context) stack'e kaydeder,
; C zamanlayicisini (scheduler_tick) cagirir, donen yeni stack pointer'a
; gecerek yeni gorevi baslatir.

[BITS 32]
global isr_timer_entry
extern scheduler_tick
extern lapic_eoi

section .text
isr_timer_entry:
    ; 1. Genel amacli register'lari sakla (EDI, ESI, EBP, ESP, EBX, EDX, ECX, EAX)
    pushad

    ; 2. Segment register'larini 32-bit olarak sakla
    xor eax, eax
    mov ax, ds
    push eax
    mov ax, es
    push eax
    mov ax, fs
    push eax
    mov ax, gs
    push eax

    ; 3. Kernel veri segmentini yukle (0x10)
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; 4. Donanima EOI gonder (Kesme tamamlandi - Henuz kendi yiginimizdayken)
    call lapic_eoi

    ; 5. scheduler_tick(current_esp) cagir
    push esp
    call scheduler_tick
    add esp, 4

    ; 6. Zamanlayicidan donen yeni yigin isaretcisine (ESP) gec!
    mov esp, eax

    ; 7. Segment register'larini geri yukle
    pop eax
    mov gs, ax
    pop eax
    mov fs, ax
    pop eax
    mov es, ax
    pop eax
    mov ds, ax

    ; 8. Genel amacli register'lari geri yukle
    popad

    ; 9. Kesmeden don (Ring 0 veya Ring 3)
    iret
