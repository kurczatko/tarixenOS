/*
 * prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
 * prosze nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 */

#include <drivers/network/rtl8111h.h>
#include <stdint.h>

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA    0xCFC

/* ---- Rejestry ---- */
#define RTL_REG_ID0        0x00
#define RTL_REG_MAR0       0x08
#define RTL_REG_TX_DESC_L  0x20
#define RTL_REG_TX_DESC_H  0x24
#define RTL_REG_COMMAND    0x37
#define RTL_REG_TXPOLL     0x38
#define RTL_REG_IMR        0x3C
#define RTL_REG_ISR        0x3E
#define RTL_REG_TCR        0x40
#define RTL_REG_RCR        0x44
#define RTL_REG_9346CR     0x50
#define RTL_REG_PHYAR      0x60
#define RTL_REG_PHYSTATUS  0x6C
#define RTL_REG_RMS        0xDA   /* RxMaxSize */
#define RTL_REG_CPLUS_CMD  0xE0
#define RTL_REG_RX_DESC_L  0xE4
#define RTL_REG_RX_DESC_H  0xE8
#define RTL_REG_EARLY_TX   0xEC   /* EarlyTxThres*/

#define CMD_RST            0x10
#define CMD_RE             0x08
#define CMD_TE             0x04
#define TXPOLL_NPQ         0x40

#define CPLUS_PCIMULRW     (1U << 3)
#define CPLUS_RXCHKSUM     (1U << 5)

/* RCR */
#define RCR_AAP            (1U << 0)
#define RCR_APM            (1U << 1)
#define RCR_AM             (1U << 2)
#define RCR_AB             (1U << 3)
#define RCR_MXDMA_UNLIM    (7U << 8)
#define RCR_RXFTH_NONE     (7U << 13)

/* TCR */
#define TCR_MXDMA_UNLIM    (7U << 8)
#define TCR_LBK_MASK       (3U << 17)
#define TCR_LBK_MAC        (3U << 17)
#define TCR_IFG_NORMAL     (3U << 24)

/* PHYSTATUS*/
#define PHYST_FULLDUP      0x01
#define PHYST_LINK         0x02
#define PHYST_10M          0x04
#define PHYST_100M         0x08
#define PHYST_1000M        0x10

/* Deskryptory C+ */
#define RX_DESC_OWN        (1U << 31)
#define RX_DESC_EOR        (1U << 30)
#define RX_DESC_FS         (1U << 29)
#define RX_DESC_LS         (1U << 28)
#define RX_DESC_RES        (1U << 21)

#define TX_DESC_OWN        (1U << 31)
#define TX_DESC_EOR        (1U << 30)
#define TX_DESC_FS         (1U << 29)
#define TX_DESC_LS         (1U << 28)

#define DESC_LEN_MASK      0x3FFFU

#define RX_RING_COUNT      256
#define TX_RING_COUNT      256
#define RX_BUF_SIZE        2048          /* RxMaxSize musi byc <= RX_BUF_SIZE */
#define TX_BUF_SIZE        2048
#define ETH_MIN_FRAME      60
#define ETH_CRC_LEN        4

#ifndef RTL_VIRT_TO_PHYS
#define RTL_VIRT_TO_PHYS(p) ((uint64_t)(uintptr_t)(p))
#endif

struct rtl8111h_rx_desc {
    uint32_t opts1;
    uint32_t opts2;
    uint32_t addr_low;
    uint32_t addr_high;
} __attribute__((packed));

struct rtl8111h_tx_desc {
    uint32_t opts1;
    uint32_t opts2;
    uint32_t addr_low;
    uint32_t addr_high;
} __attribute__((packed));

static volatile uint8_t *mmio_base;
static uint8_t device_mac[6];
static uint8_t ready;

