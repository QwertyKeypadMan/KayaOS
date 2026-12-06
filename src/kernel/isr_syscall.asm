; KayaOS - Syscall Giris Noktasi (int 0x80)
; ---------------------------------------------------------------
; Cagirma kurali (crt0.asm ile birebir eslesir):
;   eax = 1               -> SYS_EXIT, ebx = cikis kodu
;   eax = handle (diger)  -> sys_invoke(handle=eax, action=ebx, arg=(void*)ecx)
;   donus degeri eax'a yazilir (kullanici programi int 0x80'den sonra eax'ta okur)
;
; idt.c'deki syscall_init(), bu vektoru DPL=3 (Ring3'ten cagrilabilir)
; 32-bit interrupt gate olarak 0x80'e baglar.

[BITS 32]
global isr_syscall_entry
extern sys_invoke
extern syscall_do_exit

section .text
isr_syscall_entry:
    pushad                  ; genel amacli registerlari sakla (orijinal eax/ebx/ecx dahil)
                             ; duzen (esp+0..+28): edi,esi,ebp,esp(orig),ebx,edx,ecx,eax

    mov ax, ds
    push eax                ; ds'yi sakla (32-bit'e genisletilerek)

    mov ax, 0x10             ; kernel veri segmenti
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; Bu noktada yigin: [esp]=saved_ds, [esp+4]=edi, ... [esp+32]=orijinal eax
    mov eax, [esp + 32]      ; syscall no / handle
    mov ebx, [esp + 20]      ; action / cikis kodu
    mov ecx, [esp + 28]      ; arg pointer

    cmp eax, 1
    je .do_exit

    push ecx
    push ebx
    push eax
    call sys_invoke
    add esp, 12
    jmp .store_result

.do_exit:
    push ebx
    call syscall_do_exit     ; NORMALDE GERI DONMEZ (sonsuz hlt donguesu)
    add esp, 4
    xor eax, eax              ; (guvenlik icin, teorik olarak buraya hic gelinmemeli)

.store_result:
    mov [esp + 32], eax       ; donus degerini eax slotuna yaz (popad sonrasi
                               ; kullanici programinin eax'ina gececek)

    pop eax                   ; saved_ds'i geri al
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    popad
    iret
