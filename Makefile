ARCH := i686
BUILD_DIR := build
KERNEL := $(BUILD_DIR)/kayaos.kernel
ISO := $(BUILD_DIR)/kayaos.iso
ISO_DIR := $(BUILD_DIR)/iso

CC ?= gcc
ASM ?= nasm
ASMFLAGS := -f elf32 -g -F dwarf
GCC_PRIVATE_INCLUDE := $(shell $(CC) -print-file-name=include)

# Base Kernel CFLAGS
# -mno-sse -mno-sse2 : Donanımsal SSE komutlarını kapatıp Invalid Opcode (#UD) paniğini önler.
# -fno-pic -fno-pie  : Dinamik adres bağımsızlığını kapatır.
ARCH := i686

CFLAGS := \
    -m32 \
    -march=$(ARCH) \
    -mtune=generic \
    -std=gnu11 \
    -ffreestanding \
    -O2 \
    -Wall \
    -Wextra \
    -Iinclude \
    -I. \
    -fno-builtin \
    -fno-stack-protector \
    -fno-pic \
    -fno-pie \
    -g \
    -fno-asynchronous-unwind-tables \
    -fno-unwind-tables \
    -D_FORTIFY_SOURCE=0
	
CFLAGS += -msse -msse2 -mno-red-zone -mstackrealign
# Örnek Makefile düzenlemesi:
C_SOURCES += $(wildcard src/kernel/doom*.c)
             


# Base Kernel LDFLAGS
# -static -Wl,-n -no-pie : .plt, .got.plt, .dynamic ve .interp gibi dynamic-linker 
#                          bölümlerinin oluşmasını TAMAMEN engeller.
# --allow-multiple-definition: Çekirdek içi malloc/free/abort stubs ile libc çakışmasını çözer.
LDFLAGS := -m32 -T linker.ld -ffreestanding -nostdlib -static -no-pie \
           -Wl,-n -Wl,--build-id=none -Wl,--allow-multiple-definition
		   
GENERATED_DIR := src/generated

# ==============================================================================
#  NEWLIB (libc.a) YAPILANDIRMASI
# ==============================================================================
LIBC_DIR := lib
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
# ==============================================================================
MBEDTLS_BASE_DIR  := third_party/mbedtls
MBEDTLS_BUILD_DIR := $(MBEDTLS_BASE_DIR)/build-kayaos
MBEDTLS_CFLAGS    := -I$(MBEDTLS_BASE_DIR)/include
MBEDTLS_LIBS      := -L$(MBEDTLS_BUILD_DIR)/library \
                      -L$(MBEDTLS_BUILD_DIR)/3rdparty/everest \
                      -L$(MBEDTLS_BUILD_DIR)/3rdparty/p256-m \
                      -lmbedtls -lmbedx509 -lmbedcrypto -leverest -lp256m

CFLAGS += $(MBEDTLS_CFLAGS)

# ==============================================================================
#  LUA KLASÖR YAPILANDIRMASI
# ==============================================================================
LUA_BASE_DIR := include/lua
LUA_CFLAGS   := -I$(LUA_BASE_DIR)
LUA_SOURCES  := $(wildcard $(LUA_BASE_DIR)/*.c) $(wildcard $(LUA_BASE_DIR)/*/*.c)

# ==============================================================================
#  FREETYPE KLASÖR YAPILANDIRMASI
# ==============================================================================
FT_BASE_DIR   := include/freetype
FT_VENDOR_DIR := $(FT_BASE_DIR)/vendor
FT_KAYAOS_DIR := $(FT_BASE_DIR)/kayaos

FT_CFLAGS   := -I$(FT_VENDOR_DIR)/include \
               -DFT2_BUILD_LIBRARY \
               -DFT_CONFIG_OPTIONS_H="\"$(FT_KAYAOS_DIR)/ftoption_kayaos.h\"" \
               -DFT_CONFIG_MODULES_H="\"$(FT_KAYAOS_DIR)/kayaos_ftmodule.h\""

FT_SOURCES  := $(FT_VENDOR_DIR)/src/base/ftbase.c \
               $(FT_VENDOR_DIR)/src/base/ftinit.c \
               $(FT_VENDOR_DIR)/src/base/ftbbox.c \
               $(FT_VENDOR_DIR)/src/base/ftglyph.c \
               $(FT_VENDOR_DIR)/src/base/ftbitmap.c \
               $(FT_VENDOR_DIR)/src/truetype/truetype.c \
               $(FT_VENDOR_DIR)/src/sfnt/sfnt.c \
               $(FT_VENDOR_DIR)/src/smooth/smooth.c \
               $(FT_KAYAOS_DIR)/ftsystem_kayaos.c \
               $(FT_KAYAOS_DIR)/ftdebug_kayaos.c \
               $(FT_KAYAOS_DIR)/kayaos_freetype.c
			   
			   
# Zlib Özel Bayrakları
ZLIB_CFLAGS = -DZ_SOLO -DNO_GZCOMPRESS -DNO_GZIP

