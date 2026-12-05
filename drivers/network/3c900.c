/*
 * prawa autorskie (C) gpl v3.0 należą się do mnie (Radosław Sitarski)
 * proszę nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 */

#include <drivers/network/3c900.h>
#include <kernel/memory/idt.h>
#include <kernel/memory/gdt.h>
#include <kernel/sys/pik.h>
#include <stdint.h>

/* ------------------------------------------------------------------ */
/* Hook platformy: adres fizyczny bufora     */
/* ------------------------------------------------------------------ */
#ifndef TC900_VIRT_TO_PHYS
#define TC900_VIRT_TO_PHYS(p) ((uint32_t)(unsigned long)(p))
#endif

/* ------------------------------------------------------------------ */
/* PCI                                                                */
/* ------------------------------------------------------------------ */
#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA    0xCFC
#define PCI_VENDOR_3COM    0x10B7

static const uint16_t tc900_device_ids[] = {
    0x9000, 0x9001, 0x9004, 0x9005, 0x900A, 0x9050, 0x9051, 0x9055
};
#define TC900_DEVICE_COUNT (sizeof(tc900_device_ids) / sizeof(tc900_device_ids[0]))

/* ------------------------------------------------------------------ */
/* Komendy (rejestr 0x0E, bity 15:11 = kod, 10:0 = argument)          */
/* ------------------------------------------------------------------ */
#define CMD(code, arg)        ((uint16_t)(((code) << 11) | ((arg) & 0x07FFU)))
#define CMD_TOTAL_RESET       CMD(0, 0)
#define CMD_SELECT_WINDOW     CMD(1, 0)
#define CMD_RX_DISABLE        CMD(3, 0)
#define CMD_RX_ENABLE         CMD(4, 0)
#define CMD_RX_RESET          CMD(5, 0)
#define CMD_UP_STALL          CMD(6, 0)
#define CMD_UP_UNSTALL        CMD(6, 1)
#define CMD_DOWN_STALL        CMD(6, 2)
#define CMD_DOWN_UNSTALL      CMD(6, 3)
#define CMD_RX_DISCARD        CMD(8, 0)
#define CMD_TX_ENABLE         CMD(9, 0)
#define CMD_TX_DISABLE        CMD(10, 0)
#define CMD_TX_RESET          CMD(11, 0)
#define CMD_ACK_INTR          CMD(13, 0)
#define CMD_SET_INTR_ENB      CMD(14, 0)
#define CMD_SET_STATUS_ENB    CMD(15, 0)
#define CMD_SET_RX_FILTER     CMD(16, 0)
#define CMD_STATS_ENABLE      CMD(21, 0)
#define CMD_STATS_DISABLE     CMD(22, 0)

/* Filtr odbioru (argument SetRxFilter) */
#define RXFILT_STATION        0x01
#define RXFILT_MULTICAST      0x02
#define RXFILT_BROADCAST      0x04
#define RXFILT_PROMISC        0x08

/* ------------------------------------------------------------------ */
/* Rejestr statusu (0x0E, wszystkie okna)                             */
/* ------------------------------------------------------------------ */
#define REG_CMD_STATUS        0x0E
#define STAT_INT_LATCH        0x0001
#define STAT_ADAPTER_FAIL     0x0002
#define STAT_TX_COMPLETE      0x0004
#define STAT_TX_AVAILABLE     0x0008
#define STAT_RX_COMPLETE      0x0010
#define STAT_RX_EARLY         0x0020
#define STAT_INT_REQ          0x0040
#define STAT_STATS_FULL       0x0080
#define STAT_DMA_DONE         0x0100
#define STAT_DN_COMPLETE      0x0200
#define STAT_UP_COMPLETE      0x0400
#define STAT_CMD_BUSY         0x1000

/* Maska przerwan: bledy, nadawanie, odbior, DMA */
#define IRQ_MASK  (STAT_ADAPTER_FAIL | STAT_TX_COMPLETE | STAT_DMA_DONE | \
                   STAT_DN_COMPLETE | STAT_UP_COMPLETE)

/* ------------------------------------------------------------------ */
/* Okna rejestrow                                                     */
/* ------------------------------------------------------------------ */
/* Okno 0: EEPROM */
#define WIN0_EEPROM_CMD       0x0A
#define WIN0_EEPROM_DATA      0x0C
#define EEPROM_READ           0x0080
#define EEPROM_BUSY           0x8000

