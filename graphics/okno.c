/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <graphics/okno.h>
#include <graphics/czcionka.h>
#include <graphics/rysowanie.h>
#include <graphics/pulpit.h>
#include <graphics/menu_start.h>
#include <kernel/memory/paging.h>

/* tryb klasyczny (lata 90) - definicja w rysowanie.c */
extern int tryb_klasyczny;
/* bufor obrazu (scena) - definicja w rysowanie.c */
extern uint32_t *obraz;
/* pozycja ikony okna na docku - definicja w menu_start.c */
extern int menu_start_srodek_ikony_docka(const struct okno *o, int *cx);

/* --- uklad gornego paska i docka (musi byc zgodny z menu_start.c i rysowanie.c) --- */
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
/* gorna krawedz samego szkla docka (w trybie klasycznym: gorna krawedz paska zadan) */
#define DOCK_SZKLO_Y        (tryb_klasyczny ? DOCK_PAS_Y : (DOCK_PAS_Y + DOCK_MAG_GORA))
#define OKNA_DOL_MAKS       (tryb_klasyczny ? DOCK_SZKLO_Y : (DOCK_SZKLO_Y - 6))
/* srodek ikony na docku w pionie (ikona jest 32 px, zaczyna sie 9 px pod szklem) */
#define DOCK_IKONA_SRODEK_Y (DOCK_SZKLO_Y + 9 + 16)
extern void menu_start_rysuj_dock(void);
extern int menu_start_czy_w_docku(int x, int y);
void okno_odrysuj_dolny_pas(void);

#define KOLOR_RAMKI 0x00787C82
#define KOLOR_PASKA 0x00787C82
#define KOLOR_PASKA_AKTYWNE 0x003B82F6
#define KOLOR_OKNA  0x00FFFFFF
#define GENIE_KLATKI 26
#define GENIE_CZEKAJ 250000

#define GENIE_ICON_W 24
#define GENIE_ICON_SPACJE 4

#define OKNO_PROMIEN 8
#define KOLOR_BTN_ZAMKNIJ   0x00FF5F57
#define KOLOR_BTN_MINIM     0x00FEBC2E
#define KOLOR_BTN_MAKS      0x0028C840
#define KOLOR_BTN_NIEAKTYW  0x00B4B4B4
#define BTN_ROZMIAR 12
#define BTN_X(i) (8 + 20 * (i))   /* 0 = czerwony, 1 = zolty, 2 = zielony */
#define BTN_Y 6
#define TYTUL_X 68

/* paleta i wymiary trybu klasycznego (lata 90) */
#define K95_TLO      0x00C0C0C0
#define K95_JASNY    0x00DFDFDF
#define K95_BIALY    0x00FFFFFF
#define K95_CIEN     0x00808080
#define K95_CZARNY   0x00000000
#define K95_GRANAT   0x00000080
#define B95_W        16          /* przyciski w pasku tytulu: 16 x 14 */
#define B95_H        14
#define B95_Y        6

/* --- kafelkowanie / split view --- */
#define KAFEL_BRAK       0
#define KAFEL_LEWY       1
#define KAFEL_PRAWY      2
#define KAFEL_CALY       3
#define SPLIT_MIN_W      200   /* najmniejsza szerokosc polowki */
#define SPLIT_UCHWYT     5     /* +- px wokol granicy, za ktore mozna zlapac */
#define KRAWEDZ_LEWA     8
#define KRAWEDZ_PRAWA    40    /* kursor w skali 3x zatrzymuje sie 36 px od brzegu */
#define KRAWEDZ_GORA     2
#define PROG_ODPIECIA    8     /* tyle px trzeba pociagnac, zeby odpiac okno */
#define POPUP_BRAK       0
#define POPUP_MENU       1     /* menu po najechaniu na zielony przycisk */
#define POPUP_WYBOR      2     /* wybor okna na druga polowe */
#define POPUP_MAKS_POZ   8
#define POPUP_W          184
#define POPUP_POZ_H      22
#define POPUP_NAGL_H     20

/* ramka przeciagania w trybie klasycznym: kreski czarne i biale, na przemian */
#define RAMKA_GRUBOSC    2     /* grubosc konturu w px */
#define RAMKA_KRESKA     5     /* dlugosc jednej kreski (czarnej lub bialej) w px */

/* 1 = dwa przebiegi rozmycia tresci okna (jak dawniej), 0 = jeden przebieg.
 * Drugi przebieg wplywa na ok. 12% koloru tresci, wiec praktycznie go nie widac,
 * a kosztuje tyle co pierwszy. */
#ifndef OKNO_PODWOJNE_ROZMYCIE
#define OKNO_PODWOJNE_ROZMYCIE 0
#endif

struct okno *aktywne_okno;
#define OKNA_NA_BLOK 1020

struct okna_blok {
    struct okna_blok *nastepny;
    struct okno *elementy[OKNA_NA_BLOK];
};

static struct okna_blok *okna_pierwszy;
static struct okna_blok *okna_ostatni;
static uint32_t okna_bloki;
static int liczba_okien;
static uint8_t przeciaganie;
static int przesuniecie_x;
static int przesuniecie_y;
static uint8_t zmienianie_rozmiaru;
static int kierunek_zmiany;
static char schowek[512];
static int schowek_dlugosc;

static struct okno *split_lewe;
static struct okno *split_prawe;
static int split_x;                 /* granica miedzy polowkami */
static uint8_t przeciaganie_dzielnika;
static int snap_cel;                /* podglad przy przeciaganiu do krawedzi */
static int start_x, start_y;        /* pozycja okna przed przeciaganiem */

static int popup_typ;
static int popup_x, popup_y, popup_h;
static struct okno *popup_okno;     /* okno, ktorego dotyczy menu */
static int popup_strona;            /* strona wypelniana przez wybor okna */
static struct okno *popup_pozycje[POPUP_MAKS_POZ];
static int popup_n;

/* kontur przeciagania (tryb klasyczny): gdzie aktualnie lezy przerywana ramka */
static int ramka_aktywna;
static int ramka_x, ramka_y, ramka_w, ramka_h;

static struct okno *okno_z_listy(int indeks)
{
    if (indeks < 0 || indeks >= liczba_okien) return 0;
    struct okna_blok *blok = okna_pierwszy;
    uint32_t numer = (uint32_t)indeks / OKNA_NA_BLOK;
    while (blok && numer--) blok = blok->nastepny;
    return blok ? blok->elementy[(uint32_t)indeks % OKNA_NA_BLOK] : 0;
}

static void okno_do_listy(int indeks, struct okno *okno)
{
    if (indeks < 0 || (uint32_t)indeks >= okna_bloki * OKNA_NA_BLOK) return;
    struct okna_blok *blok = okna_pierwszy;
    uint32_t numer = (uint32_t)indeks / OKNA_NA_BLOK;
    while (blok && numer--) blok = blok->nastepny;
    if (blok) blok->elementy[(uint32_t)indeks % OKNA_NA_BLOK] = okno;
}

static int okna_zapewnij_miejsce(void)
{
    if ((uint32_t)liczba_okien < okna_bloki * OKNA_NA_BLOK) return 1;

    struct okna_blok *blok = (struct okna_blok *)paging_alloc_frame();
    if (!blok) return 0;
    blok->nastepny = 0;
    for (uint32_t i = 0; i < OKNA_NA_BLOK; i++) blok->elementy[i] = 0;
    if (okna_ostatni) okna_ostatni->nastepny = blok;
    else okna_pierwszy = blok;
    okna_ostatni = blok;
    okna_bloki++;
    return 1;
}

static void okna_zmniejsz_pamiec(void)
{
    while (okna_bloki && (uint32_t)liczba_okien <= (okna_bloki - 1U) * OKNA_NA_BLOK) {
        struct okna_blok *poprzedni = 0;
        struct okna_blok *ostatni = okna_pierwszy;
        while (ostatni && ostatni->nastepny) {
            poprzedni = ostatni;
            ostatni = ostatni->nastepny;
        }
        if (!ostatni) break;
        if (poprzedni) poprzedni->nastepny = 0;
        else okna_pierwszy = 0;
        okna_ostatni = poprzedni;
        paging_free_frame(ostatni);
        okna_bloki--;
    }
}

/* ====================================================================
 * Przycinanie: podczas odswiezania fragmentu ekranu rysujemy (i rozmywamy)
 * tylko to, co lezy w odswiezanym prostokacie, a nie cale okna.
 * ==================================================================== */
static int klip_wlaczony;
static int klip_x1, klip_y1, klip_x2, klip_y2;

static void klip_ustaw(int x, int y, int w, int h)
{
    klip_wlaczony = 1;
    klip_x1 = x;
    klip_y1 = y;
    klip_x2 = x + w;
    klip_y2 = y + h;
}

static void klip_wylacz(void)
{
    klip_wlaczony = 0;
}

/* czy prostokat ma jakakolwiek czesc wspolna z obszarem przycinania */
static int klip_przecina(int x, int y, int w, int h)
{
    if (!klip_wlaczony) return 1;
    return x < klip_x2 && x + w > klip_x1 && y < klip_y2 && y + h > klip_y1;
}

/* ile pikseli odciac z danego wiersza rogu (i = 0 to najwyzszy wiersz) */
static int inset_rogu(int promien, int i)
{
    if (i >= promien) return 0;
    int d = 2 * (promien - i) - 1;
    int lim = 4 * promien * promien - d * d;
    int s = 0;
    while ((s + 1) * (s + 1) * 4 <= lim) s++;
    return promien - s;
}

/* alfa < 0 = rozmycie, alfa >= 100 = pelny kolor, inaczej polprzezroczysty */
static void wypelnij_pas(int x, int y, int w, int h, uint32_t kolor, int alfa)
{
    if (w <= 0 || h <= 0) return;
    if (klip_wlaczony) {
        int x2 = x + w;
        int y2 = y + h;
        if (x < klip_x1) x = klip_x1;
        if (y < klip_y1) y = klip_y1;
        if (x2 > klip_x2) x2 = klip_x2;
        if (y2 > klip_y2) y2 = klip_y2;
        if (x2 <= x || y2 <= y) return;
        w = x2 - x;
        h = y2 - y;
    }
    if (alfa < 0) rozmyj_prostokat(x, y, w, h);
    else if (alfa >= 100) rysuj_prostokat(x, y, w, h, kolor);
    else rysuj_prostokat_polprzezroczysty(x, y, w, h, kolor, alfa);
}

