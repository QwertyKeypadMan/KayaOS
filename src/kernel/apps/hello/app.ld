/* KayaOS Ring3 Uygulama Baglama (Linker) Betigi
 * KRITIK: Baslangic adresi paging.c'deki USER_SPACE_BASE (=IDENTITY_MAP_LIMIT
 * =160MB=0xA000000) ile UYUMLU OLMAK ZORUNDA -- daha dusuk bir adres
 * (ornegin klasik Linux'un 0x08048000'i) paging_map_user_page() tarafindan
 * REDDEDILIR (kullanici alani disinda sayilir). */
ENTRY(_start)

SECTIONS
{
    . = 0xA000000;

    .text : {
        *(.text*)
    }

    .rodata : {
        *(.rodata*)
    }

    .data : {
        *(.data*)
    }

    .bss : {
        *(.bss*)
        *(COMMON)
    }
}
