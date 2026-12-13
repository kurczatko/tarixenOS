/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#ifndef DRIVERS_DRUKARKI_DRUKARKA_H
#define DRIVERS_DRUKARKI_DRUKARKA_H

#include <stdint.h>

typedef enum {
    DRK_OK = 0,
    DRK_ERR_NOT_READY,   /*sterownik nie zostal zainicjalizowany*/
    DRK_ERR_OFFLINE,     /*drukarka wylaczona lub odlaczona (SELECT = 0)*/
    DRK_ERR_PAPER,       /*brak papieru*/
    DRK_ERR_FAULT,       /*blad drukarki (ERROR = 0)*/
    DRK_ERR_TIMEOUT,     /*drukarka nie przyjela bajtu w czasie*/
    DRK_ERR_PARAM        /*bledny argument*/
} drk_status_t;

struct drk_stats {
    uint32_t bytes_sent;
    uint32_t pages;
    uint32_t errors;
    uint32_t timeouts;
};

/*inicjalizacja: wykrywa port LPT1 (0x378) i ustawia linie kontrolne*/
int drk_init(void);

/*czy sterownik jest gotowy*/
int drk_is_ready(void);

/*aktualny stan drukarki (online, papier, bledy)*/
drk_status_t drk_status(void);

/*wydruk tekstu (ASCII lub ISO 8859-2); zawija wiersze, dzieli strony*/
drk_status_t drk_print_text(const char *text, uint32_t len);

/*wyslanie surowych danych PCL/PostScript bez zmian*/
drk_status_t drk_print_raw(const uint8_t *data, uint32_t len);

void drk_stats_get(struct drk_stats *out);
void drk_stats_reset(void);

#endif