#include "kernel/mouse.h"

#include <stdint.h>

#include "kernel/io.h"
#include "kernel/graphics.h"

#define PS2_DATA_PORT 0x60
#define PS2_STATUS_PORT 0x64
#define PS2_COMMAND_PORT 0x64

#define PS2_STATUS_OUTPUT_FULL 0x01
#define PS2_STATUS_INPUT_FULL 0x02
#define PS2_STATUS_AUX_DATA 0x20

#define PS2_CMD_ENABLE_AUX 0xA8
#define PS2_CMD_READ_CONFIG 0x20
#define PS2_CMD_WRITE_CONFIG 0x60
#define PS2_CMD_WRITE_MOUSE 0xD4

#define MOUSE_ACK 0xFA
#define MOUSE_SET_DEFAULTS 0xF6
#define MOUSE_ENABLE_REPORTING 0xF4
#define MOUSE_DISABLE_REPORTING 0xF5
#define MOUSE_SET_SAMPLE_RATE 0xF3
#define MOUSE_GET_ID 0xF2

static bool mouse_ready;
static uint8_t packet_bytes[4];
static int packet_size = 3;
static int packet_index;

static bool wait_input_clear(void)
{
    for (uint32_t i = 0; i < 100000; i++) {
        if ((inb(PS2_STATUS_PORT) & PS2_STATUS_INPUT_FULL) == 0) {
            return true;
        }
        __asm__ __volatile__("pause");
    }
    return false;
}

static bool wait_output_full(void)
{
    for (uint32_t i = 0; i < 100000; i++) {
        if ((inb(PS2_STATUS_PORT) & PS2_STATUS_OUTPUT_FULL) != 0) {
            return true;
        }
        __asm__ __volatile__("pause");
    }
    return false;
}

static bool controller_command(uint8_t command)
{
    if (!wait_input_clear()) {
        return false;
    }
    outb(PS2_COMMAND_PORT, command);
    return true;
}

static bool controller_data(uint8_t data)
{
    if (!wait_input_clear()) {
        return false;
    }
    outb(PS2_DATA_PORT, data);
    return true;
}

static void flush_output(void)
{
    for (uint32_t i = 0; i < 64; i++) {
        if ((inb(PS2_STATUS_PORT) & PS2_STATUS_OUTPUT_FULL) == 0) {
            return;
        }
        (void)inb(PS2_DATA_PORT);
    }
}

static bool mouse_write(uint8_t value)
{
    if (!controller_command(PS2_CMD_WRITE_MOUSE)) {
        return false;
    }

    if (!controller_data(value)) {
        return false;
    }

    if (!wait_output_full()) {
        return false;
    }

    return inb(PS2_DATA_PORT) == MOUSE_ACK;
}

static bool mouse_read_byte(uint8_t *out)
{
    if (out == 0 || !wait_output_full()) {
        return false;
    }
    *out = inb(PS2_DATA_PORT);
    return true;
}

/* Ornekleme hizi "sihirli" dizisi (200, 100, 80) ile IntelliMouse tekerlek
 * modunu acar; ardindan cihaz kimligi okunur. Kimlik 3/4 ise paket 4 bayttir
 * ve 4. bayt tekerlek hareketini tasir. Desteklenmiyorsa 3 baytta kalinir. */
static void mouse_enable_wheel(void)
{
    if (!mouse_write(MOUSE_SET_SAMPLE_RATE) || !mouse_write(200)) return;
    if (!mouse_write(MOUSE_SET_SAMPLE_RATE) || !mouse_write(100)) return;
    if (!mouse_write(MOUSE_SET_SAMPLE_RATE) || !mouse_write(80)) return;

    if (!mouse_write(MOUSE_GET_ID)) return;

    uint8_t id = 0;
    if (mouse_read_byte(&id) && (id == 3 || id == 4)) {
        packet_size = 4;
        kserial_write("[MOUSE] IntelliMouse algilandi (id=");
        kserial_write_dec(id);
        kserial_write("), 4 baytlik tekerlek paketi\n");
    } else {
        kserial_write("[MOUSE] IntelliMouse yok, 3 baytlik paket\n");
    }
}

bool mouse_initialize(void)
{
    mouse_ready = false;
    packet_index = 0;
    packet_size = 3;

    flush_output();

    if (!controller_command(PS2_CMD_ENABLE_AUX)) {
        return false;
    }

    if (!controller_command(PS2_CMD_READ_CONFIG) || !wait_output_full()) {
        return false;
    }

    uint8_t config = inb(PS2_DATA_PORT);
    config &= (uint8_t)~0x20;
    config &= (uint8_t)~0x02;

    if (!controller_command(PS2_CMD_WRITE_CONFIG) || !controller_data(config)) {
        return false;
    }

    if (!mouse_write(MOUSE_SET_DEFAULTS)) {
        return false;
    }

    flush_output();
    mouse_enable_wheel();

    if (!mouse_write(MOUSE_ENABLE_REPORTING)) {
        return false;
    }

    mouse_ready = true;
    return true;
}

void mouse_shutdown(void)
{
    if (mouse_ready) {
        flush_output();
        (void)mouse_write(MOUSE_DISABLE_REPORTING);
    }

    flush_output();
    mouse_ready = false;
    packet_index = 0;
}

bool mouse_poll(mouse_packet_t *packet)
{
    if (!mouse_ready || packet == 0) {
        return false;
    }

    uint8_t status = inb(PS2_STATUS_PORT);
    if ((status & PS2_STATUS_OUTPUT_FULL) == 0 || (status & PS2_STATUS_AUX_DATA) == 0) {
        return false;
    }

    uint8_t byte = inb(PS2_DATA_PORT);
    if (packet_index == 0 && (byte & 0x08) == 0) {
        return false;
    }

    packet_bytes[packet_index++] = byte;
    if (packet_index < packet_size) {
        return false;
    }

    packet_index = 0;
    packet->dx = (int)(int8_t)packet_bytes[1];
    packet->dy = (int)(int8_t)packet_bytes[2];
    packet->wheel = 0;
    if (packet_size >= 4) {
        int w = packet_bytes[3] & 0x0F;   /* 4-bit isaretli tekerlek */
        if (w >= 8) w -= 16;
        /* PS/2 IntelliMouse: negatif deger yukari kaydirma (Linux psmouse
         * da REL_WHEEL icin ayni isaret cevrimini yapar). */
        packet->wheel = -w;
    }
    packet->left_button = (packet_bytes[0] & 0x01) != 0;
    packet->right_button = (packet_bytes[0] & 0x02) != 0;
    packet->middle_button = (packet_bytes[0] & 0x04) != 0;
    packet->overflow = (packet_bytes[0] & 0xC0) != 0;
    return true;
}
