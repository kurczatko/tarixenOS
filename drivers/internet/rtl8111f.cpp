/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <drivers/internet/rtl8111f.h>

#define RTL8111F_BARRIER() __asm__ volatile("" : : : "memory")

#define RTL8111F_POLL_LIMIT 200000U

struct rtl8111f_desc {
    volatile uint32_t opts1;
    volatile uint32_t opts2;
    volatile uint32_t addr_lo;
    volatile uint32_t addr_hi;
};

static inline void rtl8111f_outb(uint16_t port, uint8_t value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline void rtl8111f_outl(uint16_t port, uint32_t value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint32_t rtl8111f_inl(uint16_t port)
{
    uint32_t value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static uint32_t rtl8111f_pci_read32(uint8_t bus, uint8_t slot, uint8_t function, uint8_t offset)
{
    uint32_t address = 0x80000000U | ((uint32_t)bus << 16) |
                       ((uint32_t)slot << 11) | ((uint32_t)function << 8) |
                       (offset & 0xFCU);
    rtl8111f_outl(0xCF8U, address);
    return rtl8111f_inl(0xCFCU);
}

static void rtl8111f_pci_write32(uint8_t bus, uint8_t slot, uint8_t function,
                                 uint8_t offset, uint32_t value)
{
    uint32_t address = 0x80000000U | ((uint32_t)bus << 16) |
                       ((uint32_t)slot << 11) | ((uint32_t)function << 8) |
                       (offset & 0xFCU);
    rtl8111f_outl(0xCF8U, address);
    rtl8111f_outl(0xCFCU, value);
}

static volatile uint8_t *rtl8111f_mmio = 0;
static uint8_t rtl8111f_mac[6];
static uint8_t rtl8111f_ready = 0;
static uint32_t rtl8111f_rx_cur = 0;
static uint32_t rtl8111f_tx_cur = 0;
static struct rtl8111f_stats rtl8111f_stats_data = {};

static struct rtl8111f_desc rtl8111f_rx_ring[RTL8111F_RX_DESC_COUNT] __attribute__((aligned(256)));
static struct rtl8111f_desc rtl8111f_tx_ring[RTL8111F_TX_DESC_COUNT] __attribute__((aligned(256)));
static uint8_t rtl8111f_rx_bufs[RTL8111F_RX_DESC_COUNT][RTL8111F_RX_BUF_SIZE] __attribute__((aligned(16)));
static uint8_t rtl8111f_tx_bufs[RTL8111F_TX_DESC_COUNT][RTL8111F_TX_BUF_SIZE] __attribute__((aligned(16)));

static inline uint32_t rtl8111f_dma(const void *p)
{
    return (uint32_t)(uintptr_t)p;
}

static inline uint8_t rtl8111f_mmio_read8(uint16_t off)
{
    return *(volatile uint8_t *)(rtl8111f_mmio + off);
}

static inline uint16_t rtl8111f_mmio_read16(uint16_t off)
{
    return *(volatile uint16_t *)(rtl8111f_mmio + off);
}

static inline uint32_t rtl8111f_mmio_read32(uint16_t off)
{
    return *(volatile uint32_t *)(rtl8111f_mmio + off);
}

static inline void rtl8111f_mmio_write8(uint16_t off, uint8_t value)
{
    *(volatile uint8_t *)(rtl8111f_mmio + off) = value;
}

static inline void rtl8111f_mmio_write16(uint16_t off, uint16_t value)
{
    *(volatile uint16_t *)(rtl8111f_mmio + off) = value;
}

static inline void rtl8111f_mmio_write32(uint16_t off, uint32_t value)
{
    *(volatile uint32_t *)(rtl8111f_mmio + off) = value;
}

static void rtl8111f_delay_us(uint32_t us)
{
    while (us--) rtl8111f_outb(0x80U, 0U);
}

static uint32_t rtl8111f_mem_bar(uint8_t bus, uint8_t slot, uint8_t func)
{
    static const uint8_t offsets[2] = { 0x18U, 0x10U };

    for (uint32_t i = 0U; i < 2U; i++) {
        uint32_t bar = rtl8111f_pci_read32(bus, slot, func, offsets[i]);
        if (bar == 0U || bar == 0xFFFFFFFFU) continue;
        if (bar & 1U) continue;                          /* I/O space - pomijamy */
        if (((bar >> 1) & 3U) == 2U) {                   /* BAR 64-bit */
            uint32_t hi = rtl8111f_pci_read32(bus, slot, func, (uint8_t)(offsets[i] + 4U));
            if (hi != 0U) continue;                      /* powyżej 4 GB - nieobsługiwane */
        }
        return bar & 0xFFFFFFF0U;
    }
    return 0U;
}

static int rtl8111f_find_device(void)
{
    for (uint16_t bus = 0; bus < 256U; bus++) {
        for (uint8_t slot = 0; slot < 32U; slot++) {
            for (uint8_t func = 0; func < 8U; func++) {
                uint32_t id0 = rtl8111f_pci_read32((uint8_t)bus, slot, func, 0x00U);
                uint16_t vendor = (uint16_t)id0;
                uint16_t device = (uint16_t)(id0 >> 16);
                if (vendor == 0xFFFFU || vendor == 0x0000U) continue;
                if (vendor != RTL8111F_VENDOR_ID) continue;
                if (device != RTL8111F_DEVICE_ID &&
                    device != RTL8111F_DEVICE_ID_VAR1 &&
                    device != RTL8111F_DEVICE_ID_VAR2 &&
                    device != RTL8111F_DEVICE_ID_VAR3 &&
                    device != RTL8111F_DEVICE_ID_VAR4) continue;

                uint32_t base = rtl8111f_mem_bar((uint8_t)bus, slot, func);
                if (base == 0U) continue;

                /* Memory space (bit 1) + bus master (bit 2). */
                uint32_t command = rtl8111f_pci_read32((uint8_t)bus, slot, func, 0x04U);
                rtl8111f_pci_write32((uint8_t)bus, slot, func, 0x04U, command | 0x00000006U);

                rtl8111f_mmio = (volatile uint8_t *)(uintptr_t)base;
                return 1;
            }
        }
    }
    return 0;
}

static int rtl8111f_mac_read(void)
{
    uint8_t mac[6];
    uint32_t nonzero = 0U;
    for (uint32_t i = 0U; i < 6U; i++) {
        mac[i] = rtl8111f_mmio_read8((uint16_t)(RTL8111F_REG_IDR0 + i));
        nonzero |= mac[i];
    }
    if (nonzero == 0U) return 0;
    for (uint32_t i = 0U; i < 6U; i++) rtl8111f_mac[i] = mac[i];
    return 1;
}

static int rtl8111f_reset(void)
{
    rtl8111f_mmio_write8(RTL8111F_REG_CR, RTL8111F_CR_RST);
    for (uint32_t wait = 0U; wait < RTL8111F_POLL_LIMIT; wait++) {
        if (!(rtl8111f_mmio_read8(RTL8111F_REG_CR) & RTL8111F_CR_RST)) return 1;
    }
    return 0;
}

static void rtl8111f_unlock_config(void)
{
    rtl8111f_mmio_write8(RTL8111F_REG_CFG9346, RTL8111F_CFG9346_UNLOCK);
}

static void rtl8111f_lock_config(void)
{
    rtl8111f_mmio_write8(RTL8111F_REG_CFG9346, RTL8111F_CFG9346_LOCK);
}

static uint16_t rtl8111f_phy_read(uint8_t reg)
{
    rtl8111f_mmio_write32(RTL8111F_REG_PHYAR, (uint32_t)(reg & 0x1FU) << 16U);
    for (uint32_t wait = 0U; wait < 2000U; wait++) {
        uint32_t v = rtl8111f_mmio_read32(RTL8111F_REG_PHYAR);
        if (v & RTL8111F_PHYAR_FLAG) return (uint16_t)(v & RTL8111F_PHYAR_DATA_MASK);
        rtl8111f_delay_us(1U);
    }
    return 0U;
}

static void rtl8111f_phy_write(uint8_t reg, uint16_t value)
{
    rtl8111f_mmio_write32(RTL8111F_REG_PHYAR,
                          RTL8111F_PHYAR_FLAG |
                          ((uint32_t)(reg & 0x1FU) << 16U) |
                          (uint32_t)value);
    for (uint32_t wait = 0U; wait < 2000U; wait++) {
        if (!(rtl8111f_mmio_read32(RTL8111F_REG_PHYAR) & RTL8111F_PHYAR_FLAG)) return;
        rtl8111f_delay_us(1U);
    }
}

static void rtl8111f_rings_init(void)
{
    for (uint32_t i = 0U; i < RTL8111F_RX_DESC_COUNT; i++) {
        uint32_t eor = (i == RTL8111F_RX_DESC_COUNT - 1U) ? RTL8111F_DESC_EOR : 0U;
        rtl8111f_rx_ring[i].opts2 = 0U;
        rtl8111f_rx_ring[i].addr_lo = rtl8111f_dma(&rtl8111f_rx_bufs[i][0]);
        rtl8111f_rx_ring[i].addr_hi = 0U;
        RTL8111F_BARRIER();
        rtl8111f_rx_ring[i].opts1 = RTL8111F_DESC_OWN | eor | RTL8111F_RX_BUF_SIZE;
    }
    for (uint32_t i = 0U; i < RTL8111F_TX_DESC_COUNT; i++) {
        uint32_t eor = (i == RTL8111F_TX_DESC_COUNT - 1U) ? RTL8111F_DESC_EOR : 0U;
        rtl8111f_tx_ring[i].opts2 = 0U;
        rtl8111f_tx_ring[i].addr_lo = rtl8111f_dma(&rtl8111f_tx_bufs[i][0]);
        rtl8111f_tx_ring[i].addr_hi = 0U;
        rtl8111f_tx_ring[i].opts1 = eor;        /* bez OWN: własność hosta */
    }
    rtl8111f_rx_cur = 0U;
    rtl8111f_tx_cur = 0U;
    RTL8111F_BARRIER();
}

#ifdef __cplusplus
extern "C" {
#endif

int rtl8111f_init(void)
{
    if (rtl8111f_ready) return 1;
    if (!rtl8111f_find_device()) return 0;

    if (!rtl8111f_reset()) return 0;
    if (!rtl8111f_mac_read()) return 0;

    /* Wyłącz przerwania - praca w trybie pollingu. */
    rtl8111f_mmio_write16(RTL8111F_REG_IMR, 0x0000U);
    rtl8111f_mmio_write16(RTL8111F_REG_ISR, 0xFFFFU);

    rtl8111f_unlock_config();

    /* Tryb C+ i maksymalny rozmiar ramki. */
    uint16_t cplus = rtl8111f_mmio_read16(RTL8111F_REG_CPLUSCMD);
    rtl8111f_mmio_write16(RTL8111F_REG_CPLUSCMD, (uint16_t)(cplus | RTL8111F_CPLUS_PCIMULRW));
    rtl8111f_mmio_write16(RTL8111F_REG_RMS, (uint16_t)RTL8111F_MAX_FRAME_RMS);

    /* Pierścienie deskryptorów. */
    rtl8111f_rings_init();
    rtl8111f_mmio_write32(RTL8111F_REG_RDSAR_LO, rtl8111f_dma(&rtl8111f_rx_ring[0]));
    rtl8111f_mmio_write32(RTL8111F_REG_RDSAR_HI, 0U);
    rtl8111f_mmio_write32(RTL8111F_REG_TNPDS_LO, rtl8111f_dma(&rtl8111f_tx_ring[0]));
    rtl8111f_mmio_write32(RTL8111F_REG_TNPDS_HI, 0U);

    /* Filtry odbioru i DMA. */
    rtl8111f_mmio_write32(RTL8111F_REG_RCR, RTL8111F_RCR_DEFAULT);
    rtl8111f_mmio_write32(RTL8111F_REG_TCR, RTL8111F_TCR_DEFAULT);

    /* Multicast: na starcie akceptuj wszystko (potem set_multicast zawęża). */
    rtl8111f_mmio_write32(RTL8111F_REG_MAR0, 0xFFFFFFFFU);
    rtl8111f_mmio_write32(RTL8111F_REG_MAR0 + 4U, 0xFFFFFFFFU);

    rtl8111f_lock_config();

    rtl8111f_stats_data = {};

    /* Włącz RX i TX. */
    rtl8111f_mmio_write8(RTL8111F_REG_CR, (uint8_t)(RTL8111F_CR_RE | RTL8111F_CR_TE));

    rtl8111f_ready = 1;

    (void)rtl8111f_autonegotiate();
    return 1;
}

int rtl8111f_is_ready(void)
{
    return rtl8111f_ready;
}

int rtl8111f_get_mac(uint8_t mac[6])
{
    if (!rtl8111f_ready || !mac) return 0;
    for (uint32_t i = 0U; i < 6U; i++) mac[i] = rtl8111f_mac[i];
    return 1;
}

/* Zwraca 1 przy wysłaniu, 0 przy timeoucie/błędzie, -1 przy złych argumentach. */
int rtl8111f_send(const void *frame, uint16_t length)
{
    if (!rtl8111f_ready || !frame || length == 0 ||
        length > RTL8111F_TX_BUF_SIZE) return -1;

    uint32_t idx = rtl8111f_tx_cur % RTL8111F_TX_DESC_COUNT;
    volatile struct rtl8111f_desc *d = &rtl8111f_tx_ring[idx];

    /* Czekaj, aż karta zwolni deskryptor. */
    uint32_t wait = 0U;
    while ((d->opts1 & RTL8111F_DESC_OWN) && wait < RTL8111F_POLL_LIMIT) wait++;
    if (d->opts1 & RTL8111F_DESC_OWN) {
        rtl8111f_stats_data.tx_errors++;
        return 0;
    }

    const uint8_t *src = (const uint8_t *)frame;
    for (uint32_t i = 0U; i < (uint32_t)length; i++) rtl8111f_tx_bufs[idx][i] = src[i];
    RTL8111F_BARRIER();

    uint32_t eor = (idx == RTL8111F_TX_DESC_COUNT - 1U) ? RTL8111F_DESC_EOR : 0U;
    d->opts1 = RTL8111F_DESC_OWN | RTL8111F_DESC_FS | RTL8111F_DESC_LS | eor |
               ((uint32_t)length & RTL8111F_DESC_LEN_MASK);
    RTL8111F_BARRIER();

    rtl8111f_mmio_write8(RTL8111F_REG_TPPOLL, RTL8111F_TPPOLL_NPQ);
    rtl8111f_tx_cur++;

    /* Czekaj na oddanie deskryptora przez kartę. */
    wait = 0U;
    while ((d->opts1 & RTL8111F_DESC_OWN) && wait < RTL8111F_POLL_LIMIT) wait++;
    if (d->opts1 & RTL8111F_DESC_OWN) {
        rtl8111f_stats_data.tx_errors++;
        return 0;
    }

    rtl8111f_stats_data.tx_packets++;
    rtl8111f_stats_data.tx_bytes += (uint32_t)length;
    return 1;
}

/* Zwraca długość ramki (bez CRC), 0 gdy nic nie ma, -1 przy złych argumentach. */
int rtl8111f_receive(void *frame, uint16_t capacity)
{
    if (!rtl8111f_ready || !frame || capacity == 0) return -1;

    uint32_t idx = rtl8111f_rx_cur % RTL8111F_RX_DESC_COUNT;
    volatile struct rtl8111f_desc *d = &rtl8111f_rx_ring[idx];

    RTL8111F_BARRIER();
    uint32_t opts1 = d->opts1;
    if (opts1 & RTL8111F_DESC_OWN) return 0;   /* karta jeszcze nie oddała */

    rtl8111f_mmio_write16(RTL8111F_REG_ISR, (uint16_t)(RTL8111F_ISR_ROK | RTL8111F_ISR_RER));

    uint32_t len = opts1 & RTL8111F_DESC_LEN_MASK;
    int complete = (opts1 & RTL8111F_DESC_FS) && (opts1 & RTL8111F_DESC_LS);
    int bad = !complete || (opts1 & RTL8111F_DESC_RX_ERR) || len < 4U;

    int result = 0;
    if (bad) {
        rtl8111f_stats_data.rx_errors++;
    } else {
        len -= 4U;                              /* obcinamy CRC */
        if (len > capacity) {
            rtl8111f_stats_data.rx_errors++;
        } else {
            uint8_t *dst = (uint8_t *)frame;
            for (uint32_t i = 0U; i < len; i++) dst[i] = rtl8111f_rx_bufs[idx][i];
            rtl8111f_stats_data.rx_packets++;
            rtl8111f_stats_data.rx_bytes += len;
            result = (int)len;
        }
    }

    /* Oddaj deskryptor karcie. */
    d->opts2 = 0U;
    RTL8111F_BARRIER();
    uint32_t eor = (idx == RTL8111F_RX_DESC_COUNT - 1U) ? RTL8111F_DESC_EOR : 0U;
    d->opts1 = RTL8111F_DESC_OWN | eor | RTL8111F_RX_BUF_SIZE;
    RTL8111F_BARRIER();

    rtl8111f_rx_cur++;
    return result;
}

int rtl8111f_link_up(void)
{
    if (!rtl8111f_ready) return 0;
    return (rtl8111f_mmio_read8(RTL8111F_REG_PHYSTATUS) & RTL8111F_PHYS_LINK) ? 1 : 0;
}

int rtl8111f_link_info(struct rtl8111f_link_info *info)
{
    if (!info || !rtl8111f_ready) return 0;

    uint8_t s = rtl8111f_mmio_read8(RTL8111F_REG_PHYSTATUS);
    info->link_up = (s & RTL8111F_PHYS_LINK) ? 1U : 0U;
    info->full_duplex = (s & RTL8111F_PHYS_FULLDUP) ? 1U : 0U;

    /* BMSR: bit "link" jest zatrzaskowany - czytamy dwa razy. */
    (void)rtl8111f_phy_read(RTL8111F_PHY_REG_BMSR);
    uint16_t bmsr = rtl8111f_phy_read(RTL8111F_PHY_REG_BMSR);
    info->autoneg_done = (bmsr & RTL8111F_BMSR_AN_DONE) ? 1U : 0U;

    if (!info->link_up) info->speed_mbps = 0U;
    else if (s & RTL8111F_PHYS_1000) info->speed_mbps = 1000U;
    else if (s & RTL8111F_PHYS_100) info->speed_mbps = 100U;
    else if (s & RTL8111F_PHYS_10) info->speed_mbps = 10U;
    else info->speed_mbps = 0U;
    return 1;
}

int rtl8111f_speed_mbps(void)
{
    struct rtl8111f_link_info info;
    if (!rtl8111f_link_info(&info)) return 0;
    return (int)info.speed_mbps;
}

int rtl8111f_duplex_full(void)
{
    if (!rtl8111f_ready) return 0;
    return (rtl8111f_mmio_read8(RTL8111F_REG_PHYSTATUS) & RTL8111F_PHYS_FULLDUP) ? 1 : 0;
}

/* Restart auto-negocjacji i czekanie na jej zakończenie (~do 2 s). */
int rtl8111f_autonegotiate(void)
{
    if (!rtl8111f_ready) return 0;

    rtl8111f_phy_write(RTL8111F_PHY_REG_BMCR,
                       (uint16_t)(RTL8111F_BMCR_AUTONEG | RTL8111F_BMCR_RESTART_AN));

    for (uint32_t wait = 0U; wait < 2000U; wait++) {
        (void)rtl8111f_phy_read(RTL8111F_PHY_REG_BMSR);
        uint16_t bmsr = rtl8111f_phy_read(RTL8111F_PHY_REG_BMSR);
        if (bmsr & RTL8111F_BMSR_AN_DONE) break;
        rtl8111f_delay_us(1000U);
    }
    return rtl8111f_link_up();
}

int rtl8111f_reset_link(void)
{
    if (!rtl8111f_ready) return 0;

    rtl8111f_phy_write(RTL8111F_PHY_REG_BMCR, RTL8111F_BMCR_RESET);
    for (uint32_t wait = 0U; wait < 1000U; wait++) {
        if (!(rtl8111f_phy_read(RTL8111F_PHY_REG_BMCR) & RTL8111F_BMCR_RESET)) break;
        rtl8111f_delay_us(100U);
    }
    return rtl8111f_autonegotiate();
}

/*
 * Test loopback w PHY (BMCR bit 14). Ramka musi być adresowana do naszego MAC
 * albo broadcast, bo RCR filtruje odbiór. Zwraca 1 przy zgodności, 0 przy błędzie.
 */
int rtl8111f_loopback_test(const void *frame, uint16_t length)
{
    if (!rtl8111f_ready || !frame || length == 0 ||
        length > RTL8111F_TX_BUF_SIZE) return -1;

    uint16_t bmcr = rtl8111f_phy_read(RTL8111F_PHY_REG_BMCR);
    rtl8111f_phy_write(RTL8111F_PHY_REG_BMCR, (uint16_t)(bmcr | RTL8111F_BMCR_LOOPBACK));

    int ok = 0;
    if (rtl8111f_send(frame, length) == 1) {
        uint8_t result[RTL8111F_RX_BUF_SIZE];
        for (uint32_t wait = 0U; wait < 100000U; wait++) {
            int r = rtl8111f_receive(result, RTL8111F_RX_BUF_SIZE);
            if (r > 0) {
                ok = (r == (int)length);
                const uint8_t *src = (const uint8_t *)frame;
                for (uint32_t i = 0U; ok && i < (uint32_t)length; i++) {
                    if (result[i] != src[i]) ok = 0;
                }
                break;
            }
            rtl8111f_delay_us(10U);
        }
    }

    rtl8111f_phy_write(RTL8111F_PHY_REG_BMCR, bmcr);
    return ok;
}

static uint32_t rtl8111f_crc32_be(const uint8_t *p, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFU;
    for (uint32_t i = 0U; i < len; i++) {
        crc ^= p[i];
        for (uint32_t b = 0U; b < 8U; b++) {
            crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320U) : (crc >> 1);
        }
    }
    return ~crc;
}

void rtl8111f_set_multicast(const uint8_t *addresses, uint32_t count)
{
    if (!rtl8111f_ready) return;

    uint32_t mar[2] = { 0U, 0U };
    if (!addresses) {
        mar[0] = 0xFFFFFFFFU;
        mar[1] = 0xFFFFFFFFU;
    } else {
        for (uint32_t i = 0U; i < count; i++) {
            uint32_t hash = rtl8111f_crc32_be(addresses + i * 6U, 6U) >> 26;
            mar[hash >> 5] |= 1U << (hash & 31U);
        }
    }

    rtl8111f_unlock_config();
    rtl8111f_mmio_write32(RTL8111F_REG_MAR0, mar[0]);
    rtl8111f_mmio_write32(RTL8111F_REG_MAR0 + 4U, mar[1]);
    rtl8111f_lock_config();
}

void rtl8111f_stats_get(struct rtl8111f_stats *out)
{
    if (!out) return;
    *out = rtl8111f_stats_data;
}

void rtl8111f_stats_reset(void)
{
    rtl8111f_stats_data = {};
}

void rtl8111f_shutdown(void)
{
    if (!rtl8111f_ready) return;
    rtl8111f_mmio_write16(RTL8111F_REG_IMR, 0x0000U);
    rtl8111f_mmio_write8(RTL8111F_REG_CR, 0x00U);
    rtl8111f_ready = 0;
}
#ifdef __cplusplus
}
#endif