/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/apps/kalkulator.h>
#include <drivers/input/keyboard.h>
#include <graphics/czcionka.h>
#include <graphics/okno.h>
#include <graphics/rysowanie.h>
#include <kernel/core/proces.h>

/* ---- wymiary okna i obszaru tresci ----
 * okno_rysuj_zawartosc dostaje wspolrzedne (x + 8, y + 30), patrz okno.c */
#define KALK_SZEROKOSC      320
#define KALK_WYSOKOSC       420
#define KALK_OFS_X          8
#define KALK_OFS_Y          30
#define KALK_TRESC_W        304
#define KALK_TRESC_H        382

/* ---- wyswietlacz ---- */
#define KALK_WYS_X          12
#define KALK_WYS_Y          10
#define KALK_WYS_W          280
#define KALK_WYS_H          48

/* ---- siatka przyciskow (wspolrzedne wzgledem tresci) ---- */
#define KALK_SIATKA_X0      12
#define KALK_SIATKA_Y0      70
#define KALK_KOM_W          64
#define KALK_KOM_H          50
#define KALK_ODSTEP         8

#define KALK_ZNAK_W         8
#define KALK_ZNAK_H         8

#define KALK_MAKS_CYFR      12
#define KALK_MAKS_WPIS      24

/* ---- kolory ---- */
#define KALK_TLO            0x001E293B
#define KALK_TLO_WYS        0x000F172A
#define KALK_TEKST_WYS      0x00F8FAFC
#define KALK_TEKST_BLAD     0x00F87171
#define KALK_TEKST_OPER     0x00FACC15
#define KALK_KOL_CYFRA      0x00334155
#define KALK_KOL_FUNKCJA    0x00475569
#define KALK_KOL_OPERATOR   0x00F59E0B
#define KALK_KOL_TEKST      0x00FFFFFF
#define KALK_KOL_IKONA      0x00FACC15

struct okno okno_kalkulator;
uint8_t kalkulator_otwarty;

/* ====================================================================
 * Przyciski
 * kod: znak, ktorym przycisk jest obslugiwany ('\b' = DEL)
 * ==================================================================== */
struct kalk_przycisk {
    const char *etykieta;
    char kod;
    uint8_t kol;
    uint8_t wier;
    uint8_t szer;
    uint8_t wys;
};

static const struct kalk_przycisk kalk_przyciski[] = {
    {"C",   'C',  0, 0, 1, 1},
    {"DEL", '\b', 1, 0, 1, 1},
    {"/",   '/',  2, 0, 1, 1},
    {"*",   '*',  3, 0, 1, 1},
    {"7",   '7',  0, 1, 1, 1},
    {"8",   '8',  1, 1, 1, 1},
    {"9",   '9',  2, 1, 1, 1},
    {"-",   '-',  3, 1, 1, 1},
    {"4",   '4',  0, 2, 1, 1},
    {"5",   '5',  1, 2, 1, 1},
    {"6",   '6',  2, 2, 1, 1},
    {"+",   '+',  3, 2, 1, 1},
    {"1",   '1',  0, 3, 1, 1},
    {"2",   '2',  1, 3, 1, 1},
    {"3",   '3',  2, 3, 1, 1},
    {"=",   '=',  3, 3, 1, 2},
    {"0",   '0',  0, 4, 2, 1},
    {".",   '.',  2, 4, 1, 1},
};

#define KALK_LICZBA_PRZYCISKOW (sizeof(kalk_przyciski) / sizeof(kalk_przyciski[0]))

static const uint8_t ikona_kalkulatora[12][12] = {
    {0,0,0,0,0,0,0,0,0,0,0,0},
    {0,0,1,1,1,1,1,1,0,0,0,0},
    {0,1,1,0,0,0,0,1,1,0,0,0},
    {1,1,0,0,0,0,0,0,1,1,0,0},
    {1,0,0,0,0,0,0,0,0,1,1,0},
    {1,0,0,0,0,1,1,0,0,0,1,1},
    {1,0,0,0,1,1,0,0,0,0,0,1},
    {1,0,0,1,1,0,0,0,0,0,0,1},
    {0,1,1,0,0,0,0,0,0,0,1,0},
    {0,0,1,1,1,1,1,1,1,1,0,0},
    {0,0,0,0,0,0,0,0,0,0,0,0},
    {0,0,0,0,0,0,0,0,0,0,0,0}
};

/* ====================================================================
 * Stan kalkulatora
 * ==================================================================== */
