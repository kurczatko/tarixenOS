/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/
#include <drivers/audio/audio_sink.h>
#include <drivers/audio/mp3.h>
#include <drivers/sound/intel_hd.h>

#define INTEL_HD_RATE   48000u
#define INTEL_HD_CHUNK  1200u

static uint8_t hd_open_flag;

static int intel_hd_sink_probe(void)
{
    return 1;   /* gotowosc sprawdza intel_hda_pcm_start() */
}

static int intel_hd_sink_open(const struct audio_format *fmt)
{
    if (fmt->sample_rate != INTEL_HD_RATE || fmt->channels != 2) return AUDIO_E_FORMAT;
    if (hd_open_flag) return AUDIO_E_BUSY;
    if (intel_hda_pcm_start() != 0) return AUDIO_E_NODEVICE;
    hd_open_flag = 1;
    return AUDIO_OK;
}

static int intel_hd_sink_write(const int16_t *samples, uint32_t frames)
{
    int rc;
    if (!hd_open_flag) return AUDIO_E_BUSY;
    rc = intel_hda_pcm_write(samples, frames);
    return rc < 0 ? AUDIO_E_TIMEOUT : rc;
}

static void intel_hd_sink_close(void)
{
    if (!hd_open_flag) return;
    intel_hda_pcm_stop();
    hd_open_flag = 0;
}

static void intel_hd_sink_set_volume(uint8_t percent)
{
    intel_hda_set_volume(percent);
}

static void intel_hd_sink_set_mute(uint8_t mute)
{
    intel_hda_set_mute(mute);
}

static const struct audio_sink_ops intel_hd_sink_ops = {
    .name                 = "intel_hda",
    .preferred_rate       = INTEL_HD_RATE,
    .preferred_channels   = 2,
    .probe                = intel_hd_sink_probe,
    .open                 = intel_hd_sink_open,
    .write                = intel_hd_sink_write,
    .close                = intel_hd_sink_close,
    .set_volume           = intel_hd_sink_set_volume,
    .set_mute             = intel_hd_sink_set_mute,
    .max_frames_per_write = INTEL_HD_CHUNK,
};

/* Rejestracja karty Intel HDA w odtwarzaczu MP3. */
int intel_hd_sink_init(void)
{
    return mp3_rejestruj(&intel_hd_sink_ops);
}