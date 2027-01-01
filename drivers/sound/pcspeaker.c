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
#include <stdint.h>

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

/* ===================== przerwania ===================== */

#define EFLAGS_IF  (1u << 9)

/* Wylacza przerwania i zwraca poprzedni EFLAGS. */
static inline uint32_t pcspk_irq_save(void) {
    uint32_t flags;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

/* Wlacza przerwania tylko wtedy, gdy byly wlaczone wczesniej. */
static inline void pcspk_irq_restore(uint32_t flags) {
    if (flags & EFLAGS_IF) __asm__ volatile("sti" : : : "memory");
}

/* Stan odtwarzania w tle, wspolny dla kodu i przerwania timera. */
static const pcspk_note *g_notes = 0;
static uint32_t g_count = 0;
static uint32_t g_index = 0;
static uint32_t g_ticks_left = 0;

static uint32_t pcspk_ms_to_ticks(uint32_t ms) {
    return (ms + 9) / 10;  /* timer 100Hz -> 10ms na tick */
}

/* Czeka aktywnie (blokuje). Dziala tez przy wylaczonych przerwaniach. */
void pcspk_delay_ms(uint32_t ms) {
    uint32_t flags;
    __asm__ volatile("pushfl; popl %0" : "=r"(flags));

    if (!(flags & EFLAGS_IF)) {
        /* timer stoi (np. panika): odczyt portu 0x80 trwa ok. 1 us */
        for (uint32_t i = 0; i < ms * 1000u; i++) (void)pcspk_inb(0x80);
        return;
    }

    uint32_t start = timer_ticks_get();
    uint32_t target_ticks = pcspk_ms_to_ticks(ms);
    while (timer_ticks_get() - start < target_ticks);
}

/* ===================== API ===================== */

void pcspk_init(void) {
    pcspk_stop();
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

/* Pojedynczy dźwięk o zadanej długości. Blokuje; przerywa melodie w tle. */
void pcspk_beep(uint32_t freq, uint32_t ms) {
    pcspk_stop();
    pcspk_on(freq);
    pcspk_delay_ms(ms);
    pcspk_off();
}
static void pcspk_start_note(void) {
    const pcspk_note *n = &g_notes[g_index];

    pcspk_on(n->freq);   /* freq = 0 to pauza */
    g_ticks_left = pcspk_ms_to_ticks(n->ms);
}

/* Rozpoczyna sekwencje nut w tle i od razu wraca.
 * Tablica musi istniec do konca odtwarzania (np. static const).
 * Nowa melodia zastepuje poprzednia. */
void pcspk_play(const pcspk_note *notes, uint32_t count) {
    uint32_t flags = pcspk_irq_save();

    if (!notes || count == 0) {
        g_notes = 0;
        pcspk_off();
    } else {
        g_notes = notes;
        g_count = count;
        g_index = 0;
        pcspk_start_note();
    }

    pcspk_irq_restore(flags);
}

void pcspk_stop(void) {
    uint32_t flags = pcspk_irq_save();

    g_notes = 0;
    pcspk_off();

    pcspk_irq_restore(flags);
}

/* Wolane z przerwania timera co 10 ms. Nie moze blokowac. */
void pcspk_tick(void) {
    if (!g_notes) return;
    if (g_ticks_left > 1) {
        g_ticks_left--;
        return;
    }

    if (++g_index >= g_count) {
        g_notes = 0;
        pcspk_off();
        return;
    }
    pcspk_start_note();
}