/* prostokat z zaokraglonymi rogami: rg = promien gornych, rd = promien dolnych */
static void pas_zaokraglony(int x, int y, int w, int h, int rg, int rd,
                            uint32_t kolor, int alfa)
{
    if (w <= 0 || h <= 0) return;
    if (!klip_przecina(x, y, w, h)) return;   /* szybkie odrzucenie */
    if (rg > w / 2) rg = w / 2;
    if (rd > w / 2) rd = w / 2;
    if (rg > h / 2) rg = h / 2;
    if (rd > h / 2) rd = h / 2;

    for (int i = 0; i < rg; i++) {
        int in = inset_rogu(rg, i);
        wypelnij_pas(x + in, y + i, w - 2 * in, 1, kolor, alfa);
    }
    if (h - rd > rg)
        wypelnij_pas(x, y + rg, w, h - rd - rg, kolor, alfa);
    for (int i = 0; i < rd; i++) {
        int wiersz = h - 1 - i;
        if (wiersz < rg) continue;
        int in = inset_rogu(rd, i);
        wypelnij_pas(x + in, y + wiersz, w - 2 * in, 1, kolor, alfa);
    }
}

/* ====================================================================
 * TRYB KLASYCZNY: okno w stylu lata 90
 * ==================================================================== */

/* plaski prostokat z przycinaniem do odswiezanego obszaru */
static void k_prost(int x, int y, int w, int h, uint32_t kolor)
{
    wypelnij_pas(x, y, w, h, kolor, 100);
}

/* ramka 3D: styl 0 = wypukla, 1 = wklesla, 2 = wcisnieta */
static void k_ramka(int x, int y, int w, int h, int styl)
{
    uint32_t zt, zb, wt, wb;
    if (w < 4 || h < 4) return;
    if (styl == 0) {
        zt = K95_BIALY; zb = K95_CZARNY; wt = K95_JASNY; wb = K95_CIEN;
    } else if (styl == 1) {
        zt = K95_CIEN; zb = K95_BIALY; wt = K95_CZARNY; wb = K95_JASNY;
    } else {
        zt = K95_CZARNY; zb = K95_BIALY; wt = K95_CIEN; wb = K95_JASNY;
    }
    k_prost(x, y, w - 1, 1, zt);
    k_prost(x, y, 1, h - 1, zt);
    k_prost(x, y + h - 1, w, 1, zb);
    k_prost(x + w - 1, y, 1, h, zb);
    k_prost(x + 1, y + 1, w - 3, 1, wt);
    k_prost(x + 1, y + 1, 1, h - 3, wt);
    k_prost(x + 1, y + h - 2, w - 2, 1, wb);
    k_prost(x + w - 2, y + 1, 1, h - 2, wb);
}

/* polozenie przycisku paska tytulu: i = 0 zamknij, 1 minimalizuj, 2 maksymalizuj */
static int b95_x(const struct okno *okno, int i)
{
    if (i == 0) return okno->x + okno->szerokosc - 22;
    if (i == 2) return okno->x + okno->szerokosc - 40;
    return okno->x + okno->szerokosc - 56;
}

/* glif: 0 = X, 1 = minimalizuj, 2 = maksymalizuj, 3 = przywroc */
static void k_przycisk_okna(int bx, int by, int glif)
{
    k_prost(bx, by, B95_W, B95_H, K95_TLO);
    k_ramka(bx, by, B95_W, B95_H, 0);
    if (glif == 0) {
        for (int i = 0; i < 7; i++) {
            k_prost(bx + 4 + i, by + 3 + i, 2, 1, K95_CZARNY);
            k_prost(bx + 4 + i, by + 9 - i, 2, 1, K95_CZARNY);
        }
    } else if (glif == 1) {
        k_prost(bx + 4, by + 9, 6, 2, K95_CZARNY);
    } else if (glif == 2) {
        k_prost(bx + 3, by + 3, 10, 2, K95_CZARNY);
        k_prost(bx + 3, by + 5, 1, 5, K95_CZARNY);
        k_prost(bx + 12, by + 5, 1, 5, K95_CZARNY);
        k_prost(bx + 3, by + 9, 10, 1, K95_CZARNY);
    } else {
        k_prost(bx + 5, by + 3, 8, 1, K95_CZARNY);      /* tylne okienko */
        k_prost(bx + 12, by + 3, 1, 5, K95_CZARNY);
        k_prost(bx + 5, by + 3, 1, 2, K95_CZARNY);
        k_prost(bx + 3, by + 5, 8, 2, K95_CZARNY);      /* przednie okienko */
        k_prost(bx + 3, by + 7, 1, 3, K95_CZARNY);
        k_prost(bx + 10, by + 7, 1, 3, K95_CZARNY);
        k_prost(bx + 3, by + 9, 8, 1, K95_CZARNY);
    }
}

static void narysuj_okno_95(struct okno *okno)
{
    int x = okno->x, y = okno->y;
    int w = okno->szerokosc, h = okno->wysokosc;
    int akt = (okno == aktywne_okno);
    char tytul[40];
    int maxc = (w - 68) / 8;
    int n = 0;

    k_prost(x, y, w, h, K95_TLO);
    k_ramka(x, y, w, h, 0);

    /* pasek tytulu */
    k_prost(x + 4, y + 4, w - 8, 18, akt ? K95_GRANAT : K95_CIEN);
    if (maxc > 38) maxc = 38;
    while (okno->tytul && okno->tytul[n] && n < maxc) {
        tytul[n] = okno->tytul[n];
        n++;
    }
    tytul[n] = 0;
    if (n > 0 && klip_przecina(x + 8, y + 8, n * 8 + 1, 10)) {
        rysuj_tekst_chicago(x + 8, y + 9, tytul, K95_BIALY);
        rysuj_tekst_chicago(x + 9, y + 9, tytul, K95_BIALY);     /* pogrubienie */
    }

    k_przycisk_okna(b95_x(okno, 1), y + B95_Y, 1);
    k_przycisk_okna(b95_x(okno, 2), y + B95_Y, okno->zmaksymalizowane ? 3 : 2);
    k_przycisk_okna(b95_x(okno, 0), y + B95_Y, 0);

    /* obszar roboczy: wklesla ramka i biale tlo */
    k_ramka(x + 6, y + 26, w - 12, h - 32, 1);
    k_prost(x + 8, y + 28, w - 16, h - 36, K95_BIALY);

    if (okno->rysuj_zawartosc && klip_przecina(x + 8, y + 30, w - 16, h - 38))
        okno->rysuj_zawartosc(x + 8, y + 30, w - 16, h - 38);
}

static int w_przycisku(const struct okno *okno, int x, int y, int i)
{
    int px;
    int py;
    if (tryb_klasyczny) {
        px = b95_x(okno, i);
        py = okno->y + B95_Y;
        return x >= px && x < px + B95_W && y >= py && y < py + B95_H;
    }
    px = okno->x + BTN_X(i);
    py = okno->y + BTN_Y;
    return x >= px && x < px + BTN_ROZMIAR && y >= py && y < py + BTN_ROZMIAR;
}

static void narysuj_okno_bez_odswiezania(struct okno *okno)
{
    if (!okno || !okno->otwarte || okno->zminimalizowane) return;
    if (!klip_przecina(okno->x, okno->y, okno->szerokosc, okno->wysokosc)) return;
    if (okno->pelnoekranowy) {
        if (okno->rysuj_zawartosc)
            okno->rysuj_zawartosc(okno->x, okno->y, okno->szerokosc, okno->wysokosc);
        return;
    }
    if (tryb_klasyczny) {
        narysuj_okno_95(okno);
        return;
    }
    {
        int x = okno->x, y = okno->y;
        int w = okno->szerokosc, h = okno->wysokosc;
        int akt = (okno == aktywne_okno);
        int r  = okno->zmaksymalizowane ? 0 : OKNO_PROMIEN;      /* zmaksymalizowane = ostre rogi */
        int rp = okno->zmaksymalizowane ? 0 : OKNO_PROMIEN - 2;  /* promien wewnetrzny */

        pas_zaokraglony(x, y, w, h, r, r, 0, -1);                       /* rozmycie calosci */
        pas_zaokraglony(x, y, w, h, r, r, KOLOR_RAMKI, 60);             /* ramka */
        pas_zaokraglony(x + 2, y + 2, w - 4, 20, rp, 0,
                        akt ? KOLOR_PASKA_AKTYWNE : KOLOR_PASKA, 85);   /* pasek tytulu */
#if OKNO_PODWOJNE_ROZMYCIE
        pas_zaokraglony(x + 2, y + 22, w - 4, h - 24, 0, rp, 0, -1);    /* rozmycie tresci */
#endif
        pas_zaokraglony(x + 2, y + 22, w - 4, h - 24, 0, rp, KOLOR_OKNA, 70);

        /* przyciski w stylu macOS (po lewej): czerwony, zolty, zielony */
        pas_zaokraglony(x + BTN_X(0), y + BTN_Y, BTN_ROZMIAR, BTN_ROZMIAR, 6, 6,
                        akt ? KOLOR_BTN_ZAMKNIJ : KOLOR_BTN_NIEAKTYW, 100);
        pas_zaokraglony(x + BTN_X(1), y + BTN_Y, BTN_ROZMIAR, BTN_ROZMIAR, 6, 6,
                        akt ? KOLOR_BTN_MINIM : KOLOR_BTN_NIEAKTYW, 100);
        pas_zaokraglony(x + BTN_X(2), y + BTN_Y, BTN_ROZMIAR, BTN_ROZMIAR, 6, 6,
                        akt ? KOLOR_BTN_MAKS : KOLOR_BTN_NIEAKTYW, 100);

        if (klip_przecina(x + TYTUL_X, y + 6, w - TYTUL_X, 16))
            rysuj_tekst_chicago(x + TYTUL_X, y + 8, okno->tytul, 0x00FFFFFF);
        if (okno->rysuj_zawartosc && klip_przecina(x + 8, y + 30, w - 16, h - 38))
            okno->rysuj_zawartosc(x + 8, y + 30, w - 16, h - 38);
    }
}

/* ====================================================================
 * Nakladki: ramka podgladu kafelka, menu kafelkowania, wybor okna
 * ==================================================================== */
static void kafel_prostokat(int strona, int *x, int *y, int *w, int *h)
{
    int granica = EKRAN_SZEROKOSC / 2;
    *x = strona == KAFEL_PRAWY ? granica : 0;
    *y = PASEK_GORNY_WYSOKOSC;
    *w = strona == KAFEL_CALY ? EKRAN_SZEROKOSC :
         (strona == KAFEL_PRAWY ? EKRAN_SZEROKOSC - granica : granica);
    *h = OKNA_DOL_MAKS - PASEK_GORNY_WYSOKOSC;
}

