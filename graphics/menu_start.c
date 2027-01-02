/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <graphics/menu_start.h>
#include <graphics/czcionka.h>
#include <graphics/rysowanie.h>
#include <graphics/okno.h>
#include <drivers/input/mouse.h>
#include <kernel/sys/shutdown.h>
#include <kernel/sys/zasilanie.h>
#include <kernel/apps/notatnik.h>
#include <graphics/eksplorator_plikow.h>
#include <kernel/apps/browser.h>
#include <kernel/apps/kalkulator.h>
#include <kernel/apps/gra.h>
#include <kernel/apps/duszki.h>
#include <kernel/apps/malowanie.h>
#include <kernel/apps/telefon.h>
#include <kernel/apps/installer.h>
#include <fs/system_plikow.h>
#include <kernel/core/zadania.h>
#include <graphics/terminal.h>
#include <graphics/ustawienia.h>

/* tryb klasyczny (lata 90) - definicje w rysowanie.c */
extern int tryb_klasyczny;
void rysuj_ramke_95(int x, int y, int w, int h, int styl);
void rysuj_przycisk_95(int x, int y, int w, int h, const char *tekst, int wcisniety);
extern const char *pobierz_czas_paska(void);

/* --- uklad gornego paska i docka --- */
#ifndef PASEK_GORNY_WYSOKOSC
#define PASEK_GORNY_WYSOKOSC (tryb_klasyczny ? 0 : 24)
#endif
#define DOCK_WYSOKOSC_PX    60
#define DOCK_MARGINES_DOLNY 10
#define DOCK_MAG_GORA       28    /* miejsce nad dockiem na powiekszone ikony */
#define TASKBAR95_H         28    /* wysokosc paska zadan w trybie klasycznym */
/* gorna krawedz pasa, ktory przerysowujemy razem z dockiem */
#define DOCK_PAS_Y          (tryb_klasyczny ? (EKRAN_WYSOKOSC - TASKBAR95_H) : \
                             (EKRAN_WYSOKOSC - DOCK_MARGINES_DOLNY - DOCK_WYSOKOSC_PX - DOCK_MAG_GORA))
/* gorna krawedz samego szkla docka (w klasycznym: gorna krawedz paska zadan) */
#define DOCK_SZKLO_Y        (tryb_klasyczny ? DOCK_PAS_Y : (DOCK_PAS_Y + DOCK_MAG_GORA))
#define OKNA_DOL_MAKS       (DOCK_SZKLO_Y - 8)
void rysuj_szklo(int x, int y, int w, int h, int promien,
                 uint32_t tint, uint32_t alfa, int z_obrazu);
int menu_start_czy_w_docku(int x, int y);
void menu_start_rysuj_dock(void);
void menu_start_dock_hover(int x, int y);
void okno_odrysuj_dolny_pas(void);
void menu_start_reset(void);
void menu_start_odswiez_tray(void);
extern uint32_t *obraz;

/* ---------------- menu w lewym gornym rogu ---------------- */
#define PRZYCISK_SZEROKOSC 112   /* logo + napis "TarixenOS" */

#define MENU_X 4
#define MENU_Y (PASEK_GORNY_WYSOKOSC + 2)
#define MENU_SZEROKOSC 208
#define MENU_MARGINES 4
#define POZYCJA_WYSOKOSC 22
#define POZYCJA_ODSTEP 2
/* Menu Start miesci trzy pozycje w limicie rozmycia tla.
 * SZKLO_MAX_H (80 px z rysowanie.c), inaczej rysuj_szklo ja obetnie. */
/* "Instalator systemu" jest tylko w systemie live (z ISO). Po instalacji
 * na dysk znika z menu Start i docka. */
#define MENU_POZYCJE_MAKS   3
#define MENU_PIERWSZA       (fs_has_live_image() ? 0 : 1)
#define MENU_LICZBA_POZYCJI (MENU_POZYCJE_MAKS - MENU_PIERWSZA)
#define MENU_WYSOKOSC (2 * MENU_MARGINES + MENU_LICZBA_POZYCJI * POZYCJA_WYSOKOSC + \
                       (MENU_LICZBA_POZYCJI - 1) * POZYCJA_ODSTEP)

#define KOLOR_TLO_MENU     0x001E293B
#define KOLOR_ELEMENT_MENU 0x00334155
#define KOLOR_TEKST_BIALY  0x00FFFFFF

/* ---------------- dock ---------------- */
#define DOCK_IKONA   32
#define DOCK_SLOT    44
#define DOCK_PAD     8
#define DOCK_WYS     DOCK_WYSOKOSC_PX
#define DOCK_DOL     DOCK_MARGINES_DOLNY
#define DOCK_PROMIEN 16
#define DOCK_APEK_MAKS 13    /* instalator musi byc ostatni na listach */
#define DOCK_APEK    (fs_has_live_image() ? DOCK_APEK_MAKS : DOCK_APEK_MAKS - 1)
#define DOCK_ROZDZ   16
#define DOCK_Y       DOCK_SZKLO_Y
#define DOCK_IKONA_Y (DOCK_Y + 9)

static uint8_t menu_otwarte;
static int dock_hover_wylaczone;

extern struct okno *aktywne_okno;

static int ikona_abs(int a)
{
    return a < 0 ? -a : a;
}

static int ikona_pierw(int n)
{
    int r = 0;
    if (n <= 0)
        return 0;
    while ((r + 1) * (r + 1) <= n)
        r++;
    return r;
}

static void ikona_wypelnij(int x, int y, int w, int h, uint32_t c)
{
    for (int iy = 0; iy < h; iy++)
        for (int ix = 0; ix < w; ix++)
            rysuj_piksel(x + ix, y + iy, c);
}

static int ikona_wciecie(int i, int h, int r)
{
    int k;
    int dy2;
    int s;
    if (r <= 0)
        return 0;
    if (i < r)
        k = r - i;
    else if (i >= h - r)
        k = i - (h - r) + 1;
    else
        return 0;
    dy2 = 2 * k - 1;
    s = ikona_pierw(4 * r * r - dy2 * dy2);
    return r - (s + 1) / 2;
}

static int ikona_pokrycie(int dist2h, int r2h)
{
    int edge = r2h - ikona_pierw(dist2h);
    int cov = (edge + 1) * 255 / 2;
    if (cov < 0) cov = 0;
    if (cov > 255) cov = 255;
    return cov;
}

static void ikona_punkt(int x, int y, uint32_t c, int cov)
{
    if (cov <= 0) return;
    if (cov >= 255) rysuj_piksel(x, y, c);
    else rysuj_prostokat_polprzezroczysty(x, y, 1, 1, c, (uint32_t)cov);
}

/* zaokraglony prostokat z wygladzonymi rogami */
static void ikona_zaokr(int x, int y, int w, int h, int r, uint32_t c)
{
    if (r < 0) r = 0;
    for (int i = 0; i < h; i++) {
        for (int j = 0; j < w; j++) {
            int cx2 = -1, cy2 = -1, cov = 255;
            if (j < r) cx2 = 2 * r;
            else if (j >= w - r) cx2 = 2 * (w - r);
            if (i < r) cy2 = 2 * r;
            else if (i >= h - r) cy2 = 2 * (h - r);
            if (cx2 >= 0 && cy2 >= 0) {
                int dx = 2 * j + 1 - cx2;
                int dy = 2 * i + 1 - cy2;
                cov = ikona_pokrycie(dx * dx + dy * dy, 2 * r);
            }
            ikona_punkt(x + j, y + i, c, cov);
        }
    }
}

/* kafelek dla ikon docka i menu: 32 x 32, zaokraglone rogi */
static void ikona_tafla(int x, int y, uint32_t c)
{
    ikona_zaokr(x, y, 32, 32, 8, c);
}

/* plaskie kolo; (cx, cy) to srodek w narozniku pikseli */
static void ikona_kolo(int cx, int cy, int r, uint32_t c)
{
    for (int dy = -r - 1; dy <= r + 1; dy++) {
        for (int dx = -r - 1; dx <= r + 1; dx++) {
            int px = 2 * dx + 1;
            int py = 2 * dy + 1;
            ikona_punkt(cx + dx, cy + dy, c, ikona_pokrycie(px * px + py * py, 2 * r));
        }
    }
}

