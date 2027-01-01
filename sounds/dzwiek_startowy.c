#include <drivers/sound/pcspeaker.h>
static const pcspk_note melody[] = {
    /* wejscie w gore */
    {  622, 120 }, {  784, 120 }, {  932, 120 }, { 1245, 360 },
    {    0,  80 },

    /* spokojna odpowiedz */
    { 1047, 180 }, {  932, 180 }, {  784, 180 }, {  932, 360 },
    {    0,  80 },

    /* final */
    {  622, 100 }, {  784, 100 }, {  932, 100 }, { 1245, 600 },

    /* echo */
    {    0,  90 }, { 1245,  60 },
    {    0, 130 }, { 1245,  40 },
};

void dzwiek_startowy(void) {
    pcspk_init();
    pcspk_play(melody, sizeof(melody) / sizeof(melody[0]));
}