static const char *popup_napis(int i)
{
    if (popup_typ == POPUP_WYBOR) return popup_pozycje[i]->tytul;
    if (i == 0) return "Lewa polowa";
    if (i == 1) return "Prawa polowa";
    return (popup_okno && popup_okno->zmaksymalizowane) ? "Przywroc" : "Maksymalizuj";
}

static void rysuj_nakladki(void)
{
    uint32_t tlo = tryb_klasyczny ? K95_TLO : 0x001E293B;
    uint32_t tekst = tryb_klasyczny ? K95_CZARNY : 0x00FFFFFF;
    int nagl = popup_typ == POPUP_WYBOR ? POPUP_NAGL_H : 0;

    if (snap_cel) {
        int x, y, w, h;
        kafel_prostokat(snap_cel, &x, &y, &w, &h);
        k_prost(x, y, w, 3, KOLOR_PASKA_AKTYWNE);
        k_prost(x, y + h - 3, w, 3, KOLOR_PASKA_AKTYWNE);
        k_prost(x, y, 3, h, KOLOR_PASKA_AKTYWNE);
        k_prost(x + w - 3, y, 3, h, KOLOR_PASKA_AKTYWNE);
    }
    if (!popup_typ || !klip_przecina(popup_x, popup_y, POPUP_W, popup_h)) return;

    k_prost(popup_x, popup_y, POPUP_W, popup_h, tlo);
    if (tryb_klasyczny) k_ramka(popup_x, popup_y, POPUP_W, popup_h, 0);
    if (nagl)
        rysuj_tekst_chicago(popup_x + 10, popup_y + 8, "WYBIERZ OKNO:", tekst);
    for (int i = 0; i < popup_n; i++) {
        char buf[22];
        const char *s = popup_napis(i);
        int n = 0;
        while (s && s[n] && n < 20) { buf[n] = s[n]; n++; }
        buf[n] = 0;
        rysuj_tekst_chicago(popup_x + 12, popup_y + nagl + 4 + i * POPUP_POZ_H + 7, buf, tekst);
    }
}

static int okno_przenies_na_wierzch(struct okno *okno)
{
    int indeks;
    for (indeks = 0; indeks < liczba_okien; indeks++) {
        if (okno_z_listy(indeks) == okno) break;
    }
    if (indeks == liczba_okien) {
        if (!okna_zapewnij_miejsce()) return 0;
        okno_do_listy(liczba_okien++, okno);
        indeks = liczba_okien - 1;
    }
    for (; indeks < liczba_okien - 1; indeks++)
        okno_do_listy(indeks, okno_z_listy(indeks + 1));
    okno_do_listy(liczba_okien - 1, okno);
    aktywne_okno = okno;
    return 1;
}

/* tapeta + okna w prostokacie, BEZ docka */
static void odrysuj_okna_surowe(int x, int y, int szerokosc, int wysokosc,
                                const struct okno *pomin)
{
    odtworz_fragment_tla_bufor(x, y, szerokosc, wysokosc);
    klip_ustaw(x, y, szerokosc, wysokosc);
    for (int indeks = 0; indeks < liczba_okien; indeks++) {
        struct okno *okno = okno_z_listy(indeks);
        if (!okno || okno == pomin || !okno->otwarte || okno->zminimalizowane ||
            okno->x >= x + szerokosc ||
            okno->x + okno->szerokosc <= x || okno->y >= y + wysokosc ||
            okno->y + okno->wysokosc <= y) continue;
        narysuj_okno_bez_odswiezania(okno);
    }
    rysuj_nakladki();
    klip_wylacz();
}

/* Czysta scena (tapeta + okna) w pasie, w ktorym stoi dock (razem z miejscem
 * na powiekszone ikony). Dock rozmywa to, co ma pod soba, wiec zawsze
 * rysujemy go na swiezo odtworzonej scenie. */
void okno_odrysuj_dolny_pas(void)
{
    odrysuj_okna_surowe(0, DOCK_PAS_Y, EKRAN_SZEROKOSC, EKRAN_WYSOKOSC - DOCK_PAS_Y, 0);
}

/* tapeta + okna w prostokacie; jesli dotyka pasa docka, dock jest rysowany od nowa */
static void odrysuj_okna_w_obszarze(int x, int y, int szerokosc, int wysokosc,
                                    const struct okno *pomin)
{
    odrysuj_okna_surowe(x, y, szerokosc, wysokosc, pomin);
    if (y + wysokosc > DOCK_PAS_Y && y < EKRAN_WYSOKOSC) {
        odrysuj_okna_surowe(0, DOCK_PAS_Y, EKRAN_SZEROKOSC, EKRAN_WYSOKOSC - DOCK_PAS_Y, pomin);
        menu_start_rysuj_dock();
        odswiez_fragment_widoku(0, DOCK_PAS_Y, EKRAN_SZEROKOSC, EKRAN_WYSOKOSC - DOCK_PAS_Y);
    }
}

/* Czesciowe odswiezenie: tylko podany prostokat (pod gornym paskiem). */
static void odswiez_obszar(int x, int y, int w, int h)
{
    int x2 = x + w;
    int y2 = y + h;
    if (x < 0) x = 0;
    if (y < PASEK_GORNY_WYSOKOSC) y = PASEK_GORNY_WYSOKOSC;
    if (x2 > EKRAN_SZEROKOSC) x2 = EKRAN_SZEROKOSC;
    if (y2 > EKRAN_WYSOKOSC) y2 = EKRAN_WYSOKOSC;
    if (x2 <= x || y2 <= y) return;
    odrysuj_okna_w_obszarze(x, y, x2 - x, y2 - y, 0);
    odswiez_fragment_widoku(x, y, x2 - x, y2 - y);
}

static void odswiez_pasek(void)
{
    pasek_zadan_rysuj_ikony_minimalizowanych();
    narysuj_pasek_zadan();
}

static void okno_odrysuj_scene(int x1, int y1, int szerokosc1, int wysokosc1,
                               int x2, int y2, int szerokosc2, int wysokosc2)
{
    int lewy = x1 < x2 ? x1 : x2;
    int gora = y1 < y2 ? y1 : y2;
    int prawy1 = x1 + szerokosc1;
    int prawy2 = x2 + szerokosc2;
    int dol1 = y1 + wysokosc1;
    int dol2 = y2 + wysokosc2;
    int prawy;
    int dol;

    if (szerokosc1 <= 0 || wysokosc1 <= 0) {
        lewy = x2;
        gora = y2;
        prawy1 = x2 + szerokosc2;
        dol1 = y2 + wysokosc2;
        prawy2 = prawy1;
        dol2 = dol1;
    } else if (szerokosc2 <= 0 || wysokosc2 <= 0) {
        prawy2 = prawy1;
        dol2 = dol1;
    }
    prawy = prawy1 > prawy2 ? prawy1 : prawy2;
    dol = dol1 > dol2 ? dol1 : dol2;
    if (prawy <= lewy || dol <= gora) return;

    odrysuj_okna_w_obszarze(lewy, gora, prawy - lewy, dol - gora, 0);
    odswiez_fragment_widoku(lewy, gora, prawy - lewy, dol - gora);
}

void okno_odrysuj_wszystkie(void)
{
    klip_wylacz();
    for (int indeks = 0; indeks < liczba_okien; indeks++) {
        struct okno *okno = okno_z_listy(indeks);
        if (okno && okno->otwarte)
            odtworz_fragment_tla_bufor(okno->x, okno->y, okno->szerokosc, okno->wysokosc);
    }
    for (int indeks = 0; indeks < liczba_okien; indeks++) {
        struct okno *okno = okno_z_listy(indeks);
        if (okno && okno->otwarte && !okno->zminimalizowane)
            narysuj_okno_bez_odswiezania(okno);
    }
    rysuj_nakladki();
    pasek_zadan_rysuj_ikony_minimalizowanych();
    narysuj_pasek_zadan();      /* gorny pasek + dock (dock rozmywa scene pod soba) */
    odswiez_widok();
}


/* czysci cale tlo i rysuje wszystko od nowa (po zmianie geometrii okien) */
static void odswiez_caly_ekran(void)
{
    odtworz_fragment_tla_bufor(0, 0, EKRAN_SZEROKOSC, EKRAN_WYSOKOSC);
    okno_odrysuj_wszystkie();
}

static void popup_zamknij(void)
{
    if (!popup_typ) return;
    popup_typ = POPUP_BRAK;
    odswiez_obszar(popup_x, popup_y, POPUP_W, popup_h);
}

/* ustawia geometrie kafelka; okno przypiete liczy sie jako zmaksymalizowane,
 * wiec zielony przycisk przywraca poprzedni rozmiar */
static void kafel_ustaw(struct okno *okno, int strona)
{
    if (!okno->zmaksymalizowane) {
        okno->x_poprzednie = okno->x;
        okno->y_poprzednie = okno->y;
        okno->szerokosc_poprzednia = okno->szerokosc;
        okno->wysokosc_poprzednia = okno->wysokosc;
    }
    kafel_prostokat(strona, &okno->x, &okno->y, &okno->szerokosc, &okno->wysokosc);
    okno->zmaksymalizowane = 1;
}

static int split_wazny(void)
{
    struct okno *l = split_lewe, *p = split_prawe;
    return l && p && l != p &&
           l->otwarte && !l->zminimalizowane && l->zmaksymalizowane &&
           p->otwarte && !p->zminimalizowane && p->zmaksymalizowane &&
           l->x == 0 && l->szerokosc == split_x && p->x == split_x;
}

/* przypina okno do polowy i proponuje inne okna na druga polowe */
static void split_przypnij(struct okno *okno, int strona)
{
    int druga = strona == KAFEL_LEWY ? KAFEL_PRAWY : KAFEL_LEWY;
    int x, y, w, h;

    if (!okno || !okno->otwarte || okno->zminimalizowane || okno->pelnoekranowy) return;
    popup_typ = POPUP_BRAK;
    split_x = EKRAN_SZEROKOSC / 2;
    split_lewe = 0;
    split_prawe = 0;
    kafel_ustaw(okno, strona);
    okno_przenies_na_wierzch(okno);
    if (strona == KAFEL_LEWY) split_lewe = okno;
    else split_prawe = okno;

    popup_n = 0;
    for (int i = liczba_okien - 1; i >= 0 && popup_n < POPUP_MAKS_POZ; i--) {
        struct okno *o = okno_z_listy(i);
        if (o && o != okno && o->otwarte && !o->pelnoekranowy)
            popup_pozycje[popup_n++] = o;
    }
    if (popup_n > 0) {
        kafel_prostokat(druga, &x, &y, &w, &h);
        popup_typ = POPUP_WYBOR;
        popup_strona = druga;
        popup_h = POPUP_NAGL_H + popup_n * POPUP_POZ_H + 8;
        popup_x = x + (w - POPUP_W) / 2;
        popup_y = y + (h - popup_h) / 2;
    }
    pulp_zglosz_zmiane();
    odswiez_caly_ekran();
}

