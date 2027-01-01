#include <drivers/input/keyboard.h>
#include <drivers/input/mouse.h>
#include <drivers/usb/keyboard/keyboard.h>
#include <include/printf/types.h>

#define PS2_STAT_OUT_FULL  0x01u  /* w buforze wyjściowym czeka bajt          */
#define PS2_STAT_IN_FULL   0x02u  /* kontroler jeszcze nie przyjął poprzedniego */
#define PS2_STAT_AUX       0x20u  /* bajt pochodzi od myszy (AUX)            */
#define PS2_TIMEOUT        100000u

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    asm volatile ( "inb %1, %0" : "=a" (ret) : "Nd" (port) );
    return ret;
}

/* ------------------------------------------------------------------------- */
/* Stan modyfikatorów                                                        */
/* ------------------------------------------------------------------------- */
static uint8_t shift_pressed;
static uint8_t caps_lock;
static uint8_t extended_scancode;
static uint8_t windows_key_pressed;
static uint8_t ctrl_pressed;
static uint8_t alt_pressed;
static uint8_t altgr_pressed;

/* Kolejka bajtów UTF-8 (znaki AltGr, np. ą = C4 85). Kolejka kołowa 8 bajtów. */
static uint8_t utf8_kolejka[8];
static uint8_t utf8_glowa;
static uint8_t utf8_liczba;

/* Tabela Shift dla klawiszy niebędących literami (litery obsługuje caps/shift) */
static const char keyboard_us_shift[128] = {
    0,    0,   '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
    '\t', 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n', 0,
    'A',  'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0,   '|',
    'Z',  'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0,   '*', 0,   ' ',  0
};

/* ------------------------------------------------------------------------- */
/* Kolejka UTF-8                                                             */
/* ------------------------------------------------------------------------- */
static void utf8_wstaw(uint8_t bajt1, uint8_t bajt2)
{
    if (utf8_liczba > 6) return;
    uint8_t pozycja = (utf8_glowa + utf8_liczba) & 7;
    utf8_kolejka[pozycja] = bajt1;
    utf8_kolejka[(pozycja + 1) & 7] = bajt2;
    utf8_liczba += 2;
}

static uint8_t utf8_pobierz(char *znak)
{
    if (!utf8_liczba) return 0;
    *znak = (char)utf8_kolejka[utf8_glowa];
    utf8_glowa = (utf8_glowa + 1) & 7;
    utf8_liczba--;
    return 1;
}

/* Mapowanie AltGr -> znaki polskie. Zwraca 1 jeśli obsłużono. */
static uint8_t altgr_znak(uint8_t baza, uint8_t wielka)
{
    switch (baza) {
    case 'a': utf8_wstaw(0xC4, wielka ? 0x84 : 0x85); break; /* Ą ą */
    case 'c': utf8_wstaw(0xC4, wielka ? 0x86 : 0x87); break; /* Ć ć */
    case 'e': utf8_wstaw(0xC4, wielka ? 0x98 : 0x99); break; /* Ę ę */
    case 'l': utf8_wstaw(0xC5, wielka ? 0x81 : 0x82); break; /* Ł ł */
    case 'n': utf8_wstaw(0xC5, wielka ? 0x83 : 0x84); break; /* Ń ń */
    case 'o': utf8_wstaw(0xC3, wielka ? 0x93 : 0xB3); break; /* Ó ó */
    case 's': utf8_wstaw(0xC5, wielka ? 0x9A : 0x9B); break; /* Ś ś */
    case 'x': utf8_wstaw(0xC5, wielka ? 0xBB : 0xBC); break; /* Ż ż */
    case 'z': utf8_wstaw(0xC5, wielka ? 0xB9 : 0xBA); break; /* Ź ź */
    default:  return 0;
    }
    return 1;
}

static char skan_na_znak(uint8_t sc, uint8_t shift, uint8_t caps)
{
    if (sc >= 128) return 0;

    char c = keyboard_us[sc];
    if (c >= 'a' && c <= 'z')
        return (shift ^ caps) ? (char)(c - 'a' + 'A') : c;

    return shift ? keyboard_us_shift[sc] : c;
}

uint8_t keyboard_scancode_to_char(uint8_t scancode, uint8_t shift) {
    return (uint8_t)skan_na_znak(scancode, shift, 0);
}

