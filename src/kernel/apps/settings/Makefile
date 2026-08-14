# ==============================================================================
# KayaOS Settings App Makefile
# ==============================================================================

# Derleyici ve Araçlar
CC      := gcc
AS      := nasm
LD      := ld

# Dizinler ve Bayraklar
INC_DIR := ../../../../include
CFLAGS  := -m32 -ffreestanding -fno-pie -fno-stack-protector -I$(INC_DIR)
ASFLAGS := -f elf32
LDFLAGS := -m elf_i386

# Hedefler ve Dosyalar
BIN_DIR  := bin
TARGET   := $(BIN_DIR)/settings.elf
LDSCRIPT := app.ld

OBJS     := $(BIN_DIR)/crt0.o \
            $(BIN_DIR)/settings.o

# Varsayılan Hedef
all: $(TARGET)

# bin/ Klasörünü Otomatik Oluştur
$(BIN_DIR):
	@mkdir -p $(BIN_DIR)

# 1. C Runtime (crt0.asm) Derleme
$(BIN_DIR)/crt0.o: crt0.asm | $(BIN_DIR)
	$(AS) $(ASFLAGS) $< -o $@

# 2. Settings Uygulamasını (settings.c) Derleme
$(BIN_DIR)/settings.o: settings.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

# 3. Hepsini Bağlayıp settings.elf Oluşturma
$(TARGET): $(OBJS)
	$(LD) $(LDFLAGS) -T $(LDSCRIPT) $(OBJS) -o $@
	@echo "[BUILD SUCCESS] $(TARGET) olusturuldu!"

# Temizlik
clean:
	rm -rf $(BIN_DIR)

.PHONY: all clean