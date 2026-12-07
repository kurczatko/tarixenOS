/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/
#ifndef AUDIO_SINK_H
#define AUDIO_SINK_H

#include <include/printf/types.h>

#define AUDIO_SINK_MAX_DRIVERS 8

typedef enum {
    AUDIO_OK          = 0,
    AUDIO_E_ARGUMENT  = -1,
    AUDIO_E_NODEVICE  = -2,
    AUDIO_E_BUSY      = -3,
    AUDIO_E_FORMAT    = -4,
    AUDIO_E_TIMEOUT   = -5,
    AUDIO_E_IO        = -6
} audio_status_t;

/* Format PCM: zawsze signed 16-bit, interleaved. */
struct audio_format {
    uint32_t sample_rate;   /* Hz */
    uint8_t  channels;      /* 1 albo 2 */
};

/* Interfejs, ktory implementuje sterownik karty dzwiekowej. */
struct audio_sink_ops {
    const char *name;

    /* Format, ktory sterownik woli. Player dostosuje dane do niego. */
    uint32_t preferred_rate;
    uint8_t  preferred_channels;

    /* 1 = karta dostepna, 0 = brak. */
    int (*probe)(void);

    /* Otwiera karte w podanym formacie. Moze zwrocic AUDIO_E_FORMAT. */
    int (*open)(const struct audio_format *fmt);

    /* Oddaje 'frames' ramek (frames * channels probek). Blokuje, az bufor przyjmie dane.
     * Zwraca liczbe przyjetych ramek albo kod ujemny. */
    int (*write)(const int16_t *interleaved, uint32_t frames);

    /* Zatrzymuje odtwarzanie i zwalnia karte. */
    void (*close)(void);

    /* Opcjonalne (NULL = brak wsparcia). */
    void (*set_volume)(uint8_t percent);
    void (*set_mute)(uint8_t mute);

    /* Maksymalna liczba ramek w jednym write(). 0 = bez limitu. */
    uint32_t max_frames_per_write;
};

void audio_sink_init(void);
int  audio_sink_register(const struct audio_sink_ops *ops);
int  audio_sink_select(const char *name);            /* NULL = pierwszy dostepny */
const char *audio_sink_current_name(void);
int  audio_sink_preferred(struct audio_format *out);
int  audio_sink_open(const struct audio_format *fmt);
int  audio_sink_write(const int16_t *interleaved, uint32_t frames, uint8_t channels);
void audio_sink_close(void);
void audio_sink_set_volume(uint8_t percent);
void audio_sink_set_mute(uint8_t mute);

#endif /* AUDIO_SINK_H */