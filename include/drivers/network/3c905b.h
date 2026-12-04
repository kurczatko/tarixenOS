#ifndef _3C905B_H
#define _3C905B_H

#include <include/printf/types.h>

/* Inicjalizacja sterownika 3Com 3c905B (Vortex/Boomerang, 10/100 Mbps).
 * Wykrywa karte PCI, resetuje, konfiguruje DMA, odczytuje MAC z EEPROM,
 * buduje pierścienie deskryptorow RX/TX i wlacza odbior i nadawanie.
 * Zwraca 1 przy sukcesie, 0 gdy urzadzenie nie zostanie wykryte
 * lub inicjalizacja nie powiedzie sie. */
int _3c905b_init(void);

/* Zwraca 1 gdy sterownik jest zainicjowany i gotowy do pracy. */
int _3c905b_is_ready(void);

/* Pobiera adres MAC karty do bufora 6 bajtow. Zwraca 1 przy sukcesie, 0 przy bledzie. */
int _3c905b_get_mac(uint8_t mac[6]);

/* Wysyla ramke Ethernet. Zwraca 1 przy sukcesie, 0 przy bledzie transmisji
 * lub braku linku, -1 przy blednych argumentach. */
int _3c905b_send(const void *frame, uint16_t length);

/* Odbiera ramke Ethernet. Zwraca liczbe bajtow, 0 gdy brak nowej ramki,
 * -1 przy bledzie. */
int _3c905b_receive(void *frame, uint16_t capacity);

/* Wylacza urzadzenie i oznacza sterownik jako niegotowy. */
void _3c905b_shutdown(void);

/* Pobiera statystyki sterownika (tx/rx pakiety, bledy, porzucone ramki). */
int _3c905b_stats_get(uint32_t *tx_packets, uint32_t *rx_packets,
                      uint32_t *tx_errors, uint32_t *rx_errors,
                      uint32_t *tx_dropped, uint32_t *rx_dropped);

/* Zeruje wszystkie liczniki statystyk. */
void _3c905b_stats_reset(void);

/* Ustawia / pobiera MTU karty (zakres 68..1500). */
int _3c905b_set_mtu(uint16_t mtu);
uint16_t _3c905b_get_mtu(void);

/* Zwraca 1 gdy lacze sieciowe jest aktywne (link up po autonegocjacji PHY). */
int _3c905b_link_up(void);

/* Test loopback (wewnetrzny Vortex): wysyla ramke probna i oczekuje na powrot. */
int _3c905b_loopback_test(void);

/* Opcjonalna obsluga przerwan: instalacja wlaczenie / wylaczenie / obsługa. */
int _3c905b_irq_enable(uint8_t irq);
void _3c905b_irq_disable(void);
int _3c905b_irq_handler(void);

/* Wypisuje rejestry karty do logu jadra (debug). */
void _3c905b_register_dump(void);

/* Kod ostatniego błędu inicjalizacji lub pracy sterownika (_3c905b_ERR_*). */
int _3c905b_last_error(void);

#endif /* _3C905B_H */
