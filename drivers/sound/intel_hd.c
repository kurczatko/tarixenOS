/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*
* nie mozna narzekac bo w porownaniu do audigy2
* to chociaz ma dokumentacje
*/

#include <drivers/sound/intel_hd.h>
#include <include/printf/kprint.h>
#include <include/printf/types.h>



/* ===================== porty I/O ===================== */

static inline void outl(uint16_t port, uint32_t val) {
    __asm__ volatile("outl %0, %1" : : "a"(val), "Nd"(port));
}

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline uint32_t inl(uint16_t port) {
    uint32_t ret;
    __asm__ volatile("inl %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

/* ===================== PCI ===================== */

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA    0xCFC
#define PCI_CLASS_HDA      0x0403   /* klasa 0x04 (multimedia), podklasa 0x03 (HDA) */

static uint32_t pci_read_32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t address = (1U << 31) | ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
                       ((uint32_t)func << 8) | (offset & 0xFC);
    outl(PCI_CONFIG_ADDRESS, address);
    return inl(PCI_CONFIG_DATA);
}

static void pci_write_32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value) {
    uint32_t address = (1U << 31) | ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
                       ((uint32_t)func << 8) | (offset & 0xFC);
    outl(PCI_CONFIG_ADDRESS, address);
    outl(PCI_CONFIG_DATA, value);
}

/* ===================== opóźnienia (przybliżone) ===================== */
/* Pętla zależy od częstotliwości CPU*/

#define HDA_DELAY_LOOPS 10000u

static void hda_delay_ms(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i++) {
        for (volatile uint32_t j = 0; j < HDA_DELAY_LOOPS; j++);
    }
}

/* ===================== rejestry kontrolera HDA ===================== */

#define HDA_GCAP       0x00
#define HDA_VMIN       0x02
#define HDA_VMAJ       0x03
#define HDA_OUTPAY     0x04
#define HDA_INPAY      0x06
#define HDA_GCTL       0x08
#define HDA_WAKEEN     0x0C
#define HDA_STATESTS   0x0E
#define HDA_GSTS       0x10
#define HDA_INTCTL     0x20
#define HDA_IC         0x60
#define HDA_IR         0x64
#define HDA_ICS        0x68

#define HDA_GCTL_CRST  (1u << 0)
#define HDA_ICS_ICB    (1u << 0)   /* immediate command busy */
#define HDA_ICS_IRV    (1u << 1)   /* immediate response valid (RW1C) */

/* rejestry deskryptora strumienia (wyjściowego) — offsety względem sd */
#define HDA_SD_CTL     0x00
#define HDA_SD_LPIB    0x04
#define HDA_SD_CBL     0x08
#define HDA_SD_LVI     0x0C
#define HDA_SD_FIFOS   0x10
#define HDA_SD_FMT     0x12
#define HDA_SD_BDPL    0x18
#define HDA_SD_BDPU    0x1C

#define HDA_SD_CTL_SRST (1u << 0)
#define HDA_SD_CTL_RUN  (1u << 1)

#define HDA_STREAM_TAG  1u                 /* tag 0 jest zarezerwowany */
#define HDA_FMT_VALUE   0x0011u            /* 48 kHz, 16 bit, 2 kanały */

/* ton testowy: 4800 ramek (100 ms), okres 100 ramek -> 480 Hz, całkowita liczba okresów */
#define HDA_TONE_FRAMES  4800u
#define HDA_RING_PERIOD_FRAMES 1200u
#define HDA_TONE_PERIOD  100u
#define HDA_TONE_AMP     12000u

/* typy widgetów (bity 23:20 parametru 0x09) */
#define HDA_WT_OUT       0x0
#define HDA_WT_IN        0x1
#define HDA_WT_MIXER     0x2
#define HDA_WT_SELECTOR  0x3
#define HDA_WT_PIN       0x4

#define HDA_PIN_OUT_EN   0x40u
#define HDA_PIN_HP_EN    0x80u

