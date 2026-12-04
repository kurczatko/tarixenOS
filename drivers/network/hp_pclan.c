
/*
 * prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
 * prosze nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 */

#include <drivers/network/hp_pclan.h>
#include <stdint.h>

/*zapomnialem pisac komentarze wiec powodzenia w zrozumieniu tego szamba*/

#define HP_IO_EXTENT      0x20
#define HP_MAC_BASE       0x00
#define HP_ID             0x07
#define HP_CONFIGURE      0x08
#define HP_DATAPORT       0x0C
#define HP_NIC_OFFSET     0x10

#define HP_CFG_RUN        0x01
#define HP_CFG_IRQ_MASK   0x0E
#define HP_CFG_DATAON     0x10

#define HP_ID_WORDMODE    0x80

#ifndef HP_PCLAN_IRQ
#define HP_PCLAN_IRQ      5
#endif
static const uint8_t hp_irqmap[16] = { 0, 0, 4, 6, 8, 10, 0, 14, 0, 4, 2, 12, 0, 0, 0, 0 };


#define EN_CMD            0x00
#define EN0_STARTPG       0x01
#define EN0_STOPPG        0x02
#define EN0_BOUNDARY      0x03
#define EN0_TPSR          0x04
#define EN0_TSR           0x04
#define EN0_TCNTLO        0x05
#define EN0_TCNTHI        0x06
#define EN0_ISR           0x07
#define EN0_RSARLO        0x08
#define EN0_RSARHI        0x09
#define EN0_RCNTLO        0x0A
#define EN0_RCNTHI        0x0B
#define EN0_RXCR          0x0C
#define EN0_RSR           0x0C
#define EN0_TXCR          0x0D
#define EN0_DCFG          0x0E
#define EN0_IMR           0x0F
#define EN0_CNTR2         0x0F

#define EN1_PAR0          0x01
#define EN1_CURPAG        0x07
#define EN1_MAR0          0x08

#define CMD_STOP          0x01
#define CMD_START         0x02
#define CMD_TRANS         0x04
#define CMD_RREAD         0x08
#define CMD_RWRITE        0x10
#define CMD_NODMA         0x20
#define CMD_PAGE0         0x00
#define CMD_PAGE1         0x40

#define ISR_PRX           0x01
#define ISR_PTX           0x02
#define ISR_RXE           0x04
#define ISR_TXE           0x08
#define ISR_OVW           0x10
#define ISR_CNT           0x20
#define ISR_RDC           0x40
#define ISR_RST           0x80

#define TSR_COL           0x04
#define TSR_ABT           0x08

#define RSR_PRX           0x01
#define RSR_CRC           0x02
#define RSR_FAE           0x04
#define RSR_FO            0x08
#define RSR_MPA           0x10

#define RXCR_AB           0x04
#define RXCR_AM           0x08
#define RXCR_PRO          0x10
#define RXCR_MON          0x20
#define TXCR_LOOP_INT     0x02
#define DCFG_BYTE         0x48
#define DCFG_WORD         0x49

#define HP_TX_PAGES       12
#define HP_TX_START_PAGE  0x00
#define HP_RX_START_PAGE  (HP_TX_START_PAGE + HP_TX_PAGES)
#define HP_8BSTOP_PAGE    0x80
#define HP_16BSTOP_PAGE   0xFF

#define HP_MAX_FRAME      1518
#define HP_MIN_FRAME      60

#ifndef HP_STRIP_FCS
#define HP_STRIP_FCS      0
#endif

struct hp_pclan_stats {
    uint32_t tx_packets;
    uint32_t rx_packets;
    uint32_t tx_errors;
    uint32_t rx_errors;
    uint32_t tx_collisions;
    uint32_t tx_aborts;
    uint32_t rx_crc_errors;
    uint32_t rx_fifo_overrun;
    uint32_t rx_missed_packets;
};

typedef struct {
    volatile uint32_t locked;
} hp_spinlock_t;

static uint16_t io_base = 0x300;
static uint8_t device_mac[6];
static uint8_t ready = 0;
static uint8_t wordmode = 0;
static uint8_t rx_stop_page = HP_8BSTOP_PAGE;
static uint8_t next_packet = HP_RX_START_PAGE + 1;
static uint8_t mar_shadow[8];
static uint8_t rxcr_shadow = RXCR_AB;
static struct hp_pclan_stats stats;
static hp_spinlock_t pclan_lock;
static uint8_t tx_buf[HP_MAX_FRAME + 2];

