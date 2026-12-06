[BITS 32]
global _start
extern main

section .text
_start:
    xor ebp, ebp

    call main

    mov ebx, eax        ; main'in donus degeri (exit kodu)
    mov eax, 1           ; Syscall: SYS_EXIT
    int 0x80

.loop:
    jmp .loop