/* ===================== makra komend ===================== */
/* 12-bitowa komenda: cad[31:28] nid[27:20] verb[19:8] payload[7:0] */
#define HDA_CMD12(cad, nid, verb, payload) \
    (((uint32_t)(cad) << 28) | ((uint32_t)(nid) << 20) | \
     ((uint32_t)(verb) << 8) | ((uint32_t)(payload) & 0xFFu))

/* 4-bitowa komenda z 16-bitowym payloadem: verb[19:16] payload[15:0] */
#define HDA_CMD4(cad, nid, verb, payload) \
    (((uint32_t)(cad) << 28) | ((uint32_t)(nid) << 20) | \
     ((uint32_t)(verb) << 16) | ((uint32_t)(payload) & 0xFFFFu))

struct hda_bdl_entry {
    uint32_t address_low;
    uint32_t address_high;
    uint32_t length;
    uint32_t ioc;
} __attribute__((packed));

struct hda_path {
    uint8_t dac;             /* konwerter DAC */
    uint8_t mid;             /* węzeł pośredni (mixer/selector) lub 0 */
    uint8_t pin_sel;         /* indeks wejścia pinu prowadzący do mid/dac */
    uint8_t mid_sel;         /* indeks wejścia selektora mid prowadzący do dac */
    uint8_t mid_is_selector;
};

/* ===================== stan sterownika ===================== */

static volatile uint8_t *hda_base = 0;    /* MMIO kontrolera */
static volatile uint8_t *hda_sd = 0;      /* deskryptor strumienia wyjściowego */
static uint8_t hda_ready = 0;
static uint8_t hda_cad = 0;               /* adres kodeka */
static uint8_t hda_afg = 0;               /* Audio Function Group */
static uint8_t hda_pin = 0;              /* wybrany pin wyjściowy */
static uint8_t hda_pin_hp = 0;
static struct hda_path hda_out;
static uint32_t hda_dac_amp = 0;          /* parametry wzmocnienia (0x12) */
static uint32_t hda_pin_amp = 0;
static uint8_t hda_hw_vol = 0;            /* 1 = głośność w kodeku */
static uint8_t hda_volume = 50;           /* 0..100 */
static uint8_t hda_muted = 0;

static uint32_t hda_tone[HDA_TONE_FRAMES] __attribute__((aligned(128)));
static struct hda_bdl_entry hda_bdl[4] __attribute__((aligned(128)));
static uint32_t hda_pcm_write_frame;
static uint8_t hda_pcm_active;

/* ===================== dostęp do MMIO ===================== */

static inline uint32_t hda_read32(uint32_t reg) {
    return *(volatile uint32_t *)(hda_base + reg);
}

static inline uint16_t hda_read16(uint32_t reg) {
    return *(volatile uint16_t *)(hda_base + reg);
}

static inline void hda_write32(uint32_t reg, uint32_t val) {
    *(volatile uint32_t *)(hda_base + reg) = val;
}

static inline void hda_write16(uint32_t reg, uint16_t val) {
    *(volatile uint16_t *)(hda_base + reg) = val;
}

static inline uint32_t sd_read32(uint32_t off) {
    return *(volatile uint32_t *)(hda_sd + off);
}

static inline void sd_write32(uint32_t off, uint32_t val) {
    *(volatile uint32_t *)(hda_sd + off) = val;
}

static inline void sd_write16(uint32_t off, uint16_t val) {
    *(volatile uint16_t *)(hda_sd + off) = val;
}

/* ===================== komendy do kodeka ===================== */

/* Immediate Command: wysyła komendę i zwraca odpowiedź (0xFFFFFFFF przy błędzie). */
static uint32_t hda_send_verb(uint32_t cmd) {
    int timeout = 100000;

    while ((hda_read16(HDA_ICS) & HDA_ICS_ICB) && --timeout);
    if (timeout <= 0) return 0xFFFFFFFF;

    hda_write16(HDA_ICS, HDA_ICS_IRV);     /* wyczyść poprzednie IRV (RW1C) */
    hda_write32(HDA_IR, cmd);
    hda_write16(HDA_ICS, HDA_ICS_ICB);     /* wyślij */

    timeout = 100000;
    while (!(hda_read16(HDA_ICS) & HDA_ICS_IRV) && --timeout);
    if (timeout <= 0) return 0xFFFFFFFF;

    {
        uint32_t resp = hda_read32(HDA_IR);
        hda_write16(HDA_ICS, HDA_ICS_IRV); /* potwierdź odbiór */
        return resp;
    }
}

