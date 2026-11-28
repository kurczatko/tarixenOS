/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#ifndef IMG_DECODE_H
#define IMG_DECODE_H

#include <include/printf/types.h>

enum img_format {
    IMG_FMT_NONE = 0,
    IMG_FMT_BMP,
    IMG_FMT_GIF,
    IMG_FMT_PNG,
    IMG_FMT_JPEG
};

/* Bufory robocze, podawane przez wywolujacego (przegladarka albo tapety).
 * Wszystkie musza byc dostepne w pamieci; rozmiary podaje wywolujacy. */
struct img_buffers {
    uint8_t  *work_a;        /* PNG: strumien po inflate; JPEG: wspolczynniki DCT */
    uint32_t  work_a_max;
    uint8_t  *work_b;        /* JPEG: plany probek Y/Cb/Cr */
    uint32_t  work_b_max;
    uint32_t *work_rgb;      /* pelny obraz RGB 0x00RRGGBB przed skalowaniem */
    uint32_t  work_rgb_max;  /* w pikselach */
    uint8_t  *gif_index;     /* GIF: indeksy pikseli */
    uint32_t  gif_index_max; /* w bajtach */
};

/* Rozpoznaje format po naglowku pliku (nie po rozszerzeniu). */
enum img_format img_detect(const uint8_t *data, uint32_t size);

/* Dekoduje obraz i skaluje go (z zachowaniem proporcji, usrednianie)
 * tak, by miescil sie w max_w x max_h. Wynik: out[w*h] jako 0x00RRGGBB,
 * out_w/out_h = wymiary wyniksu. Wymagany rozmiar out: max_w*max_h px.
 * Zwraca 1 przy sukcesie, 0 przy bledzie lub nieobslugiwanym formacie. */
int img_decode(const uint8_t *data, uint32_t size, struct img_buffers *buf,
               uint32_t *out, int max_w, int max_h, int *out_w, int *out_h);

#endif