static const uint16_t pclan_ports[] = { 0x300, 0x320, 0x340, 0x280, 0x2C0, 0x200, 0x240 };

static void hp_outb(uint16_t port, uint8_t val)
{
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

static uint8_t hp_inb(uint16_t port)
{
    uint8_t val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static void hp_outw(uint16_t port, uint16_t val)
{
    __asm__ volatile("outw %0, %1" : : "a"(val), "Nd"(port));
}

static uint16_t hp_inw(uint16_t port)
{
    uint16_t val;
    __asm__ volatile("inw %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static void hp_io_delay(void)
{
    hp_inb(0x84);
    hp_inb(0x84);
}

static void hp_delay_us(uint32_t us)
{
    for (uint32_t i = 0; i < us; i++) hp_io_delay();
}

static void hp_spin_init(hp_spinlock_t *l)
{
    __atomic_store_n(&l->locked, 0U, __ATOMIC_RELEASE);
}

static void hp_spin_lock(hp_spinlock_t *l)
{
    while (__atomic_exchange_n(&l->locked, 1U, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&l->locked, __ATOMIC_RELAXED))
            __asm__ volatile("pause" ::: "memory");
    }
}

static void hp_spin_unlock(hp_spinlock_t *l)
{
    __atomic_store_n(&l->locked, 0U, __ATOMIC_RELEASE);
}

static unsigned long hp_lock_irqsave(void)
{
    unsigned long flags;
    __asm__ volatile("pushf\n\tpop %0\n\tcli" : "=r"(flags) : : "memory");
    hp_spin_lock(&pclan_lock);
    return flags;
}

static void hp_unlock_irqrestore(unsigned long flags)
{
    hp_spin_unlock(&pclan_lock);
    if (flags & 0x200UL) __asm__ volatile("sti" ::: "memory");
}


static uint8_t hp_cfg_read(void)
{
    uint8_t v = hp_inb(io_base + HP_CONFIGURE);
    hp_io_delay();
    return v;
}

static void hp_cfg_write(uint8_t v)
{
    hp_outb(io_base + HP_CONFIGURE, v);
    hp_io_delay();
}

static uint8_t nic_read(uint8_t reg)
{
    uint8_t v = hp_inb(io_base + HP_NIC_OFFSET + reg);
    hp_io_delay();
    return v;
}

static void nic_write(uint8_t reg, uint8_t val)
{
    hp_outb(io_base + HP_NIC_OFFSET + reg, val);
    hp_io_delay();
}


static void hp_dma_read(uint16_t addr, uint8_t *buf, uint16_t len)
{
    uint8_t saved = hp_cfg_read();
    uint16_t i;

    hp_cfg_write(saved | HP_CFG_DATAON);
    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_START);
    nic_write(EN0_RCNTLO, (uint8_t)(len & 0xFF));
    nic_write(EN0_RCNTHI, (uint8_t)(len >> 8));
    nic_write(EN0_RSARLO, (uint8_t)(addr & 0xFF));
    nic_write(EN0_RSARHI, (uint8_t)(addr >> 8));
    nic_write(EN_CMD, CMD_RREAD | CMD_START);

    if (wordmode) {
        for (i = 0; i + 1 < len; i += 2) {
            uint16_t w = hp_inw(io_base + HP_DATAPORT);
            buf[i]     = (uint8_t)(w & 0xFF);
            buf[i + 1] = (uint8_t)(w >> 8);
        }
        if (len & 1) buf[len - 1] = hp_inb(io_base + HP_DATAPORT);
    } else {
        for (i = 0; i < len; i++) buf[i] = hp_inb(io_base + HP_DATAPORT);
    }

    nic_write(EN0_ISR, ISR_RDC);
    hp_cfg_write(saved & (uint8_t)~HP_CFG_DATAON);
}

static void hp_dma_write(uint8_t start_page, const uint8_t *buf, uint16_t len)
{
    uint8_t saved = hp_cfg_read();
    uint16_t i;

    hp_cfg_write(saved | HP_CFG_DATAON);
    if (wordmode && (len & 1)) len++;

    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_START);
    nic_write(EN0_RCNTLO, (uint8_t)(len & 0xFF));
    nic_write(EN0_RCNTHI, (uint8_t)(len >> 8));
    nic_write(EN0_RSARLO, 0x00);
    nic_write(EN0_RSARHI, start_page);
    nic_write(EN_CMD, CMD_RWRITE | CMD_START);

    if (wordmode) {
        for (i = 0; i < len; i += 2) {
            hp_outw(io_base + HP_DATAPORT,
                    (uint16_t)(buf[i] | ((uint16_t)buf[i + 1] << 8)));
        }
    } else {
        for (i = 0; i < len; i++) hp_outb(io_base + HP_DATAPORT, buf[i]);
    }

    hp_cfg_write(saved & (uint8_t)~HP_CFG_DATAON);
}


static int hp_probe_port(uint16_t port)
{
    if (hp_inb(port + 0) != 0x08) return 0;
    if (hp_inb(port + 1) != 0x00) return 0;
    if (hp_inb(port + 2) != 0x09) return 0;
    if (hp_inb(port + 14) == 0x57) return 0;
    return 1;
}

static int hp_find_device(void)
{
    for (uint32_t i = 0; i < sizeof(pclan_ports) / sizeof(pclan_ports[0]); i++) {
        if (hp_probe_port(pclan_ports[i])) {
            io_base = pclan_ports[i];
            return 1;
        }
    }
    return 0;
}

static int hp_hw_reset(void)
{
    uint8_t run = (uint8_t)(hp_irqmap[HP_PCLAN_IRQ & 0x0F] | HP_CFG_RUN);

    hp_cfg_write(0x00);
    hp_delay_us(10);
    hp_cfg_write(run);
    hp_delay_us(10);

    return (nic_read(EN0_ISR) & ISR_RST) ? 1 : 0;
}


static void hp_set_boundary(uint8_t next)
{
    uint8_t b = (uint8_t)(next - 1);
    if (next <= HP_RX_START_PAGE) b = (uint8_t)(rx_stop_page - 1);
    nic_write(EN0_BOUNDARY, b);
}

static void hp_ring_reset(void)
{
    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE1 | CMD_STOP);
    nic_write(EN1_CURPAG, HP_RX_START_PAGE + 1);
    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_STOP);
    nic_write(EN0_BOUNDARY, HP_RX_START_PAGE);
    next_packet = HP_RX_START_PAGE + 1;
}