/* GET_PARAMETER (0xF00) */
static uint32_t hda_param(uint8_t nid, uint8_t param) {
    return hda_send_verb(HDA_CMD12(hda_cad, nid, 0xF00, param));
}

static uint32_t hda_wcaps(uint8_t nid) {
    return hda_param(nid, 0x09);
}

static uint8_t hda_widget_type(uint8_t nid) {
    return (uint8_t)((hda_wcaps(nid) >> 20) & 0x0F);
}

/* Lista połączeń (0xF02, short form: 4 wpisy po 8 bitów w każdym dword). */
static int hda_conn_list(uint8_t nid, uint8_t *out, int max) {
    uint32_t len = hda_param(nid, 0x0E);
    int n = (int)(len & 0x7F);
    int cnt = 0;

    for (int i = 0; i < n && cnt < max; i += 4) {
        uint32_t v = hda_send_verb(HDA_CMD12(hda_cad, nid, 0xF02, i));
        for (int j = 0; j < 4 && i + j < n && cnt < max; j++) {
            out[cnt++] = (uint8_t)((v >> (8 * j)) & 0xFF);
        }
    }
    return cnt;
}

/* Parametry wzmocnienia wyjścia (0x12). Gdy widget nie ma własnych (bit 2 w 0x09),
   używamy domyślnych z AFG. */
static uint32_t hda_amp_caps(uint8_t nid) {
    uint32_t caps;

    if (hda_wcaps(nid) & (1u << 2)) {
        caps = hda_param(nid, 0x12);
    } else {
        caps = hda_param(hda_afg, 0x12);
    }
    if (caps == 0xFFFFFFFF) return 0;
    return caps;
}

static uint32_t hda_amp_steps(uint32_t caps) {
    return (caps >> 8) & 0x7F;
}

/* ===================== ścieżka audio ===================== */

/* Szuka DAC połączonego z pinem: bezpośrednio lub przez jeden mixer/selector. */
static int hda_find_path(uint8_t pin, struct hda_path *p) {
    uint8_t list[16];
    int n = hda_conn_list(pin, list, 16);

    for (int i = 0; i < n; i++) {
        if (hda_widget_type(list[i]) == HDA_WT_OUT) {
            p->dac = list[i];
            p->mid = 0;
            p->pin_sel = (uint8_t)i;
            p->mid_sel = 0;
            p->mid_is_selector = 0;
            return 1;
        }
    }

    for (int i = 0; i < n; i++) {
        uint8_t mid = list[i];
        uint8_t t = hda_widget_type(mid);
        uint8_t sub[16];
        int m;

        if (t != HDA_WT_MIXER && t != HDA_WT_SELECTOR) continue;

        m = hda_conn_list(mid, sub, 16);
        for (int j = 0; j < m; j++) {
            if (hda_widget_type(sub[j]) == HDA_WT_OUT) {
                p->dac = sub[j];
                p->mid = mid;
                p->pin_sel = (uint8_t)i;
                p->mid_sel = (uint8_t)j;
                p->mid_is_selector = (t == HDA_WT_SELECTOR);
                return 1;
            }
        }
    }
    return 0;
}

static void hda_power_up(uint8_t nid) {
    hda_send_verb(HDA_CMD12(hda_cad, nid, 0x705, 0));   /* D0 */
}

/* ===================== kontroler i kodek ===================== */

