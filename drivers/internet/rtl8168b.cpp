/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <drivers/internet/rtl8168b.h>
#include <stdint.h>

/*funkcje i/o portow*/

static inline uint32_t inl(uint16_t port)
{
    uint32_t value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outl(uint16_t port, uint32_t value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

/*odczyt i zapis konfiguracji PCI (mechanizm 1)*/

static uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t function, uint8_t offset)
{
    uint32_t address = 0x80000000U | ((uint32_t)bus << 16) |
                       ((uint32_t)slot << 11) | ((uint32_t)function << 8) |
                       (offset & 0xFCU);
    outl(0xCF8, address);
    return inl(0xCFC);
}

static void pci_write32(uint8_t bus, uint8_t slot, uint8_t function,
                        uint8_t offset, uint32_t value)
{
    uint32_t address = 0x80000000U | ((uint32_t)bus << 16) |
                       ((uint32_t)slot << 11) | ((uint32_t)function << 8) |
                       (offset & 0xFCU);
    outl(0xCF8, address);
    outl(0xCFC, value);
}

/*rejestry MMIO RTL8168B*/

enum rtl_reg {
    REG_MAC0        = 0x00,   /*adres MAC, bajty 0-5 (odczyt bajtowy)*/
    REG_MAR0        = 0x08,   /*filtr multicast*/
    REG_TXDESC_LO   = 0x20,   /*adres poczatku pierscienia nadawczego, dolne 32 bity*/
    REG_TXDESC_HI   = 0x24,   /*adres poczatku pierscienia nadawczego, gorne 32 bity*/
    REG_CMD         = 0x37,   /*komenda chipu*/
    REG_TXPOLL      = 0x38,   /*zadanie wyslania z kolejki*/
    REG_IMR         = 0x3C,   /*maska przerwan*/
    REG_ISR         = 0x3E,   /*status przerwan (zapis 1 kasuje bit)*/
    REG_TCR         = 0x40,   /*konfiguracja nadawania*/
    REG_RCR         = 0x44,   /*konfiguracja odbioru*/
    REG_9346CR      = 0x50,   /*odblokowanie rejestrow konfiguracyjnych*/
    REG_PHYSTATUS   = 0x6C,   /*status PHY (link)*/
    REG_RXMAXSIZE   = 0xDA,   /*maksymalny rozmiar odbieranej ramki*/
    REG_CPLUSCMD    = 0xE0,   /*komenda trybu C+*/
    REG_RXDESC_LO   = 0xE4,   /*adres pierscienia odbiorczego, dolne 32 bity*/
    REG_RXDESC_HI   = 0xE8,   /*adres pierscienia odbiorczego, gorne 32 bity*/
    REG_MAXTXPKT    = 0xEC,   /*maksymalny rozmiar pakietu nadawczego (jednostki 128 B)*/
};

/*bity CMD*/

#define CMD_RESET       0x10U
#define CMD_RX_ENABLE   0x08U
#define CMD_TX_ENABLE   0x04U

/*bity ISR (wspolne dla 8169/8168)*/

#define ISR_ROK         0x0001U   /*odbior OK*/
#define ISR_RER         0x0002U   /*blad odbioru*/
#define ISR_TOK         0x0004U   /*nadawanie OK*/
#define ISR_TER         0x0008U   /*blad nadawania*/
#define ISR_LINKCHG     0x0020U   /*zmiana linku*/

/*bity TXPOLL*/

#define TXPOLL_NPQ      0x40U     /*wyslij kolejke nie-priorytetowa*/

/*bity RCR*/

#define RCR_ACCEPT_ALL_PHYS     0x0001U
#define RCR_ACCEPT_MY_PHYS      0x0002U
#define RCR_ACCEPT_MULTICAST    0x0004U
#define RCR_ACCEPT_BROADCAST    0x0008U
#define RCR_ACCEPT_RUNT         0x0010U
#define RCR_ACCEPT_ERR          0x0020U
#define RCR_RX_DMA_UNLIMITED    (7U << 8)   /*bity MXDMA = 111*/

/*bity TCR*/

#define TCR_TX_DMA_UNLIMITED    (7U << 8)
#define TCR_IFG_NORMAL          0x03000000U

/*Cfg9346*/

#define CFG9346_UNLOCK  0xC0U
#define CFG9346_LOCK    0x00U

/*bity CPlusCmd*/

#define CPLUS_PCI_MULRW 0x0008U

/*bity PHYSTATUS*/

#define PHYSTATUS_LINK  0x02U

/*deskryptor 16-bajtowy trybu C+*/

#define DESC_OWN        0x80000000U   /*karta jest wlascicielem*/
#define DESC_EOR        0x40000000U   /*koniec pierscienia*/
#define DESC_FS         0x20000000U   /*pierwszy segment ramki*/
#define DESC_LS         0x10000000U   /*ostatni segment ramki*/
#define DESC_RES        0x00100000U   /*odbior: zbiorczy blad ramki*/
#define DESC_LEN_MASK   0x00003FFFU

/*rozmiary i limity*/

#define RX_DESC_COUNT   16U
#define TX_DESC_COUNT   8U
#define RX_BUF_SIZE     2048U
#define TX_BUF_SIZE     2048U
#define TX_PACKET_MAX   0x3BU         /*0x3B * 128 B ~ 7.5 KB*/
#define ETH_FCS_LEN     4U

#define RTL_VENDOR_ID    0x10ECU
#define RTL_DEVICE_8168  0x8168U   /*RTL8168B/8111B*/
#define RTL_DEVICE_8167  0x8167U
#define RTL_DEVICE_8169  0x8169U
#define RTL_DEVICE_8161  0x8161U
#define RTL_DEVICE_8171  0x8171U
#define RTL_DEVICE_8172  0x8172U

#define RTL_RESET_SPINS  1000U
#define RTL_TX_SPINS     1000000U

/*struktura deskryptora zgodna z ukladem sprzetowym*/

struct rtl_desc {
    volatile uint32_t opts1;
    volatile uint32_t opts2;
    volatile uint32_t addr_lo;
    volatile uint32_t addr_hi;
};

/*stan urzadzenia, pierscienie i bufory (adresy fizyczne = wirtualne, identity mapping)*/

static volatile uint8_t *g_mmio = 0;
static uint8_t g_mac[6];
static uint8_t g_ready = 0;

static struct rtl_desc g_tx_ring[TX_DESC_COUNT] __attribute__((aligned(256)));
static struct rtl_desc g_rx_ring[RX_DESC_COUNT] __attribute__((aligned(256)));
static uint8_t g_tx_bufs[TX_DESC_COUNT][TX_BUF_SIZE] __attribute__((aligned(16)));
static uint8_t g_rx_bufs[RX_DESC_COUNT][RX_BUF_SIZE] __attribute__((aligned(16)));

static uint32_t g_tx_head = 0;
static uint32_t g_rx_cur = 0;

static struct rtl8168b_stats g_stats = {};

/*dostep do MMIO*/

static inline uint32_t mmio_read32(uint16_t offset)
{
    return *(volatile uint32_t *)(g_mmio + offset);
}

static inline void mmio_write32(uint16_t offset, uint32_t value)
{
    *(volatile uint32_t *)(g_mmio + offset) = value;
}

static inline uint16_t mmio_read16(uint16_t offset)
{
    return *(volatile uint16_t *)(g_mmio + offset);
}

static inline void mmio_write16(uint16_t offset, uint16_t value)
{
    *(volatile uint16_t *)(g_mmio + offset) = value;
}

static inline uint8_t mmio_read8(uint16_t offset)
{
    return *(volatile uint8_t *)(g_mmio + offset);
}

static inline void mmio_write8(uint16_t offset, uint8_t value)
{
    *(volatile uint8_t *)(g_mmio + offset) = value;
}

/*pomocnicze*/

static void rtl_delay_us(uint32_t us)
{
    for (uint32_t i = 0; i < us; i++) {
        for (int j = 0; j < 40; j++) {
            __asm__ volatile("" : : : "memory");
        }
    }
}

static inline uint32_t rtl_phys(const void *p)
{
    return (uint32_t)(uintptr_t)p;
}

static inline void rtl_barrier(void)
{
    __asm__ volatile("" : : : "memory");
}

static void rtl_unlock_cfg(void)
{
    mmio_write8(REG_9346CR, CFG9346_UNLOCK);
}

static void rtl_lock_cfg(void)
{
    mmio_write8(REG_9346CR, CFG9346_LOCK);
}

/*szukanie BAR z pamiecia MMIO; RTL8168 ma MMIO w BAR2 (starsze ukl. w BAR1); BAR0 to I/O*/

static uint32_t rtl_find_mmio_bar(uint8_t bus, uint8_t slot, uint8_t func)
{
    static const uint8_t candidates[2] = { 2, 1 };

    for (uint32_t i = 0; i < 2; i++) {
        uint8_t off = (uint8_t)(0x10 + candidates[i] * 4);
        uint32_t bar = pci_read32(bus, slot, func, off);

        if (bar == 0 || bar == 0xFFFFFFFFU) continue;
        if (bar & 1U) continue;                 /*bit0=1: przestrzen I/O*/

        if (((bar >> 1) & 3U) == 2U) {          /*BAR 64-bit*/
            uint32_t hi = pci_read32(bus, slot, func, off + 4);
            if (hi != 0) continue;              /*poza 4 GB, nieosiagalne*/
        }

        uint32_t base = bar & 0xFFFFFFF0U;
        if (base != 0) return base;
    }
    return 0;
}

/*wyszukanie urzadzenia RTL8168B na PCI*/

static int rtl_find_device(void)
{
    for (uint16_t bus = 0; bus < 256; bus++) {
        for (uint8_t slot = 0; slot < 32; slot++) {
            for (uint8_t func = 0; func < 8; func++) {
                uint32_t id0 = pci_read32((uint8_t)bus, slot, func, 0x00);
                uint16_t vendor = (uint16_t)id0;
                uint16_t device = (uint16_t)(id0 >> 16);

                if (vendor == 0xFFFFU || vendor == 0x0000U) continue;
                if (vendor != RTL_VENDOR_ID) continue;
                if (device != RTL_DEVICE_8168 && device != RTL_DEVICE_8167 &&
                    device != RTL_DEVICE_8169 && device != RTL_DEVICE_8161 &&
                    device != RTL_DEVICE_8171 && device != RTL_DEVICE_8172) continue;

                uint32_t base = rtl_find_mmio_bar((uint8_t)bus, slot, func);
                if (base == 0) continue;

                /*wlaczenie Memory Space (bit 1) i Bus Master (bit 2)*/
                uint32_t command = pci_read32((uint8_t)bus, slot, func, 0x04);
                pci_write32((uint8_t)bus, slot, func, 0x04, command | 0x00000006U);

                g_mmio = (volatile uint8_t *)(uintptr_t)base;
                return 1;
            }
        }
    }
    return 0;
}

/*reset chipu: ustawienie bitu RESET i czekanie az sprzet go wyzeruje*/

static int rtl_reset(void)
{
    mmio_write8(REG_CMD, (uint8_t)CMD_RESET);
    for (uint32_t i = 0; i < RTL_RESET_SPINS; i++) {
        if (!(mmio_read8(REG_CMD) & CMD_RESET)) return 1;
        rtl_delay_us(10);
    }
    return 0;
}

/*odczyt adresu MAC*/

static int rtl_read_mac(void)
{
    uint8_t mac[6];
    uint32_t sum = 0;

    for (uint32_t i = 0; i < 6; i++) {
        mac[i] = mmio_read8((uint16_t)(REG_MAC0 + i));
        sum |= mac[i];
    }
    if (sum == 0) return 0;

    for (uint32_t i = 0; i < 6; i++) g_mac[i] = mac[i];
    return 1;
}

/*inicjalizacja pierscieni: nadawczy pusty, odbiorczy oddany karcie*/

static void rtl_init_rings(void)
{
    for (uint32_t i = 0; i < TX_DESC_COUNT; i++) {
        g_tx_ring[i].opts1 = (i == TX_DESC_COUNT - 1) ? DESC_EOR : 0U;
        g_tx_ring[i].opts2 = 0;
        g_tx_ring[i].addr_lo = rtl_phys(g_tx_bufs[i]);
        g_tx_ring[i].addr_hi = 0;
    }

    for (uint32_t i = 0; i < RX_DESC_COUNT; i++) {
        uint32_t eor = (i == RX_DESC_COUNT - 1) ? DESC_EOR : 0U;
        g_rx_ring[i].opts1 = DESC_OWN | eor | (RX_BUF_SIZE & DESC_LEN_MASK);
        g_rx_ring[i].opts2 = 0;
        g_rx_ring[i].addr_lo = rtl_phys(g_rx_bufs[i]);
        g_rx_ring[i].addr_hi = 0;
    }

    g_tx_head = 0;
    g_rx_cur = 0;
}

/*czekanie az karta odda deskryptor (OWN = 0)*/

static int rtl_wait_desc_free(volatile struct rtl_desc *d, uint32_t spins)
{
    for (uint32_t i = 0; i < spins; i++) {
        if (!(d->opts1 & DESC_OWN)) return 1;
    }
    return 0;
}

/*inicjalizacja sterownika*/

int rtl8168b_init(void)
{
    if (g_ready) return 1;
    if (!rtl_find_device()) return 0;

    /*wylaczenie przerwan, tryb polling*/
    mmio_write16(REG_IMR, 0x0000U);

    if (!rtl_reset()) return 0;

    if (!rtl_read_mac()) return 0;

    /*kasowanie oczekujacych przerwan*/
    mmio_write16(REG_ISR, 0xFFFFU);

    rtl_init_rings();

    rtl_unlock_cfg();

    /*tryb C+: transfer PCI multiple read/write*/
    mmio_write16(REG_CPLUSCMD, (uint16_t)(mmio_read16(REG_CPLUSCMD) | CPLUS_PCI_MULRW));

    mmio_write8(REG_MAXTXPKT, (uint8_t)TX_PACKET_MAX);
    mmio_write16(REG_RXMAXSIZE, (uint16_t)RX_BUF_SIZE);

    mmio_write32(REG_TCR, TCR_TX_DMA_UNLIMITED | TCR_IFG_NORMAL);
    mmio_write32(REG_RCR,
                 RCR_ACCEPT_MY_PHYS | RCR_ACCEPT_BROADCAST |
                 RCR_ACCEPT_MULTICAST | RCR_RX_DMA_UNLIMITED);

    /*adresy pierscieni*/
    mmio_write32(REG_TXDESC_LO, rtl_phys(&g_tx_ring[0]));
    mmio_write32(REG_TXDESC_HI, 0);
    mmio_write32(REG_RXDESC_LO, rtl_phys(&g_rx_ring[0]));
    mmio_write32(REG_RXDESC_HI, 0);

    rtl_lock_cfg();

    /*wlaczenie nadawania i odbioru*/
    mmio_write8(REG_CMD, (uint8_t)(CMD_RX_ENABLE | CMD_TX_ENABLE));

    g_ready = 1;
    return 1;
}

/*czy sterownik jest gotowy*/

int rtl8168b_is_ready(void)
{
    return g_ready;
}

/*pobranie adresu MAC*/

int rtl8168b_get_mac(uint8_t mac[6])
{
    if (!g_ready || !mac) return 0;
    for (uint32_t i = 0; i < 6; i++) mac[i] = g_mac[i];
    return 1;
}

/*status linku (true gdy kabel podlaczony)*/

int rtl8168b_link_up(void)
{
    if (!g_ready) return 0;
    return (mmio_read8(REG_PHYSTATUS) & PHYSTATUS_LINK) != 0;
}

/*wyslanie ramki ethernet; czeka na zakonczenie nadawania*/

int rtl8168b_send(const void *frame, uint16_t length)
{
    if (!g_ready || !frame || length == 0 || length > TX_BUF_SIZE) return -1;

    uint32_t idx = g_tx_head;
    volatile struct rtl_desc *d = &g_tx_ring[idx];

    if (!rtl_wait_desc_free(d, RTL_TX_SPINS)) {
        g_stats.tx_errors++;
        return 0;
    }

    const uint8_t *src = (const uint8_t *)frame;
    for (uint32_t i = 0; i < length; i++) {
        g_tx_bufs[idx][i] = src[i];
    }

    d->addr_lo = rtl_phys(g_tx_bufs[idx]);
    d->addr_hi = 0;
    d->opts2 = 0;

    uint32_t opts1 = DESC_FS | DESC_LS | ((uint32_t)length & DESC_LEN_MASK);
    if (idx == TX_DESC_COUNT - 1) opts1 |= DESC_EOR;

    rtl_barrier();
    d->opts1 = opts1 | DESC_OWN;   /*oddanie karcie dopiero po wypelnieniu*/
    rtl_barrier();

    mmio_write8(REG_TXPOLL, TXPOLL_NPQ);

    g_tx_head = (idx + 1) % TX_DESC_COUNT;

    if (!rtl_wait_desc_free(d, RTL_TX_SPINS)) {
        g_stats.tx_errors++;
        return 0;
    }

    g_stats.tx_packets++;
    g_stats.tx_bytes += length;
    return 1;
}

/*odbior ramki; zwraca dlugosc (bez CRC) lub 0 gdy brak danych*/

int rtl8168b_receive(void *frame, uint16_t capacity)
{
    if (!g_ready || !frame || capacity == 0) return -1;

    /*potwierdzenie przerwan zgloszonych przez chip*/
    uint16_t isr = mmio_read16(REG_ISR);
    if (isr) mmio_write16(REG_ISR, isr);

    volatile struct rtl_desc *d = &g_rx_ring[g_rx_cur];
    uint32_t opts1 = d->opts1;

    if (opts1 & DESC_OWN) return 0;   /*karta jeszcze nie oddala ramki*/

    uint32_t len = opts1 & DESC_LEN_MASK;
    int result = 0;

    if (opts1 & DESC_RES) {
        g_stats.rx_errors++;
    } else if (len <= ETH_FCS_LEN || len > RX_BUF_SIZE) {
        g_stats.rx_errors++;
    } else {
        uint32_t payload = len - ETH_FCS_LEN;   /*obcinamy CRC*/

        if (payload > capacity) {
            g_stats.rx_errors++;
        } else {
            const uint8_t *src = g_rx_bufs[g_rx_cur];
            uint8_t *dst = (uint8_t *)frame;
            for (uint32_t i = 0; i < payload; i++) {
                dst[i] = src[i];
            }
            g_stats.rx_packets++;
            g_stats.rx_bytes += payload;
            result = (int)payload;
        }
    }

    /*oddanie deskryptora z powrotem karcie*/
    uint32_t eor = (g_rx_cur == RX_DESC_COUNT - 1) ? DESC_EOR : 0U;
    rtl_barrier();
    d->opts1 = DESC_OWN | eor | (RX_BUF_SIZE & DESC_LEN_MASK);
    rtl_barrier();

    g_rx_cur = (g_rx_cur + 1) % RX_DESC_COUNT;
    return result;
}

/*pobranie statystyk sterownika*/

void rtl8168b_stats_get(struct rtl8168b_stats *out)
{
    if (!out) return;
    *out = g_stats;
}