/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <graphics/rysowanie.h>
#include <graphics/czcionka.h>
#include <graphics/okno.h>
#include <fs/system_plikow.h>
#include <kernel/apps/img_decode.h>
#include <kernel/sys/zegar.h>
#include <drivers/bluetooth/bluetooth.h>
#include <drivers/baterie/bateria.h>
#include <graphics/menu_start.h>
#include <graphics/hal_gfx.h>

/* Biezaca rozdzielczosc ekranu. EKRAN_SZEROKOSC / EKRAN_WYSOKOSC (rysowanie.h)
 * odwoluja sie do tych zmiennych. Wartosci ustawia rysowanie_init() na podstawie
 * trybu VBE wybranego przez vesa.asm. Bufory statyczne maja rozmiar maksymalny
 * (EKRAN_MAKS_*), wiec uklad pamieci tapet i okien sie nie zmienia. */
int ekran_szerokosc = EKRAN_MAKS_SZEROKOSC;
int ekran_wysokosc = EKRAN_MAKS_WYSOKOSC;

/* 0 = tryb nowoczesny, 1 = tryb klasyczny (lata 90, domyslny).
 * Zapisywany w TRYB.CFG, zmieniany przez tryb_klasyczny_ustaw(). */
int tryb_klasyczny = 1;

/* --- uklad gornego paska i docka (musi byc zgodny z menu_start.c i okno.c) --- */
#ifndef PASEK_GORNY_WYSOKOSC
#define PASEK_GORNY_WYSOKOSC (tryb_klasyczny ? 0 : 24)
#endif
#define DOCK_WYSOKOSC_PX    60
#define DOCK_MARGINES_DOLNY 10
#define DOCK_MAG_GORA       28
#define TASKBAR95_H         28
/* w trybie klasycznym "dock" to pasek zadan przy dolnej krawedzi ekranu */
#define DOCK_PAS_Y          (tryb_klasyczny ? (ekran_wysokosc - TASKBAR95_H) : \
                             (ekran_wysokosc - DOCK_MARGINES_DOLNY - DOCK_WYSOKOSC_PX - DOCK_MAG_GORA))
#define DOCK_SZKLO_Y        (tryb_klasyczny ? DOCK_PAS_Y : (DOCK_PAS_Y + DOCK_MAG_GORA))
#define OKNA_DOL_MAKS       (DOCK_SZKLO_Y - 6)
extern void menu_start_rysuj_dock(void);
extern void okno_odrysuj_dolny_pas(void);

/* tryb klasyczny: haki w innych plikach */
extern void menu_start_reset(void);
extern void menu_start_odswiez_tray(void);
extern void okno_dopasuj_do_trybu(void);
extern void pulp_przelicz_uklad(void);

/* PULPIT: ikony pulpitu sa czescia sceny (tapeta -> ikony -> okna -> dock),
 * wiec rysujemy je zawsze tuz po odtworzeniu tapety. Funkcja z pulpit.c
 * przycina rysowanie do podanego prostokata. */
extern void pulp_rysuj_ikony_w_obszarze(int x, int y, int w, int h);

#define CURSOR_W 12
#define CURSOR_H 18
#define KOLOR_TLA 0x0098C74C
#define KOLOR_PASKA_ZADAN 0x002D3E50

#define KOLOR_SZKLO_GORNE 0x001E293B
#define SZKLO_GORNE_ALFA  130

/* Gorny pasek: szklo zanika od gory do dolu. Na samej gorze tint ma alfe
 * GORNY_ALFA_SZKLO, na dolnym pikselu paska alfa spada do 0 i widac tylko tapete. */
#define GORNY_ALFA_SZKLO  120   /* przezroczystosc szkla na gornej krawedzi (0..255) */
#define GORNY_TINT_ALFA   110   /* ile koloru szkla jest w rozmytym tle */
#define GORNY_R           8     /* promien rozmycia tla paska (px) */

/* paleta lata 90 */
#define K95_TLO      0x00C0C0C0
#define K95_JASNY    0x00DFDFDF
#define K95_BIALY    0x00FFFFFF
#define K95_CIEN     0x00808080
#define K95_CZARNY   0x00000000
#define K95_GRANAT   0x00000080
#define KOLOR_PULPIT_95 0x00008080

#define CZAS_X       (EKRAN_SZEROKOSC - 72)
#define CZAS_Y       8
#define INTERNET_X   (EKRAN_SZEROKOSC - 92)
#define INTERNET_Y   5
#define KAM_TOP_W    20
#define KAM_TOP_H    16
#define KAM_TOP_X    (EKRAN_SZEROKOSC - 120)
#define KAM_TOP_Y    4

#define KOLOR_TEKST_BIALY 0x00FFFFFF

#define NAPIS_SZEROKOSC (27 * 8)
#define NAPIS_X (EKRAN_SZEROKOSC - NAPIS_SZEROKOSC - 16)
#define NAPIS_Y (DOCK_SZKLO_Y - 22)
#define NAPIS_WYSOKOSC 8

static inline uint8_t vbe_read8(volatile uint8_t *base, uint32_t off)
{
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
    volatile char *p = (volatile char *)base;
    return *(volatile uint8_t *)(p + off);
#pragma GCC diagnostic pop
}

static volatile uint8_t *pamiec_graficzna = (volatile uint8_t *)0xFD000000;
static uint32_t framebuffer_pitch = EKRAN_MAKS_SZEROKOSC * 4;
static uint8_t framebuffer_bytes_per_pixel = 4;
static uint8_t red_mask_size = 8;
static uint8_t red_field_position = 16;
static uint8_t green_mask_size = 8;
static uint8_t green_field_position = 8;
static uint8_t blue_mask_size = 8;
static uint8_t blue_field_position;
static uint8_t internet_dostepny;
static char czas_paska[9] = "--:--:--";

