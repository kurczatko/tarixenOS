/*
 * prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
 * prosze nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 */

#ifndef I217_H
#define I217_H

#include <include/printf/types.h>

#ifdef __cplusplus
extern "C" {
#endif

int i217_init(void);
int i217_is_ready(void);
int i217_get_mac(uint8_t mac[6]);
int i217_send(const void *frame, uint16_t length);
int i217_receive(void *frame, uint16_t capacity);
void i217_shutdown(void);
int i217_stats_get(uint32_t *tx_packets, uint32_t *rx_packets,
                   uint32_t *tx_errors, uint32_t *rx_errors,
                   uint32_t *tx_dropped, uint32_t *rx_dropped);
void i217_stats_reset(void);
int i217_set_mtu(uint16_t mtu);
uint16_t i217_get_mtu(void);
int i217_link_up(void);
int i217_last_error(void);

#ifdef __cplusplus
}
#endif

#endif
