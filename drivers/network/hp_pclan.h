#ifndef HP_PCLAN_H
#define HP_PCLAN_H

#include <include/printf/types.h>

int  hp_pclan_init(void);
int  hp_pclan_is_ready(void);
int  hp_pclan_get_mac(uint8_t mac[6]);
int  hp_pclan_send(const void *frame, uint16_t length);
int  hp_pclan_receive(void *frame, uint16_t capacity);
void hp_pclan_shutdown(void);
int  hp_pclan_loopback_test(void);
void hp_pclan_stats_reset(void);
int  hp_pclan_stats_get(uint32_t *tx_packets, uint32_t *rx_packets,
                        uint32_t *tx_errors, uint32_t *rx_errors);
int  hp_pclan_set_multicast(const uint8_t *addr);

#endif
