.set ALIGN,    1 << 0
.set MEMINFO,  1 << 1
.set VIDEO,    1 << 2
.set FLAGS,    ALIGN | MEMINFO | VIDEO
.set MAGIC,    0x1BADB002
.set CHECKSUM, -(MAGIC + FLAGS)

.section .multiboot
.align 4
.long MAGIC
.long FLAGS
.long CHECKSUM
.long 0
.long 0
.long 0
.long 0
.long 0
.long 0
.long 1024
.long 768
.long 32

.section .bss
.align 16
stack_bottom:
.skip 32768          /* 32 KB Kernel Yığını */
stack_top:

.section .text
.global _start
.type _start, @function
_start:
    cli

    mov %eax, %esi        # magic
    mov %ebx, %edx        # mbi

    mov $stack_top, %esp
    and $-16, %esp        /* ESP'yi 16-byte hizala (SSE/SIMD talimatları için şart) */

    /* ============================================================================
     * SSE (Streaming SIMD Extensions) Aktifleştirme
     * ============================================================================ */
    mov %cr0, %eax
    and $0xFFFFFFFB, %eax /* Bit 2 (EM) = 0 -> Donanımsal FPU/SSE simülasyonunu kapat */
    or  $0x2, %eax        /* Bit 1 (MP) = 1 -> Coprocessor takibini aç */
    mov %eax, %cr0

    mov %cr4, %eax
    or  $0x600, %eax      /* Bit 9 (OSFXSR) = 1, Bit 10 (OSXMMEXCPT) = 1 -> SSE ve FXSAVE/FXRSTOR aç */
    mov %eax, %cr4

    /* ============================================================================
     * BSS Temizliği ve Kernel Çağrısı
     * ============================================================================ */
    mov $bss_start, %edi
    mov $bss_end, %ecx
    sub %edi, %ecx

    xor %eax, %eax
    cld
    rep stosb

    push %edx
    push %esi
    call kernel_main
	
hang:
    cli
    hlt
    jmp hang

.size _start, . - _start


.global enter_user_mode
.type enter_user_mode, @function
enter_user_mode:
    /* Argümanları stack üzerinden al */
    mov 12(%esp), %edx   

    mov %edx, %cr3

    mov $0x23, %dx
    mov %dx, %ds
    mov %dx, %es
    mov %dx, %fs
    mov %dx, %gs

    /* 3. IRET için yığın yapısını hazırla: (SS, ESP, EFLAGS, CS, EIP) sırasıyla push edilir */
    push $0x23           /* User Stack Segment (DATA_SEL | RPL 3 -> 0x20 | 3 = 0x23) */
    push %ecx            /* User Stack Pointer (ESP) */

    pushf                /* EFLAGS bayraklarını al */
    pop %edx
    or $0x200, %edx      /* Interrupt Enable (IF) bitini aç (Klavye vb. kesmeler çalışsın) */
    push %edx            /* Güncellenmiş EFLAGS'i geri yükle */

    push $0x1B           /* User Code Segment (CODE_SEL | RPL 3 -> 0x18 | 3 = 0x1B) */
    push %eax            /* User Instruction Pointer (EIP) */

    iret                 /* Zıpla! Artık Ring 3 Kullanıcı Modundayız. */

.size enter_user_mode, . - enter_user_mode