static void popup_otworz_menu(struct okno *okno)
{
    int bx = tryb_klasyczny ? b95_x(okno, 2) : okno->x + BTN_X(2);
    popup_typ = POPUP_MENU;
    popup_okno = okno;
    popup_n = 3;
    popup_h = popup_n * POPUP_POZ_H + 8;
    popup_x = bx - 8;
    popup_y = okno->y + 20;
    if (popup_x + POPUP_W > EKRAN_SZEROKOSC) popup_x = EKRAN_SZEROKOSC - POPUP_W;
    if (popup_x < 0) popup_x = 0;
    if (popup_y + popup_h > OKNA_DOL_MAKS) popup_y = OKNA_DOL_MAKS - popup_h;
    odswiez_obszar(popup_x, popup_y, POPUP_W, popup_h);
}

/* zwraca 1, gdy klikniecie zostalo obsluzone przez menu */
static int popup_klik(int x, int y)
{
    int typ = popup_typ;
    int gora = popup_y + (typ == POPUP_WYBOR ? POPUP_NAGL_H : 0) + 4;
    int i;

    if (x < popup_x || x >= popup_x + POPUP_W || y < popup_y || y >= popup_y + popup_h) {
        popup_zamknij();
        return 0;
    }
    if (y < gora) return 1;
    i = (y - gora) / POPUP_POZ_H;
    if (i >= popup_n) return 1;
    popup_zamknij();

    if (typ == POPUP_MENU) {
        struct okno *o = popup_okno;
        if (!o || !o->otwarte) return 1;
        if (i == 0) split_przypnij(o, KAFEL_LEWY);
        else if (i == 1) split_przypnij(o, KAFEL_PRAWY);
        else if (o->zmaksymalizowane) okno_przywroc_rozmiar(o);
        else okno_maksymalizuj(o);
    } else {
        struct okno *o = popup_pozycje[i];
        if (!o || !o->otwarte) return 1;
        o->zminimalizowane = 0;
        kafel_ustaw(o, popup_strona);
        okno_przenies_na_wierzch(o);
        if (popup_strona == KAFEL_LEWY) split_lewe = o;
        else split_prawe = o;
        pulp_zglosz_zmiane();
        odswiez_caly_ekran();
    }
    return 1;
}

void okno_ustaw_aktywne(struct okno *okno)
{
    if (okno && okno->otwarte) okno_przenies_na_wierzch(okno);
    else aktywne_okno = okno;
}

int okno_czy_aktywne(const struct okno *okno)
{
    return okno && okno == aktywne_okno && okno->otwarte && !okno->zminimalizowane;
}

/* wspolne zerowanie pol nowego okna */
static void okno_inicjuj(struct okno *okno, const char *tytul,
                         okno_rysuj_zawartosc rysuj_zawartosc)
{
    okno->tytul = tytul;
    okno->rysuj_zawartosc = rysuj_zawartosc;
    okno->obsluz_klik = 0;
    okno->obsluz_ruch = 0;
    okno->pole_tekstowe_enter = 0;
    okno->pole_tekstowe_wyjdz = 0;
    okno->pole_tekstowe_znak = 0;
    okno->otwarte = 1;
    okno->zminimalizowane = 0;
    okno->zmaksymalizowane = 0;
    okno->pelnoekranowy = 0;
    okno->w_polu_tekstowym = 0;
    okno->kursor_pozycja = 0;
    okno->zaznacz_poczatek = -1;
    okno->zaznacz_koniec = -1;
    okno->tekst_bufor = 0;
    okno->tekst_dlugosc = 0;
    okno->tekst_maks = 0;
}

void okno_stworz(struct okno *okno, int x, int y, int szerokosc, int wysokosc,
                 const char *tytul, okno_rysuj_zawartosc rysuj_zawartosc)
{
    popup_zamknij();
    /* okno nie moze zaczynac sie pod gornym paskiem ani zjechac pod dock */
    if (szerokosc > EKRAN_SZEROKOSC) szerokosc = EKRAN_SZEROKOSC;
    if (wysokosc > OKNA_DOL_MAKS - PASEK_GORNY_WYSOKOSC)
        wysokosc = OKNA_DOL_MAKS - PASEK_GORNY_WYSOKOSC;
    if (x + szerokosc > EKRAN_SZEROKOSC) x = EKRAN_SZEROKOSC - szerokosc;
    if (y + wysokosc > OKNA_DOL_MAKS) y = OKNA_DOL_MAKS - wysokosc;
    if (x < 0) x = 0;
    if (y < PASEK_GORNY_WYSOKOSC) y = PASEK_GORNY_WYSOKOSC;
    okno->x = x;
    okno->y = y;
    okno->szerokosc = szerokosc;
    okno->wysokosc = wysokosc;
    okno->x_poprzednie = x;
    okno->y_poprzednie = y;
    okno->szerokosc_poprzednia = szerokosc;
    okno->wysokosc_poprzednia = wysokosc;
    okno_inicjuj(okno, tytul, rysuj_zawartosc);
    if (!okno_przenies_na_wierzch(okno)) {
        okno->otwarte = 0;
        return;
    }
    pulp_zglosz_zmiane();
    odswiez_caly_ekran();   /* ta sama struktura mogla byc wczesniej gdzie indziej */
}

void okno_stworz_pelnoekranowy(struct okno *okno, const char *tytul, okno_rysuj_zawartosc rysuj_zawartosc)
{
    popup_zamknij();
    okno->x = 0;
    okno->y = PASEK_GORNY_WYSOKOSC;
    okno->szerokosc = EKRAN_SZEROKOSC;
    okno->wysokosc = OKNA_DOL_MAKS - PASEK_GORNY_WYSOKOSC;
    okno->x_poprzednie = 0;
    okno->y_poprzednie = PASEK_GORNY_WYSOKOSC;
    okno->szerokosc_poprzednia = EKRAN_SZEROKOSC;
    okno->wysokosc_poprzednia = OKNA_DOL_MAKS - PASEK_GORNY_WYSOKOSC;
    okno_inicjuj(okno, tytul, rysuj_zawartosc);
    okno->pelnoekranowy = 1;
    if (!okno_przenies_na_wierzch(okno)) {
        okno->otwarte = 0;
        return;
    }
    pulp_zglosz_zmiane();
    okno_odrysuj_wszystkie();
}

void okno_ustaw_obsluge_klikniecia(struct okno *okno, okno_obsluz_klik obsluz_klik)
{
    if (okno) okno->obsluz_klik = obsluz_klik;
}

void okno_ustaw_obsluge_ruchu(struct okno *okno, okno_obsluz_ruch_fn obsluz_ruch)
{
    if (okno) okno->obsluz_ruch = obsluz_ruch;
}

void okno_narysuj(struct okno *okno)
{
    if (!okno || !okno->otwarte) return;
    okno_odrysuj_wszystkie();
}

void okno_zamknij(struct okno *okno)
{
    if (!okno || !okno->otwarte) return;
    popup_zamknij();
    if (przeciaganie && aktywne_okno == okno) {
        okno_zakoncz_przeciaganie();
    }
    if (zmienianie_rozmiaru && aktywne_okno == okno) {
        zmienianie_rozmiaru = 0;
    }
    if (okno == split_lewe || okno == split_prawe) {
        przeciaganie_dzielnika = 0;
        split_lewe = 0;
        split_prawe = 0;
    }
    int zamkniety_x = okno->x;
    int zamkniety_y = okno->y;
    int zamkniety_szerokosc = okno->szerokosc;
    int zamkniety_wysokosc = okno->wysokosc;
    okno->otwarte = 0;
    pulp_zglosz_zmiane();
    for (int indeks = 0; indeks < liczba_okien; indeks++) {
        if (okno_z_listy(indeks) == okno) {
            for (int pozostale = indeks; pozostale < liczba_okien - 1; pozostale++)
                okno_do_listy(pozostale, okno_z_listy(pozostale + 1));
            okno_do_listy(--liczba_okien, 0);
            okna_zmniejsz_pamiec();
            break;
        }
    }
    odtworz_fragment_tla_bufor(zamkniety_x, zamkniety_y, zamkniety_szerokosc, zamkniety_wysokosc);
    if (aktywne_okno == okno) {
        aktywne_okno = 0;
        for (int i = liczba_okien - 1; i >= 0; i--) {
            struct okno *kandydat = okno_z_listy(i);
            if (kandydat && kandydat->otwarte && !kandydat->zminimalizowane && kandydat != okno) {
                aktywne_okno = kandydat;
                break;
            }
        }
    }
    okno_odrysuj_wszystkie();
}

static struct okno *okno_pod_punktem(int x, int y)
{
    for (int indeks = liczba_okien - 1; indeks >= 0; indeks--) {
        struct okno *kandydat = okno_z_listy(indeks);
        if (kandydat && kandydat->otwarte && !kandydat->zminimalizowane && x >= kandydat->x &&
            x < kandydat->x + kandydat->szerokosc && y >= kandydat->y &&
            y < kandydat->y + kandydat->wysokosc)
            return kandydat;
    }
    return 0;
}

