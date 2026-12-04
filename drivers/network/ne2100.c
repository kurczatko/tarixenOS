/*
 * prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
 * prosze nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 */

#include <drivers/network/ne2100.h>
#include <kernel/memory/idt.h>
#include <kernel/memory/gdt.h>
#include <kernel/sys/pik.h>

/* ------------------------------------------------------------------ */
/* Hooki platformy                                                    */
/* ------------------------------------------------------------------ */

/* Adres fizyczny (32-bit) bufora DMA. Domyslnie mapowanie 1:1. */
#ifndef NE2100_VIRT_TO_PHYS
#define NE2100_VIRT_TO_PHYS(p) ((uint32_t)(unsigned long)(p))
#endif

/* ------------------------------------------------------------------ */
/* Porty I/O (x86)                                                    */
/* ------------------------------------------------------------------ */

static void ne2100_outb(uint16_t port, uint8_t value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static uint8_t ne2100_inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void ne2100_outw(uint16_t port, uint16_t value)
{
    __asm__ volatile("outw %0, %1" : : "a"(value), "Nd"(port));
}

static uint16_t ne2100_inw(uint16_t port)
{
    uint16_t value;
    __asm__ volatile("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void ne2100_outl(uint16_t port, uint32_t value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

static uint32_t ne2100_inl(uint16_t port)
{
    uint32_t value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

/* Zapis do portu 0x80 trwa ok. 1 us na szynie ISA/LPC - przyblizone opoznienie. */
static void ne2100_udelay(uint32_t us)
{
    while (us--) ne2100_outb(0x80, 0);
}

static void ne2100_mdelay(uint32_t ms)
{
    while (ms--) ne2100_udelay(1000);
}

/* Bariera kompilatora - na x86 zapisy do zwyklej pamieci sa uporzadkowane. */
static void ne2100_barrier(void)
{
    __asm__ volatile("" ::: "memory");
}

/* ------------------------------------------------------------------ */
/* Blokada: spinlock + wylaczone przerwania na czas sekcji            */
/* ------------------------------------------------------------------ */

typedef struct {
    volatile uint32_t locked;
} ne2100_spinlock_t;

static ne2100_spinlock_t ne2100_lock;

static void ne2100_spin_init(ne2100_spinlock_t *l)
{
    __atomic_store_n(&l->locked, 0U, __ATOMIC_RELEASE);
}

static void ne2100_spin_lock(ne2100_spinlock_t *l)
{
    while (__atomic_exchange_n(&l->locked, 1U, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&l->locked, __ATOMIC_RELAXED))
            __asm__ volatile("pause" ::: "memory");
    }
}

static void ne2100_spin_unlock(ne2100_spinlock_t *l)
{
    __atomic_store_n(&l->locked, 0U, __ATOMIC_RELEASE);
}

static unsigned long ne2100_lock_irqsave(void)
{
    unsigned long flags;
    __asm__ volatile("pushf\n\tpop %0\n\tcli" : "=r"(flags) : : "memory");
    ne2100_spin_lock(&ne2100_lock);
    return flags;
}

static void ne2100_unlock_irqrestore(unsigned long flags)
{
    ne2100_spin_unlock(&ne2100_lock);
    if (flags & 0x200UL) __asm__ volatile("sti" ::: "memory");
}

/* ------------------------------------------------------------------ */
/* PCI (konfiguracja)                                                 */
/* ------------------------------------------------------------------ */

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA    0xCFC

static uint32_t ne2100_pci_read32(uint8_t bus, uint8_t slot, uint8_t function, uint8_t offset)
{
    uint32_t address = 0x80000000U | ((uint32_t)bus << 16) |
                       ((uint32_t)slot << 11) | ((uint32_t)function << 8) |
                       (offset & 0xFC);
    ne2100_outl(PCI_CONFIG_ADDRESS, address);
    return ne2100_inl(PCI_CONFIG_DATA);
}

static void ne2100_pci_write32(uint8_t bus, uint8_t slot, uint8_t function,
                               uint8_t offset, uint32_t value)
{
    uint32_t address = 0x80000000U | ((uint32_t)bus << 16) |
                       ((uint32_t)slot << 11) | ((uint32_t)function << 8) |
                       (offset & 0xFC);
    ne2100_outl(PCI_CONFIG_ADDRESS, address);
    ne2100_outl(PCI_CONFIG_DATA, value);
}

/* AMD PCnet-PCI / PCnet-Home */
#define PCI_VENDOR_AMD          0x1022
#define PCI_DEVICE_PCNET        0x2000
#define PCI_DEVICE_PCNET_HOME   0x2001

/* ------------------------------------------------------------------ */
/* Rejestry PCnet                                                     */
/* ------------------------------------------------------------------ */

/* Przesuniecia od bazy I/O (tryb 16-bitowy WIO). */
#define PCNET_APROM         0x00   /* 16 bajtow PROM adresu, MAC w bajtach 0..5 */
#define PCNET_RDP           0x10   /* Register Data Port (CSR) */
#define PCNET_RAP           0x12   /* Register Address Port */
#define PCNET_RESET         0x14   /* odczyt = reset programowy */
#define PCNET_BDP           0x16   /* BCR Data Port */
#define PCNET_RESET_DWIO    0x18   /* reset gdy karta jest w trybie 32-bit DWIO */

/* CSR0 */
#define CSR0_INIT   0x0001
#define CSR0_STRT   0x0002
#define CSR0_STOP   0x0004
#define CSR0_TDMD   0x0008
#define CSR0_TXON   0x0010
#define CSR0_RXON   0x0020
#define CSR0_INEA   0x0040
#define CSR0_INTR   0x0080
#define CSR0_IDON   0x0100
#define CSR0_TINT   0x0200
#define CSR0_RINT   0x0400
#define CSR0_MERR   0x0800
#define CSR0_MISS   0x1000
#define CSR0_CERR   0x2000
#define CSR0_BABL   0x4000
#define CSR0_ERR    0x8000
#define CSR0_EVENTS 0x7F00   /* bity zdarzen kasowane zapisem jedynki */

/* CSR3: maski przerwan */
#define CSR3_IDONM  0x0100

/* CSR4: APAD_XMT | MFCOM | RCVCCOM | TXSTRTM | JABM */
#define CSR4_VALUE  0x0915

/* CSR5 */
#define CSR5_SPND   0x0001

/* CSR15 (tryb) */
#define MODE_LOOP   0x0004
#define MODE_INTL   0x0040
#define MODE_PROM   0x8000

/* BCR */
#define BCR2_ASEL   0x0002
#define BCR32_MIILP 0x0002   /* wewnetrzny loopback PHY (uklady z MII) */

/* ------------------------------------------------------------------ */
/* Deskryptory i blok inicjalizacji (styl programowy 2, 32-bit)       */
/* ------------------------------------------------------------------ */

struct ne2100_rx_desc {
    uint32_t base;        /* adres fizyczny bufora */
    uint16_t buf_length;  /* dopelnienie do dwoch dlugosci bufora */
    uint16_t status;
    uint32_t msg_length;  /* MCNT w bitach 11:0 (z FCS) */
    uint32_t reserved;
} __attribute__((packed));

struct ne2100_tx_desc {
    uint32_t base;
    uint16_t length;      /* dopelnienie do dwoch dlugosci ramki */
    uint16_t status;
    uint32_t misc;        /* bity bledow TMD2 */
    uint32_t reserved;
} __attribute__((packed));

struct ne2100_init_block {
    uint16_t mode;
    uint16_t tlen_rlen;
    uint8_t  phys_addr[6];
    uint16_t reserved;
    uint32_t filter[2];
    uint32_t rx_ring;
    uint32_t tx_ring;
} __attribute__((packed));

typedef char ne2100_assert_rx_desc[(sizeof(struct ne2100_rx_desc) == 16) ? 1 : -1];
typedef char ne2100_assert_tx_desc[(sizeof(struct ne2100_tx_desc) == 16) ? 1 : -1];
typedef char ne2100_assert_init_blk[(sizeof(struct ne2100_init_block) == 28) ? 1 : -1];

/* Status odbiorczy (RMD1) */
#define RMD_OWN     0x8000
#define RMD_OK      0x03    /* po przesunieciu >>8: STP | ENP, bez bledow */
#define RMD_ENP     0x01
#define RMD_BUFF    0x04
#define RMD_CRC     0x08
#define RMD_OFLO    0x10
#define RMD_FRAM    0x20

/* Status nadawczy (TMD1) */
#define TMD_OWN     0x8000
#define TMD_ERR     0x4000
#define TMD_COLL    0x1800  /* MORE | ONE */
#define TMD_START   0x8300  /* OWN | STP | ENP */

/* Bledy nadawcze w TMD2 (misc) */
#define TMD2_BUFF   0x80000000U
#define TMD2_UFLO   0x40000000U
#define TMD2_LCOL   0x10000000U
#define TMD2_LCAR   0x08000000U
#define TMD2_RTRY   0x04000000U

/* ------------------------------------------------------------------ */
/* Parametry                                                          */
/* ------------------------------------------------------------------ */

#define NE2100_LOG_RX       5
#define NE2100_LOG_TX       4
#define NE2100_RX_COUNT     (1U << NE2100_LOG_RX)
#define NE2100_TX_COUNT     (1U << NE2100_LOG_TX)
#define NE2100_RX_MASK      (NE2100_RX_COUNT - 1U)
#define NE2100_TX_MASK      (NE2100_TX_COUNT - 1U)
#define NE2100_BUF_SIZE     1544U

#define NE2100_MAX_FRAME    1514   /* maks. ramka nadawcza bez FCS */
#define NE2100_MIN_FRAME    60
#define NE2100_MAX_MTU      1500
#define NE2100_MIN_MTU      68

#define NE2100_IRQ_BITS     (CSR0_BABL | CSR0_MERR | CSR0_MISS | CSR0_CERR | CSR0_RINT | CSR0_TINT)

/* Kody bledu diagnostycznego. */
#define NE2100_ERR_NONE          0
#define NE2100_ERR_NOT_FOUND     1
#define NE2100_ERR_RESET_FAIL    2
#define NE2100_ERR_MAC_INVALID   3
#define NE2100_ERR_INIT_FAIL     4
#define NE2100_ERR_DMA_FAIL      5
#define NE2100_ERR_UNSUPPORTED   6

/* ------------------------------------------------------------------ */
/* Stan sterownika                                                    */
/* ------------------------------------------------------------------ */

static volatile struct ne2100_rx_desc ne2100_rx_ring[NE2100_RX_COUNT] __attribute__((aligned(16)));
static volatile struct ne2100_tx_desc ne2100_tx_ring[NE2100_TX_COUNT] __attribute__((aligned(16)));
static volatile struct ne2100_init_block ne2100_init_blk __attribute__((aligned(16)));
static uint8_t ne2100_rx_buf[NE2100_RX_COUNT][NE2100_BUF_SIZE] __attribute__((aligned(16)));
static uint8_t ne2100_tx_buf[NE2100_TX_COUNT][NE2100_BUF_SIZE] __attribute__((aligned(16)));

static uint16_t ne2100_io_base;
static uint8_t  ne2100_pci_irq;
static uint8_t  ne2100_irq_num;
static uint8_t  ne2100_irq_enabled;
static uint8_t  ne2100_ready;
static uint8_t  ne2100_started;
static uint8_t  ne2100_mac[6];
static uint16_t ne2100_chip_id;
static const char *ne2100_chip_name_str = "unknown";
static uint8_t  ne2100_has_mii;
static uint8_t  ne2100_has_fset;
static uint8_t  ne2100_has_sram;
static uint8_t  ne2100_phy_count;
static uint8_t  ne2100_phy_id;
static uint32_t ne2100_phy_mask;
static uint16_t ne2100_mode;
static uint32_t ne2100_filter[2];
static uint32_t ne2100_cur_rx;
static uint32_t ne2100_cur_tx;
static uint32_t ne2100_dirty_tx;
static volatile uint8_t ne2100_isr_shadow;   /* bity CSR0[14:8] zebrane przez IRQ */
static uint16_t ne2100_mtu;
static int      ne2100_last_err;
static struct ne2100_stats ne2100_stats;
static uint16_t ne2100_snapshot[128];

/* ------------------------------------------------------------------ */
/* Dostep do rejestrow CSR / BCR (tryb 16-bitowy)                     */
/* ------------------------------------------------------------------ */

static uint16_t ne2100_read_csr(uint16_t idx)
{
    ne2100_outw((uint16_t)(ne2100_io_base + PCNET_RAP), idx);
    return ne2100_inw((uint16_t)(ne2100_io_base + PCNET_RDP));
}

static void ne2100_write_csr(uint16_t idx, uint16_t val)
{
    ne2100_outw((uint16_t)(ne2100_io_base + PCNET_RAP), idx);
    ne2100_outw((uint16_t)(ne2100_io_base + PCNET_RDP), val);
}

static uint16_t ne2100_read_bcr(uint16_t idx)
{
    ne2100_outw((uint16_t)(ne2100_io_base + PCNET_RAP), idx);
    return ne2100_inw((uint16_t)(ne2100_io_base + PCNET_BDP));
}

static void ne2100_write_bcr(uint16_t idx, uint16_t val)
{
    ne2100_outw((uint16_t)(ne2100_io_base + PCNET_RAP), idx);
    ne2100_outw((uint16_t)(ne2100_io_base + PCNET_BDP), val);
}

/*
 * Reset programowy. Karta moze byc w trybie 32-bit DWIO (np. po firmware),
 * wiec najpierw odczyt 32-bit z rejestru resetu DWIO (w trybie 16-bit jest
 * to nieszkodliwe), potem odczyt 16-bit. Po resecie DWIO=0 (tryb 16-bit).
 */
static void ne2100_chip_reset(void)
{
    (void)ne2100_inl((uint16_t)(ne2100_io_base + PCNET_RESET_DWIO));
    (void)ne2100_inw((uint16_t)(ne2100_io_base + PCNET_RESET));
    ne2100_udelay(20);
}

static uint16_t ne2100_inea(void)
{
    return ne2100_irq_enabled ? CSR0_INEA : 0;
}

/* ------------------------------------------------------------------ */
/* MII (uklady 79C971 i nowsze)                                       */
/* ------------------------------------------------------------------ */

#define MII_BMCR        0
#define MII_BMSR        1
#define MII_PHYSID1     2
#define MII_PHYSID2     3
#define BMCR_ISOLATE    0x0400
#define BMSR_LSTATUS    0x0004

static uint16_t ne2100_mdio_read(uint8_t phy, uint8_t reg)
{
    ne2100_write_bcr(33, (uint16_t)(((phy & 0x1F) << 5) | (reg & 0x1F)));
    return ne2100_read_bcr(34);
}

static void ne2100_mdio_write(uint8_t phy, uint8_t reg, uint16_t val)
{
    ne2100_write_bcr(33, (uint16_t)(((phy & 0x1F) << 5) | (reg & 0x1F)));
    ne2100_write_bcr(34, val);
}

static void ne2100_scan_phys(void)
{
    uint8_t i;
    ne2100_phy_count = 0;
    ne2100_phy_mask = 0;
    ne2100_phy_id = (uint8_t)((ne2100_read_bcr(33) >> 5) & 0x1F);

    for (i = 0; i < 32; i++) {
        uint16_t id1 = ne2100_mdio_read(i, MII_PHYSID1);
        uint16_t id2;
        if (id1 == 0xFFFF) continue;
        id2 = ne2100_mdio_read(i, MII_PHYSID2);
        if (id2 == 0xFFFF) continue;
        /* 79C971 i 79C972 maja "widmowy" PHY pod adresem 31 */
        if (i == 31 && ((ne2100_chip_id + 1) & 0xFFFE) == 0x2624) continue;
        ne2100_phy_count++;
        ne2100_phy_mask |= (1U << i);
        ne2100_phy_id = i;
    }
    ne2100_write_bcr(33, (uint16_t)(ne2100_phy_id << 5));
}

/* Gdy aktywne lacze jest na innym PHY, przelacz (izoluj stary, odizoluj nowy). */
static int ne2100_check_otherphy(void)
{
    uint8_t i;
    for (i = 0; i < 32; i++) {
        if (i == ne2100_phy_id) continue;
        if (ne2100_phy_mask & (1U << i)) {
            uint16_t bmsr = ne2100_mdio_read(i, MII_BMSR);
            bmsr = ne2100_mdio_read(i, MII_BMSR);
            if (bmsr != 0xFFFF && (bmsr & BMSR_LSTATUS)) {
                uint16_t bmcr = ne2100_mdio_read(ne2100_phy_id, MII_BMCR);
                ne2100_mdio_write(ne2100_phy_id, MII_BMCR, (uint16_t)(bmcr | BMCR_ISOLATE));
                bmcr = ne2100_mdio_read(i, MII_BMCR);
                ne2100_mdio_write(i, MII_BMCR, (uint16_t)(bmcr & ~BMCR_ISOLATE));
                ne2100_phy_id = i;
                return 1;
            }
        }
    }
    return 0;
}

/* Wywolywac pod blokada. */
static int ne2100_link_status_locked(void)
{
    if (ne2100_has_mii) {
        uint16_t bmsr = ne2100_mdio_read(ne2100_phy_id, MII_BMSR);
        bmsr = ne2100_mdio_read(ne2100_phy_id, MII_BMSR);   /* bit lacza jest "zatrzaskowy" */
        if (bmsr != 0xFFFF && (bmsr & BMSR_LSTATUS)) return 1;
        if (ne2100_phy_count > 1) return ne2100_check_otherphy();
        return 0;
    }
    /* 79C970A w trybie autoselect nie raportuje lacza; starsze uklady tez nie. */
    if (ne2100_chip_id <= 0x2621) return 1;
    return ne2100_read_bcr(4) != 0xC0;
}

/* ------------------------------------------------------------------ */
/* Pierscienie i blok inicjalizacji                                   */
/* ------------------------------------------------------------------ */

static void ne2100_fill_init_block(void)
{
    uint32_t i;
    ne2100_init_blk.mode = ne2100_mode;
    ne2100_init_blk.tlen_rlen = (uint16_t)((NE2100_LOG_TX << 12) | (NE2100_LOG_RX << 4));
    for (i = 0; i < 6; i++) ne2100_init_blk.phys_addr[i] = ne2100_mac[i];
    ne2100_init_blk.reserved = 0;
    ne2100_init_blk.filter[0] = ne2100_filter[0];
    ne2100_init_blk.filter[1] = ne2100_filter[1];
    ne2100_init_blk.rx_ring = NE2100_VIRT_TO_PHYS(&ne2100_rx_ring[0]);
    ne2100_init_blk.tx_ring = NE2100_VIRT_TO_PHYS(&ne2100_tx_ring[0]);
}

static void ne2100_init_rings(void)
{
    uint32_t i;
    uint16_t neg = (uint16_t)(0xF000U | ((0U - NE2100_BUF_SIZE) & 0x0FFFU));

    for (i = 0; i < NE2100_TX_COUNT; i++) {
        ne2100_tx_ring[i].status = 0;          /* wlasnosc CPU */
        ne2100_barrier();
        ne2100_tx_ring[i].base = NE2100_VIRT_TO_PHYS(&ne2100_tx_buf[i][0]);
        ne2100_tx_ring[i].length = 0;
        ne2100_tx_ring[i].misc = 0;
        ne2100_tx_ring[i].reserved = 0;
    }
    for (i = 0; i < NE2100_RX_COUNT; i++) {
        ne2100_rx_ring[i].base = NE2100_VIRT_TO_PHYS(&ne2100_rx_buf[i][0]);
        ne2100_rx_ring[i].buf_length = neg;
        ne2100_rx_ring[i].msg_length = 0;
        ne2100_rx_ring[i].reserved = 0;
        ne2100_barrier();
        ne2100_rx_ring[i].status = RMD_OWN;    /* wlasnosc ukladu */
    }
    ne2100_cur_rx = 0;
    ne2100_cur_tx = 0;
    ne2100_dirty_tx = 0;
    ne2100_fill_init_block();
    ne2100_barrier();
}

static int ne2100_wait_idon(void)
{
    uint32_t i;
    for (i = 0; i < 1000; i++) {
        if (ne2100_read_csr(0) & CSR0_IDON) return 1;
        ne2100_udelay(10);
    }
    return 0;
}

/*
 * STOP -> odtworzenie pierscieni -> INIT (uklad wczytuje blok inicjalizacji)
 * -> zapis csr0_bits (np. STRT | INEA). Wywolywac pod blokada.
 */
static int ne2100_chip_restart(uint16_t csr0_bits)
{
    uint32_t i;
    uint32_t blk = NE2100_VIRT_TO_PHYS(&ne2100_init_blk);

    ne2100_started = 0;
    ne2100_write_csr(0, CSR0_STOP);
    for (i = 0; i < 100; i++) {
        if (ne2100_read_csr(0) & CSR0_STOP) break;
        ne2100_udelay(10);
    }

    ne2100_init_rings();

    ne2100_write_csr(1, (uint16_t)(blk & 0xFFFF));
    ne2100_write_csr(2, (uint16_t)(blk >> 16));
    ne2100_write_csr(3, CSR3_IDONM);
    ne2100_write_csr(4, CSR4_VALUE);
    ne2100_write_csr(0, CSR0_INIT);

    if (!ne2100_wait_idon()) {
        ne2100_last_err = NE2100_ERR_INIT_FAIL;
        return 0;
    }
    /* Bit IDON zostaje ustawiony - jego kasowanie wywoluje blad w 79C974. */
    ne2100_write_csr(0, csr0_bits);
    if (csr0_bits & CSR0_STRT) ne2100_started = 1;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Detekcja karty PCI                                                 */
/* ------------------------------------------------------------------ */

static int ne2100_pci_detect(void)
{
    uint16_t bus;
    uint8_t slot, func, nfunc;

    for (bus = 0; bus < 256; bus++) {
        for (slot = 0; slot < 32; slot++) {
            uint32_t id0 = ne2100_pci_read32((uint8_t)bus, slot, 0, 0x00);
            uint32_t hdr;
            if ((id0 & 0xFFFF) == 0xFFFF) continue;

            hdr = ne2100_pci_read32((uint8_t)bus, slot, 0, 0x0C);
            nfunc = (((hdr >> 16) & 0x80U) != 0) ? 8 : 1;

            for (func = 0; func < nfunc; func++) {
                uint32_t id = ne2100_pci_read32((uint8_t)bus, slot, func, 0x00);
                uint16_t vendor = (uint16_t)id;
                uint16_t device = (uint16_t)(id >> 16);
                uint32_t bar0, command;

                if (vendor != PCI_VENDOR_AMD) continue;
                if (device != PCI_DEVICE_PCNET && device != PCI_DEVICE_PCNET_HOME) continue;

                bar0 = ne2100_pci_read32((uint8_t)bus, slot, func, 0x10);
                if (bar0 == 0 || bar0 == 0xFFFFFFFFU || !(bar0 & 1U)) continue;   /* BAR0 = I/O */

                ne2100_io_base = (uint16_t)(bar0 & 0xFFFCU);
                ne2100_pci_irq = (uint8_t)(ne2100_pci_read32((uint8_t)bus, slot, func, 0x3C) & 0xFF);

                /* I/O space (bit0) + bus master (bit2); dolne 16 bitow = Command, gorne = Status (RW1C) */
                command = ne2100_pci_read32((uint8_t)bus, slot, func, 0x04);
                ne2100_pci_write32((uint8_t)bus, slot, func, 0x04,
                                   (uint32_t)((command & 0xFFFFU) | 0x0005U));
                return 1;
            }
        }
    }
    ne2100_last_err = NE2100_ERR_NOT_FOUND;
    ne2100_io_base = 0;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Identyfikacja ukladu i adres MAC                                   */
/* ------------------------------------------------------------------ */

static int ne2100_mac_valid(const uint8_t *m)
{
    uint32_t i;
    int zero = 1, ones = 1;
    for (i = 0; i < 6; i++) {
        if (m[i] != 0x00) zero = 0;
        if (m[i] != 0xFF) ones = 0;
    }
    if (zero || ones) return 0;
    if (m[0] & 1U) return 0;   /* bit multicast */
    return 1;
}

static int ne2100_probe_chip(void)
{
    uint32_t ver;

    ne2100_chip_reset();

    if (ne2100_read_csr(0) != CSR0_STOP) {
        ne2100_last_err = NE2100_ERR_RESET_FAIL;
        return 0;
    }
    /* test RAP: zapisana wartosc 88 musi dac sie odczytac */
    ne2100_outw((uint16_t)(ne2100_io_base + PCNET_RAP), 88);
    if (ne2100_inw((uint16_t)(ne2100_io_base + PCNET_RAP)) != 88) {
        ne2100_last_err = NE2100_ERR_RESET_FAIL;
        return 0;
    }

    ver = (uint32_t)ne2100_read_csr(88) | ((uint32_t)ne2100_read_csr(89) << 16);
    if ((ver & 0xFFFU) != 0x003U) {
        ne2100_last_err = NE2100_ERR_UNSUPPORTED;
        return 0;
    }
    ne2100_chip_id = (uint16_t)((ver >> 12) & 0xFFFFU);

    ne2100_has_mii = ne2100_has_fset = ne2100_has_sram = 0;

    switch (ne2100_chip_id) {
    case 0x2420: ne2100_chip_name_str = "PCnet/PCI 79C970"; break;
    case 0x2430: ne2100_chip_name_str = "PCnet/PCI 79C970"; break;   /* 970 zglasza wersje 0x2430 */
    case 0x2621: ne2100_chip_name_str = "PCnet/PCI II 79C970A"; break;
    case 0x2623: ne2100_chip_name_str = "PCnet/FAST 79C971"; ne2100_has_mii = 1; ne2100_has_fset = 1; break;
    case 0x2624: ne2100_chip_name_str = "PCnet/FAST+ 79C972"; ne2100_has_mii = 1; ne2100_has_fset = 1; break;
    case 0x2625: ne2100_chip_name_str = "PCnet/FAST III 79C973"; ne2100_has_mii = 1; ne2100_has_sram = 1; break;
    case 0x2626: ne2100_chip_name_str = "PCnet/Home 79C978"; break;
    case 0x2627: ne2100_chip_name_str = "PCnet/FAST III 79C975"; ne2100_has_mii = 1; ne2100_has_sram = 1; break;
    case 0x2628: ne2100_chip_name_str = "PCnet/PRO 79C976"; ne2100_has_mii = 1; break;
    default:
        ne2100_last_err = NE2100_ERR_UNSUPPORTED;
        return 0;
    }
    return 1;
}

/*
 * Po resecie uklad kopiuje adres z PROM do CSR12..14. Gdy CSR i PROM sie
 * roznia (lub CSR jest niepoprawny) a PROM jest poprawny - uzywamy PROM.
 */
static int ne2100_read_mac(void)
{
    uint8_t csr_mac[6], prom_mac[6];
    uint32_t i;
    int same = 1;

    for (i = 0; i < 3; i++) {
        uint16_t v = ne2100_read_csr((uint16_t)(12 + i));
        csr_mac[2 * i]     = (uint8_t)(v & 0xFF);
        csr_mac[2 * i + 1] = (uint8_t)(v >> 8);
    }
    for (i = 0; i < 6; i++) prom_mac[i] = ne2100_inb((uint16_t)(ne2100_io_base + PCNET_APROM + i));
    for (i = 0; i < 6; i++) if (csr_mac[i] != prom_mac[i]) same = 0;

    if (same && ne2100_mac_valid(csr_mac)) {
        for (i = 0; i < 6; i++) ne2100_mac[i] = csr_mac[i];
        return 1;
    }
    if (ne2100_mac_valid(prom_mac)) {
        for (i = 0; i < 6; i++) ne2100_mac[i] = prom_mac[i];
        return 1;
    }
    if (ne2100_mac_valid(csr_mac)) {
        for (i = 0; i < 6; i++) ne2100_mac[i] = csr_mac[i];
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Konfiguracja ukladu i start                                        */
/* ------------------------------------------------------------------ */

static int ne2100_chip_setup(void)
{
    uint16_t v;

    ne2100_chip_reset();
    if (ne2100_read_csr(0) != CSR0_STOP) {
        ne2100_last_err = NE2100_ERR_RESET_FAIL;
        return 0;
    }

    /* 32-bitowy styl programowy (SWSTYLE = 2, SSIZE32) */
    ne2100_write_bcr(20, 2);

    /* automatyczny wybor portu (TP/AUI/MII) */
    v = ne2100_read_bcr(2);
    ne2100_write_bcr(2, (uint16_t)(v | BCR2_ASEL));

    /* 79C971/972: NOUFLO, burst read/write, prog startu nadawania */
    if (ne2100_has_fset) {
        ne2100_write_bcr(18, (uint16_t)(ne2100_read_bcr(18) | 0x0860));
        ne2100_write_csr(80, (uint16_t)((ne2100_read_csr(80) & 0x0C00) | 0x0C00));
    }

    /* 79C973/975: 12 kB SRAM, podzial rowno na Tx/Rx, NOUFLO */
    if (ne2100_has_sram) {
        ne2100_write_bcr(25, 0x17);
        ne2100_write_bcr(26, 0x0C);
        ne2100_write_bcr(18, (uint16_t)(ne2100_read_bcr(18) | (1U << 11)));
    }

    /* PHY (MII): autonegocjacja dla pojedynczego PHY */
    if (ne2100_has_mii) {
        ne2100_scan_phys();
        if (ne2100_phy_count < 2) {
            ne2100_write_bcr(32, (uint16_t)(ne2100_read_bcr(32) | 0x0080));      /* DANAS */
            v = (uint16_t)(ne2100_read_bcr(32) & ~0x0098);
            v |= 0x0020;                                                          /* XPHYANE */
            ne2100_write_bcr(32, v);
        }
    }

    ne2100_mode = 0;
    ne2100_filter[0] = 0;
    ne2100_filter[1] = 0;

    return ne2100_chip_restart((uint16_t)(CSR0_STRT | ne2100_inea()));
}

/* ------------------------------------------------------------------ */
/* Obsluga zdarzen CSR0                                               */
/* ------------------------------------------------------------------ */

/* Wywolywac pod blokada. Kasuje zdarzenia i aktualizuje statystyki. */
static void ne2100_service_csr0_locked(void)
{
    uint16_t csr0 = ne2100_read_csr(0);
    uint8_t sh = __atomic_exchange_n(&ne2100_isr_shadow, 0, __ATOMIC_ACQ_REL);
    uint16_t ev = (uint16_t)((csr0 & CSR0_EVENTS) | ((uint16_t)sh << 8));

    if (csr0 & CSR0_EVENTS)
        ne2100_write_csr(0, (uint16_t)((csr0 & CSR0_EVENTS) | ne2100_inea()));

    if (ev & CSR0_BABL) ne2100_stats.tx_errors++;
    if (ev & CSR0_CERR) ne2100_stats.tx_carrier_lost++;
    if (ev & CSR0_MERR) ne2100_stats.dma_errors++;

    /* uklad zatrzymal sie sam (np. po bledzie krytycznym) - uruchom ponownie */
    if (ne2100_started && (csr0 & CSR0_STOP)) {
        ne2100_stats.tx_errors++;
        ne2100_chip_restart((uint16_t)(CSR0_STRT | ne2100_inea()));
    }
}

/* Zbiera zakonczone ramki nadawcze. Wywolywac pod blokada. */
static void ne2100_tx_reap_locked(void)
{
    int must_restart = 0;

    while (ne2100_dirty_tx != ne2100_cur_tx) {
        uint32_t entry = ne2100_dirty_tx & NE2100_TX_MASK;
        uint16_t st = ne2100_tx_ring[entry].status;

        if (st & TMD_OWN) break;           /* uklad jeszcze nie skonczyl */
        ne2100_barrier();

        if (st & TMD_ERR) {
            uint32_t misc = ne2100_tx_ring[entry].misc;
            ne2100_stats.tx_errors++;
            if (misc & TMD2_RTRY) ne2100_stats.tx_aborts++;
            if (misc & TMD2_LCAR) ne2100_stats.tx_carrier_lost++;
            if (misc & TMD2_LCOL) ne2100_stats.tx_collisions++;
            if (misc & TMD2_BUFF) ne2100_stats.dma_errors++;
            if (misc & TMD2_UFLO) {
                ne2100_stats.tx_fifo_underrun++;
                must_restart = 1;          /* po UFLO nadajnik jest wylaczony */
            }
        } else {
            if (st & TMD_COLL) ne2100_stats.tx_collisions++;
            ne2100_stats.tx_packets++;
        }
        ne2100_dirty_tx++;
    }

    if (must_restart) ne2100_chip_restart((uint16_t)(CSR0_STRT | ne2100_inea()));
}

/* Kolejkuje ramke do nadawania. Zwraca 1 / 0 (brak miejsca). Pod blokada. */
static int ne2100_tx_queue_locked(const uint8_t *src, uint16_t length)
{
    uint32_t entry, i;
    uint16_t send_len = length;

    if ((ne2100_cur_tx - ne2100_dirty_tx) >= NE2100_TX_COUNT) return 0;

    entry = ne2100_cur_tx & NE2100_TX_MASK;
    for (i = 0; i < length; i++) ne2100_tx_buf[entry][i] = src[i];
    while (send_len < NE2100_MIN_FRAME) ne2100_tx_buf[entry][send_len++] = 0x00;

    ne2100_tx_ring[entry].length = (uint16_t)(0U - send_len);
    ne2100_tx_ring[entry].misc = 0;
    ne2100_tx_ring[entry].base = NE2100_VIRT_TO_PHYS(&ne2100_tx_buf[entry][0]);
    ne2100_barrier();
    ne2100_tx_ring[entry].status = TMD_START;      /* bity wlasnosci zawsze na koncu */
    ne2100_barrier();
    ne2100_cur_tx++;

    /* natychmiastowe odpytanie pierscienia nadawczego */
    ne2100_write_csr(0, (uint16_t)(CSR0_TDMD | ne2100_inea()));
    return 1;
}

/* Odbior jednej ramki. Pod blokada. Zwraca dlugosc (bez FCS), 0 = brak. */
static int ne2100_receive_locked(void *frame, uint16_t capacity)
{
    uint32_t tries;
    uint16_t neg = (uint16_t)(0xF000U | ((0U - NE2100_BUF_SIZE) & 0x0FFFU));

    ne2100_service_csr0_locked();
    ne2100_tx_reap_locked();

    for (tries = 0; tries < NE2100_RX_COUNT; tries++) {
        uint32_t entry = ne2100_cur_rx & NE2100_RX_MASK;
        uint16_t st = ne2100_rx_ring[entry].status;
        uint8_t hi;
        int result = 0;

        if (st & RMD_OWN) return 0;        /* kolejna ramka jeszcze nie dotarla */
        ne2100_barrier();

        hi = (uint8_t)(st >> 8) & 0x7F;

        if (hi != RMD_OK) {
            /* blad lub fragment ramki; ogolny blad liczymy raz, na ENP */
            if (hi & RMD_ENP)  ne2100_stats.rx_errors++;
            if (hi & RMD_FRAM) ne2100_stats.rx_frame_errors++;
            if (hi & RMD_OFLO) ne2100_stats.rx_overflow_errors++;
            if (hi & RMD_CRC)  ne2100_stats.rx_crc_errors++;
            if (hi & RMD_BUFF) ne2100_stats.rx_fifo_overrun++;
        } else {
            int len = (int)(ne2100_rx_ring[entry].msg_length & 0xFFFU) - 4;   /* odejmij FCS */

            if (len > (int)NE2100_BUF_SIZE) {
                ne2100_stats.rx_errors++;
            } else if (len < NE2100_MIN_FRAME) {
                ne2100_stats.rx_errors++;                                       /* runt */
            } else if (len > (int)capacity) {
                ne2100_stats.rx_dropped++;
            } else {
                uint8_t *dst = (uint8_t *)frame;
                int i;
                for (i = 0; i < len; i++) dst[i] = ne2100_rx_buf[entry][i];
                ne2100_stats.rx_packets++;
                result = len;
            }
        }

        /* oddaj deskryptor ukladowi (niektore wersje 79C965 zerowaly buf_length) */
        ne2100_rx_ring[entry].buf_length = neg;
        ne2100_barrier();
        ne2100_rx_ring[entry].status = RMD_OWN;
        ne2100_cur_rx++;

        if (result > 0) return result;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Zawieszanie ukladu (CSR5.SPND) na czas zmiany filtrow / trybu       */
/* ------------------------------------------------------------------ */

static int ne2100_suspend_locked(void)
{
    uint32_t i;
    if (ne2100_chip_id < 0x2621) return 0;        /* starsze uklady trzeba zatrzymac */
    ne2100_write_csr(5, (uint16_t)(ne2100_read_csr(5) | CSR5_SPND));
    for (i = 0; i < 200; i++) {
        if (ne2100_read_csr(5) & CSR5_SPND) return 1;
        ne2100_udelay(1000);
    }
    return 0;
}

static void ne2100_resume_locked(void)
{
    ne2100_write_csr(5, (uint16_t)(ne2100_read_csr(5) & ~CSR5_SPND));
}

/* ------------------------------------------------------------------ */
/* API sterownika                                                     */
/* ------------------------------------------------------------------ */

const char *ne2100_driver_name(void)
{
    return "ne2100";
}

const char *ne2100_chip_name(void)
{
    return ne2100_chip_name_str;
}

int ne2100_init(void)
{
    unsigned long fl;

    if (ne2100_ready) return 1;

    ne2100_spin_init(&ne2100_lock);
    ne2100_last_err = NE2100_ERR_NONE;
    ne2100_mtu = NE2100_MAX_MTU;
    ne2100_irq_enabled = 0;
    ne2100_started = 0;
    ne2100_isr_shadow = 0;
    ne2100_stats_reset();

    if (!ne2100_pci_detect()) return 0;

    fl = ne2100_lock_irqsave();

    if (!ne2100_probe_chip()) goto fail;
    if (!ne2100_read_mac()) { ne2100_last_err = NE2100_ERR_MAC_INVALID; goto fail; }
    if (!ne2100_chip_setup()) {
        if (ne2100_last_err == NE2100_ERR_NONE) ne2100_last_err = NE2100_ERR_INIT_FAIL;
        goto fail;
    }

    ne2100_ready = 1;
    ne2100_unlock_irqrestore(fl);
    return 1;

fail:
    ne2100_unlock_irqrestore(fl);
    ne2100_ready = 0;
    ne2100_io_base = 0;
    return 0;
}

int ne2100_is_ready(void)
{
    return ne2100_ready;
}

int ne2100_get_mac(uint8_t mac[6])
{
    uint32_t i;
    if (!ne2100_ready || !mac) return 0;
    for (i = 0; i < 6; i++) mac[i] = ne2100_mac[i];
    return 1;
}

/*
 * Ramka jest kopiowana do pierscienia nadawczego i wysylana asynchronicznie
 * (DMA ukladu). Zwraca: 1 = zakolejkowano, 0 = nie wyslano, -1 = bledne argumenty.
 * Wynik transmisji (bledy, kolizje) trafia do statystyk.
 */
int ne2100_send(const void *frame, uint16_t length)
{
    unsigned long fl;
    uint32_t wait;
    int queued = 0;

    if (!ne2100_ready || !frame || length == 0 || length > NE2100_MAX_FRAME) return -1;

    fl = ne2100_lock_irqsave();

    ne2100_service_csr0_locked();
    ne2100_tx_reap_locked();

    for (wait = 0; wait < 2000U; wait++) {
        if (ne2100_tx_queue_locked((const uint8_t *)frame, length)) { queued = 1; break; }
        ne2100_udelay(10);
        ne2100_tx_reap_locked();
    }

    if (!queued) {
        /* pierscien nadawczy nie oprozni sie - nadajnik zawieszony, restart ukladu */
        ne2100_stats.tx_timeouts++;
        ne2100_stats.tx_errors++;
        ne2100_stats.tx_dropped++;
        ne2100_chip_restart((uint16_t)(CSR0_STRT | ne2100_inea()));
    }

    ne2100_unlock_irqrestore(fl);
    return queued;
}

int ne2100_receive(void *frame, uint16_t capacity)
{
    unsigned long fl;
    int result;

    if (!ne2100_ready || !frame || capacity == 0) return -1;

    fl = ne2100_lock_irqsave();
    result = ne2100_receive_locked(frame, capacity);
    ne2100_unlock_irqrestore(fl);
    return result;
}

void ne2100_shutdown(void)
{
    unsigned long fl;
    if (!ne2100_ready) return;

    fl = ne2100_lock_irqsave();
    ne2100_started = 0;
    ne2100_irq_enabled = 0;
    ne2100_write_csr(0, CSR0_STOP);          /* zatrzymuje ukl. i wylacza INEA */
    ne2100_write_bcr(20, 4);                 /* powrot do trybu 16-bit (jak Linux) */
    ne2100_ready = 0;
    ne2100_unlock_irqrestore(fl);
}

/*
 * Test pelnego toru nadawczo-odbiorczego w trybie wewnetrznego loopbacku
 * ukladu (CSR15: LOOP | INTL; dla ukladow z MII dodatkowo BCR32.MIILP).
 */
int ne2100_loopback_test(void)
{
    enum { NFRAMES = 4, FLEN = 60 };
    uint8_t tx[NFRAMES][FLEN];
    uint8_t rx[NE2100_MAX_FRAME];
    uint16_t saved_mode, saved_bcr32 = 0;
    unsigned long fl;
    uint32_t i, j, t;
    int ok = 1, got = 0;

    if (!ne2100_ready) return 0;

    for (i = 0; i < NFRAMES; i++) {
        for (j = 0; j < 6; j++) { tx[i][j] = ne2100_mac[j]; tx[i][6 + j] = ne2100_mac[j]; }
        tx[i][12] = 0x08; tx[i][13] = 0x06;
        tx[i][14] = (uint8_t)i;
        for (j = 15; j < FLEN; j++) tx[i][j] = (uint8_t)(j * 3 + i);
    }

    fl = ne2100_lock_irqsave();

    saved_mode = ne2100_mode;
    ne2100_write_csr(0, CSR0_STOP);
    ne2100_started = 0;
    if (ne2100_has_mii) {
        saved_bcr32 = ne2100_read_bcr(32);
        ne2100_write_bcr(32, (uint16_t)(saved_bcr32 | BCR32_MIILP));
    }
    ne2100_mode = (uint16_t)(saved_mode | MODE_LOOP | MODE_INTL);

    if (!ne2100_chip_restart(CSR0_STRT)) { ok = 0; goto restore; }

    for (i = 0; i < NFRAMES; i++) {
        if (!ne2100_tx_queue_locked(tx[i], FLEN)) { ok = 0; goto restore; }
    }

    for (t = 0; t < 200U && got < (int)NFRAMES && ok; t++) {
        int len = ne2100_receive_locked(rx, sizeof(rx));
        if (len == 0) { ne2100_udelay(1000); continue; }
        if (len != FLEN) { ok = 0; break; }
        if (rx[14] >= NFRAMES) { ok = 0; break; }
        for (j = 0; j < FLEN; j++) {
            if (rx[j] != tx[rx[14]][j]) { ok = 0; break; }
        }
        got++;
    }
    if (got != (int)NFRAMES) ok = 0;

restore:
    ne2100_write_csr(0, CSR0_STOP);
    ne2100_started = 0;
    if (ne2100_has_mii) ne2100_write_bcr(32, saved_bcr32);
    ne2100_mode = saved_mode;
    ne2100_chip_restart((uint16_t)(CSR0_STRT | ne2100_inea()));

    ne2100_unlock_irqrestore(fl);
    return ok;
}

void ne2100_stats_reset(void)
{
    uint8_t *p = (uint8_t *)&ne2100_stats;
    uint32_t i;
    unsigned long fl = ne2100_lock_irqsave();
    for (i = 0; i < sizeof(ne2100_stats); i++) p[i] = 0;
    ne2100_unlock_irqrestore(fl);
}

int ne2100_stats_get(struct ne2100_stats *out)
{
    unsigned long fl;
    if (!out) return 0;
    fl = ne2100_lock_irqsave();
    if (ne2100_ready) {
        ne2100_service_csr0_locked();
        ne2100_tx_reap_locked();
        /* CSR112 - licznik utraconych ramek (calkowity, nie kasowany przy odczycie) */
        ne2100_stats.rx_missed_packets = ne2100_read_csr(112);
    }
    *out = ne2100_stats;
    ne2100_unlock_irqrestore(fl);
    return 1;
}

/* Wspolna procedura zmiany trybu/filtru: SPND gdy mozliwe, inaczej STOP + restart. */
static void ne2100_apply_rx_config_locked(int suspended)
{
    if (suspended) {
        ne2100_resume_locked();
    } else {
        ne2100_write_csr(0, CSR0_STOP);
        ne2100_chip_restart((uint16_t)(CSR0_STRT | ne2100_inea()));
    }
}

/* addr = 8-bajtowy filtr hashujacy LADRF (64 bity); NULL = przyjmuj wszystkie multicasty. */
int ne2100_set_multicast(const uint8_t *addr)
{
    uint32_t i;
    unsigned long fl;
    int suspended;
    uint16_t w[4];

    if (!ne2100_ready) return 0;

    for (i = 0; i < 4; i++) {
        w[i] = addr ? (uint16_t)(addr[2 * i] | ((uint16_t)addr[2 * i + 1] << 8)) : 0xFFFF;
    }

    fl = ne2100_lock_irqsave();
    suspended = ne2100_suspend_locked();
    if (!suspended) ne2100_write_csr(0, CSR0_STOP);

    ne2100_filter[0] = (uint32_t)w[0] | ((uint32_t)w[1] << 16);
    ne2100_filter[1] = (uint32_t)w[2] | ((uint32_t)w[3] << 16);
    ne2100_init_blk.filter[0] = ne2100_filter[0];
    ne2100_init_blk.filter[1] = ne2100_filter[1];
    for (i = 0; i < 4; i++) ne2100_write_csr((uint16_t)(8 + i), w[i]);

    ne2100_apply_rx_config_locked(suspended);
    ne2100_unlock_irqrestore(fl);
    return 1;
}

int ne2100_set_promiscuous(int enable)
{
    unsigned long fl;
    int suspended;
    uint16_t csr15;

    if (!ne2100_ready) return 0;

    fl = ne2100_lock_irqsave();
    suspended = ne2100_suspend_locked();
    if (!suspended) ne2100_write_csr(0, CSR0_STOP);

    csr15 = ne2100_read_csr(15);
    if (enable) {
        ne2100_mode |= MODE_PROM;
        csr15 |= MODE_PROM;
    } else {
        ne2100_mode = (uint16_t)(ne2100_mode & ~MODE_PROM);
        csr15 = (uint16_t)(csr15 & ~MODE_PROM);
    }
    ne2100_init_blk.mode = ne2100_mode;
    ne2100_write_csr(15, csr15);

    ne2100_apply_rx_config_locked(suspended);
    ne2100_unlock_irqrestore(fl);
    return 1;
}

int ne2100_set_mtu(uint16_t mtu)
{
    if (!ne2100_ready || mtu < NE2100_MIN_MTU || mtu > NE2100_MAX_MTU) return 0;
    ne2100_mtu = mtu;
    return 1;
}

uint16_t ne2100_get_mtu(void)
{
    return ne2100_mtu;
}

int ne2100_link_up(void)
{
    unsigned long fl;
    int up;
    if (!ne2100_ready) return 0;
    fl = ne2100_lock_irqsave();
    up = ne2100_link_status_locked();
    ne2100_unlock_irqrestore(fl);
    return up;
}

int ne2100_last_error(void)
{
    return ne2100_last_err;
}

/* ------------------------------------------------------------------ */
/* Obsluga przerwan                                                   */
/* ------------------------------------------------------------------ */

int ne2100_irq_handler(void);
extern void ne2100_irq_stub(void);

#if defined(__i386__)
/* Wejscie IDT: zachowaj rejestry, wywolaj handler w C, wroc przez iret. */
__asm__(
    ".text\n"
    ".globl ne2100_irq_stub\n"
    "ne2100_irq_stub:\n"
    "    pusha\n"
    "    cld\n"
    "    call ne2100_irq_handler\n"
    "    popa\n"
    "    iret\n"
);
#else
#error "cziken banana"
#endif

int ne2100_irq_enable(uint8_t irq)
{
    unsigned long fl;
    if (!ne2100_ready || irq >= 16) return 0;

    fl = ne2100_lock_irqsave();
    ne2100_irq_num = irq;
    idt_set_gate((uint8_t)(0x20 + irq), (uint32_t)ne2100_irq_stub,
                 GDT_RING0_CODE, 0x8E);
    pik_enable_irq(irq);
    ne2100_isr_shadow = 0;
    ne2100_irq_enabled = 1;
    ne2100_write_csr(0, CSR0_INEA);          /* skasuj zalegle zdarzenia nie jest potrzebne - tylko INEA */
    ne2100_unlock_irqrestore(fl);
    return 1;
}

void ne2100_irq_disable(void)
{
    unsigned long fl;
    if (!ne2100_ready) return;
    fl = ne2100_lock_irqsave();
    ne2100_irq_enabled = 0;
    ne2100_write_csr(0, 0);                  /* INEA = 0; zapis zer nic nie zatrzymuje */
    ne2100_isr_shadow = 0;
    ne2100_unlock_irqrestore(fl);
}

/*
 * Handler IRQ (wywolywany ze stubu, IF=0). Potwierdza zdarzenia ukladu
 * (zapis jedynek do CSR0[14:8], INEA zostaje wlaczone) i zapisuje je w cieniu.
 * Ramki odbiera ne2100_receive() - przeglada pierscien, wiec zadne nie ginie.
 */
int ne2100_irq_handler(void)
{
    int handled = 0;

    if (ne2100_ready && ne2100_irq_enabled) {
        uint16_t csr0;
        ne2100_spin_lock(&ne2100_lock);
        csr0 = ne2100_read_csr(0);
        if (csr0 & CSR0_INTR) {
            uint16_t ev = (uint16_t)(csr0 & CSR0_EVENTS);
            ne2100_write_csr(0, (uint16_t)(ev | CSR0_INEA));
            __atomic_fetch_or(&ne2100_isr_shadow, (uint8_t)(ev >> 8), __ATOMIC_ACQ_REL);
            handled = 1;
        }
        ne2100_spin_unlock(&ne2100_lock);
    }

    /* EOI zawsze - inaczej PIC blokuje linie. */
    if (ne2100_irq_num >= 8) ne2100_outb(0xA0, 0x20);
    ne2100_outb(0x20, 0x20);
    return handled;
}

/* ------------------------------------------------------------------ */
/* Debug: zrzut rejestrow                                             */
/* ------------------------------------------------------------------ */

/*
 * Uklad snapshotu (128 slow 16-bit):
 *   [0..89]    CSR0..CSR89
 *   [90]       CSR112 (liczba utraconych ramek)
 *   [91]       CSR114 (liczba kolizji odbiorczych)
 *   [92..121]  BCR0..BCR29
 *   [122]      0 (BCR30 pomijany - wiesza 79C976)
 *   [123..127] BCR31..BCR35
 */
void ne2100_register_dump(void)
{
    unsigned long fl;
    uint32_t i, n = 0;
    int suspended;

    if (!ne2100_ready) return;
    fl = ne2100_lock_irqsave();
    suspended = ne2100_suspend_locked();

    for (i = 0; i < 90; i++) ne2100_snapshot[n++] = ne2100_read_csr((uint16_t)i);
    ne2100_snapshot[n++] = ne2100_read_csr(112);
    ne2100_snapshot[n++] = ne2100_read_csr(114);
    for (i = 0; i < 30; i++) ne2100_snapshot[n++] = ne2100_read_bcr((uint16_t)i);
    ne2100_snapshot[n++] = 0;
    for (i = 31; i < 36; i++) ne2100_snapshot[n++] = ne2100_read_bcr((uint16_t)i);

    if (suspended) ne2100_resume_locked();
    ne2100_unlock_irqrestore(fl);
}

/* Kopiuje ostatni zrzut do bufora wywolujacego; zwraca liczbe skopiowanych slow. */
int ne2100_get_register_snapshot(uint16_t *out, uint32_t max_words)
{
    uint32_t i, n = (max_words < 128U) ? max_words : 128U;
    unsigned long fl;
    if (!out) return 0;
    fl = ne2100_lock_irqsave();
    for (i = 0; i < n; i++) out[i] = ne2100_snapshot[i];
    ne2100_unlock_irqrestore(fl);
    return (int)n;
}