/* Okno 1: stan nadajnika */
#define WIN1_TX_STATUS        0x0B

/* Okno 2: adres stacji (6 bajtow, zapis bajtowy) */
#define WIN2_STATION_ADDR     0x00

/* Okno 4: media */
#define WIN4_MEDIA_STATUS     0x0A
#define MEDIA_LNKBEAT         0x0800

/* Okno 7: bus master */
#define WIN7_MASTER_STATUS    0x0C
#define WIN7_DN_LIST_PTR      0x24
#define WIN7_TX_FREE_THRESH   0x2F
#define WIN7_UP_LIST_PTR      0x38

/* ------------------------------------------------------------------ */
/* Deskryptory DPD / UPD (16 bajtow)                                  */
/* ------------------------------------------------------------------ */
struct tc900_desc {
    uint32_t next;     /* fizyczny adres nastepnego deskryptora, 0 = koniec listy */
    uint32_t status;   /* DPD: dlugosc w bitach 12:0, DN_COMPLETE; UPD: dlugosc + RxDComplete/RxDError */
    uint32_t addr;     /* fizyczny adres bufora */
    uint32_t length;   /* DPD/UPD: dlugosc bufora | LAST_FRAG (bit 31) */
} __attribute__((packed));

typedef char tc900_assert_desc[(sizeof(struct tc900_desc) == 16) ? 1 : -1];

#define DESC_LAST_FRAG        0x80000000U
#define DPD_DN_COMPLETE       0x00010000U
#define UPD_RX_COMPLETE       0x00008000U
#define UPD_RX_ERROR          0x00004000U
#define UPD_LEN_MASK          0x00001FFFU

/* Bity TX_STATUS (okno 1, bajt 0x0B) */
#define TXS_FIFO_ERR          0x14
#define TXS_ABORT_ERR         0x38
#define TXS_JABBER_UNDERRUN   0x30

/* ------------------------------------------------------------------ */
/* Parametry                                                          */
/* ------------------------------------------------------------------ */
#define TX_COUNT              16U          /* potega 2 */
#define RX_COUNT              32U          /* potega 2 */
#define TX_MASK               (TX_COUNT - 1U)
#define RX_MASK               (RX_COUNT - 1U)
#define TC900_BUF_SIZE        1536U
#define TC900_MAX_FRAME       1514U        /* bez FCS */
#define TC900_MIN_FRAME       60U
#define TC900_MAX_MTU         1500U
#define TC900_MIN_MTU         68U
#define POLL_LIMIT            200000U

/* Kody bledu */
#define TC900_ERR_NONE        0
#define TC900_ERR_NO_DEVICE   1
#define TC900_ERR_EEPROM      2
#define TC900_ERR_RESET       3
#define TC900_ERR_CMD_TIMEOUT 4

/* ------------------------------------------------------------------ */
/* Pamiec DMA                                                         */
/* ------------------------------------------------------------------ */
static volatile struct tc900_desc tx_ring[TX_COUNT] __attribute__((aligned(16)));
static volatile struct tc900_desc rx_ring[RX_COUNT] __attribute__((aligned(16)));
static uint8_t tx_buf[TX_COUNT][TC900_BUF_SIZE] __attribute__((aligned(16)));
static uint8_t rx_buf[RX_COUNT][TC900_BUF_SIZE] __attribute__((aligned(16)));

/* ------------------------------------------------------------------ */
/* Stan sterownika                                                    */
/* ------------------------------------------------------------------ */
static uint16_t io_base;
static uint8_t  pci_irq_line;
static uint8_t  irq_num;
static uint8_t  irq_on;
static uint8_t  ready;
static uint8_t  mac[6];
static uint16_t mtu = TC900_MAX_MTU;
static int      last_err;
static uint32_t tx_head;          /* nastepny wpis do wyslania (licznik nieograniczony) */
static uint32_t tx_tail;          /* najstarszy wpis jeszcze nie zakonczony */
static uint32_t rx_cur;           /* nastepny UPD do odczytu */
static volatile uint16_t irq_shadow;
static uint16_t snapshot[8];

static uint32_t st_tx_packets, st_rx_packets, st_tx_errors, st_rx_errors;
static uint32_t st_tx_dropped, st_rx_dropped;

typedef struct { volatile uint32_t locked; } tc900_spinlock_t;
static tc900_spinlock_t tc900_lock;

