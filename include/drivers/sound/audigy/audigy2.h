/*
 * prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
 * prosze nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 *
 * Naglowek sterownika Sound Blaster Audigy 2 (EMU10K2).
 */
#ifndef DRIVERS_SOUND_AUDIGY_AUDIGY2_H
#define DRIVERS_SOUND_AUDIGY_AUDIGY2_H

#include <stdint.h>

struct Voice3D {
    int      voice_id;
    uint8_t  active;
    float    pos_x, pos_y, pos_z;
    float    velocity_x, velocity_y, velocity_z;
    float    orientation_x, orientation_y, orientation_z;
    float    gain;
    float    min_distance;
    float    max_distance;
    uint32_t buffer_addr;
    uint32_t buffer_size;
};

struct PcmBuffer {
    void    *dma_addr;
    uint32_t size;
    uint32_t pos;
    uint32_t period;
    uint16_t channels;
    uint32_t rate;
    uint16_t format;
};

struct EaxEnvironment {
    uint32_t room;
    uint32_t room_hf;
    uint32_t reflections;
    uint32_t reflections_delay;
    uint32_t reverb;
    uint32_t reverb_delay;
    uint32_t decay_time;
    uint32_t decay_hf_ratio;
    uint32_t reflections_hf;
    uint32_t reverb_hf;
    uint32_t diffusion;
    uint32_t density;
    uint32_t flags;
};

/* Kontrolki (odpowiedniki kontrolek ALSA z emufx.c). Glosnosc 0..100, tone 0..40, switch 0..1. */
enum AudigyControlId {
    AUDIGY_CTL_PCM_FRONT = 0,
    AUDIGY_CTL_PCM_SURROUND,
    AUDIGY_CTL_PCM_CENTER,
    AUDIGY_CTL_PCM_LFE,
    AUDIGY_CTL_PCM_SIDE,
    AUDIGY_CTL_WAVE,
    AUDIGY_CTL_SYNTH,
    AUDIGY_CTL_FRONT,
    AUDIGY_CTL_SURROUND,
    AUDIGY_CTL_CENTER,
    AUDIGY_CTL_LFE,
    AUDIGY_CTL_SIDE,
    AUDIGY_CTL_MASTER,
    AUDIGY_CTL_TONE_BASS,
    AUDIGY_CTL_TONE_TREBLE,
    AUDIGY_CTL_TONE_SWITCH,
    AUDIGY_CTL_COUNT
};

class Audigy2 {
public:
    Audigy2();
    ~Audigy2();

    static Audigy2* g_instance;
    static Audigy2* instance();

    uint32_t io_base;
    uint8_t  pci_seg;
    uint8_t  pci_bus;
    uint8_t  pci_dev;
    uint8_t  pci_func;
    uint8_t  irq;
    uint8_t  initialized;
    uint32_t voice_mask;
    uint8_t  eax_enabled;
    uint8_t  master_vol;

    Voice3D      voices[64];
    PcmBuffer    playback_buf;
    PcmBuffer    capture_buf;
    EaxEnvironment current_env;

    void init(void);
    void deinit(void);
    void irq_handler(void);
    void mixer_init(void);
    void spdif_init(void);
    void efx_init(void);
    void spatial_mix_update(void);

    uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
    void     pci_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value);
    uint8_t  probe(uint16_t vendor, uint16_t device);

    void     write_direct32(uint32_t offset, uint32_t value);
    uint32_t read_direct32(uint32_t offset);
    void     write_direct16(uint32_t offset, uint16_t value);
    uint16_t read_direct16(uint32_t offset);
    void     write_direct8(uint32_t offset, uint8_t value);
    uint8_t  read_direct8(uint32_t offset);

    void     write_reg(uint32_t reg, uint32_t ch, uint32_t value);
    uint32_t read_reg(uint32_t reg, uint32_t ch);
    void     write_dsp(uint32_t addr, uint32_t value);
    uint32_t read_dsp(uint32_t addr);

    void     ac97_write(uint8_t reg, uint16_t val);
    uint16_t ac97_read(uint8_t reg);

    void dma_alloc(PcmBuffer *buf, uint32_t size);
    void dma_free(PcmBuffer *buf);
    void dma_start_playback(PcmBuffer *buf);
    void dma_stop_playback(PcmBuffer *buf);

    int  pcm_open(uint16_t channels, uint32_t rate, uint16_t format);
    int  pcm_write(const void *data, uint32_t bytes);
    int  pcm_read(void *data, uint32_t bytes);
    void pcm_close(void);

    int  voice3d_alloc(Voice3D *voice);
    void voice3d_free(Voice3D *voice);
    void voice3d_set_position(Voice3D *voice, float x, float y, float z);
    void voice3d_set_velocity(Voice3D *voice, float x, float y, float z);
    void voice3d_set_gain(Voice3D *voice, float gain);
    void voice3d_play(Voice3D *voice, const void *buffer, uint32_t size);
    void voice3d_stop(Voice3D *voice);

    int  eax_set_environment(const EaxEnvironment *env);
    int  eax_enable(uint8_t enable);
    int  eax_set_listener(float x, float y, float z,
                          float fx, float fy, float fz,
                          float ux, float uy, float uz);

    void    set_master_volume(uint8_t percent);
    uint8_t get_master_volume(void);

    /* Kontrolki: set/get wartosci, nazwa i liczba kanalow kontrolki. */
    int         set_control(uint32_t ctl, uint32_t channel, int value);
    int         get_control(uint32_t ctl, uint32_t channel);
    const char *control_name(uint32_t ctl);
    uint32_t    control_channels(uint32_t ctl);

    /* TRAM (tank memory). size_bytes = 0 wylacza pamiec zewnetrzna; max 256 KiB. */
    int tram_setup(uint32_t size_bytes);
    int tram_poke(uint32_t index, uint32_t data, uint32_t addr);
    int tram_peek(uint32_t index, uint32_t *data, uint32_t *addr);
};

extern "C" void audigy2_irq(void);

#endif