# Genel CFLAGS içine ekleme
PNG_CFLAGS = -DPNG_NO_STDIO -DPNG_NO_SETJMP
CFLAGS += $(PNG_CFLAGS) -Isrc/kernel/zlib -Isrc/kernel/libpng

# Derlenecek Zlib Kaynak Dosyaları
ZLIB_SRCS = src/kernel/zlib/adler32.c \
            src/kernel/zlib/crc32.c \
            src/kernel/zlib/inffast.c \
            src/kernel/zlib/inflate.c \
            src/kernel/zlib/inftrees.c \
            src/kernel/zlib/zutil.c

# Nesne (Object) dosyaları listene ekle
OBJS += $(ZLIB_SRCS:.c=.o)

# zlib include yolunun libpng'den önce ve kesin olarak tanımlandığından emin ol

# Libpng Özel Bayrakları
# ==============================================================================
#  lwIP KLASOR YAPILANDIRMASI
# ==============================================================================
LWIP_VENDOR_DIR := include/lwip_vendor/src
LWIP_KAYAOS_DIR := include/lwip_kayaos

LWIP_CFLAGS := -I$(LWIP_VENDOR_DIR)/include -I$(LWIP_KAYAOS_DIR)

LWIP_SOURCES := $(wildcard $(LWIP_VENDOR_DIR)/core/*.c) \
                $(wildcard $(LWIP_VENDOR_DIR)/core/ipv4/*.c) \
                $(wildcard $(LWIP_VENDOR_DIR)/netif/*.c) \
                $(LWIP_KAYAOS_DIR)/kayaos_lwip_port.c

# ==============================================================================
#  C KAYNAK DOSYALARI VE TCC SÜZME İŞLEMİ (Unity-Build Filtresi)
# ==============================================================================
# src/kernel/syscalls.c dosyası wildcard ile otomatik yakalanacaktır.
RAW_C_SOURCES := $(wildcard src/kernel/*.c) $(wildcard src/kernel/*/*.c) $(wildcard src/kernel/*/*/*.c) $(wildcard src/kernel/*/*/*/*.c) $(FT_SOURCES) $(LWIP_SOURCES) $(wildcard $(GENERATED_DIR)/*.c)

# libtcc.c dosyası aşağıdaki C dosyalarını kendi içerisinde #include eder (Unity Build).
# Bu alt kaynak dosyaları ayrı derlenirse "multiple definition" çakışması oluşur.

# Dahil edilmeyecek dosyalar süzülerek nihai C kaynak listesi oluşturulur:
C_SOURCES := $(filter-out $(TCC_EXCLUDES), $(RAW_C_SOURCES))

# Tüm Assembly kaynak dosyalarımız
BOOT_SOURCES       := $(wildcard src/boot/*.s)
KERNEL_ASM_SOURCES := $(wildcard src/kernel/*.asm)

# ==============================================================================
#  NESNE (OBJECT) DOSYALARI EŞLEŞTİRMESİ
# ==============================================================================
BOOT_OBJECTS := $(BOOT_SOURCES:%.s=$(BUILD_DIR)/%.o)
ASM_OBJECTS  := $(KERNEL_ASM_SOURCES:%.asm=$(BUILD_DIR)/%.o)
C_OBJECTS    := $(C_SOURCES:%.c=$(BUILD_DIR)/%.o)

# ==============================================================================
#  HARFBUZZ YAPILANDIRMASI (metin sekillendirme -- Arabic/Hebrew/Indic/vb.)
# ==============================================================================
CXX ?= g++
HARFBUZZ_BASE_DIR := third_party/harfbuzz
HARFBUZZ_SRC      := $(HARFBUZZ_BASE_DIR)/src/harfbuzz.cc
HARFBUZZ_OBJECT    := $(BUILD_DIR)/$(HARFBUZZ_BASE_DIR)/src/harfbuzz.o

# TAHMIN -- FreeType portunun gercek include yolu farkliysa burayi duzelt:
FREETYPE_INCLUDE   ?= include/freetype/vendor/include

HARFBUZZ_CXXFLAGS := -m32 -march=i686 -mtune=generic -std=c++17 -O2 \
    -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-stack-protector \
    -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -msse -msse2 -mno-red-zone -mstackrealign \
    -DHB_NO_MT -DHB_NO_GETENV -DHB_NO_OPEN -DHB_NO_ERRNO -DHAVE_FREETYPE \
    -nostdinc \
    -isystem /usr/include/c++/13 \
    -isystem /usr/include/x86_64-linux-gnu/c++/13/32 \
    -isystem third_party/kayaos-cxx-shims \
    -isystem include \
    -isystem /usr/lib/gcc/x86_64-linux-gnu/13/include \
    -I$(HARFBUZZ_BASE_DIR)/src -I$(FREETYPE_INCLUDE)

CFLAGS += -I$(HARFBUZZ_BASE_DIR)/src

$(HARFBUZZ_OBJECT): $(HARFBUZZ_SRC)
	@mkdir -p $(dir $@)
	$(CXX) $(HARFBUZZ_CXXFLAGS) -c $< -o $@

OBJECTS := $(BOOT_OBJECTS) $(ASM_OBJECTS) $(C_OBJECTS)
OBJECTS += $(HARFBUZZ_OBJECT)

.PHONY: all iso run assets apps clean

all: $(KERNEL)

iso: $(ISO)

# QEMU Ses Sürücüsü Yapılandırması:
# - WSLg (/mnt/wslg/PulseServer) mevcutsa doğrudan Windows ses köprüsüne bağlanır.
# - Aksi takdirde hata almamak için güvenli fallback (none/alsa) kullanılır.
ifeq ($(wildcard /mnt/wslg/PulseServer),)
    QEMU_AUDIO ?= -audiodev id=snd0,driver=none -device AC97,audiodev=snd0
else
    QEMU_AUDIO ?= -audiodev id=snd0,driver=pa,server=/mnt/wslg/PulseServer -device AC97,audiodev=snd0
endif

# QEMU Grafik Sürücüsü: -vga std (varsayılan), -device virtio-vga, veya -vga vmware
QEMU_VGA ?= -vga std

run: $(ISO)
	# QEMU simülasyonunu başlat
	qemu-system-i386 -m 2048 -smp cores=4 -cdrom build/kayaos.iso -serial stdio \
  $(QEMU_VGA) \
  -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
  $(QEMU_AUDIO) \
  -trace enable="virt*" 
  

 

assets:
	python3 tools/embed_assets.py assets $(GENERATED_DIR)

# Ring3 uygulamalarini derle, .kapp paketle ve varliklara gom.
apps:
	$(MAKE) -C src/kernel/apps/hello
	$(MAKE) -C userspace/apps/kmon
	$(MAKE) -C userspace/apps/kpanel
	$(MAKE) -C userspace/apps/kcanvas
	$(MAKE) -C userspace/apps/kchild
	$(MAKE) -C userspace/apps/kruntime
	$(MAKE) -C userspace/apps/kmem
	$(MAKE) -C userspace/apps/kshm
	$(MAKE) -C userspace/apps/kterm
	$(MAKE) -C userspace/apps/filemanager
	python3 tools/mkkapp.py userspace/apps/kmon/bin/kmon.elf assets/kmon.kapp kmon
	python3 tools/mkkapp.py userspace/apps/kpanel/bin/kpanel.elf assets/kpanel.kapp kpanel
	python3 tools/mkkapp.py userspace/apps/kcanvas/bin/kcanvas.elf assets/kcanvas.kapp kcanvas
	python3 tools/mkkapp.py userspace/apps/kchild/bin/kchild.elf assets/kchild.kapp kchild
	python3 tools/mkkapp.py userspace/apps/kruntime/bin/kruntime.elf assets/kruntime.kapp kruntime
	python3 tools/mkkapp.py userspace/apps/kmem/bin/kmem.elf assets/kmem.kapp kmem
	python3 tools/mkkapp.py userspace/apps/kshm/bin/kshm.elf assets/kshm.kapp kshm
	python3 tools/mkkapp.py userspace/apps/kterm/bin/kterm.elf assets/kterm.kapp kterm
	python3 tools/mkkapp.py userspace/apps/filemanager/bin/filemanager.elf assets/filemanager.kapp filemanager
	python3 tools/embed_assets.py assets $(GENERATED_DIR)

$(KERNEL): $(OBJECTS) linker.ld
	$(CC) $(LDFLAGS) $(OBJECTS) -Wl,--start-group $(LIBC_LIBS) $(LIBJPEG_LIBS) $(MBEDTLS_LIBS) -Wl,--end-group -o $@ -lgcc
	grub-file --is-x86-multiboot $@

$(ISO): $(KERNEL) boot/grub/grub.cfg
	mkdir -p $(ISO_DIR)/boot/grub
	cp $(KERNEL) $(ISO_DIR)/boot/kayaos.kernel
	cp boot/grub/grub.cfg $(ISO_DIR)/boot/grub/grub.cfg
	grub-mkrescue -o $@ $(ISO_DIR)

# ==============================================================================
#  DERLEME KURALLARI VE BAYRAK ENJEKSİYONLARI
# ==============================================================================
$(BUILD_DIR)/$(FT_BASE_DIR)/%.o: CFLAGS += $(FT_CFLAGS)
$(BUILD_DIR)/$(LUA_BASE_DIR)/%.o: CFLAGS += $(LUA_CFLAGS)
$(BUILD_DIR)/$(LWIP_VENDOR_DIR)/%.o: CFLAGS += $(LWIP_CFLAGS)
$(BUILD_DIR)/$(LWIP_KAYAOS_DIR)/%.o: CFLAGS += $(LWIP_CFLAGS)
$(BUILD_DIR)/src/kernel/net/socket.o: CFLAGS += $(LWIP_CFLAGS)
$(BUILD_DIR)/src/kernel/tcc/%.o: CFLAGS += -DCONFIG_TCC_BACKTRACE=0

$(BUILD_DIR)/%.o: %.c
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.asm
	mkdir -p $(dir $@)
	$(ASM) $(ASMFLAGS) $< -o $@

$(BUILD_DIR)/%.o: %.s
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD_DIR)