/*
 * prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
 * prosze nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 *
 * Sterownik C++ dla kontrolera Intel Ethernet I217 / I218 (PCH LPT LAN).
 * Tryb pracy: polling (bez przerwan), legacy deskryptory RX/TX.
 */

#include <drivers/network/i217.h>


/* virt -> phys dla buforow DMA (domyslnie: mapowanie 1:1) */
#ifndef I217_VIRT_TO_PHYS
#define I217_VIRT_TO_PHYS(p) ((uint64_t)(unsigned long)(p))
#endif

/* phys -> virt dla BAR0. Obszar (128 KB) MUSI byc zmapowany jako uncached! */
#ifndef I217_MMIO_VIRT
#define I217_MMIO_VIRT(phys) ((void *)(unsigned long)(phys))
#endif

extern "C" void i217_platform_delay_us(uint32_t us) __attribute__((weak));

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA    0xCFC

#define I217_VENDOR        0x8086U

#define I217_DEV_I217_LM   0x153AU
#define I217_DEV_I217_V    0x153BU
#define I217_DEV_I218_LM   0x155AU
#define I217_DEV_I218_V    0x1559U
#define I217_DEV_I218_LM2  0x15A0U
#define I217_DEV_I218_V2   0x15A1U
#define I217_DEV_I218_LM3  0x15A2U
#define I217_DEV_I218_V3   0x15A3U

/* ------------------------------------------------------------------------ */
/* Rejestry MMIO                                                            */
/* ------------------------------------------------------------------------ */
#define I217_CTRL          0x0000U
#define I217_STATUS        0x0008U
#define I217_CTRL_EXT      0x0018U
#define I217_ICR           0x00C0U
#define I217_IMS           0x00D0U
#define I217_IMC           0x00D8U
#define I217_RCTL          0x0100U
#define I217_TCTL          0x0400U
#define I217_TIPG          0x0410U
#define I217_EEMNGCTL      0x1010U
#define I217_RDBAL         0x2800U
#define I217_RDBAH         0x2804U
#define I217_RDLEN         0x2808U
#define I217_RDH           0x2810U
#define I217_RDT           0x2818U
#define I217_RDTR          0x2820U
#define I217_RXDCTL        0x2828U
#define I217_RADV          0x282CU
#define I217_TDBAL         0x3800U
#define I217_TDBAH         0x3804U
#define I217_TDLEN         0x3808U
#define I217_TDH           0x3810U
#define I217_TDT           0x3818U
#define I217_TIDV          0x3820U
#define I217_TXDCTL0       0x3828U
#define I217_TADV          0x382CU
#define I217_TARC0         0x3840U
#define I217_TXDCTL1       0x3928U
#define I217_TARC1         0x3940U
#define I217_RXCSUM        0x5000U
#define I217_RFCTL         0x5008U
#define I217_MTA           0x5200U
#define I217_RAL           0x5400U
#define I217_RAH           0x5404U

/* ------------------------------------------------------------------------ */
/* Bity rejestrow                                                           */
/* ------------------------------------------------------------------------ */
#define I217_CTRL_GIO_MASTER_DISABLE (1U << 2)
#define I217_CTRL_SLU       (1U << 6)
#define I217_CTRL_ASDE      (1U << 5)
#define I217_CTRL_FRCSPD    (1U << 11)
#define I217_CTRL_FRCDPX    (1U << 12)
#define I217_CTRL_RST       (1U << 26)

#define I217_CTRL_EXT_DRV_LOAD (1U << 28)

#define I217_STATUS_FD      (1U << 0)
#define I217_STATUS_LU      (1U << 1)
#define I217_STATUS_GIO_MASTER_ENABLE (1U << 19)

#define I217_EEMNGCTL_CFGDONE_0 (1U << 18)

