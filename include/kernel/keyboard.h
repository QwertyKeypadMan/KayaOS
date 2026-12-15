#ifndef KERNEL_KEYBOARD_H
#define KERNEL_KEYBOARD_H

#include <stdbool.h>
#include <stdint.h>

char keyboard_read_char(void);
bool keyboard_try_read_char(char *out);
bool keyboard_try_read_event(char *out_char, uint8_t *out_scancode);
/* M5: basma/birakma + modifier'lari da dondurur. */
bool keyboard_try_read_event_ex(char *out_char, uint8_t *out_scancode,
                                bool *out_pressed, uint8_t *out_mods);
uint8_t keyboard_get_mods(void);

#endif