static const uint8_t kursor_bitmapa[CURSOR_H][CURSOR_W] = {
    {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {1, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {1, 2, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0},
    {1, 2, 2, 2, 1, 0, 0, 0, 0, 0, 0, 0},
    {1, 2, 2, 2, 2, 1, 0, 0, 0, 0, 0, 0},
    {1, 2, 2, 2, 2, 2, 1, 0, 0, 0, 0, 0},
    {1, 2, 2, 2, 2, 2, 2, 1, 0, 0, 0, 0},
    {1, 2, 2, 2, 2, 2, 2, 2, 1, 0, 0, 0},
    {1, 2, 2, 2, 2, 2, 2, 2, 2, 1, 0, 0},
    {1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 0},
    {1, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1},
    {1, 2, 2, 1, 2, 2, 1, 0, 0, 0, 0, 0},
    {1, 2, 1, 1, 2, 2, 1, 0, 0, 0, 0, 0},
    {1, 1, 0, 1, 2, 2, 1, 0, 0, 0, 0, 0},
    {1, 0, 0, 1, 1, 2, 2, 1, 0, 0, 0, 0},
    {0, 0, 0, 0, 1, 2, 2, 1, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0}
};

static int kursor_x;
static int kursor_y;

/* Skala kursora: indeks 0 = 1x, 1 = 2x, 2 = 3x. Ustawiana w ustawienia.c
 * (zapisywana w KURSOR.CFG) i wczytywana przy starcie. */
#define KURSOR_LICZBA_SKAL 3
static int kursor_skala = 0;

static int kursor_mnoznik(void) { return kursor_skala + 1; }
static int kursor_szer(void) { return CURSOR_W * kursor_mnoznik(); }
static int kursor_wys(void) { return CURSOR_H * kursor_mnoznik(); }

static void narysuj_kursor_bitmapa(int x, int y);

uint32_t *obraz = (uint32_t *)0x00400000;
#define TAPETA_BITMAPA_ADRES 0x07200000u
/* rozmiar maksymalny bufora tapety: pelny HD (1920x1080 x 4 bajty = ok. 8.3 MB) */
#define TAPETA_BITMAPA_BAJTY (1920u * 1080u * 4u)
#define PLIK_TAPETA_CIEMNA "TAPETA.BMP"
#define PLIK_TAPETA_JASNA  "TAPETAJ.BMP"
#define PLIK_TAPETA_CFG    "TAPETA.CFG"
#define PLIK_TRYB_CFG      "TRYB.CFG"
static uint32_t *tapeta_bitmapa = (uint32_t *)TAPETA_BITMAPA_ADRES;
static int tapeta_bitmapa_wczytana;
static int tapeta_jasna = 1;
static uint32_t kolor_tapety = KOLOR_TLA;
static int tapeta_gradientowa = 1;
/* Nazwa aktualnej tapety-obrazu w biezacym katalogu (8.3 + kropka + ext). */
static char tapeta_plik[13] = PLIK_TAPETA_JASNA;

/* Bufor na surowy plik obrazu tapety (zaraz za bitmapa tapety, zaokraglony do 1 MB). */
#define TAPETA_BMP_BUF_ADRES (TAPETA_BITMAPA_ADRES + ((TAPETA_BITMAPA_BAJTY + 0xFFFFFu) & ~0xFFFFFu))
#define TAPETA_BMP_BUF_MAX   (10u * 1024u * 1024u)
static uint8_t *const tapeta_file_buf = (uint8_t *)TAPETA_BMP_BUF_ADRES;

/* Bufory robocze dekodera. Ten sam obszar co w browser.c: przegladarka i tapeta
 * nigdy nie dekoduja jednoczesnie (tapeta dekoduje tylko przy zmianie tapety). */
#define TAPETA_WORK_A_ADRES  0x04100000u
#define TAPETA_WORK_A_BYTES  (17u * 1024u * 1024u)
#define TAPETA_WORK_B_ADRES  (TAPETA_WORK_A_ADRES + TAPETA_WORK_A_BYTES)
#define TAPETA_WORK_B_BYTES  (7u * 1024u * 1024u)
#define TAPETA_WORK_C_ADRES  (TAPETA_WORK_B_ADRES + TAPETA_WORK_B_BYTES)
#define TAPETA_GIF_ADRES     (0x03400000u + 9u * 1024u * 1024u + (uint32_t)740u * 460u * 4u)
static struct img_buffers tapeta_bufs;

static void tapeta_bufs_setup(void)
{
    tapeta_bufs.work_a = (uint8_t *)TAPETA_WORK_A_ADRES;
    tapeta_bufs.work_a_max = (uint32_t)TAPETA_WORK_A_BYTES;
    tapeta_bufs.work_b = (uint8_t *)TAPETA_WORK_B_ADRES;
    tapeta_bufs.work_b_max = (uint32_t)TAPETA_WORK_B_BYTES;
    tapeta_bufs.work_rgb = (uint32_t *)TAPETA_WORK_C_ADRES;
    tapeta_bufs.work_rgb_max = 1920u * 1088u;
    tapeta_bufs.gif_index = (uint8_t *)TAPETA_GIF_ADRES;
    tapeta_bufs.gif_index_max = 1920u * 1080u;
}

static uint32_t kolor_tla_dla_x(int x)
{
    uint32_t niebieski = (uint32_t)x * 255 / (EKRAN_SZEROKOSC - 1);
    uint32_t zielony = 255 - niebieski;
    return (zielony << 8) | niebieski;
}

/* piksel tapety (z przycinaniem do ekranu) - zrodlo dla szkla */
static uint32_t tapeta_piksel(int x, int y)
{
    if (x < 0) x = 0;
    if (x >= EKRAN_SZEROKOSC) x = EKRAN_SZEROKOSC - 1;
    if (y < 0) y = 0;
    if (y >= EKRAN_WYSOKOSC) y = EKRAN_WYSOKOSC - 1;
    if (tapeta_bitmapa_wczytana) {
        return tapeta_bitmapa[(uint32_t)y * EKRAN_SZEROKOSC + (uint32_t)x];
    }
    if (tapeta_gradientowa) {
        return kolor_tla_dla_x(x);
    }
    return kolor_tapety;
}

/* maluje tapete w wierszach [y0, y1) */
static void narysuj_tlo_poziome(int y0, int y1)
{
    if (y0 < 0) y0 = 0;
    if (y1 > EKRAN_WYSOKOSC) y1 = EKRAN_WYSOKOSC;
    for (int y = y0; y < y1; y++) {
        uint32_t offset = (uint32_t)y * EKRAN_SZEROKOSC;
        for (int x = 0; x < EKRAN_SZEROKOSC; x++)
            obraz[offset + x] = tapeta_piksel(x, y);
    }
    /* PULPIT: ikony leza nad tapeta */
    if (y1 > y0) pulp_rysuj_ikony_w_obszarze(0, y0, EKRAN_SZEROKOSC, y1 - y0);
}

/* wypelnia prostokat bezposrednio w buforze obraz (z przycinaniem do ekranu) */
static void obraz_prost(int x, int y, int w, int h, uint32_t kolor)
{
    int x2 = x + w;
    int y2 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x2 > EKRAN_SZEROKOSC) x2 = EKRAN_SZEROKOSC;
    if (y2 > EKRAN_WYSOKOSC) y2 = EKRAN_WYSOKOSC;
    for (int py = y; py < y2; py++) {
        uint32_t offset = (uint32_t)py * EKRAN_SZEROKOSC;
        for (int px = x; px < x2; px++) obraz[offset + px] = kolor;
    }
}

#define SZKLO_MAX_H        80
#define SZKLO_R_MAX        14          /* maksymalny promien rozmycia (px) */
#define SZKLO_PAD_MAX      (3 * SZKLO_R_MAX)
#define SZKLO_R_DOMYSLNY   12          /* promien box-bluru (sigma ~ 12.5 px po 3 przebiegach) */
#define SZKLO_NASYCENIE    460         /* 256 = bez zmian, 460 ~ 1.8x */
#define SZKLO_RIM_SZER     384         /* szerokosc swiatla krawedzi w 1/256 px (1.5 px) */
#define SZKLO_RIM_GORA     110         /* sila swiatla na gornej krawedzi (0..255) */
#define SZKLO_RIM_DOL      40          /* sila swiatla na dolnej krawedzi (0..255) */
#define ROZM_MAX_W         (EKRAN_MAKS_SZEROKOSC + 2 * SZKLO_PAD_MAX)
#define ROZM_MAX_H         (SZKLO_MAX_H + 2 * SZKLO_PAD_MAX)

/* Panele o promieniu >= tej wartosci (dock) ida przez plynne szklo float.
 * Mniejsze promienie (menu, pasek gorny) zostaja przy klasycznym rozmyciu. */
#define SZKLO_PLYNNE_PROMIEN_MIN 16

/* bufor roboczy: zrodlo z zapasem, rozmywane in-place */
static uint32_t rozm_bufor[ROZM_MAX_H * ROZM_MAX_W];
/* jedna linia (wiersz lub kolumna) do przetwarzania */
static uint32_t rozm_linia[(ROZM_MAX_W > ROZM_MAX_H) ? ROZM_MAX_W : ROZM_MAX_H];

static uint32_t szklo_zrodlo(int x, int y, int z_obrazu)
{
    if (!z_obrazu) return tapeta_piksel(x, y);
    if (x < 0) x = 0;
    if (x >= EKRAN_SZEROKOSC) x = EKRAN_SZEROKOSC - 1;
    if (y < 0) y = 0;
    if (y >= EKRAN_WYSOKOSC) y = EKRAN_WYSOKOSC - 1;
    return obraz[(uint32_t)y * EKRAN_SZEROKOSC + (uint32_t)x];
}

static uint32_t mieszaj_alfa(uint32_t dest, uint32_t kolor, uint32_t alfa)
{
    uint32_t r = (((dest >> 16) & 0xFF) * (255 - alfa) + ((kolor >> 16) & 0xFF) * alfa) / 255;
    uint32_t g = (((dest >> 8) & 0xFF) * (255 - alfa) + ((kolor >> 8) & 0xFF) * alfa) / 255;
    uint32_t b = ((dest & 0xFF) * (255 - alfa) + (kolor & 0xFF) * alfa) / 255;
    return (r << 16) | (g << 8) | b;
}

static uint32_t szklo_pierw(uint32_t n)
{
    uint32_t r = 0;
    uint32_t bit = 1u << 30;
    while (bit > n) bit >>= 2;
    while (bit) {
        if (n >= r + bit) {
            n -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

/* probka linii z obcieciem indeksu do [0, n) */
static inline uint32_t rozm_probka(int i, int n)
{
    if (i < 0) i = 0;
    if (i >= n) i = n - 1;
    return rozm_linia[i];
}

/* box-blur jednej linii (rozm_linia[0..n)) o promieniu r, wynik zapisany do
 * dst[i * krok]. Suma kroczaca: kazda probka jest dodawana i odejmowana
 * dokladnie raz, niezaleznie od promienia. */
static void rozm_box_linia(uint32_t *dst, int krok, int n, int r)
{
    int dl = 2 * r + 1;
    int sr = 0, sg = 0, sb = 0;

    for (int k = -r; k <= r; k++) {
        uint32_t p = rozm_probka(k, n);
        sr += (int)((p >> 16) & 0xFF);
        sg += (int)((p >> 8) & 0xFF);
        sb += (int)(p & 0xFF);
    }
    for (int i = 0; i < n; i++) {
        dst[i * krok] = ((uint32_t)(sr / dl) << 16) |
                        ((uint32_t)(sg / dl) << 8) |
                        (uint32_t)(sb / dl);
        uint32_t wejscie = rozm_probka(i + r + 1, n);
        uint32_t wyjscie = rozm_probka(i - r, n);
        sr += (int)((wejscie >> 16) & 0xFF) - (int)((wyjscie >> 16) & 0xFF);
        sg += (int)((wejscie >> 8) & 0xFF) - (int)((wyjscie >> 8) & 0xFF);
        sb += (int)(wejscie & 0xFF) - (int)(wyjscie & 0xFF);
    }
}

/* 3 przebiegi box-bluru: poziomo, potem pionowo, w kazdym przebiegu */
static void rozm_rozmyj(int pw, int ph, int r)
{
    for (int przebieg = 0; przebieg < 3; przebieg++) {
        for (int j = 0; j < ph; j++) {
            uint32_t *wiersz = &rozm_bufor[(uint32_t)j * pw];
            for (int i = 0; i < pw; i++) rozm_linia[i] = wiersz[i];
            rozm_box_linia(wiersz, 1, pw, r);
        }
        for (int i = 0; i < pw; i++) {
            uint32_t *kolumna = &rozm_bufor[i];
            for (int j = 0; j < ph; j++) rozm_linia[j] = kolumna[(uint32_t)j * pw];
            rozm_box_linia(kolumna, pw, ph, r);
        }
    }
}

/* pobiera zrodlo (scena lub tapeta) z zapasem wokol prostokata */
static void rozm_wypelnij(int x, int y, int zapas, int pw, int ph, int z_obrazu)
{
    for (int j = 0; j < ph; j++) {
        int sy = y + j - zapas;
        uint32_t *wiersz = &rozm_bufor[(uint32_t)j * pw];
        for (int i = 0; i < pw; i++)
            wiersz[i] = szklo_zrodlo(x + i - zapas, sy, z_obrazu);
    }
}

/* nasycenie wzgledem jasnosci (luma): s = 256 to brak zmiany */
static uint32_t szklo_nasyc(uint32_t c, int s)
{
    int r = (int)((c >> 16) & 0xFF);
    int g = (int)((c >> 8) & 0xFF);
    int b = (int)(c & 0xFF);
    int szar = (77 * r + 150 * g + 29 * b) >> 8;

    r = szar + (r - szar) * s / 256;
    g = szar + (g - szar) * s / 256;
    b = szar + (b - szar) * s / 256;
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* Odleglosc od srodka piksela (lx, ly) do konturu panelu, w 1/256 px.
 * Wartosc dodatnia = wewnatrz. Uzywane tylko przez klasyczne szklo. */
static int szklo_odleglosc256(int lx, int ly, int w, int h, int rr)
{
    int px = lx * 256 + 128;
    int py = ly * 256 + 128;
    int dl = px;
    int dp = w * 256 - px;
    int dg = py;
    int dd = h * 256 - py;
    int prosta = dl;
    int ccx, ccy, dx, dy;

    if (dp < prosta) prosta = dp;
    if (dg < prosta) prosta = dg;
    if (dd < prosta) prosta = dd;
    if (rr <= 0) return prosta;

    if (lx < rr) ccx = rr;
    else if (lx >= w - rr) ccx = w - rr;
    else return prosta;

    if (ly < rr) ccy = rr;
    else if (ly >= h - rr) ccy = h - rr;
    else return prosta;

    dx = px - ccx * 256;
    dy = py - ccy * 256;
    return rr * 256 - (int)szklo_pierw((uint32_t)(dx * dx + dy * dy));
}

/* Jasna krawedz (rim light): najmocniejsza na samym brzegu, gasnie po 1.5 px.
 * Gorna polowa panelu dostaje mocniejsze swiatlo, jak w szkle. */
static uint32_t szklo_rim(uint32_t c, int odl256, int gora)
{
    int sila;
    int a;
    if (odl256 >= SZKLO_RIM_SZER) return c;
    if (odl256 < 0) odl256 = 0;
    sila = (SZKLO_RIM_SZER - odl256) * 256 / SZKLO_RIM_SZER;
    a = sila * (gora ? SZKLO_RIM_GORA : SZKLO_RIM_DOL) / 256;
    if (a > 255) a = 255;
    return mieszaj_alfa(c, 0x00FFFFFF, (uint32_t)a);
}

/* Klasyczne szklo (menu, pasek gorny): rozmycie box + zaokraglony kontur. */
static void rysuj_szklo_r(int x, int y, int w, int h, int promien, uint32_t tint,
                          uint32_t alfa, int z_obrazu, int r_rozmycia)
{
    int r = r_rozmycia;
    int zapas;
    int pw, ph;

    if (w <= 0 || h <= 0) return;
    if (w > EKRAN_SZEROKOSC) w = EKRAN_SZEROKOSC;
    if (h > SZKLO_MAX_H) h = SZKLO_MAX_H;
    if (promien < 0) promien = 0;
    if (promien > w / 2) promien = w / 2;
    if (promien > h / 2) promien = h / 2;
    if (r < 1) r = 1;
    if (r > SZKLO_R_MAX) r = SZKLO_R_MAX;

    zapas = 3 * r;
    pw = w + 2 * zapas;
    ph = h + 2 * zapas;

    rozm_wypelnij(x, y, zapas, pw, ph, z_obrazu);
    rozm_rozmyj(pw, ph, r);

    for (int i = 0; i < h; i++) {
        int py = y + i;
        const uint32_t *zrodlo_wiersz;
        if (py < 0 || py >= EKRAN_WYSOKOSC) continue;
        zrodlo_wiersz = &rozm_bufor[(uint32_t)(i + zapas) * pw + zapas];

        for (int j = 0; j < w; j++) {
            int px = x + j;
            int odl;
            int cov;
            uint32_t c;
            uint32_t dest;

            if (px < 0 || px >= EKRAN_SZEROKOSC) continue;

            odl = szklo_odleglosc256(j, i, w, h, promien);
            cov = odl + 128;
            if (cov <= 0) continue;
            if (cov > 255) cov = 255;

            c = szklo_nasyc(zrodlo_wiersz[j], SZKLO_NASYCENIE);
            c = mieszaj_alfa(c, tint, alfa * (uint32_t)cov / 255);
            if (promien > 0)
                c = szklo_rim(c, odl, i < h / 2);

            dest = obraz[(uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)px];
            obraz[(uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)px] =
                mieszaj_alfa(dest, c, (uint32_t)cov);
        }
    }
}

#define SL_MARGINES     16     /* zapas tla wokol panelu (px) */
#define SL_PANEL_MAX_H  96     /* maksymalna wysokosc panelu */
#define SL_MAX_W        (EKRAN_MAKS_SZEROKOSC + 2 * SL_MARGINES)
#define SL_MAX_H        (SL_PANEL_MAX_H + 2 * SL_MARGINES)
#define SL_BLUR_R       6      /* promien rozmycia tla */

/* Promien rogow docka w pikselach. Ograniczony do polowy wysokosci. */
#define SL_PROMIEN_DOCK 22.0f

#define SL_RIM_PX       10.0f  /* pas krawedzi, w ktorym dziala zalamanie */
#define SL_LENS_PX      5.0f   /* maks. przesuniecie probki na krawedzi (px) */
#define SL_CA           0.03f  /* aberracja chromatyczna (+-3%) */
#define SL_SAT          1.55f  /* nasycenie tla pod szklem */
#define SL_FRES_PX      5.0f   /* szerokosc symetrycznego pasa Fresnela (px) */
#define SL_FRES_SIL     0.22f  /* sila symetrycznego pasa Fresnela */
#define SL_SPEC_PX      3.0f   /* szerokosc odbicia kierunkowego (px) */
#define SL_SPEC_SIL     0.30f  /* sila odbicia kierunkowego (slabsza, bez dzielenia docka) */
#define SL_LX           (-0.5f)      /* kierunek swiatla (znormalizowany) */
#define SL_LY           (-0.8660254f)

static uint32_t sl_src[SL_MAX_W * SL_MAX_H];
static uint32_t sl_tmp[(SL_MAX_W > SL_MAX_H) ? SL_MAX_W : SL_MAX_H];
static uint32_t sl_kol[SL_MAX_H];

/* ---- pomocnicze (float) ---- */

static float sl_fabs(float v)
{
    return v < 0.0f ? -v : v;
}

static float sl_fmax(float a, float b)
{
    return a > b ? a : b;
}

static float sl_fmin(float a, float b)
{
    return a < b ? a : b;
}

static float sl_fclamp(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* pierwiastek metoda Newtona; bez libm, dziala na zwyklym float */
static float sl_fsqrt(float x)
{
    float g;
    if (x <= 0.0f) return 0.0f;
    g = x > 1.0f ? x : 1.0f;
    for (int k = 0; k < 14; k++)
        g = 0.5f * (g + x / g);
    return g;
}

static int sl_klamp(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* podloga dla float (takze ujemnych) */
static int sl_ffloor(float v)
{
    int i = (int)v;
    return ((float)i > v) ? i - 1 : i;
}

/* mieszanie calkowite (uzywane przy zlozeniu panelu z tlem) */
static uint32_t sl_mix(uint32_t d, uint32_t s, int a)
{
    uint32_t ua, ia;
    if (a <= 0) return d;
    if (a >= 255) return s;
    ua = (uint32_t)a;
    ia = 255u - ua;
    uint32_t r = (((d >> 16) & 255u) * ia + ((s >> 16) & 255u) * ua) / 255u;
    uint32_t g = (((d >> 8) & 255u) * ia + ((s >> 8) & 255u) * ua) / 255u;
    uint32_t b = ((d & 255u) * ia + (s & 255u) * ua) / 255u;
    return (r << 16) | (g << 8) | b;
}

/* ---- rozmycie tla (box blur na calkowitych, wystarczajacy) ---- */

static void sl_box_linia(uint32_t *lin, int n, int r)
{
    int dl = 2 * r + 1;
    int sr = 0, sg = 0, sb = 0;

    for (int k = -r; k <= r; k++) {
        uint32_t p = lin[sl_klamp(k, 0, n - 1)];
        sr += (int)((p >> 16) & 255u);
        sg += (int)((p >> 8) & 255u);
        sb += (int)(p & 255u);
    }
    for (int i = 0; i < n; i++) {
        sl_tmp[i] = ((uint32_t)(sr / dl) << 16) |
                    ((uint32_t)(sg / dl) << 8) |
                    (uint32_t)(sb / dl);
        uint32_t in  = lin[sl_klamp(i + r + 1, 0, n - 1)];
        uint32_t out = lin[sl_klamp(i - r, 0, n - 1)];
        sr += (int)((in >> 16) & 255u) - (int)((out >> 16) & 255u);
        sg += (int)((in >> 8) & 255u) - (int)((out >> 8) & 255u);
        sb += (int)(in & 255u) - (int)(out & 255u);
    }
    for (int i = 0; i < n; i++) lin[i] = sl_tmp[i];
}

static void sl_rozmyj(int sw, int sh, int r)
{
    for (int j = 0; j < sh; j++)
        sl_box_linia(&sl_src[(uint32_t)j * sw], sw, r);

    for (int i = 0; i < sw; i++) {
        for (int j = 0; j < sh; j++)
            sl_kol[j] = sl_src[(uint32_t)j * sw + i];
        sl_box_linia(sl_kol, sh, r);
        for (int j = 0; j < sh; j++)
            sl_src[(uint32_t)j * sw + i] = sl_kol[j];
    }
}

/* Bilinearne probkowanie jednego kanalu tla w punkcie (fx, fy) o wspolrzednych
 * ulamkowych. shift: 16 = R, 8 = G, 0 = B. Srodki pikseli sa w calkowitych + 0.5. */
static float sl_probka(float fx, float fy, int sw, int sh, int shift)
{
    float ux = fx - 0.5f;
    float uy = fy - 0.5f;
    int x0 = sl_ffloor(ux);
    int y0 = sl_ffloor(uy);
    float tx = ux - (float)x0;
    float ty = uy - (float)y0;

    int x1 = sl_klamp(x0 + 1, 0, sw - 1);
    int y1 = sl_klamp(y0 + 1, 0, sh - 1);
    x0 = sl_klamp(x0, 0, sw - 1);
    y0 = sl_klamp(y0, 0, sh - 1);

    float c00 = (float)((sl_src[(uint32_t)y0 * sw + (uint32_t)x0] >> shift) & 255u);
    float c10 = (float)((sl_src[(uint32_t)y0 * sw + (uint32_t)x1] >> shift) & 255u);
    float c01 = (float)((sl_src[(uint32_t)y1 * sw + (uint32_t)x0] >> shift) & 255u);
    float c11 = (float)((sl_src[(uint32_t)y1 * sw + (uint32_t)x1] >> shift) & 255u);

    float gora = c00 + (c10 - c00) * tx;
    float dol  = c01 + (c11 - c01) * tx;
    return gora + (dol - gora) * ty;
}

/* Shader jednego piksela panelu (j, i) w panelu o wymiarach w x h.
 * Promien rogow r (float) moze byc dowolny, do 0.5 * min(w, h).
 * Wynik: pokrycie *cov_out (0..255) i kolor *col_out. */
static void sl_shader(int j, int i, int w, int h, float r, int sw, int sh,
                      uint32_t tint, float tint_a, int *cov_out, uint32_t *col_out)
{
    float hw = (float)w * 0.5f;
    float hh = (float)h * 0.5f;

    /* 1. SDF zaokraglonego prostokata; srodek piksela to (j + 0.5, i + 0.5) */
    float px = (float)j + 0.5f - hw;
    float py = (float)i + 0.5f - hh;
    float ax = sl_fabs(px) - (hw - r);
    float ay = sl_fabs(py) - (hh - r);
    float qx = sl_fmax(ax, 0.0f);
    float qy = sl_fmax(ay, 0.0f);
    float poza = sl_fsqrt(qx * qx + qy * qy);
    float wewn = sl_fmin(sl_fmax(ax, ay), 0.0f);
    float sd = poza + wewn - r;          /* ujemne = wewnatrz */

    /* 2. pokrycie krawedzi (AA 1 px) */
    float pokr = sl_fclamp(0.5f - sd, 0.0f, 1.0f);
    if (pokr <= 0.0f) {
        *cov_out = 0;
        return;
    }
    *cov_out = (int)(pokr * 255.0f);

    /* 3. normalna powierzchni (na zewnatrz) z gradientu SDF */
    float nx, ny;
    if (poza > 0.0f) {
        nx = (px < 0.0f ? -qx : qx) / poza;
        ny = (py < 0.0f ? -qy : qy) / poza;
    } else if (ax > ay) {
        nx = px < 0.0f ? -1.0f : 1.0f;
        ny = 0.0f;
    } else {
        nx = 0.0f;
        ny = py < 0.0f ? -1.0f : 1.0f;
    }

    /* glebokosc pod krawedzia w px (0 na krawedzi) */
    float glebia = sl_fmax(-sd, 0.0f);

    /* 4. zalamanie: krzywa smoothstep, najmocniejsza przy krawedzi */
    float t = sl_fclamp(1.0f - glebia / SL_RIM_PX, 0.0f, 1.0f);
    float soczewka = t * t * (3.0f - 2.0f * t) * SL_LENS_PX;
    float ox = -nx * soczewka;
    float oy = -ny * soczewka;

    /* 5. probki R, G, B z roznym przesunieciem (aberracja) */
    float cx = (float)j + 0.5f + (float)SL_MARGINES;
    float cy = (float)i + 0.5f + (float)SL_MARGINES;
    float sR = 1.0f + SL_CA;
    float sB = 1.0f - SL_CA;

    float R = sl_probka(cx + ox * sR, cy + oy * sR, sw, sh, 16);
    float G = sl_probka(cx + ox,      cy + oy,      sw, sh, 8);
    float B = sl_probka(cx + ox * sB, cy + oy * sB, sw, sh, 0);

    /* 6. nasycenie wzgledem jasnosci (luma) */
    float lum = 0.299f * R + 0.587f * G + 0.114f * B;
    R = lum + (R - lum) * SL_SAT;
    G = lum + (G - lum) * SL_SAT;
    B = lum + (B - lum) * SL_SAT;
    R = sl_fclamp(R, 0.0f, 255.0f);
    G = sl_fclamp(G, 0.0f, 255.0f);
    B = sl_fclamp(B, 0.0f, 255.0f);

    /* 7. tint szkla, zmniejszony pokryciem krawedzi */
    float ta = tint_a * pokr;
    float tR = (float)((tint >> 16) & 255u);
    float tG = (float)((tint >> 8) & 255u);
    float tB = (float)(tint & 255u);
    R += (tR - R) * ta;
    G += (tG - G) * ta;
    B += (tB - B) * ta;

    /* 8. Fresnel SYMETRYCZNY: rozjasnienie zalezy tylko od odleglosci od
     *    krawedzi, nie od tego, czy jest ona na gorze czy na dole. */
    float fz = sl_fclamp(1.0f - glebia / SL_FRES_PX, 0.0f, 1.0f);
    float rim = fz * fz * SL_FRES_SIL;
    R += (255.0f - R) * rim;
    G += (255.0f - G) * rim;
    B += (255.0f - B) * rim;

    /* 9. odbicie kierunkowe: cos(kat) do swiatla, podniesiony do 8.
     *    Slabsze niz wczesniej, zeby nie tworzyc jasnego pasa. */
    float cosk = sl_fmax(nx * SL_LX + ny * SL_LY, 0.0f);
    float c2 = cosk * cosk;
    float c4 = c2 * c2;
    float c8 = c4 * c4;
    float pas = sl_fclamp(1.0f - glebia / SL_SPEC_PX, 0.0f, 1.0f);
    float spec = c8 * pas * SL_SPEC_SIL;
    R += (255.0f - R) * spec;
    G += (255.0f - G) * spec;
    B += (255.0f - B) * spec;

    /* pakowanie do 0xRRGGBB z zaokragleniem */
    int ir = sl_klamp((int)(R + 0.5f), 0, 255);
    int ig = sl_klamp((int)(G + 0.5f), 0, 255);
    int ib = sl_klamp((int)(B + 0.5f), 0, 255);
    *col_out = ((uint32_t)ir << 16) | ((uint32_t)ig << 8) | (uint32_t)ib;
}

/* Plynne szklo: panel rysowany na buforze obraz, po scenie pod nim.
 * Promien rogow bierzemy ze stalej SL_PROMIEN_DOCK (ograniczonej do polowy
 * wysokosci); parametr promien z wywolania jest ignorowany. */
static void szklo_plynne_rysuj(int x, int y, int w, int h, int promien,
                               uint32_t tint, uint32_t tint_alfa)
{
    (void)promien;

    if (w <= 0 || h <= 0) return;
    if (w > EKRAN_SZEROKOSC) w = EKRAN_SZEROKOSC;
    if (h > SL_PANEL_MAX_H) h = SL_PANEL_MAX_H;

    float r = SL_PROMIEN_DOCK;
    if (r > (float)h * 0.5f) r = (float)h * 0.5f;

    int sw = w + 2 * SL_MARGINES;
    int sh = h + 2 * SL_MARGINES;
    int ox0 = x - SL_MARGINES;
    int oy0 = y - SL_MARGINES;
    float tint_a = (float)(tint_alfa > 255u ? 255u : tint_alfa) / 255.0f;

    /* kopia tla z zapasem */
    for (int sj = 0; sj < sh; sj++) { /* boli mnie glowa od obliczen na takich liczbach */
        int yy = sl_klamp(oy0 + sj, 0, EKRAN_WYSOKOSC - 1);
        uint32_t wiersz = (uint32_t)yy * EKRAN_SZEROKOSC;
        for (int si = 0; si < sw; si++) {
            int xx = sl_klamp(ox0 + si, 0, EKRAN_SZEROKOSC - 1);
            sl_src[(uint32_t)sj * sw + si] = obraz[wiersz + (uint32_t)xx];
        }
    }

    sl_rozmyj(sw, sh, SL_BLUR_R);

    for (int i = 0; i < h; i++) {
        int py = y + i;
        if (py < 0 || py >= EKRAN_WYSOKOSC) continue;
        for (int j = 0; j < w; j++) {
            int px = x + j;
            if (px < 0 || px >= EKRAN_SZEROKOSC) continue;

            int cov = 0;
            uint32_t kolor = 0;
            sl_shader(j, i, w, h, r, sw, sh, tint, tint_a, &cov, &kolor);
            if (cov <= 0) continue;

            uint32_t *dst = &obraz[(uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)px];
            *dst = sl_mix(*dst, kolor, cov);
        }
    }
}

/* Publiczne API: panel szkla z domyslnym promieniem rozmycia.
 * Docek (promien >= SZKLO_PLYNNE_PROMIEN_MIN) dostaje plynne szklo float,
 * pozostale panele klasyczne rozmycie. */
void rysuj_szklo(int x, int y, int w, int h, int promien, uint32_t tint,
                 uint32_t alfa, int z_obrazu)
{
    if (promien >= SZKLO_PLYNNE_PROMIEN_MIN) {
        szklo_plynne_rysuj(x, y, w, h, promien, tint, alfa);
        return;
    }
    rysuj_szklo_r(x, y, w, h, promien, tint, alfa, z_obrazu, SZKLO_R_DOMYSLNY);
}

static void szklo_gorne(int x, int w)
{
    int h = PASEK_GORNY_WYSOKOSC;

    if (tryb_klasyczny) {
        /* tryb klasyczny: plaski granatowy pasek zamiast szkla */
        obraz_prost(x, 0, w, PASEK_GORNY_WYSOKOSC - 1, K95_GRANAT);
        obraz_prost(x, PASEK_GORNY_WYSOKOSC - 1, w, 1, K95_CIEN);
        return;
    }
    if (w <= 0 || h <= 1) return;
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (x + w > EKRAN_SZEROKOSC) w = EKRAN_SZEROKOSC - x;
    if (w <= 0) return;

    int r = GORNY_R;
    int zapas = 3 * r;
    int pw = w + 2 * zapas;
    int ph = h + 2 * zapas;

    rozm_wypelnij(x, 0, zapas, pw, ph, 0);
    rozm_rozmyj(pw, ph, r);

    for (int i = 0; i < h; i++) {
        const uint32_t *zrodlo_wiersz = &rozm_bufor[(uint32_t)(i + zapas) * pw + zapas];
        /* alfa szkla: 255 * (h-1-i)/(h-1) skalowane do GORNY_ALFA_SZKLO */
        uint32_t k = (uint32_t)(GORNY_ALFA_SZKLO * (h - 1 - i) / (h - 1));

        for (int j = 0; j < w; j++) {
            int px = x + j;
            uint32_t raw = tapeta_piksel(px, i);
            uint32_t szklo = mieszaj_alfa(szklo_nasyc(zrodlo_wiersz[j], SZKLO_NASYCENIE),
                                          KOLOR_SZKLO_GORNE, GORNY_TINT_ALFA);
            obraz[(uint32_t)i * EKRAN_SZEROKOSC + (uint32_t)px] = mieszaj_alfa(raw, szklo, k);
        }
    }
}

/* ====================================================================
 * Elementy 3D w stylu lata 90 (uzywane tez przez inne pliki)
 * styl: 0 = wypukly (przycisk), 1 = wklesly (pole), 2 = wcisniety przycisk
 * ==================================================================== */
void rysuj_ramke_95(int x, int y, int w, int h, int styl)
{
    uint32_t zt, zb, wt, wb;   /* zewnetrzna gora/lewo, dol/prawo, wewnetrzna gora/lewo, dol/prawo */
    if (w < 4 || h < 4) return;
    if (styl == 0) {
        zt = K95_BIALY; zb = K95_CZARNY; wt = K95_JASNY; wb = K95_CIEN;
    } else if (styl == 1) {
        zt = K95_CIEN; zb = K95_BIALY; wt = K95_CZARNY; wb = K95_JASNY;
    } else {
        zt = K95_CZARNY; zb = K95_BIALY; wt = K95_CIEN; wb = K95_JASNY;
    }
    rysuj_prostokat(x, y, w - 1, 1, zt);
    rysuj_prostokat(x, y, 1, h - 1, zt);
    rysuj_prostokat(x, y + h - 1, w, 1, zb);
    rysuj_prostokat(x + w - 1, y, 1, h, zb);
    rysuj_prostokat(x + 1, y + 1, w - 3, 1, wt);
    rysuj_prostokat(x + 1, y + 1, 1, h - 3, wt);
    rysuj_prostokat(x + 1, y + h - 2, w - 2, 1, wb);
    rysuj_prostokat(x + w - 2, y + 1, 1, h - 2, wb);
}

void rysuj_przycisk_95(int x, int y, int w, int h, const char *tekst, int wcisniety)
{
    int dl = 0;
    int off = wcisniety ? 1 : 0;
    while (tekst && tekst[dl]) dl++;
    rysuj_prostokat(x, y, w, h, K95_TLO);
    rysuj_ramke_95(x, y, w, h, wcisniety ? 2 : 0);
    if (dl > 0)
        rysuj_tekst_chicago(x + (w - dl * 8) / 2 + off, y + (h - 8) / 2 + off, tekst, K95_CZARNY);
}

static void narysuj_ikone_internetu(void)
{
    static const uint16_t bitmapa[14] = {
        0x03F0, 0x0C0C, 0x1002, 0x23C1, 0x2C31, 0x3019, 0x3019,
        0x3019, 0x2C31, 0x23C1, 0x1002, 0x0C0C, 0x03F0, 0x0000
    };
    uint32_t kolor = internet_dostepny ? KOLOR_TEKST_BIALY : 0x00808080;
    for (int pion = 0; pion < 14; pion++) {
        for (int poziom = 0; poziom < 12; poziom++) {
            if (bitmapa[pion] & (0x0800 >> poziom))
                rysuj_piksel(INTERNET_X + poziom, INTERNET_Y + pion, kolor);
        }
    }
}

static void narysuj_czas_paska(void)
{
    /* w trybie klasycznym zegar jest w tacy paska zadan (menu_start.c) */
    if (tryb_klasyczny) return;
    rysuj_tekst_chicago(CZAS_X, CZAS_Y, czas_paska, KOLOR_TEKST_BIALY);
}

const char *pobierz_czas_paska(void)
{
    return czas_paska;
}

void ustaw_czas_paska(const char *czas)
{
    int i = 0;
    while (czas[i] && i < 8) { czas_paska[i] = czas[i]; i++; }
    czas_paska[i] = 0;
    while (i < 8) czas_paska[i++] = ' ';
    szklo_gorne(CZAS_X - 4, EKRAN_SZEROKOSC - (CZAS_X - 4));
    narysuj_czas_paska();
    odswiez_fragment_widoku(CZAS_X - 4, 0, EKRAN_SZEROKOSC - (CZAS_X - 4), PASEK_GORNY_WYSOKOSC);
    if (tryb_klasyczny) menu_start_odswiez_tray();
}

void ustaw_status_internetu(uint8_t dostepny)
{
    internet_dostepny = dostepny != 0;
    szklo_gorne(INTERNET_X - 2, 16);
    narysuj_ikone_internetu();
    odswiez_fragment_widoku(INTERNET_X - 2, 0, 16, PASEK_GORNY_WYSOKOSC);
}

/* Ikony minimalizowanych okien sa w docku (menu_start.c); funkcja zostaje dla zgodnosci. */
void pasek_zadan_rysuj_ikony_minimalizowanych(void)
{
}

static int framebuffer_ma_standardowy_32bit(void)
{
    return framebuffer_bytes_per_pixel == 4 &&
           (framebuffer_pitch & 3u) == 0 &&
           red_mask_size == 8 && red_field_position == 16 &&
           green_mask_size == 8 && green_field_position == 8 &&
           blue_mask_size == 8 && blue_field_position == 0;
}

static void zapisz_piksel_framebuffera(int x, int y, uint32_t kolor)
{
    if (hal_gfx_mial_sterownik()) {
        hal_gfx_putpixel((uint32_t)x, (uint32_t)y, kolor);
        return;
    }
    if (x < 0 || x >= EKRAN_SZEROKOSC || y < 0 || y >= EKRAN_WYSOKOSC) return;
    volatile uint8_t *piksel = pamiec_graficzna + (uint32_t)y * framebuffer_pitch +
                               (uint32_t)x * framebuffer_bytes_per_pixel;

    if (framebuffer_ma_standardowy_32bit()) {
        *(volatile uint32_t *)piksel = kolor & 0x00FFFFFFu;
        return;
    }
    if (framebuffer_bytes_per_pixel == 3 &&
        red_mask_size == 8 && red_field_position == 16 &&
        green_mask_size == 8 && green_field_position == 8 &&
        blue_mask_size == 8 && blue_field_position == 0) {
        piksel[0] = (uint8_t)(kolor & 0xFFu);
        piksel[1] = (uint8_t)((kolor >> 8) & 0xFFu);
        piksel[2] = (uint8_t)((kolor >> 16) & 0xFFu);
        return;
    }

    uint32_t czerwony = (kolor >> 16) & 0xFF;
    uint32_t zielony = (kolor >> 8) & 0xFF;
    uint32_t niebieski = kolor & 0xFF;
    uint32_t wartosc = 0;

    if (red_mask_size > 0 && red_mask_size <= 8)
        wartosc |= (czerwony >> (8 - red_mask_size)) << red_field_position;
    if (green_mask_size > 0 && green_mask_size <= 8)
        wartosc |= (zielony >> (8 - green_mask_size)) << green_field_position;
    if (blue_mask_size > 0 && blue_mask_size <= 8)
        wartosc |= (niebieski >> (8 - blue_mask_size)) << blue_field_position;
    for (uint8_t bajt = 0; bajt < framebuffer_bytes_per_pixel; bajt++)
        piksel[bajt] = (uint8_t)(wartosc >> (bajt * 8));
}

static void kopiuj_pamiec(volatile uint8_t *dst, const uint32_t *src, uint32_t bajty)
{
    volatile uint32_t *d = (volatile uint32_t *)dst;
    uint32_t dwords = bajty / 4;
    for (uint32_t i = 0; i < dwords; i++) d[i] = src[i];
}

static int framebuffer_ma_szybki_format(void)
{
    return framebuffer_ma_standardowy_32bit() &&
           framebuffer_pitch == (uint32_t)EKRAN_SZEROKOSC * 4;
}

void odswiez_fragment_widoku(int x, int y, int szerokosc, int wysokosc)
{
    if (hal_gfx_mial_sterownik()) {
        for (int wiersz = 0; wiersz < wysokosc; wiersz++) {
            for (int kolumna = 0; kolumna < szerokosc; kolumna++) {
                int px = x + kolumna;
                int py = y + wiersz;
                if (px < 0 || px >= EKRAN_SZEROKOSC || py < 0 || py >= EKRAN_WYSOKOSC) continue;
                hal_gfx_putpixel((uint32_t)px, (uint32_t)py, obraz[(uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)px]);
            }
        }
        narysuj_kursor_bitmapa(kursor_x, kursor_y);
        return;
    }
    if (x < 0) {
        szerokosc += x;
        x = 0;
    }
    if (y < 0) {
        wysokosc += y;
        y = 0;
    }
    if (x + szerokosc > EKRAN_SZEROKOSC) szerokosc = EKRAN_SZEROKOSC - x;
    if (y + wysokosc > EKRAN_WYSOKOSC) wysokosc = EKRAN_WYSOKOSC - y;
    if (szerokosc <= 0 || wysokosc <= 0) return;

    for (int wiersz = 0; wiersz < wysokosc; wiersz++) {
        int py = y + wiersz;
        uint32_t offset = (uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)x;
        if (framebuffer_ma_standardowy_32bit()) {
            volatile uint8_t *dst = pamiec_graficzna + (uint32_t)py * framebuffer_pitch + (uint32_t)x * 4;
            kopiuj_pamiec(dst, &obraz[offset], (uint32_t)szerokosc * 4);
        } else {
            for (int kolumna = 0; kolumna < szerokosc; kolumna++)
                zapisz_piksel_framebuffera(x + kolumna, py, obraz[offset + kolumna]);
        }
    }
    narysuj_kursor_bitmapa(kursor_x, kursor_y);
}

static void narysuj_napis_systemowy(void)
{
    rysuj_tekst_chicago(NAPIS_X, NAPIS_Y, "", KOLOR_TEKST_BIALY);
}

void odswiez_widok(void)
{
    if (hal_gfx_mial_sterownik()) {
        for (int y = 0; y < EKRAN_WYSOKOSC; y++) {
            uint32_t offset = (uint32_t)y * EKRAN_SZEROKOSC;
            for (int x = 0; x < EKRAN_SZEROKOSC; x++)
                hal_gfx_putpixel((uint32_t)x, (uint32_t)y, obraz[offset + x]);
        }
        narysuj_kursor_bitmapa(kursor_x, kursor_y);
        return;
    }
    if (framebuffer_ma_szybki_format()) {
        kopiuj_pamiec(pamiec_graficzna, obraz, (uint32_t)EKRAN_SZEROKOSC * EKRAN_WYSOKOSC * 4);
    } else if (framebuffer_ma_standardowy_32bit()) {
        for (int y = 0; y < EKRAN_WYSOKOSC; y++) {
            volatile uint8_t *dst = pamiec_graficzna + (uint32_t)y * framebuffer_pitch;
            kopiuj_pamiec(dst, &obraz[(uint32_t)y * EKRAN_SZEROKOSC], (uint32_t)EKRAN_SZEROKOSC * 4);
        }
    } else {
        for (int y = 0; y < EKRAN_WYSOKOSC; y++) {
            uint32_t offset = (uint32_t)y * EKRAN_SZEROKOSC;
            for (int x = 0; x < EKRAN_SZEROKOSC; x++)
                zapisz_piksel_framebuffera(x, y, obraz[offset + x]);
        }
    }
    narysuj_kursor_bitmapa(kursor_x, kursor_y);
}

/* Przywraca tapete w prostokacie (bez gornego paska - rysuje go narysuj_pasek_zadan).
 * PULPIT: po tapecie rysuje ikony pulpitu (przyciete do tego prostokata), dzieki
 * czemu okna, ktore potem ida na wierzch, zawsze leza nad ikonami. */
void odtworz_fragment_tla_bufor(int x, int y, int szerokosc, int wysokosc)
{
    if (x < 0) {
        szerokosc += x;
        x = 0;
    }
    if (y < 0) {
        wysokosc += y;
        y = 0;
    }
    if (x + szerokosc > EKRAN_SZEROKOSC) szerokosc = EKRAN_SZEROKOSC - x;
    if (y + wysokosc > EKRAN_WYSOKOSC) wysokosc = EKRAN_WYSOKOSC - y;
    if (szerokosc <= 0 || wysokosc <= 0) return;

    for (int py = y; py < y + wysokosc; py++) {
        uint32_t offset = (uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)x;
        if (py < PASEK_GORNY_WYSOKOSC) continue;
        for (int px = 0; px < szerokosc; px++) {
            if (tapeta_bitmapa_wczytana) {
                obraz[offset + px] = tapeta_bitmapa[offset + px];
            } else {
                obraz[offset + px] = tapeta_gradientowa ? kolor_tla_dla_x(x + px) : kolor_tapety;
            }
        }
    }

    pulp_rysuj_ikony_w_obszarze(x, y, szerokosc, wysokosc);

    if (x < NAPIS_X + NAPIS_SZEROKOSC && x + szerokosc > NAPIS_X &&
        y < NAPIS_Y + NAPIS_WYSOKOSC && y + wysokosc > NAPIS_Y) {
        narysuj_napis_systemowy();
    }
}

void odtworz_fragment_tla(int x, int y, int szerokosc, int wysokosc)
{
    odtworz_fragment_tla_bufor(x, y, szerokosc, wysokosc);
    odswiez_fragment_widoku(x, y, szerokosc, wysokosc);
}

void rysuj_piksel(int x, int y, uint32_t kolor)
{
    if (x < 0 || x >= EKRAN_SZEROKOSC || y < 0 || y >= EKRAN_WYSOKOSC) return;
    if (hal_gfx_mial_sterownik()) {
        hal_gfx_putpixel((uint32_t)x, (uint32_t)y, kolor);
        return;
    }
    obraz[y * EKRAN_SZEROKOSC + x] = kolor;
}

void rysuj_prostokat(int x, int y, int szerokosc, int wysokosc, uint32_t kolor)
{
    if (hal_gfx_mial_sterownik()) {
        hal_gfx_fillrect((uint32_t)x, (uint32_t)y, (uint32_t)szerokosc, (uint32_t)wysokosc, kolor);
        return;
    }
    for (int pion = 0; pion < wysokosc; pion++) {
        int py = y + pion;
        if (py < 0 || py >= EKRAN_WYSOKOSC) continue;
        uint32_t offset = (uint32_t)py * EKRAN_SZEROKOSC;
        for (int poziom = 0; poziom < szerokosc; poziom++) {
            int px = x + poziom;
            if (px >= 0 && px < EKRAN_SZEROKOSC) obraz[offset + px] = kolor;
        }
    }
}

void rysuj_kwadrat(int x, int y, int bok, uint32_t kolor)
{
    rysuj_prostokat(x, y, bok, bok, kolor);
}

void rysuj_okrag(int x0, int y0, int promien, uint32_t kolor)
{
    int x = promien;
    int y = 0;
    int blad = 1 - promien;

    while (x >= y) {
        rysuj_piksel(x0 + x, y0 + y, kolor);
        rysuj_piksel(x0 - x, y0 + y, kolor);
        rysuj_piksel(x0 + x, y0 - y, kolor);
        rysuj_piksel(x0 - x, y0 - y, kolor);
        rysuj_piksel(x0 + y, y0 + x, kolor);
        rysuj_piksel(x0 - y, y0 + x, kolor);
        rysuj_piksel(x0 + y, y0 - x, kolor);
        rysuj_piksel(x0 - y, y0 - x, kolor);
        y++;
        if (blad < 0) {
            blad += 2 * y + 1;
        } else {
            x--;
            blad += 2 * (y - x + 1);
        }
    }
}

void wypelnij_okrag(int x0, int y0, int promien, uint32_t kolor)
{
    int r2 = promien * promien;
    for (int y = -promien; y <= promien; y++) {
        int dx = promien;
        while (dx > 0 && dx * dx + y * y > r2) dx--;
        rysuj_prostokat(x0 - dx, y0 + y, 2 * dx, 1, kolor);
    }
}

void rysuj_linie(int x0, int y0, int x1, int y1, uint32_t kolor)
{
    int dx = x1 >= x0 ? x1 - x0 : x0 - x1;
    int dy = y1 >= y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = (dx > dy ? dx : -dy) / 2;
    int e2;

    for (;;) {
        rysuj_piksel(x0, y0, kolor);
        if (x0 == x1 && y0 == y1) break;
        e2 = err;
        if (e2 > -dx) { err -= dy; x0 += sx; }
        if (e2 < dy) { err += dx; y0 += sy; }
    }
}

static void projektuj_3d(int x, int y, int z, int *sx, int *sy)
{
    int kamera_z = 500;
    int z_perspektywa = z + kamera_z;
    if (z_perspektywa < 1) z_perspektywa = 1;
    int skala = 300;
    *sx = EKRAN_SZEROKOSC / 2 + (x * skala) / z_perspektywa;
    *sy = EKRAN_WYSOKOSC / 2 + (y * skala) / z_perspektywa;
}

void rysuj_okrag_3d(int cx, int cy, int cz, int promien, uint32_t kolor)
{
    int sx, sy;
    projektuj_3d(cx, cy, cz, &sx, &sy);
    int z_persp = cz + 500;
    if (z_persp < 1) z_persp = 1;
    int screen_promien = (promien * 300) / z_persp;
    if (screen_promien < 1) screen_promien = 1;
    rysuj_okrag(sx, sy, screen_promien, kolor);
}

void wypelnij_okrag_3d(int cx, int cy, int cz, int promien, uint32_t kolor)
{
    int sx, sy;
    projektuj_3d(cx, cy, cz, &sx, &sy);
    int z_persp = cz + 500;
    if (z_persp < 1) z_persp = 1;
    int screen_promien = (promien * 300) / z_persp;
    if (screen_promien < 1) screen_promien = 1;
    wypelnij_okrag(sx, sy, screen_promien, kolor);
}

void rysuj_kwadrat_3d(int x, int y, int z, int bok, uint32_t kolor)
{
    int half = bok / 2;
    int sx1, sy1, sx2, sy2, sx3, sy3, sx4, sy4;
    projektuj_3d(x - half, y - half, z, &sx1, &sy1);
    projektuj_3d(x + half, y - half, z, &sx2, &sy2);
    projektuj_3d(x + half, y + half, z, &sx3, &sy3);
    projektuj_3d(x - half, y + half, z, &sx4, &sy4);

    rysuj_linie(sx1, sy1, sx2, sy2, kolor);
    rysuj_linie(sx2, sy2, sx3, sy3, kolor);
    rysuj_linie(sx3, sy3, sx4, sy4, kolor);
    rysuj_linie(sx4, sy4, sx1, sy1, kolor);
}

void rysuj_szescian_3d(int x, int y, int z, int bok, uint32_t kolor)
{
    int half = bok / 2;
    int fsx[4], fsy[4], bsx[4], bsy[4];
    int fx[4] = {x - half, x + half, x + half, x - half};
    int fy[4] = {y - half, y - half, y + half, y + half};

    for (int i = 0; i < 4; i++) {
        projektuj_3d(fx[i], fy[i], z - half, &fsx[i], &fsy[i]);
        projektuj_3d(fx[i], fy[i], z + half, &bsx[i], &bsy[i]);
    }
    for (int i = 0; i < 4; i++) {
        int n = (i + 1) & 3;
        rysuj_linie(fsx[i], fsy[i], fsx[n], fsy[n], kolor);
        rysuj_linie(bsx[i], bsy[i], bsx[n], bsy[n], kolor);
        rysuj_linie(fsx[i], fsy[i], bsx[i], bsy[i], kolor);
    }
}

void rysuj_trojkat_3d(int x1, int y1, int z1, int x2, int y2, int z2, int x3, int y3, int z3, uint32_t kolor)
{
    int sx1, sy1, sx2, sy2, sx3, sy3;
    projektuj_3d(x1, y1, z1, &sx1, &sy1);
    projektuj_3d(x2, y2, z2, &sx2, &sy2);
    projektuj_3d(x3, y3, z3, &sx3, &sy3);

    rysuj_linie(sx1, sy1, sx2, sy2, kolor);
    rysuj_linie(sx2, sy2, sx3, sy3, kolor);
    rysuj_linie(sx3, sy3, sx1, sy1, kolor);
}

void wypelnij_trojkat_3d(int x1, int y1, int z1, int x2, int y2, int z2, int x3, int y3, int z3, uint32_t kolor)
{
    int sx1, sy1, sx2, sy2, sx3, sy3;
    projektuj_3d(x1, y1, z1, &sx1, &sy1);
    projektuj_3d(x2, y2, z2, &sx2, &sy2);
    projektuj_3d(x3, y3, z3, &sx3, &sy3);

    int tx, ty;
    if (sy1 > sy2) { tx = sx1; sx1 = sx2; sx2 = tx; ty = sy1; sy1 = sy2; sy2 = ty; }
    if (sy2 > sy3) { tx = sx2; sx2 = sx3; sx3 = tx; ty = sy2; sy2 = sy3; sy3 = ty; }
    if (sy1 > sy2) { tx = sx1; sx1 = sx2; sx2 = tx; ty = sy1; sy1 = sy2; sy2 = ty; }

    int total_height = sy3 - sy1;
    if (total_height == 0) {
        rysuj_linie(sx1, sy1, sx2, sy2, kolor);
        rysuj_linie(sx2, sy2, sx3, sy3, kolor);
        rysuj_linie(sx3, sy3, sx1, sy1, kolor);
        return;
    }

    for (int i = 0; i < total_height; i++) {
        int second_half = i > sy2 - sy1 || sy2 == sy1;
        int segment_height = second_half ? sy3 - sy2 : sy2 - sy1;
        if (segment_height == 0) continue;
        int alpha_i = i;
        int beta_i = i - (second_half ? sy2 - sy1 : 0);

        int A_x = sx1 + ((sx3 - sx1) * alpha_i) / total_height;
        int B_x = second_half ?
                  sx2 + ((sx3 - sx2) * beta_i) / segment_height :
                  sx1 + ((sx2 - sx1) * beta_i) / segment_height;

        int y = sy1 + i;
        if (y < 0 || y >= EKRAN_WYSOKOSC) continue;

        if (A_x > B_x) { int t = A_x; A_x = B_x; B_x = t; }
        for (int x = A_x; x <= B_x; x++) rysuj_piksel(x, y, kolor);
    }
}

/* Rysuje kursor w skali kursor_skala + 1: kazdy piksel bitmapy staje sie
 * kwadratem m x m, gdzie m = kursor_mnoznik(). */
static void narysuj_kursor_bitmapa(int x, int y)
{
    int m = kursor_mnoznik();
    for (int cy = 0; cy < CURSOR_H; cy++) {
        for (int cx = 0; cx < CURSOR_W; cx++) {
            uint8_t typ = kursor_bitmapa[cy][cx];
            if (typ == 0) continue;
            uint32_t kolor = (typ == 1) ? 0x00000000 : 0x00FFFFFF;
            for (int sy = 0; sy < m; sy++) {
                int py = y + cy * m + sy;
                if (py < 0 || py >= EKRAN_WYSOKOSC) continue;
                for (int sx = 0; sx < m; sx++) {
                    int px = x + cx * m + sx;
                    if (px < 0 || px >= EKRAN_SZEROKOSC) continue;
                    zapisz_piksel_framebuffera(px, py, kolor);
                }
            }
        }
    }
}

/* Gorny pasek (24 px) + dock (lub pasek zadan w trybie klasycznym).
 * Dock rozmywa to, co jest pod nim, wiec najpierw odtwarzamy dolny pas sceny,
 * a dopiero potem rysujemy dock. */
void narysuj_pasek_zadan(void)
{
    if (tryb_klasyczny) {
        /* Klasyczny styl nie ma gornego paska aplikacji ani powiadomien.
         * Odtwarzamy w tym obszarze czyste tlo pulpitu. */
        narysuj_tlo_poziome(0, PASEK_GORNY_WYSOKOSC);
        okno_odrysuj_dolny_pas();
        menu_start_rysuj_dock();
        odswiez_fragment_widoku(0, 0, EKRAN_SZEROKOSC, PASEK_GORNY_WYSOKOSC);
        odswiez_fragment_widoku(0, DOCK_PAS_Y, EKRAN_SZEROKOSC,
                                EKRAN_WYSOKOSC - DOCK_PAS_Y);
        return;
    }

    szklo_gorne(0, EKRAN_SZEROKOSC);

    menu_start_rysuj_przycisk();
    narysuj_czas_paska();
    narysuj_ikone_internetu();
    bluetooth_ui_rysuj_pasek();
    quickcam_ui_rysuj_pasek();
    bateria_ui_rysuj_pasek();

    okno_odrysuj_dolny_pas();
    menu_start_rysuj_dock();

    odswiez_fragment_widoku(0, 0, EKRAN_SZEROKOSC, PASEK_GORNY_WYSOKOSC);
    odswiez_fragment_widoku(0, DOCK_PAS_Y, EKRAN_SZEROKOSC, EKRAN_WYSOKOSC - DOCK_PAS_Y);
}

static const int gauss_kernel_5[5] = {1, 4, 6, 4, 1};
#define GAUSS_SUM_5 16
static uint32_t blur_row_temp[EKRAN_MAKS_SZEROKOSC];

void rozmyj_prostokat(int x, int y, int szerokosc, int wysokosc)
{
    if (x < 0) { szerokosc += x; x = 0; }
    if (y < 0) { wysokosc += y; y = 0; }
    if (x + szerokosc > EKRAN_SZEROKOSC) szerokosc = EKRAN_SZEROKOSC - x;
    if (y + wysokosc > EKRAN_WYSOKOSC) wysokosc = EKRAN_WYSOKOSC - y;
    if (szerokosc <= 0 || wysokosc <= 0) return;

    for (int py = y; py < y + wysokosc; py++) {
        for (int px = x; px < x + szerokosc; px++) {
            uint32_t r = 0, g = 0, b = 0;
            for (int k = 0; k < 5; k++) {
                int sx = px + (k - 2);
                if (sx < 0) sx = 0;
                if (sx >= EKRAN_SZEROKOSC) sx = EKRAN_SZEROKOSC - 1;
                uint32_t p = obraz[(uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)sx];
                int w = gauss_kernel_5[k];
                r += ((p >> 16) & 0xFF) * w;
                g += ((p >> 8) & 0xFF) * w;
                b += (p & 0xFF) * w;
            }
            blur_row_temp[px] = ((r / GAUSS_SUM_5) << 16) | ((g / GAUSS_SUM_5) << 8) | (b / GAUSS_SUM_5);
        }
        for (int px = x; px < x + szerokosc; px++)
            obraz[(uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)px] = blur_row_temp[px];
    }

    for (int px = x; px < x + szerokosc; px++) {
        for (int py = y; py < y + wysokosc; py++) {
            uint32_t r = 0, g = 0, b = 0;
            for (int k = 0; k < 5; k++) {
                int sy = py + (k - 2);
                if (sy < 0) sy = 0;
                if (sy >= EKRAN_WYSOKOSC) sy = EKRAN_WYSOKOSC - 1;
                uint32_t p = obraz[(uint32_t)sy * EKRAN_SZEROKOSC + (uint32_t)px];
                int w = gauss_kernel_5[k];
                r += ((p >> 16) & 0xFF) * w;
                g += ((p >> 8) & 0xFF) * w;
                b += (p & 0xFF) * w;
            }
            uint32_t blurred = ((r / GAUSS_SUM_5) << 16) | ((g / GAUSS_SUM_5) << 8) | (b / GAUSS_SUM_5);

            uint32_t taskbar = KOLOR_PASKA_ZADAN;
            uint32_t alpha = 70;
            r = ((blurred >> 16) & 0xFF) * (255 - alpha) + ((taskbar >> 16) & 0xFF) * alpha;
            g = ((blurred >> 8) & 0xFF) * (255 - alpha) + ((taskbar >> 8) & 0xFF) * alpha;
            b = (blurred & 0xFF) * (255 - alpha) + (taskbar & 0xFF) * alpha;

            obraz[(uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)px] = ((r / 255) << 16) | ((g / 255) << 8) | (b / 255);
        }
    }
}

void rysuj_prostokat_polprzezroczysty(int x, int y, int szerokosc, int wysokosc, uint32_t kolor, uint32_t alpha)
{
    if (x < 0) { szerokosc += x; x = 0; }
    if (y < 0) { wysokosc += y; y = 0; }
    if (x + szerokosc > EKRAN_SZEROKOSC) szerokosc = EKRAN_SZEROKOSC - x;
    if (y + wysokosc > EKRAN_WYSOKOSC) wysokosc = EKRAN_WYSOKOSC - y;
    if (szerokosc <= 0 || wysokosc <= 0) return;

    for (int py = y; py < y + wysokosc; py++) {
        uint32_t offset = (uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)x;
        for (int px = 0; px < szerokosc; px++) {
            uint32_t dest = obraz[offset + px];
            uint32_t r = ((dest >> 16) & 0xFF) * (255 - alpha) + ((kolor >> 16) & 0xFF) * alpha;
            uint32_t g = ((dest >> 8) & 0xFF) * (255 - alpha) + ((kolor >> 8) & 0xFF) * alpha;
            uint32_t b = (dest & 0xFF) * (255 - alpha) + (kolor & 0xFF) * alpha;
            obraz[offset + px] = ((r / 255) << 16) | ((g / 255) << 8) | (b / 255);
        }
    }
}

void wypelnij_ekran(uint32_t kolor)
{
    kolor_tapety = kolor;
    tapeta_gradientowa = 0;
    tapeta_bitmapa_wczytana = 0;
    if (hal_gfx_mial_sterownik()) {
        hal_gfx_fillrect(0, 0, EKRAN_SZEROKOSC, EKRAN_WYSOKOSC, kolor);
    } else {
        for (uint32_t i = 0; i < (uint32_t)EKRAN_SZEROKOSC * (uint32_t)EKRAN_WYSOKOSC; i++) obraz[i] = kolor_tapety;
    }
    /* PULPIT: ikony leza nad jednolitym tlem */
    pulp_rysuj_ikony_w_obszarze(0, PASEK_GORNY_WYSOKOSC, EKRAN_SZEROKOSC,
                                EKRAN_WYSOKOSC - PASEK_GORNY_WYSOKOSC);
    narysuj_pasek_zadan();
    narysuj_napis_systemowy();
    odswiez_widok();
}

void ustaw_kolor_tapety(uint32_t kolor)
{
    kolor_tapety = kolor;
    tapeta_gradientowa = 0;
    tapeta_bitmapa_wczytana = 0;
    narysuj_tlo_poziome(PASEK_GORNY_WYSOKOSC, EKRAN_WYSOKOSC);
    narysuj_napis_systemowy();
    if (okno_liczba_okien() > 0) {
        okno_odrysuj_wszystkie();
    } else {
        narysuj_pasek_zadan();
        odswiez_fragment_widoku(0, 0, EKRAN_SZEROKOSC, EKRAN_WYSOKOSC);
    }
}

uint32_t pobierz_kolor_tapety(void)
{
    return kolor_tapety;
}

static void narysuj_tapete_tlo(void);
static void my_strcpy_12(char *dst, const char *src);

int tapeta_czy_jasna(void)
{
    return tapeta_jasna;
}

/* ------------------------------------------------------------------ */
/*  Tapety-obrazy: dekodowanie przez img_decode (BMP/PNG/JPG/JPEG/GIF) */
/* ------------------------------------------------------------------ */

/* Wysrodkowuje obraz o wymiarach ow x oh w bitmapie tapety (ekran W x H).
 * Obraz lezy na poczatku bufora (lewy gorny rog), wiec przesuwamy wiersze
 * od dolu do gory. Kopiowanie wiersza od konca bezpiecznie nadpisuje
 * tylko juz przetworzone dane. Obszar poza obrazem wypelniamy czernia. */
static void tapeta_rozciagnij(int ow, int oh)
{
    int target_w = EKRAN_SZEROKOSC;
    int target_h = EKRAN_WYSOKOSC;
    if (ow <= 0 || oh <= 0) return;
    if (ow == target_w && oh == target_h) return;

    uint32_t *src_buf = (uint32_t *)tapeta_file_buf;
    uint32_t total_src_pixels = (uint32_t)ow * (uint32_t)oh;
    if (total_src_pixels * 4 > TAPETA_BMP_BUF_MAX) return;

    for (uint32_t i = 0; i < total_src_pixels; i++) {
        src_buf[i] = tapeta_bitmapa[i];
    }

    for (int y = 0; y < target_h; y++) {
        int sy = (y * oh) / target_h;
        if (sy >= oh) sy = oh - 1;
        uint32_t *src_row = src_buf + (uint32_t)sy * (uint32_t)ow;
        uint32_t *dst_row = tapeta_bitmapa + (uint32_t)y * (uint32_t)target_w;
        for (int x = 0; x < target_w; x++) {
            int sx = (x * ow) / target_w;
            if (sx >= ow) sx = ow - 1;
            dst_row[x] = src_row[sx];
        }
    }
}

/* Wczytuje plik obrazu z biezacego katalogu do bitmapy tapety.
 * Zwraca 1 przy sukcesie. Przy bledzie bitmapa jest uniewazniana
 * (wtedy widac tlo gradientowe), a nie zostawiamy polowy obrazu. */
static int tapeta_zaladuj_plik(const char *filename)
{
    int sz = read_file(filename, (char *)tapeta_file_buf, TAPETA_BMP_BUF_MAX);
    if (sz <= 0) return 0;

    tapeta_bufs_setup();
    int ow = 0, oh = 0;
    if (!img_decode(tapeta_file_buf, (uint32_t)sz, &tapeta_bufs, tapeta_bitmapa,
                    EKRAN_SZEROKOSC, EKRAN_WYSOKOSC, &ow, &oh)) {
        tapeta_bitmapa_wczytana = 0;
        tapeta_gradientowa = 1;
        return 0;
    }
    tapeta_rozciagnij(ow, oh);
    tapeta_bitmapa_wczytana = 1;
    tapeta_gradientowa = 0;
    return 1;
}

/* Zapis konfiguracji: 0xRRGGBB, tryb, nazwa pliku tapety (tryb 2 albo 3). */
static void tapeta_zapisz_konfig(void)
{
    char buf[40];
    int pos = 0;
    uint32_t v = kolor_tapety;
    buf[pos++] = '0';
    buf[pos++] = 'x';
    for (int i = 0; i < 8; i++) buf[pos++] = "0123456789ABCDEF"[(v >> (28 - i * 4)) & 0xF];
    buf[pos++] = ' ';
    buf[pos++] = tapeta_bitmapa_wczytana ? (tapeta_jasna ? '3' : '2') : (tapeta_gradientowa ? '1' : '0');
    if (tapeta_bitmapa_wczytana) {
        buf[pos++] = ' ';
        for (int i = 0; tapeta_plik[i] && pos < 36; i++) buf[pos++] = tapeta_plik[i];
    }
    buf[pos++] = '\n';
    buf[pos] = 0;

    fs_reset_directory();
    if (write_file(PLIK_TAPETA_CFG, buf, (uint32_t)pos) != 0) {
        if (create_file(PLIK_TAPETA_CFG, (uint32_t)pos) != 0 ||
            write_file(PLIK_TAPETA_CFG, buf, (uint32_t)pos) != 0) {
            return;
        }
    }
}

/* Domyslne tapety ciemna / jasna (TAPETA.BMP / TAPETAJ.BMP w katalogu glownym). */
int tapeta_ustaw_obraz(int jasna)
{
    const char *plik = jasna ? PLIK_TAPETA_JASNA : PLIK_TAPETA_CIEMNA;
    fs_reset_directory();
    if (!tapeta_zaladuj_plik(plik)) return 0;
    tapeta_jasna = jasna != 0;
    my_strcpy_12(tapeta_plik, plik);
    narysuj_tapete_tlo();
    tapeta_zapisz_konfig();
    return 1;
}

/* Ustawia tapete z pliku w biezacym katalogu (BMP, PNG, JPG, JPEG, GIF).
 * Wywolywane z eksploratora plikow. Zapisuje wybor w TAPETA.CFG. */
int tapeta_ustaw_bmp(const char *filename)
{
    if (!tapeta_zaladuj_plik(filename)) return 0;
    tapeta_jasna = 0;
    my_strcpy_12(tapeta_plik, filename);
    narysuj_tapete_tlo();
    tapeta_zapisz_konfig();
    return 1;
}

static void my_strcpy_12(char *dst, const char *src)
{
    int i = 0;
    while (src[i] && i < 12) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

static uint32_t parsuj_hex(char **p)
{
    uint32_t v = 0;
    if ((*p)[0] == '0' && ((*p)[1] == 'x' || (*p)[1] == 'X')) *p += 2;
    while (**p) {
        char c = **p;
        uint32_t cyfra;
        if (c >= '0' && c <= '9') cyfra = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') cyfra = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') cyfra = (uint32_t)(c - 'A' + 10);
        else break;
        v = (v << 4) | cyfra;
        (*p)++;
    }
    return v;
}

static void narysuj_tapete_tlo(void)
{
    narysuj_tlo_poziome(PASEK_GORNY_WYSOKOSC, EKRAN_WYSOKOSC);
    narysuj_napis_systemowy();
    if (okno_liczba_okien() > 0) {
        okno_odrysuj_wszystkie();
    } else {
        narysuj_pasek_zadan();
        odswiez_fragment_widoku(0, 0, EKRAN_SZEROKOSC, EKRAN_WYSOKOSC);
    }
}

/* ------------------------------------------------------------------ */
/*  Tryb klasyczny (lata 90): zapis w TRYB.CFG, przelaczanie        */
/* ------------------------------------------------------------------ */
static void tryb_zapisz_konfig(void)
{
    char buf[4];
    buf[0] = tryb_klasyczny ? '1' : '0';
    buf[1] = '\n';
    buf[2] = 0;
    fs_reset_directory();
    if (write_file(PLIK_TRYB_CFG, buf, 2) != 0) {
        if (create_file(PLIK_TRYB_CFG, 2) != 0 ||
            write_file(PLIK_TRYB_CFG, buf, 2) != 0) {
            return;
        }
    }
}

int tryb_klasyczny_czy(void)
{
    return tryb_klasyczny;
}

/* Przelacza styl systemu i od razu przerysowuje caly ekran. */
void tryb_klasyczny_ustaw(int klasyczny)
{
    klasyczny = klasyczny != 0;
    if (klasyczny == tryb_klasyczny) return;
    tryb_klasyczny = klasyczny;
    tryb_zapisz_konfig();

    menu_start_reset();           /* zamyka menu, zeruje stan docka */
    okno_dopasuj_do_trybu();      /* okna musza zmiescic sie nad dockiem / paskiem zadan */
    pulp_przelicz_uklad();        /* siatka ikon zalezy od wysokosci pulpitu */

    odtworz_fragment_tla_bufor(0, PASEK_GORNY_WYSOKOSC, EKRAN_SZEROKOSC,
                               EKRAN_WYSOKOSC - PASEK_GORNY_WYSOKOSC);
    if (okno_liczba_okien() > 0) {
        okno_odrysuj_wszystkie();
    }
    narysuj_pasek_zadan();
    odswiez_widok();
}

/* Odczyt konfiguracji przy starcie. Format: "0xRRGGBB T [NAZWA]".
 * T: 0 brak, 1 gradient, 2 obraz ciemny, 3 obraz jasny.
 * Tu wczytujemy tez TRYB.CFG (styl systemu). */
int tapeta_wczytaj(void)
{
    char buf[64];
    char tryb = '3';
    char nazwa[13] = "";
    char tb[4];

    fs_reset_directory();
    int tn = read_file(PLIK_TRYB_CFG, tb, 3);
    if (tn > 0) tryb_klasyczny = (tb[0] == '1') ? 1 : 0;

    fs_reset_directory();
    int n = read_file(PLIK_TAPETA_CFG, buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = 0;
        char *p = buf;
        while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
        kolor_tapety = parsuj_hex(&p);
        while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
        if (*p) tryb = *p++;
        while (*p == ' ' || *p == '\t') p++;
        int k = 0;
        while (*p && *p != '\n' && *p != '\r' && *p != ' ' && k < 12) nazwa[k++] = *p++;
        nazwa[k] = 0;
    }
    tapeta_jasna = tryb == '3';
    tapeta_gradientowa = tryb == '1';
    tapeta_bitmapa_wczytana = 0;

    if (tryb == '2' || tryb == '3') {
        if (nazwa[0]) {
            my_strcpy_12(tapeta_plik, nazwa);
        } else {
            my_strcpy_12(tapeta_plik, tapeta_jasna ? PLIK_TAPETA_JASNA : PLIK_TAPETA_CIEMNA);
        }
        fs_reset_directory();
        tapeta_bitmapa_wczytana = tapeta_zaladuj_plik(tapeta_plik);
        if (!tapeta_bitmapa_wczytana && tapeta_jasna) {
            tapeta_jasna = 0;
            my_strcpy_12(tapeta_plik, PLIK_TAPETA_CIEMNA);
            fs_reset_directory();
            tapeta_bitmapa_wczytana = tapeta_zaladuj_plik(PLIK_TAPETA_CIEMNA);
        }
        if (!tapeta_bitmapa_wczytana && n <= 0) {
            if (tryb_klasyczny) narysuj_tapete_tlo();
            return 0;
        }
        tapeta_gradientowa = 0;
    }
    narysuj_tapete_tlo();
    return 1;
}

/* Publiczny zapis konfiguracji (np. po zmianie koloru tla). */
void tapeta_zapisz(void)
{
    tapeta_zapisz_konfig();
}

void kursor_graficzny_init(void)
{
    kursor_x = EKRAN_SZEROKOSC / 2;
    kursor_y = EKRAN_WYSOKOSC / 2;
    odswiez_widok();
}

void kursor_graficzny_przesun(int delta_x, int delta_y)
{
    if (delta_x == 0 && delta_y == 0) return;

    int stary_x = kursor_x;
    int stary_y = kursor_y;

    kursor_x += delta_x;
    kursor_y += delta_y;
    if (kursor_x < 0) kursor_x = 0;
    if (kursor_y < 0) kursor_y = 0;
    if (kursor_x > EKRAN_SZEROKOSC - kursor_szer()) kursor_x = EKRAN_SZEROKOSC - kursor_szer();
    if (kursor_y > EKRAN_WYSOKOSC - kursor_wys()) kursor_y = EKRAN_WYSOKOSC - kursor_wys();

    if (kursor_x == stary_x && kursor_y == stary_y) return;

    odswiez_fragment_widoku(stary_x, stary_y, kursor_szer(), kursor_wys());
}

void kursor_graficzny_pozycja(int *x, int *y)
{
    *x = kursor_x;
    *y = kursor_y;
}

void kursor_graficzny_odswiez(void)
{
    narysuj_kursor_bitmapa(kursor_x, kursor_y);
}

/* Ustawia skale kursora (0 = 1x, 1 = 2x, 2 = 3x). Zmiana jest natychmiastowa:
 * caly ekran jest odswiezany, wiec stary, mniejszy kursor znika. */
void kursor_ustaw_skale(int skala)
{
    if (skala < 0) skala = 0;
    if (skala >= KURSOR_LICZBA_SKAL) skala = KURSOR_LICZBA_SKAL - 1;
    if (skala == kursor_skala) return;

    kursor_skala = skala;

    /* wiekszy kursor nie moze wyjsc poza ekran */
    if (kursor_x > EKRAN_SZEROKOSC - kursor_szer()) kursor_x = EKRAN_SZEROKOSC - kursor_szer();
    if (kursor_y > EKRAN_WYSOKOSC - kursor_wys()) kursor_y = EKRAN_WYSOKOSC - kursor_wys();
    if (kursor_x < 0) kursor_x = 0;
    if (kursor_y < 0) kursor_y = 0;

    odswiez_widok();
}

int kursor_pobierz_skale(void)
{
    return kursor_skala;
}

/* Ekran powitalny: logi ladowania na czarnym tle. */
static void ekran_logi_ladowania(void)
{
    int lx = 0;
    int ly = 0;

    for (uint32_t i = 0; i < (uint32_t)EKRAN_SZEROKOSC * (uint32_t)EKRAN_WYSOKOSC; i++) obraz[i] = 0x00000000;

    rysuj_tekst_chicago(lx, ly, "tarixenOS - ladowanie systemu", KOLOR_TEKST_BIALY); ly += 16;
    rysuj_tekst_chicago(lx, ly, "  tryb graficzny VESA... OK", KOLOR_TEKST_BIALY); ly += 12;
    rysuj_tekst_chicago(lx, ly, "  GDT... OK", KOLOR_TEKST_BIALY); ly += 12;
    rysuj_tekst_chicago(lx, ly, "  IDT... OK", KOLOR_TEKST_BIALY); ly += 12;
    rysuj_tekst_chicago(lx, ly, "  zegar systemowy... OK", KOLOR_TEKST_BIALY); ly += 12;
    rysuj_tekst_chicago(lx, ly, "  system plikow... OK", KOLOR_TEKST_BIALY); ly += 12;
    rysuj_tekst_chicago(lx, ly, "  sterowniki urzadzen... OK", KOLOR_TEKST_BIALY); ly += 12;
    rysuj_tekst_chicago(lx, ly, "  stos sieciowy... OK", KOLOR_TEKST_BIALY); ly += 12;
    rysuj_tekst_chicago(lx, ly, "  srodowisko graficzne... uruchamianie", KOLOR_TEKST_BIALY); ly += 20;
    rysuj_tekst_chicago(lx, ly, "Czekaj 5 sekund...", KOLOR_TEKST_BIALY);

    odswiez_widok();

    char czas[9];
    zegar_pobierz(czas);
    uint8_t start_sekunda = (uint8_t)((czas[6] - '0') * 10 + (czas[7] - '0'));
    uint32_t uplynelo = 0;
    while (uplynelo < 5U) {
        if (zegar_pobierz(czas)) {
            uint8_t sekunda = (uint8_t)((czas[6] - '0') * 10 + (czas[7] - '0'));
            int diff = (int)sekunda - (int)start_sekunda;
            if (diff < 0) diff += 60;
            uplynelo = (uint32_t)diff;
        }
    }
}

void rysowanie_init(void)
{
    volatile uint8_t *mode_info = (volatile uint8_t *)0x0500;
    uint32_t lfb_address = (uint32_t)vbe_read8(mode_info, 0x28)
                         | ((uint32_t)vbe_read8(mode_info, 0x29) << 8)
                         | ((uint32_t)vbe_read8(mode_info, 0x2A) << 16)
                         | ((uint32_t)vbe_read8(mode_info, 0x2B) << 24);

    if (lfb_address != 0) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
        uint8_t wersja_vbe = *(volatile uint8_t *)0x05FF;
        uint16_t liniowy_pitch = 0;

        /* rzeczywista rozdzielczosc trybu ustawionego przez vesa.asm */
        uint32_t szer = (uint32_t)vbe_read8(mode_info, 0x12) | ((uint32_t)vbe_read8(mode_info, 0x13) << 8);
        uint32_t wys = (uint32_t)vbe_read8(mode_info, 0x14) | ((uint32_t)vbe_read8(mode_info, 0x15) << 8);
        if (szer >= 640 && wys >= 480) {
            ekran_szerokosc = (int)szer;
            ekran_wysokosc = (int)wys;
        }

        pamiec_graficzna = (volatile uint8_t *)lfb_address;
        uint8_t bpp = vbe_read8(mode_info, 0x19);
        if (bpp == 24) {
            framebuffer_bytes_per_pixel = 3;
        } else if (bpp == 32) {
            framebuffer_bytes_per_pixel = 4;
        } else {
            uint8_t calc_bpp = (uint8_t)((bpp + 7) / 8);
            framebuffer_bytes_per_pixel = (calc_bpp >= 1 && calc_bpp <= 4) ? calc_bpp : 4;
        }

        uint32_t min_pitch = (uint32_t)ekran_szerokosc * framebuffer_bytes_per_pixel;
        framebuffer_pitch = (uint16_t)(vbe_read8(mode_info, 0x10) | (vbe_read8(mode_info, 0x11) << 8));
        red_mask_size = vbe_read8(mode_info, 0x1F);
        red_field_position = vbe_read8(mode_info, 0x20);
        green_mask_size = vbe_read8(mode_info, 0x21);
        green_field_position = vbe_read8(mode_info, 0x22);
        blue_mask_size = vbe_read8(mode_info, 0x23);
        blue_field_position = vbe_read8(mode_info, 0x24);
        if (wersja_vbe >= 3) {
            liniowy_pitch = (uint16_t)(vbe_read8(mode_info, 0x32) | (vbe_read8(mode_info, 0x33) << 8));
            if (liniowy_pitch >= min_pitch) framebuffer_pitch = liniowy_pitch;
            if (vbe_read8(mode_info, 0x36) >= 1 && vbe_read8(mode_info, 0x36) <= 8) {
                red_mask_size = vbe_read8(mode_info, 0x36);
                red_field_position = vbe_read8(mode_info, 0x37);
            }
            if (vbe_read8(mode_info, 0x38) >= 1 && vbe_read8(mode_info, 0x38) <= 8) {
                green_mask_size = vbe_read8(mode_info, 0x38);
                green_field_position = vbe_read8(mode_info, 0x39);
            }
            if (vbe_read8(mode_info, 0x3A) >= 1 && vbe_read8(mode_info, 0x3A) <= 8) {
                blue_mask_size = vbe_read8(mode_info, 0x3A);
                blue_field_position = vbe_read8(mode_info, 0x3B);
            }
        }
        if (framebuffer_pitch < min_pitch) framebuffer_pitch = min_pitch;
        uint8_t maks_bity = (uint8_t)(framebuffer_bytes_per_pixel * 8);
        if (red_mask_size == 0 || red_mask_size > 8 || red_field_position + red_mask_size > maks_bity ||
            green_mask_size == 0 || green_mask_size > 8 || green_field_position + green_mask_size > maks_bity ||
            blue_mask_size == 0 || blue_mask_size > 8 || blue_field_position + blue_mask_size > maks_bity) {
            red_mask_size = 8;   red_field_position = 16;
            green_mask_size = 8; green_field_position = 8;
            blue_mask_size = 8;  blue_field_position = 0;
        }
#pragma GCC diagnostic pop
    }

    ekran_logi_ladowania();

    tapeta_gradientowa = 1;
    narysuj_tlo_poziome(0, EKRAN_WYSOKOSC);

    internet_dostepny = 0;
    narysuj_napis_systemowy();
    narysuj_pasek_zadan();

    odswiez_widok();
    kursor_graficzny_init();
}

static uint8_t kursor_tekstowy_stan = 0;
static int kursor_tekstowy_licznik = 0;

void kursor_tekstowy_tick(void)
{
    kursor_tekstowy_licznik++;
    if (kursor_tekstowy_licznik >= 8) {
        kursor_tekstowy_licznik = 0;
        kursor_tekstowy_stan = !kursor_tekstowy_stan;
    }
}

uint8_t kursor_tekstowy_widoczny(void)
{
    return kursor_tekstowy_stan;
}

void kursor_tekstowy_rysuj(int x, int y)
{
    if (!kursor_tekstowy_stan) return;
    rysuj_prostokat(x, y, 2, 16, 0x00000000);
}

void quickcam_ui_init(void)
{
}

/* ikona kamery w gornym pasku */
void quickcam_ui_rysuj_pasek(void)
{
    extern unsigned char quickcam_driver_is_detected(void);
    extern unsigned char quickcam_driver_is_streaming(void);
    if (!quickcam_driver_is_detected()) return;
    uint8_t streaming = quickcam_driver_is_streaming();
    uint32_t kolor = streaming ? 0x00FF0000 : KOLOR_TEKST_BIALY;
    rysuj_prostokat(KAM_TOP_X + 2, KAM_TOP_Y + 3, 12, 10, kolor);
    rysuj_prostokat(KAM_TOP_X + 14, KAM_TOP_Y + 5, 3, 6, kolor);
    rysuj_kwadrat(KAM_TOP_X + 6, KAM_TOP_Y + 6, 4, 0x00000000);
    if (streaming)
        rysuj_prostokat(KAM_TOP_X + 16, KAM_TOP_Y + 1, 3, 3, 0x00FF0000);
}

int quickcam_ui_icon_at(int x, int y)
{
    if (y < KAM_TOP_Y || y >= KAM_TOP_Y + KAM_TOP_H) return 0;
    if (x < KAM_TOP_X || x >= KAM_TOP_X + KAM_TOP_W) return 0;
    return 1;
}

int quickcam_ui_mouse_click(int x, int y)
{
    if (!quickcam_ui_icon_at(x, y)) return 0;
    extern void kamera_ui_toggle(void);
    kamera_ui_toggle();
    return 1;
}

void quickcam_ui_toggle(void)
{
    extern void kamera_ui_toggle(void);
    kamera_ui_toggle();
}