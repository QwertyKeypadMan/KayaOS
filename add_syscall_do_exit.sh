#!/bin/bash
set -e

# ============================================================
# KayaOS - kayip syscall_do_exit() fonksiyonunu geri ekler
# isr_syscall.asm'in bekledigi imza/davranis:
#   void syscall_do_exit(int exit_code);  (cdecl, tek int parametre)
#   NORMALDE GERI DONMEZ -- sonsuz hlt donguesune girer.
#
# Dosyanin SONUNA ekleniyor (append) -- mevcut kodu bozma riski YOK,
# anchor/regex eslesme riski YOK.
# Kendi WSL terminalinde calistir.
# ============================================================

OS_ROOT="/mnt/c/Users/armutt/downloads/OS-main/OS-main"
SYSCALLS_FILE="$OS_ROOT/src/kernel/syscalls.c"

if [ ! -f "$SYSCALLS_FILE" ]; then
    echo "HATA: $SYSCALLS_FILE bulunamadi."
    exit 1
fi

if grep -q "^void syscall_do_exit" "$SYSCALLS_FILE"; then
    echo "BILGI: syscall_do_exit zaten mevcut, hicbir sey eklenmedi."
    exit 0
fi

cp "$SYSCALLS_FILE" "$SYSCALLS_FILE.bak_syscallexit"
echo "Yedek olusturuldu: $SYSCALLS_FILE.bak_syscallexit"

cat >> "$SYSCALLS_FILE" << 'EOF'

/* ============================================================================
 * syscall_do_exit -- Ring3 kullanici surecinin SYS_EXIT (eax=1) cagrisi
 * ============================================================================
 * isr_syscall.asm'den cdecl ile cagrilir: push ebx (exit_code); call ...
 * NORMALDE GERI DONMEZ -- asm tarafinda da boyle belgelenmis, o yuzden
 * fonksiyon govdesi sonsuz hlt donguesuyle bitiyor.
 *
 * NOT (eksiksizlik icin acikca belirtiyorum): bu suanki implementasyon
 * MINIMAL bir stub'dir -- gercek surec sonlandirma (bellek serbest
 * birakma, acik RAMFS fd'lerini kapatma, pencere/GUI kaynaklarini temizleme,
 * baska bir surece/kernel shell'e donus) henuz yok çünkü tam bir
 * scheduler/multitasking altyapisi bu noktada mevcut degil. Su an sadece
 * sistemin cokmeden, guvenli sekilde durmasini sagliyor ve exit kodunu
 * serial'e loglayarak debug'i kolaylastiriyor.
 * ============================================================================ */

extern void kserial_write(const char *s);
extern void kserial_write_dec(uint32_t value);

void syscall_do_exit(int exit_code) {
    kserial_write("[SYSCALL] Kullanici sureci exit cagirdi, kod=");
    kserial_write_dec((uint32_t)exit_code);
    kserial_write("\n");

    for (;;) {
        __asm__ __volatile__("hlt");
    }
}
EOF

echo "OK: syscall_do_exit() eklendi (dosya sonuna)."
echo ""
echo "Simdi ana kerneli tekrar derle:"
echo "  cd $OS_ROOT && make"