#define I217_RCTL_EN        (1U << 1)
#define I217_RCTL_UPE       (1U << 3)
#define I217_RCTL_MPE       (1U << 4)
#define I217_RCTL_BAM       (1U << 15)
#define I217_RCTL_SECRC     (1U << 26)
/* BSIZE = 00, BSEX = 0  -> bufory 2048 B */

#define I217_TCTL_EN        (1U << 1)
#define I217_TCTL_PSP       (1U << 3)
#define I217_TCTL_CT_SHIFT  4U
#define I217_TCTL_COLD_SHIFT 12U
#define I217_TCTL_RTLC      (1U << 24)
#define I217_TCTL_MULR      (1U << 28)

#define I217_TIPG_COPPER    (8U | (8U << 10) | (6U << 20))

#define I217_RFCTL_NFSW_DIS (1U << 6)
#define I217_RFCTL_NFSR_DIS (1U << 7)

#define I217_RAH_AV         (1U << 31)

/* TXDCTL: PTHRESH[5:0], HTHRESH[13:8], WTHRESH[21:16], COUNT_DESC bit22, GRAN bit24 */
#define I217_XDCTL_THRESH_MASK  0x003F3F3FU
#define I217_XDCTL_GRAN         (1U << 24)
#define I217_XDCTL_COUNT_DESC   (1U << 22)
#define I217_TXDCTL_VALUE       (I217_XDCTL_GRAN | I217_XDCTL_COUNT_DESC | (1U << 16) | 0x1FU)

/* Komendy / statusy deskryptorow */
#define I217_TXD_CMD_EOP    (1U << 0)
#define I217_TXD_CMD_IFCS   (1U << 1)
#define I217_TXD_CMD_RS     (1U << 3)
#define I217_TXD_STAT_DD    (1U << 0)

#define I217_RXD_STAT_DD    (1U << 0)
#define I217_RXD_STAT_EOP   (1U << 1)
/* CE | SE | SEQ | CXE | RXE */
#define I217_RXD_ERR_FRAME_MASK 0x97U

#define I217_RX_COUNT       64U      /* wielokrotnosc 8 (RDLEN % 128 == 0) */
#define I217_TX_COUNT       16U      /* wielokrotnosc 8 */
#define I217_BUF_SIZE       2048U
#define I217_MAX_FRAME      1514U    /* TX bez FCS (hardware dolozy CRC) */
#define I217_MAX_MTU        1500U

/* Kody bledow last_error() */
#define I217_ERR_NONE       0
#define I217_ERR_NO_DEVICE  1
#define I217_ERR_BAD_BAR    2
#define I217_ERR_RESET      3

/* ------------------------------------------------------------------------ */
/* Deskryptory - KAZDY MUSI MIEC DOKLADNIE 16 BAJTOW BO INACZEJ TWOJE ZYCIE DOBIEGNIE KONCA*/
/* ------------------------------------------------------------------------*/
struct i217_tx_desc {
    uint64_t buffer_addr;
    uint16_t length;
    uint8_t  cso;
    uint8_t  cmd;
    uint8_t  status;
    uint8_t  css;
    uint16_t special;
} __attribute__((packed));

struct i217_rx_desc {
    uint64_t buffer_addr;
    uint16_t length;
    uint16_t checksum;
    uint8_t  status;
    uint8_t  errors;
    uint16_t special;
} __attribute__((packed));

static_assert(sizeof(i217_tx_desc) == 16, "i217_tx_desc musi miec 16 bajtow");
static_assert(sizeof(i217_rx_desc) == 16, "i217_rx_desc musi miec 16 bajtow");

class IntelI217 {
private:
    uint32_t pci_bus;
    uint32_t pci_slot;
    uint32_t pci_func;
    volatile uint32_t *mmio_base;
    uint8_t mac_address[6];
    uint16_t mtu;
    int ready_flag;
    int last_err;

    uint32_t tx_packets_cnt;
    uint32_t rx_packets_cnt;
    uint32_t tx_errors_cnt;
    uint32_t rx_errors_cnt;
    uint32_t tx_dropped_cnt;
    uint32_t rx_dropped_cnt;

