#ifndef KAYA_KERNEL_H
#define KAYA_KERNEL_H

/* ==============================================================================
 * KAYAOS MASTER KERNEL HEADER (kernel.h)
 * ------------------------------------------------------------------------------
 * Tüm çekirdek modüllerini bağımlılık sırasına göre tek çatı altında toplar.
 * C dosyalarınızda onlarca #include yerine sadece bu dosyayı çağırmanız yeterlidir:
 * 
 * #include "kernel/kernel.h"
 * ============================================================================== */

// ------------------------------------------------------------------------------
// 1. TEMEL TİPLER VE SİSTEM BİLGİLERİ
// ------------------------------------------------------------------------------
#include "kernel/version.h"
#include "kernel/multiboot.h"
#include "kernel/kstring.h"

// ------------------------------------------------------------------------------
// 2. DÜŞÜK SEVİYE MİMARİ, DONANIM VE BELLEK (CPU / MMU / INTERRUPTS)
// ------------------------------------------------------------------------------
#include "kernel/io.h"
#include "kernel/gdt.h"
#include "kernel/idt.h"
#include "kernel/apic.h"
#include "kernel/paging.h"
#include "kernel/rtc.h"

// ------------------------------------------------------------------------------
// 3. SÜRÜCÜLER VE GİRDİ AYGITLARI (DRIVERS / INPUT)
// ------------------------------------------------------------------------------
#include "kernel/keyboard.h"
#include "kernel/mouse.h"

// ------------------------------------------------------------------------------
// 4. DOSYA SİSTEMİ VE YÜKLEYİCİLER (VFS / RAMFS / ELF)
// ------------------------------------------------------------------------------
#include "kernel/vfs.h"
#include "kernel/vfs_driver.h"
#include "kernel/ramfs.h"
#include "kernel/ramfs_driver.h"
#include "kernel/assets.h"
#include "kernel/file_assoc.h"
#include "kernel/elf_loader.h"

// ------------------------------------------------------------------------------
// 5. SÜREÇ, GÖREV YÖNETİMİ VE AĞ (PROCESS / SCHEDULER / NETWORK)
// ------------------------------------------------------------------------------
#include "kernel/process.h"
#include "kernel/net_init.h"

// ------------------------------------------------------------------------------
// 6. GRAFİK, YAZI TİPLERİ VE RESİM AYRIŞTIRICILAR (GFX / FONTS / IMAGES)
// ------------------------------------------------------------------------------
#include "kernel/graphics.h"
#include "kernel/font_data.h"
#include "kernel/stb_truetype.h"
#include "kernel/bmp.h"
#include "kernel/png_decode.h"

// ------------------------------------------------------------------------------
// 7. PENCERE YÖNETİCİSİ VE KULLANICI ARAYÜZÜ (GUI / TERMINAL)
// ------------------------------------------------------------------------------
#include "kernel/terminal.h"
#include "kernel/gui.h"
#include "kernel/opa.h"

// ------------------------------------------------------------------------------
// 8. ÇEKİRDEK İÇİ UYGULAMALAR VE ARAÇLAR (APPS & TOOLS)
// ------------------------------------------------------------------------------
#include "kernel/shell.h"
#include "kernel/notepad.h"
#include "kernel/settings.h"
#include "kernel/taskmanager.h"
#include "kernel/kbrowser.h"
#include "kernel/ksnake.h"
#include "kernel/tetris.h"

#endif // KAYA_KERNEL_H