static void hp_8390_init(int start)
{
    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_STOP);
    nic_write(EN0_DCFG, wordmode ? DCFG_WORD : DCFG_BYTE);
    nic_write(EN0_RCNTLO, 0x00);
    nic_write(EN0_RCNTHI, 0x00);
    nic_write(EN0_RXCR, RXCR_MON);
    nic_write(EN0_TXCR, TXCR_LOOP_INT);

    nic_write(EN0_TPSR, HP_TX_START_PAGE);
    nic_write(EN0_STARTPG, HP_RX_START_PAGE);
    nic_write(EN0_STOPPG, rx_stop_page);
    nic_write(EN0_BOUNDARY, HP_RX_START_PAGE);

    nic_write(EN0_ISR, 0xFF);
    nic_write(EN0_IMR, 0x00);

    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE1 | CMD_STOP);
    for (int i = 0; i < 6; i++) nic_write((uint8_t)(EN1_PAR0 + i), device_mac[i]);
    for (int i = 0; i < 8; i++) nic_write((uint8_t)(EN1_MAR0 + i), mar_shadow[i]);
    nic_write(EN1_CURPAG, HP_RX_START_PAGE + 1);
    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_STOP);

    next_packet = HP_RX_START_PAGE + 1;

    if (start) {
        nic_write(EN0_ISR, 0xFF);
        nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_START);
        nic_write(EN0_TXCR, 0x00);
        nic_write(EN0_RXCR, rxcr_shadow);
    }
}

static void hp_rx_overrun(void)
{
    stats.rx_fifo_overrun++;

    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_STOP);
    hp_delay_us(2000);
    nic_write(EN0_RCNTLO, 0x00);
    nic_write(EN0_RCNTHI, 0x00);
    nic_write(EN0_TXCR, TXCR_LOOP_INT);
    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_START);

    hp_ring_reset();
    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_START);
    nic_write(EN0_ISR, ISR_OVW);
    nic_write(EN0_TXCR, 0x00);
}