static int hda_find_controller(void) {
    for (int bus = 0; bus < 256; bus++) {
        for (int slot = 0; slot < 32; slot++) {
            for (int func = 0; func < 8; func++) {
                uint32_t id, class_rev, bar0, bar1, cmd;

                id = pci_read_32((uint8_t)bus, (uint8_t)slot, (uint8_t)func, 0x00);
                if ((id & 0xFFFF) == 0xFFFF) continue;

                class_rev = pci_read_32((uint8_t)bus, (uint8_t)slot, (uint8_t)func, 0x08);
                if ((class_rev >> 16) != PCI_CLASS_HDA) continue;

                bar0 = pci_read_32((uint8_t)bus, (uint8_t)slot, (uint8_t)func, 0x10);
                if ((bar0 & 0x6) == 0x4) {          /* BAR 64-bit */
                    bar1 = pci_read_32((uint8_t)bus, (uint8_t)slot, (uint8_t)func, 0x14);
                    if (bar1) {
                        kprint("[intel hda] BAR powyzej 4GB nieobslugiwany\n");
                        return 0;
                    }
                }

                /* włącz memory space i bus mastering; status (górne 16 bitów) zerujemy */
                cmd = pci_read_32((uint8_t)bus, (uint8_t)slot, (uint8_t)func, 0x04);
                pci_write_32((uint8_t)bus, (uint8_t)slot, (uint8_t)func, 0x04,
                             (cmd & 0xFFFF) | 0x0006);

                hda_base = (volatile uint8_t *)(uintptr_t)(bar0 & 0xFFFFFFF0);
                return 1;
            }
        }
    }
    return 0;
}

static int hda_reset(void) {
    int t;

    hda_write32(HDA_GCTL, hda_read32(HDA_GCTL) & ~HDA_GCTL_CRST);
    for (t = 0; t < 1000 && (hda_read32(HDA_GCTL) & HDA_GCTL_CRST); t++)
        hda_delay_ms(1);
    if (hda_read32(HDA_GCTL) & HDA_GCTL_CRST) return 0;

    hda_delay_ms(1);
    hda_write32(HDA_GCTL, hda_read32(HDA_GCTL) | HDA_GCTL_CRST);
    for (t = 0; t < 1000 && !(hda_read32(HDA_GCTL) & HDA_GCTL_CRST); t++)
        hda_delay_ms(1);
    if (!(hda_read32(HDA_GCTL) & HDA_GCTL_CRST)) return 0;

    hda_delay_ms(5);    /* czas na inicjalizację kodeków */
    return 1;
}

static int hda_detect_codec(void) {
    for (int t = 0; t < 50; t++) {
        uint16_t st = hda_read16(HDA_STATESTS) & 0x7FFF;
        if (st) {
            int i;
            for (i = 0; i < 15; i++) {
                if (st & (1u << i)) break;
            }
            hda_write16(HDA_STATESTS, st);      /* RW1C — wyczyść wykryte bity */
            hda_cad = (uint8_t)i;
            return 1;
        }
        hda_delay_ms(1);
    }
    return 0;
}

