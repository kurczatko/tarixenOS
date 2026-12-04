/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <drivers/network/rtl8111.h>

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA    0xCFC

/* ---- rejestry (offsety MMIO) ---- */
#define RTL_REG_ID0        0x00                     /* MAC, 6 bajtow */
#define RTL_REG_MAR0       0x08                     /* filtr multicast, 8 bajtow */
#define RTL_REG_TX_DESC_L  0x20                     /* TNPDS low */
#define RTL_REG_TX_DESC_H  0x24
#define RTL_REG_COMMAND    0x37
#define RTL_REG_TXPOLL     0x38                     /* TxPoll: NPQ = 0x40 */
#define RTL_REG_IMR        0x3C                     /* 16 bit */
#define RTL_REG_ISR        0x3E                     /* 16 bit */
#define RTL_REG_TCR        0x40
#define RTL_REG_RCR        0x44
#define RTL_REG_9346CR     0x50
#define RTL_REG_CONFIG1    0x52
#define RTL_REG_PHYAR      0x60                     /* dostep do rejestrow PHY (MDIO) */
#define RTL_REG_PHYSTATUS  0x6C                     /* status lacza (8 bit) */
#define RTL_REG_RMS        0xDA                     /* RxMaxSize, 16 bit */
#define RTL_REG_CPLUS_CMD  0xE0                     /* C+ Command, 16 bit (0x54 to Config3!) */
#define RTL_REG_RX_DESC_L  0xE4
#define RTL_REG_RX_DESC_H  0xE8
#define RTL_REG_MTPS       0xEC                     /* Max Transmit Packet Size, 8 bit */

#define CMD_RST            0x10
#define CMD_RE             0x08
#define CMD_TE             0x04
#define TXPOLL_NPQ         0x40

#define CPLUS_PCIMULRW     (1U << 3)
#define CPLUS_RXCHKSUM     (1U << 5)
#define CPLUS_RXVLAN       (1U << 6)

/* RCR */
#define RCR_AAP            (1U << 0)                /* wszystkie adresy (promisc) */
#define RCR_APM            (1U << 1)                /* nasz adres */
#define RCR_AM             (1U << 2)                /* multicast */
#define RCR_AB             (1U << 3)                /* broadcast */
#define RCR_MXDMA_UNLIM    (7U << 8)
#define RCR_RXFTH_NONE     (7U << 13)

/* TCR */
#define TCR_MXDMA_UNLIM    (7U << 8)
#define TCR_LBK_MASK       (3U << 17)
#define TCR_LBK_MAC        (3U << 17)               /* loopback wewnetrzny */
#define TCR_IFG_NORMAL     (3U << 24)

/* PHYSTATUS */
#define PHYST_FULLDUP      0x01
#define PHYST_LINK         0x02
#define PHYST_10M          0x04
#define PHYST_100M         0x08
#define PHYST_1000M        0x10

#define RX_DESC_OWN        (1U << 31)
#define RX_DESC_EOR        (1U << 30)
#define RX_DESC_FS         (1U << 29)
#define RX_DESC_LS         (1U << 28)
#define RX_DESC_RES        (1U << 21)               /* suma bledow ramki */

#define TX_DESC_OWN        (1U << 31)
#define TX_DESC_EOR        (1U << 30)
#define TX_DESC_FS         (1U << 29)
#define TX_DESC_LS         (1U << 28)

#define RX_RING_COUNT      64
#define TX_RING_COUNT      64
#define RX_BUF_SIZE        2048
#define TX_BUF_SIZE        2048
#define RX_MAX_FRAME       1536
#define ETH_MIN_FRAME      60

#ifndef RTL_VIRT_TO_PHYS
#define RTL_VIRT_TO_PHYS(p) ((uint64_t)(uintptr_t)(p))
#endif

struct rtl8111_rx_desc {
    uint32_t opts1;
    uint32_t opts2;
    uint32_t addr_low;
    uint32_t addr_high;
} __attribute__((packed));

struct rtl8111_tx_desc {
    uint32_t opts1;
    uint32_t opts2;
    uint32_t addr_low;
    uint32_t addr_high;
} __attribute__((packed));

static volatile uint8_t *mmio_base;
static uint8_t device_mac[6];
static uint8_t ready;

