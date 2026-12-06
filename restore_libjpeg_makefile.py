#!/usr/bin/env python3
# ============================================================
# KayaOS Makefile - kaybolan libjpeg-turbo entegrasyonunu geri ekler
# (mbedTLS entegrasyonu korunurken). Literal string eslestirmesi
# kullanir -- reis'in gercek dosyasindan dogrulanan satirlar.
# Kullanim: python3 restore_libjpeg_makefile.py /path/to/Makefile
# ============================================================
import sys, shutil, os

if len(sys.argv) != 2:
    print("Kullanim: python3 restore_libjpeg_makefile.py <Makefile yolu>")
    sys.exit(1)

MK_PATH = sys.argv[1]
if not os.path.isfile(MK_PATH):
    print(f"HATA: {MK_PATH} bulunamadi.")
    sys.exit(1)

backup_path = MK_PATH + ".bak_restorejpeg"
shutil.copy2(MK_PATH, backup_path)
print(f"Yedek olusturuldu: {backup_path}")

with open(MK_PATH, "r", encoding="utf-8") as f:
    content = f.read()

if "LIBJPEG_LIBS" in content:
    print("BILGI: LIBJPEG_LIBS zaten mevcut, degisiklik yapilmadi.")
    sys.exit(0)

changes = 0

# ---- 1) LIBJPEG_* degiskenlerini mbedTLS blogunun hemen oncesine ekle ----
OLD_ANCHOR = """LIBC_DIR := lib
LIBC_LIBS := -L$(LIBC_DIR) -lc -lm

# ==============================================================================
#  mbedTLS YAPILANDIRMASI (TLS 1.2 + 1.3, tam X.509 zincir dogrulamasi)
# =============================================================================="""

NEW_BLOCK = """LIBC_DIR := lib
LIBC_LIBS := -L$(LIBC_DIR) -lc -lm

# ==============================================================================
#  LIBJPEG-TURBO YAPILANDIRMASI (SIMD kapali, CMake ile onceden derlenmis .a)
# ==============================================================================
LIBJPEG_BASE_DIR   := third_party/libjpeg-turbo
LIBJPEG_BUILD_DIR  := $(LIBJPEG_BASE_DIR)/build-kayaos
LIBJPEG_CFLAGS     := -I$(LIBJPEG_BASE_DIR) -I$(LIBJPEG_BUILD_DIR)
LIBJPEG_LIBS       := -L$(LIBC_DIR) -ljpeg

CFLAGS += $(LIBJPEG_CFLAGS)

# ==============================================================================
#  mbedTLS YAPILANDIRMASI (TLS 1.2 + 1.3, tam X.509 zincir dogrulamasi)
# =============================================================================="""

if OLD_ANCHOR not in content:
    print("HATA: LIBC_LIBS/mbedTLS blogu anchor'i bulunamadi -- Makefile beklenenden farkli.")
    sys.exit(1)

content = content.replace(OLD_ANCHOR, NEW_BLOCK, 1)
print("OK: LIBJPEG_* degiskenleri geri eklendi.")
changes += 1

# ---- 2) Link satirina LIBJPEG_LIBS'i geri ekle ----
OLD_LINK = "\t$(CC) $(LDFLAGS) $(OBJECTS) -Wl,--start-group $(LIBC_LIBS) $(MBEDTLS_LIBS) -Wl,--end-group -o $@ -lgcc\n"
NEW_LINK = "\t$(CC) $(LDFLAGS) $(OBJECTS) -Wl,--start-group $(LIBC_LIBS) $(LIBJPEG_LIBS) $(MBEDTLS_LIBS) -Wl,--end-group -o $@ -lgcc\n"

if OLD_LINK not in content:
    print("HATA: Link satiri birebir bulunamadi -- elle kontrol et.")
    print("Aranan (tab ile basliyor):")
    print(repr(OLD_LINK))
    sys.exit(1)

content = content.replace(OLD_LINK, NEW_LINK, 1)
print("OK: Link satirina $(LIBJPEG_LIBS) geri eklendi.")
changes += 1

with open(MK_PATH, "w", encoding="utf-8") as f:
    f.write(content)

print(f"\nTamamlandi. {changes} degisiklik yazildi: {MK_PATH}")
print("\nSON KONTROL -- kendi WSL'inde su ikisini dogrula:")
print("  ls -la lib/libjpeg.a")
print("  ls -la third_party/libjpeg-turbo/build-kayaos/library/*.a 2>/dev/null || \\")
print("  ls -la third_party/libjpeg-turbo/build-kayaos/libjpeg.a")
print("\nEger lib/libjpeg.a YOK ise (o da 'eski hale donme' sirasinda silinmis")
print("olabilir), su komutla tekrar kopyala:")
print("  cp third_party/libjpeg-turbo/build-kayaos/libjpeg.a lib/libjpeg.a")
print("\nSonra:")
print("  make")