/* ------------------------------------------------------------------ */
/* Porty I/O                                                          */
/* ------------------------------------------------------------------ */
static void outb_(uint16_t p, uint8_t v)   { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(p)); }
static uint8_t inb_(uint16_t p)            { uint8_t v;  __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static void outw_(uint16_t p, uint16_t v)  { __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(p)); }
static uint16_t inw_(uint16_t p)           { uint16_t v; __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static void outl_(uint16_t p, uint32_t v)  { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(p)); }
static uint32_t inl_(uint16_t p)           { uint32_t v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(p)); return v; }

/* Zapis do portu 0x80 trwa ok. 1 us. */
static void tc900_udelay(uint32_t us)
{
    while (us--) outb_(0x80, 0);
}

static void tc900_barrier(void)
{
    __asm__ volatile("" ::: "memory");
}

/* ------------------------------------------------------------------ */
/* Blokada: spinlock + wylaczone przerwania                           */
/* ------------------------------------------------------------------ */
static void tc900_spin_lock(tc900_spinlock_t *l)
{
    while (__atomic_exchange_n(&l->locked, 1U, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&l->locked, __ATOMIC_RELAXED))
            __asm__ volatile("pause" ::: "memory");
    }
}

static void tc900_spin_unlock(tc900_spinlock_t *l)
{
    __atomic_store_n(&l->locked, 0U, __ATOMIC_RELEASE);
}

static unsigned long tc900_lock_irqsave(void)
{
    unsigned long flags;
    __asm__ volatile("pushf\n\tpop %0\n\tcli" : "=r"(flags) : : "memory");
    tc900_spin_lock(&tc900_lock);
    return flags;
}

static void tc900_unlock_irqrestore(unsigned long flags)
{
    tc900_spin_unlock(&tc900_lock);
    if (flags & 0x200UL) __asm__ volatile("sti" ::: "memory");
}

/* ------------------------------------------------------------------ */
/* PCI                                                                */
/* ------------------------------------------------------------------ */
static uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t fn, uint8_t off)
{
    outl_(PCI_CONFIG_ADDRESS, 0x80000000U | ((uint32_t)bus << 16) |
          ((uint32_t)slot << 11) | ((uint32_t)fn << 8) | (off & 0xFCU));
    return inl_(PCI_CONFIG_DATA);
}

static void pci_write32(uint8_t bus, uint8_t slot, uint8_t fn, uint8_t off, uint32_t v)
{
    outl_(PCI_CONFIG_ADDRESS, 0x80000000U | ((uint32_t)bus << 16) |
          ((uint32_t)slot << 11) | ((uint32_t)fn << 8) | (off & 0xFCU));
    outl_(PCI_CONFIG_DATA, v);
}

static int is_supported_device(uint16_t dev)
{
    uint32_t i;
    for (i = 0; i < TC900_DEVICE_COUNT; i++) {
        if (tc900_device_ids[i] == dev) return 1;
    }
    return 0;
}