int hp_pclan_init(void)
{
    unsigned long flags;

    if (ready) return 1;
    hp_spin_init(&pclan_lock);

    flags = hp_lock_irqsave();
    if (!hp_find_device()) {
        hp_unlock_irqrestore(flags);
        return 0;
    }

    wordmode = (hp_inb(io_base + HP_ID) & HP_ID_WORDMODE) ? 1 : 0;
    rx_stop_page = wordmode ? HP_16BSTOP_PAGE : HP_8BSTOP_PAGE;

    for (int i = 0; i < 6; i++) {
        device_mac[i] = hp_inb(io_base + HP_MAC_BASE + i);
    }

    if (!hp_hw_reset()) {
        hp_unlock_irqrestore(flags);
        return 0;
    }

    for (int i = 0; i < 8; i++) mar_shadow[i] = 0x00;
    rxcr_shadow = RXCR_AB;

    hp_8390_init(1);

    ready = 1;
    hp_unlock_irqrestore(flags);
    return 1;
}

int hp_pclan_is_ready(void)
{
    return ready;
}

int hp_pclan_get_mac(uint8_t mac[6])
{
    unsigned long flags;
    if (!ready || !mac) return 0;

    flags = hp_lock_irqsave();
    for (int i = 0; i < 6; i++) mac[i] = device_mac[i];
    hp_unlock_irqrestore(flags);
    return 1;
}

int hp_pclan_send(const void *frame, uint16_t length)
{
    unsigned long flags;
    uint32_t t;
    uint16_t send_len;
    const uint8_t *src = (const uint8_t *)frame;

    if (!ready || !frame || length == 0 || length > HP_MAX_FRAME) return -1;

    flags = hp_lock_irqsave();

    for (t = 0; t < length; t++) tx_buf[t] = src[t];
    send_len = length;
    while (send_len < HP_MIN_FRAME) tx_buf[send_len++] = 0;

    nic_write(EN0_ISR, ISR_PTX | ISR_TXE);
    hp_dma_write(HP_TX_START_PAGE, tx_buf, send_len);

    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_START);
    nic_write(EN0_TCNTLO, (uint8_t)(send_len & 0xFF));
    nic_write(EN0_TCNTHI, (uint8_t)(send_len >> 8));
    nic_write(EN0_TPSR, HP_TX_START_PAGE);
    nic_write(EN_CMD, CMD_NODMA | CMD_TRANS | CMD_START);

    for (t = 0; t < 1000000U; t++) {
        uint8_t isr = nic_read(EN0_ISR);
        if (isr & ISR_PTX) {
            uint8_t tsr = nic_read(EN0_TSR);
            if (tsr & TSR_COL) stats.tx_collisions++;
            nic_write(EN0_ISR, ISR_PTX);
            stats.tx_packets++;
            hp_unlock_irqrestore(flags);
            return 1;
        }
        if (isr & ISR_TXE) {
            uint8_t tsr = nic_read(EN0_TSR);
            if (tsr & TSR_ABT) stats.tx_aborts++;
            if (tsr & TSR_COL) stats.tx_collisions++;
            nic_write(EN0_ISR, ISR_TXE);
            stats.tx_errors++;
            hp_unlock_irqrestore(flags);
            return 0;
        }
        __asm__ volatile("pause" ::: "memory");
    }

    stats.tx_errors++;
    hp_unlock_irqrestore(flags);
    return 0;
}

int hp_pclan_receive(void *frame, uint16_t capacity)
{
    unsigned long flags;
    uint8_t hdr[4];
    uint8_t curr, status, next;
    uint16_t count, data_len;

    if (!ready || !frame || capacity == 0) return -1;

    flags = hp_lock_irqsave();

    if (nic_read(EN0_ISR) & ISR_OVW) {
        hp_rx_overrun();
        hp_unlock_irqrestore(flags);
        return 0;
    }

    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE1 | CMD_START);
    curr = nic_read(EN1_CURPAG);
    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_START);

    if (curr == next_packet) {
        hp_unlock_irqrestore(flags);
        return 0;
    }

    hp_dma_read((uint16_t)next_packet << 8, hdr, 4);

    status = hdr[0];
    next   = hdr[1];
    count  = (uint16_t)(hdr[2] | ((uint16_t)hdr[3] << 8));

    if (next < HP_RX_START_PAGE || next >= rx_stop_page ||
        count < 4 + HP_MIN_FRAME || count > 4 + HP_MAX_FRAME) {
        stats.rx_errors++;
        next_packet = curr;
        hp_set_boundary(next_packet);
        hp_unlock_irqrestore(flags);
        return 0;
    }

    data_len = (uint16_t)(count - 4);

    if ((status & RSR_PRX) == 0 || data_len > capacity ||
        data_len < HP_MIN_FRAME || data_len > HP_MAX_FRAME + 4) {
        stats.rx_errors++;
        if (status & RSR_CRC) stats.rx_crc_errors++;
        if (status & RSR_FO)  stats.rx_fifo_overrun++;
        if (status & RSR_MPA) stats.rx_missed_packets++;
        next_packet = next;
        hp_set_boundary(next_packet);
        hp_unlock_irqrestore(flags);
        return 0;
    }

    hp_dma_read((uint16_t)((next_packet << 8) + 4), (uint8_t *)frame, data_len);

    next_packet = next;
    hp_set_boundary(next_packet);

    if (HP_STRIP_FCS && data_len > 4) data_len -= 4;

    stats.rx_packets++;
    hp_unlock_irqrestore(flags);
    return (int)data_len;
}

