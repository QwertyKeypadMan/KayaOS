[BITS 32]
global _start
extern main

section .text
_start:
    xor ebp, ebp        ; Call stack iz takibini sıfırla
    
    call main           ; settings.c içindeki main()'i çalıştır

    ; main() bittiğinde uygulamayı güvenle kapat (SYS_EXIT = 1)
    mov ebx, eax        ; main'in dönüş değeri (exit status)
    mov eax, 1          ; Syscall: SYS_EXIT
    int 0x80

.loop:
    jmp .loop