/* Przechodzi drzewo węzłów: root -> AFG -> piny wyjściowe -> DAC. */
static int hda_enumerate(void) {
    uint32_t root = hda_param(0, 0x04);
    uint8_t fg_start = (uint8_t)((root >> 16) & 0xFF);
    uint8_t fg_count = (uint8_t)(root & 0xFF);
    int best_rank = 0;

    hda_afg = 0;
    for (int i = 0; i < fg_count; i++) {
        uint8_t nid = (uint8_t)(fg_start + i);
        if ((hda_param(nid, 0x05) & 0xFF) == 0x01) {   /* 0x01 = Audio Function Group */
            hda_afg = nid;
            break;
        }
    }
    if (!hda_afg) return 0;

    hda_power_up(hda_afg);
    hda_delay_ms(10);

    {
        uint32_t sub = hda_param(hda_afg, 0x04);
        uint8_t w_start = (uint8_t)((sub >> 16) & 0xFF);
        uint8_t w_count = (uint8_t)(sub & 0xFF);

        for (int i = 0; i < w_count; i++) {
            uint8_t nid = (uint8_t)(w_start + i);
            uint32_t pin_caps, cfg;
            uint8_t port, dev, rank;
            struct hda_path p;

            if (hda_widget_type(nid) != HDA_WT_PIN) continue;

            pin_caps = hda_param(nid, 0x0C);
            if (!(pin_caps & (1u << 4))) continue;          /* brak wyjścia */

            cfg = hda_send_verb(HDA_CMD12(hda_cad, nid, 0xF1C, 0));
            port = (uint8_t)((cfg >> 30) & 0x3);
            if (port == 1) continue;                        /* brak fizycznego złącza */

            dev = (uint8_t)((cfg >> 20) & 0x0F);
            rank = (dev == 2) ? 3 : (dev == 1) ? 2 : 1;     /* HP > speaker > line out */
            if (rank <= best_rank) continue;
            if (!hda_find_path(nid, &p)) continue;

            best_rank = rank;
            hda_pin = nid;
            hda_out = p;
            hda_pin_hp = (dev == 2);
        }
    }

    if (!hda_pin) return 0;

    hda_power_up(hda_out.dac);
    hda_power_up(hda_pin);
    if (hda_out.mid) hda_power_up(hda_out.mid);

    hda_dac_amp = hda_amp_caps(hda_out.dac);
    hda_pin_amp = hda_amp_caps(hda_pin);
    hda_hw_vol = (hda_amp_steps(hda_dac_amp) > 0) || (hda_amp_steps(hda_pin_amp) > 0);
    return 1;
}

/* ===================== strumień DMA ===================== */

static void hda_stream_init(void) {
    uint32_t iss = (hda_read32(HDA_GCAP) >> 8) & 0x0F;
    int t;

    /* pierwszy strumień wyjściowy zaraz po strumieniach wejściowych */
    hda_sd = hda_base + 0x80 + iss * 0x20;

    sd_write32(HDA_SD_CTL, sd_read32(HDA_SD_CTL) | HDA_SD_CTL_SRST);
    for (t = 0; t < 1000 && !(sd_read32(HDA_SD_CTL) & HDA_SD_CTL_SRST); t++)
        hda_delay_ms(1);
    sd_write32(HDA_SD_CTL, sd_read32(HDA_SD_CTL) & ~HDA_SD_CTL_SRST);
    for (t = 0; t < 1000 && (sd_read32(HDA_SD_CTL) & HDA_SD_CTL_SRST); t++)
        hda_delay_ms(1);

    for (uint32_t i = 0; i < 4; i++) {
        hda_bdl[i].address_low = (uint32_t)(uintptr_t)(hda_tone + i * HDA_RING_PERIOD_FRAMES);
        hda_bdl[i].address_high = 0;
        hda_bdl[i].length = HDA_RING_PERIOD_FRAMES * sizeof(uint32_t);
        hda_bdl[i].ioc = 1;
    }

    sd_write32(HDA_SD_BDPL, (uint32_t)(uintptr_t)hda_bdl);
    sd_write32(HDA_SD_BDPU, 0);
    sd_write32(HDA_SD_CBL, sizeof(hda_tone));
    sd_write16(HDA_SD_LVI, 3);                  /* cztery okresy w cyklicznym BDL */
    sd_write16(HDA_SD_FMT, HDA_FMT_VALUE);

    /* tag strumienia w bitach 23:20 CTL */
    sd_write32(HDA_SD_CTL, (sd_read32(HDA_SD_CTL) & ~(0xFu << 20)) |
                           ((uint32_t)HDA_STREAM_TAG << 20));
}

static void hda_stream_run(uint8_t on) {
    uint32_t ctl = sd_read32(HDA_SD_CTL);
    int t;

    ctl = (ctl & ~(0xFu << 20)) | ((uint32_t)HDA_STREAM_TAG << 20);
    if (on) ctl |= HDA_SD_CTL_RUN;
    else    ctl &= ~HDA_SD_CTL_RUN;
    sd_write32(HDA_SD_CTL, ctl);

    if (!on) {
        for (t = 0; t < 1000 && (sd_read32(HDA_SD_CTL) & HDA_SD_CTL_RUN); t++)
            hda_delay_ms(1);
    }
}