void hp_pclan_shutdown(void)
{
    unsigned long flags;
    if (!ready) return;

    flags = hp_lock_irqsave();
    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_STOP);
    nic_write(EN0_IMR, 0x00);
    nic_write(EN0_ISR, 0xFF);
    hp_cfg_write(0x00);
    ready = 0;
    hp_unlock_irqrestore(flags);
}

int hp_pclan_loopback_test(void)
{
    uint8_t test_frame[64];
    uint8_t rx_frame[HP_MAX_FRAME + 8];
    unsigned long flags;
    int ok = 0;
    int rc;

    if (!ready) return 0;
    for (int i = 0; i < 64; i++) test_frame[i] = (uint8_t)i;
    for (int i = 0; i < 6; i++) { test_frame[i] = device_mac[i]; test_frame[6 + i] = device_mac[i]; }
    test_frame[12] = 0x88; test_frame[13] = 0xB5;

    flags = hp_lock_irqsave();
    nic_write(EN0_TXCR, TXCR_LOOP_INT);
    nic_write(EN0_RXCR, RXCR_AB | RXCR_PRO);
    hp_unlock_irqrestore(flags);

    rc = hp_pclan_send(test_frame, 64);
    if (rc > 0) {
        for (int i = 0; i < 100000 && !ok; i++) {
            int len = hp_pclan_receive(rx_frame, sizeof(rx_frame));
            if (len >= 64) {
                int match = 1;
                for (int j = 0; j < 64; j++) {
                    if (rx_frame[j] != test_frame[j]) { match = 0; break; }
                }
                if (match) ok = 1;
            }
            __asm__ volatile("pause" ::: "memory");
        }
    }

    flags = hp_lock_irqsave();
    nic_write(EN0_TXCR, 0x00);
    nic_write(EN0_RXCR, rxcr_shadow);
    hp_unlock_irqrestore(flags);

    return ok;
}

void hp_pclan_stats_reset(void)
{
    unsigned long flags = hp_lock_irqsave();
    uint8_t *p = (uint8_t *)&stats;
    for (uint32_t i = 0; i < sizeof(stats); i++) p[i] = 0;
    hp_unlock_irqrestore(flags);
}

int hp_pclan_stats_get(uint32_t *tx_packets, uint32_t *rx_packets,
                       uint32_t *tx_errors, uint32_t *rx_errors)
{
    unsigned long flags;
    if (!tx_packets || !rx_packets || !tx_errors || !rx_errors) return 0;

    flags = hp_lock_irqsave();
    *tx_packets = stats.tx_packets;
    *rx_packets = stats.rx_packets;
    *tx_errors  = stats.tx_errors;
    *rx_errors  = stats.rx_errors;
    hp_unlock_irqrestore(flags);
    return 1;
}

static uint32_t hp_eth_crc32_be(const uint8_t *data, int len)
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

int hp_pclan_set_multicast(const uint8_t *addr)
{
    unsigned long flags;
    if (!ready) return 0;

    flags = hp_lock_irqsave();

    if (!addr) {
        for (int i = 0; i < 8; i++) mar_shadow[i] = 0xFF;
    } else {
        uint32_t crc = hp_eth_crc32_be(addr, 6);
        mar_shadow[crc >> 29] |= (uint8_t)(1U << ((crc >> 26) & 7));
    }

    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE1 | CMD_START);
    for (int i = 0; i < 8; i++) nic_write((uint8_t)(EN1_MAR0 + i), mar_shadow[i]);
    nic_write(EN_CMD, CMD_NODMA | CMD_PAGE0 | CMD_START);

    rxcr_shadow = RXCR_AB | RXCR_AM;
    nic_write(EN0_RXCR, rxcr_shadow);

    hp_unlock_irqrestore(flags);
    return 1;
}