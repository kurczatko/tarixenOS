#include <drivers/sound/pcspeaker.h>

static const pcspk_note melody[] = {
    { 523, 200 },   /* C5 */
    { 587, 200 },   /* D5 */
    { 659, 200 },   /* E5 */
    {   0, 100 },   /* pauza */
    { 523, 400 },   /* C5 */
};

void dzwiek_startowy(void) {
    pcspk_init();
    pcspk_beep(1000, 150);
    pcspk_play(melody, sizeof(melody) / sizeof(melody[0]));
}