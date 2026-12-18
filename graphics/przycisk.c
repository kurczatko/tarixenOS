/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <graphics/przycisk.h>
#include <graphics/rysowanie.h>
#include <graphics/czcionka.h>

#define PRZ_ZNAK_W      8
#define PRZ_ZNAK_H      8
#define PRZ_MARGINES_X  3      /* minimalny odstep tekstu od krawedzi z kazdej strony */
#define PRZ_MAKS_TEKST  48

/* kolory stylu nowoczesnego */
#define NOW_TLO          0x00334155
#define NOW_AKCENT       0x003B82F6
#define NOW_TEKST        0x00FFFFFF
#define NOW_TEKST_NIEAKT 0x0094A3B8

/* kolory stylu klasycznego */
#define K95_TLO    0x00C0C0C0
#define K95_CIEN   0x00808080
#define K95_BIALY  0x00FFFFFF
#define K95_CZARNY 0x00000000

/* ---------------- male narzedzia ---------------- */

static int prz_klamp(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Rozjasnia (d > 0) lub przyciemnia (d < 0) kolor, kanal po kanale. */
static uint32_t prz_zmien(uint32_t c, int d)
{
    int r = prz_klamp((int)((c >> 16) & 0xFF) + d, 0, 255);
    int g = prz_klamp((int)((c >> 8) & 0xFF) + d, 0, 255);
    int b = prz_klamp((int)(c & 0xFF) + d, 0, 255);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static int prz_dlugosc(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

/* Ile pikseli odciac z wiersza i (liczonego od gornej krawedzi luku) przy
 * promieniu r. Ten sam wzor co inset_rogu w rysowanie.c. */
static int prz_wciecie(int i, int r)
{
    int d = 2 * (r - i) - 1;
    int lim = 4 * r * r - d * d;
    int s = 0;
    while ((s + 1) * (s + 1) * 4 <= lim) s++;
    return r - s;
}

/* Wypelnia prostokat zaokraglonymi rogami, wiersz po wierszu. */
static void prz_wypelnij_zaokr(int x, int y, int w, int h, int r, uint32_t kol)
{
    if (w <= 0 || h <= 0) return;
    if (r < 0) r = 0;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;

    for (int i = 0; i < h; i++) {
        int in = 0;
        if (r > 0) {
            if (i < r) in = prz_wciecie(i, r);
            else if (i >= h - r) in = prz_wciecie(h - 1 - i, r);
        }
        rysuj_prostokat(x + in, y + i, w - 2 * in, 1, kol);
    }
}

/*
 * Tekst wysrodkowany w prostokacie. Gdy sie nie miesci, jest obcinany
 * i konczy sie na "..". Dzieki temu napis nigdy nie wychodzi poza przycisk.
 */
static void prz_tekst(int x, int y, int w, int h, const char *t, uint32_t kol, int dx, int dy)
{
    char buf[PRZ_MAKS_TEKST];
    int total;
    int maks;
    int n;
    int tx;
    int ty;

    if (!t) return;
    total = prz_dlugosc(t);
    maks = (w - 2 * PRZ_MARGINES_X) / PRZ_ZNAK_W;
    if (maks <= 0) return;
    if (maks > PRZ_MAKS_TEKST - 1) maks = PRZ_MAKS_TEKST - 1;

    n = total < maks ? total : maks;
    for (int i = 0; i < n; i++) buf[i] = t[i];
    if (total > maks && n >= 3) {
        buf[n - 2] = '.';
        buf[n - 1] = '.';
    }
    buf[n] = 0;

    tx = x + (w - n * PRZ_ZNAK_W) / 2 + dx;
    ty = y + (h - PRZ_ZNAK_H) / 2 + dy;
    rysuj_tekst_chicago(tx, ty, buf, kol);
}

/* ---------------- styl nowoczesny ---------------- */

static void prz_rysuj_nowoczesny(const struct przycisk *p)
{
    uint32_t baza;
    uint32_t tlo;
    uint32_t ramka;
    uint32_t tekst;
    int dx = 0;
    int dy = 0;
    int r = p->promien;

    if (r < 0) r = 0;

    /* kolor bazowy: pole uzytkownika, potem wyroznienie, potem domyslny */
    if (p->kolor_tla != PRZ_DOMYSLNY) {
        baza = p->kolor_tla;
    } else if (p->wyrozniony) {
        baza = (p->kolor_akcentu != PRZ_DOMYSLNY) ? p->kolor_akcentu : NOW_AKCENT;
    } else {
        baza = NOW_TLO;
    }

    switch (p->stan) {
    case PRZ_STAN_NAJECHANY:
        tlo = prz_zmien(baza, 14);
        break;
    case PRZ_STAN_WCISNIETY:
        tlo = prz_zmien(baza, -18);
        dx = 1;
        dy = 1;
        break;
    case PRZ_STAN_NIEAKTYWNY:
        tlo = prz_zmien(baza, -30);
        break;
    default:
        tlo = baza;
        break;
    }

    ramka = prz_zmien(tlo, 22);

    /* ramka: zewnetrzny ksztalt w kolorze ramki, wewnatrz wypelnienie */
    prz_wypelnij_zaokr(p->x, p->y, p->w, p->h, r, ramka);
    prz_wypelnij_zaokr(p->x + 1, p->y + 1, p->w - 2, p->h - 2, r - 1, tlo);

    /* delikatne podswietlenie gornej krawedzi (nie przy wcisnieciu ani w nieaktywnym) */
    if (p->stan != PRZ_STAN_WCISNIETY && p->stan != PRZ_STAN_NIEAKTYWNY && p->w > 2 * r) {
        rysuj_prostokat_polprzezroczysty(p->x + r, p->y + 1, p->w - 2 * r, 1, 0x00FFFFFF, 40);
    }

    if (p->stan == PRZ_STAN_NIEAKTYWNY) {
        tekst = (p->kolor_tekstu != PRZ_DOMYSLNY) ? prz_zmien(p->kolor_tekstu, -60) : NOW_TEKST_NIEAKT;
    } else {
        tekst = (p->kolor_tekstu != PRZ_DOMYSLNY) ? p->kolor_tekstu : NOW_TEKST;
    }

    prz_tekst(p->x, p->y, p->w, p->h, p->tekst, tekst, dx, dy);
}

/* ---------------- styl klasyczny (lata 90) ---------------- */

static void prz_rysuj_klasyczny(const struct przycisk *p)
{
    int wcisniety = (p->stan == PRZ_STAN_WCISNIETY) || p->wyrozniony;
    int off = wcisniety ? 1 : 0;
    uint32_t tlo = (p->kolor_tla != PRZ_DOMYSLNY) ? p->kolor_tla : K95_TLO;

    rysuj_prostokat(p->x, p->y, p->w, p->h, tlo);
    rysuj_ramke_95(p->x, p->y, p->w, p->h, wcisniety ? 2 : 0);

    if (p->stan == PRZ_STAN_NIEAKTYWNY) {
        /* wytloczony napis: bialy cien przesuniety o 1 px, szary tekst */
        prz_tekst(p->x, p->y, p->w, p->h, p->tekst, K95_BIALY, 1, 1);
        prz_tekst(p->x, p->y, p->w, p->h, p->tekst, K95_CIEN, 0, 0);
    } else {
        uint32_t tekst = (p->kolor_tekstu != PRZ_DOMYSLNY) ? p->kolor_tekstu : K95_CZARNY;
        prz_tekst(p->x, p->y, p->w, p->h, p->tekst, tekst, off, off);
    }
}

/* ---------------- API ---------------- */

void przycisk_domyslny(struct przycisk *p, int x, int y, int w, int h, const char *tekst)
{
    if (!p) return;
    p->x = x;
    p->y = y;
    p->w = w;
    p->h = h;
    p->tekst = tekst;
    p->styl = PRZ_STYL_NOWOCZESNY;
    p->stan = PRZ_STAN_NORMALNY;
    p->wyrozniony = 0;
    p->promien = 8;
    p->kolor_tla = PRZ_DOMYSLNY;
    p->kolor_tekstu = PRZ_DOMYSLNY;
    p->kolor_akcentu = PRZ_DOMYSLNY;
}

void przycisk_rysuj(const struct przycisk *p)
{
    if (!p || p->w <= 0 || p->h <= 0) return;
    if (p->styl == PRZ_STYL_KLASYCZNY) prz_rysuj_klasyczny(p);
    else prz_rysuj_nowoczesny(p);
}

int przycisk_trafiony(const struct przycisk *p, int x, int y)
{
    if (!p) return 0;
    return x >= p->x && x < p->x + p->w && y >= p->y && y < p->y + p->h;
}

uint8_t przycisk_stan_z_kursora(const struct przycisk *p, int x, int y, uint8_t lewy_wcisniety)
{
    if (!p) return PRZ_STAN_NORMALNY;
    if (p->stan == PRZ_STAN_NIEAKTYWNY) return PRZ_STAN_NIEAKTYWNY;
    if (!przycisk_trafiony(p, x, y)) return PRZ_STAN_NORMALNY;
    return lewy_wcisniety ? PRZ_STAN_WCISNIETY : PRZ_STAN_NAJECHANY;
}