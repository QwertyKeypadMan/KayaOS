#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "kernel/graphics.h"
#include "kernel/multiboot.h"
#include "kernel/ramfs.h"
#include "kernel/shell.h"
#include "kernel/terminal.h"
#include "kernel/version.h"
#include "kernel/paging.h"
#include "kernel/gdt.h"
#include "kernel/mouse.h"
#include "kernel/keyboard.h"
#include "kernel/apic.h"
#include "kernel/rtc.h"
#include "kernel/elf_loader.h"
#include "kernel/pci/pci.h"
#include "kernel/driver/storage/ahci.h"

/* 🎨 GRAFİK ARAYÜZ KATMANI BAĞLANTISI */
#include "kernel/gui.h"
#include "kernel/net_init.h"

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002

extern unsigned char fontum_psf[];
extern unsigned int fontum_psf_len;
extern void init_lua_system(void);



/* Global Mouse Koordinatları */
static int mouse_x = 400;
static int mouse_y = 300;

void abort(void) {
    terminal_setcolor(VGA_COLOR_WHITE, VGA_COLOR_RED);
    terminal_writestring("\n!!! KERNEL PANIC: abort() invoked by internal runtime !!!\n");
    
    while (1) {
        __asm__ __volatile__("cli; hlt");
    }
}

static void kserial_write_hex(uint32_t value)
{
    char buf[11];
    const char *hex = "0123456789ABCDEF";

    buf[0] = '0';
    buf[1] = 'x';

    for (int i = 0; i < 8; i++) {
        buf[9 - i] = hex[value & 0xF];
        value >>= 4;
    }

    buf[10] = '\0';

    kserial_write(buf);
}

void cpu_enable_sse(void)
{
    uint32_t cr0, cr4;

    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));

    cr0 &= ~(1 << 2);   // EM = 0
    cr0 |=  (1 << 1);   // MP = 1

    __asm__ volatile("mov %0, %%cr0" :: "r"(cr0));

    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));

    cr4 |= (1 << 9);    // OSFXSR
    cr4 |= (1 << 10);   // OSXMMEXCPT

    __asm__ volatile("mov %0, %%cr4" :: "r"(cr4));
}

void kernel_main(uint32_t magic, uint32_t mb_addr)
{
	

    mouse_x = graphics_width() / 2;
    mouse_y = graphics_height() / 2;
    vfs_init();
    vfs_mount("/", ramfs_get_driver());

    multiboot_info_t mbi_copy;
    multiboot_info_t *mbi = NULL;

    if (magic == MULTIBOOT_BOOTLOADER_MAGIC && mb_addr != 0) {
        mbi = (multiboot_info_t *)(uintptr_t)mb_addr;
        mbi_copy = *mbi;              // <-- Paging açılmadan önce kopyala
    }
	
	

    init_gdt();
    idt_init();
	cpu_enable_sse();

    /* Paging HER ZAMAN önce */
    init_paging(mbi);

    /* Grafik sistemi artık kopyadan beslenecek */
    if (mbi) {
        graphics_initialize(&mbi_copy);
    } else {
        graphics_initialize(NULL);
    }

    kserial_write("MAGIC = ");
    kserial_write_hex(magic);

    kserial_write("\nMB_ADDR = ");
    kserial_write_hex(mb_addr);

    terminal_initialize();
    terminal_setcolor(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);

    terminal_writestring(KAYAOS_NAME " " KAYAOS_VERSION "\n");
    terminal_writestring("Freestanding C kernel with shell and RAMFS\n\n");

    if (magic != MULTIBOOT_BOOTLOADER_MAGIC) {
        terminal_setcolor(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
        terminal_writestring("Warning: kernel was not started by a Multiboot loader.\n\n");
        terminal_setcolor(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    }
    apic_timer_init();
    pci_init();
    net_init();
    driver_manager_init();
    ahci_driver_register();
    block_init();
    ramfs_init();
    mouse_initialize();
	
	
    terminal_clear();
   
    gui_init();

    mouse_packet_t mouse_pkt;
    char kb_char;
    uint8_t kb_scancode;
    bool is_clicked = false;
	
	

    while (1) {
        if (mouse_poll(&mouse_pkt)) {
            mouse_x += mouse_pkt.dx;
            mouse_y -= mouse_pkt.dy;

            if (mouse_x < 0) mouse_x = 0;
            if (mouse_y < 0) mouse_y = 0;
            if (mouse_x >= (int)graphics_width()) mouse_x = graphics_width() - 1;
            if (mouse_y >= (int)graphics_height()) mouse_y = graphics_height() - 1;

            is_clicked = mouse_pkt.left_button;
        }

        if (keyboard_try_read_event(&kb_char, &kb_scancode)) {
            gui_dispatch_key(kb_char, kb_scancode);
        }

        net_poll();

        gui_update(mouse_x, mouse_y, is_clicked);
        gui_draw();
    }
	

}