int okno_obsluz_klikniecie(int x, int y)
{
    struct okno *trafione;
    /* dock / pasek zadan jest ponad oknami: klik w niego nie trafia w okno pod nim */
    if (menu_start_czy_w_docku(x, y)) {
        popup_zamknij();
        return 0;
    }
    if (popup_typ && popup_klik(x, y)) return 1;

    trafione = okno_pod_punktem(x, y);
    if (!trafione) {
        if (aktywne_okno && aktywne_okno->otwarte && aktywne_okno->w_polu_tekstowym) {
            okno_wyjdz_z_pola_tekstowego(aktywne_okno);
        }
        return 0;
    }

    /* zlapanie granicy split view (ponizej paskow tytulu, zeby nie zabrac przyciskow) */
    if (split_wazny() && (trafione == split_lewe || trafione == split_prawe) &&
        x >= split_x - SPLIT_UCHWYT && x <= split_x + SPLIT_UCHWYT &&
        y >= trafione->y + 24) {
        przeciaganie_dzielnika = 1;
        return 1;
    }

    if (trafione != aktywne_okno) {
        struct okno *poprzednie = aktywne_okno;
        struct okno *partner = 0;
        /* oba okna ze split view wychodza na wierzch razem */
        if (split_wazny()) {
            if (trafione == split_lewe) partner = split_prawe;
            else if (trafione == split_prawe) partner = split_lewe;
        }
        if (partner) okno_przenies_na_wierzch(partner);
        okno_przenies_na_wierzch(trafione);
        if (poprzednie && poprzednie != trafione && poprzednie->otwarte && !poprzednie->zminimalizowane)
            odswiez_obszar(poprzednie->x, poprzednie->y, poprzednie->szerokosc, poprzednie->wysokosc);
        if (partner)
            odswiez_obszar(partner->x, partner->y, partner->szerokosc, partner->wysokosc);
        odswiez_obszar(trafione->x, trafione->y, trafione->szerokosc, trafione->wysokosc);
        odswiez_pasek();
    }

    if (trafione->pelnoekranowy) {
        if (trafione->obsluz_klik) trafione->obsluz_klik(x - trafione->x, y - trafione->y);
        return 1;
    }

    if (w_przycisku(trafione, x, y, 0)) {          /* zamknij */
        okno_zamknij(trafione);
        return 1;
    }
    if (w_przycisku(trafione, x, y, 1)) {          /* minimalizuj */
        okno_zminimalizuj(trafione);
        return 1;
    }
    if (w_przycisku(trafione, x, y, 2)) {          /* powieksz / przywroc */
        if (trafione->zmaksymalizowane) okno_przywroc_rozmiar(trafione);
        else okno_maksymalizuj(trafione);
        return 1;
    }
    /* pasek tytulu: przeciaganie (takze przypietego okna - wtedy sie odepnie) */
    if (x >= trafione->x + 2 && x < trafione->x + trafione->szerokosc - 2 &&
        y >= trafione->y + 2 && y < trafione->y + 22) {
        aktywne_okno = trafione;
        przeciaganie = 1;
        przesuniecie_x = x - trafione->x;
        przesuniecie_y = y - trafione->y;
        start_x = trafione->x;
        start_y = trafione->y;
        return 1;
    }
    if (!trafione->zmaksymalizowane) {
        if (x >= trafione->x + trafione->szerokosc - 4 &&
            y >= trafione->y + trafione->wysokosc - 4) {
            aktywne_okno = trafione;
            zmienianie_rozmiaru = 1;
            kierunek_zmiany = 3;
            return 1;
        }
        if (x >= trafione->x + trafione->szerokosc - 4 &&
            y > trafione->y + 20 && y < trafione->y + trafione->wysokosc - 4) {
            aktywne_okno = trafione;
            zmienianie_rozmiaru = 1;
            kierunek_zmiany = 1;
            return 1;
        }
        if (y >= trafione->y + trafione->wysokosc - 4 &&
            x > trafione->x + 4 && x < trafione->x + trafione->szerokosc - 4) {
            aktywne_okno = trafione;
            zmienianie_rozmiaru = 1;
            kierunek_zmiany = 2;
            return 1;
        }
    }
    if (!trafione->zmaksymalizowane &&
        y >= trafione->y + 22 && y < trafione->y + trafione->wysokosc - 2 &&
        x >= trafione->x + 4 && x < trafione->x + trafione->szerokosc - 4 &&
        trafione->pole_tekstowe_enter) {
        okno_wejdz_do_pola_tekstowego(trafione);
        return 1;
    }
    if (trafione->obsluz_klik) trafione->obsluz_klik(x - trafione->x, y - trafione->y);
    return 1;
}
/* poziome kreski konturu: leza na gornej lub dolnej krawedzi */
static void ramka_kreski_poziome(int x, int y, int w)
{
    for (int i = 0; i < w; i += RAMKA_KRESKA) {
        int d = w - i < RAMKA_KRESKA ? w - i : RAMKA_KRESKA;
        uint32_t kolor = ((i / RAMKA_KRESKA) & 1) ? K95_BIALY : K95_CZARNY;
        k_prost(x + i, y, d, RAMKA_GRUBOSC, kolor);
    }
}

/* pionowe kreski konturu: leza na lewej lub prawej krawedzi */
static void ramka_kreski_pionowe(int x, int y, int h)
{
    for (int i = 0; i < h; i += RAMKA_KRESKA) {
        int d = h - i < RAMKA_KRESKA ? h - i : RAMKA_KRESKA;
        uint32_t kolor = ((i / RAMKA_KRESKA) & 1) ? K95_BIALY : K95_CZARNY;
        k_prost(x, y + i, RAMKA_GRUBOSC, d, kolor);
    }
}

/* rysuje przerywany kontur prostokata w buforze (bez odswiezania ekranu) */
static void ramka_rysuj_kontur(int x, int y, int w, int h)
{
    ramka_kreski_poziome(x, y, w);
    ramka_kreski_poziome(x, y + h - RAMKA_GRUBOSC, w);
    ramka_kreski_pionowe(x, y, h);
    ramka_kreski_pionowe(x + w - RAMKA_GRUBOSC, y, h);
}

/* odtwarza scene pod czterema paskami konturu; wnetrze zostaje nietkniete */
static void ramka_przywroc_tlo(int x, int y, int w, int h)
{
    int g = RAMKA_GRUBOSC;
    odrysuj_okna_w_obszarze(x, y, w, g, 0);
    odrysuj_okna_w_obszarze(x, y + h - g, w, g, 0);
    odrysuj_okna_w_obszarze(x, y + g, g, h - 2 * g, 0);
    odrysuj_okna_w_obszarze(x + w - g, y + g, g, h - 2 * g, 0);
    odswiez_fragment_widoku(x, y, w, h);
}

/* przesuwa kontur na nowe miejsce (lub zmienia podglad krawedzi) */
static void okno_przeciagnij_ramka(struct okno *okno, int nx, int ny, int cel)
{
    int w = okno->szerokosc;
    int h = okno->wysokosc;

    if (cel != snap_cel) {
        /* zmiana podgladu krawedzi: pelne odswiezenie kasuje stary kontur,
         * wiec kontur trzeba narysowac od nowa */
        snap_cel = cel;
        odswiez_obszar(0, PASEK_GORNY_WYSOKOSC, EKRAN_SZEROKOSC,
                       OKNA_DOL_MAKS - PASEK_GORNY_WYSOKOSC);
        ramka_aktywna = 1;
        ramka_x = nx;
        ramka_y = ny;
        ramka_w = w;
        ramka_h = h;
        ramka_rysuj_kontur(nx, ny, w, h);
        odswiez_fragment_widoku(nx, ny, w, h);
        return;
    }

    if (ramka_aktywna && nx == ramka_x && ny == ramka_y) return;

    if (ramka_aktywna)
        ramka_przywroc_tlo(ramka_x, ramka_y, ramka_w, ramka_h);

    ramka_aktywna = 1;
    ramka_x = nx;
    ramka_y = ny;
    ramka_w = w;
    ramka_h = h;
    ramka_rysuj_kontur(nx, ny, w, h);
    odswiez_fragment_widoku(nx, ny, w, h);
}

static void split_przesun_granice(int x)
{
    if (x < SPLIT_MIN_W) x = SPLIT_MIN_W;
    if (x > EKRAN_SZEROKOSC - SPLIT_MIN_W) x = EKRAN_SZEROKOSC - SPLIT_MIN_W;
    /* krok co 4 px: mniej przerysowan */
    if (x - split_x < 4 && split_x - x < 4) return;
    split_x = x;
    split_lewe->szerokosc = x;
    split_prawe->x = x;
    split_prawe->szerokosc = EKRAN_SZEROKOSC - x;
    odswiez_obszar(0, PASEK_GORNY_WYSOKOSC, EKRAN_SZEROKOSC,
                   OKNA_DOL_MAKS - PASEK_GORNY_WYSOKOSC);
}