/* Generuje ton trójkątny 480 Hz (stereo, L = R). amp = 0 oznacza ciszę. */
static void hda_build_tone(uint32_t amp) {
    const int32_t A = (int32_t)amp;
    const int32_t half = (int32_t)(HDA_TONE_PERIOD / 2);

    for (uint32_t i = 0; i < HDA_TONE_FRAMES; i++) {
        int32_t p = (int32_t)(i % HDA_TONE_PERIOD);
        int32_t v;
        uint16_t s;

        if (p < half) v = -A + (2 * A * p) / half;
        else          v =  A - (2 * A * (p - half)) / half;

        s = (uint16_t)(int16_t)v;
        hda_tone[i] = (uint32_t)s | ((uint32_t)s << 16);   /* L w młodszych, R w starszych */
    }
}

/* ===================== konfiguracja kodeka ===================== */

static void hda_codec_setup(void) {
    /* format i strumień dla DAC — muszą zgadzać się ze strumieniem */
    hda_send_verb(HDA_CMD4(hda_cad, hda_out.dac, 0x2, HDA_FMT_VALUE));
    hda_send_verb(HDA_CMD12(hda_cad, hda_out.dac, 0x706, HDA_STREAM_TAG << 4));

    if (hda_out.mid && hda_out.mid_is_selector) {
        hda_send_verb(HDA_CMD12(hda_cad, hda_out.mid, 0x701, hda_out.mid_sel));
    }
    hda_send_verb(HDA_CMD12(hda_cad, hda_pin, 0x701, hda_out.pin_sel));

    hda_send_verb(HDA_CMD12(hda_cad, hda_pin, 0x707,
                            HDA_PIN_OUT_EN | (hda_pin_hp ? HDA_PIN_HP_EN : 0)));
    hda_send_verb(HDA_CMD12(hda_cad, hda_pin, 0x70C, 0x02));   /* EAPD */
}

/* ===================== głośność ===================== */

/* Ustawia wzmocnienie wyjściowe (obie kolumny) i mute dla danego węzła. */
static void hda_set_amp(uint8_t nid, uint32_t caps, uint8_t vol, uint8_t mute) {
    uint32_t steps = hda_amp_steps(caps);
    uint32_t gain;
    uint32_t payload;

    if (!steps) return;

    gain = (steps * vol + 50) / 100;
    payload = (1u << 15) |                   /* output amp */
              (1u << 13) | (1u << 12) |      /* lewy + prawy */
              (mute ? (1u << 7) : 0) |
              (gain & 0x7F);

    hda_send_verb(HDA_CMD4(hda_cad, nid, 0x3, payload));
}

static void hda_apply_volume(void) {
    if (hda_hw_vol) {
        hda_set_amp(hda_out.dac, hda_dac_amp, hda_volume, hda_muted);
        hda_set_amp(hda_pin, hda_pin_amp, hda_volume, hda_muted);
    } else {
        /* programowa głośność: skalujemy próbki tonu */
        uint32_t amp = hda_muted ? 0 : (HDA_TONE_AMP * hda_volume) / 100;
        hda_build_tone(amp);
    }
}

/* ===================== API publiczne ===================== */

int init_intel_hda(void) {
    kprint("[intel hda] wlaczone\n");

    if (!hda_find_controller()) {
        kprint("[intel hda] nie znaleziono kontrolera\n");
        return 0;
    }
    if (!hda_reset()) {
        kprint("[intel hda] blad resetu kontrolera\n");
        return 0;
    }
    if (!hda_detect_codec()) {
        kprint("[intel hda] nie wykryto kodeka\n");
        return 0;
    }
    if (!hda_enumerate()) {
        kprint("[intel hda] nie znaleziono wyjscia audio\n");
        return 0;
    }

    hda_build_tone(HDA_TONE_AMP);
    hda_stream_init();
    hda_codec_setup();
    hda_ready = 1;
    hda_apply_volume();

    if (hda_hw_vol) {
        kprint("[intel hda] gotowe (glosnosc sprzetowa)\n");
    } else {
        kprint("[intel hda] gotowe (glosnosc programowa)\n");
    }
    return 1;
}

