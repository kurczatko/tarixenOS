/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*
* nareszcie dobrze udokumentowany sprzet a nie jakies mgliste sound blastery
*/

#include <drivers/sound/pcspeaker.h>
#include <include/printf/kprint.h>
#include <kernel/sys/timer.h>

typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;

/* ===================== porty ===================== */

#define PIT_CH2_DATA        0x42
#define PIT_CMD             0x43
#define PC_SPEAKER_PORT     0x61

#define PIT_CLOCK_HZ        1193182u
#define PIT_CMD_CH2_SQUARE  0xB6    /* kanał 2, LSB+MSB, tryb 3, binarny */

#define SPK_GATE_BIT       (1u << 0)   /* bramka kanału 2 PIT */
#define SPK_DATA_BIT       (1u << 1)   /* podłączenie głośnika do kanału 2 */

/* ===================== I/O ===================== */

static inline void pcspk_outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t pcspk_inb(uint16_t port) {
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

void pcspk_delay_ms(uint32_t ms) {
    uint32_t start = timer_ticks_get();
    uint32_t target_ticks = (ms + 9) / 10;  /* timer 100Hz -> 10ms na tick */
    while (timer_ticks_get() - start < target_ticks);
}

/* ===================== API ===================== */

void pcspk_init(void) {
    pcspk_off();
    kprint("[pcspeaker] gotowy\n");
}

/* Włącza ton o zadanej częstotliwości. freq = 0 wycisza. */
void pcspk_on(uint32_t freq) {
    uint32_t div;
    uint8_t v;

    if (freq == 0) {
        pcspk_off();
        return;
    }

    div = PIT_CLOCK_HZ / freq;
    if (div < 1)      div = 1;
    if (div > 0xFFFF) div = 0xFFFF;   /* najniższa częstotliwość ~18.2 Hz */

    pcspk_outb(PIT_CMD, PIT_CMD_CH2_SQUARE);
    pcspk_outb(PIT_CH2_DATA, (uint8_t)(div & 0xFF));
    pcspk_outb(PIT_CH2_DATA, (uint8_t)((div >> 8) & 0xFF));

    v = pcspk_inb(PC_SPEAKER_PORT);
    pcspk_outb(PC_SPEAKER_PORT, v | SPK_GATE_BIT | SPK_DATA_BIT);
}

/* Wycisza głośnik. Zachowuje pozostałe bity portu 0x61. */
void pcspk_off(void) {
    uint8_t v = pcspk_inb(PC_SPEAKER_PORT);
    pcspk_outb(PC_SPEAKER_PORT, v & ~(SPK_GATE_BIT | SPK_DATA_BIT));
}

/* Pojedynczy dźwięk o zadanej długości. */
void pcspk_beep(uint32_t freq, uint32_t ms) {
    pcspk_on(freq);
    pcspk_delay_ms(ms);
    pcspk_off();
}

/* Odtwarza sekwencję nut. Nuta z freq = 0 to pauza. */
void pcspk_play(const pcspk_note *notes, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        if (notes[i].freq) pcspk_on(notes[i].freq);
        else               pcspk_off();

        pcspk_delay_ms(notes[i].ms);
    }
    pcspk_off();
}