static uint8_t przetworz_scancode(uint8_t sc, char *znak)
{
    if (extended_scancode) {
        extended_scancode = 0;
        switch (sc) {
        case 0x5B: case 0x5C: windows_key_pressed = 1; return 0;
        case 0x38:            altgr_pressed = 1;       return 0;
        case 0xB8:            altgr_pressed = 0;       return 0;
        case 0x1D:            ctrl_pressed = 1;        return 0;
        case 0x9D:            ctrl_pressed = 0;        return 0;
        case 0x4B: *znak = KEYBOARD_LEFT;  return 1;
        case 0x4D: *znak = KEYBOARD_RIGHT; return 1;
        case 0x48: *znak = KEYBOARD_UP;    return 1;
        case 0x50: *znak = KEYBOARD_DOWN;  return 1;
        case 0x47: *znak = KEYBOARD_HOME;  return 1;
        case 0x4F: *znak = KEYBOARD_END;   return 1;
        case 0x53: *znak = KEYBOARD_DEL;   return 1;
        default:   return 0;
        }
    }

    switch (sc) {
    case 0xE0: extended_scancode = 1; return 0;
    case 0x2A: case 0x36: shift_pressed = 1; return 0;
    case 0xAA: case 0xB6: shift_pressed = 0; return 0;
    case 0x1D: ctrl_pressed = 1;  return 0;
    case 0x9D: ctrl_pressed = 0;  return 0;
    case 0x38: alt_pressed = 1;   return 0;
    case 0xB8: alt_pressed = 0;   return 0;
    case 0x3A: caps_lock ^= 1;    return 0;
    default: break;
    }

    if (sc & 0x80) return 0;  /* kod zwolnienia klawisza */

    if (altgr_pressed) {
        if (altgr_znak(keyboard_us[sc], shift_pressed ^ caps_lock))
            return utf8_pobierz(znak);
        /* niezmapowany klawisz z AltGr -> zwykły znak (fall-through) */
    }

    char c = skan_na_znak(sc, shift_pressed, caps_lock);
    if (!c) return 0;
    *znak = c;
    return 1;
}
void keyboard_init(void) {
    uint32_t t = PS2_TIMEOUT;
    while ((inb(KEYBOARD_STATUS_PORT) & PS2_STAT_IN_FULL) && t--) {
        /* czekaj na pusty bufor wejściowy, z limitem czasu */
    }

    /* Opróżnij stary bajt z bufora wyjściowego (ograniczona liczba prób) */
    for (uint8_t i = 0; i < 16; i++) {
        if (!(inb(KEYBOARD_STATUS_PORT) & PS2_STAT_OUT_FULL)) break;
        (void)inb(KEYBOARD_DATA_PORT);
    }

    shift_pressed = caps_lock = extended_scancode = 0;
    windows_key_pressed = ctrl_pressed = alt_pressed = altgr_pressed = 0;
    utf8_glowa = utf8_liczba = 0;
}

uint8_t keyboard_dane_dostepne(void) {
    if (utf8_liczba) return 1;
    if (usb_keyboard_dane_dostepne()) return 1;
    uint8_t st = inb(KEYBOARD_STATUS_PORT);
    return (st & PS2_STAT_OUT_FULL) && !(st & PS2_STAT_AUX);
}

uint8_t keyboard_try_getchar(char *character)
{
    if (utf8_pobierz(character)) return 1;
    if (usb_keyboard_try_getchar(character)) return 1;

    uint8_t st = inb(KEYBOARD_STATUS_PORT);
    if (!(st & PS2_STAT_OUT_FULL) || (st & PS2_STAT_AUX)) return 0;

    return przetworz_scancode(inb(KEYBOARD_DATA_PORT), character);
}

void keyboard_discard_pending(void) {
    char ignored;

    utf8_liczba = 0;

    for (uint8_t i = 0; i < 32; i++) {
        uint8_t st = inb(KEYBOARD_STATUS_PORT);
        if (!(st & PS2_STAT_OUT_FULL) || (st & PS2_STAT_AUX)) break;
        (void)przetworz_scancode(inb(KEYBOARD_DATA_PORT), &ignored);
    }

    utf8_liczba = 0;
}

uint8_t keyboard_windows_pressed(void) {
    uint8_t tmp = windows_key_pressed;
    windows_key_pressed = 0;
    if (usb_keyboard_windows_pressed()) tmp = 1;
    return tmp;
}

uint8_t keyboard_ctrl_pressed(void) {
    uint8_t tmp = ctrl_pressed;
    ctrl_pressed = 0;
    if (usb_keyboard_ctrl_pressed()) tmp = 1;
    return tmp;
}

uint8_t keyboard_alt_pressed(void) {
    uint8_t tmp = alt_pressed;
    alt_pressed = 0;
    if (usb_keyboard_alt_pressed()) tmp = 1;
    return tmp;
}

uint8_t keyboard_shift_pressed(void) {
    if (shift_pressed) return 1;
    return usb_keyboard_shift_pressed();
}

char keyboard_getchar(void) {
    char znak;

    for (;;) {
        mouse_poll();

        if (utf8_pobierz(&znak)) return znak;
        if (usb_keyboard_try_getchar(&znak)) return znak;

        uint8_t st = inb(KEYBOARD_STATUS_PORT);
        if ((st & PS2_STAT_OUT_FULL) && !(st & PS2_STAT_AUX)) {
            if (przetworz_scancode(inb(KEYBOARD_DATA_PORT), &znak))
                return znak;
        }
    }
}