#ifndef NE2100_H
#define NE2100_H

#include <include/printf/types.h>

/* Nazwa sterownika (uzywana przez driver manager i logi). */
extern const char *ne2100_driver_name(void);

/* Inicjalizacja: skanuje PCI, wykrywa karte NE2100, inicjalizuje DS8390.
 * Zwraca 1 przy sukcesie, 0 gdy karta nie zostala wykryta. */
int ne2100_init(void);
int ne2100_is_ready(void);

/* Adres MAC odczytany z PROM karty (z zapasem PAR0..PAR5). */
int ne2100_get_mac(uint8_t mac[6]);

/* Wyslanie ramki Ethernet. Zwraca 1 (sukces), 0 (blad sprzetowy), -1 (zly argument). */
int ne2100_send(const void *frame, uint16_t length);

/* Odbicie jednej ramki. Zwraca dlugosc ramki (>0), 0 (brak ramki), -1 (blad). */
int ne2100_receive(void *frame, uint16_t capacity);

/* Zatrzymanie karty i zwolnienie zasobow. */
void ne2100_shutdown(void);

/* Test wlaczenia (loopback): wysyla i odbiera ramke probna. Zwraca 1 gdy OK. */
int ne2100_loopback_test(void);

/* MTU. */
int ne2100_set_mtu(uint16_t mtu);
uint16_t ne2100_get_mtu(void);

/* Stan lacza (carrier sense z TSR.CRS). */
int ne2100_link_up(void);

/* Statystyki. */
struct ne2100_stats {
    uint32_t tx_packets;
    uint32_t rx_packets;
    uint32_t tx_errors;
    uint32_t rx_errors;
    uint32_t tx_collisions;
    uint32_t tx_aborts;
    uint32_t tx_carrier_lost;
    uint32_t tx_fifo_underrun;
    uint32_t rx_crc_errors;
    uint32_t rx_frame_errors;
    uint32_t rx_fifo_overrun;
    uint32_t rx_missed_packets;
    uint32_t rx_overflow_errors;
    uint32_t tx_timeouts;
    uint32_t dma_errors;
    uint32_t rx_dropped;
    uint32_t tx_dropped;
};

void ne2100_stats_reset(void);
int ne2100_stats_get(struct ne2100_stats *out);

/* Filtry odbioru. */
int ne2100_set_multicast(const uint8_t *addr);
int ne2100_set_promiscuous(int enable);

/* Obsluga przerwan (opcjonalna; domyslnie tryb pollingowy).
 * ne2100_irq_handler jest wywoływana z procedury przerwania IDT. */
int ne2100_irq_enable(uint8_t irq);
void ne2100_irq_disable(void);
int ne2100_irq_handler(void);

/* Kod ostatniego bledu inicjalizacji/pracy (diagnostyka). */
int ne2100_last_error(void);

/* Pomocnicze: wypisanie rejestrow DS8390 (debug). */
void ne2100_register_dump(void);

#endif /* NE2100_H */