/* volatile: karta zapisuje do deskryptorow przez DMA */
static volatile struct rtl8111_rx_desc rx_ring[RX_RING_COUNT] __attribute__((aligned(256)));
static volatile struct rtl8111_tx_desc tx_ring[TX_RING_COUNT] __attribute__((aligned(256)));
static uint8_t rx_buffers[RX_RING_COUNT][RX_BUF_SIZE] __attribute__((aligned(16)));
static uint8_t tx_buffers[TX_RING_COUNT][TX_BUF_SIZE] __attribute__((aligned(16)));

static uint32_t rx_cur;
static uint32_t tx_cur;

static struct rtl8111_stats driver_stats;

static inline void mem_barrier(void)
{
    __sync_synchronize();
}

static void outl(uint16_t port, uint32_t value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

static uint32_t inl(uint16_t port)
{
    uint32_t value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t function, uint8_t offset)
{
    uint32_t address = 0x80000000U | ((uint32_t)bus << 16) |
                       ((uint32_t)slot << 11) | ((uint32_t)function << 8) |
                       (offset & 0xFC);
    outl(PCI_CONFIG_ADDRESS, address);
    return inl(PCI_CONFIG_DATA);
}

static void pci_write32(uint8_t bus, uint8_t slot, uint8_t function,
                        uint8_t offset, uint32_t value)
{
    uint32_t address = 0x80000000U | ((uint32_t)bus << 16) |
                       ((uint32_t)slot << 11) | ((uint32_t)function << 8) |
                       (offset & 0xFC);
    outl(PCI_CONFIG_ADDRESS, address);
    outl(PCI_CONFIG_DATA, value);
}

static uint8_t rtl_inb(uint32_t reg)
{
    return *(volatile uint8_t *)(mmio_base + reg);
}

static void rtl_outb(uint32_t reg, uint8_t val)
{
    *(volatile uint8_t *)(mmio_base + reg) = val;
}

static uint16_t rtl_inw(uint32_t reg)
{
    return *(volatile uint16_t *)(mmio_base + reg);
}

static void rtl_outw(uint32_t reg, uint16_t val)
{
    *(volatile uint16_t *)(mmio_base + reg) = val;
}

static uint32_t rtl_inl(uint32_t reg)
{
    return *(volatile uint32_t *)(mmio_base + reg);
}

static void rtl_outl(uint32_t reg, uint32_t val)
{
    *(volatile uint32_t *)(mmio_base + reg) = val;
}

/* ---- PHY (MDIO przez PHYAR) ---- */

static __attribute__((unused)) int rtl_mdio_read(uint8_t reg)
{
    rtl_outl(RTL_REG_PHYAR, (uint32_t)(reg & 0x1F) << 16);
    for (uint32_t t = 0; t < 100000; t++) {
        uint32_t v = rtl_inl(RTL_REG_PHYAR);
        if (v & 0x80000000U) return (int)(v & 0xFFFF); /* flaga=1 => odczyt gotowy */
    }
    return -1;
}

static int rtl_mdio_write(uint8_t reg, uint16_t val)
{
    rtl_outl(RTL_REG_PHYAR, 0x80000000U | ((uint32_t)(reg & 0x1F) << 16) | val);
    for (uint32_t t = 0; t < 100000; t++) {
        if (!(rtl_inl(RTL_REG_PHYAR) & 0x80000000U)) return 1; /* flaga=0 => zapis gotowy */
    }
    return 0;
}

/* ---- PCI ---- */

static int rtl8111_find_device(void)
{
    for (uint16_t bus = 0; bus < 256; bus++) {
        for (uint8_t slot = 0; slot < 32; slot++) {
            uint32_t id0 = pci_read32((uint8_t)bus, slot, 0, 0x00);
            uint16_t vendor = (uint16_t)id0;
            uint16_t device = (uint16_t)(id0 >> 16);
            if (vendor == 0xFFFF) continue;
            if (vendor != 0x10EC) continue;
            if (device != 0x8168 && device != 0x8161 && device != 0x8136 &&
                device != 0x8169 && device != 0x8111) continue;

            /*
             * BAR0 w RTL8111 to PORTY I/O (bit0 = 1), a nie MMIO.
             * Szukamy pierwszego BAR-a pamieciowego (zwykle BAR2),
             * z obsluga 64-bitowych BAR-ow.
             */
            uint64_t mmio = 0;
            for (uint8_t off = 0x10; off <= 0x24; off += 4) {
                uint32_t bar = pci_read32((uint8_t)bus, slot, 0, off);
                if (bar == 0 || bar == 0xFFFFFFFFU) continue;
                if (bar & 1) continue;                 /* port I/O - pomijamy */
                mmio = bar & 0xFFFFFFF0U;
                if (((bar >> 1) & 3) == 2 && off < 0x24) {   /* 64-bit BAR */
                    uint32_t hi = pci_read32((uint8_t)bus, slot, 0, off + 4);
                    mmio |= (uint64_t)hi << 32;
                }
                break;
            }
            if (!mmio) continue;

            mmio_base = (volatile uint8_t *)(uintptr_t)mmio;

            /* Nie zapisuj z powrotem gornych 16 bitow (status, write-1-to-clear) */
            uint32_t cmd = pci_read32((uint8_t)bus, slot, 0, 0x04) & 0xFFFFU;
            pci_write32((uint8_t)bus, slot, 0, 0x04, cmd | 0x7); /* IO | MEM | BUS MASTER */
            return 1;
        }
    }
    return 0;
}

int rtl8111_init(void)
{
    if (ready) return 1;
    if (!rtl8111_find_device()) return 0;

    /* wylacz przerwania i wyczysc status */
    rtl_outw(RTL_REG_IMR, 0x0000);
    rtl_outw(RTL_REG_ISR, 0xFFFF);

    rtl_outb(RTL_REG_COMMAND, CMD_RST);
    uint32_t timeout = 1000000;
    while ((rtl_inb(RTL_REG_COMMAND) & CMD_RST) && --timeout);
    if (!timeout) {
        driver_stats.resets++;
        return 0;
    }

    rtl_outw(RTL_REG_IMR, 0x0000);
    rtl_outw(RTL_REG_ISR, 0xFFFF);

    rtl_outb(RTL_REG_9346CR, 0xC0);   /* odblokuj rejestry Config */

        for (int i = 0; i < 6; i++) {
        device_mac[i] = rtl_inb(RTL_REG_ID0 + i);
    }
    uint16_t cplus = rtl_inw(RTL_REG_CPLUS_CMD);
    cplus &= (uint16_t)~(CPLUS_RXCHKSUM | CPLUS_RXVLAN);
    cplus |= CPLUS_PCIMULRW;
    rtl_outw(RTL_REG_CPLUS_CMD, cplus);

    /* max rozmiar odbieranej ramki - musi miescic sie w RX_BUF_SIZE
       (16384 przekraczalo 14-bitowe pole i bufor) */
    rtl_outw(RTL_REG_RMS, RX_MAX_FRAME);
    rtl_outb(RTL_REG_MTPS, 0x3B);

    rx_cur = 0;
    for (uint32_t i = 0; i < RX_RING_COUNT; i++) {
        uint64_t pa = RTL_VIRT_TO_PHYS(&rx_buffers[i][0]);
        rx_ring[i].opts2 = 0;
        rx_ring[i].addr_low = (uint32_t)pa;
        rx_ring[i].addr_high = (uint32_t)(pa >> 32);
        mem_barrier();
        uint32_t o = RX_DESC_OWN | RX_BUF_SIZE;
        if (i == RX_RING_COUNT - 1) o |= RX_DESC_EOR;
        rx_ring[i].opts1 = o;
    }

    tx_cur = 0;
    for (uint32_t i = 0; i < TX_RING_COUNT; i++) {
        uint64_t pa = RTL_VIRT_TO_PHYS(&tx_buffers[i][0]);
        tx_ring[i].opts2 = 0;
        tx_ring[i].addr_low = (uint32_t)pa;
        tx_ring[i].addr_high = (uint32_t)(pa >> 32);
        mem_barrier();
        tx_ring[i].opts1 = (i == TX_RING_COUNT - 1) ? TX_DESC_EOR : 0;
    }
    mem_barrier();

    /* High przed Low (zapis Low "zatwierdza" adres) */
    uint64_t rx_pa = RTL_VIRT_TO_PHYS(&rx_ring[0]);
    uint64_t tx_pa = RTL_VIRT_TO_PHYS(&tx_ring[0]);
    rtl_outl(RTL_REG_RX_DESC_H, (uint32_t)(rx_pa >> 32));
    rtl_outl(RTL_REG_RX_DESC_L, (uint32_t)rx_pa);
    rtl_outl(RTL_REG_TX_DESC_H, (uint32_t)(tx_pa >> 32));
    rtl_outl(RTL_REG_TX_DESC_L, (uint32_t)tx_pa);

    /* Najpierw wlacz RX/TX, DOPIERO POTEM RCR/TCR (wymog tej rodziny ukladow) */
    rtl_outb(RTL_REG_COMMAND, CMD_RE | CMD_TE);

    rtl_outl(RTL_REG_RCR, RCR_AB | RCR_AM | RCR_APM | RCR_MXDMA_UNLIM | RCR_RXFTH_NONE);
    rtl_outl(RTL_REG_TCR, TCR_IFG_NORMAL | TCR_MXDMA_UNLIM);

    rtl_outl(RTL_REG_MAR0, 0xFFFFFFFF);
    rtl_outl(RTL_REG_MAR0 + 4, 0xFFFFFFFF);

    rtl_outb(RTL_REG_9346CR, 0x00);             /* zablokuj Config */

    ready = 1;
    rtl8111_autonegotiate();
    driver_stats.link_changes++;
    return 1;
}

int rtl8111_is_ready(void)
{
    return ready;
}

int rtl8111_get_mac(uint8_t mac[6])
{
    if (!ready || !mac) return 0;
    for (int i = 0; i < 6; i++) {
        mac[i] = device_mac[i];
    }
    return 1;
}

int rtl8111_send(const void *frame, uint16_t length)
{
    if (!ready || !frame || length == 0 || length > TX_BUF_SIZE) {
        driver_stats.tx_errors++;
        return -1;
    }

    uint32_t idx = tx_cur;
    if (tx_ring[idx].opts1 & TX_DESC_OWN) {
        driver_stats.tx_errors++;
        return 0;
    }

    for (uint16_t i = 0; i < length; i++) {
        tx_buffers[idx][i] = ((const uint8_t *)frame)[i];
    }

    /* dopelnij do minimalnej ramki Ethernet (60 B + CRC dodaje karta) */
    uint16_t tx_len = length;
    while (tx_len < ETH_MIN_FRAME) {
        tx_buffers[idx][tx_len++] = 0;
    }

    uint32_t flags = TX_DESC_OWN | TX_DESC_FS | TX_DESC_LS | (tx_len & 0x3FFF);
    if (idx == TX_RING_COUNT - 1) {
        flags |= TX_DESC_EOR;
    }

    uint64_t pa = RTL_VIRT_TO_PHYS(&tx_buffers[idx][0]);
    tx_ring[idx].addr_low = (uint32_t)pa;
    tx_ring[idx].addr_high = (uint32_t)(pa >> 32);
    tx_ring[idx].opts2 = 0;
    mem_barrier();                      /* dane + adres przed oddaniem OWN karcie */
    tx_ring[idx].opts1 = flags;
    mem_barrier();

    tx_cur = (tx_cur + 1) % TX_RING_COUNT;

    rtl_outb(RTL_REG_TXPOLL, TXPOLL_NPQ);

    driver_stats.tx_packets++;
    driver_stats.tx_bytes += length;
    return 1;
}

int rtl8111_receive(void *frame, uint16_t capacity)
{
    if (!ready || !frame || capacity == 0) return -1;

    uint32_t idx = rx_cur;
    uint32_t opts1 = rx_ring[idx].opts1;

    if (opts1 & RX_DESC_OWN) {
        return 0;
    }
    mem_barrier();                      /* czytaj dane dopiero po sprawdzeniu OWN */

    int result;
    uint16_t pkt_len = (uint16_t)(opts1 & 0x3FFF);

    if ((opts1 & RX_DESC_RES) ||
        (opts1 & (RX_DESC_FS | RX_DESC_LS)) != (RX_DESC_FS | RX_DESC_LS)) {
        /* ramka uszkodzona albo rozlozona na kilka deskryptorow */
        driver_stats.rx_errors++;
        result = 0;
    } else {
        if (pkt_len > 4) {
            pkt_len -= 4;               /* odetnij CRC */
        }
        if (pkt_len <= capacity) {
            for (uint16_t i = 0; i < pkt_len; i++) {
                ((uint8_t *)frame)[i] = rx_buffers[idx][i];
            }
            driver_stats.rx_packets++;
            driver_stats.rx_bytes += pkt_len;
            result = (int)pkt_len;
        } else {
            driver_stats.rx_errors++;
            result = 0;
        }
    }

    uint32_t new_opts = RX_DESC_OWN | RX_BUF_SIZE;
    if (idx == RX_RING_COUNT - 1) {
        new_opts |= RX_DESC_EOR;
    }
    mem_barrier();
    rx_ring[idx].opts1 = new_opts;
    mem_barrier();

    rx_cur = (rx_cur + 1) % RX_RING_COUNT;
    return result;
}

/* ---- stan lacza ---- */

int rtl8111_link_up(void)
{
    if (!ready) return 0;
    return (rtl_inb(RTL_REG_PHYSTATUS) & PHYST_LINK) ? 1 : 0;
}

int rtl8111_speed_mbps(void)
{
    if (!ready) return 0;
    uint8_t st = rtl_inb(RTL_REG_PHYSTATUS);
    if (!(st & PHYST_LINK)) return 0;
    if (st & PHYST_1000M) return 1000;
    if (st & PHYST_100M)  return 100;
    if (st & PHYST_10M)   return 10;
    return 0;
}

int rtl8111_duplex_full(void)
{
    if (!ready) return 0;
    return (rtl_inb(RTL_REG_PHYSTATUS) & PHYST_FULLDUP) ? 1 : 0;
}

int rtl8111_autonegotiate(void)
{
    if (!ready) return 0;
    /* reklamuj 10/100 HD/FD (reg 4) i 1000 HD/FD (reg 9), restart ANEG (reg 0) */
    if (!rtl_mdio_write(4, 0x01E1)) return 0;
    rtl_mdio_write(9, 0x0300);                  /* brak w ukladach 10/100 - ignorujemy blad */
    if (!rtl_mdio_write(0, 0x1200)) return 0;   /* ANEN | RESTART_ANEG */
    return 1;
}

int rtl8111_reset_link(void)
{
    if (!ready) return 0;
    if (!rtl8111_autonegotiate()) return 0;
    driver_stats.link_changes++;
    return 1;
}

int rtl8111_loopback_test(const void *frame, uint16_t length)
{
    if (!ready || !frame || length == 0 || length > 1500) return -1;

    uint32_t old_tcr = rtl_inl(RTL_REG_TCR);
    uint32_t old_rcr = rtl_inl(RTL_REG_RCR);

    /* wewnetrzny loopback MAC + przyjmuj wszystko */
    rtl_outl(RTL_REG_TCR, (old_tcr & ~TCR_LBK_MASK) | TCR_LBK_MAC);
    rtl_outl(RTL_REG_RCR, old_rcr | RCR_AAP);

    /* oproznij zalegle ramki */
    uint8_t rx_buf[1600];
    while (rtl8111_receive(rx_buf, sizeof(rx_buf)) != 0) { }

    int ok = 0;
    uint16_t expect = length < ETH_MIN_FRAME ? ETH_MIN_FRAME : length;

    if (rtl8111_send(frame, length) > 0) {
        for (uint32_t t = 0; t < 1000000 && !ok; t++) {
            int r = rtl8111_receive(rx_buf, sizeof(rx_buf));
            if (r > 0 && (uint16_t)r == expect) {
                int match = 1;
                for (uint16_t i = 0; i < length; i++) {
                    if (((const uint8_t *)frame)[i] != rx_buf[i]) {
                        match = 0;
                        break;
                    }
                }
                if (match) ok = 1;
            }
        }
    }

    rtl_outl(RTL_REG_TCR, old_tcr);
    rtl_outl(RTL_REG_RCR, old_rcr);
    return ok;
}

static uint32_t eth_crc32_be(const uint8_t *data, int len)
{
    uint32_t crc = 0xFFFFFFFFU;
    for (int i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i] << 24;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80000000U) ? (crc << 1) ^ 0x04C11DB7U : (crc << 1);
        }
    }
    return crc;
}