static volatile struct rtl8111h_rx_desc rx_ring[RX_RING_COUNT] __attribute__((aligned(256)));
static volatile struct rtl8111h_tx_desc tx_ring[TX_RING_COUNT] __attribute__((aligned(256)));
static uint8_t rx_buffers[RX_RING_COUNT][RX_BUF_SIZE] __attribute__((aligned(16)));
static uint8_t tx_buffers[TX_RING_COUNT][TX_BUF_SIZE] __attribute__((aligned(16)));

static uint32_t rx_cur;
static uint32_t tx_cur;

static struct rtl8111h_stats driver_stats;

static inline void mem_barrier(void)
{
    __sync_synchronize();
}

/* ---- I/O portow i PCI ---- */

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
                       (offset & 0xFCU);
    outl(PCI_CONFIG_ADDRESS, address);
    return inl(PCI_CONFIG_DATA);
}

static void pci_write32(uint8_t bus, uint8_t slot, uint8_t function,
                        uint8_t offset, uint32_t value)
{
    uint32_t address = 0x80000000U | ((uint32_t)bus << 16) |
                       ((uint32_t)slot << 11) | ((uint32_t)function << 8) |
                       (offset & 0xFCU);
    outl(PCI_CONFIG_ADDRESS, address);
    outl(PCI_CONFIG_DATA, value);
}

/* ---- dostep MMIO ---- */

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

static int rtl_mdio_read(uint8_t reg)
{
    rtl_outl(RTL_REG_PHYAR, (uint32_t)(reg & 0x1F) << 16);
    for (uint32_t t = 0; t < 200000; t++) {
        uint32_t v = rtl_inl(RTL_REG_PHYAR);
        if (v & 0x80000000U) return (int)(v & 0xFFFF);
    }
    return -1;
}

static int rtl_mdio_write(uint8_t reg, uint16_t val)
{
    rtl_outl(RTL_REG_PHYAR, 0x80000000U | ((uint32_t)(reg & 0x1F) << 16) | val);
    for (uint32_t t = 0; t < 200000; t++) {
        if (!(rtl_inl(RTL_REG_PHYAR) & 0x80000000U)) return 1;
    }
    return 0;
}

/* ---- wykrywanie karty ---- */

static int rtl8111h_find_device(void)
{
    for (uint32_t bus = 0; bus < 256; bus++) {
        for (uint8_t slot = 0; slot < 32; slot++) {
            uint32_t id0 = pci_read32((uint8_t)bus, slot, 0, 0x00);
            uint16_t vendor = (uint16_t)id0;
            uint16_t device = (uint16_t)(id0 >> 16);

            if (vendor == 0xFFFF || vendor != 0x10EC) continue;
            if (device != 0x8168 && device != 0x8161 && device != 0x8111 &&
                device != 0x8169 && device != 0x8136 && device != 0x8167) continue;

            /* MMIO: pierwszy niezerowy BAR pamieci (BAR0 zwykle to I/O) */
            uint64_t mmio = 0;
            for (uint8_t off = 0x10; off <= 0x20; off += 4) {
                uint32_t bar = pci_read32((uint8_t)bus, slot, 0, off);
                if (bar == 0 || bar == 0xFFFFFFFFU) continue;
                if (bar & 1U) continue;                       /* I/O */
                mmio = bar & 0xFFFFFFF0U;
                if (((bar >> 1) & 3U) == 2U) {                /* BAR 64-bit */
                    uint32_t hi = pci_read32((uint8_t)bus, slot, 0, (uint8_t)(off + 4));
                    mmio |= (uint64_t)hi << 32;
                }
                break;
            }
            if (!mmio) continue;

            /* Na 32-bitowym jadrze adres > 4 GB jest nieosiagalny */
            if (mmio > UINTPTR_MAX) continue;

            mmio_base = (volatile uint8_t *)(uintptr_t)mmio;

            uint32_t cmd = pci_read32((uint8_t)bus, slot, 0, 0x04) & 0xFFFFU;
            pci_write32((uint8_t)bus, slot, 0, 0x04, cmd | 0x0006U); /* MEM | BUS MASTER */
            return 1;
        }
    }
    return 0;
}

