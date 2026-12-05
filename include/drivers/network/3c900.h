#ifndef _3C900_H
#define _3C900_H

#include <include/printf/types.h>

int _3c900_init(void);

/* Zwraca 1 gdy sterownik jest zainicjowany i gotowy do pracy. */
int _3c900_is_ready(void);

/* Pobiera adres MAC karty do bufora 6 bajtów. Zwraca 1 przy sukcesie, 0 przy błądzie. */
int _3c900_get_mac(uint8_t mac[6]);

/* Wysyła ramkę Ethernet. Zwraca 1 przy sukcesie, 0 przy błądzie transmisji
 * lub braku linku, -1 przy błędnych argumentach. */
int _3c900_send(const void *frame, uint16_t length);

/* Odbiera ramkę Ethernet. Zwraca liczbę bajtów, 0 gdy brak nowej ramki,
 * -1 przy błądzie. */
int _3c900_receive(void *frame, uint16_t capacity);

/* Wyłącza urządzenie i oznacza sterownik jako niegotowy. */
void _3c900_shutdown(void);

/* Pobiera statystyki sterownika (tx/rx pakiety, błędy, kolizje). */
int _3c900_stats_get(uint32_t *tx_packets, uint32_t *rx_packets,
                      uint32_t *tx_errors, uint32_t *rx_errors,
                      uint32_t *tx_dropped, uint32_t *rx_dropped);

/* Zeruje wszystkie liczniki statystyk. */
void _3c900_stats_reset(void);

/* Ustawia / pobiera MTU karty (zakres 68..1500). */
int _3c900_set_mtu(uint16_t mtu);
uint16_t _3c900_get_mtu(void);

/* Zwraca 1 gdy łącze sieciowe jest aktywne (link up). */
int _3c900_link_up(void);

/* Test loopback: wysyła ramkę próbną i oczekuje na powrót. */
int _3c900_loopback_test(void);

/* Obsługa przerwań: włączenie, wyłączenie, obsługa ISR. */
int _3c900_irq_enable(uint8_t irq);
void _3c900_irq_disable(void);
int _3c900_irq_handler(void);

/* Wypisuje rejestry karty do logu jądra (debug). */
void _3c900_register_dump(void);

/* Kod ostatniego błędu inicjalizacji lub pracy sterownika. */
int _3c900_last_error(void);

#endif /* _3C900_H */