static char wpis[KALK_MAKS_WPIS];   /* to, co widac na wyswietlaczu */
static uint8_t nowy_wpis;            /* nastepna cyfra zaczyna nowa liczbe */
static uint8_t blad;                 /* dzielenie przez zero / przepelnienie */
static double akumulator;            /* lewy argument biezacej operacji */
static char operacja;                /* 0 = brak, albo + - * / */

/* ====================================================================
 * Male narzedzia
 * ==================================================================== */
static int kalk_dlugosc(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void kalk_kopiuj(char *dst, const char *src)
{
    int i = 0;
    while (src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

/* Parsuje tekst z wyswietlacza (opcjonalny minus, kropka dziesietna). */
static double kalk_parsuj(const char *s)
{
    double v = 0;
    double mnoznik = 0.1;
    int ujemna = 0;
    int po_kropce = 0;

    if (*s == '-') {
        ujemna = 1;
        s++;
    }
    for (; *s; s++) {
        if (*s == '.') {
            po_kropce = 1;
            continue;
        }
        if (*s < '0' || *s > '9') continue;
        if (!po_kropce) {
            v = v * 10 + (*s - '0');
        } else {
            v += (*s - '0') * mnoznik;
            mnoznik *= 0.1;
        }
    }
    return ujemna ? -v : v;
}

static const double kalk_pot10[16] = {
    1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7,
    1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15
};

/*
 * Formatuje liczbe do buf (do 17 znakow + 0). Zaokragla do 6 miejsc
 * po przecinku, obcina zera na koncu. Bez dzielenia 64-bitowego:
 * cyfry wyciagamy odejmowaniem potęg dziesieci w double.
 * Zwraca 0, gdy liczba jest poza zakresem (wtedy buf nie jest ruszany).
 */
static int kalk_formatuj(double v, char *buf)
{
    int cyfry[16];
    int ujemna = 0;
    int niezerowa = 0;
    int start = 0;
    int ostatnia = 9;
    int i = 0;
    double r;

    if (v != v) return 0;                       /* NaN */
    if (v >= 999999999.0 || v <= -999999999.0) return 0;
    if (v < 0) {
        ujemna = 1;
        v = -v;
    }

    /* indeksy 0..9 = czesc calkowita, 10..15 = ulamek */
    r = v * 1000000.0 + 0.5;
    for (int p = 15; p >= 0; p--) {
        int c = 0;
        while (r >= kalk_pot10[p] && c < 9) {
            r -= kalk_pot10[p];
            c++;
        }
        cyfry[15 - p] = c;
    }

    for (int k = 0; k < 16; k++)
        if (cyfry[k] != 0) niezerowa = 1;

    while (start < 9 && cyfry[start] == 0) start++;

    ostatnia = 15;
    while (ostatnia >= 10 && cyfry[ostatnia] == 0) ostatnia--;

    if (ujemna && niezerowa) buf[i++] = '-';
    for (int k = start; k <= 9; k++) buf[i++] = (char)('0' + cyfry[k]);
    if (ostatnia >= 10) {
        buf[i++] = '.';
        for (int k = 10; k <= ostatnia; k++) buf[i++] = (char)('0' + cyfry[k]);
    }
    buf[i] = 0;
    return 1;
}

static int kalk_wykonaj(double a, char op, double b, double *wynik)
{
    switch (op) {
    case '+': *wynik = a + b; return 1;
    case '-': *wynik = a - b; return 1;
    case '*': *wynik = a * b; return 1;
    case '/':
        if (b == 0) return 0;
        *wynik = a / b;
        return 1;
    default:
        *wynik = b;
        return 1;
    }
}

/* ====================================================================
 * Stan i przejscia
 * ==================================================================== */
static void kalk_ustaw_blad(void)
{
    kalk_kopiuj(wpis, "BLAD");
    blad = 1;
    nowy_wpis = 1;
    operacja = 0;
    akumulator = 0;
}

static void kalk_wyczysc(void)
{
    kalk_kopiuj(wpis, "0");
    blad = 0;
    nowy_wpis = 1;
    operacja = 0;
    akumulator = 0;
}

/* Pokazuje liczbe na wyswietlaczu i ustawia flage "nowy wpis". */
static void kalk_pokaz_liczbe(double v)
{
    if (!kalk_formatuj(v, wpis)) {
        kalk_ustaw_blad();
        return;
    }
    nowy_wpis = 1;
}

/* Wartosc, ktora bierze udzial w operacji: po wyniku bierzemy dokladna
 * akumulator, a nie zaokraglony tekst z wyswietlacza. */
static double kalk_biezaca_wartosc(void)
{
    return nowy_wpis ? akumulator : kalk_parsuj(wpis);
}

static void kalk_cyfra(char c)
{
    int dl;
    if (nowy_wpis) {
        wpis[0] = 0;
        nowy_wpis = 0;
    }
    dl = kalk_dlugosc(wpis);
    if (dl == 1 && wpis[0] == '0') {
        wpis[0] = c;
        wpis[1] = 0;
        return;
    }
    if (dl >= KALK_MAKS_CYFR) return;
    wpis[dl] = c;
    wpis[dl + 1] = 0;
}

static void kalk_kropka(void)
{
    int dl;
    if (nowy_wpis) {
        kalk_kopiuj(wpis, "0");
        nowy_wpis = 0;
    }
    dl = kalk_dlugosc(wpis);
    for (int i = 0; i < dl; i++)
        if (wpis[i] == '.') return;
    if (dl >= KALK_MAKS_CYFR) return;
    wpis[dl] = '.';
    wpis[dl + 1] = 0;
}

static void kalk_cofnij(void)
{
    int dl;
    if (nowy_wpis) return;
    dl = kalk_dlugosc(wpis);
    if (dl <= 1) {
        kalk_kopiuj(wpis, "0");
        return;
    }
    wpis[dl - 1] = 0;
    if (kalk_dlugosc(wpis) == 1 && wpis[0] == '-')
        kalk_kopiuj(wpis, "0");
}

static void kalk_operator(char op)
{
    double v;
    if (blad) return;

    v = kalk_biezaca_wartosc();
    if (operacja && !nowy_wpis) {
        /* mamy oczekujaca operacje i nowa liczbe: liczymy wynik posredni */
        if (!kalk_wykonaj(akumulator, operacja, v, &akumulator)) {
            kalk_ustaw_blad();
            return;
        }
    } else if (!operacja) {
        akumulator = v;
    }
    /* operacja && nowy_wpis: tylko zmieniamy operator */

    operacja = op;
    kalk_pokaz_liczbe(akumulator);
}

static void kalk_rownosc(void)
{
    double v;
    if (blad || !operacja) return;

    v = kalk_biezaca_wartosc();
    if (!kalk_wykonaj(akumulator, operacja, v, &akumulator)) {
        kalk_ustaw_blad();
        return;
    }
    operacja = 0;
    kalk_pokaz_liczbe(akumulator);
}

/* Jedno miejsce, w ktorym przetwarzamy kod przycisku (mysz i klawiatura). */
static void kalk_obsluz_kod(char kod)
{
    if (kod == 'C') {
        kalk_wyczysc();
        return;
    }
    if (blad) return;

    if (kod >= '0' && kod <= '9') kalk_cyfra(kod);
    else if (kod == '.') kalk_kropka();
    else if (kod == '+' || kod == '-' || kod == '*' || kod == '/') kalk_operator(kod);
    else if (kod == '=') kalk_rownosc();
    else if (kod == '\b') kalk_cofnij();
}

/* ====================================================================
 * Rysowanie
 * ==================================================================== */
static void kalk_prostokat_przycisku(const struct kalk_przycisk *p,
                                     int *x, int *y, int *w, int *h)
{
    *x = KALK_SIATKA_X0 + p->kol * (KALK_KOM_W + KALK_ODSTEP);
    *y = KALK_SIATKA_Y0 + p->wier * (KALK_KOM_H + KALK_ODSTEP);
    *w = p->szer * KALK_KOM_W + (p->szer - 1) * KALK_ODSTEP;
    *h = p->wys * KALK_KOM_H + (p->wys - 1) * KALK_ODSTEP;
}

static uint32_t kalk_kolor_przycisku(char kod)
{
    if (kod >= '0' && kod <= '9') return KALK_KOL_CYFRA;
    if (kod == '.') return KALK_KOL_CYFRA;
    if (kod == 'C' || kod == '\b') return KALK_KOL_FUNKCJA;
    return KALK_KOL_OPERATOR;
}

static void kalk_rysuj_ikone(int x, int y)
{
    for (int iy = 0; iy < 12; iy++)
        for (int ix = 0; ix < 12; ix++)
            if (ikona_kalkulatora[iy][ix])
                rysuj_piksel(x + ix, y + iy, KALK_KOL_IKONA);
}

/* Cala tresc jest malowana od nowa, wiec nic nie zostaje po poprzednim stanie. */
static void kalkulator_narysuj(int x, int y, int szerokosc, int wysokosc)
{
    uint32_t kolor_wyniku = blad ? KALK_TEKST_BLAD : KALK_TEKST_WYS;
    int dl;
    int tx;
    int ty;
    char opis[2];

    rysuj_prostokat(x, y, szerokosc, wysokosc, KALK_TLO);

    /* wyswietlacz */
    rysuj_prostokat(x + KALK_WYS_X, y + KALK_WYS_Y, KALK_WYS_W, KALK_WYS_H, KALK_TLO_WYS);
    kalk_rysuj_ikone(x + KALK_WYS_X + 8, y + KALK_WYS_Y + (KALK_WYS_H - 12) / 2);

    ty = y + KALK_WYS_Y + (KALK_WYS_H - KALK_ZNAK_H) / 2;

    if (operacja) {
        opis[0] = operacja;
        opis[1] = 0;
        rysuj_tekst_chicago(x + KALK_WYS_X + 32, ty, opis, KALK_TEKST_OPER);
    }

    dl = kalk_dlugosc(wpis);
    tx = x + KALK_WYS_X + KALK_WYS_W - 8 - dl * KALK_ZNAK_W;
    rysuj_tekst_chicago(tx, ty, wpis, kolor_wyniku);

    /* przyciski */
    for (unsigned i = 0; i < KALK_LICZBA_PRZYCISKOW; i++) {
        const struct kalk_przycisk *p = &kalk_przyciski[i];
        int bx, by, bw, bh;
        int etyk_dl;

        kalk_prostokat_przycisku(p, &bx, &by, &bw, &bh);
        rysuj_prostokat(x + bx, y + by, bw, bh, kalk_kolor_przycisku(p->kod));

        etyk_dl = kalk_dlugosc(p->etykieta);
        tx = x + bx + (bw - etyk_dl * KALK_ZNAK_W) / 2;
        ty = y + by + (bh - KALK_ZNAK_H) / 2;
        rysuj_tekst_chicago(tx, ty, p->etykieta, KALK_KOL_TEKST);
    }
}

/* ====================================================================
 * Zdarzenia
 * ==================================================================== */
/* x, y: wspolrzedne wzgledem lewego gornego rogu okna (jak daje okno.c) */
static void kalkulator_klik(int x, int y)
{
    int cx = x - KALK_OFS_X;
    int cy = y - KALK_OFS_Y;

    for (unsigned i = 0; i < KALK_LICZBA_PRZYCISKOW; i++) {
        const struct kalk_przycisk *p = &kalk_przyciski[i];
        int bx, by, bw, bh;
        kalk_prostokat_przycisku(p, &bx, &by, &bw, &bh);
        if (cx >= bx && cx < bx + bw && cy >= by && cy < by + bh) {
            kalk_obsluz_kod(p->kod);
            okno_narysuj(&okno_kalkulator);
            return;
        }
    }
}

void kalkulator_otworz(void)
{
    if (okno_kalkulator.otwarte) {
        if (okno_kalkulator.zminimalizowane) {
            okno_przywroc(&okno_kalkulator);
        } else {
            okno_ustaw_aktywne(&okno_kalkulator);
            okno_odrysuj_wszystkie();
        }
        return;
    }

    kalk_wyczysc();
    okno_stworz(&okno_kalkulator, 56, 50, KALK_SZEROKOSC, KALK_WYSOKOSC,
                "KALKULATOR", kalkulator_narysuj);
    proces_rejestruj_okno("KALKULATOR", &okno_kalkulator);
    okno_ustaw_obsluge_klikniecia(&okno_kalkulator, kalkulator_klik);
    kalkulator_otwarty = 1;
}

/* Wywolywane z klawiatury, gdy kalkulator jest aktywny. */
void kalkulator_obsluz_klawiature_znak(char znak)
{
    char kod = 0;

    if (!kalkulator_otwarty) return;
    if (!okno_kalkulator.otwarte) {
        kalkulator_otwarty = 0;
        return;
    }
    if (!okno_czy_aktywne(&okno_kalkulator)) return;

    if (znak == '\n' || znak == '\r' || znak == '=') kod = '=';
    else if (znak == '\b' || znak == 127) kod = '\b';
    else if (znak == 'c' || znak == 'C' || znak == 27) kod = 'C';
    else if ((znak >= '0' && znak <= '9') || znak == '.' ||
             znak == '+' || znak == '-' || znak == '*' || znak == '/') kod = znak;
    else return;

    kalk_obsluz_kod(kod);
    okno_narysuj(&okno_kalkulator);
}