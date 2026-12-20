# ==============================================================================
# KayaOS filemanager.kapp (M9 dosya yoneticisi Ring3 uygulamasi)
# ==============================================================================
CC      := gcc
AS      := nasm
LD      := ld

ROOT    := ../../..
INC_DIR := $(ROOT)/include
LIBKAYA := $(ROOT)/userspace/libkaya/libkaya.c

CFLAGS  := -m32 -O2 -ffreestanding -fno-pie -fno-stack-protector -fno-builtin \
           -fno-asynchronous-unwind-tables -fno-unwind-tables -I$(INC_DIR)
ASFLAGS := -f elf32
LDFLAGS := -m elf_i386

BIN_DIR  := bin
TARGET   := $(BIN_DIR)/filemanager.elf
LDSCRIPT := app.ld

OBJS := $(BIN_DIR)/crt0.o \
        $(BIN_DIR)/filemanager.o \
        $(BIN_DIR)/libkaya.o \
        $(BIN_DIR)/kcompat.o

all: $(TARGET)

$(BIN_DIR):
	@mkdir -p $(BIN_DIR)

$(BIN_DIR)/crt0.o: crt0.asm | $(BIN_DIR)
	$(AS) $(ASFLAGS) $< -o $@

$(BIN_DIR)/filemanager.o: filemanager.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/libkaya.o: $(LIBKAYA) | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $(LIBKAYA) -o $@

$(BIN_DIR)/kcompat.o: $(ROOT)/userspace/libkaya/kcompat.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(OBJS)
	$(LD) $(LDFLAGS) -T $(LDSCRIPT) $(OBJS) -o $@
	@echo "[BUILD SUCCESS] $(TARGET) olusturuldu!"

clean:
	rm -rf $(BIN_DIR)

.PHONY: all clean