/* Ustawia głośność 0..100 (wartości powyżej 100 są przycinane). */
void intel_hda_set_volume(uint8_t percent) {
    if (percent > 100) percent = 100;
    hda_volume = percent;
    if (hda_ready) hda_apply_volume();
}

uint8_t intel_hda_get_volume(void) {
    return hda_volume;
}

void intel_hda_volume_up(uint8_t step) {
    uint32_t v = (uint32_t)hda_volume + step;
    intel_hda_set_volume(v > 100 ? 100 : (uint8_t)v);
}

void intel_hda_volume_down(uint8_t step) {
    intel_hda_set_volume(hda_volume > step ? (uint8_t)(hda_volume - step) : 0);
}

void intel_hda_set_mute(uint8_t mute) {
    hda_muted = mute ? 1 : 0;
    if (hda_ready) hda_apply_volume();
}

uint8_t intel_hda_get_mute(void) {
    return hda_muted;
}

/* Odtwarza ton testowy przez zadany czas (ms). Wymaga udanego init_intel_hda(). */
void intel_hda_play_tone(uint32_t ms) {
    if (!hda_ready) return;
    hda_stream_run(1);
    hda_delay_ms(ms);
    hda_stream_run(0);
}

void intel_hda_beep(void) {
    intel_hda_play_tone(200);
}

/* Odtwarzanie PCM 48 kHz, stereo, signed 16-bit przez cykliczny strumien HDA. */
int intel_hda_pcm_start(void)
{
    if (!hda_ready || hda_pcm_active) return -1;
    for (uint32_t i = 0; i < HDA_TONE_FRAMES; i++) hda_tone[i] = 0;
    hda_pcm_write_frame = 0;
    hda_pcm_active = 1;
    hda_stream_run(1);
    return 0;
}

int intel_hda_pcm_write(const int16_t *stereo, uint32_t frames)
{
    if (!hda_ready || !hda_pcm_active || !stereo || !frames ||
        frames > HDA_RING_PERIOD_FRAMES) return -1;
    uint32_t slot = (hda_pcm_write_frame / HDA_RING_PERIOD_FRAMES) & 3u;
    uint32_t safe_pos = ((slot + 1u) & 3u) * HDA_RING_PERIOD_FRAMES * 4u;
    uint32_t timeout = 10000000u;
    for (;;) {
        uint32_t pos = sd_read32(HDA_SD_LPIB) % sizeof(hda_tone);
        if (slot == 3u ? pos < HDA_RING_PERIOD_FRAMES * 4u : pos >= safe_pos) break;
        if (!--timeout) return -1;
    }
    uint32_t base = slot * HDA_RING_PERIOD_FRAMES;
    for (uint32_t i = 0; i < frames; i++) {
        uint16_t left = (uint16_t)stereo[i * 2u];
        uint16_t right = (uint16_t)stereo[i * 2u + 1u];
        hda_tone[base + i] = (uint32_t)left | ((uint32_t)right << 16);
    }
    for (uint32_t i = frames; i < HDA_RING_PERIOD_FRAMES; i++) hda_tone[base + i] = 0;
    __asm__ volatile("" ::: "memory");
    hda_pcm_write_frame += HDA_RING_PERIOD_FRAMES;
    return (int)frames;
}

void intel_hda_pcm_stop(void)
{
    if (!hda_pcm_active) return;
    /* Ostatni zapis trafia do juz zwolnionego okresu; zaczekaj na jego odtworzenie. */
    uint32_t previous = sd_read32(HDA_SD_LPIB) % sizeof(hda_tone);
    uint32_t timeout = 20000000u;
    while (timeout--) {
        uint32_t current = sd_read32(HDA_SD_LPIB) % sizeof(hda_tone);
        if (current < previous) break; /* pelny obieg bufora po ostatnim zapisie */
        previous = current;
    }
    hda_stream_run(0);
    hda_pcm_active = 0;
}
