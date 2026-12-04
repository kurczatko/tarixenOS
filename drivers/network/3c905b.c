/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <drivers/network/3c905b.h>
#include <stdint.h>

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA    0xCFC

#define PCI_VENDOR_3COM    0x10B7
static const uint16_t tc_device_ids[] = {
    0x9050, 0x9051,
    0x9055, 0x9056, 0x9058,
    0x905A,
    0x9200
};


#define CMD(code, arg)     ((uint16_t)(((code) << 11) | ((arg) & 0x07FF)))
#define CMD_TotalReset     CMD(0, 0)
#define CMD_SelectWindow   CMD(1, 0)
#define CMD_RxDisable      CMD(3, 0)
#define CMD_RxEnable       CMD(4, 0)
#define CMD_RxReset        CMD(5, 0)
#define CMD_TxEnable       CMD(9, 0)
#define CMD_TxDisable      CMD(10, 0)
#define CMD_TxReset        CMD(11, 0)
#define CMD_AckIntr        CMD(13, 0)
#define CMD_SetIntrEnb     CMD(14, 0)
#define CMD_SetRxFilter    CMD(16, 0)

#define RXFILT_Individual  0x01
#define RXFILT_Multicast   0x02
#define RXFILT_Broadcast   0x04
#define RXFILT_Promisc     0x08

#define REG_CMD_STATUS     0x0E
#define STAT_IntLatch      0x0001
#define STAT_HostError     0x0002
#define STAT_TxComplete    0x0004
#define STAT_TxAvailable   0x0008
#define STAT_RxComplete    0x0010
#define STAT_RxEarly       0x0020
#define STAT_IntReq        0x0040
#define STAT_DnComplete    0x0200
#define STAT_UpComplete    0x0400
#define STAT_CmdInProgress 0x1000

#define WIN0_EEPROM_CMD    0x0A
#define WIN0_EEPROM_DATA   0x0C
#define EEPROM_READ        0x0080
#define EEPROM_BUSY        0x8000

#define WIN2_STATION_ADDR  0x00

#define WIN4_MEDIA_STATUS  0x0A
#define MEDIA_LnkBeat      0x0800

#define WIN7_TX_FREE_THRESH 0x2F
#define WIN7_DN_LIST_PTR    0x24
#define WIN7_UP_PKT_STATUS  0x30
#define WIN7_UP_LIST_PTR    0x38

#define LAST_FRAG          0x80000000U
#define DN_COMPLETE        0x00010000U
#define UP_COMPLETE        0x00008000U
#define UP_ERROR           0x00004000U
#define LEN_MASK           0x00001FFFU

#define RX_RING_COUNT      16
#define TX_RING_COUNT      16
#define RX_BUF_SIZE        1536
#define TX_BUF_SIZE        1536
#define MIN_FRAME          60
#define POLL_LIMIT         1000000U

struct tc_dpd {
    uint32_t next;
    uint32_t frame_hdr;
    uint32_t frag_addr;
    uint32_t frag_len;
} __attribute__((aligned(16)));

struct tc_upd {
    uint32_t next;
    uint32_t pkt_status;
    uint32_t frag_addr;
    uint32_t frag_len;
} __attribute__((aligned(16)));


static uint16_t io_base;
static uint8_t  ready;
static uint8_t  device_mac[6];
static uint8_t  link_up_cached;
static uint16_t mtu = 1500;
static int      last_err;
static uint32_t rx_next;
static uint32_t tx_next;

static struct tc_upd rx_ring[RX_RING_COUNT];
static struct tc_dpd tx_ring[TX_RING_COUNT];
static uint8_t rx_buf[RX_RING_COUNT][RX_BUF_SIZE];
static uint8_t tx_buf[TX_RING_COUNT][TX_BUF_SIZE];

static uint32_t st_tx_packets, st_rx_packets, st_tx_errors, st_rx_errors;
static uint32_t st_tx_dropped, st_rx_dropped;


static void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(p)); }
static uint8_t inb(uint16_t p)  { uint8_t v;  __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static void outw(uint16_t p, uint16_t v){ __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(p)); }
static uint16_t inw(uint16_t p) { uint16_t v; __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static void outl(uint16_t p, uint32_t v){ __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(p)); }
static uint32_t inl(uint16_t p) { uint32_t v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(p)); return v; }

static uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t fn, uint8_t off)
{
    outl(PCI_CONFIG_ADDRESS, 0x80000000U | ((uint32_t)bus << 16) |
         ((uint32_t)slot << 11) | ((uint32_t)fn << 8) | (off & 0xFC));
    return inl(PCI_CONFIG_DATA);
}

static void pci_write32(uint8_t bus, uint8_t slot, uint8_t fn, uint8_t off, uint32_t v)
{
    outl(PCI_CONFIG_ADDRESS, 0x80000000U | ((uint32_t)bus << 16) |
         ((uint32_t)slot << 11) | ((uint32_t)fn << 8) | (off & 0xFC));
    outl(PCI_CONFIG_DATA, v);
}


