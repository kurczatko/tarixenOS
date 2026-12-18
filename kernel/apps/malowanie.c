/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/apps/malowanie.h>
#include <graphics/czcionka.h>
#include <graphics/okno.h>
#include <graphics/rysowanie.h>
#include <fs/system_plikow.h>
#include <drivers/input/keyboard.h>
#include <include/printf/types.h>
#include <kernel/core/proces.h>

extern uint32_t *obraz;

#define MAL_PLIK "OBRAZ.MAL"

/* ---- okno ---- */
#define WIN_W 460
#define WIN_H 338

/* tresc okna dostaje wspolrzedne (x + 8, y + 30), patrz okno.c.
 * Klik przychodzi wzgledem okna, wiec odejmujemy te wartosci. */
#define MAL_OFS_X 8
#define MAL_OFS_Y 30

/* ---- plotno: ramka 1 px, samo plotno od (1,1) tresci ---- */
#define CANVAS_W 320
#define CANVAS_H 240
#define CANVAS_X 1
#define CANVAS_Y 1
#define BRUSH_R  3

/* ---- panel narzedzi po prawej stronie tresci ---- */
#define PANEL_X     336
#define PANEL_W     96

#define SW_W        44
#define SW_H        30
#define SW_ODSTEP   8
#define SW_Y0       0
#define NAZWA_Y     114

#define BTN_H       22
#define BTN_ODSTEP  6
#define BTN_Y0      136
#define BTN_LICZBA  5

#define STATUS_X    0
#define STATUS_Y    250

/* indeksy przyciskow w panelu */
#define BTN_PEDZEL  0
#define BTN_WIADRO  1
#define BTN_ZAPISZ  2
#define BTN_WCZYTAJ 3
#define BTN_CZYSC   4

/* narzedzia */
#define NARZ_PEDZEL 0
#define NARZ_WIADRO 1

#define MAL_MAKS_STOS (CANVAS_W * CANVAS_H)

/* ---- kolory ---- */
#define KOLOR_TLO_MAL        0x001E293B
#define KOLOR_PRZYCISK_MAL   0x00334155
#define KOLOR_PRZYCISK_AKT   0x003B82F6
#define KOLOR_RAMKA_MAL      0x00475569
#define KOLOR_ZAZNACZENIE    0x00FACC15
#define KOLOR_TEKST_MAL      0x00FFFFFF

static const uint32_t PALETA[6] = {
    KOLOR_CZERWONY, KOLOR_ZIELONY, KOLOR_NIEBIESKI, KOLOR_ZOLTY, KOLOR_CZARNY, KOLOR_BIALY
};
static const char *const NAZWA_PAL[6] = {
    "CZERW", "ZIEL", "NIEB", "ZOLTY", "CZARNY", "GUMKA"
};
static const char *const NAZWA_PRZYCISKU[BTN_LICZBA] = {
    "PEDZEL", "WIADRO", "ZAPISZ", "WCZYTAJ", "CZYSCZ"
};

struct okno okno_malowanie;
uint8_t malowanie_otwarty = 0;

static int malowanie_kolor = 0;
static int malowanie_narzedzie = NARZ_PEDZEL;
static char malowanie_status[32];

/* format pliku: 'M','A','L', szerokosc (2 B), wysokosc (2 B), piksele 4 B */
static char mal_buf[7 + CANVAS_W * CANVAS_H * 4];

/* stos wypelniania (scanline): indeksy pikseli */
static uint32_t mal_stos[MAL_MAKS_STOS];

static int mal_ostatni_x = -1;
static int mal_ostatni_y = -1;
static uint8_t mal_rysowanie = 0;

/* ====================================================================
 * Male narzedzia
 * ==================================================================== */
