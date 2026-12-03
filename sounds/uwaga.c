/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <drivers/sound/pcspeaker.h>

/* Para nut rozstrojona o 3 Hz daje falowanie na glosniku bez regulacji glosnosci. */
#define SHIM(f, ms) { (f), (ms) / 2 }, { (f) + 3, (ms) - (ms) / 2 }

/* Nuty: A4=440  E5=659  D5=587  C5=523  G4=392  A5=880 */
static const pcspk_note melody[] = {
    { 880, 120 }, { 0, 40 },
    { 659, 120 }, { 0, 60 },

    /* krotka pauza */
    { 0, 120 },

    SHIM(587, 260),
    { 0, 60 },
    SHIM(523, 360),
};

void uwaga_sound(void) {
    pcspk_init();
    pcspk_play(melody, sizeof(melody) / sizeof(melody[0]));
}