static void select_window(uint8_t w)
{
    outw(io_base + REG_CMD_STATUS, CMD_SelectWindow | w);
}

static void send_cmd(uint16_t cmd)
{
    outw(io_base + REG_CMD_STATUS, cmd);
}

static int wait_cmd_idle(void)
{
    for (uint32_t t = 0; t < POLL_LIMIT; t++) {
        if (!(inw(io_base + REG_CMD_STATUS) & STAT_CmdInProgress)) return 1;
    }
    return 0;
}


static int find_device(void)
{
    for (uint16_t bus = 0; bus < 256; bus++) {
        for (uint8_t slot = 0; slot < 32; slot++) {
            uint32_t id = pci_read32((uint8_t)bus, slot, 0, 0x00);
            uint16_t vendor = (uint16_t)id;
            uint16_t device = (uint16_t)(id >> 16);
            uint32_t bar0, cmd;
            int match = 0;

            if (vendor != PCI_VENDOR_3COM) continue;
            for (uint32_t i = 0; i < sizeof(tc_device_ids) / sizeof(tc_device_ids[0]); i++) {
                if (device == tc_device_ids[i]) { match = 1; break; }
            }
            if (!match) continue;

            bar0 = pci_read32((uint8_t)bus, slot, 0, 0x10);
            if (!(bar0 & 1)) return 0;
            io_base = (uint16_t)(bar0 & 0xFFFCU);
            if (io_base == 0) return 0;

            cmd = pci_read32((uint8_t)bus, slot, 0, 0x04) & 0xFFFFU;
            pci_write32((uint8_t)bus, slot, 0, 0x04, cmd | 0x0005U);
            return 1;
        }
    }
    return 0;
}


static uint16_t eeprom_read(uint8_t addr)
{
    select_window(0);
    outw(io_base + WIN0_EEPROM_CMD, (uint16_t)(EEPROM_READ | addr));
    for (uint32_t t = 0; t < POLL_LIMIT; t++) {
        if (!(inw(io_base + WIN0_EEPROM_CMD) & EEPROM_BUSY)) break;
    }
    return inw(io_base + WIN0_EEPROM_DATA);
}

static int read_mac(void)
{
    int nonzero = 0;
    for (uint8_t i = 0; i < 3; i++) {
        uint16_t w = eeprom_read(i);
        device_mac[2 * i]     = (uint8_t)(w >> 8);
        device_mac[2 * i + 1] = (uint8_t)(w & 0xFF);
        if (w) nonzero = 1;
    }
    return nonzero;
}

static void write_station_addr(void)
{
    select_window(2);
    for (uint8_t i = 0; i < 6; i++) {
        outb(io_base + WIN2_STATION_ADDR + i, device_mac[i]);
    }
}


static void init_rings(void)
{
    for (uint32_t i = 0; i < RX_RING_COUNT; i++) {
        rx_ring[i].next = (i + 1 < RX_RING_COUNT) ? (uint32_t)(uintptr_t)&rx_ring[i + 1] : 0;
        rx_ring[i].pkt_status = 0;
        rx_ring[i].frag_addr = (uint32_t)(uintptr_t)rx_buf[i];
        rx_ring[i].frag_len = LAST_FRAG | RX_BUF_SIZE;
    }
    for (uint32_t i = 0; i < TX_RING_COUNT; i++) {
        tx_ring[i].next = 0;
        tx_ring[i].frame_hdr = 0;
        tx_ring[i].frag_addr = (uint32_t)(uintptr_t)tx_buf[i];
        tx_ring[i].frag_len = LAST_FRAG;
    }
    rx_next = 0;
    tx_next = 0;

    select_window(7);
    outl(io_base + WIN7_UP_LIST_PTR, (uint32_t)(uintptr_t)&rx_ring[0]);
    select_window(1);
}


int _3c905b_init(void)
{
    if (ready) return 1;
    last_err = 0;

    if (!find_device()) { last_err = 1; return 0; }

    send_cmd(CMD_TotalReset);
    if (!wait_cmd_idle()) { last_err = 2; return 0; }

    send_cmd(CMD_SetIntrEnb | 0x0000);
    send_cmd(CMD_AckIntr | 0x00FF);

    if (!read_mac()) { last_err = 3; return 0; }
    write_station_addr();

    send_cmd(CMD_SetRxFilter | RXFILT_Individual | RXFILT_Broadcast | RXFILT_Multicast);

    init_rings();

    send_cmd(CMD_RxEnable);
    send_cmd(CMD_TxEnable);
    if (!wait_cmd_idle()) { last_err = 4; return 0; }

    link_up_cached = 0;
    ready = 1;
    return 1;
}

int _3c905b_is_ready(void) { return ready; }

int _3c905b_get_mac(uint8_t mac[6])
{
    if (!ready || !mac) return 0;
    for (int i = 0; i < 6; i++) mac[i] = device_mac[i];
    return 1;
}

