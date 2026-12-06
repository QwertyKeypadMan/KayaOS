#ifndef _FEATURES_H
#define _FEATURES_H 1
/* KayaOS icin minimal stub -- glibc'nin gercek features.h'i yerine.
 * libstdc++'in bits/os_defines.h dosyasi (GNU/Linux hedefi icin) sadece
 * __GLIBC_PREREQ makrosunu kullaniyor (glibc surum kontrolu icin, ozellikle
 * pthread-ozel optimizasyon secimlerinde). Biz gercek glibc kullanmadigimiz
 * icin bu makroyu her zaman "false" (0) dondurecek sekilde tanimliyoruz --
 * bu, os_defines.h'nin ilgili glibc-surumune-ozel kod yollarini (ki bize
 * zaten lazim degil, HB_NO_MT ile pthread'i tamamen devre disi biraktik)
 * zararsizca atlamasini sagliyor.
 *
 * Baska bir C++ kutuphanesi de benzer bir "hosted glibc" varsayimina
 * takilirsa, bu dosyaya ihtiyac duyulan ek stub'lar eklenebilir. */
#define __GLIBC_PREREQ(maj, min) 0
#endif