void okno_obsluz_ruch(int x, int y)
{
    int nx;
    int ny;
    if (przeciaganie_dzielnika) {
        if (split_wazny()) split_przesun_granice(x);
        return;
    }
    if (!przeciaganie && !zmienianie_rozmiaru) {
        if (popup_typ == POPUP_MENU) {
            /* menu znika, gdy kursor odjedzie */
            if (x < popup_x - 16 || x > popup_x + POPUP_W + 16 ||
                y < popup_y - 24 || y > popup_y + popup_h + 16)
                popup_zamknij();
            return;
        }
        if (popup_typ == POPUP_WYBOR) return;
        if (aktywne_okno && aktywne_okno->otwarte && !aktywne_okno->zminimalizowane &&
            !aktywne_okno->pelnoekranowy && w_przycisku(aktywne_okno, x, y, 2) &&
            okno_pod_punktem(x, y) == aktywne_okno) {
            popup_otworz_menu(aktywne_okno);
            return;
        }
        if (aktywne_okno && aktywne_okno->otwarte && aktywne_okno->obsluz_ruch) {
            int wx = x - aktywne_okno->x;
            int wy = y - aktywne_okno->y;
            if (wx >= 4 && wx < aktywne_okno->szerokosc - 4 &&
                wy >= 22 && wy < aktywne_okno->wysokosc - 2) {
                aktywne_okno->obsluz_ruch(aktywne_okno, wx, wy);
            }
        }
        return;
    }
    if (!aktywne_okno || !aktywne_okno->otwarte || aktywne_okno->zminimalizowane) return;

    if (przeciaganie) {
        int cel = KAFEL_BRAK;

        if (aktywne_okno->zmaksymalizowane) {
            int dx = x - (aktywne_okno->x + przesuniecie_x);
            int dy = y - (aktywne_okno->y + przesuniecie_y);
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            if (dx + dy < PROG_ODPIECIA) return;
            /* odpiecie: wraca dawny rozmiar, okno laduje pod kursorem */
            aktywne_okno->szerokosc = aktywne_okno->szerokosc_poprzednia;
            aktywne_okno->wysokosc = aktywne_okno->wysokosc_poprzednia;
            aktywne_okno->zmaksymalizowane = 0;
            przesuniecie_x = aktywne_okno->szerokosc / 2;
            przesuniecie_y = 11;
            aktywne_okno->x = x - przesuniecie_x;
            aktywne_okno->y = y - przesuniecie_y;
            if (aktywne_okno->x < 0) aktywne_okno->x = 0;
            if (aktywne_okno->x + aktywne_okno->szerokosc > EKRAN_SZEROKOSC)
                aktywne_okno->x = EKRAN_SZEROKOSC - aktywne_okno->szerokosc;
            if (aktywne_okno->y + aktywne_okno->wysokosc > OKNA_DOL_MAKS)
                aktywne_okno->y = OKNA_DOL_MAKS - aktywne_okno->wysokosc;
            if (aktywne_okno->y < PASEK_GORNY_WYSOKOSC)
                aktywne_okno->y = PASEK_GORNY_WYSOKOSC;
            start_x = aktywne_okno->x;
            start_y = aktywne_okno->y;
            odswiez_caly_ekran();
        }

        if (x <= KRAWEDZ_LEWA) cel = KAFEL_LEWY;
        else if (x >= EKRAN_SZEROKOSC - KRAWEDZ_PRAWA) cel = KAFEL_PRAWY;
        else if (y <= PASEK_GORNY_WYSOKOSC + KRAWEDZ_GORA) cel = KAFEL_CALY;

        nx = x - przesuniecie_x;
        ny = y - przesuniecie_y;

        if (nx + aktywne_okno->szerokosc > EKRAN_SZEROKOSC)
            nx = EKRAN_SZEROKOSC - aktywne_okno->szerokosc;
        if (nx < 0) nx = 0;
        /* cale okno zatrzymuje sie na pasku zadan / docku */
        if (ny + aktywne_okno->wysokosc > OKNA_DOL_MAKS)
            ny = OKNA_DOL_MAKS - aktywne_okno->wysokosc;
        if (ny < PASEK_GORNY_WYSOKOSC) ny = PASEK_GORNY_WYSOKOSC;

        /* tryb klasyczny: okno stoi, po ekranie przesuwa sie tylko kontur */
        if (tryb_klasyczny) {
            okno_przeciagnij_ramka(aktywne_okno, nx, ny, cel);
            return;
        }

        if (nx == aktywne_okno->x && ny == aktywne_okno->y && cel == snap_cel) return;

        int stare_x = aktywne_okno->x;
        int stare_y = aktywne_okno->y;
        int szerokosc = aktywne_okno->szerokosc;
        int wysokosc = aktywne_okno->wysokosc;

        aktywne_okno->x = nx;
        aktywne_okno->y = ny;
        if (cel != snap_cel) {
            snap_cel = cel;
            odswiez_obszar(0, PASEK_GORNY_WYSOKOSC, EKRAN_SZEROKOSC,
                           OKNA_DOL_MAKS - PASEK_GORNY_WYSOKOSC);
        } else {
            okno_odrysuj_scene(stare_x, stare_y, szerokosc, wysokosc,
                               nx, ny, szerokosc, wysokosc);
        }
    }

    if (zmienianie_rozmiaru) {
        int stare_x = aktywne_okno->x;
        int stare_y = aktywne_okno->y;
        int stare_w = aktywne_okno->szerokosc;
        int stare_h = aktywne_okno->wysokosc;
        int nowy_w = stare_w;
        int nowy_h = stare_h;
        if (kierunek_zmiany & 1) nowy_w = x - aktywne_okno->x;
        if (kierunek_zmiany & 2) nowy_h = y - aktywne_okno->y;
        if (nowy_w < 100) nowy_w = 100;
        if (nowy_h < 100) nowy_h = 100;
        if (aktywne_okno->x + nowy_w > EKRAN_SZEROKOSC) nowy_w = EKRAN_SZEROKOSC - aktywne_okno->x;
        if (aktywne_okno->y + nowy_h > OKNA_DOL_MAKS) nowy_h = OKNA_DOL_MAKS - aktywne_okno->y;
        if (nowy_w == stare_w && nowy_h == stare_h) return;
        aktywne_okno->szerokosc = nowy_w;
        aktywne_okno->wysokosc = nowy_h;
        /* jedno przerysowanie sumy starego i nowego obszaru (dawniej dwa) */
        okno_odrysuj_scene(stare_x, stare_y, stare_w, stare_h, stare_x, stare_y, nowy_w, nowy_h);
    }
}

void okno_zakoncz_przeciaganie(void)
{
    int cel = snap_cel;
    int bylo_przeciaganie = przeciaganie;
    int ramka = ramka_aktywna;
    int rx = ramka_x;
    int ry = ramka_y;

    if (!przeciaganie && !zmienianie_rozmiaru && !przeciaganie_dzielnika) return;

    przeciaganie = 0;
    zmienianie_rozmiaru = 0;
    przeciaganie_dzielnika = 0;
    snap_cel = KAFEL_BRAK;
    ramka_aktywna = 0;

    if (!aktywne_okno || !aktywne_okno->otwarte) return;

    /* tryb klasyczny: dopiero po puszczeniu okno trafia pod kontur */
    if (bylo_przeciaganie && tryb_klasyczny && ramka && !cel) {
        aktywne_okno->x = rx;
        aktywne_okno->y = ry;
    }

    if (bylo_przeciaganie && cel && !aktywne_okno->pelnoekranowy) {
        /* "przywroc" ma wracac tam, skad zaczelismy ciagnac */
        aktywne_okno->x = start_x;
        aktywne_okno->y = start_y;
        if (cel != KAFEL_CALY) {
            split_przypnij(aktywne_okno, cel);   /* sam odswieza ekran */
            return;
        }
        okno_maksymalizuj(aktywne_okno);
    }
    odswiez_caly_ekran();
}

/* ====================================================================
 * Animacja (minimalizacja i przywracanie)
 *
 * Okno jest dzielone na poziome wiersze. Kazdy wiersz dostaje wlasna
 * pozycje i szerokosc, wyliczone z krzywej S laczacej oryginalne
 * krawedzie okna z waska "szyjka" nad ikona na docku. Dolna czesc okna
 * leci pierwsza i sie zweza, gorna rusza z opoznieniem, na koncu cala
 * zaslona zapada sie do szyjki.
 *
 * Zrodlem tresci jest migawka: ostatnia klatka okna (tapeta + okno),
 * zapisana tuz przed animacja. Dzieki temu efekt pokazuje to, co bylo
 * widoczne, a nie aktualny stan aplikacji.
 *
 * Srodek szyjki lezy na ikonie tego okna na docku (menu_start.c). Obliczenia
 * sa stalopozycyjne (bez float).
 *
 * W trybie klasycznym animacji nie ma (okno znika od razu).
 * ==================================================================== */

#define GENIE_FP 1024

/* Migawka: pelna klatka okna (tapeta + okno) zapisana przed animacja.
 * Rozmiar liczony z maksymalnej rozdzielczosci, zeby objac kazde okno.
 * Przy duzych oknach (wieksze niz bufor) animacja wraca do trybu bez migawki. */
#ifndef GENIE_MIGAWKA
#define GENIE_MIGAWKA 1
#endif
#ifndef GENIE_MIGAWKA_PIKSELE
#define GENIE_MIGAWKA_PIKSELE ((uint32_t)EKRAN_MAKS_SZEROKOSC * (uint32_t)EKRAN_MAKS_WYSOKOSC)
#endif

#if GENIE_MIGAWKA
#define GENIE_CZYTAJ_PIKSEL(x, y) (obraz[(uint32_t)(y) * EKRAN_SZEROKOSC + (uint32_t)(x)])
#define GENIE_PISZ_PIKSEL(x, y, c) rysuj_piksel((x), (y), (c))
static uint32_t genie_migawka[GENIE_MIGAWKA_PIKSELE];
#endif

struct genie {
    int sx, sy, sw, sh;     /* okno zrodlowe */
    int tl, tr, ty;         /* cel: lewa i prawa krawedz szyjki, srodek ikony na docku */
    int bx, by, bw, bh;     /* obszar zajety w poprzedniej klatce */
    int migawka;            /* 1 = uzywamy zdjecia okna */
    int top, wys;           /* biezaca klatka: gorna krawedz i wysokosc zaslony */
    int sq, c;              /* biezaca klatka: zwezenie i zapadanie (0..GENIE_FP) */
    int klatki;             /* liczba klatek tej animacji */
};

static void okno_genie_czekaj(void)
{
    int i;
    for (i = 0; i < GENIE_CZEKAJ; i++) {
        __asm__ volatile("nop");
    }
}

static int genie_min(int a, int b) { return a < b ? a : b; }
static int genie_max(int a, int b) { return a > b ? a : b; }

/* smoothstep: t i wynik w skali 0..GENIE_FP */
static int genie_gladko(int t)
{
    if (t < 0) t = 0;
    if (t > GENIE_FP) t = GENIE_FP;
    return t * t / GENIE_FP * (3 * GENIE_FP - 2 * t) / GENIE_FP;
}

/* mieszanie dwoch kolorow, t = 0..GENIE_FP (0 = a, GENIE_FP = b) */
static uint32_t genie_mieszaj(uint32_t a, uint32_t b, int t)
{
    if (t < 0) t = 0;
    if (t > GENIE_FP) t = GENIE_FP;
    uint32_t r  = (((a >> 16) & 255u) * (uint32_t)(GENIE_FP - t) + ((b >> 16) & 255u) * (uint32_t)t) / GENIE_FP;
    uint32_t g  = (((a >> 8) & 255u) * (uint32_t)(GENIE_FP - t) + ((b >> 8) & 255u) * (uint32_t)t) / GENIE_FP;
    uint32_t bl = ((a & 255u) * (uint32_t)(GENIE_FP - t) + (b & 255u) * (uint32_t)t) / GENIE_FP;
    return (r << 16) | (g << 8) | bl;
}

/*
 * Krawedzie zaslony dla wiersza o pozycji u (0 = gora okna, GENIE_FP = dol).
 * Wsp. 0 = oryginalne krawedzie, GENIE_FP = krawedzie szyjki.
 */
static void genie_krawedzie(const struct genie *g, int u, int *lx, int *rw)
{
    int gu = genie_gladko(u);
    int ksztalt = (gu * gu / GENIE_FP + gu) / 2;      /* im nizej, tym mocniej do szyjki */
    int wsp = ksztalt * g->sq / GENIE_FP;             /* rozwijanie sie lejka */
    wsp = wsp + (GENIE_FP - wsp) * g->c / GENIE_FP;   /* na koncu zapada sie cala zaslona */
    int l = g->sx + (g->tl - g->sx) * wsp / GENIE_FP;
    int r = (g->sx + g->sw) + (g->tr - (g->sx + g->sw)) * wsp / GENIE_FP;
    *lx = l;
    *rw = r - l;
    if (*rw < 1) *rw = 1;
}

