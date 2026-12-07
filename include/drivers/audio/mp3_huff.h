/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/
#ifndef MP3_HUFF_H
#define MP3_HUFF_H

#include <include/printf/types.h>

/* Dekoduje jedna pare (x,y) z tabeli big_values (0..31).
 * buf: bufor bitow, pos: pozycja w bitach (aktualizowana), end: koniec danych w bitach.
 * Wykonuje tez odczyt linbits i bitow znaku.
 * Zwraca 0 przy sukcesie, -1 przy bledzie (zla tabela, zla sekwencja). */
int mp3d_huff_pair(const uint8_t *buf, uint32_t *pos, uint32_t end,
                   uint8_t table, int *x, int *y);

/* Dekoduje kwadruplet count1 (tabela 0 = A, 1 = B).
 * Zwraca 0 przy sukcesie, -1 przy bledzie. */
int mp3d_huff_quad(const uint8_t *buf, uint32_t *pos, uint32_t end,
                   uint8_t table, int v[4]);

#endif /* MP3_HUFF_H */