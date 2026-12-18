/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#ifndef GRAPHICS_PRZYCISK_H
#define GRAPHICS_PRZYCISK_H

#include <include/printf/types.h>

/* styl wygladu */
#define PRZ_STYL_NOWOCZESNY 0
#define PRZ_STYL_KLASYCZNY  1

/* stan przycisku */
#define PRZ_STAN_NORMALNY    0
#define PRZ_STAN_NAJECHANY   1
#define PRZ_STAN_WCISNIETY   2
#define PRZ_STAN_NIEAKTYWNY  3

/* wartosc pola koloru oznaczajaca "kolor z wybranego stylu" */
#define PRZ_DOMYSLNY 0xFF000000u

/*
 * Opis przycisku. Wspolrzedne (x, y) sa w tym samym ukladzie co
 * wspolrzedne przekazywane do przycisk_trafiony() i przycisk_rysuj().
 * Aplikacja zwykle wypelnia strukture przez przycisk_domyslny() i zmienia
 * tylko to, co potrzebne.
 */
struct przycisk {
    int x;
    int y;
    int w;
    int h;
    const char *tekst;
    uint8_t styl;          /* PRZ_STYL_* */
    uint8_t stan;          /* PRZ_STAN_* */
    uint8_t wyrozniony;    /* 1 = aktywne/wybrane (np. narzedzie) */
    uint8_t promien;       /* zaokraglenie rogow (styl nowoczesny), 0 = prostokat */
    uint32_t kolor_tla;    /* PRZ_DOMYSLNY = z stylu */
    uint32_t kolor_tekstu; /* PRZ_DOMYSLNY = z stylu */
    uint32_t kolor_akcentu;/* kolor wyroznienia, PRZ_DOMYSLNY = z stylu */
};

/* Ustawia pola na wartosci domyslne: styl nowoczesny, stan normalny,
 * promien 8 px, wszystkie kolory z stylu. */
void przycisk_domyslny(struct przycisk *p, int x, int y, int w, int h, const char *tekst);

/* Rysuje przycisk zgodnie z jego stylem i stanem. */
void przycisk_rysuj(const struct przycisk *p);

/* Zwraca 1, gdy punkt (x, y) lezy na przycisku. */
int przycisk_trafiony(const struct przycisk *p, int x, int y);

/* Wylicza stan z pozycji kursora i stanu lewego przycisku myszy.
 * Nie zmienia stanu NIEAKTYWNY: jesli przycisk jest nieaktywny, zwraca go. */
uint8_t przycisk_stan_z_kursora(const struct przycisk *p, int x, int y, uint8_t lewy_wcisniety);

#endif