    i217_rx_desc rx_ring[I217_RX_COUNT] __attribute__((aligned(128)));
    i217_tx_desc tx_ring[I217_TX_COUNT] __attribute__((aligned(128)));
    uint8_t rx_buffers[I217_RX_COUNT][I217_BUF_SIZE] __attribute__((aligned(16)));
    uint8_t tx_buffers[I217_TX_COUNT][I217_BUF_SIZE] __attribute__((aligned(16)));

    uint32_t rx_cur;   /* nastepny deskryptor RX do odczytu */
    uint32_t tx_cur;   /* nastepny deskryptor TX do uzycia  */

    /* ---------------- PCI ---------------- */
    static void outl(uint16_t port, uint32_t val) {
        __asm__ volatile("outl %0, %1" : : "a"(val), "Nd"(port));
    }

    static uint32_t inl(uint16_t port) {
        uint32_t val;
        __asm__ volatile("inl %1, %0" : "=a"(val) : "Nd"(port));
        return val;
    }

    static uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
        uint32_t addr = 0x80000000U | ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
                        ((uint32_t)func << 8) | (offset & 0xFC);
        outl(PCI_CONFIG_ADDRESS, addr);
        return inl(PCI_CONFIG_DATA);
    }

    static void pci_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t val) {
        uint32_t addr = 0x80000000U | ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
                        ((uint32_t)func << 8) | (offset & 0xFC);
        outl(PCI_CONFIG_ADDRESS, addr);
        outl(PCI_CONFIG_DATA, val);
    }

    static bool is_supported_device(uint16_t dev_id) {
        switch (dev_id) {
        case I217_DEV_I217_LM:
        case I217_DEV_I217_V:
        case I217_DEV_I218_LM:
        case I217_DEV_I218_V:
        case I217_DEV_I218_LM2:
        case I217_DEV_I218_V2:
        case I217_DEV_I218_LM3:
        case I217_DEV_I218_V3:
            return true;
        default:
            return false;
        }
    }

    /* ---------------- MMIO ---------------- */
    uint32_t read_reg(uint32_t reg) {
        return mmio_base[reg / 4];
    }

    void write_reg(uint32_t reg, uint32_t val) {
        mmio_base[reg / 4] = val;
        __asm__ volatile("" : : : "memory");
    }

    /* Wymusza zakonczenie zapisow postowanych (odczyt STATUS) */
    void flush() {
        (void)read_reg(I217_STATUS);
    }

    static void mem_barrier() {
        __asm__ volatile("mfence" : : : "memory");
    }

    /* ---------------- czas ---------------- */
    void delay_us(uint32_t us) {
        if (i217_platform_delay_us) {
            i217_platform_delay_us(us);
            return;
        }
        /* Przyblizenie - nieskalibrowane! Podepnij prawdziwy timer w OS. */
        for (uint32_t i = 0; i < us * 100U; i++) {
            __asm__ volatile("pause" : : : "memory");
        }
    }

    void delay_ms(uint32_t ms) {
        for (uint32_t i = 0; i < ms; i++) delay_us(1000);
    }

    /* Czeka az (reg & mask) == 0. */
    bool wait_clear(uint32_t reg, uint32_t mask, uint32_t timeout_ms) {
        for (uint32_t i = 0; i < timeout_ms; i++) {
            if ((read_reg(reg) & mask) == 0) return true;
            delay_ms(1);
        }
        return (read_reg(reg) & mask) == 0;
    }

    static uint64_t phys(const void *p) {
        return I217_VIRT_TO_PHYS(p);
    }

    /* ---------------- reset ---------------- */
    bool hw_reset() {
        /* maskuj przerwania, wylacz RX/TX */
        write_reg(I217_IMC, 0xFFFFFFFFU);
        write_reg(I217_RCTL, 0);
        write_reg(I217_TCTL, I217_TCTL_PSP);
        flush();
        delay_ms(10);

        /* zatrzymaj DMA master na PCIe przed resetem */
        write_reg(I217_CTRL, read_reg(I217_CTRL) | I217_CTRL_GIO_MASTER_DISABLE);
        wait_clear(I217_STATUS, I217_STATUS_GIO_MASTER_ENABLE, 100);

        /* reset MAC (bez resetu PHY - on wymaga semafora SW/FW) */
        write_reg(I217_CTRL, read_reg(I217_CTRL) | I217_CTRL_RST);
        delay_ms(20);

        if (!wait_clear(I217_CTRL, I217_CTRL_RST, 100)) {
            return false;
        }

        /* czekaj na zaladowanie konfiguracji z NVM */
        for (uint32_t i = 0; i < 100; i++) {
            if (read_reg(I217_EEMNGCTL) & I217_EEMNGCTL_CFGDONE_0) break;
            delay_ms(1);
        }

        /* po resecie znow wylacz przerwania i wyczysc ICR */
        write_reg(I217_IMC, 0xFFFFFFFFU);
        (void)read_reg(I217_ICR);
        return true;
    }

    /* Obejscia bledow ukladow rodziny ICH/PCH (jak w e1000e initialize_hw_bits_ich8lan) */
    void init_hw_bits() {
        uint32_t reg;

        reg = read_reg(I217_CTRL_EXT);
        write_reg(I217_CTRL_EXT, reg | (1U << 22));

        reg = read_reg(I217_TXDCTL0);
        write_reg(I217_TXDCTL0, reg | (1U << 22));
        reg = read_reg(I217_TXDCTL1);
        write_reg(I217_TXDCTL1, reg | (1U << 22));

        reg = read_reg(I217_TARC0);
        reg |= (1U << 23) | (1U << 24) | (1U << 26) | (1U << 27);
        write_reg(I217_TARC0, reg);

        reg = read_reg(I217_TARC1);
        if (read_reg(I217_TCTL) & I217_TCTL_MULR)
            reg &= ~(1U << 28);
        else
            reg |= (1U << 28);
        reg |= (1U << 24) | (1U << 26) | (1U << 30);
        write_reg(I217_TARC1, reg);

        reg = read_reg(I217_RFCTL);
        write_reg(I217_RFCTL, reg | I217_RFCTL_NFSW_DIS | I217_RFCTL_NFSR_DIS);
    }

    void read_mac() {
        uint32_t ral = read_reg(I217_RAL);
        uint32_t rah = read_reg(I217_RAH);
        mac_address[0] = (uint8_t)(ral >> 0);
        mac_address[1] = (uint8_t)(ral >> 8);
        mac_address[2] = (uint8_t)(ral >> 16);
        mac_address[3] = (uint8_t)(ral >> 24);
        mac_address[4] = (uint8_t)(rah >> 0);
        mac_address[5] = (uint8_t)(rah >> 8);

        bool all_zero = (mac_address[0] | mac_address[1] | mac_address[2] |
                         mac_address[3] | mac_address[4] | mac_address[5]) == 0;
        bool all_ff = (mac_address[0] & mac_address[1] & mac_address[2] &
                       mac_address[3] & mac_address[4] & mac_address[5]) == 0xFF;
        bool multicast = (mac_address[0] & 0x01) != 0;

        if (all_zero || all_ff || multicast) {
            /* Lokalnie administrowany MAC (bit 0x02) - nie podszywamy sie pod OUI Intela */
            mac_address[0] = 0x02;
            mac_address[1] = 0x00;
            mac_address[2] = 0x12;
            mac_address[3] = 0x17;
            mac_address[4] = 0x00;
            mac_address[5] = 0x01;
            write_reg(I217_RAL, (uint32_t)mac_address[0] | ((uint32_t)mac_address[1] << 8) |
                                ((uint32_t)mac_address[2] << 16) | ((uint32_t)mac_address[3] << 24));
        }
        /* zawsze ustaw bit Address Valid, bez smieci w polu AS */
        write_reg(I217_RAH, (uint32_t)mac_address[4] | ((uint32_t)mac_address[5] << 8) | I217_RAH_AV);
    }

    void setup_rings() {
        for (uint32_t i = 0; i < I217_RX_COUNT; i++) {
            rx_ring[i].buffer_addr = phys(&rx_buffers[i][0]);
            rx_ring[i].length = 0;
            rx_ring[i].checksum = 0;
            rx_ring[i].status = 0;
            rx_ring[i].errors = 0;
            rx_ring[i].special = 0;
        }
        for (uint32_t i = 0; i < I217_TX_COUNT; i++) {
            tx_ring[i].buffer_addr = phys(&tx_buffers[i][0]);
            tx_ring[i].length = 0;
            tx_ring[i].cso = 0;
            tx_ring[i].cmd = 0;
            tx_ring[i].status = I217_TXD_STAT_DD;   /* wolny */
            tx_ring[i].css = 0;
            tx_ring[i].special = 0;
        }
        rx_cur = 0;
        tx_cur = 0;
        mem_barrier();
    }

    void configure_tx() {
        uint64_t base = phys(&tx_ring[0]);
        write_reg(I217_TDBAL, (uint32_t)(base & 0xFFFFFFFFULL));
        write_reg(I217_TDBAH, (uint32_t)(base >> 32));
        write_reg(I217_TDLEN, sizeof(tx_ring));
        write_reg(I217_TDH, 0);
        write_reg(I217_TDT, 0);
        write_reg(I217_TIPG, I217_TIPG_COPPER);
        write_reg(I217_TIDV, 0);
        write_reg(I217_TADV, 0);

        uint32_t v = read_reg(I217_TXDCTL0);
        write_reg(I217_TXDCTL0, (v & ~I217_XDCTL_THRESH_MASK) | I217_TXDCTL_VALUE);
        v = read_reg(I217_TXDCTL1);
        write_reg(I217_TXDCTL1, (v & ~I217_XDCTL_THRESH_MASK) | I217_TXDCTL_VALUE);

        write_reg(I217_TCTL, I217_TCTL_EN | I217_TCTL_PSP | I217_TCTL_RTLC |
                             (15U << I217_TCTL_CT_SHIFT) | (63U << I217_TCTL_COLD_SHIFT));
    }

    void configure_rx() {
        uint64_t base = phys(&rx_ring[0]);

        write_reg(I217_RCTL, 0);
        flush();
        delay_ms(10);

        write_reg(I217_RDTR, 0);
        write_reg(I217_RADV, 0);
        write_reg(I217_RXCSUM, 0);      /* bez offloadu sum kontrolnych */

        write_reg(I217_RDBAL, (uint32_t)(base & 0xFFFFFFFFULL));
        write_reg(I217_RDBAH, (uint32_t)(base >> 32));
        write_reg(I217_RDLEN, sizeof(rx_ring));
        write_reg(I217_RDH, 0);
        write_reg(I217_RDT, 0);

        /* natychmiastowy write-back deskryptorow RX (WTHRESH = 0, GRAN = 1) */
        write_reg(I217_RXDCTL, I217_XDCTL_GRAN);

        write_reg(I217_RCTL, I217_RCTL_EN | I217_RCTL_BAM | I217_RCTL_MPE | I217_RCTL_SECRC);
        flush();
        delay_ms(1);

        /* dopiero teraz oddajemy deskryptory sprzetowi */
        write_reg(I217_RDT, I217_RX_COUNT - 1);
    }

