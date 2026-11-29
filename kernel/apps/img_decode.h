/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#ifndef IMG_DECODE_H
#define IMG_DECODE_H

#include <stdint.h>

/* Maksymalna liczba klatek animacji GIF zwracanych przez img_decode_gif_frames. */
#define IMG_ANIM_MAX_FRAMES 20

enum img_format {
    IMG_FMT_NONE = 0,
    IMG_FMT_BMP,
    IMG_FMT_GIF,
    IMG_FMT_PNG,
    IMG_FMT_JPEG
};

/* Bufory robocze, podawane przez wywolujacego. Wszystkie musza byc dostepne w pamieci. */
struct img_buffers {
    uint8_t  *work_a;        /* PNG: strumien po inflate; JPEG: wspolczynniki DCT */
    uint32_t  work_a_max;    /* w bajtach */
    uint8_t  *work_b;        /* JPEG: plany probek Y/Cb/Cr */
    uint32_t  work_b_max;    /* w bajtach */
    uint32_t *work_rgb;      /* pelny obraz RGB 0x00RRGGBB (takze plotno animacji GIF) */
    uint32_t  work_rgb_max;  /* w pikselach */
    uint8_t  *gif_index;     /* GIF: indeksy pikseli klatki */
    uint32_t  gif_index_max; /* w bajtach */
};

/* Rozpoznaje format po naglowku pliku (nie po rozszerzeniu). */
enum img_format img_detect(const uint8_t *data, uint32_t size);

/* Dekoduje pierwsza klatke (dla GIF) lub caly obraz i skaluje go z zachowaniem
 * proporcji do max_w x max_h. Wynik: out[w*h] jako 0x00RRGGBB.
 * Zwraca 1 przy sukcesie. */
int img_decode(const uint8_t *data, uint32_t size, struct img_buffers *buf,
               uint32_t *out, int max_w, int max_h, int *out_w, int *out_h);

/* Dekoduje animowany GIF: kolejne klatki (z zlozeniem na plotnie i obsluga
 * disposal/przezroczystosci), kazda skalowana do tego samego rozmiaru frame_w x frame_h
 * zmieszczonego w max_w x max_h. Klatka i zapisywana jest od out + i*frame_w*frame_h.
 * out_max_px ogranicza laczna liczbe pikseli wyniku. delay_ms[i] = czas klatki i (ms).
 * *frames = liczba zdekodowanych klatek (>= 1 przy sukcesie). Zwraca 1 przy sukcesie. */
int img_decode_gif_frames(const uint8_t *data, uint32_t size, struct img_buffers *buf,
                          uint32_t *out, uint32_t out_max_px, int max_w, int max_h,
                          int max_frames, uint16_t *delay_ms,
                          int *frame_w, int *frame_h, int *frames);

#endif