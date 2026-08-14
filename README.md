# KayaOS

**KayaOS**, C ile geliştirilen, kendi kernel'i, grafik arayüzü, uygulama altyapısı ve ağ özellikleri bulunan bağımsız bir hobi işletim sistemi projesidir.

Projenin amacı ticari bir Windows/Linux alternatifi olmak değil; işletim sistemi geliştirmeyi, düşük seviyeli programlamayı ve bilgisayar sistemlerinin nasıl çalıştığını deneyerek öğrenmek ve özgün bir sistem ortaya çıkarmaktır.

## Mevcut durum

KayaOS artık yalnızca bir kernel veya terminal projesi değildir. Sistem; grafik masaüstü, pencere sistemi, mouse/klavye desteği, native uygulamalar, dosya sistemi, network altyapısı ve web tarayıcısı gibi kullanıcıya dönük bileşenler içerir.

### Öne çıkan özellikler

- C ile geliştirilen freestanding KayaOS kernel'i
- x86 tabanlı sistem
- GRUB/Multiboot tabanlı boot
- 1024×768 framebuffer grafik ortamı
- Kendi grafik masaüstü ve pencere sistemi
- Mouse ve klavye desteği
- Grafik terminal
- Native KayaOS uygulamaları
- Settings, Terminal ve diğer GUI uygulamaları
- RAMFS ve dosya sistemi altyapısı
- ELF tabanlı uygulama çalıştırma altyapısı
- Kendi syscall ve kullanıcı alanı altyapısı
- libc/newlib tabanlı kullanıcı alanı desteği
- FreeType ile TTF font rendering
- Regular, Bold ve Italic font stilleri
- TCP/IP network altyapısı
- DNS ve internet bağlantısı
- Kendi web tarayıcısı
- HTML/web rendering geliştirmeleri
- PNG/BMP ve çeşitli grafik asset'leri
- QEMU üzerinde çalışma
- Modüler kaynak ağacı ve build/ISO sistemi

## Grafik arayüzü

KayaOS'un GUI'si framebuffer üzerinde çalışan özel bir grafik sistemidir.

Masaüstü, dock, pencereler, menüler, mouse cursor, bildirimler ve uygulama arayüzleri KayaOS için geliştirilen kendi grafik katmanı üzerinden oluşturulur.

GUI performansı için framebuffer çizim ve sunum katmanında optimizasyonlar yapılmaktadır.

## Uygulamalar

KayaOS'ta uygulamalar yalnızca kernel içine gömülü kod olarak çalışmak yerine ayrı kullanıcı alanı uygulamalarına doğru geliştirilmektedir.

Uzun vadeli hedef:

```text
KayaOS Kernel
      ↓
Syscall API
      ↓
libc
      ↓
ELF Application
```

şeklinde bağımsız uygulamaların çalışabildiği bir kullanıcı alanı oluşturmaktır.

## Web tarayıcısı

KayaOS'un çalışan bir web tarayıcısı bulunmaktadır.

Network tarafı çalışmasına rağmen modern web sitelerinin tamamı henüz desteklenmemektedir. Özellikle modern HTML/CSS/JavaScript ve web platform özelliklerinin desteklenmesi geliştirme aşamasındadır.

Bu nedenle tarayıcı şu anda deneysel olarak değerlendirilmelidir.

## Geliştirme ortamı

KayaOS öncelikle QEMU üzerinde geliştirilmektedir.

Temel build süreci kullanılan toolchain'e göre değişebilir. Güncel build talimatları için proje kaynaklarındaki Makefile ve build dosyalarına bakın.

Örnek:

```sh
make
make iso
make run
```

## Proje durumu

KayaOS aktif olarak geliştirilen bir **hobby operating system** projesidir.

Bazı bileşenler deneysel olabilir, bazı donanımlar desteklenmeyebilir ve API'ler gelecekte değişebilir.

Bu proje şu anda günlük kullanım için tasarlanmış bir işletim sistemi değildir.

## Neden KayaOS?

KayaOS'un arkasında büyük bir şirket veya ticari ürün hedefi bulunmuyor.

Proje, işletim sistemi geliştirmeye duyulan merakla başlayan ve zaman içinde kernel, grafik sistemi, uygulamalar ve network gibi birçok katmana yayılan kişisel bir mühendislik ve öğrenme projesidir.

## Lisans

KayaOS'un kendi kaynak kodu **MIT License** altında yayınlanmaktadır.

Projede kullanılan üçüncü taraf kütüphaneler ve bileşenler kendi lisanslarına tabidir. Ayrıntılar ilgili kaynak dizinlerindeki lisans dosyalarında belirtilmiştir.

## Katkı

KayaOS öncelikle bağımsız bir hobby OS projesidir. Issue, öneri ve teknik geri bildirimler memnuniyetle karşılanır.

---

**KayaOS — Built from curiosity, one layer at a time.**
