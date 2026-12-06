/* KayaOS - Ring3 Test Programi ("Hello World")
 * ---------------------------------------------------------------
 * Newlib/libc'ye BAGIMLI DEGIL -- tamamen kendi kendine yeten, minimal
 * bir dogrulama programi. Amac: ELF yukleme + Ring3 gecisi + syscall
 * (int 0x80) zincirinin uctan uca calistigini kanitlamak.
 *
 * Derleme: apps/hello/Makefile (bkz.)
 */
#include <stdint.h>

/* KayaOS Ring3 syscall sarmalayicisi (int 0x80).
 * Kural: eax=handle, ebx=action, ecx=arg pointer -> eax=donus degeri
 * (bkz. isr_syscall_entry.asm ve syscalls.c:sys_invoke) */
static inline int32_t sys_invoke_asm(uint32_t handle, uint32_t action, void *arg) {
    int32_t ret;
    __asm__ __volatile__(
        "int $0x80"
        : "=a"(ret)
        : "a"(handle), "b"(action), "c"(arg)
        : "memory"
    );
    return ret;
}

#define HANDLE_CONSOLE     2
#define CON_ACT_DRAW_TEXT  302

typedef struct {
    const char *text;
    int x;
    int y;
    unsigned int color;
} sys_msg_draw_text_t;

int main(void) {
    sys_msg_draw_text_t msg;
    msg.text  = "Merhaba KayaOS! Bu metin Ring3'ten (kullanici modu) syscall ile cizildi.";
    msg.x     = 60;
    msg.y     = 60;
    msg.color = 0x00FF66; /* yesil */

    sys_invoke_asm(HANDLE_CONSOLE, CON_ACT_DRAW_TEXT, &msg);

    msg.text = "Eger bu satiri goruyorsan: ELF yukleme + Ring3 + syscall zinciri CALISIYOR!";
    msg.y = 80;
    msg.color = 0xFFFF00; /* sari */
    sys_invoke_asm(HANDLE_CONSOLE, CON_ACT_DRAW_TEXT, &msg);

    return 42; /* crt0.asm bunu SYS_EXIT ile kernel'e iletir, serial log'da gorulur */
}
