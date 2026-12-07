/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/
#include <drivers/audio/audio_sink.h>

static const struct audio_sink_ops *sinks[AUDIO_SINK_MAX_DRIVERS];
static uint8_t sink_count;
static const struct audio_sink_ops *sink_active;
static uint8_t sink_is_open;
static uint8_t volume_percent = 100;
static uint8_t mute_state;

static int streq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

void audio_sink_init(void)
{
    sink_count = 0;
    sink_active = 0;
    sink_is_open = 0;
}

int audio_sink_register(const struct audio_sink_ops *ops)
{
    if (!ops || !ops->name || !ops->open || !ops->write || !ops->close)
        return AUDIO_E_ARGUMENT;
    if (ops->preferred_rate == 0 || ops->preferred_channels == 0 || ops->preferred_channels > 2)
        return AUDIO_E_ARGUMENT;
    if (sink_count >= AUDIO_SINK_MAX_DRIVERS)
        return AUDIO_E_BUSY;
    for (uint8_t i = 0; i < sink_count; i++) {
        if (streq(sinks[i]->name, ops->name))
            return AUDIO_E_ARGUMENT;
    }
    sinks[sink_count++] = ops;
    return AUDIO_OK;
}

int audio_sink_select(const char *name)
{
    if (sink_is_open) return AUDIO_E_BUSY;

    for (uint8_t i = 0; i < sink_count; i++) {
        const struct audio_sink_ops *s = sinks[i];
        if (name && !streq(s->name, name)) continue;
        if (s->probe && !s->probe()) {
            if (name) return AUDIO_E_NODEVICE;
            continue;
        }
        sink_active = s;
        if (s->set_volume) s->set_volume(volume_percent);
        if (s->set_mute)   s->set_mute(mute_state);
        return AUDIO_OK;
    }
    return AUDIO_E_NODEVICE;
}

const char *audio_sink_current_name(void)
{
    return sink_active ? sink_active->name : 0;
}

int audio_sink_preferred(struct audio_format *out)
{
    if (!out) return AUDIO_E_ARGUMENT;
    if (!sink_active) return AUDIO_E_NODEVICE;
    out->sample_rate = sink_active->preferred_rate;
    out->channels    = sink_active->preferred_channels;
    return AUDIO_OK;
}

int audio_sink_open(const struct audio_format *fmt)
{
    int rc;
    if (!fmt || fmt->channels == 0 || fmt->channels > 2 || fmt->sample_rate == 0)
        return AUDIO_E_ARGUMENT;
    if (!sink_active && audio_sink_select(0) != AUDIO_OK)
        return AUDIO_E_NODEVICE;
    if (sink_is_open) return AUDIO_E_BUSY;

    rc = sink_active->open(fmt);
    if (rc != AUDIO_OK) return rc;
    sink_is_open = 1;
    return AUDIO_OK;
}

int audio_sink_write(const int16_t *interleaved, uint32_t frames, uint8_t channels)
{
    uint32_t done = 0;
    uint32_t max;

    if (!sink_is_open || !interleaved || channels == 0 || channels > 2)
        return AUDIO_E_ARGUMENT;

    max = sink_active->max_frames_per_write ? sink_active->max_frames_per_write : frames;
    if (max == 0) return AUDIO_E_ARGUMENT;

    while (done < frames) {
        uint32_t chunk = frames - done;
        int rc;
        if (chunk > max) chunk = max;
        rc = sink_active->write(interleaved + done * channels, chunk);
        if (rc < 0) return rc;
        if (rc == 0) return AUDIO_E_TIMEOUT;
        done += (uint32_t)rc;
    }
    return (int)done;
}

void audio_sink_close(void)
{
    if (!sink_is_open) return;
    sink_active->close();
    sink_is_open = 0;
}

void audio_sink_set_volume(uint8_t percent)
{
    if (percent > 100) percent = 100;
    volume_percent = percent;
    if (sink_active && sink_active->set_volume) sink_active->set_volume(percent);
}

void audio_sink_set_mute(uint8_t mute)
{
    mute_state = mute ? 1 : 0;
    if (sink_active && sink_active->set_mute) sink_active->set_mute(mute_state);
}