static int find_device(void)
{
    uint16_t bus;
    uint8_t slot;

    for (bus = 0; bus < 256; bus++) {
        for (slot = 0; slot < 32; slot++) {
            uint32_t id = pci_read32((uint8_t)bus, slot, 0, 0x00);
            uint32_t bar0, cmd;

            if ((id & 0xFFFFU) != PCI_VENDOR_3COM) continue;
            if (!is_supported_device((uint16_t)(id >> 16))) continue;

            bar0 = pci_read32((uint8_t)bus, slot, 0, 0x10);
            if (!(bar0 & 1U)) continue;              /* karta musi miec BAR I/O */
            io_base = (uint16_t)(bar0 & 0xFFE0U);
            if (io_base == 0) continue;

            /* Command: bit0 = I/O space, bit2 = bus master. Zapis tylko 16 bitow Command. */
            cmd = pci_read32((uint8_t)bus, slot, 0, 0x04) & 0xFFFFU;
            pci_write32((uint8_t)bus, slot, 0, 0x04, cmd | 0x0005U);
            pci_irq_line = (uint8_t)(pci_read32((uint8_t)bus, slot, 0, 0x3C) & 0xFFU);
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Komendy i okna                                                     */
/* ------------------------------------------------------------------ */
static void select_window(uint8_t w)
{
    outw_(io_base + REG_CMD_STATUS, (uint16_t)(CMD_SELECT_WINDOW | (w & 7U)));
}

static void send_cmd(uint16_t cmd)
{
    outw_(io_base + REG_CMD_STATUS, cmd);
}

/* Czeka az karta skonczy poprzednia komende. Zapis do rejestru komend w trakcie
 * CmdInProgress jest ignorowany, wiec zawsze czekamy przed kolejna komenda. */
static int cmd_wait(void)
{
    uint32_t t;
    for (t = 0; t < POLL_LIMIT; t++) {
        if (!(inw_(io_base + REG_CMD_STATUS) & STAT_CMD_BUSY)) return 1;
    }
    last_err = TC900_ERR_CMD_TIMEOUT;
    return 0;
}

static void issue_cmd(uint16_t cmd)
{
    cmd_wait();
    send_cmd(cmd);
    cmd_wait();
}

/* ------------------------------------------------------------------ */
/* EEPROM i adres MAC                                                 */
/* ------------------------------------------------------------------ */
static int eeprom_read(uint8_t addr, uint16_t *out)
{
    uint32_t t;

    select_window(0);
    outw_(io_base + WIN0_EEPROM_CMD, (uint16_t)(EEPROM_READ | (addr & 0x3F)));
    for (t = 0; t < POLL_LIMIT; t++) {
        if (!(inw_(io_base + WIN0_EEPROM_CMD) & EEPROM_BUSY)) break;
    }
    if (t == POLL_LIMIT) return 0;
    *out = inw_(io_base + WIN0_EEPROM_DATA);
    return 1;
}

static int mac_valid(const uint8_t *m)
{
    uint32_t i;
    int zero = 1, ones = 1;
    for (i = 0; i < 6; i++) {
        if (m[i] != 0x00) zero = 0;
        if (m[i] != 0xFF) ones = 0;
    }
    if (zero || ones) return 0;
    if (m[0] & 1U) return 0;
    return 1;
}

/* Adres MAC: slowa 0..2 EEPROM, w kazdym slowie najpierw bajt starszy. */
static int read_mac(void)
{
    uint8_t i;
    uint16_t w;

    for (i = 0; i < 3; i++) {
        if (!eeprom_read(i, &w)) { last_err = TC900_ERR_EEPROM; return 0; }
        mac[2 * i]     = (uint8_t)(w >> 8);
        mac[2 * i + 1] = (uint8_t)(w & 0xFF);
    }
    if (!mac_valid(mac)) {
        /* EEPROM bez poprawnego adresu: lokalnie administrowany, bez podszywania sie pod OUI */
        mac[0] = 0x02; mac[1] = 0x3C; mac[2] = 0x90;
        mac[3] = 0x00; mac[4] = 0x00; mac[5] = 0x01;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Pierscienie                                                        */
/* ------------------------------------------------------------------ */
static void arm_rx(uint32_t idx)
{
    rx_ring[idx].status = 0;
    rx_ring[idx].addr = TC900_VIRT_TO_PHYS(&rx_buf[idx][0]);
    rx_ring[idx].length = (uint32_t)TC900_BUF_SIZE | DESC_LAST_FRAG;
    tc900_barrier();
}

static void setup_rings(void)
{
    uint32_t i;

    for (i = 0; i < TX_COUNT; i++) {
        tx_ring[i].next = 0;
        tx_ring[i].status = 0;
        tx_ring[i].addr = TC900_VIRT_TO_PHYS(&tx_buf[i][0]);
        tx_ring[i].length = 0;
    }
    /* UPD tworza liste cykliczna */
    for (i = 0; i < RX_COUNT; i++) {
        rx_ring[i].next = TC900_VIRT_TO_PHYS(&rx_ring[(i + 1U) & RX_MASK]);
        arm_rx(i);
    }
    tx_head = 0;
    tx_tail = 0;
    rx_cur = 0;
    tc900_barrier();
}

/* ------------------------------------------------------------------ */
/* Nadawanie: DPD                                                     */
/* ------------------------------------------------------------------ */

/*
 * Wpina deskryptor idx w liste nadawcza. Gdy nic nie czeka - wskaznik listy
 * ustawiamy bezposrednio. W przeciwnym razie laczymy poprzedni DPD z nowym.
 * Oba wymagaja zatrzymania silnika DPD (DownStall).
 */
static void tx_link_locked(uint32_t idx)
{
    uint32_t pending = tx_head - tx_tail;   /* przed zwiekszeniem tx_head */

    issue_cmd(CMD_DOWN_STALL);
    select_window(7);

    if (pending == 0) {
        outl_(io_base + WIN7_DN_LIST_PTR, TC900_VIRT_TO_PHYS(&tx_ring[idx]));
    } else {
        tx_ring[(idx - 1U) & TX_MASK].next = TC900_VIRT_TO_PHYS(&tx_ring[idx]);
        tc900_barrier();
    }

    issue_cmd(CMD_DOWN_UNSTALL);
}

/* Zbiera zakonczone DPD i obsluguje blad nadajnika. Pod blokada. */
static void tx_error_locked(void)
{
    uint8_t ts;

    select_window(1);
    ts = inb_(io_base + WIN1_TX_STATUS);
    outb_(io_base + WIN1_TX_STATUS, 0);   /* kasowanie bledu */

    st_tx_errors++;
    if (ts & TXS_FIFO_ERR)  st_tx_dropped++;
    if (ts & TXS_ABORT_ERR) st_tx_dropped++;

    if (ts & TXS_JABBER_UNDERRUN) {
        issue_cmd(CMD_TX_RESET);
    }
    issue_cmd(CMD_TX_ENABLE);

    /* ramka, ktora byla w nadawaniu, jest stracona - oznacz jako zakonczona */
    if (tx_tail != tx_head) {
        tx_ring[tx_tail & TX_MASK].status |= DPD_DN_COMPLETE;
        tx_tail++;
    }
    /* ustaw silnik na pierwsza nieukonczona ramke */
    if (tx_tail != tx_head) {
        issue_cmd(CMD_DOWN_STALL);
        select_window(7);
        outl_(io_base + WIN7_DN_LIST_PTR, TC900_VIRT_TO_PHYS(&tx_ring[tx_tail & TX_MASK]));
        issue_cmd(CMD_DOWN_UNSTALL);
    }
}

static void tx_reap_locked(void)
{
    uint16_t st = inw_(io_base + REG_CMD_STATUS);

    if (st & STAT_TX_COMPLETE) tx_error_locked();

    while (tx_tail != tx_head) {
        volatile struct tc900_desc *d = &tx_ring[tx_tail & TX_MASK];
        if (!(d->status & DPD_DN_COMPLETE)) break;
        st_tx_packets++;
        d->status = 0;
        tx_tail++;
    }
}

/* ------------------------------------------------------------------ */
/* Odbiorcze UPD                                                      */
/* ------------------------------------------------------------------ */
static int rx_locked(void *frame, uint16_t capacity)
{
    uint32_t tries;

    for (tries = 0; tries < RX_COUNT; tries++) {
        uint32_t idx = rx_cur & RX_MASK;
        uint32_t st = rx_ring[idx].status;
        int result = 0;

        if (!(st & UPD_RX_COMPLETE)) return 0;     /* brak nowych ramek */
        tc900_barrier();

        if (st & UPD_RX_ERROR) {
            st_rx_errors++;
        } else {
            uint32_t len = st & UPD_LEN_MASK;

            if (len == 0 || len > TC900_BUF_SIZE) {
                st_rx_errors++;
            } else if (len > capacity) {
                st_rx_dropped++;
            } else {
                uint8_t *dst = (uint8_t *)frame;
                uint32_t i;
                for (i = 0; i < len; i++) dst[i] = rx_buf[idx][i];
                st_rx_packets++;
                result = (int)len;
            }
        }

        arm_rx(idx);
        rx_cur++;
        send_cmd(CMD_UP_UNSTALL);                  /* na wypadek zatrzymania UPD */

        if (result > 0) return result;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Konfiguracja                                                       */
/* ------------------------------------------------------------------ */
static int hw_reset_and_setup(void)
{
    uint8_t i;

    /* Wylacz przerwania przed czymkolwiek innym */
    send_cmd(CMD_SET_INTR_ENB);
    send_cmd(CMD_SET_STATUS_ENB);
    cmd_wait();

    send_cmd(CMD_TOTAL_RESET);
    tc900_udelay(1000);
    if (!cmd_wait()) { last_err = TC900_ERR_RESET; return 0; }

    /* wszystko po resecie zaczynamy od okna 0 */
    select_window(0);
    if (!read_mac()) return 0;

    /* adres stacji w oknie 2 (zapis bajtowy) */
    select_window(2);
    for (i = 0; i < 6; i++) outb_(io_base + WIN2_STATION_ADDR + i, mac[i]);

    /* zatrzymaj silniki przed ustawieniem list */
    issue_cmd(CMD_RX_DISABLE);
    issue_cmd(CMD_TX_DISABLE);
    issue_cmd(CMD_UP_STALL);
    issue_cmd(CMD_DOWN_STALL);
    issue_cmd(CMD_RX_RESET);
    issue_cmd(CMD_TX_RESET);

    setup_rings();

    select_window(7);
    outl_(io_base + WIN7_UP_LIST_PTR, TC900_VIRT_TO_PHYS(&rx_ring[0]));
    outl_(io_base + WIN7_DN_LIST_PTR, 0);
    outb_(io_base + WIN7_TX_FREE_THRESH, (uint8_t)(TC900_BUF_SIZE >> 8));

    issue_cmd(CMD_SET_RX_FILTER | RXFILT_STATION | RXFILT_BROADCAST | RXFILT_MULTICAST);
    issue_cmd(CMD_STATS_ENABLE);
    issue_cmd(CMD_RX_ENABLE);
    issue_cmd(CMD_TX_ENABLE);
    issue_cmd(CMD_UP_UNSTALL);
    issue_cmd(CMD_DOWN_UNSTALL);

    /* skasuj zalegle zdarzenia */
    send_cmd(CMD_ACK_INTR | 0x07FFU);
    cmd_wait();
    return 1;
}

/* ------------------------------------------------------------------ */
/* API sterownika                                                     */
/* ------------------------------------------------------------------ */
int _3c900_init(void)
{
    unsigned long fl;

    if (ready) return 1;

    last_err = TC900_ERR_NONE;
    irq_on = 0;
    irq_shadow = 0;
    st_tx_packets = st_rx_packets = st_tx_errors = st_rx_errors = 0;
    st_tx_dropped = st_rx_dropped = 0;
    tc900_lock.locked = 0;

    if (!find_device()) {
        last_err = TC900_ERR_NO_DEVICE;
        return 0;
    }

    fl = tc900_lock_irqsave();
    if (!hw_reset_and_setup()) {
        tc900_unlock_irqrestore(fl);
        return 0;
    }
    ready = 1;
    tc900_unlock_irqrestore(fl);
    return 1;
}

int _3c900_is_ready(void)
{
    return ready;
}

int _3c900_get_mac(uint8_t out[6])
{
    uint32_t i;
    if (!ready || !out) return 0;
    for (i = 0; i < 6; i++) out[i] = mac[i];
    return 1;
}

/*
 * Kopiuje ramke do bufora nadawczego i dodaje deskryptor DPD.
 * Zwraca: 1 = zakolejkowano, 0 = pelna kolejka, -1 = bledne argumenty.
 * Transmisja idzie asynchronicznie; zakonczenie zbiera tx_reap.
 */
int _3c900_send(const void *frame, uint16_t length)
{
    unsigned long fl;
    uint32_t idx, i;
    uint16_t send_len;
    volatile struct tc900_desc *d;
    const uint8_t *src = (const uint8_t *)frame;

    if (!ready || !frame || length == 0 || length > TC900_MAX_FRAME) return -1;

    fl = tc900_lock_irqsave();
    tx_reap_locked();

    /* zostaw jeden wolny wpis, zeby head nie dogonil tail */
    if ((tx_head - tx_tail) >= (TX_COUNT - 1U)) {
        st_tx_dropped++;
        tc900_unlock_irqrestore(fl);
        return 0;
    }

    idx = tx_head & TX_MASK;
    for (i = 0; i < length; i++) tx_buf[idx][i] = src[i];
    send_len = length;
    while (send_len < TC900_MIN_FRAME) tx_buf[idx][send_len++] = 0x00;

    d = &tx_ring[idx];
    d->next = 0;
    d->addr = TC900_VIRT_TO_PHYS(&tx_buf[idx][0]);
    d->length = (uint32_t)send_len | DESC_LAST_FRAG;
    d->status = (uint32_t)send_len;           /* DN_COMPLETE zapisze karta */
    tc900_barrier();

    tx_link_locked(idx);
    tx_head++;

    tc900_unlock_irqrestore(fl);
    return 1;
}

/* Zwraca dlugosc odebranej ramki (0 = brak). Zawsze bez FCS. */
int _3c900_receive(void *frame, uint16_t capacity)
{
    unsigned long fl;
    int result;

    if (!ready || !frame || capacity == 0) return -1;

    fl = tc900_lock_irqsave();
    tx_reap_locked();
    result = rx_locked(frame, capacity);
    tc900_unlock_irqrestore(fl);
    return result;
}

void _3c900_shutdown(void)
{
    unsigned long fl;
    if (!ready) return;

    fl = tc900_lock_irqsave();
    irq_on = 0;
    send_cmd(CMD_SET_INTR_ENB);
    cmd_wait();
    issue_cmd(CMD_RX_DISABLE);
    issue_cmd(CMD_TX_DISABLE);
    issue_cmd(CMD_STATS_DISABLE);
    send_cmd(CMD_TOTAL_RESET);
    cmd_wait();
    ready = 0;
    tc900_unlock_irqrestore(fl);
}

int _3c900_stats_get(uint32_t *tx_packets, uint32_t *rx_packets,
                     uint32_t *tx_errors, uint32_t *rx_errors,
                     uint32_t *tx_dropped, uint32_t *rx_dropped)
{
    unsigned long fl;
    if (!tx_packets || !rx_packets || !tx_errors || !rx_errors || !tx_dropped || !rx_dropped) return 0;

    fl = tc900_lock_irqsave();
    *tx_packets = st_tx_packets;
    *rx_packets = st_rx_packets;
    *tx_errors  = st_tx_errors;
    *rx_errors  = st_rx_errors;
    *tx_dropped = st_tx_dropped;
    *rx_dropped = st_rx_dropped;
    tc900_unlock_irqrestore(fl);
    return 1;
}

void _3c900_stats_reset(void)
{
    unsigned long fl = tc900_lock_irqsave();
    st_tx_packets = st_rx_packets = st_tx_errors = st_rx_errors = 0;
    st_tx_dropped = st_rx_dropped = 0;
    tc900_unlock_irqrestore(fl);
}

int _3c900_set_mtu(uint16_t new_mtu)
{
    if (new_mtu < TC900_MIN_MTU || new_mtu > TC900_MAX_MTU) return 0;
    mtu = new_mtu;
    return 1;
}

uint16_t _3c900_get_mtu(void)
{
    return mtu;
}

/* Lacze: okno 4, bit LnkBeat. Bez MII nie odczytamy predkosci. */
int _3c900_link_up(void)
{
    unsigned long fl;
    uint16_t media;

    if (!ready) return 0;
    fl = tc900_lock_irqsave();
    select_window(4);
    media = inw_(io_base + WIN4_MEDIA_STATUS);
    select_window(1);
    tc900_unlock_irqrestore(fl);
    return (media & MEDIA_LNKBEAT) ? 1 : 0;
}

/*
 * Test nadajnika: wysyla ramke broadcast i czeka, az DMA ukonczy DPD bez bledu.
 */
int _3c900_loopback_test(void)
{
    uint8_t frame[TC900_MIN_FRAME];
    uint32_t i, t;
    uint32_t err_before, pkts_before;
    unsigned long fl;
    int ok = 0;

    if (!ready) return 0;

    for (i = 0; i < 6; i++) frame[i] = 0xFF;           /* broadcast */
    for (i = 0; i < 6; i++) frame[6 + i] = mac[i];
    frame[12] = 0x88; frame[13] = 0xB5;                /* EtherType eksperymentalny */
    for (i = 14; i < TC900_MIN_FRAME; i++) frame[i] = (uint8_t)i;

    fl = tc900_lock_irqsave();
    err_before = st_tx_errors;
    pkts_before = st_tx_packets;
    tc900_unlock_irqrestore(fl);

    if (_3c900_send(frame, TC900_MIN_FRAME) != 1) return 0;

    for (t = 0; t < 100000U; t++) {
        fl = tc900_lock_irqsave();
        tx_reap_locked();
        if (tx_tail == tx_head) {
            ok = (st_tx_errors == err_before) && (st_tx_packets == pkts_before + 1U);
            tc900_unlock_irqrestore(fl);
            break;
        }
        tc900_unlock_irqrestore(fl);
        tc900_udelay(1);
    }
    return ok;
}

int _3c900_last_error(void)
{
    return last_err;
}

/* ------------------------------------------------------------------ */
/* Przerwania                                                         */
/* ------------------------------------------------------------------ */
int _3c900_irq_handler(void);
extern void _3c900_irq_stub(void);

#if defined(__i386__)
__asm__(
    ".text\n"
    ".globl _3c900_irq_stub\n"
    "_3c900_irq_stub:\n"
    "    pusha\n"
    "    cld\n"
    "    call _3c900_irq_handler\n"
    "    popa\n"
    "    iret\n"
);
#else
#error "cziken banana"
#endif

int _3c900_irq_enable(uint8_t irq)
{
    unsigned long fl;
    if (!ready || irq >= 16) return 0;

    fl = tc900_lock_irqsave();
    irq_num = irq;
    idt_set_gate((uint8_t)(0x20 + irq), (uint32_t)_3c900_irq_stub,
                 GDT_RING0_CODE, 0x8E);
    pik_enable_irq(irq);

    send_cmd(CMD_ACK_INTR | 0x07FFU);
    cmd_wait();
    send_cmd(CMD_SET_STATUS_ENB | IRQ_MASK);
    cmd_wait();
    send_cmd(CMD_SET_INTR_ENB | IRQ_MASK);
    cmd_wait();

    irq_on = 1;
    tc900_unlock_irqrestore(fl);
    return 1;
}

void _3c900_irq_disable(void)
{
    unsigned long fl;
    if (!ready) return;
    fl = tc900_lock_irqsave();
    send_cmd(CMD_SET_INTR_ENB);
    cmd_wait();
    irq_on = 0;
    tc900_unlock_irqrestore(fl);
}

/*
 * Handler IRQ (IF=0). Potwierdza zdarzenia i zapisuje je w cieniu.
 * Ramki odbiera _3c900_receive(), wiec zadna nie ginie.
 */
int _3c900_irq_handler(void)
{
    uint16_t st = inw_(io_base + REG_CMD_STATUS);
    int handled = 0;

    if (irq_on && (st & STAT_INT_LATCH)) {
        uint16_t ack = (uint16_t)(st & 0x07FFU & ~STAT_INT_REQ);
        send_cmd(CMD_ACK_INTR | ack);
        irq_shadow |= (uint16_t)(st & IRQ_MASK);
        handled = 1;
    }

    /* EOI zawsze - inaczej PIC blokuje linie. */
    if (irq_num >= 8) outb_(0xA0, 0x20);
    outb_(0x20, 0x20);
    return handled;
}

/* ------------------------------------------------------------------ */
/* Debug: zrzut rejestrow                                             */
/* ------------------------------------------------------------------ */

/*
 * Snapshot (8 slow):
 *   [0] status (0x0E)      [1] TX_STATUS (okno 1, 0x0B)
 *   [2] media (okno 4)     [3] DnListPtr (okno 7, 0x24 - 16 bitow mlodszych)
 *   [4] UpListPtr (0x38)   [5] MasterStatus (0x0C)
 *   [6] irq_shadow         [7] tx_head - tx_tail
 */
void _3c900_register_dump(void)
{
    unsigned long fl;
    if (!ready) return;

    fl = tc900_lock_irqsave();
    snapshot[0] = inw_(io_base + REG_CMD_STATUS);
    select_window(1);
    snapshot[1] = inb_(io_base + WIN1_TX_STATUS);
    select_window(4);
    snapshot[2] = inw_(io_base + WIN4_MEDIA_STATUS);
    select_window(7);
    snapshot[3] = (uint16_t)inl_(io_base + WIN7_DN_LIST_PTR);
    snapshot[4] = (uint16_t)inl_(io_base + WIN7_UP_LIST_PTR);
    snapshot[5] = inw_(io_base + WIN7_MASTER_STATUS);
    snapshot[6] = irq_shadow;
    snapshot[7] = (uint16_t)(tx_head - tx_tail);
    select_window(1);
    tc900_unlock_irqrestore(fl);
}

int _3c900_get_register_snapshot(uint16_t *out, uint32_t max_words)
{
    uint32_t i, n = (max_words < 8U) ? max_words : 8U;
    unsigned long fl;
    if (!out) return 0;
    fl = tc900_lock_irqsave();
    for (i = 0; i < n; i++) out[i] = snapshot[i];
    tc900_unlock_irqrestore(fl);
    return (int)n;
}