static int mal_dlugosc(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void malowanie_ustaw_status(const char *tekst)
{
    int i = 0;
    while (tekst[i] && i < 31) {
        malowanie_status[i] = tekst[i];
        i++;
    }
    malowanie_status[i] = 0;
}

/* Tekst wysrodkowany w prostokacie (czcionka 8 px szerokosci i wysokosci). */
static void mal_tekst_srodek(int x, int y, int w, int h, const char *t, uint32_t kol)
{
    int tx = x + (w - mal_dlugosc(t) * 8) / 2;
    int ty = y + (h - 8) / 2;
    rysuj_tekst_chicago(tx, ty, t, kol);
}

static uint32_t mal_piksel(int indeks)
{
    return (uint32_t)(uint8_t)mal_buf[indeks] |
           ((uint32_t)(uint8_t)mal_buf[indeks + 1] << 8) |
           ((uint32_t)(uint8_t)mal_buf[indeks + 2] << 16) |
           ((uint32_t)(uint8_t)mal_buf[indeks + 3] << 24);
}

static int mal_piksel_offset(int px, int py)
{
    return 7 + (py * CANVAS_W + px) * 4;
}

static void malowanie_rysuj_piksel(int px, int py, uint32_t kolor)
{
    int off;
    if (px < 0 || px >= CANVAS_W || py < 0 || py >= CANVAS_H) return;
    off = mal_piksel_offset(px, py);
    mal_buf[off + 0] = (char)(kolor & 0xFF);
    mal_buf[off + 1] = (char)((kolor >> 8) & 0xFF);
    mal_buf[off + 2] = (char)((kolor >> 16) & 0xFF);
    mal_buf[off + 3] = (char)((kolor >> 24) & 0xFF);
}

/* Zapelnia caly bufor plotna na bialo (bez rysowania). */
static void mal_wyczysc_bufor(void)
{
    for (int py = 0; py < CANVAS_H; py++)
        for (int px = 0; px < CANVAS_W; px++)
            malowanie_rysuj_piksel(px, py, KOLOR_BIALY);
}

static void malowanie_rysuj_liniedo(int x0, int y0, int x1, int y1, uint32_t kolor)
{
    int dx = x1 - x0;
    int dy = y1 - y0;
    int sx = dx < 0 ? -1 : 1;
    int sy = dy < 0 ? -1 : 1;
    int cx = x0;
    int cy = y0;
    int err;

    dx = dx < 0 ? -dx : dx;
    dy = dy < 0 ? -dy : dy;
    err = (dx > dy ? dx : -dy) / 2;

    for (;;) {
        malowanie_rysuj_piksel(cx, cy, kolor);
        if (cx == x1 && cy == y1) break;
        {
            int e2 = err;
            if (e2 > -dx) { err -= dy; cx += sx; }
            if (e2 < dy) { err += dx; cy += sy; }
        }
    }
}

static void malowanie_rysuj_petelek(int cx, int cy, uint32_t kolor)
{
    for (int i = -BRUSH_R; i <= BRUSH_R; i++) {
        for (int j = -BRUSH_R; j <= BRUSH_R; j++) {
            malowanie_rysuj_piksel(cx + j, cy + i, kolor);
        }
    }
}

/*
 * Wiaderko: zalewa spojny obszar koloru jak pod (sx, sy) nowym kolorem.
 * Scanline: kazdy przebieg maluje caly odcinek w wierszu i dodaje na stos
 * poczatki odcinkow w wierszach sasiednich.
 */
static void mal_wypelnij(int sx, int sy, uint32_t nowy)
{
    uint32_t stary;
    int n = 0;

    if (sx < 0 || sx >= CANVAS_W || sy < 0 || sy >= CANVAS_H) return;
    stary = mal_piksel(mal_piksel_offset(sx, sy));
    if (stary == nowy) return;

    mal_stos[n++] = (uint32_t)(sy * CANVAS_W + sx);

    while (n > 0) {
        int idx = (int)mal_stos[--n];
        int x = idx % CANVAS_W;
        int y = idx / CANVAS_W;
        int l;
        int r;
        int i;

        if (mal_piksel(mal_piksel_offset(x, y)) != stary) continue;

        l = x;
        while (l > 0 && mal_piksel(mal_piksel_offset(l - 1, y)) == stary) l--;
        r = x;
        while (r < CANVAS_W - 1 && mal_piksel(mal_piksel_offset(r + 1, y)) == stary) r++;

        for (i = l; i <= r; i++)
            malowanie_rysuj_piksel(i, y, nowy);

        for (int dy = -1; dy <= 1; dy += 2) {
            int ny = y + dy;
            int w_odcinku = 0;
            if (ny < 0 || ny >= CANVAS_H) continue;
            for (i = l; i <= r; i++) {
                int pasuje = (mal_piksel(mal_piksel_offset(i, ny)) == stary);
                if (pasuje && !w_odcinku) {
                    if (n < MAL_MAKS_STOS)
                        mal_stos[n++] = (uint32_t)(ny * CANVAS_W + i);
                    w_odcinku = 1;
                } else if (!pasuje) {
                    w_odcinku = 0;
                }
            }
        }
    }
}

/* ====================================================================
 * Zapis i odczyt
 * ==================================================================== */
static int malowanie_zapisz(void)
{
    int total;
    mal_buf[0] = 'M';
    mal_buf[1] = 'A';
    mal_buf[2] = 'L';
    mal_buf[3] = (char)(CANVAS_W & 0xFF);
    mal_buf[4] = (char)(CANVAS_W >> 8);
    mal_buf[5] = (char)(CANVAS_H & 0xFF);
    mal_buf[6] = (char)(CANVAS_H >> 8);
    total = 7 + CANVAS_W * CANVAS_H * 4;

    fs_reset_directory();
    if (create_file(MAL_PLIK, (uint32_t)total) != 0) {
        /* plik juz istnieje - nadpiszemy go write_file */
    }
    if (write_file(MAL_PLIK, mal_buf, (uint32_t)total) != 0) {
        malowanie_ustaw_status("blad zapisu");
        return -1;
    }
    malowanie_ustaw_status("zapisano OBRAZ.MAL");
    return 0;
}

static void malowanie_wczytaj(void)
{
    int odczyt;
    int w;
    int h;

    fs_reset_directory();
    odczyt = read_file(MAL_PLIK, mal_buf, (uint32_t)sizeof(mal_buf));
    if (odczyt < 7 || mal_buf[0] != 'M' || mal_buf[1] != 'A' || mal_buf[2] != 'L') {
        malowanie_ustaw_status("zly format pliku");
        return;
    }
    w = (uint8_t)mal_buf[3] | ((uint8_t)mal_buf[4] << 8);
    h = (uint8_t)mal_buf[5] | ((uint8_t)mal_buf[6] << 8);
    if (w != CANVAS_W || h != CANVAS_H) {
        malowanie_ustaw_status("zly rozmiar plotna");
        return;
    }
    malowanie_ustaw_status("wczytano OBRAZ.MAL");
}

/* ====================================================================
 * Rysowanie
 * ==================================================================== */
static void mal_rysuj_plotno(int x, int y)
{
    rysuj_prostokat(x, y, CANVAS_W + 2, CANVAS_H + 2, KOLOR_RAMKA_MAL);

    for (int py = 0; py < CANVAS_H; py++) {
        uint32_t wiersz = (uint32_t)(y + CANVAS_Y + py) * EKRAN_SZEROKOSC + (uint32_t)(x + CANVAS_X);
        for (int px = 0; px < CANVAS_W; px++) {
            obraz[wiersz + (uint32_t)px] = mal_piksel(mal_piksel_offset(px, py));
        }
    }
}

static void mal_rysuj_panel(int x, int y)
{
    int px0 = x + PANEL_X;

    /* paleta: 2 kolumny x 3 wiersze, bez napisow pod polami */
    for (int i = 0; i < 6; i++) {
        int sx = px0 + (i % 2) * (SW_W + SW_ODSTEP);
        int sy = y + SW_Y0 + (i / 2) * (SW_H + SW_ODSTEP);
        rysuj_prostokat(sx, sy, SW_W, SW_H,
                        i == malowanie_kolor ? KOLOR_ZAZNACZENIE : KOLOR_RAMKA_MAL);
        rysuj_prostokat(sx + 2, sy + 2, SW_W - 4, SW_H - 4, PALETA[i]);
    }

    /* nazwa wybranego koloru */
    mal_tekst_srodek(px0, y + NAZWA_Y, PANEL_W, 8, NAZWA_PAL[malowanie_kolor], KOLOR_TEKST_MAL);

    /* przyciski narzedzi i akcji, jednakowej szerokosci */
    for (int i = 0; i < BTN_LICZBA; i++) {
        int by = y + BTN_Y0 + i * (BTN_H + BTN_ODSTEP);
        int aktywny = (i == BTN_PEDZEL && malowanie_narzedzie == NARZ_PEDZEL) ||
                      (i == BTN_WIADRO && malowanie_narzedzie == NARZ_WIADRO);
        rysuj_prostokat(px0, by, PANEL_W, BTN_H,
                        aktywny ? KOLOR_PRZYCISK_AKT : KOLOR_PRZYCISK_MAL);
        mal_tekst_srodek(px0, by, PANEL_W, BTN_H, NAZWA_PRZYCISKU[i], KOLOR_TEKST_MAL);
    }
}

/* Cala tresc jest malowana od nowa, wiec nic nie zostaje po poprzednim stanie. */
static void malowanie_rysuj_zawartosc(int x, int y, int szerokosc, int wysokosc)
{
    rysuj_prostokat(x, y, szerokosc, wysokosc, KOLOR_TLO_MAL);
    mal_rysuj_plotno(x, y);
    mal_rysuj_panel(x, y);
    rysuj_tekst_chicago(x + STATUS_X, y + STATUS_Y, malowanie_status, KOLOR_TEKST_MAL);
}

/* ====================================================================
 * Zdarzenia
 * ==================================================================== */
static int mal_w_prostokacie(int px, int py, int x, int y, int w, int h)
{
    return px >= x && px < x + w && py >= y && py < y + h;
}

static void malowanie_klik(int x, int y)
{
    /* wspolrzedne wzgledem tresci okna */
    int kx = x - MAL_OFS_X;
    int ky = y - MAL_OFS_Y;
    int px = kx - CANVAS_X;
    int py = ky - CANVAS_Y;

    mal_rysowanie = 0;

    /* plotno */
    if (px >= 0 && px < CANVAS_W && py >= 0 && py < CANVAS_H) {
        uint32_t kolor = PALETA[malowanie_kolor];
        if (malowanie_narzedzie == NARZ_WIADRO) {
            mal_wypelnij(px, py, kolor);
            malowanie_ustaw_status("wypelniono");
        } else {
            mal_rysowanie = 1;
            mal_ostatni_x = px;
            mal_ostatni_y = py;
            malowanie_rysuj_petelek(px, py, kolor);
        }
        okno_narysuj(&okno_malowanie);
        return;
    }

    /* paleta */
    for (int i = 0; i < 6; i++) {
        int sx = PANEL_X + (i % 2) * (SW_W + SW_ODSTEP);
        int sy = SW_Y0 + (i / 2) * (SW_H + SW_ODSTEP);
        if (mal_w_prostokacie(kx, ky, sx, sy, SW_W, SW_H)) {
            malowanie_kolor = i;
            okno_narysuj(&okno_malowanie);
            return;
        }
    }

    /* przyciski */
    for (int i = 0; i < BTN_LICZBA; i++) {
        int by = BTN_Y0 + i * (BTN_H + BTN_ODSTEP);
        if (!mal_w_prostokacie(kx, ky, PANEL_X, by, PANEL_W, BTN_H)) continue;

        switch (i) {
        case BTN_PEDZEL:
            malowanie_narzedzie = NARZ_PEDZEL;
            malowanie_ustaw_status("pedzel");
            break;
        case BTN_WIADRO:
            malowanie_narzedzie = NARZ_WIADRO;
            malowanie_ustaw_status("wiadro: klik wypelnia obszar");
            break;
        case BTN_ZAPISZ:
            malowanie_zapisz();
            break;
        case BTN_WCZYTAJ:
            malowanie_wczytaj();
            break;
        case BTN_CZYSC:
            mal_wyczysc_bufor();
            malowanie_ustaw_status("wyczyszczono");
            break;
        default:
            break;
        }
        okno_narysuj(&okno_malowanie);
        return;
    }
}

static void malowanie_ruch(struct okno *okno, int x, int y)
{
    int px = x - MAL_OFS_X - CANVAS_X;
    int py = y - MAL_OFS_Y - CANVAS_Y;
    uint32_t kolor;

    (void)okno;

    if (!mal_rysowanie) return;
    if (malowanie_narzedzie != NARZ_PEDZEL) return;

    if (px < 0 || px >= CANVAS_W || py < 0 || py >= CANVAS_H) {
        mal_rysowanie = 0;
        mal_ostatni_x = -1;
        mal_ostatni_y = -1;
        return;
    }

    kolor = PALETA[malowanie_kolor];
    if (mal_ostatni_x >= 0 && mal_ostatni_y >= 0)
        malowanie_rysuj_liniedo(mal_ostatni_x, mal_ostatni_y, px, py, kolor);
    malowanie_rysuj_petelek(px, py, kolor);

    mal_ostatni_x = px;
    mal_ostatni_y = py;
    okno_narysuj(&okno_malowanie);
}

/* ====================================================================
 * Otwieranie i klawiatura
 * ==================================================================== */
void malowanie_otworz(void)
{
    if (okno_malowanie.otwarte) {
        if (okno_malowanie.zminimalizowane) {
            okno_przywroc(&okno_malowanie);
        } else {
            okno_ustaw_aktywne(&okno_malowanie);
            okno_odrysuj_wszystkie();
        }
        return;
    }

    malowanie_otwarty = 1;
    malowanie_kolor = 0;
    malowanie_narzedzie = NARZ_PEDZEL;
    mal_ostatni_x = -1;
    mal_ostatni_y = -1;
    mal_rysowanie = 0;
    mal_wyczysc_bufor();
    malowanie_ustaw_status("gotowy");

    okno_stworz(&okno_malowanie, 100, 60, WIN_W, WIN_H, "MALOWANIE", malowanie_rysuj_zawartosc);
    proces_rejestruj_okno("MALOWANIE", &okno_malowanie);
    okno_ustaw_obsluge_klikniecia(&okno_malowanie, malowanie_klik);
    okno_ustaw_obsluge_ruchu(&okno_malowanie, malowanie_ruch);
}

void malowanie_obsluz_klawiature_znak(char znak)
{
    if (!malowanie_otwarty) return;
    if (!okno_malowanie.otwarte) {
        malowanie_otwarty = 0;
        return;
    }
    if (!okno_czy_aktywne(&okno_malowanie)) return;

    if (znak == 27) {
        okno_zamknij(&okno_malowanie);
        malowanie_otwarty = 0;
        return;
    }

    if (znak == 's') {
        malowanie_zapisz();
    } else if (znak == 'l') {
        malowanie_wczytaj();
    } else if (znak == 'c') {
        mal_wyczysc_bufor();
        malowanie_ustaw_status("wyczyszczono");
    } else if (znak == 'p') {
        malowanie_narzedzie = NARZ_PEDZEL;
        malowanie_ustaw_status("pedzel");
    } else if (znak == 'w') {
        malowanie_narzedzie = NARZ_WIADRO;
        malowanie_ustaw_status("wiadro: klik wypelnia obszar");
    } else {
        return;
    }
    okno_narysuj(&okno_malowanie);
}