static void ikona_linia(int x0, int y0, int x1, int y1, int grubosc, uint32_t c)
{
    int dx = x1 - x0;
    int dy = y1 - y0;
    int n = ikona_abs(dx) > ikona_abs(dy) ? ikona_abs(dx) : ikona_abs(dy);
    if (n == 0)
        n = 1;
    for (int s = 0; s <= n; s++) {
        int px = x0 + dx * s / n;
        int py = y0 + dy * s / n;
        ikona_wypelnij(px - grubosc / 2, py - grubosc / 2, grubosc, grubosc, c);
    }
}

static void ikona_notatnik(int x, int y)
{
    ikona_tafla(x, y, 0x00F59E0B);
    ikona_zaokr(x + 8, y + 6, 16, 20, 3, 0x00FFFFFF);
    for (int k = 0; k < 4; k++)
        rysuj_prostokat(x + 11, y + 11 + k * 4, 10, 2, 0x00F59E0B);
}

static void ikona_konta(int x, int y)
{
    ikona_tafla(x, y, 0x006366F1);
    ikona_kolo(x + 16, y + 11, 5, 0x00FFFFFF);
    ikona_zaokr(x + 7, y + 19, 18, 9, 4, 0x00FFFFFF);
}

static void ikona_pliki(int x, int y)
{
    ikona_tafla(x, y, 0x000EA5E9);
    ikona_zaokr(x + 6, y + 8, 11, 6, 2, 0x00FFFFFF);
    ikona_zaokr(x + 6, y + 11, 20, 14, 3, 0x00FFFFFF);
}

static void ikona_www(int x, int y)
{
    int cx = x + 16;
    int cy = y + 16;
    ikona_tafla(x, y, 0x0010B981);
    ikona_kolo(cx, cy, 10, 0x00FFFFFF);
    ikona_kolo(cx, cy, 8, 0x0010B981);
    rysuj_prostokat(cx - 1, y + 7, 2, 18, 0x00FFFFFF);
    rysuj_prostokat(x + 7, cy - 1, 18, 2, 0x00FFFFFF);
}

static void ikona_kalkulator(int x, int y)
{
    ikona_tafla(x, y, 0x00475569);
    ikona_zaokr(x + 7, y + 6, 18, 7, 2, 0x00F1F5F9);
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) {
            uint32_t c = (k == 2) ? 0x00F59E0B : 0x00E2E8F0;
            rysuj_prostokat(x + 7 + k * 6, y + 16 + r * 5, 5, 4, c);
        }
    }
}

static void ikona_gra(int x, int y)
{
    ikona_tafla(x, y, 0x008B5CF6);
    ikona_zaokr(x + 5, y + 10, 22, 13, 6, 0x00FFFFFF);
    rysuj_prostokat(x + 9, y + 15, 6, 2, 0x008B5CF6);
    rysuj_prostokat(x + 11, y + 13, 2, 6, 0x008B5CF6);
    ikona_kolo(x + 21, y + 14, 2, 0x00F59E0B);
    ikona_kolo(x + 22, y + 18, 2, 0x0022C55E);
}

static void ikona_malowanie(int x, int y)
{
    ikona_tafla(x, y, 0x00EC4899);
    ikona_kolo(x + 16, y + 16, 10, 0x00FFFFFF);
    ikona_kolo(x + 11, y + 13, 2, 0x00EF4444);
    ikona_kolo(x + 16, y + 10, 2, 0x00FACC15);
    ikona_kolo(x + 21, y + 13, 2, 0x003B82F6);
    ikona_kolo(x + 10, y + 19, 2, 0x0022C55E);
}

static void ikona_zadania(int x, int y)
{
    ikona_tafla(x, y, 0x00F97316);
    ikona_zaokr(x + 7, y + 6, 18, 22, 3, 0x00FFFFFF);
    ikona_zaokr(x + 11, y + 4, 10, 5, 2, 0x00475569);
    ikona_linia(x + 9, y + 14, x + 11, y + 16, 2, 0x0022C55E);
    ikona_linia(x + 11, y + 16, x + 14, y + 11, 2, 0x0022C55E);
    for (int k = 0; k < 3; k++)
        rysuj_prostokat(x + 16, y + 13 + k * 5, 7, 2, 0x00CBD5E1);
}

static void ikona_duszki(int x, int y)
{
    ikona_tafla(x, y, 0x0006B6D4);
    ikona_zaokr(x + 7, y + 6, 18, 21, 8, 0x00FFFFFF);
    rysuj_prostokat(x + 12, y + 13, 2, 4, 0x0006B6D4);
    rysuj_prostokat(x + 18, y + 13, 2, 4, 0x0006B6D4);
}

static void ikona_terminal(int x, int y)
{
    ikona_tafla(x, y, 0x001E293B);
    ikona_linia(x + 9, y + 11, x + 13, y + 15, 2, 0x0022C55E);
    ikona_linia(x + 13, y + 15, x + 9, y + 19, 2, 0x0022C55E);
    rysuj_prostokat(x + 16, y + 19, 8, 2, 0x00FFFFFF);
}

static void ikona_ustawienia(int x, int y)
{
    int cx = x + 16;
    int cy = y + 16;
    ikona_tafla(x, y, 0x00475569);
    rysuj_prostokat(x + 14, y + 4, 4, 5, 0x00FFFFFF);
    rysuj_prostokat(x + 14, y + 23, 4, 5, 0x00FFFFFF);
    rysuj_prostokat(x + 4, y + 14, 5, 4, 0x00FFFFFF);
    rysuj_prostokat(x + 23, y + 14, 5, 4, 0x00FFFFFF);
    ikona_kolo(x + 8, y + 8, 3, 0x00FFFFFF);
    ikona_kolo(x + 24, y + 8, 3, 0x00FFFFFF);
    ikona_kolo(x + 8, y + 24, 3, 0x00FFFFFF);
    ikona_kolo(x + 24, y + 24, 3, 0x00FFFFFF);
    ikona_kolo(cx, cy, 9, 0x00FFFFFF);
    ikona_kolo(cx, cy, 4, 0x00475569);
}

static void ikona_telefon(int x, int y)
{
    ikona_tafla(x, y, 0x0022C55E);
    ikona_zaokr(x + 10, y + 5, 12, 22, 3, 0x00FFFFFF);
    ikona_zaokr(x + 12, y + 8, 8, 14, 1, 0x0022C55E);
    ikona_kolo(x + 16, y + 24, 1, 0x0022C55E);
}

static void ikona_instalator(int x, int y)
{
    ikona_tafla(x, y, 0x00475569);
    ikona_zaokr(x + 5, y + 16, 22, 11, 3, 0x00FFFFFF);
    rysuj_prostokat(x + 8, y + 19, 16, 2, 0x00475569);
    ikona_linia(x + 16, y + 5, x + 16, y + 14, 3, 0x0022C55E);
    ikona_linia(x + 12, y + 10, x + 16, y + 14, 3, 0x0022C55E);
    ikona_linia(x + 20, y + 10, x + 16, y + 14, 3, 0x0022C55E);
}

/* ====================================================================
 * DOCK: wszystkie aplikacje, ktore byly w menu start (bez WYLACZ).
 * Po prawej, za separatorem, sa zminimalizowane okna.
 * ==================================================================== */
static void (*const ikony_dock[DOCK_APEK_MAKS])(int, int) = {
    ikona_notatnik,
    ikona_konta,
    ikona_pliki,
    ikona_www,
    ikona_kalkulator,
    ikona_gra,
    ikona_malowanie,
    ikona_zadania,
    ikona_duszki,
    ikona_terminal,
    ikona_ustawienia,
    ikona_telefon,
    ikona_instalator
};