/* ---- sekwencja inicjalizacji ---- */

int rtl8111h_init(void)
{
    if (ready) return 1;
    if (!rtl8111h_find_device()) return 0;

    rtl_outw(RTL_REG_IMR, 0x0000);
    rtl_outw(RTL_REG_ISR, 0xFFFF);

    rtl_outb(RTL_REG_COMMAND, CMD_RST);
    uint32_t timeout = 2000000;
    while ((rtl_inb(RTL_REG_COMMAND) & CMD_RST) && --timeout);
    if (!timeout) {
        driver_stats.resets++;
        return 0;
    }

    rtl_outb(RTL_REG_9346CR, 0xC0);        /* odblokowanie rejestrow konfiguracyjnych */

    for (int i = 0; i < 6; i++) {
        device_mac[i] = rtl_inb(RTL_REG_ID0 + i);
    }

    rtl_outw(RTL_REG_CPLUS_CMD, CPLUS_PCIMULRW | CPLUS_RXCHKSUM);

    rtl_outw(RTL_REG_RMS, RX_BUF_SIZE);    /* nie wiecej niz rozmiar bufora */
    rtl_outb(RTL_REG_EARLY_TX, 0x3B);

    /* pierscienie RX/TX */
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
    rx_cur = 0;

    for (uint32_t i = 0; i < TX_RING_COUNT; i++) {
        uint64_t pa = RTL_VIRT_TO_PHYS(&tx_buffers[i][0]);
        tx_ring[i].opts2 = 0;
        tx_ring[i].addr_low = (uint32_t)pa;
        tx_ring[i].addr_high = (uint32_t)(pa >> 32);
        mem_barrier();
        tx_ring[i].opts1 = (i == TX_RING_COUNT - 1) ? TX_DESC_EOR : 0;
    }
    tx_cur = 0;
    mem_barrier();

    uint64_t rx_pa = RTL_VIRT_TO_PHYS(&rx_ring[0]);
    uint64_t tx_pa = RTL_VIRT_TO_PHYS(&tx_ring[0]);
    rtl_outl(RTL_REG_RX_DESC_H, (uint32_t)(rx_pa >> 32));
    rtl_outl(RTL_REG_RX_DESC_L, (uint32_t)rx_pa);
    rtl_outl(RTL_REG_TX_DESC_H, (uint32_t)(tx_pa >> 32));
    rtl_outl(RTL_REG_TX_DESC_L, (uint32_t)tx_pa);

    /* konfiguracja odbioru i nadawania przed wlaczeniem */
    rtl_outl(RTL_REG_RCR, RCR_AB | RCR_AM | RCR_APM | RCR_MXDMA_UNLIM | RCR_RXFTH_NONE);
    rtl_outl(RTL_REG_TCR, TCR_IFG_NORMAL | TCR_MXDMA_UNLIM);

    /* filtr multicast: przyjmij wszystko, dopoki nie ustawi sie listy */
    rtl_outl(RTL_REG_MAR0, 0xFFFFFFFFU);
    rtl_outl(RTL_REG_MAR0 + 4, 0xFFFFFFFFU);

    rtl_outb(RTL_REG_9346CR, 0x00);        /* blokada rejestrow konfiguracyjnych */

    /* dopiero teraz wlaczamy RX i TX */
    rtl_outb(RTL_REG_COMMAND, CMD_RE | CMD_TE);

    ready = 1;
    rtl8111h_autonegotiate();
    driver_stats.link_changes++;
    return 1;
}

int rtl8111h_shutdown(void)
{
    if (!ready) return 1;
    rtl_outw(RTL_REG_IMR, 0x0000);
    rtl_outb(RTL_REG_COMMAND, 0x00);       /* wylacz RX i TX */
    ready = 0;
    driver_stats.resets++;
    return 1;
}

int rtl8111h_is_ready(void)
{
    return ready;
}

int rtl8111h_get_mac(uint8_t mac[6])
{
    if (!ready || !mac) return 0;
    for (int i = 0; i < 6; i++) mac[i] = device_mac[i];
    return 1;
}

