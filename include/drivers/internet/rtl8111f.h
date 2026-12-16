/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#ifndef DRIVERS_INTERNET_RTL8111F_H
#define DRIVERS_INTERNET_RTL8111F_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RTL8111F_VENDOR_ID        0x10ECU
#define RTL8111F_DEVICE_ID        0x8168U   /* RTL8111/8168 - podstawowy */
#define RTL8111F_DEVICE_ID_VAR1   0x8161U
#define RTL8111F_DEVICE_ID_VAR2   0x8167U
#define RTL8111F_DEVICE_ID_VAR3   0x8136U
#define RTL8111F_DEVICE_ID_VAR4   0x8169U

/* Pierścienie DMA. Liczba deskryptorów musi być potęgą 2 (wygodniej z maskowaniem). */
#define RTL8111F_RX_DESC_COUNT    64U
#define RTL8111F_TX_DESC_COUNT    64U
#define RTL8111F_RX_BUF_SIZE      2048U
#define RTL8111F_TX_BUF_SIZE      2048U
#define RTL8111F_MAX_FRAME_RMS    1536U     /* RxMaxSize: 1518 + zapas */

/* Rejestry MMIO */
#define RTL8111F_REG_IDR0         0x00U     /* MAC, bajtowo 0x00..0x05 */
#define RTL8111F_REG_MAR0         0x08U     /* multicast hash, 8 bajtów */
#define RTL8111F_REG_TNPDS_LO     0x20U     /* adres ring TX (normal priority) */
#define RTL8111F_REG_TNPDS_HI     0x24U
#define RTL8111F_REG_CR           0x37U     /* ChipCmd */
#define RTL8111F_REG_TPPOLL       0x38U     /* kick TX */
#define RTL8111F_REG_IMR          0x3CU     /* maska przerwań, 16 bit */
#define RTL8111F_REG_ISR          0x3EU     /* status przerwań, 16 bit (zapis 1 = kasuj) */
#define RTL8111F_REG_TCR          0x40U
#define RTL8111F_REG_RCR          0x44U
#define RTL8111F_REG_CFG9346      0x50U     /* odblokowanie rejestrów chronionych */
#define RTL8111F_REG_PHYAR        0x60U     /* dostęp do PHY (MII) */
#define RTL8111F_REG_PHYSTATUS    0x6CU     /* 8 bit: link, duplex, prędkość */
#define RTL8111F_REG_RMS          0xDAU     /* RxMaxSize, 16 bit */
#define RTL8111F_REG_CPLUSCMD     0xE0U     /* tryb C+, 16 bit */
#define RTL8111F_REG_RDSAR_LO     0xE4U     /* adres ring RX */
#define RTL8111F_REG_RDSAR_HI     0xE8U

/* ChipCmd (0x37) */
#define RTL8111F_CR_RST           0x10U
#define RTL8111F_CR_RE            0x08U     /* receiver enable */
#define RTL8111F_CR_TE            0x04U     /* transmitter enable */

/* Cfg9346 */
#define RTL8111F_CFG9346_UNLOCK   0xC0U
#define RTL8111F_CFG9346_LOCK     0x00U

/* TPPOLL */
#define RTL8111F_TPPOLL_NPQ       0x40U

/* ISR / IMR */
#define RTL8111F_ISR_ROK          0x0001U
#define RTL8111F_ISR_RER          0x0002U
#define RTL8111F_ISR_TOK          0x0004U
#define RTL8111F_ISR_TER          0x0008U
#define RTL8111F_ISR_LINKCHG      0x0020U

/* CPlusCmd */
#define RTL8111F_CPLUS_PCIMULRW   0x0008U

/* RCR: bity akceptacji i progi DMA */
#define RTL8111F_RCR_AAP          0x00000001U  /* accept all physical */
#define RTL8111F_RCR_APM          0x00000002U  /* accept physical match (własny MAC) */
#define RTL8111F_RCR_AM           0x00000004U  /* accept multicast */
#define RTL8111F_RCR_AB           0x00000008U  /* accept broadcast */
#define RTL8111F_RCR_MXDMA_UNL    0x00000700U  /* MXDMA = unlimited */
#define RTL8111F_RCR_RXFTH_NONE   0x0000E000U  /* RXFTH = bez progu */
#define RTL8111F_RCR_DEFAULT      (RTL8111F_RCR_APM | RTL8111F_RCR_AM | RTL8111F_RCR_AB | \
                                   RTL8111F_RCR_MXDMA_UNL | RTL8111F_RCR_RXFTH_NONE)

