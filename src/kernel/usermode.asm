; KayaOS - Ring0 -> Ring3 Gecisi
; ---------------------------------------------------------------
; void enter_usermode(uint32_t entry, uint32_t user_stack_top, uint32_t user_cr3);
;
; Bu fonksiyon NORMAL SEKILDE GERI DONMEZ -- cagirdiktan sonraki C kodu
; asla calismaz. "Donus" (process exit), syscall_do_exit()'in cagirdigi
; sonsuz hlt donguesuyle olur (henuz gercek bir scheduler/context-switch
; yok -- bu ayri, buyuk bir sonraki proje).
;
; Selector degerleri gdt.c'deki tanimlarla birebir eslesir:
;   0x1B = Kullanici Kod Segmenti (index 3, RPL=3)
;   0x23 = Kullanici Veri Segmenti (index 4, RPL=3)

[BITS 32]
global enter_usermode

section .text
enter_usermode:
    mov eax, [esp + 4]     ; entry point
    mov ebx, [esp + 8]     ; kullanici yigin tepesi
    mov ecx, [esp + 12]    ; kullanici sayfa dizini (fiziksel adres, CR3)

    ; Yeni adres alanina gec. Kernel'in kendi kodu (bu fonksiyon dahil) ve
    ; identity-map bolgesi HER adres alaninda ortak oldugu icin (bkz.
    ; paging_create_address_space()), bu satirdan hemen sonraki kodun
    ; calismaya devam etmesi guvenlidir.
    mov cr3, ecx

    ; Kullanici veri segmentlerini yukle (ds=es=fs=gs=0x23).
    ; NOT: Bu basitlestirilmis bir varsayimdir -- normal, TLS kullanmayan
    ; duz bellek modelli bir programda hepsi ayni segmenti kullanir.
    mov dx, 0x23
    mov ds, dx
    mov es, dx
    mov fs, dx
    mov gs, dx

    ; iret icin sahte bir kesme cercevesi kur.
    ; Ters sirada push edilir: SS, ESP, EFLAGS, CS, EIP
    push 0x23               ; SS (kullanici veri, RPL=3)
    push ebx                ; ESP (kullanici yigin tepesi)

    pushfd
    pop edx
    or  edx, 0x200           ; IF=1 -- Ring3'te kesmeler acik olmali
    push edx                 ; EFLAGS

    push 0x1B                ; CS (kullanici kod, RPL=3)
    push eax                 ; EIP (giris noktasi)

    iret                     ; Ring3'e atla