static const char *const nazwy_dock[DOCK_APEK_MAKS] = {
    "NOTATNIK", "KONTA", "PLIKI", "WWW", "KALKULATOR",
    "GRA", "MALOWANIE", "ZADANIA", "DUSZKI", "TERMINAL", "USTAWIENIA", "TELEFON",
    "INSTALATOR"
};

static char male_na_duze(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

static int tekst_rowny_ci(const char *a, const char *b)
{
    while (*a && *b) {
        if (male_na_duze(*a++) != male_na_duze(*b++)) return 0;
    }
    return *a == *b;
}

/* ktory przycisk docka odpowiada tytulowi okna (-1 = nie wiadomo) */
static int dock_indeks_dla_tytulu(const char *tytul)
{
    if (!tytul) return -1;
    for (int i = 0; i < DOCK_APEK; i++)
        if (tekst_rowny_ci(tytul, nazwy_dock[i])) return i;
    if (tekst_rowny_ci(tytul, "PRZEGLADARKA HTTP/HTTPS")) return 3;
    return -1;
}

static int dock_licz_min(void)
{
    int n = 0;
    for (int i = 0; i < okno_liczba_okien(); i++) {
        struct okno *o = okno_pobierz_okno(i);
        if (o && o->otwarte && o->zminimalizowane) n++;
    }
    return n > 16 ? 16 : n;
}

static struct okno *dock_okno_min(int j)
{
    for (int i = 0; i < okno_liczba_okien(); i++) {
        struct okno *o = okno_pobierz_okno(i);
        if (!o || !o->otwarte || !o->zminimalizowane) continue;
        if (j-- == 0) return o;
    }
    return 0;
}

/* ---- uklad docka z powiekszaniem ---- */
#define DOCK_MAG_PROMIEN   100     /* zasieg powiekszenia wokol kursora (px) */
#define DOCK_MAG_MAX       1741    /* maksymalna skala: 1.7x (1024 = 1.0) */
#define DOCK_MAG_PODEJSCIE 36      /* ile px nad dockiem zaczyna sie powiekszanie */
#define DOCK_MAX_POZ       (DOCK_APEK_MAKS + 16)
#define DOCK_BLOK          44      /* bufor ikony: 32 px + zapas na cien */
#define DOCK_BLOK_X        6
#define DOCK_BLOK_Y        4
#define DOCK_HOVER_MARGINES 6      /* zapas po bokach odswiezanego obszaru (krawedz szkla) */

struct dock_poz {
    int x;      /* lewa krawedz slotu */
    int w;      /* szerokosc slotu */
    int s;      /* skala ikony (1024 = 1.0) */
};

static struct dock_poz dock_p[DOCK_MAX_POZ];
static int dock_mx = -1000;
static int dock_my = -1000;
static int dock_hover_aktywny;

/* ikony z kanalem alfa (premultiplied ARGB), potrzebne do skalowania */
static uint32_t dock_cache[DOCK_APEK_MAKS + 1][DOCK_BLOK * DOCK_BLOK];
static int dock_cache_proba;
static int dock_cache_ok;

static void ikona_generyczna(int x, int y)
{
    ikona_tafla(x, y, 0x003B82F6);
    ikona_zaokr(x + 10, y + 10, 12, 12, 3, 0x00FFFFFF);
}

static void dock_ikona_bezposrednio(int idx, int x, int y)
{
    if (idx >= 0 && idx < DOCK_APEK_MAKS) ikony_dock[idx](x, y);
    else ikona_generyczna(x, y);
}

/* Kazda ikone rysujemy raz na czarnym i raz na bialym tle i z roznicy
 * wyliczamy przezroczystosc. Gdy rysowanie nie trafia do bufora obraz
 * (tryb ze sterownikiem hal_gfx), cache jest wylaczony i dock dziala bez
 * powiekszania. Cache jest uzywany tez w menu Start trybu klasycznego. */
static void dock_zbuduj_cache(void)
{
    static uint32_t zapas[DOCK_BLOK * DOCK_BLOK];
    static uint32_t czarne[DOCK_BLOK * DOCK_BLOK];
    static uint32_t biale[DOCK_BLOK * DOCK_BLOK];
    int bx = 4;
    /* miejsce robocze: w trybie klasycznym pas docka lezy tuz przy dole ekranu,
     * wiec uzywamy lewego gornego obszaru (jest przywracany po budowie cache) */
    int by = tryb_klasyczny ? 60 : DOCK_PAS_Y + 20;
    int ok = 1;

    dock_cache_proba = 1;
    for (int j = 0; j < DOCK_BLOK; j++)
        for (int i = 0; i < DOCK_BLOK; i++)
            zapas[j * DOCK_BLOK + i] = obraz[(by + j) * EKRAN_SZEROKOSC + bx + i];

    for (int idx = 0; idx <= DOCK_APEK_MAKS && ok; idx++) {
        for (int przebieg = 0; przebieg < 2 && ok; przebieg++) {
            uint32_t tlo = przebieg ? 0x00FFFFFF : 0x00000000;
            uint32_t *cel = przebieg ? biale : czarne;
            rysuj_prostokat(bx, by, DOCK_BLOK, DOCK_BLOK, tlo);
            if ((obraz[by * EKRAN_SZEROKOSC + bx] & 0x00FFFFFF) != tlo) {
                ok = 0;
                break;
            }
            dock_ikona_bezposrednio(idx, bx + DOCK_BLOK_X, by + DOCK_BLOK_Y);
            for (int j = 0; j < DOCK_BLOK; j++)
                for (int i = 0; i < DOCK_BLOK; i++)
                    cel[j * DOCK_BLOK + i] = obraz[(by + j) * EKRAN_SZEROKOSC + bx + i] & 0x00FFFFFF;
        }
        if (!ok) break;
        for (int k = 0; k < DOCK_BLOK * DOCK_BLOK; k++) {
            int cb = (int)czarne[k];
            int cw = (int)biale[k];
            int d = (((cw >> 16) & 255) - ((cb >> 16) & 255) +
                     ((cw >> 8) & 255) - ((cb >> 8) & 255) +
                     (cw & 255) - (cb & 255)) / 3;
            int al = 255 - d;
            int pr = (cb >> 16) & 255;
            int pg = (cb >> 8) & 255;
            int pb = cb & 255;
            if (al < 0) al = 0;
            if (al > 255) al = 255;
            if (pr > al) pr = al;
            if (pg > al) pg = al;
            if (pb > al) pb = al;
            dock_cache[idx][k] = ((uint32_t)al << 24) | ((uint32_t)pr << 16) |
                                 ((uint32_t)pg << 8) | (uint32_t)pb;
        }
    }

    for (int j = 0; j < DOCK_BLOK; j++)
        for (int i = 0; i < DOCK_BLOK; i++)
            obraz[(by + j) * EKRAN_SZEROKOSC + bx + i] = zapas[j * DOCK_BLOK + i];
    dock_cache_ok = ok;
}

/* ikona skalowana dwuliniowo z cache, narysowana na buforze obraz */
static void dock_blit(int idx, int ikona_x, int ikona_y, int s)
{
    const uint32_t *src = dock_cache[idx];
    int bw = DOCK_BLOK * s / 1024;
    int bl = ikona_x - DOCK_BLOK_X * s / 1024;
    int bt = ikona_y - DOCK_BLOK_Y * s / 1024;
    if (bw < 1 || s < 1) return;

    for (int dy = 0; dy < bw; dy++) {
        int py = bt + dy;
        if (py < 0 || py >= EKRAN_WYSOKOSC) continue;
        int sv = ((2 * dy + 1) * 131072) / s - 128;
        int v0 = sv >> 8;
        int fv = sv & 255;
        int v1 = v0 + 1;
        if (v0 < 0) v0 = 0;
        if (v0 > DOCK_BLOK - 1) v0 = DOCK_BLOK - 1;
        if (v1 < 0) v1 = 0;
        if (v1 > DOCK_BLOK - 1) v1 = DOCK_BLOK - 1;
        for (int dx = 0; dx < bw; dx++) {
            int px = bl + dx;
            if (px < 0 || px >= EKRAN_SZEROKOSC) continue;
            int su = ((2 * dx + 1) * 131072) / s - 128;
            int u0 = su >> 8;
            int fu = su & 255;
            int u1 = u0 + 1;
            if (u0 < 0) u0 = 0;
            if (u0 > DOCK_BLOK - 1) u0 = DOCK_BLOK - 1;
            if (u1 < 0) u1 = 0;
            if (u1 > DOCK_BLOK - 1) u1 = DOCK_BLOK - 1;

            uint32_t p00 = src[v0 * DOCK_BLOK + u0];
            uint32_t p10 = src[v0 * DOCK_BLOK + u1];
            uint32_t p01 = src[v1 * DOCK_BLOK + u0];
            uint32_t p11 = src[v1 * DOCK_BLOK + u1];
            uint32_t w00 = (uint32_t)((256 - fu) * (256 - fv));
            uint32_t w10 = (uint32_t)(fu * (256 - fv));
            uint32_t w01 = (uint32_t)((256 - fu) * fv);
            uint32_t w11 = (uint32_t)(fu * fv);
            uint32_t al = ((p00 >> 24) * w00 + (p10 >> 24) * w10 +
                           (p01 >> 24) * w01 + (p11 >> 24) * w11) >> 16;
            if (al == 0) continue;
            uint32_t r = (((p00 >> 16) & 255) * w00 + ((p10 >> 16) & 255) * w10 +
                          ((p01 >> 16) & 255) * w01 + ((p11 >> 16) & 255) * w11) >> 16;
            uint32_t g = (((p00 >> 8) & 255) * w00 + ((p10 >> 8) & 255) * w10 +
                          ((p01 >> 8) & 255) * w01 + ((p11 >> 8) & 255) * w11) >> 16;
            uint32_t b = ((p00 & 255) * w00 + (p10 & 255) * w10 +
                          (p01 & 255) * w01 + (p11 & 255) * w11) >> 16;
            uint32_t d = obraz[(uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)px];
            r += ((d >> 16) & 255) * (255 - al) / 255;
            g += ((d >> 8) & 255) * (255 - al) / 255;
            b += (d & 255) * (255 - al) / 255;
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            obraz[(uint32_t)py * EKRAN_SZEROKOSC + (uint32_t)px] = (r << 16) | (g << 8) | b;
        }
    }
}

/* waga powiekszenia zalezna od wysokosci kursora (0..1024) */
static int dock_waga(int y)
{
    int gora = DOCK_Y - DOCK_MAG_PODEJSCIE;
    if (y < gora) return 0;
    if (y >= DOCK_Y) return 1024;
    return (y - gora) * 1024 / DOCK_MAG_PODEJSCIE;
}

static int dock_gladko(int t)
{
    if (t < 0) t = 0;
    if (t > 1024) t = 1024;
    return t * t / 1024 * (3 * 1024 - 2 * t) / 1024;
}

/* Liczy pozycje wszystkich ikon dla kursora w (hx, hy). Dock jest wysrodkowany;
 * po powiekszeniu ikon robi sie szerszy na obie strony. */
static void dock_uloz(int hx, int hy, int n, int *lewy, int *szer)
{
    int a = dock_cache_ok ? dock_waga(hy) : 0;
    int liczba;
    int suma = 0;
    int bsz;
    int bl;
    int x;
    if (n > 16) n = 16;
    liczba = DOCK_APEK + n;
    bsz = 2 * DOCK_PAD + DOCK_APEK * DOCK_SLOT + (n > 0 ? DOCK_ROZDZ + n * DOCK_SLOT : 0);
    bl = (EKRAN_SZEROKOSC - bsz) / 2;

    for (int i = 0; i < liczba; i++) {
        int cb = bl + DOCK_PAD + i * DOCK_SLOT + DOCK_SLOT / 2 + (i >= DOCK_APEK ? DOCK_ROZDZ : 0);
        int s = 1024;
        if (a > 0) {
            int d = hx > cb ? hx - cb : cb - hx;
            if (d < DOCK_MAG_PROMIEN) {
                int f = 1024 - dock_gladko(d * 1024 / DOCK_MAG_PROMIEN);
                s = 1024 + (DOCK_MAG_MAX - 1024) * f / 1024 * a / 1024;
            }
        }
        dock_p[i].s = s;
        dock_p[i].w = DOCK_SLOT * s / 1024;
        suma += dock_p[i].w;
    }
    *szer = 2 * DOCK_PAD + suma + (n > 0 ? DOCK_ROZDZ : 0);
    *lewy = (EKRAN_SZEROKOSC - *szer) / 2;
    x = *lewy + DOCK_PAD;
    for (int i = 0; i < liczba; i++) {
        if (i == DOCK_APEK) x += DOCK_ROZDZ;
        dock_p[i].x = x;
        x += dock_p[i].w;
    }
}

static int dock_czy_uruchomiona(int indeks)
{
    for (int i = 0; i < okno_liczba_okien(); i++) {
        struct okno *o = okno_pobierz_okno(i);
        if (o && o->otwarte && dock_indeks_dla_tytulu(o->tytul) == indeks) return 1;
    }
    return 0;
}

/* gorna krawedz ikony o danej skali (dolna jest zawsze w tym samym miejscu) */
static int dock_ikona_gora(const struct dock_poz *p)
{
    return DOCK_Y + 9 + DOCK_IKONA - DOCK_IKONA * p->s / 1024;
}

/* ktora pozycja docka jest pod punktem (x, y); kursor = (x, y) */
static int dock_trafienie(int x, int y, int *indeks)
{
    int lewy, szer;
    int n = dock_licz_min();
    if (n > 16) n = 16;
    dock_uloz(x, y, n, &lewy, &szer);
    for (int i = 0; i < DOCK_APEK + n; i++) {
        int gora = dock_ikona_gora(&dock_p[i]);
        if (gora > DOCK_Y) gora = DOCK_Y;
        if (x >= dock_p[i].x && x < dock_p[i].x + dock_p[i].w &&
            y >= gora && y < DOCK_Y + DOCK_WYS) {
            *indeks = i;
            return 1;
        }
    }
    return 0;
}

static void dock_rysuj_pozycje(int cache_idx, const char *tytul, const struct dock_poz *p)
{
    int d = DOCK_IKONA * p->s / 1024;
    int lewo = p->x + (p->w - d) / 2;
    int gora = dock_ikona_gora(p);
    if (dock_cache_ok) dock_blit(cache_idx, lewo, gora, p->s);
    else dock_ikona_bezposrednio(cache_idx, lewo, gora);
    if (cache_idx >= DOCK_APEK_MAKS) {     /* okno bez rozpoznanej aplikacji: pierwsza litera */
        char lit[2];
        lit[0] = (tytul && tytul[0]) ? male_na_duze(tytul[0]) : '?';
        lit[1] = 0;
        rysuj_tekst_chicago(lewo + d / 2 - 4, gora + d / 2 - 4, lit, 0x00FFFFFF);
    }
}

static void dock_uruchom(int indeks);

/* ====================================================================
 * TRYB KLASYCZNY (lata 90): pasek zadan + menu Start
 * ==================================================================== */
#define K95_TLO      0x00C0C0C0
#define K95_JASNY    0x00DFDFDF
#define K95_BIALY    0x00FFFFFF
#define K95_CIEN     0x00808080
#define K95_CZARNY   0x00000000
#define K95_GRANAT   0x00000080

#define TB_H         TASKBAR95_H
#define TB_START_X   2
#define TB_START_W   70
#define TB_ZAD_X0    82
#define TB_TRAY_W    56
#define TB_MAX_ZAD   16

#define SM_X         2
#define SM_W         209
#define SM_ITEM_H    24
#define SM_BOK       24
#define SM_SEP       8
/* aplikacje + "Zamknij system" + "Uruchom ponownie" */
#define SM_ILE       (DOCK_APEK + 2)
#define SM_H         (6 + DOCK_APEK * SM_ITEM_H + SM_SEP + 2 * SM_ITEM_H)
#define SM_Y         (DOCK_Y - SM_H)
#define SM_IKONA_S   640                        /* skala ikony w menu: 32 px * 0.625 = 20 px */

static uint8_t sm_otwarte;
static int sm_hover = -1;

static const char *const nazwy_menu95[DOCK_APEK_MAKS] = {
    "Notatnik", "Konta", "Pliki", "Przegladarka", "Kalkulator",
    "Gra", "Malowanie", "Menedzer zadan", "Duszki", "Terminal", "Ustawienia", "Telefon",
    "Instalator systemu"
};

/* stala kolejnosc przyciskow okien na pasku zadan (kolejnosc otwierania) */
static struct okno *tb_lista[TB_MAX_ZAD];
static int tb_n;

static void tb_sync(void)
{
    int j = 0;
    for (int i = 0; i < tb_n; i++)
        if (tb_lista[i] && tb_lista[i]->otwarte) tb_lista[j++] = tb_lista[i];
    tb_n = j;
    for (int i = 0; i < okno_liczba_okien(); i++) {
        struct okno *o = okno_pobierz_okno(i);
        int jest = 0;
        if (!o || !o->otwarte) continue;
        for (int k = 0; k < tb_n; k++)
            if (tb_lista[k] == o) { jest = 1; break; }
        if (!jest && tb_n < TB_MAX_ZAD) tb_lista[tb_n++] = o;
    }
}

static int tb_szer_przycisku(int n)
{
    int avail = EKRAN_SZEROKOSC - TB_ZAD_X0 - TB_TRAY_W - 8;
    int s;
    if (n <= 0) return 0;
    s = (avail - 2 * (n - 1)) / n;
    if (s > 160) s = 160;
    if (s < 24) s = 24;
    return s;
}

static int tb_x_przycisku(int i, int s)
{
    return TB_ZAD_X0 + i * (s + 2);
}

/* ktory przycisk okna jest pod (x, y); -1 = zaden */
static int tb_hit(int x, int y)
{
    int s = tb_szer_przycisku(tb_n);
    if (y < DOCK_Y + 4 || y >= DOCK_Y + 26) return -1;
    for (int i = 0; i < tb_n; i++) {
        int bx = tb_x_przycisku(i, s);
        if (x >= bx && x < bx + s) return i;
    }
    return -1;
}

static int tb_na_start(int x, int y)
{
    return x >= TB_START_X && x < TB_START_X + TB_START_W &&
           y >= DOCK_Y + 4 && y < DOCK_Y + 26;
}

static void tb_tray(void)
{
    int tx = EKRAN_SZEROKOSC - TB_TRAY_W - 2;
    int ty = DOCK_Y + 4;
    const char *cz = pobierz_czas_paska();
    char buf[6];
    int n = 0;
    while (cz[n] && n < 5) { buf[n] = cz[n]; n++; }
    buf[n] = 0;
    rysuj_prostokat(tx, ty, TB_TRAY_W, 22, K95_TLO);
    rysuj_ramke_95(tx, ty, TB_TRAY_W, 22, 1);
    rysuj_tekst_chicago(tx + 8, ty + 7, buf, K95_CZARNY);
}

void menu_start_odswiez_tray(void)
{
    if (!tryb_klasyczny) return;
    tb_tray();
    odswiez_fragment_widoku(EKRAN_SZEROKOSC - TB_TRAY_W - 4, DOCK_Y, TB_TRAY_W + 4, TB_H);
}

/* 16x16 wielokolorowa bitmapa ananasa dla przycisku Start w trybie klasycznym */
static void tb_rysuj_ananas(int x, int y)
{
    static const char *const bmp[16] = {
        ".......gL.......",
        "....g..GL..g....",
        "....GLgGLgLG....",
        "..g.GLGLLGLG.g..",
        "..GLgGGGGGGgLG..",
        "...gGLLGGLLGg...",
        "....oooooooo....",
        "...ohymdymdmo...",
        "..ohyydmmmdmmo..",
        "..oyydhyymdmmo..",
        "..oymdhyyydmmo..",
        "..oyydmddmmddo..",
        "..omydmmydmddo..",
        "...ommdmmddmo...",
        "....oddmdddo....",
        ".....oooooo....."
    };

    for (int py = 0; py < 16; py++) {
        for (int px = 0; px < 16; px++) {
            uint32_t c;
            switch (bmp[py][px]) {
            case 'g': c = 0x0014532D; break; /* ciemny zielony kontur/cien lisci */
            case 'G': c = 0x0016A34A; break; /* bazowa zielen korony */
            case 'L': c = 0x004ADE80; break; /* jasny zielony blysk lisci */
            case 'o': c = 0x00451A03; break; /* ciemny brazowy kontur owocu */
            case 'd': c = 0x0092400E; break; /* ciemny bursztyn (kratka/cien) */
            case 'm': c = 0x00D97706; break; /* zloty pomarancz */
            case 'y': c = 0x00F59E0B; break; /* jasny zolty */
            case 'h': c = 0x00FDE047; break; /* najjasniejszy blysk */
            default:  continue;
            }
            rysuj_piksel(x + px, y + py, c);
        }
    }
}

static void tb_rysuj(void)
{
    int y0 = DOCK_Y;
    int s = tb_szer_przycisku(tb_n);

    rysuj_prostokat(0, y0, EKRAN_SZEROKOSC, TB_H, K95_TLO);
    rysuj_prostokat(0, y0, EKRAN_SZEROKOSC, 1, K95_JASNY);
    rysuj_prostokat(0, y0 + 1, EKRAN_SZEROKOSC, 1, K95_BIALY);

    /* przycisk Start: 2D bitmapa ananasa + napis */
    {
        int bx = TB_START_X;
        int by = y0 + 4;
        int wc = sm_otwarte ? 1 : 0;
        rysuj_prostokat(bx, by, TB_START_W, 22, K95_TLO);
        rysuj_ramke_95(bx, by, TB_START_W, 22, wc ? 2 : 0);
        tb_rysuj_ananas(bx + 4 + wc, by + 3 + wc);
        rysuj_tekst_chicago(bx + 23 + wc, by + 7 + wc, "Start", K95_CZARNY);
        rysuj_tekst_chicago(bx + 24 + wc, by + 7 + wc, "Start", K95_CZARNY);
    }

    /* grawerowany separator */
    rysuj_prostokat(TB_START_X + TB_START_W + 4, y0 + 4, 1, 22, K95_CIEN);
    rysuj_prostokat(TB_START_X + TB_START_W + 5, y0 + 4, 1, 22, K95_BIALY);

    /* przyciski okien */
    for (int i = 0; i < tb_n; i++) {
        struct okno *o = tb_lista[i];
        int bx = tb_x_przycisku(i, s);
        int by = y0 + 4;
        int akt = (o == aktywne_okno && !o->zminimalizowane);
        char buf[24];
        int maxc = (s - 10) / 8;
        int n = 0;
        if (maxc > 20) maxc = 20;
        rysuj_prostokat(bx, by, s, 22, akt ? K95_JASNY : K95_TLO);
        rysuj_ramke_95(bx, by, s, 22, akt ? 2 : 0);
        while (o->tytul && o->tytul[n] && n < maxc) { buf[n] = o->tytul[n]; n++; }
        buf[n] = 0;
        if (n > 0) {
            int off = akt ? 1 : 0;
            rysuj_tekst_chicago(bx + 5 + off, by + 7 + off, buf, K95_CZARNY);
            if (akt) rysuj_tekst_chicago(bx + 6 + off, by + 7 + off, buf, K95_CZARNY);
        }
    }

    tb_tray();
}

/* ---- menu Start ---- */
static int sm_item_y(int i)
{
    return SM_Y + 3 + i * SM_ITEM_H + (i >= DOCK_APEK ? SM_SEP : 0);
}

static int sm_item_at(int x, int y)
{
    int x0 = SM_X + 3 + SM_BOK;
    if (x < x0 || x >= SM_X + SM_W - 3) return -1;
    for (int i = 0; i < SM_ILE; i++) {
        int iy = sm_item_y(i);
        if (y >= iy && y < iy + SM_ITEM_H) return i;
    }
    return -1;
}

static int sm_w_menu(int x, int y)
{
    return x >= SM_X && x < SM_X + SM_W && y >= SM_Y && y < SM_Y + SM_H;
}

/* ikona zasilania dla pozycji "Zamknij system" (klasyczne menu) */
static void sm_ikona_zamknij(int x0, int iy)
{
    wypelnij_okrag(x0 + 14, iy + 12, 8, 0x00C00000);
    wypelnij_okrag(x0 + 14, iy + 12, 5, 0x00FFFFFF);
    rysuj_prostokat(x0 + 13, iy + 5, 2, 8, 0x00FFFFFF);
    rysuj_prostokat(x0 + 13, iy + 5, 2, 7, 0x00C00000);
}

/* ikona restartu dla pozycji "Uruchom ponownie" (klasyczne menu) */
static void sm_ikona_restart(int x0, int iy)
{
    wypelnij_okrag(x0 + 14, iy + 12, 8, 0x00008000);
    wypelnij_okrag(x0 + 14, iy + 12, 5, 0x00FFFFFF);
    rysuj_prostokat(x0 + 18, iy + 7, 3, 3, 0x00008000);
    rysuj_prostokat(x0 + 16, iy + 9, 3, 3, 0x00008000);
}

static void sm_rysuj(void)
{
    int x = SM_X;
    int y = SM_Y;
    int x0 = SM_X + 3 + SM_BOK;
    int wi = SM_W - 6 - SM_BOK;
    const char *napis = "TARIXENOS";

    if (!dock_cache_proba) dock_zbuduj_cache();

    rysuj_prostokat(x, y, SM_W, SM_H, K95_TLO);
    rysuj_ramke_95(x, y, SM_W, SM_H, 0);

    /* granatowy pasek boczny */
    rysuj_prostokat(x + 3, y + 3, SM_BOK, SM_H - 6, K95_GRANAT);
    for (int i = 0; napis[i]; i++) {
        char t[2];
        t[0] = napis[i];
        t[1] = 0;
        rysuj_tekst_chicago(x + 3 + 8, y + SM_H - 10 - (int)(sizeof("TARIXENOS") - 1) * 12 + i * 12,
                            t, K95_BIALY);
    }

    for (int i = 0; i < SM_ILE; i++) {
        int iy = sm_item_y(i);
        int hov = (i == sm_hover);
        const char *nazwa;
        if (i < DOCK_APEK)        nazwa = nazwy_menu95[i];
        else if (i == DOCK_APEK)  nazwa = "Zamknij system...";
        else                      nazwa = "Uruchom ponownie";
        rysuj_prostokat(x0, iy, wi, SM_ITEM_H, hov ? K95_GRANAT : K95_TLO);
        if (i < DOCK_APEK) {
            if (dock_cache_ok) dock_blit(i, x0 + 4, iy + 2, SM_IKONA_S);
        } else if (i == DOCK_APEK) {
            sm_ikona_zamknij(x0, iy);
        } else {
            sm_ikona_restart(x0, iy);
        }
        rysuj_tekst_chicago(x0 + 32, iy + 8, nazwa, hov ? K95_BIALY : K95_CZARNY);
        if (i == DOCK_APEK - 1) {   /* separator przed pozycjami zasilania */
            int sy = iy + SM_ITEM_H + 3;
            rysuj_prostokat(x0 + 2, sy, wi - 4, 1, K95_CIEN);
            rysuj_prostokat(x0 + 2, sy + 1, wi - 4, 1, K95_BIALY);
        }
    }
}

static void sm_odswiez(void)
{
    odswiez_fragment_widoku(SM_X, SM_Y, SM_W, SM_H);
}

static void sm_zamknij(void)
{
    if (!sm_otwarte) return;
    sm_otwarte = 0;
    sm_hover = -1;
    odtworz_fragment_tla(SM_X - 2, SM_Y - 2, SM_W + 4, SM_H + 4);
    okno_odrysuj_wszystkie();
}

static void sm_otworz(void)
{
    sm_otwarte = 1;
    sm_hover = -1;
    narysuj_pasek_zadan();      /* wcisniety Start + menu (rysuje je menu_start_rysuj_dock) */
    sm_odswiez();
}

/* aplikacja z menu Start: przywroc / ustaw fokus na istniejacym oknie albo uruchom nowe */
static void sm_uruchom(int indeks)
{
    struct okno *cel = 0;
    struct okno *zmin = 0;
    for (int i = okno_liczba_okien() - 1; i >= 0; i--) {
        struct okno *o = okno_pobierz_okno(i);
        if (!o || !o->otwarte || dock_indeks_dla_tytulu(o->tytul) != indeks) continue;
        if (o->zminimalizowane) {
            if (!zmin) zmin = o;
        } else if (!cel) {
            cel = o;
        }
    }
    if (cel) {
        okno_ustaw_aktywne(cel);
        okno_odrysuj_wszystkie();
        return;
    }
    if (zmin) {
        okno_przywroc(zmin);
        return;
    }
    dock_uruchom(indeks);
}

static void klik_95(int x, int y)
{
    int na_start = tb_na_start(x, y);

    if (sm_otwarte) {
        if (sm_w_menu(x, y)) {
            int it = sm_item_at(x, y);
            if (it >= 0) {
                sm_zamknij();
                if (it == DOCK_APEK) shutdown();
                else if (it == DOCK_APEK + 1) system_restartuj();
                else sm_uruchom(it);
            }
            return;
        }
        sm_zamknij();
        if (na_start) return;       /* klik w Start przy otwartym menu tylko je zamyka */
    }

    if (na_start) {
        sm_otworz();
        return;
    }

    tb_sync();
    int i = tb_hit(x, y);
    if (i >= 0) {
        struct okno *o = tb_lista[i];
        if (o->zminimalizowane) {
            okno_przywroc(o);
        } else if (o == aktywne_okno) {
            okno_zminimalizuj(o);
        } else {
            okno_ustaw_aktywne(o);
            okno_odrysuj_wszystkie();
        }
    }
}

/* Wywolywane z rysowie.c po przelaczeniu trybu. */
void menu_start_reset(void)
{
    menu_otwarte = 0;
    sm_otwarte = 0;
    sm_hover = -1;
    dock_hover_aktywny = 0;
    tb_n = 0;
}

void pasek_zadan_rysuj_ikone(int x, int y, const char *tytul)
{
    int idx = dock_indeks_dla_tytulu(tytul);
    dock_ikona_bezposrednio(idx, x, y);
}

struct okno *pasek_zadan_ikona_na_pozycji(int x, int y)
{
    int idx;
    if (tryb_klasyczny) {
        tb_sync();
        idx = tb_hit(x, y);
        if (idx >= 0 && tb_lista[idx]->zminimalizowane) return tb_lista[idx];
        return 0;
    }
    if (!dock_trafienie(x, y, &idx) || idx < DOCK_APEK) return 0;
    return dock_okno_min(idx - DOCK_APEK);
}

int menu_start_czy_w_docku(int x, int y)
{
    int idx;
    int lewy, szer;
    int n;
    if (tryb_klasyczny)
        return y >= DOCK_Y || (sm_otwarte && sm_w_menu(x, y));
    n = dock_licz_min();
    if (n > 16) n = 16;
    if (dock_trafienie(x, y, &idx)) return 1;
    dock_uloz(x, y, n, &lewy, &szer);
    return x >= lewy && x < lewy + szer && y >= DOCK_Y && y < DOCK_Y + DOCK_WYS;
}

void menu_start_rysuj_dock(void)
{
    int lewy, szer;
    int n;

    if (tryb_klasyczny) {
        tb_sync();
        tb_rysuj();
        if (sm_otwarte) sm_rysuj();
        return;
    }

    n = dock_licz_min();
    if (n > 16) n = 16;
    if (!dock_cache_proba) dock_zbuduj_cache();
    dock_uloz(dock_mx, dock_my, n, &lewy, &szer);

    /* rozmyte, zaokraglone szklo - rozmywa to, co jest pod dockiem (tapeta i okna) */
    rysuj_szklo(lewy, DOCK_Y, szer, DOCK_WYS, DOCK_PROMIEN, 0x00FFFFFF, 64, 1);

    for (int i = 0; i < DOCK_APEK; i++) {
        dock_rysuj_pozycje(i, 0, &dock_p[i]);
        if (dock_czy_uruchomiona(i)) {   /* biala kropka pod uruchomiona aplikacja */
            int kx = dock_p[i].x + dock_p[i].w / 2 - 2;
            int ky = DOCK_Y + DOCK_WYS - 9;
            rysuj_prostokat(kx + 1, ky, 2, 1, 0x00FFFFFF);
            rysuj_prostokat(kx, ky + 1, 4, 2, 0x00FFFFFF);
            rysuj_prostokat(kx + 1, ky + 3, 2, 1, 0x00FFFFFF);
        }
    }

    if (n > 0) {
        int sx = dock_p[DOCK_APEK - 1].x + dock_p[DOCK_APEK - 1].w + DOCK_ROZDZ / 2;
        rysuj_prostokat_polprzezroczysty(sx, DOCK_Y + 10, 1, DOCK_WYS - 20, 0x00FFFFFF, 140);
        rysuj_prostokat_polprzezroczysty(sx + 1, DOCK_Y + 10, 1, DOCK_WYS - 20, 0x00000000, 40);
        for (int j = 0; j < n; j++) {
            struct okno *o = dock_okno_min(j);
            if (!o) continue;
            int idx = dock_indeks_dla_tytulu(o->tytul);
            dock_rysuj_pozycje(idx >= 0 ? idx : DOCK_APEK_MAKS, o->tytul, &dock_p[DOCK_APEK + j]);
        }
    }
}

/* Wywolywane przy kazdym ruchu kursora: przerysowuje dock z powiekszeniem.
 *
 * Cala klatka jest skladana w buforze obraz (czysta scena + dock), a na ekran
 * trafia dopiero gotowy wynik, jednym odswiezeniem. Wczesniej tapeta byla
 * wysylana na ekran jeszcze przed narysowaniem docka (odtworz_fragment_tla),
 * przez co dock znikal na ulamek sekundy przy kazdym ruchu myszy.
 *
 * W trybie klasycznym: tylko podswietlanie pozycji otwartego menu Start. */
void menu_start_dock_hover(int x, int y)
{
    if (tryb_klasyczny) {
        dock_mx = x;
        dock_my = y;
        if (sm_otwarte) {
            int h = sm_item_at(x, y);
            if (h != sm_hover) {
                sm_hover = h;
                sm_rysuj();
                sm_odswiez();
            }
        }
        return;
    }
    if (dock_hover_wylaczone) {
        dock_mx = x;
        dock_my = y;
        return;
    }
    int aktywny = 0;
    int stary_x = dock_mx;
    int stary_y = dock_my;
    if (!dock_cache_ok) {
        dock_mx = x;
        dock_my = y;
        return;
    }
    if (dock_waga(y) > 0) {
        int n = dock_licz_min();
        int bsz;
        int bl;
        if (n > 16) n = 16;
        bsz = 2 * DOCK_PAD + DOCK_APEK * DOCK_SLOT + (n > 0 ? DOCK_ROZDZ + n * DOCK_SLOT : 0);
        bl = (EKRAN_SZEROKOSC - bsz) / 2;
        if (x >= bl - DOCK_MAG_PROMIEN && x < bl + bsz + DOCK_MAG_PROMIEN) aktywny = 1;
    }
    if (!aktywny && !dock_hover_aktywny) {
        dock_mx = x;
        dock_my = y;
        return;
    }
    if (aktywny && x == dock_mx && y == dock_my) return;
    dock_mx = x;
    dock_my = y;
    dock_hover_aktywny = aktywny;

    /* Odswiezamy tylko obszar starego i nowego polozenia docka. */
    int n = dock_licz_min();
    int stary_lewy, stara_szer, nowy_lewy, nowa_szer;
    int lewy, prawy;
    if (n > 16) n = 16;
    dock_uloz(stary_x, stary_y, n, &stary_lewy, &stara_szer);
    dock_uloz(x, y, n, &nowy_lewy, &nowa_szer);

    lewy = stary_lewy < nowy_lewy ? stary_lewy : nowy_lewy;
    prawy = stary_lewy + stara_szer > nowy_lewy + nowa_szer ?
             stary_lewy + stara_szer : nowy_lewy + nowa_szer;
    lewy -= DOCK_HOVER_MARGINES;
    prawy += DOCK_HOVER_MARGINES;
    if (lewy < 0) lewy = 0;
    if (prawy > EKRAN_SZEROKOSC) prawy = EKRAN_SZEROKOSC;
    if (prawy <= lewy) return;

    /* 1. czysta scena (tapeta + okna) w buforze - nic nie idzie na ekran */
    okno_odrysuj_dolny_pas();
    /* 2. dock na swiezej scenie, tez tylko w buforze */
    menu_start_rysuj_dock();
    /* 3. jedno odswiezenie gotowej klatki */
    odswiez_fragment_widoku(lewy, DOCK_PAS_Y, prawy - lewy,
                            EKRAN_WYSOKOSC - DOCK_PAS_Y);
}

void menu_start_dock_hover_toggle(void)
{
    dock_hover_wylaczone = !dock_hover_wylaczone;
}


int menu_start_srodek_ikony_docka(const struct okno *o, int *cx)
{
    int n;
    int lewy, szer;
    int idx = -1;

    if (!o || !cx || tryb_klasyczny) return 0;

    n = dock_licz_min();
    if (o->zminimalizowane) {
        for (int j = 0; j < n; j++) {
            if (dock_okno_min(j) == o) {
                idx = DOCK_APEK + j;
                break;
            }
        }
        if (idx < 0) return 0;
        dock_uloz(0, -100000, n, &lewy, &szer);
    } else {
        /* nowy slot: po wszystkich zminimalizowanych, max 16 */
        if (n >= 16) return 0;
        idx = DOCK_APEK + n;
        dock_uloz(0, -100000, n + 1, &lewy, &szer);
    }

    *cx = dock_p[idx].x + dock_p[idx].w / 2;
    return 1;
}

/* ====================================================================
 * Lewy gorny rog: logo + nazwa aktywnego okna
 * ==================================================================== */
void menu_start_rysuj_przycisk(void)
{
    static const uint8_t ikona_menu_start[16][16] = {
        {0,0,0,0,0,0,0,1,1,0,0,0,0,0,0,0},
        {0,0,0,0,0,0,1,1,1,1,0,0,0,0,0,0},
        {0,0,0,0,0,1,1,1,1,1,1,0,0,0,0,0},
        {0,0,0,0,1,1,0,1,1,0,1,1,0,0,0,0},
        {0,0,0,1,1,0,0,1,1,0,0,1,1,0,0,0},
        {0,0,0,0,0,0,0,1,1,0,0,0,0,0,0,0},
        {0,0,0,0,0,1,1,1,1,1,1,0,0,0,0,0},
        {0,0,0,1,1,1,1,1,1,1,1,1,1,0,0,0},
        {0,0,1,1,1,1,1,1,1,1,1,1,1,1,0,0},
        {0,1,1,1,1,1,1,1,1,1,1,1,1,1,1,0},
        {0,1,1,1,1,1,1,1,1,1,1,1,1,1,1,0},
        {0,0,1,1,1,1,1,1,1,1,1,1,1,1,0,0},
        {0,0,0,1,1,1,1,1,1,1,1,1,1,0,0,0},
        {0,0,0,0,1,1,1,1,1,1,1,1,0,0,0,0},
        {0,0,0,0,0,1,1,1,1,1,1,0,0,0,0,0},
        {0,0,0,0,0,0,0,1,1,0,0,0,0,0,0,0}
    };

    /* podswietlenie, gdy menu jest otwarte */
    if (menu_otwarte)
        rysuj_prostokat_polprzezroczysty(0, 0, PRZYCISK_SZEROKOSC, PASEK_GORNY_WYSOKOSC - 1,
                                         0x00FFFFFF, 55);

    for (int iy = 0; iy < 16; iy++) {
        for (int ix = 0; ix < 16; ix++) {
            if (ikona_menu_start[iy][ix])
                rysuj_piksel(8 + ix, (PASEK_GORNY_WYSOKOSC - 16) / 2 + iy, KOLOR_ZOLTY);
        }
    }
    rysuj_tekst_chicago(30, PASEK_GORNY_WYSOKOSC / 2 - 4, "TarixenOS", KOLOR_TEKST_BIALY);

    /* nazwa aktywnego okna, jak nazwa aplikacji w macOS */
    if (aktywne_okno && aktywne_okno->otwarte && !aktywne_okno->zminimalizowane && aktywne_okno->tytul)
        rysuj_tekst_chicago(PRZYCISK_SZEROKOSC + 12, PASEK_GORNY_WYSOKOSC / 2 - 4,
                            aktywne_okno->tytul, KOLOR_TEKST_BIALY);
}

void menu_start(void)
{
    menu_otwarte = 0;
    sm_otwarte = 0;
    sm_hover = -1;
    narysuj_pasek_zadan();
    odswiez_widok();
}

/* ====================================================================
 * Menu rozwijane (WYLACZ i URUCHOM PONOWNIE)
 * ==================================================================== */
static void polprzezroczysty_zaokr(int x, int y, int w, int h, int r, uint32_t kolor, uint32_t alfa)
{
    for (int i = 0; i < h; i++) {
        int in = ikona_wciecie(i, h, r);
        rysuj_prostokat_polprzezroczysty(x + in, y + i, w - 2 * in, 1, kolor, alfa);
    }
}

/* gorna krawedz pozycji o numerze i w menu Start */
static int menu_pozycja_y(int i)
{
    return MENU_Y + MENU_MARGINES + i * (POZYCJA_WYSOKOSC + POZYCJA_ODSTEP);
}

/* ktora pozycja menu jest pod punktem (x, y); -1 = zadna */
static int menu_pozycja_at(int x, int y)
{
    if (x < MENU_X + 6 || x >= MENU_X + MENU_SZEROKOSC - 6) return -1;
    for (int i = 0; i < MENU_LICZBA_POZYCJI; i++) {
        int gora = menu_pozycja_y(i);
        if (y >= gora && y < gora + POZYCJA_WYSOKOSC) return i;
    }
    return -1;
}

static void menu_start_narysuj(void)
{
    rysuj_szklo(MENU_X, MENU_Y, MENU_SZEROKOSC, MENU_WYSOKOSC, 10, KOLOR_TLO_MENU, 150, 1);

    static const char *const pozycje[MENU_POZYCJE_MAKS] = {
        "INSTALATOR SYSTEMU", "WYLACZ", "URUCHOM PONOWNIE"
    };
    for (int i = 0; i < MENU_LICZBA_POZYCJI; i++) {
        int gora = menu_pozycja_y(i);
        polprzezroczysty_zaokr(MENU_X + 6, gora, MENU_SZEROKOSC - 12, POZYCJA_WYSOKOSC, 5,
                               KOLOR_ELEMENT_MENU, 120);
        rysuj_tekst_chicago(MENU_X + 18, gora + (POZYCJA_WYSOKOSC / 2) - 4,
                            pozycje[MENU_PIERWSZA + i], KOLOR_TEKST_BIALY);
    }

    odswiez_widok();
}

static void menu_start_wyczysc(void)
{
    odtworz_fragment_tla(MENU_X - 2, MENU_Y - 2, MENU_SZEROKOSC + 4, MENU_WYSOKOSC + 4);
    okno_odrysuj_wszystkie();
}

void menu_start_przelacz(void)
{
    if (tryb_klasyczny) {
        if (sm_otwarte) sm_zamknij();
        else sm_otworz();
        return;
    }
    if (menu_otwarte) {
        menu_otwarte = 0;
        menu_start_wyczysc();
    } else {
        menu_otwarte = 1;
        narysuj_pasek_zadan();    /* podswietlenie przycisku */
        menu_start_narysuj();
    }
}

int menu_start_menu_otwarte(void)
{
    return tryb_klasyczny ? sm_otwarte : menu_otwarte;
}

static void dock_uruchom(int indeks)
{
    switch (indeks) {
    case 0: notatnik_otworz(); break;
    case 1: konta_zarzadzaj(); break;
    case 2: eksplorator_plikow(); break;
    case 3: browser_open(); break;
    case 4: kalkulator_otworz(); break;
    case 5: gra(); break;
    case 6: malowanie_otworz(); break;
    case 7: zadania_otworz(); break;
    case 8: duszki(); break;
    case 9: terminal_otworz(); break;
    case 10: ustawienia_otworz(); break;
    case 11: telefon_otworz(); break;
    case 12: instalator_systemu_otworz(); break;
    }
}

/* Klik w ikone aplikacji w docku:
 *  - brak otwartego okna          -> uruchom aplikacje
 *  - okno jest, ale bez fokusu    -> ustaw na nim fokus (na wierzch)
 *  - okno ma fokus                -> zminimalizuj je
 *  - okno jest tylko zminimalizowane -> przywroc je */
static void dock_kliknij_aplikacje(int indeks)
{
    struct okno *cel = 0;        /* najwyzsze widoczne okno tej aplikacji */
    struct okno *zmin = 0;       /* zminimalizowane okno tej aplikacji */

    for (int i = okno_liczba_okien() - 1; i >= 0; i--) {
        struct okno *o = okno_pobierz_okno(i);
        if (!o || !o->otwarte || dock_indeks_dla_tytulu(o->tytul) != indeks) continue;
        if (o->zminimalizowane) {
            if (!zmin) zmin = o;
        } else if (!cel) {
            cel = o;
        }
    }

    if (cel) {
        struct okno *aktywne_tej_aplikacji = 0;
        if (aktywne_okno && aktywne_okno->otwarte && !aktywne_okno->zminimalizowane &&
            dock_indeks_dla_tytulu(aktywne_okno->tytul) == indeks)
            aktywne_tej_aplikacji = aktywne_okno;

        if (aktywne_tej_aplikacji) {
            okno_zminimalizuj(aktywne_tej_aplikacji);
        } else {
            okno_ustaw_aktywne(cel);
            okno_odrysuj_wszystkie();
        }
        return;
    }
    if (zmin) {
        okno_przywroc(zmin);
        return;
    }
    dock_uruchom(indeks);
}

void menu_start_mouse_click(void)
{
    int x;
    int y;

    mouse_pozycja(&x, &y);

    if (tryb_klasyczny) {
        klik_95(x, y);
        return;
    }

    int na_przycisku = (x >= 0 && x < PRZYCISK_SZEROKOSC && y >= 0 && y < PASEK_GORNY_WYSOKOSC);

    if (menu_otwarte) {
        if (x >= MENU_X && x < MENU_X + MENU_SZEROKOSC &&
            y >= MENU_Y && y < MENU_Y + MENU_WYSOKOSC) {
            int it = menu_pozycja_at(x, y);
            if (it >= 0) it += MENU_PIERWSZA;
            if (it == 0) instalator_systemu_otworz();
            else if (it == 1) shutdown();
            else if (it == 2) system_restartuj();
            return;
        }
        menu_otwarte = 0;
        menu_start_wyczysc();
        if (na_przycisku) return;     /* klik w przycisk tylko zamyka menu */
    }

    if (na_przycisku) {
        menu_otwarte = 1;
        narysuj_pasek_zadan();
        menu_start_narysuj();
        return;
    }

    /* dock */
    int idx;
    if (!dock_trafienie(x, y, &idx)) return;
    if (idx < DOCK_APEK) {
        dock_kliknij_aplikacje(idx);
        return;
    }
    struct okno *min = dock_okno_min(idx - DOCK_APEK);
    if (min) okno_przywroc(min);
}