/* odrysowuje tlo i inne okna w obszarze (z pominieciem animowanego okna) */
static void genie_odswiez_obszar(struct okno *okno, int x, int y, int w, int h, int dol,
                                 int pokaz)
{
    int x2 = x + w;
    int y2 = y + h;
    if (x < 0) x = 0;
    if (y < PASEK_GORNY_WYSOKOSC) y = PASEK_GORNY_WYSOKOSC;
    if (x2 > EKRAN_SZEROKOSC) x2 = EKRAN_SZEROKOSC;
    if (y2 > dol) y2 = dol;
    if (x2 <= x || y2 <= y) return;
    odrysuj_okna_w_obszarze(x, y, x2 - x, y2 - y, okno);
    if (pokaz) odswiez_fragment_widoku(x, y, x2 - x, y2 - y);
}

#if GENIE_MIGAWKA
/* Zapisuje ostatnia klatke okna (tapeta + okno) do migawki. Okno rysujemy
 * na swiezej tapecie, zeby nie zabrac pikseli okien lezacych pod spodem.
 * Zwraca 1 gdy sie udalo, 0 gdy okno nie miesci sie w buforze. */
static int genie_zrob_migawke(struct okno *okno, const struct genie *g)
{
    if ((uint32_t)g->sw * (uint32_t)g->sh > GENIE_MIGAWKA_PIKSELE) return 0;
    uint8_t zmin = okno->zminimalizowane;
    okno->zminimalizowane = 0;
    odtworz_fragment_tla_bufor(g->sx, g->sy, g->sw, g->sh);
    narysuj_okno_bez_odswiezania(okno);
    okno->zminimalizowane = zmin;
    for (int y = 0; y < g->sh; y++)
        for (int x = 0; x < g->sw; x++)
            genie_migawka[(uint32_t)y * (uint32_t)g->sw + (uint32_t)x] =
                (uint32_t)GENIE_CZYTAJ_PIKSEL(g->sx + x, g->sy + y);
    return 1;
}

/* jeden wiersz migawki (v) przeskalowany do przedzialu [lx, lx + rw) na wysokosci y */
static void genie_wiersz_migawka(const struct genie *g, int v, int y, int lx, int rw)
{
    const uint32_t *src = &genie_migawka[(uint32_t)v * (uint32_t)g->sw];
    for (int x = 0; x < rw; x++)
        GENIE_PISZ_PIKSEL(lx + x, y, src[(uint32_t)x * (uint32_t)g->sw / (uint32_t)rw]);
}
#else
static int genie_zrob_migawke(struct okno *okno, const struct genie *g)
{
    (void)okno;
    (void)g;
    return 0;
}
#endif

/*
 * Tryb strukturalny: jeden wiersz okna (v = wiersz zrodlowy) narysowany
 * na wysokosci y, w przedziale [lx, lx + rw). Rysuje to samo, co
 * narysuj_okno_bez_odswiezania, ale przeskalowane poziomo.
 */
static void genie_wiersz(const struct okno *okno, int v, int sw, int sh, int y, int lx, int rw)
{
    int sc = rw * GENIE_FP / sw;
    int r  = okno->zmaksymalizowane ? 0 : OKNO_PROMIEN;
    int rp = okno->zmaksymalizowane ? 0 : OKNO_PROMIEN - 2;
    int akt = (okno == aktywne_okno);
    int cin = 0;

    /* ramka z zaokraglonymi rogami */
    if (v < r) cin = inset_rogu(r, v);
    else if (v >= sh - r) cin = inset_rogu(r, sh - 1 - v);
    cin = cin * sc / GENIE_FP;
    wypelnij_pas(lx + cin, y, rw - 2 * cin, 1, KOLOR_RAMKI, 60);

    if (v >= 2 && v < sh - 2) {
        int bor = 2 * sc / GENIE_FP;
        int ci = 0;
        int alfa;
        uint32_t kolor;
        if (bor < 1) bor = 1;

        if (v < 22) {
            int i = v - 2;
            if (i < rp) ci = inset_rogu(rp, i);
            kolor = akt ? KOLOR_PASKA_AKTYWNE : KOLOR_PASKA;
            alfa = 85;
        } else {
            int j = (sh - 3) - v;
            if (j < rp) ci = inset_rogu(rp, j);
            kolor = KOLOR_OKNA;
            alfa = 70;
        }
        ci = ci * sc / GENIE_FP;
        /* w szyjce zaslona robi sie ciemniejsza, co daje wrazenie glebi */
        kolor = genie_mieszaj(kolor, 0x00000000, (GENIE_FP - sc) / 6);
        wypelnij_pas(lx + bor + ci, y, rw - 2 * (bor + ci), 1, kolor, alfa);
    }

    /* przyciski czerwony / zolty / zielony */
    if (v >= BTN_Y && v < BTN_Y + BTN_ROZMIAR) {
        int i = v - BTN_Y;
        int ri = i < BTN_ROZMIAR / 2 ? i : BTN_ROZMIAR - 1 - i;
        int in = inset_rogu(BTN_ROZMIAR / 2, ri);
        static const uint32_t kol[3] = { KOLOR_BTN_ZAMKNIJ, KOLOR_BTN_MINIM, KOLOR_BTN_MAKS };
        for (int b = 0; b < 3; b++) {
            int bx = lx + (BTN_X(b) + in) * sc / GENIE_FP;
            int bw = (BTN_ROZMIAR - 2 * in) * sc / GENIE_FP;
            if (bw >= 1)
                wypelnij_pas(bx, y, bw, 1, akt ? kol[b] : KOLOR_BTN_NIEAKTYW, 100);
        }
    }
}

static void genie_klatka(struct okno *okno, struct genie *g, int k)
{
    int p = k * GENIE_FP / g->klatki;
    int a = genie_gladko(p * 10 / 6);                       /* dol leci pierwszy (0..60% czasu) */
    int pt = genie_gladko((p - 358) * GENIE_FP / 666);      /* gora startuje z opoznieniem */
    int dolne = g->sy + g->sh;
    int top = g->sy + (g->ty - g->sy) * pt / GENIE_FP;
    int bot = dolne + (g->ty - dolne) * a / GENIE_FP;
    if (bot < top) bot = top;

    g->sq = a;
    g->c = genie_gladko((p - 512) * 2);                     /* zapadanie w drugiej polowie */
    g->top = top;
    g->wys = bot - top;

    /* nowy obszar zajmowany przez zaslone */
    int nx = genie_min(g->sx, g->tl);
    int nr = genie_max(g->sx + g->sw, g->tr);
    int nw = nr - nx;
    int nh = g->wys;

    /* suma poprzedniego i nowego obszaru: tyle trzeba odswiezyc */
    int ux = genie_min(g->bx, nx);
    int uy = genie_min(g->by, top);
    int ux2 = genie_max(g->bx + g->bw, nr);
    int uy2 = genie_max(g->by + g->bh, top + nh);
    genie_odswiez_obszar(okno, ux, uy, ux2 - ux, uy2 - uy, EKRAN_WYSOKOSC, 0);

    if (nh > 0) {
        for (int i = 0; i < nh; i++) {
            int den = nh > 1 ? nh - 1 : 1;
            int v = i * (g->sh - 1) / den;
            int u = i * GENIE_FP / den;
            int lx, rw;
            genie_krawedzie(g, u, &lx, &rw);
            if (g->migawka) {
#if GENIE_MIGAWKA
                genie_wiersz_migawka(g, v, top + i, lx, rw);
#endif
            } else {
                genie_wiersz(okno, v, g->sw, g->sh, top + i, lx, rw);
            }
        }
        /* tytul tylko gdy zaslona jest jeszcze prawie nieodksztalcona (bez migawki,
         * bo migawka ma tytul juz w sobie) */
        if (!g->migawka && nh * 10 >= g->sh * 9) {
            int lx, rw;
            int yt = top + 8 * (nh - 1) / (g->sh - 1);
            genie_krawedzie(g, 8 * GENIE_FP / (g->sh - 1), &lx, &rw);
            if (rw * GENIE_FP / g->sw >= 940)
                rysuj_tekst_chicago(lx + TYTUL_X, yt, okno->tytul, 0x00FFFFFF);
        }
    }

    odswiez_fragment_widoku(genie_max(ux, 0), genie_max(uy, 0),
                            genie_min(ux2, EKRAN_SZEROKOSC) - genie_max(ux, 0),
                            genie_min(uy2, EKRAN_WYSOKOSC) - genie_max(uy, 0));

    g->bx = nx;
    g->by = top;
    g->bw = nw;
    g->bh = nh;
}

/* Ustawia szyjke lejka nad ikona okna na docku. Gdy okno nie ma slotu
 * (np. tryb klasyczny), szyjka zostaje w srodku okna jak dawniej. */
static void genie_ustaw_cel(struct genie *g, const struct okno *okno)
{
    int cx;
    if (!menu_start_srodek_ikony_docka(okno, &cx))
        cx = g->sx + g->sw / 2;
    g->tl = cx - GENIE_ICON_W / 2;
    g->tr = g->tl + GENIE_ICON_W;
    g->ty = DOCK_IKONA_SRODEK_Y;
}

/*
 * odwrotnie = 0: minimalizacja (okno zwija sie do docka)
 * odwrotnie = 1: przywracanie  (okno wylania sie z docka)
 */
static void okno_genie_animuj(struct okno *okno, int odwrotnie)
{
    struct genie g;
    g.sx = okno->x;
    g.sy = okno->y;
    g.sw = okno->szerokosc;
    g.sh = okno->wysokosc;
    genie_ustaw_cel(&g, okno);
    g.bx = g.sx;
    g.by = g.sy;
    g.bw = g.sw;
    g.bh = g.sh;
    g.top = g.sy;
    g.wys = g.sh;
    g.sq = 0;
    g.c = 0;
    if (g.sw < 2 || g.sh < 4) return;
    g.migawka = genie_zrob_migawke(okno, &g);

    /* ile okien lezy pod animowanym oknem (kazde trzeba przerysowac w kazdej klatce) */
    int warstwy = 0;
    for (int i = 0; i < liczba_okien; i++) {
        struct okno *inne = okno_z_listy(i);
        if (!inne || inne == okno || !inne->otwarte || inne->zminimalizowane) continue;
        if (inne->x >= g.sx + g.sw || inne->x + inne->szerokosc <= g.sx ||
            inne->y >= g.sy + g.sh || inne->y + inne->wysokosc <= g.sy) continue;
        warstwy++;
    }
    g.klatki = GENIE_KLATKI;
    if (warstwy > 5) g.klatki = GENIE_KLATKI / 2;
    else if (warstwy > 2) g.klatki = GENIE_KLATKI * 2 / 3;
    if (g.klatki < 8) g.klatki = 8;

    if (!odwrotnie) {
        for (int k = 1; k <= g.klatki; k++) {
            genie_klatka(okno, &g, k);
            okno_genie_czekaj();
        }
    } else {
        for (int k = g.klatki - 1; k >= 1; k--) {
            genie_klatka(okno, &g, k);
            okno_genie_czekaj();
        }
    }

    /* sprzatanie po ostatniej klatce */
    genie_odswiez_obszar(okno, g.bx, g.by, g.bw, g.bh, EKRAN_WYSOKOSC, 1);
}

