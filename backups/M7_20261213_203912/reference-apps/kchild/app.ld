/* KayaOS Ring3 uygulama baglama betigi.
 * Baslangic adresi paging.c'deki USER_SPACE_BASE (0xA000000) ile uyumlu olmali. */
ENTRY(_start)

SECTIONS
{
    . = 0xA000000;

    .text : {
        *(.text*)
    }

    .rodata : {
        *(.rodata*)
        *(.eh_frame*)
    }

    .data : {
        *(.data*)
    }

    .bss : {
        *(.bss*)
        *(COMMON)
    }
}