static uint32_t bswap32(uint32_t x)
{
    return (x >> 24) | ((x >> 8) & 0xFF00U) | ((x << 8) & 0xFF0000U) | (x << 24);
}

/*
 * addresses == NULL  -> przepusc wszystkie multicasty
 * addresses != NULL  -> count adresow po 6 bajtow, filtr hashowy (count == 0 => zaden)
 */
void rtl8111_set_multicast(const uint8_t *addresses, uint32_t count)
{
    if (!ready) return;

    uint32_t mar[2] = {0, 0};

    if (!addresses) {
        mar[0] = mar[1] = 0xFFFFFFFFU;
    } else {
        for (uint32_t i = 0; i < count; i++) {
            uint32_t crc = eth_crc32_be(addresses + i * 6, 6);
            uint32_t bit = crc >> 26;               /* 6 gornych bitow CRC */
            mar[bit >> 5] |= 1U << (bit & 31);
        }
    }

    /* w RTL8168/8111 rejestry MAR sa zamienione miejscami i bajtowo odwrocone */
    rtl_outl(RTL_REG_MAR0,     bswap32(mar[1]));
    rtl_outl(RTL_REG_MAR0 + 4, bswap32(mar[0]));
}

void rtl8111_stats_get(struct rtl8111_stats *out)
{
    if (!out) return;
    *out = driver_stats;
}