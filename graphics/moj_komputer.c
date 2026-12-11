/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <graphics/okno.h>
#include <graphics/rysowanie.h>
#include <graphics/czcionka.h>

/* z system_plikow.c: pojemnosc biezacego woluminu w sektorach po 512 B */
extern int fs_statystyki_sektory(uint32_t *calkowite, uint32_t *wolne);

#define KOM_OKNO_W 320
#define KOM_OKNO_H 210

#define KOM_TLO       0x00F8FAFC
#define KOM_TEKST     0x00111827
#define KOM_TEKST_MAL 0x00475569
#define KOM_PASEK_TLO 0x00E5E7EB
#define KOM_PASEK_FG  0x003B82F6
#define KOM_BLAD      0x00DC2626

static struct okno komp_okno;
static uint32_t kom_kal_sekt;
static uint32_t kom_wol_sekt;
static int kom_stan = -1;

/* buduje "tekst LICZBA tekst2" w out (obciete do max) */
static void zbuduj_linie(char *out, int max, const char *a, uint32_t liczba, const char *b)
{
    int p = 0;
    char tmp[12];
    int t = 0;
    while (*a && p < max - 1) out[p++] = *a++;
    if (liczba == 0) tmp[t++] = '0';
    while (liczba && t < 11) {
        tmp[t++] = (char)('0' + liczba % 10);
        liczba /= 10;
    }
    while (t && p < max - 1) out[p++] = tmp[--t];
    while (*b && p < max - 1) out[p++] = *b++;
    out[p] = 0;
}

/* 2048 sektorow po 512 B = 1 MB */
static void odswiez_statystyki(void)
{
    kom_stan = fs_statystyki_sektory(&kom_kal_sekt, &kom_wol_sekt) == 0 ? 0 : -1;
    if (kom_stan == 0 && kom_wol_sekt > kom_kal_sekt) kom_wol_sekt = kom_kal_sekt;
}

static void rysuj_zawartosc_komputera(int x, int y, int w, int h)
{
    char buf[40];
    uint32_t kal_mb;
    uint32_t wol_mb;
    uint32_t zaj_mb;
    uint32_t kal_u;
    uint32_t zaj_u;
    uint32_t proc;
    int fill;

    rysuj_prostokat(x, y, w, h, KOM_TLO);
    rysuj_tekst_chicago(x + 16, y + 14, "Dysk systemowy", KOM_TEKST);

    if (kom_stan != 0) {
        rysuj_tekst_chicago(x + 16, y + 40, "Brak zamontowanego systemu plikow", KOM_BLAD);
        return;
    }

    kal_mb = kom_kal_sekt / 2048;
    wol_mb = kom_wol_sekt / 2048;
    zaj_mb = (kom_kal_sekt - kom_wol_sekt) / 2048;

    kal_u = kom_kal_sekt >> 10;
    if (kal_u == 0) kal_u = 1;
    zaj_u = (kom_kal_sekt - kom_wol_sekt) >> 10;
    proc = zaj_u * 100 / kal_u;
    if (proc > 100) proc = 100;

    zbuduj_linie(buf, sizeof(buf), "Pojemnosc: ", kal_mb, " MB");
    rysuj_tekst_chicago(x + 16, y + 40, buf, KOM_TEKST);

    zbuduj_linie(buf, sizeof(buf), "Zajete: ", zaj_mb, " MB");
    rysuj_tekst_chicago(x + 16, y + 60, buf, KOM_TEKST_MAL);

    zbuduj_linie(buf, sizeof(buf), "Wolne: ", wol_mb, " MB");
    rysuj_tekst_chicago(x + 16, y + 76, buf, KOM_TEKST_MAL);

    /* pasek zajetosci */
    fill = (int)((w - 32) * proc / 100);
    if (proc > 0 && fill < 1) fill = 1;
    rysuj_prostokat(x + 16, y + 110, w - 32, 18, KOM_PASEK_TLO);
    if (fill > 0) rysuj_prostokat(x + 16, y + 110, fill, 18, KOM_PASEK_FG);

    zbuduj_linie(buf, sizeof(buf), "Zajetosc: ", proc, " %");
    rysuj_tekst_chicago(x + 16, y + 140, buf, KOM_TEKST);
}

/* Dwuklik na "Moj komputer": odswiezenie danych i otwarcie okna (albo przywrocenie). */
void moj_komputer_otworz(void)
{
    odswiez_statystyki();

    if (komp_okno.otwarte) {
        if (komp_okno.zminimalizowane) okno_przywroc(&komp_okno);
        else {
            okno_ustaw_aktywne(&komp_okno);
            okno_odrysuj_wszystkie();
        }
        return;
    }

    okno_stworz(&komp_okno, (EKRAN_SZEROKOSC - KOM_OKNO_W) / 2, 140,
                KOM_OKNO_W, KOM_OKNO_H, "Moj komputer", rysuj_zawartosc_komputera);
}