public:
    IntelI217() {
        reset_state();
    }

    /* Wolane tez z init() - nie polegamy na tym, ze konstruktory globalne sie wykonaly */
    void reset_state() {
        pci_bus = 0;
        pci_slot = 0;
        pci_func = 0;
        mmio_base = nullptr;
        for (int i = 0; i < 6; i++) mac_address[i] = 0;
        mtu = 1500;
        ready_flag = 0;
        last_err = I217_ERR_NONE;
        tx_packets_cnt = 0;
        rx_packets_cnt = 0;
        tx_errors_cnt = 0;
        rx_errors_cnt = 0;
        tx_dropped_cnt = 0;
        rx_dropped_cnt = 0;
        rx_cur = 0;
        tx_cur = 0;
    }

    int init() {
        reset_state();

        /* --- skanowanie PCI --- */
        int found = 0;
        for (uint16_t bus = 0; bus < 256 && !found; bus++) {
            for (uint8_t slot = 0; slot < 32 && !found; slot++) {
                uint32_t id0 = pci_read32((uint8_t)bus, slot, 0, 0x00);
                if ((id0 & 0xFFFF) == 0xFFFF) continue;   /* brak urzadzenia w slocie */

                uint32_t hdr = pci_read32((uint8_t)bus, slot, 0, 0x0C);
                uint8_t max_func = (((hdr >> 16) & 0x80) != 0) ? 8 : 1;

                for (uint8_t func = 0; func < max_func && !found; func++) {
                    uint32_t id = pci_read32((uint8_t)bus, slot, func, 0x00);
                    if ((id & 0xFFFF) != I217_VENDOR) continue;
                    if (is_supported_device((uint16_t)(id >> 16))) {
                        pci_bus = bus;
                        pci_slot = slot;
                        pci_func = func;
                        found = 1;
                    }
                }
            }
        }

        if (!found) {
            last_err = I217_ERR_NO_DEVICE;
            return 0;
        }

        /* --- BAR0 (MMIO) --- */
        uint32_t bar0 = pci_read32((uint8_t)pci_bus, (uint8_t)pci_slot, (uint8_t)pci_func, 0x10);
        if (bar0 == 0 || bar0 == 0xFFFFFFFFU || (bar0 & 1U)) {   /* bit0 = BAR typu I/O */
            last_err = I217_ERR_BAD_BAR;
            return 0;
        }
        uint64_t bar_phys = bar0 & 0xFFFFFFF0U;
        if ((bar0 & 0x6U) == 0x4U) {                              /* BAR 64-bitowy */
            uint32_t hi = pci_read32((uint8_t)pci_bus, (uint8_t)pci_slot, (uint8_t)pci_func, 0x14);
            bar_phys |= (uint64_t)hi << 32;
        }
        mmio_base = (volatile uint32_t *)I217_MMIO_VIRT(bar_phys);

        /* --- Memory Space + Bus Master. Zapisujemy tylko 16 bitow Command,
         *     zeby nie wyzerowac (RW1C) bitow Status w gornej polowie slowa. --- */
        uint32_t cmd = pci_read32((uint8_t)pci_bus, (uint8_t)pci_slot, (uint8_t)pci_func, 0x04);
        pci_write32((uint8_t)pci_bus, (uint8_t)pci_slot, (uint8_t)pci_func, 0x04,
                    (cmd & 0xFFFFU) | 0x06U);

        /* --- reset i konfiguracja --- */
        if (!hw_reset()) {
            last_err = I217_ERR_RESET;
            return 0;
        }

        init_hw_bits();

        /* Link up: MAC ma sie poddac negocjacji PHY, nie wymuszamy predkosci/duplexu */
        uint32_t ctrl = read_reg(I217_CTRL);
        ctrl |= I217_CTRL_SLU;
        ctrl &= ~(I217_CTRL_FRCSPD | I217_CTRL_FRCDPX | I217_CTRL_ASDE);
        write_reg(I217_CTRL, ctrl);

        read_mac();

        /* tablica multicast hash - wyzeruj */
        for (uint32_t i = 0; i < 128; i++) {
            write_reg(I217_MTA + i * 4U, 0);
        }
        flush();

        setup_rings();
        configure_tx();
        configure_rx();

        /* Powiadom firmware (ME/BIOS), ze sterownik przejal kontrole */
        write_reg(I217_CTRL_EXT, read_reg(I217_CTRL_EXT) | I217_CTRL_EXT_DRV_LOAD);
        flush();

        ready_flag = 1;
        return 1;
    }

    int is_ready() {
        return ready_flag;
    }

    int get_mac(uint8_t mac[6]) {
        if (!ready_flag) return 0;
        for (int i = 0; i < 6; i++) {
            mac[i] = mac_address[i];
        }
        return 1;
    }

    int send(const void *frame, uint16_t length) {
        if (!ready_flag || !frame || length == 0 || length > I217_MAX_FRAME) {
            tx_dropped_cnt++;
            return 0;
        }

        uint32_t idx = tx_cur;
        volatile i217_tx_desc *desc = &tx_ring[idx];

        /* deskryptor musi byc wolny (DD ustawione przez sprzet po poprzedniej wysylce) */
        if (!(desc->status & I217_TXD_STAT_DD)) {
            tx_dropped_cnt++;
            return 0;
        }

        uint8_t *dest_buf = &tx_buffers[idx][0];
        const uint8_t *src_buf = (const uint8_t *)frame;
        for (uint16_t i = 0; i < length; i++) {
            dest_buf[i] = src_buf[i];
        }

        uint16_t send_len = length;
        if (send_len < 60) {
            for (uint16_t i = send_len; i < 60; i++) dest_buf[i] = 0;
            send_len = 60;
        }

        desc->buffer_addr = phys(dest_buf);
        desc->length = send_len;
        desc->cso = 0;
        desc->css = 0;
        desc->special = 0;
        desc->status = 0;
        desc->cmd = I217_TXD_CMD_EOP | I217_TXD_CMD_IFCS | I217_TXD_CMD_RS;

        mem_barrier();

        tx_cur = (idx + 1U) % I217_TX_COUNT;
        write_reg(I217_TDT, tx_cur);

        /* czekamy na DD (write-back) - desc jest volatile, wiec petla nie zostanie zoptymalizowana */
        uint32_t timeout = 10000U;
        while (!(desc->status & I217_TXD_STAT_DD) && timeout > 0) {
            timeout--;
            delay_us(1);
        }

        if (!(desc->status & I217_TXD_STAT_DD)) {
            tx_errors_cnt++;
            return 0;
        }

        tx_packets_cnt++;
        return 1;
    }

    int receive(void *frame, uint16_t capacity) {
        if (!ready_flag || !frame) return 0;

        /* petla pomija zle ramki; max jedno okrazenie pierscienia */
        for (uint32_t tries = 0; tries < I217_RX_COUNT; tries++) {
            uint32_t idx = rx_cur;
            volatile i217_rx_desc *desc = &rx_ring[idx];

            uint8_t st = desc->status;
            if (!(st & I217_RXD_STAT_DD)) {
                return 0;   /* brak nowych ramek */
            }
            mem_barrier();

            uint16_t len = desc->length;
            uint8_t err = desc->errors;
            int result = 0;

            bool good = (st & I217_RXD_STAT_EOP) &&
                        !(err & I217_RXD_ERR_FRAME_MASK) &&
                        len > 0 && len <= I217_BUF_SIZE;

            if (!good) {
                rx_errors_cnt++;
            } else if (len > capacity) {
                rx_dropped_cnt++;           /* ramka nie miesci sie w buforze wywolujacego */
            } else {
                const uint8_t *src_buf = &rx_buffers[idx][0];
                uint8_t *dest_buf = (uint8_t *)frame;
                for (uint16_t i = 0; i < len; i++) {
                    dest_buf[i] = src_buf[i];
                }
                rx_packets_cnt++;
                result = (int)len;
            }

            /* oddaj deskryptor sprzetowi */
            desc->buffer_addr = phys(&rx_buffers[idx][0]);
            desc->length = 0;
            desc->errors = 0;
            desc->status = 0;
            mem_barrier();

            write_reg(I217_RDT, idx);       /* ten deskryptor jest teraz ogonem */
            rx_cur = (idx + 1U) % I217_RX_COUNT;

            if (result > 0) return result;
        }
        return 0;
    }

    void shutdown() {
        if (!ready_flag) return;
        write_reg(I217_IMC, 0xFFFFFFFFU);
        write_reg(I217_RCTL, 0);
        write_reg(I217_TCTL, I217_TCTL_PSP);
        flush();
        delay_ms(10);

        /* oddaj kontrole firmware */
        write_reg(I217_CTRL_EXT, read_reg(I217_CTRL_EXT) & ~I217_CTRL_EXT_DRV_LOAD);

        /* wylacz Bus Master */
        uint32_t cmd = pci_read32((uint8_t)pci_bus, (uint8_t)pci_slot, (uint8_t)pci_func, 0x04);
        pci_write32((uint8_t)pci_bus, (uint8_t)pci_slot, (uint8_t)pci_func, 0x04,
                    (cmd & 0xFFFFU) & ~0x04U);

        ready_flag = 0;
    }

    int stats_get(uint32_t *tx_packets, uint32_t *rx_packets,
                  uint32_t *tx_errors, uint32_t *rx_errors,
                  uint32_t *tx_dropped, uint32_t *rx_dropped) {
        if (!tx_packets || !rx_packets || !tx_errors || !rx_errors || !tx_dropped || !rx_dropped) return 0;
        *tx_packets = tx_packets_cnt;
        *rx_packets = rx_packets_cnt;
        *tx_errors = tx_errors_cnt;
        *rx_errors = rx_errors_cnt;
        *tx_dropped = tx_dropped_cnt;
        *rx_dropped = rx_dropped_cnt;
        return 1;
    }

    void stats_reset() {
        tx_packets_cnt = 0;
        rx_packets_cnt = 0;
        tx_errors_cnt = 0;
        rx_errors_cnt = 0;
        tx_dropped_cnt = 0;
        rx_dropped_cnt = 0;
    }

    /* Bufory sa 2 KB i LPE=0, wiec obslugujemy tylko standardowe MTU. */
    int set_mtu(uint16_t new_mtu) {
        if (new_mtu < 46 || new_mtu > I217_MAX_MTU) return 0;
        mtu = new_mtu;
        return 1;
    }

    uint16_t get_mtu() {
        return mtu;
    }

    int link_up() {
        if (!ready_flag) return 0;
        uint32_t status = read_reg(I217_STATUS);
        return (status & I217_STATUS_LU) ? 1 : 0;
    }

    int last_error() {
        return last_err;
    }
};

