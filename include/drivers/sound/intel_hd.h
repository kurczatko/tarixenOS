#ifndef INTEL_HDA_H
#define INTEL_HDA_H

#include <include/printf/types.h>

int init_intel_hda(void);
int intel_hda_pcm_start(void);
int intel_hda_pcm_write(const int16_t *stereo, uint32_t frames);
void intel_hda_pcm_stop(void);
void intel_hda_set_volume(uint8_t percent);
uint8_t intel_hda_get_volume(void);
void intel_hda_volume_up(uint8_t step);
void intel_hda_volume_down(uint8_t step);
void intel_hda_set_mute(uint8_t mute);
uint8_t intel_hda_get_mute(void);
void intel_hda_play_tone(uint32_t ms);
void intel_hda_beep(void);

#endif