int _3c905b_send(const void *frame, uint16_t length)
{
    struct tc_dpd *d;
    uint8_t *buf;
    uint16_t n = length;

    if (!ready || !frame || length == 0 || length > mtu) return -1;

    d = &tx_ring[tx_next];

    if (d->frame_hdr & DN_COMPLETE) {
        d->frame_hdr &= ~DN_COMPLETE;
    } else if (d->frame_hdr & LEN_MASK) {
        st_tx_dropped++;
        return 0;
    }

    buf = tx_buf[tx_next];
    for (uint16_t i = 0; i < length; i++) buf[i] = ((const uint8_t *)frame)[i];
    while (n < MIN_FRAME) buf[n++] = 0;

    d->frag_addr = (uint32_t)(uintptr_t)buf;
    d->frag_len = LAST_FRAG | n;
    d->next = 0;
    d->frame_hdr = n & LEN_MASK;

    select_window(7);
    outl(io_base + WIN7_DN_LIST_PTR, (uint32_t)(uintptr_t)d);
    select_window(1);
    send_cmd(CMD_TxEnable);

    for (uint32_t t = 0; t < POLL_LIMIT; t++) {
        if (d->frame_hdr & DN_COMPLETE) {
            tx_next = (tx_next + 1) % TX_RING_COUNT;
            st_tx_packets++;
            return 1;
        }
        if (inw(io_base + REG_CMD_STATUS) & STAT_HostError) break;
    }

    st_tx_errors++;
    send_cmd(CMD_TxReset);
    wait_cmd_idle();
    send_cmd(CMD_TxEnable);
    return 0;
}

int _3c905b_receive(void *frame, uint16_t capacity)
{
    struct tc_upd *d;
    uint32_t st;
    uint16_t len;

    if (!ready || !frame || capacity == 0) return -1;

    d = &rx_ring[rx_next];
    st = d->pkt_status;
    if (!(st & UP_COMPLETE)) return 0;

    len = (uint16_t)(st & LEN_MASK);
    if ((st & UP_ERROR) || len == 0 || len > RX_BUF_SIZE) {
        st_rx_errors++;
    } else if (len > capacity) {
        st_rx_dropped++;
    } else {
        for (uint16_t i = 0; i < len; i++) ((uint8_t *)frame)[i] = rx_buf[rx_next][i];
        st_rx_packets++;
    }

    d->pkt_status = 0;
    d->frag_addr = (uint32_t)(uintptr_t)rx_buf[rx_next];
    d->frag_len = LAST_FRAG | RX_BUF_SIZE;
    rx_next = (rx_next + 1) % RX_RING_COUNT;

    if (!(st & UP_ERROR) && len > 0 && len <= capacity) return (int)len;
    return 0;
}

void _3c905b_shutdown(void)
{
    if (!ready) return;
    send_cmd(CMD_RxDisable);
    send_cmd(CMD_TxDisable);
    wait_cmd_idle();
    ready = 0;
}

int _3c905b_stats_get(uint32_t *txp, uint32_t *rxp, uint32_t *txe, uint32_t *rxe,
                      uint32_t *txd, uint32_t *rxd)
{
    if (!txp || !rxp || !txe || !rxe || !txd || !rxd) return 0;
    *txp = st_tx_packets; *rxp = st_rx_packets;
    *txe = st_tx_errors;  *rxe = st_rx_errors;
    *txd = st_tx_dropped; *rxd = st_rx_dropped;
    return 1;
}

void _3c905b_stats_reset(void)
{
    st_tx_packets = st_rx_packets = st_tx_errors = st_rx_errors = 0;
    st_tx_dropped = st_rx_dropped = 0;
}

int _3c905b_set_mtu(uint16_t v)
{
    if (!ready || v < 68 || v > RX_BUF_SIZE - 18) return 0;
    mtu = v;
    return 1;
}

uint16_t _3c905b_get_mtu(void) { return mtu; }

int _3c905b_link_up(void)
{
    if (!ready) return 0;
    select_window(4);
    link_up_cached = (inw(io_base + WIN4_MEDIA_STATUS) & MEDIA_LnkBeat) ? 1 : 0;
    select_window(1);
    return link_up_cached;
}

int _3c905b_loopback_test(void)
{
    last_err = 5;
    return 0;
}

int _3c905b_irq_enable(uint8_t irq)
{
    (void)irq;
    if (!ready) return 0;
    send_cmd(CMD_SetIntrEnb | (STAT_TxComplete | STAT_RxComplete | STAT_UpComplete |
                               STAT_DnComplete | STAT_HostError));
    return 1;
}

void _3c905b_irq_disable(void)
{
    if (!ready) return;
    send_cmd(CMD_SetIntrEnb | 0x0000);
}

int _3c905b_irq_handler(void)
{
    uint16_t st;
    if (!ready) return 0;
    st = inw(io_base + REG_CMD_STATUS);
    if (!(st & STAT_IntLatch)) return 0;
    if (st & STAT_HostError) st_rx_errors++;
    send_cmd(CMD_AckIntr | (st & 0x00FF));
    return 1;
}

void _3c905b_register_dump(void)
{
    if (!ready) return;
    (void)inw(io_base + REG_CMD_STATUS);
}

int _3c905b_last_error(void) { return last_err; }