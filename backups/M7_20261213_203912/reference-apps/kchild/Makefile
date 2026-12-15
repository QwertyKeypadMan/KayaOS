# ==============================================================================
# KayaOS kchild (M5 cocuk surec testi) uygulama Makefile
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
TARGET   := $(BIN_DIR)/kchild.elf
LDSCRIPT := app.ld

OBJS := $(BIN_DIR)/crt0.o \
        $(BIN_DIR)/kchild.o \
        $(BIN_DIR)/libkaya.o

all: $(TARGET)

$(BIN_DIR):
	@mkdir -p $(BIN_DIR)

$(BIN_DIR)/crt0.o: crt0.asm | $(BIN_DIR)
	$(AS) $(ASFLAGS) $< -o $@

$(BIN_DIR)/kchild.o: kchild.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/libkaya.o: $(LIBKAYA) | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $(LIBKAYA) -o $@

$(TARGET): $(OBJS)
	$(LD) $(LDFLAGS) -T $(LDSCRIPT) $(OBJS) -o $@
	@echo "[BUILD SUCCESS] $(TARGET) olusturuldu!"

clean:
	rm -rf $(BIN_DIR)

.PHONY: all clean
