#ifndef KEYBOARD_H
#define KEYBOARD_H

#include <include/printf/types.h>

// porty
#define KEYBOARD_DATA_PORT 0x60
#define KEYBOARD_STATUS_PORT 0x64

#define KEYBOARD_LEFT  1
#define KEYBOARD_RIGHT 2
#define KEYBOARD_UP    3
#define KEYBOARD_DOWN  4
#define KEYBOARD_HOME  5
#define KEYBOARD_END   6
#define KEYBOARD_DEL   7

// funkcje klawiaturowe
void keyboard_init(void);
uint8_t keyboard_dane_dostepne(void);
char keyboard_getchar(void);
uint8_t keyboard_try_getchar(char *character);
void keyboard_discard_pending(void);
uint8_t keyboard_scancode_to_char(uint8_t scancode, uint8_t shift);
uint8_t keyboard_windows_pressed(void);
uint8_t keyboard_ctrl_pressed(void);
uint8_t keyboard_alt_pressed(void);
uint8_t keyboard_shift_pressed(void);

// mapa klawiszy chińska, a nie sory, znaczy angielska (czy tam USAńska)
static const char keyboard_us[128] = {
    0,  0,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',   // klawisze 0-15
    '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n', 0,  // klawisze 16-31
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\',       // klawisze 32-47
    'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' ', 0         // klawisze 48-63
};

// ten uklad tez zostanie wywalony

/* static const char keyboard_pr[128] = {
    0, 0, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
    '\t', 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n', 0,
    'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|',
    'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' ', 0
}; */

#endif