/* ---- nadawanie ---- */

int rtl8111h_send(const void *frame, uint16_t length)
{
    if (!ready || !frame || length == 0 || length > TX_BUF_SIZE) {
        driver_stats.tx_errors++;
        return -1;
    }

    uint32_t idx = tx_cur;
    if (tx_ring[idx].opts1 & TX_DESC_OWN) {
        driver_stats.tx_errors++;
        return 0;                          /* karta jeszcze nie zwolnila deskryptora */
    }
/* CPlusCmd (zgodnie z r8169: RxVlan=6, RxChkSum=5, PCIDAC=4, PCIMulRW=3) */
    for (uint16_t i = 0; i < length; i++) {
        tx_buffers[idx][i] = ((const uint8_t *)frame)[i];
    }

    uint16_t tx_len = length;
    while (tx_len < ETH_MIN_FRAME) {
        tx_buffers[idx][tx_len++] = 0;
    }

    uint64_t pa = RTL_VIRT_TO_PHYS(&tx_buffers[idx][0]);
    tx_ring[idx].addr_low = (uint32_t)pa;
    tx_ring[idx].addr_high = (uint32_t)(pa >> 32);
    tx_ring[idx].opts2 = 0;                /* brak offloadu checksum i VLAN */

    uint32_t flags = TX_DESC_OWN | TX_DESC_FS | TX_DESC_LS |
                     ((uint32_t)tx_len & DESC_LEN_MASK);
    if (idx == TX_RING_COUNT - 1) flags |= TX_DESC_EOR;

    mem_barrier();
    tx_ring[idx].opts1 = flags;            /* oddanie karcie dopiero po wypelnieniu */
    mem_barrier();

    tx_cur = (tx_cur + 1) % TX_RING_COUNT;
    rtl_outb(RTL_REG_TXPOLL, TXPOLL_NPQ);

    driver_stats.tx_packets++;
    driver_stats.tx_bytes += length;
    return 1;
}

/* ---- odbior ---- */

int rtl8111h_receive(void *frame, uint16_t capacity)
{
    if (!ready || !frame || capacity == 0) return -1;

    uint32_t idx = rx_cur;
    uint32_t opts1 = rx_ring[idx].opts1;

    if (opts1 & RX_DESC_OWN) return 0;     /* brak nowych ramek */
    mem_barrier();

    int result = 0;
    uint32_t len = opts1 & DESC_LEN_MASK;

    if ((opts1 & RX_DESC_RES) ||
        (opts1 & (RX_DESC_FS | RX_DESC_LS)) != (RX_DESC_FS | RX_DESC_LS) ||
        len <= ETH_CRC_LEN || len > RX_BUF_SIZE) {
        driver_stats.rx_errors++;
    } else {
        uint32_t payload = len - ETH_CRC_LEN;   /* karta dolicza CRC do dlugosci */
        if (payload <= capacity) {
            for (uint32_t i = 0; i < payload; i++) {
                ((uint8_t *)frame)[i] = rx_buffers[idx][i];
            }
            driver_stats.rx_packets++;
            driver_stats.rx_bytes += payload;
            result = (int)payload;
        } else {
            driver_stats.rx_errors++;
        }
    }

    /* oddanie deskryptora karcie */
    uint32_t o = RX_DESC_OWN | RX_BUF_SIZE;
    if (idx == RX_RING_COUNT - 1) o |= RX_DESC_EOR;
    mem_barrier();
    rx_ring[idx].opts1 = o;
    mem_barrier();

    rx_cur = (rx_cur + 1) % RX_RING_COUNT;
    return result;
}

/* ---- stan linku (z PHYstatus) ---- */

int rtl8111h_link_up(void)
{
    if (!ready) return 0;
    return (rtl_inb(RTL_REG_PHYSTATUS) & PHYST_LINK) ? 1 : 0;
}

