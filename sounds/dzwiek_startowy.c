#include <drivers/sound/pcspeaker.h>

/* Para nut o tej samej wysokosci, rozstrojonych o 3 Hz: daje falowanie
 * (pseudo-vibrato) na glosniku, ktory nie ma regulacji glosnosci. */
#define SHIM(f, ms) { (f), (ms) / 2 }, { (f) + 3, (ms) - (ms) / 2 }

/* Nuty: Bb4=466  Eb5=622  F5=698  G5=784  Bb5=932  Eb4=311 */
static const pcspk_note melody[] = {
    { 0, 400 },                                   /* cisza na wstep */

    /* rozlozony akord w gore, coraz krotsze odstepy */
    { 466, 160 }, { 622, 160 }, { 698, 160 }, { 932, 240 },
    { 0, 80 },

    /* pierwsze trzymane dzwieki z falowaniem */
    SHIM(622, 900),
    SHIM(698, 500),
    { 0, 140 },

    /* opadajaca fraza */
    { 932, 260 }, { 784, 260 }, { 698, 340 },
    SHIM(622, 1100),
    { 0, 100 },

    /* tremolo na Bb4 - "oddech" przed koncem */
    { 466, 140 }, { 0, 60 },
    { 466, 110 }, { 0, 60 },
    { 466, 80 },  { 0, 40 },
    { 466, 50 },  { 0, 40 },

    /* koncowy akord: niski Eb trzymany z falowaniem, potem cisza */
    SHIM(311, 2000),
    { 0, 300 },
};

void dzwiek_startowy(void) {
    pcspk_init();
    pcspk_play(melody, sizeof(melody) / sizeof(melody[0]));
}