void okno_zminimalizuj(struct okno *okno)
{
    if (!okno || !okno->otwarte || okno->zminimalizowane) return;
    if (okno->pelnoekranowy) return;
    popup_zamknij();

    if (!tryb_klasyczny) okno_genie_animuj(okno, 0);

    int zamkniety_x = okno->x;
    int zamkniety_y = okno->y;
    int zamkniety_szerokosc = okno->szerokosc;
    int zamkniety_wysokosc = okno->wysokosc;
    okno->zminimalizowane = 1;
    if (aktywne_okno == okno) {
        aktywne_okno = 0;
        for (int i = liczba_okien - 1; i >= 0; i--) {
            struct okno *kandydat = okno_z_listy(i);
            if (kandydat && kandydat->otwarte && !kandydat->zminimalizowane && kandydat != okno) {
                aktywne_okno = kandydat;
                break;
            }
        }
    }
    odtworz_fragment_tla_bufor(zamkniety_x, zamkniety_y, zamkniety_szerokosc, zamkniety_wysokosc);
    pulp_zglosz_zmiane();
    okno_odrysuj_wszystkie();
}

void okno_przywroc(struct okno *okno)
{
    if (!okno || !okno->otwarte || !okno->zminimalizowane) return;
    popup_zamknij();

    if (!tryb_klasyczny) okno_genie_animuj(okno, 1);

    okno->zminimalizowane = 0;
    okno_przenies_na_wierzch(okno);
    pulp_zglosz_zmiane();
    okno_odrysuj_wszystkie();
}

void okno_maksymalizuj(struct okno *okno)
{
    if (!okno || !okno->otwarte || okno->zminimalizowane || okno->zmaksymalizowane) return;
    if (okno->pelnoekranowy) return;
    kafel_ustaw(okno, KAFEL_CALY);
    okno_przenies_na_wierzch(okno);
    pulp_zglosz_zmiane();
    okno_odrysuj_wszystkie();
}

void okno_przywroc_rozmiar(struct okno *okno)
{
    if (!okno || !okno->otwarte || !okno->zmaksymalizowane) return;
    int stare_x = okno->x;
    int stare_y = okno->y;
    int stare_w = okno->szerokosc;
    int stare_h = okno->wysokosc;
    okno->x = okno->x_poprzednie;
    okno->y = okno->y_poprzednie;
    okno->szerokosc = okno->szerokosc_poprzednia;
    okno->wysokosc = okno->wysokosc_poprzednia;
    okno->zmaksymalizowane = 0;
    odtworz_fragment_tla_bufor(stare_x, stare_y, stare_w, stare_h);
    okno_przenies_na_wierzch(okno);
    pulp_zglosz_zmiane();
    okno_odrysuj_wszystkie();
}

/* Po przelaczeniu trybu (nowoczesny <-> klasyczny) zmienia sie dolna granica
 * okien (dock vs pasek zadan). Przypiete i pelnoekranowe okna dostaja nowa
 * wysokosc, a pozostale sa podciagane tak, by nie lezaly pod dolnym paskiem. */
void okno_dopasuj_do_trybu(void)
{
    int maks_h = OKNA_DOL_MAKS - PASEK_GORNY_WYSOKOSC;
    popup_typ = POPUP_BRAK;
    snap_cel = KAFEL_BRAK;
    ramka_aktywna = 0;
    for (int i = 0; i < liczba_okien; i++) {
        struct okno *o = okno_z_listy(i);
        if (!o || !o->otwarte) continue;
        if (o->zmaksymalizowane || o->pelnoekranowy) {
            /* x i szerokosc zostaja, zeby polowki split view sie nie rozpadly */
            o->y = PASEK_GORNY_WYSOKOSC;
            o->wysokosc = maks_h;
        } else {
            if (o->wysokosc > maks_h) o->wysokosc = maks_h;
            if (o->y + o->wysokosc > OKNA_DOL_MAKS) o->y = OKNA_DOL_MAKS - o->wysokosc;
            if (o->y < PASEK_GORNY_WYSOKOSC) o->y = PASEK_GORNY_WYSOKOSC;
        }
        if (o->wysokosc_poprzednia > maks_h) o->wysokosc_poprzednia = maks_h;
        if (o->y_poprzednie + o->wysokosc_poprzednia > OKNA_DOL_MAKS)
            o->y_poprzednie = OKNA_DOL_MAKS - o->wysokosc_poprzednia;
        if (o->y_poprzednie < PASEK_GORNY_WYSOKOSC) o->y_poprzednie = PASEK_GORNY_WYSOKOSC;
    }
}

int okno_czy_zminimalizowane(const struct okno *okno)
{
    return okno && okno->zminimalizowane;
}

int okno_czy_zmaksymalizowane(const struct okno *okno)
{
    return okno && okno->zmaksymalizowane;
}

void okno_ustaw_pole_tekstowe_enter(struct okno *okno, okno_pole_tekstowe fn)
{
    if (okno) okno->pole_tekstowe_enter = fn;
}

void okno_ustaw_pole_tekstowe_wyjdz(struct okno *okno, okno_pole_tekstowe fn)
{
    if (okno) okno->pole_tekstowe_wyjdz = fn;
}

void okno_ustaw_pole_tekstowe_znak(struct okno *okno, okno_pole_tekstowe_znak fn)
{
    if (okno) okno->pole_tekstowe_znak = fn;
}

void okno_wejdz_do_pola_tekstowego(struct okno *okno)
{
    if (!okno || !okno->otwarte || okno->w_polu_tekstowym) return;
    okno->w_polu_tekstowym = 1;
    okno->kursor_pozycja = 0;
    okno->zaznacz_poczatek = -1;
    okno->zaznacz_koniec = -1;
    if (okno->pole_tekstowe_enter) okno->pole_tekstowe_enter(okno);
}

void okno_wyjdz_z_pola_tekstowego(struct okno *okno)
{
    if (!okno || !okno->otwarte || !okno->w_polu_tekstowym) return;
    okno->w_polu_tekstowym = 0;
    okno->kursor_pozycja = 0;
    okno->zaznacz_poczatek = -1;
    okno->zaznacz_koniec = -1;
    if (okno->pole_tekstowe_wyjdz) okno->pole_tekstowe_wyjdz(okno);
}

int okno_czy_w_polu_tekstowym(const struct okno *okno)
{
    return okno && okno->w_polu_tekstowym;
}

int okno_pobierz_kursor(const struct okno *okno)
{
    return okno ? okno->kursor_pozycja : 0;
}

void okno_ustaw_kursor(struct okno *okno, int pozycja)
{
    if (okno) okno->kursor_pozycja = pozycja;
}

void okno_zaznacz_tekst(struct okno *okno, int poczatek, int koniec)
{
    if (!okno) return;
    okno->zaznacz_poczatek = poczatek;
    okno->zaznacz_koniec = koniec;
}

void okno_pobierz_zaznaczenie(const struct okno *okno, int *poczatek, int *koniec)
{
    if (!okno) return;
    if (poczatek) *poczatek = okno->zaznacz_poczatek;
    if (koniec) *koniec = okno->zaznacz_koniec;
}

int okno_skopiuj_zaznaczenie(struct okno *okno)
{
    if (!okno || !okno->tekst_bufor) return 0;
    int poczatek = okno->zaznacz_poczatek;
    int koniec = okno->zaznacz_koniec;
    if (poczatek < 0 || koniec < 0 || poczatek >= koniec) return 0;
    if (poczatek >= okno->tekst_dlugosc) return 0;
    if (koniec > okno->tekst_dlugosc) koniec = okno->tekst_dlugosc;
    int dlugosc = koniec - poczatek;
    if (dlugosc > 511) dlugosc = 511;
    for (int i = 0; i < dlugosc; i++) schowek[i] = okno->tekst_bufor[poczatek + i];
    schowek[dlugosc] = 0;
    schowek_dlugosc = dlugosc;
    return 1;
}

int okno_wklej_schowek(struct okno *okno)
{
    if (!okno || !okno->tekst_bufor || schowek_dlugosc <= 0) return 0;
    int pozycja = okno->kursor_pozycja;
    if (pozycja < 0) pozycja = 0;
    if (pozycja > okno->tekst_dlugosc) pozycja = okno->tekst_dlugosc;
    int dostepne = okno->tekst_maks - okno->tekst_dlugosc;
    if (dostepne <= 0) return 0;
    int wstaw = schowek_dlugosc;
    if (wstaw > dostepne) wstaw = dostepne;
    for (int i = okno->tekst_dlugosc; i >= pozycja; i--) {
        okno->tekst_bufor[i + wstaw] = okno->tekst_bufor[i];
    }
    for (int i = 0; i < wstaw; i++) {
        okno->tekst_bufor[pozycja + i] = schowek[i];
    }
    okno->tekst_dlugosc += wstaw;
    okno->tekst_bufor[okno->tekst_dlugosc] = 0;
    okno->kursor_pozycja = pozycja + wstaw;
    return 1;
}

void okno_ustaw_bufor_tekstu(struct okno *okno, char *bufor, int dlugosc, int maks)
{
    if (!okno) return;
    okno->tekst_bufor = bufor;
    okno->tekst_dlugosc = dlugosc;
    okno->tekst_maks = maks;
}

void okno_pobierz_bufor_tekstu(struct okno *okno, char **bufor, int *dlugosc)
{
    if (!okno) return;
    if (bufor) *bufor = okno->tekst_bufor;
    if (dlugosc) *dlugosc = okno->tekst_dlugosc;
}

int okno_liczba_okien(void)
{
    return liczba_okien;
}

struct okno *okno_pobierz_okno(int indeks)
{
    if (indeks >= 0 && indeks < liczba_okien) return okno_z_listy(indeks);
    return 0;
}