static IntelI217 g_i217_driver;

extern "C" {

int i217_init(void) {
    return g_i217_driver.init();
}

int i217_is_ready(void) {
    return g_i217_driver.is_ready();
}

int i217_get_mac(uint8_t mac[6]) {
    return g_i217_driver.get_mac(mac);
}

int i217_send(const void *frame, uint16_t length) {
    return g_i217_driver.send(frame, length);
}

int i217_receive(void *frame, uint16_t capacity) {
    return g_i217_driver.receive(frame, capacity);
}

void i217_shutdown(void) {
    g_i217_driver.shutdown();
}

int i217_stats_get(uint32_t *tx_packets, uint32_t *rx_packets,
                   uint32_t *tx_errors, uint32_t *rx_errors,
                   uint32_t *tx_dropped, uint32_t *rx_dropped) {
    return g_i217_driver.stats_get(tx_packets, rx_packets, tx_errors, rx_errors, tx_dropped, rx_dropped);
}

void i217_stats_reset(void) {
    g_i217_driver.stats_reset();
}

int i217_set_mtu(uint16_t mtu) {
    return g_i217_driver.set_mtu(mtu);
}

uint16_t i217_get_mtu(void) {
    return g_i217_driver.get_mtu();
}

int i217_link_up(void) {
    return g_i217_driver.link_up();
}

int i217_last_error(void) {
    return g_i217_driver.last_error();
}

}