/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/
#ifndef MP3_DEC_H
#define MP3_DEC_H

#include <include/printf/types.h>
#include <drivers/audio/mp3_huff.h>

#define MP3D_OK          0
#define MP3D_SKIP        1
#define MP3D_NEED_MORE  -1
#define MP3D_BAD        -2

#define MP3_OK                 0
#define MP3_E_UNSUPPORTED     -1
#define MP3_E_AUDIO_DEVICE    -2
#define MP3_E_STREAM          -3

#define MP3D_MAX_PCM    (1152u * 2u)

struct mp3d_info {
    uint32_t sample_rate;
    uint8_t  channels;
    uint16_t samples;     /* probek na kanal w tej ramce */
};

struct mp3d_t {
    uint8_t  res[512];
    uint32_t res_len;
    uint8_t  main[512 + 2560];
    float    overlap[2][576];
    float    synth_v[2][1024];
};

void mp3d_init(struct mp3d_t *d);

int mp3d_decode_frame(struct mp3d_t *d, const uint8_t *buf, uint32_t len,
                      int16_t *pcm, struct mp3d_info *info, uint32_t *consumed);

int mp3_play_file(const char *name);

#endif /* MP3_DEC_H */
