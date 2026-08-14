; src/kernel/usermode.asm
[BITS 32]

global enter_usermode
global isr_syscall_entry
extern sys_invoke

; -----------------------------------------------------------------------------
; void enter_usermode(uint32_t entry_point, uint32_t user_stack_top);
; -----------------------------------------------------------------------------
enter_usermode:
    mov ecx, [esp + 4]          ; entry_point
    mov edx, [esp + 8]          ; user_stack_top

    ; Data segmentlerini Ring 3 (0x23) olarak ayarla
    mov ax, 0x23
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; IRET Stack Çerçevesi Hazırlığı:
    ; [SS] -> [ESP] -> [EFLAGS] -> [CS] -> [EIP]
    push 0x23                   ; User SS (Data Segment | RPL 3)
    push edx                   ; User ESP
    
    pushfd                      ; Mevcut EFLAGS'ı al
    pop eax
    or eax, 0x200               ; IF (Interrupt Flag) = 1 (Kesmeleri aç)
    push eax                    ; EFLAGS
    
    push 0x1B                   ; User CS (Code Segment | RPL 3)
    push ecx                    ; User EIP (Atlanacak Entry Point)

    iret                        ; Ring 3'e geçiş!

; -----------------------------------------------------------------------------
; int 0x80 Syscall Assembly Handler
; EAX: handle, EBX: action, ECX: arg
; -----------------------------------------------------------------------------
isr_syscall_entry:
    cli                         ; Kesme içinde çakışmayı önle
    push ds
    push es
    push fs
    push gs
    pusha                       ; Tüm genel register'ları sakla

    ; Kernel Segmentlerini Yükle
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; C Tarafındaki sys_invoke(handle, action, arg) Çağrısı
    push ecx                    ; Arg 3: arg (void*)
    push ebx                    ; Arg 2: action (uint32_t)
    push eax                    ; Arg 1: handle (handle_t)
    call sys_invoke
    add esp, 12                 ; Argümanları temizle

    ; sys_invoke'un dönüş değerini (EAX) pusha bloğundaki EAX yerine yaz
    ; pusha yapısı: EDI(0), ESI(4), EBP(8), ESP(12), EBX(16), EDX(20), ECX(24), EAX(28)
    mov [esp + 28], eax

    popa
    pop gs
    pop fs
    pop es
    pop ds
    sti
    iret                        ; Ring 3'e geri dön