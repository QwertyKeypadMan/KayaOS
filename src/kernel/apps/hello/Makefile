# ==============================================================================
# KayaOS Hello (Ring3 Test) App Makefile
# ==============================================================================
CC      := gcc
AS      := nasm
LD      := ld

INC_DIR := ../../../../include
CFLAGS  := -m32 -ffreestanding -fno-pie -fno-stack-protector -I$(INC_DIR)
ASFLAGS := -f elf32
LDFLAGS := -m elf_i386

BIN_DIR  := bin
TARGET   := $(BIN_DIR)/hello.elf
LDSCRIPT := app.ld

OBJS     := $(BIN_DIR)/crt0.o \
            $(BIN_DIR)/hello.o

all: $(TARGET)

$(BIN_DIR):
	@mkdir -p $(BIN_DIR)

$(BIN_DIR)/crt0.o: crt0.asm | $(BIN_DIR)
	$(AS) $(ASFLAGS) $< -o $@

$(BIN_DIR)/hello.o: hello.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(OBJS)
	$(LD) $(LDFLAGS) -T $(LDSCRIPT) $(OBJS) -o $@
	@echo "[BUILD SUCCESS] $(TARGET) olusturuldu!"

clean:
	rm -rf $(BIN_DIR)

.PHONY: all clean
