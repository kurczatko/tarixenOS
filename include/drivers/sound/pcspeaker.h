#ifndef PCSPEAKER_H
#define PCSPEAKER_H

#include <stdint.h>

typedef struct {
    uint16_t freq;   /* Hz; 0 = pauza */
    uint16_t ms;     /* czas trwania w milisekundach */
} pcspk_note;

void pcspk_init(void);
void pcspk_on(uint32_t freq);
void pcspk_off(void);
void pcspk_beep(uint32_t freq, uint32_t ms);
void pcspk_play(const pcspk_note *notes, uint32_t count);  /* w tle */
void pcspk_stop(void);
void pcspk_tick(void);   /* tylko dla przerwania timera */

#endif