/* TCR */
#define RTL8111F_TCR_MXDMA_UNL    0x00000700U
#define RTL8111F_TCR_IFG_NORMAL   0x03000000U
#define RTL8111F_TCR_DEFAULT      (RTL8111F_TCR_IFG_NORMAL | RTL8111F_TCR_MXDMA_UNL)

/* Deskryptor (opts1) */
#define RTL8111F_DESC_OWN         0x80000000U  /* 1 = własność karty */
#define RTL8111F_DESC_EOR         0x40000000U  /* koniec pierścienia */
#define RTL8111F_DESC_FS          0x20000000U  /* pierwszy segment */
#define RTL8111F_DESC_LS          0x10000000U  /* ostatni segment */
#define RTL8111F_DESC_RX_ERR      0x00200000U  /* RES - błąd odbioru */
#define RTL8111F_DESC_LEN_MASK    0x00003FFFU

/* PHYAR: bit 31 = flaga. Zapis: ustaw flagę+dane, czekaj aż flaga się wyzeruje.
 * Odczyt: wpisz tylko adres, czekaj aż flaga się USTAWI, dane są w bitach 0..15. */
#define RTL8111F_PHYAR_FLAG       0x80000000U
#define RTL8111F_PHYAR_DATA_MASK  0x0000FFFFU

/* Rejestry MII (PHY) */
#define RTL8111F_PHY_REG_BMCR     0x00U
#define RTL8111F_PHY_REG_BMSR     0x01U
#define RTL8111F_BMCR_LOOPBACK    0x4000U
#define RTL8111F_BMCR_RESET       0x8000U
#define RTL8111F_BMCR_AUTONEG     0x1000U
#define RTL8111F_BMCR_RESTART_AN  0x0200U
#define RTL8111F_BMSR_LINK        0x0004U
#define RTL8111F_BMSR_AN_DONE     0x0020U

/* PHYSTATUS (0x6C, 8 bit) */
#define RTL8111F_PHYS_FULLDUP     0x01U
#define RTL8111F_PHYS_LINK        0x02U
#define RTL8111F_PHYS_10          0x04U
#define RTL8111F_PHYS_100         0x08U
#define RTL8111F_PHYS_1000        0x80U

struct rtl8111f_stats {
    uint32_t rx_packets;
    uint32_t rx_bytes;
    uint32_t rx_errors;
    uint32_t tx_packets;
    uint32_t tx_bytes;
    uint32_t tx_errors;
    uint32_t tx_underrun;
    uint32_t tx_aborted;
    uint32_t tx_carrier;
};

struct rtl8111f_link_info {
    uint8_t  link_up;
    uint8_t  full_duplex;
    uint8_t  autoneg_done;
    uint16_t speed_mbps;
};

int  rtl8111f_init(void);
int  rtl8111f_is_ready(void);
int  rtl8111f_get_mac(uint8_t mac[6]);
int  rtl8111f_send(const void *frame, uint16_t length);
int  rtl8111f_receive(void *frame, uint16_t capacity);
int  rtl8111f_link_up(void);
int  rtl8111f_link_info(struct rtl8111f_link_info *info);
int  rtl8111f_speed_mbps(void);
int  rtl8111f_duplex_full(void);
int  rtl8111f_autonegotiate(void);
int  rtl8111f_reset_link(void);
int  rtl8111f_loopback_test(const void *frame, uint16_t length);
void rtl8111f_set_multicast(const uint8_t *addresses, uint32_t count);
void rtl8111f_stats_get(struct rtl8111f_stats *out);
void rtl8111f_stats_reset(void);
void rtl8111f_shutdown(void);
#ifdef __cplusplus
}
#endif

#endif /* DRIVERS_INTERNET_RTL8111F_H */