int rtl8111h_speed_mbps(void)
{
    if (!ready) return 0;
    uint8_t st = rtl_inb(RTL_REG_PHYSTATUS);
    if (!(st & PHYST_LINK)) return 0;
    if (st & PHYST_1000M) return 1000;
    if (st & PHYST_100M)  return 100;
    if (st & PHYST_10M)   return 10;
    return 0;
}

int rtl8111h_duplex_full(void)
{
    if (!ready) return 0;
    return (rtl_inb(RTL_REG_PHYSTATUS) & PHYST_FULLDUP) ? 1 : 0;
}

/* ---- autonegocjacja ---- */

int rtl8111h_autonegotiate(void)
{
    if (!ready) return 0;
    if (!rtl_mdio_write(4, 0x01E1)) return 0;   /* ANAR: 10/100, selektor 802.3 */
    if (!rtl_mdio_write(9, 0x0300)) return 0;   /* GBCR: 1000FD i 1000HD */
    if (!rtl_mdio_write(0, 0x1200)) return 0;   /* BMCR: autonegocjacja + restart */
    return 1;
}

int rtl8111h_reset_link(void)
{
    if (!ready) return 0;
    if (!rtl8111h_autonegotiate()) return 0;
    driver_stats.link_changes++;
    return 1;
}

/* ---- test petli zwrotnej MAC ---- */

int rtl8111h_loopback_test(const void *frame, uint16_t length)
{
    if (!ready || !frame || length == 0 || length > 1500) return -1;

    uint32_t old_tcr = rtl_inl(RTL_REG_TCR);
    uint32_t old_rcr = rtl_inl(RTL_REG_RCR);

    rtl_outl(RTL_REG_TCR, (old_tcr & ~TCR_LBK_MASK) | TCR_LBK_MAC);
    rtl_outl(RTL_REG_RCR, old_rcr | RCR_AAP);

    uint8_t rx_buf[1600];
    while (rtl8111h_receive(rx_buf, sizeof(rx_buf)) > 0) { }

    int ok = 0;
    uint16_t expect = length < ETH_MIN_FRAME ? ETH_MIN_FRAME : length;

    if (rtl8111h_send(frame, length) > 0) {
        for (uint32_t t = 0; t < 2000000 && !ok; t++) {
            int r = rtl8111h_receive(rx_buf, sizeof(rx_buf));
            if (r > 0 && (uint16_t)r == expect) {
                int match = 1;
                for (uint16_t i = 0; i < length; i++) {
                    if (((const uint8_t *)frame)[i] != rx_buf[i]) {
                        match = 0;
                        break;
                    }
                }
                ok = match;
            }
        }
    }

    rtl_outl(RTL_REG_TCR, old_tcr);
    rtl_outl(RTL_REG_RCR, old_rcr);
    return ok;
}

/* ---- filtr multicast ---- */

static uint32_t eth_crc_le(const uint8_t *data, int len)
{
    uint32_t crc = 0xFFFFFFFFU;
    for (int i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1U) ? (crc >> 1) ^ 0xEDB88320U : (crc >> 1);
        }
    }
    return crc;
}

void rtl8111h_set_multicast(const uint8_t *addresses, uint32_t count)
{
    if (!ready) return;

    uint32_t mar[2] = { 0U, 0U };

    if (!addresses) {
        mar[0] = mar[1] = 0xFFFFFFFFU;
    } else {
        for (uint32_t i = 0; i < count; i++) {
            uint32_t bit = eth_crc_le(addresses + i * 6U, 6) >> 26;  /* 6 bitow: 0..63 */
            mar[bit >> 5] |= 1U << (bit & 31U);
        }
    }

    /* kolejnosc bajtow MAR do zweryfikowania w datasheecie */
    rtl_outl(RTL_REG_MAR0,     mar[0]);
    rtl_outl(RTL_REG_MAR0 + 4, mar[1]);
}

void rtl8111h_stats_get(struct rtl8111h_stats *out)
{
    if (!out) return;
    *out = driver_stats;
}