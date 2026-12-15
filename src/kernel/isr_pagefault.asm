; KayaOS - M7 Page Fault (#PF, vector 14) giris noktasi
; ---------------------------------------------------------------
; CPU buraya gelirken yigin su sekildedir (yuksek adresten asagi):
;   [esp+0]  error code
;   [esp+4]  eip
;   [esp+8]  cs
;   [esp+12] eflags
;   [esp+16] user esp   (ring3'ten geldiyse)
;   [esp+20] user ss    (ring3'ten geldiyse)
;
; paging_page_fault_dispatch(error_code, cr2, cs) cagrilir.
;   1 -> sayfa cozuldu; hata kodu atilip iret ile komut yeniden calisir.
;   0 -> geri donulmez (surec olduruldu veya cekirdek panic).

[BITS 32]
global isr_pagefault_entry
extern paging_page_fault_dispatch

section .text
isr_pagefault_entry:
    pushad                      ; eax,ecx,edx,ebx,esp,ebp,esi,edi
    xor eax, eax
    mov ax, ds
    push eax
    mov ax, es
    push eax
    mov ax, fs
    push eax
    mov ax, gs
    push eax

    mov ax, 0x10                ; cekirdek veri segmenti
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; pushad (32) + 4 segment (16) = 48 bayt
    mov eax, [esp + 48]         ; error code
    mov ecx, [esp + 56]         ; cs
    mov edx, cr2                ; hatali sanal adres

    push ecx                    ; 3. arg: cs
    push edx                    ; 2. arg: cr2
    push eax                    ; 1. arg: error code
    call paging_page_fault_dispatch
    add esp, 12

    ; Cozuldu: segmentleri ve registerlari geri yukle.
    pop eax
    mov gs, ax
    pop eax
    mov fs, ax
    pop eax
    mov es, ax
    pop eax
    mov ds, ax

    popad

    add esp, 4                  ; CPU'nun push ettigi error code'u at
    iret
