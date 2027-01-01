/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <graphics/pulpit.h>
#include <graphics/okno.h>
#include <graphics/rysowanie.h>
#include <graphics/czcionka.h>
#include <fs/system_plikow.h>
#include <drivers/input/keyboard.h>
#include <kernel/apps/notatnik.h>
#include <kernel/loader/loader.h>
#include <kernel/sys/zegar.h>
#include <graphics/eksplorator_plikow.h>
#include <user/konta.h>

extern void zainstaluj_pakiet_tsi(const char *nazwa_pliku);
extern uint32_t *obraz;
extern int menu_start_czy_w_docku(int x, int y);
extern int tryb_klasyczny;

/* wywolywane z rysowie.c przy kazdym odtwarzaniu tla */
void pulp_rysuj_ikony_w_obszarze(int x, int y, int w, int h);

/* dodatkowe API (np. dla klawiatury) */
void pulp_zaznacz_wszystko(void);
void pulp_odznacz_wszystko(void);
int pulp_liczba_zaznaczonych(void);
void pulp_otworz_zaznaczona(void);

/* haki z eksploratora plikow (przeciaganie na kosz) i z moj_komputer.c */
extern int eksplorator_przeciaganie_aktywne(void);
extern void eksplorator_zakoncz_przeciaganie(int nad_koszem, int x, int y);
extern void moj_komputer_otworz(void);

/* --- uklad gornego paska i docka (musi byc zgodny z okno.c / menu_start.c) --- */
#ifndef PASEK_GORNY_WYSOKOSC
#define PASEK_GORNY_WYSOKOSC (tryb_klasyczny ? 0 : 24)
#endif
#define DOCK_WYSOKOSC_PX    60
#define DOCK_MARGINES_DOLNY 10
#define DOCK_MAG_GORA       28
#define TASKBAR95_H         28
#define DOCK_PAS_Y          (tryb_klasyczny ? (EKRAN_WYSOKOSC - TASKBAR95_H) : \
                             (EKRAN_WYSOKOSC - DOCK_MARGINES_DOLNY - DOCK_WYSOKOSC_PX - DOCK_MAG_GORA))

/* --- siatka pulpitu --- */
#define PULPIT_MAX_ICONI   32
#define PULPIT_MAX_WPISY   64
#define KOM_W              96       /* szerokosc komorki siatki */
#define KOM_H              84       /* wysokosc komorki siatki */
#define SIATKA_X0          12
#define SIATKA_Y0          (PASEK_GORNY_WYSOKOSC + 8)
#define SIATKA_MAX_KOL     24
#define SIATKA_MAX_WIER    16
#define IKONA_ROZM         48
#define PROG_PRZECIAGANIA  4

#define PLIK_UKLAD "UKLAD.CFG"

#define KOLOR_BIALY 0x00FFFFFF
#define KOLOR_CZARNY 0x00000000

enum {
    TYP_FOLDER = 0,
    TYP_PROGRAM,
    TYP_PACZKA,
    TYP_OBRAZ,
    TYP_TEKST,
    TYP_INNY,
    TYP_KOMPUTER,      /* ikona systemowa: Moj komputer */
    TYP_KOSZ           /* ikona systemowa: Kosz */
};

enum {
    T_BRAK = 0,
    T_IKONA_CZEKA,     /* wcisnieto na ikonie, jeszcze nie ruszono */
    T_PRZECIAGANIE,    /* przeciaganie zaznaczonych ikon */
    T_PUSTE_CZEKA,     /* wcisnieto na pustym pulpicie */
    T_RAMKA,           /* rysowanie ramki zaznaczenia */
    T_SYS_CZEKA,        /* wcisnieto na ikonie systemowej */
    T_SYS_PRZECIAGANIE  /* przeciąganie ikony systemowej */
};

struct pulp_ikona {
    char nazwa[13];
    char etykieta[12];
    char ext[6];
    uint8_t typ;
    uint8_t jest_folder;
    uint8_t jest_program;
    uint8_t ikona_ma_dane;
    uint8_t zaznaczona;
    uint8_t przeciagana;
    int etykieta_dl;
    int x;              /* lewy gorny rog komorki (podczas przeciagania: pozycja swobodna) */
    int y;
    int px0;            /* pozycja startowa przeciagania */
    int py0;
    int cel_x;          /* komorka docelowa podczas przeciagania */
    int cel_y;
    uint32_t ikona_dane[32][32];
};

static struct pulp_ikona ikony[PULPIT_MAX_ICONI];
static int liczba_ikon;

struct saved_pos {
    char nazwa[13];
    int x;
    int y;
    uint8_t jest_folder;
};
static struct saved_pos saved[PULPIT_MAX_ICONI];
static int saved_count;

static struct fs_entry_info lista_fs[PULPIT_MAX_WPISY];
static uint32_t ostatni_podpis;
static int ostatnie_wpisy;

/* stan interakcji myszy */
static int tryb = T_BRAK;
static int press_x;
static int press_y;
static int press_ikona = -1;
static int ostatni_klik_ikona = -1;
static int ostatni_klik_czas;

static int ramka_aktywna;
static int ramka_x;
static int ramka_y;
static int ramka_w;
static int ramka_h;

static uint8_t pulp_trzeba_odswiezyc = 0;

/* ikony systemowe: domyslnie w pierwszej kolumnie (Moj komputer na gorze, Kosz pod nim) */
#define SYS_KOMPUTER 0
#define SYS_KOSZ     1
#define SYS_LICZBA   2
static struct pulp_ikona sys_ikony[SYS_LICZBA];
static int sys_rozlozone;       /* 1 = pozycje ikon systemowych sa juz ustawione */
static int sys_press = -1;
static int sys_ostatni_klik = -1;
static int sys_klik_czas;
static int sys_kosz_podswietlony;
static int sys_px0, sys_py0;

/* ====================================================================
 * Male narzedzia
 * ==================================================================== */
static int pulp_abs(int a)
{
    return a < 0 ? -a : a;
}

static int dlugosc(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static char wielka(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

static int nazwy_rowne(const char *a, const char *b)
{
    int i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

static int nazwa_konczy_sie_na(const char *nazwa, const char *suffix)
{
    int n = dlugosc(nazwa);
    int s = dlugosc(suffix);
    if (n < s) return 0;
    for (int i = 0; i < s; i++) {
        if (wielka(nazwa[n - s + i]) != wielka(suffix[i])) return 0;
    }
    return 1;
}

static int parsuj_uint(char **p)
{
    int v = 0;
    while (**p >= '0' && **p <= '9') {
        if (v < 100000) v = v * 10 + (**p - '0');   /* bez przepelnienia int */
        (*p)++;
    }
    return v;
}

static void zapisz_uint(char *buf, int *pos, int v)
{
    if (v <= 0) {
        buf[(*pos)++] = '0';
        return;
    }
    char tmp[12];
    int t = 0;
    while (v > 0 && t < 11) {
        tmp[t++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (t > 0) buf[(*pos)++] = tmp[--t];
}

static int pierw_int(int n)
{
    int r = 0;
    if (n <= 0) return 0;
    while ((r + 1) * (r + 1) <= n) r++;
    return r;
}

static uint32_t mieszaj_kolor(uint32_t a, uint32_t b, int t, int m)
{
    if (m <= 0) return a;
    if (t < 0) t = 0;
    if (t > m) t = m;
    int r = ((int)((a >> 16) & 255) * (m - t) + (int)((b >> 16) & 255) * t) / m;
    int g = ((int)((a >> 8) & 255) * (m - t) + (int)((b >> 8) & 255) * t) / m;
    int bl = ((int)(a & 255) * (m - t) + (int)(b & 255) * t) / m;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static uint32_t jasniej(uint32_t c, int d)
{
    int r = (int)((c >> 16) & 255) + d;
    int g = (int)((c >> 8) & 255) + d;
    int b = (int)(c & 255) + d;
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static int czas_sekundy(void)
{
    static int ostatni;
    char c[9];
    if (zegar_pobierz(c)) {
        ostatni = ((c[0] - '0') * 10 + (c[1] - '0')) * 3600 +
                  ((c[3] - '0') * 10 + (c[4] - '0')) * 60 +
                  (c[6] - '0') * 10 + (c[7] - '0');
    }
    return ostatni;
}

/* ====================================================================
 * Siatka
 * ==================================================================== */
static int dol_pulpitu(void)
{
    return DOCK_PAS_Y - 4;
}

static int siatka_kol(void)
{
    int n = (EKRAN_SZEROKOSC - 2 * SIATKA_X0) / KOM_W;
    if (n < 1) n = 1;
    if (n > SIATKA_MAX_KOL) n = SIATKA_MAX_KOL;
    return n;
}

static int siatka_wier(void)
{
    int n = (dol_pulpitu() - SIATKA_Y0) / KOM_H;
    if (n < 1) n = 1;
    if (n > SIATKA_MAX_WIER) n = SIATKA_MAX_WIER;
    return n;
}

static int kol_z_x(int x)
{
    int k = x - SIATKA_X0 + KOM_W / 2;
    int n = siatka_kol();
    if (k < 0) k = 0;
    else k /= KOM_W;
    if (k >= n) k = n - 1;
    return k;
}

static int wier_z_y(int y)
{
    int w = y - SIATKA_Y0 + KOM_H / 2;
    int n = siatka_wier();
    if (w < 0) w = 0;
    else w /= KOM_H;
    if (w >= n) w = n - 1;
    return w;
}

static int x_z_kol(int k)
{
    return SIATKA_X0 + k * KOM_W;
}

static int y_z_wier(int w)
{
    return SIATKA_Y0 + w * KOM_H;
}

/* najblizsze wolne pole siatki; gdy brak wolnych, zwraca pole wyjsciowe */
static int najblizsze_wolne(const uint8_t *zajete, int k0, int w0)
{
    int kolumn = siatka_kol();
    int wierszy = siatka_wier();
    int best = w0 * SIATKA_MAX_KOL + k0;
    int bestd = 0x7FFFFFFF;

    for (int w = 0; w < wierszy; w++) {
        for (int k = 0; k < kolumn; k++) {
            if (zajete[w * SIATKA_MAX_KOL + k]) continue;
            int ddx = (k - k0) * KOM_W;
            int ddy = (w - w0) * KOM_H;
            int d = ddx * ddx + ddy * ddy;
            if (d < bestd) {
                bestd = d;
                best = w * SIATKA_MAX_KOL + k;
            }
        }
    }
    return best;
}

static void zajmij_pole(uint8_t *zajete, int x, int y)
{
    zajete[wier_z_y(y) * SIATKA_MAX_KOL + kol_z_x(x)] = 1;
}

/* przyciaga ikone systemowa do wolnego pola (nie na inna ikone) */
static void sys_przyciagnij(int s)
{
    uint8_t zajete[SIATKA_MAX_KOL * SIATKA_MAX_WIER];
    int pole;

    for (int i = 0; i < SIATKA_MAX_KOL * SIATKA_MAX_WIER; i++) zajete[i] = 0;
    for (int i = 0; i < liczba_ikon; i++) zajmij_pole(zajete, ikony[i].x, ikony[i].y);
    for (int i = 0; i < SYS_LICZBA; i++)
        if (i != s) zajmij_pole(zajete, sys_ikony[i].x, sys_ikony[i].y);

    pole = najblizsze_wolne(zajete, kol_z_x(sys_ikony[s].x), wier_z_y(sys_ikony[s].y));
    sys_ikony[s].x = x_z_kol(pole % SIATKA_MAX_KOL);
    sys_ikony[s].y = y_z_wier(pole / SIATKA_MAX_KOL);
}

static void sys_ustaw(struct pulp_ikona *ik, const char *nazwa, const char *etykieta,
                      int typ, int kol, int wier)
{
    int i = 0;
    while (nazwa[i] && i < 12) { ik->nazwa[i] = nazwa[i]; i++; }
    ik->nazwa[i] = 0;
    i = 0;
    while (etykieta[i] && i < 11) { ik->etykieta[i] = etykieta[i]; i++; }
    ik->etykieta[i] = 0;
    ik->etykieta_dl = i;
    ik->typ = (uint8_t)typ;
    ik->ext[0] = 0;
    ik->jest_folder = 0;
    ik->jest_program = 0;
    ik->ikona_ma_dane = 0;
    ik->x = x_z_kol(kol);
    ik->y = y_z_wier(wier);
}

/* ustawia pozycje domyslne tylko raz, zeby odswiezanie nie cofalo przesunietych ikon */
static void sys_ikony_init(void)
{
    int kol = 0; /* pierwsza kolumna po lewej stronie */
    if (sys_rozlozone) {
        for (int i = 0; i < SYS_LICZBA; i++) {
            /* uklad ekranu mogl sie zmienic (np. tryb klasyczny) */
            sys_ikony[i].x = x_z_kol(kol_z_x(sys_ikony[i].x));
            sys_ikony[i].y = y_z_wier(wier_z_y(sys_ikony[i].y));
        }
        return;
    }
    sys_ustaw(&sys_ikony[SYS_KOMPUTER], "Moj komputer", "Moj komp.", TYP_KOMPUTER, kol, 0);
    sys_ustaw(&sys_ikony[SYS_KOSZ], "Kosz", "Kosz", TYP_KOSZ, kol, 1);
    sys_rozlozone = 1;
}

/* ====================================================================
 * Typy plikow i etykiety
 * ==================================================================== */
static int ext_jest(const struct pulp_ikona *ik, const char *e)
{
    return nazwy_rowne(ik->ext, e);
}

static void ustal_typ(struct pulp_ikona *ik)
{
    int dot = -1;
    int e = 0;
    for (int i = 0; ik->nazwa[i]; i++)
        if (ik->nazwa[i] == '.') dot = i;
    if (dot >= 0) {
        for (int j = dot + 1; ik->nazwa[j] && e < 5; j++)
            ik->ext[e++] = wielka(ik->nazwa[j]);
    }
    ik->ext[e] = 0;

    if (ik->jest_folder) ik->typ = TYP_FOLDER;
    else if (ext_jest(ik, "ELF")) ik->typ = TYP_PROGRAM;
    else if (ext_jest(ik, "TSI")) ik->typ = TYP_PACZKA;
    else if (ext_jest(ik, "BMP") || ext_jest(ik, "PNG") || ext_jest(ik, "JPG") ||
             ext_jest(ik, "JPEG") || ext_jest(ik, "GIF")) ik->typ = TYP_OBRAZ;
    else if (ext_jest(ik, "TXT") || ext_jest(ik, "MD") || ext_jest(ik, "C") ||
             ext_jest(ik, "H") || ext_jest(ik, "CFG") || ext_jest(ik, "LOG") ||
             ext_jest(ik, "INI") || ext_jest(ik, "ASM")) ik->typ = TYP_TEKST;
    else ik->typ = TYP_INNY;
    ik->jest_program = ik->typ == TYP_PROGRAM;
}

/* etykieta: bez .ELF, max 10 znakow (dluzsze skracane do 8 + "..") */
static void ustal_etykiete(struct pulp_ikona *ik)
{
    int len = dlugosc(ik->nazwa);
    int i = 0;
    if (ik->typ == TYP_PROGRAM && len > 4) len -= 4;
    if (len > 10) {
        for (; i < 8; i++) ik->etykieta[i] = ik->nazwa[i];
        ik->etykieta[i++] = '.';
        ik->etykieta[i++] = '.';
    } else {
        for (; i < len; i++) ik->etykieta[i] = ik->nazwa[i];
    }
    ik->etykieta[i] = 0;
    ik->etykieta_dl = i;
}

/* ====================================================================
 * Okna (tylko odczyt - potrzebne do rysowania "pod oknami")
 * ==================================================================== */
static int okno_widoczne(const struct okno *o)
{
    return o && o->otwarte && !o->zminimalizowane;
}

static int punkt_w_oknie(int x, int y)
{
    for (int i = 0; i < okno_liczba_okien(); i++) {
        struct okno *o = okno_pobierz_okno(i);
        if (!okno_widoczne(o)) continue;
        if (x >= o->x && x < o->x + o->szerokosc && y >= o->y && y < o->y + o->wysokosc)
            return 1;
    }
    return 0;
}

static int rect_dotyka_okien(int x, int y, int w, int h)
{
    for (int i = 0; i < okno_liczba_okien(); i++) {
        struct okno *o = okno_pobierz_okno(i);
        if (!okno_widoczne(o)) continue;
        if (x < o->x + o->szerokosc && x + w > o->x && y < o->y + o->wysokosc && y + h > o->y)
            return 1;
    }
    return 0;
}

/* ====================================================================
 * Przycinanie i prymitywy rysujace bezposrednio do bufora "obraz".
 * Wszystko rysowane tu jest przyciete do prostokata odswiezanego przez
 * odtworz_fragment_tla_bufor, wiec nic nie wycieka na okna ani na paski.
 * ==================================================================== */
static int kx1, ky1, kx2, ky2;

static void klip_pulp(int x, int y, int w, int h)
{
    kx1 = x;
    ky1 = y;
    kx2 = x + w;
    ky2 = y + h;
    if (kx1 < 0) kx1 = 0;
    if (ky1 < PASEK_GORNY_WYSOKOSC) ky1 = PASEK_GORNY_WYSOKOSC;
    if (kx2 > EKRAN_SZEROKOSC) kx2 = EKRAN_SZEROKOSC;
    if (ky2 > EKRAN_WYSOKOSC) ky2 = EKRAN_WYSOKOSC;
}

static int klip_przecina(int x, int y, int w, int h)
{
    return x < kx2 && x + w > kx1 && y < ky2 && y + h > ky1;
}

static inline void p_put(int x, int y, uint32_t c)
{
    if (x >= kx1 && x < kx2 && y >= ky1 && y < ky2)
        obraz[(uint32_t)y * EKRAN_SZEROKOSC + (uint32_t)x] = c;
}

static inline void p_mieszaj(int x, int y, uint32_t c, uint32_t a)
{
    if (x < kx1 || x >= kx2 || y < ky1 || y >= ky2) return;
    uint32_t idx = (uint32_t)y * EKRAN_SZEROKOSC + (uint32_t)x;
    uint32_t d = obraz[idx];
    uint32_t r = (((d >> 16) & 255) * (255 - a) + ((c >> 16) & 255) * a) / 255;
    uint32_t g = (((d >> 8) & 255) * (255 - a) + ((c >> 8) & 255) * a) / 255;
    uint32_t b = ((d & 255) * (255 - a) + (c & 255) * a) / 255;
    obraz[idx] = (r << 16) | (g << 8) | b;
}

static void p_punkt(int x, int y, uint32_t c, int a)
{
    if (a >= 255) p_put(x, y, c);
    else if (a > 0) p_mieszaj(x, y, c, (uint32_t)a);
}

static void p_hlinia(int x, int y, int w, uint32_t c, int a)
{
    if (y < ky1 || y >= ky2) return;
    int x2 = x + w;
    if (x < kx1) x = kx1;
    if (x2 > kx2) x2 = kx2;
    for (; x < x2; x++) p_punkt(x, y, c, a);
}

static void p_prost(int x, int y, int w, int h, uint32_t c, int a)
{
    for (int i = 0; i < h; i++) p_hlinia(x, y + i, w, c, a);
}

/* ile pikseli odciac z wiersza i prostokata h x ? o rogach r */
static int wciecie_rogu(int i, int h, int r)
{
    int k;
    int dy2;
    int s;
    if (r <= 0) return 0;
    if (i < r) k = r - i;
    else if (i >= h - r) k = i - (h - r) + 1;
    else return 0;
    dy2 = 2 * k - 1;
    s = pierw_int(4 * r * r - dy2 * dy2);
    return r - (s + 1) / 2;
}

static int ins_tmp[132];

/* zaokraglony prostokat: gradient c1->c2, alfa, opcjonalny obrys i blysk */
static void p_rr(int x, int y, int w, int h, int r, uint32_t c1, uint32_t c2, int alfa,
                 uint32_t ob, int ob_alfa, int blysk)
{
    if (w <= 0 || h <= 0 || h > 128) return;
    if (!klip_przecina(x, y, w, h)) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int i = 0; i < h; i++) ins_tmp[i] = wciecie_rogu(i, h, r);
    for (int i = 0; i < h; i++) {
        if (y + i < ky1 || y + i >= ky2) continue;
        int in = ins_tmp[i];
        uint32_t c = mieszaj_kolor(c1, c2, i, h - 1);
        int lm = in + 1;
        if (i > 0 && ins_tmp[i - 1] > lm) lm = ins_tmp[i - 1];
        if (i < h - 1 && ins_tmp[i + 1] > lm) lm = ins_tmp[i + 1];
        for (int j = in; j < w - in; j++) {
            uint32_t p = c;
            int a = alfa;
            if (ob_alfa > 0 && (i == 0 || i == h - 1 || j < lm || j >= w - lm)) {
                p = ob;
                a = ob_alfa;
            } else if (blysk > 0 && i == 1) {
                p = jasniej(c, blysk);
            }
            p_punkt(x + j, y + i, p, a);
        }
    }
}

static void p_gora(int ax, int ay, int by, int hw, int xl, int xr, uint32_t c1, uint32_t c2)
{
    int hgt = by - ay;
    if (hgt <= 0) return;
    for (int i = 0; i <= hgt; i++) {
        int half = hw * i / hgt;
        int x1 = ax - half;
        int x2 = ax + half + 1;
        if (x1 < xl) x1 = xl;
        if (x2 > xr) x2 = xr;
        if (x2 > x1) p_hlinia(x1, ay + i, x2 - x1, mieszaj_kolor(c1, c2, i, hgt), 255);
    }
}

/* trojkat "play" skierowany w prawo */
static void p_play(int x, int y, int w, int h, uint32_t c)
{
    for (int i = 0; i < w; i++) {
        int half = (h / 2) * (w - i) / w;
        for (int j = -half; j <= half; j++) p_put(x + i, y + h / 2 + j, c);
    }
}

/* pokrycie piksela 0..255 (wspolrzedne w polowach piksela) */
static int p_pokrycie(int dist2h, int r2h)
{
    int edge = r2h - pierw_int(dist2h);
    int cov = (edge + 1) * 255 / 2;
    if (cov < 0) cov = 0;
    if (cov > 255) cov = 255;
    return cov;
}

/* plaski zaokraglony prostokat z wygladzonymi rogami */
static void p_zaokr(int x, int y, int w, int h, int r, uint32_t c)
{
    if (w <= 0 || h <= 0) return;
    if (!klip_przecina(x, y, w, h)) return;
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
                cov = p_pokrycie(dx * dx + dy * dy, 2 * r);
            }
            p_punkt(x + j, y + i, c, cov);
        }
    }
}

/* plaskie kolo; (cx, cy) to srodek w narozniku pikseli */
static void p_kolo_plaski(int cx, int cy, int r, uint32_t c)
{
    if (!klip_przecina(cx - r - 1, cy - r - 1, 2 * r + 3, 2 * r + 3)) return;
    for (int dy = -r - 1; dy <= r + 1; dy++) {
        for (int dx = -r - 1; dx <= r + 1; dx++) {
            int px = 2 * dx + 1;
            int py = 2 * dy + 1;
            p_punkt(cx + dx, cy + dy, c, p_pokrycie(px * px + py * py, 2 * r));
        }
    }
}

static uint32_t tekst_zapas[128 * 16];

/* tekst przyciety do aktualnego prostokata (font rysuje bez przycinania,
 * wiec zapamietujemy piksele i przywracamy te lezace poza klipem) */
static void tekst_klip(int x, int y, const char *t, uint32_t kolor)
{
    int len = dlugosc(t);
    int bx = x - 2;
    int by = y - 2;
    int bw = len * 8 + 4;
    int bh = 14;
    if (len <= 0 || bw > 128) return;
    if (!klip_przecina(bx, by, bw, bh)) return;
    if (bx >= kx1 && by >= ky1 && bx + bw <= kx2 && by + bh <= ky2) {
        rysuj_tekst_chicago(x, y, t, kolor);
        return;
    }
    int sx1 = bx < 0 ? 0 : bx;
    int sy1 = by < 0 ? 0 : by;
    int sx2 = bx + bw > EKRAN_SZEROKOSC ? EKRAN_SZEROKOSC : bx + bw;
    int sy2 = by + bh > EKRAN_WYSOKOSC ? EKRAN_WYSOKOSC : by + bh;
    if (sx2 <= sx1 || sy2 <= sy1) return;
    for (int yy = sy1; yy < sy2; yy++)
        for (int xx = sx1; xx < sx2; xx++)
            tekst_zapas[(yy - sy1) * 128 + (xx - sx1)] = obraz[(uint32_t)yy * EKRAN_SZEROKOSC + (uint32_t)xx];
    rysuj_tekst_chicago(x, y, t, kolor);
    for (int yy = sy1; yy < sy2; yy++)
        for (int xx = sx1; xx < sx2; xx++)
            if (xx < kx1 || xx >= kx2 || yy < ky1 || yy >= ky2)
                obraz[(uint32_t)yy * EKRAN_SZEROKOSC + (uint32_t)xx] = tekst_zapas[(yy - sy1) * 128 + (xx - sx1)];
}

/* ====================================================================
 * Ikony (48 x 48, plaskie kafelki z zaokraglonymi rogami)
 * ==================================================================== */
#define IK_KAFEL_R 11

static void ik_kafel(int ox, int oy, uint32_t c)
{
    p_zaokr(ox, oy, IKONA_ROZM, IKONA_ROZM, IK_KAFEL_R, c);
}

static void ik_folder(int ox, int oy)
{
    p_zaokr(ox + 4, oy + 10, 20, 9, 3, 0x000284C7);     /* zakladka */
    p_zaokr(ox + 2, oy + 14, 44, 28, 6, 0x000EA5E9);    /* korpus */
}

static void ik_program(int ox, int oy)
{
    ik_kafel(ox, oy, 0x006366F1);
    p_play(ox + 18, oy + 14, 14, 20, KOLOR_BIALY);
}

static void ik_paczka(int ox, int oy)
{
    ik_kafel(ox, oy, 0x00F97316);
    p_zaokr(ox + 11, oy + 13, 26, 24, 4, KOLOR_BIALY);
    p_prost(ox + 22, oy + 13, 4, 24, 0x00FDBA74, 255);
}

static void ik_obraz(int ox, int oy)
{
    ik_kafel(ox, oy, 0x000EA5E9);
    p_kolo_plaski(ox + 34, oy + 14, 4, 0x00FDE047);
    p_gora(ox + 17, oy + 19, oy + 38, 14, ox + 6, ox + 42, KOLOR_BIALY, KOLOR_BIALY);
    p_gora(ox + 31, oy + 26, oy + 38, 10, ox + 6, ox + 42, 0x00BAE6FD, 0x00BAE6FD);
}

static void ik_tekst(int ox, int oy)
{
    ik_kafel(ox, oy, KOLOR_BIALY);
    for (int k = 0; k < 5; k++)
        p_prost(ox + 12, oy + 14 + k * 6, 24, 2, 0x0094A3B8, 255);
}

static void ik_inny(const struct pulp_ikona *ik, int ox, int oy)
{
    static const uint32_t pal[6] = {0x003B82F6, 0x0010B981, 0x00F59E0B, 0x00EF4444, 0x008B5CF6, 0x0014B8A6};
    int suma = 0;
    int n = 0;
    char txt[4];

    ik_kafel(ox, oy, 0x0064748B);
    p_zaokr(ox + 11, oy + 7, 26, 34, 4, KOLOR_BIALY);
    for (int k = 0; k < 3; k++)
        p_prost(ox + 15, oy + 14 + k * 5, 18, 2, 0x00CBD5E1, 255);

    if (!ik->ext[0]) return;

    for (int i = 0; ik->ext[i]; i++) {
        suma += (int)(uint8_t)ik->ext[i];       /* bez ujemnego indeksu palety */
        if (n < 3) txt[n++] = ik->ext[i];
    }
    txt[n] = 0;
    p_zaokr(ox + 11, oy + 26, 26, 13, 3, pal[suma % 6]);
    tekst_klip(ox + 24 - n * 4, oy + 29, txt, KOLOR_BIALY);
}

/* wlasna ikona z pliku .IC: 32 x 32, 0x00FF00FF = przezroczysty */
static void ik_wlasna(const struct pulp_ikona *ik, int ox, int oy)
{
    int bx = ox + 8;
    int by = oy + 8;
    for (int py = 0; py < 32; py++) {
        for (int px = 0; px < 32; px++) {
            uint32_t c = ik->ikona_dane[py][px] & 0x00FFFFFF;
            if (c == 0x00FF00FF) continue;
            p_put(bx + px, by + py, c);
        }
    }
}

/* Moj komputer: monitor z podstawa */
static void ik_komputer(int ox, int oy)
{
    ik_kafel(ox, oy, 0x003B82F6);
    p_zaokr(ox + 8, oy + 10, 32, 22, 3, KOLOR_BIALY);
    p_zaokr(ox + 11, oy + 13, 26, 14, 2, 0x0093C5FD);
    p_zaokr(ox + 19, oy + 32, 10, 4, 1, KOLOR_BIALY);
    p_zaokr(ox + 14, oy + 36, 20, 3, 1, KOLOR_BIALY);
}

/* Kosz: puszka z pokrywa; podswietlony na czerwono, gdy nad nim jest przeciagany plik */
static void ik_kosz(int ox, int oy)
{
    ik_kafel(ox, oy, sys_kosz_podswietlony ? 0x00EF4444 : 0x0064748B);
    p_zaokr(ox + 11, oy + 9, 26, 4, 2, KOLOR_BIALY);       /* pokrywa */
    p_zaokr(ox + 19, oy + 6, 10, 4, 2, KOLOR_BIALY);       /* uchwyt */
    p_zaokr(ox + 14, oy + 15, 20, 23, 3, KOLOR_BIALY);     /* korpus */
    p_prost(ox + 19, oy + 19, 2, 15, 0x0094A3B8, 255);
    p_prost(ox + 23, oy + 19, 2, 15, 0x0094A3B8, 255);
    p_prost(ox + 27, oy + 19, 2, 15, 0x0094A3B8, 255);
}

static int w_ikonie(const struct pulp_ikona *ik, int x, int y)
{
    return x >= ik->x + 4 && x < ik->x + KOM_W - 4 &&
           y >= ik->y + 2 && y < ik->y + KOM_H - 8;
}

/* czy punkt lezy na ikonie systemowej: 0 = Moj komputer, 1 = Kosz, -1 = zadna */
static int sys_trafienie(int x, int y)
{
    for (int i = 0; i < SYS_LICZBA; i++)
        if (w_ikonie(&sys_ikony[i], x, y)) return i;
    return -1;
}

/* czy punkt lezy na koszu (cala komorka) */
static int kosz_trafiony(int x, int y)
{
    const struct pulp_ikona *k = &sys_ikony[SYS_KOSZ];
    return x >= k->x && x < k->x + KOM_W && y >= k->y && y < k->y + KOM_H;
}

static void rysuj_ikone_pulp(const struct pulp_ikona *ik)
{
    int x = ik->x;
    int y = ik->y;
    if (!klip_przecina(x - 2, y - 2, KOM_W + 4, KOM_H + 4)) return;
    int ox = x + (KOM_W - IKONA_ROZM) / 2;
    int oy = y + 4;

    if (ik->zaznaczona)
        p_rr(x + 2, y + 1, KOM_W - 4, KOM_H - 8, 9, 0x003B82F6, 0x002563EB, 70, 0x00A5C8FF, 150, 0);

    if (ik->ikona_ma_dane) {
        ik_wlasna(ik, ox, oy);
    } else {
        switch (ik->typ) {
        case TYP_FOLDER:   ik_folder(ox, oy); break;
        case TYP_PROGRAM:  ik_program(ox, oy); break;
        case TYP_PACZKA:   ik_paczka(ox, oy); break;
        case TYP_OBRAZ:    ik_obraz(ox, oy); break;
        case TYP_TEKST:    ik_tekst(ox, oy); break;
        case TYP_KOMPUTER: ik_komputer(ox, oy); break;
        case TYP_KOSZ:     ik_kosz(ox, oy); break;
        default:           ik_inny(ik, ox, oy); break;
        }
    }

    int lw = ik->etykieta_dl * 8;
    int lx = x + (KOM_W - lw) / 2;
    int ly = y + 58;
    if (ik->zaznaczona) {
        p_rr(lx - 5, ly - 3, lw + 10, 14, 5, 0x003B82F6, 0x002563EB, 255, 0x001D4ED8, 255, 0);
        tekst_klip(lx, ly, ik->etykieta, KOLOR_BIALY);
    } else {
        tekst_klip(lx + 1, ly + 1, ik->etykieta, KOLOR_CZARNY);
        tekst_klip(lx, ly, ik->etykieta, KOLOR_BIALY);
    }
}

static void rysuj_ramke_zaznaczenia(void)
{
    if (!ramka_aktywna || !klip_przecina(ramka_x, ramka_y, ramka_w, ramka_h)) return;
    p_prost(ramka_x, ramka_y, ramka_w, ramka_h, 0x003B82F6, 60);
    p_hlinia(ramka_x, ramka_y, ramka_w, 0x0060A5FA, 220);
    p_hlinia(ramka_x, ramka_y + ramka_h - 1, ramka_w, 0x0060A5FA, 220);
    p_prost(ramka_x, ramka_y, 1, ramka_h, 0x0060A5FA, 220);
    p_prost(ramka_x + ramka_w - 1, ramka_y, 1, ramka_h, 0x0060A5FA, 220);
}

/* Hak wywolywany z rysowie.c (odtworz_fragment_tla_bufor): ikony sa czescia
 * sceny, wiec zawsze leza nad tapeta, a pod oknami i dockiem. */
void pulp_rysuj_ikony_w_obszarze(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) return;
    klip_pulp(x, y, w, h);
    if (kx2 <= kx1 || ky2 <= ky1) return;

    if (tryb == T_PRZECIAGANIE) {
        for (int i = 0; i < liczba_ikon; i++) {
            if (!ikony[i].przeciagana) continue;
            p_rr(ikony[i].cel_x + 2, ikony[i].cel_y + 1, KOM_W - 4, KOM_H - 8, 9,
                 KOLOR_BIALY, KOLOR_BIALY, 40, KOLOR_BIALY, 120, 0);
        }
    }
    for (int i = 0; i < liczba_ikon; i++)
        if (!ikony[i].przeciagana) rysuj_ikone_pulp(&ikony[i]);
    for (int i = 0; i < liczba_ikon; i++)
        if (ikony[i].przeciagana) rysuj_ikone_pulp(&ikony[i]);
    for (int i = 0; i < SYS_LICZBA; i++)
        rysuj_ikone_pulp(&sys_ikony[i]);
    rysuj_ramke_zaznaczenia();
}

/* ====================================================================
 * Odswiezanie fragmentow pulpitu (z pominieciem okien)
 *
 * Fragment pulpitu odtwarzamy tylko tam, gdzie nie ma okna - piksele okien
 * zostaja nietkniete, wiec nie trzeba przerysowywac (i rozmywac) okien.
 * ==================================================================== */
struct kr {
    int x1, y1, x2, y2;
};

static int odejmij(const struct kr *a, const struct kr *b, struct kr *out)
{
    int n = 0;
    if (b->x2 <= a->x1 || b->x1 >= a->x2 || b->y2 <= a->y1 || b->y1 >= a->y2) {
        out[0] = *a;
        return 1;
    }
    int my1 = a->y1 > b->y1 ? a->y1 : b->y1;
    int my2 = a->y2 < b->y2 ? a->y2 : b->y2;
    if (b->y1 > a->y1) {
        out[n].x1 = a->x1; out[n].y1 = a->y1; out[n].x2 = a->x2; out[n].y2 = b->y1; n++;
    }
    if (b->y2 < a->y2) {
        out[n].x1 = a->x1; out[n].y1 = b->y2; out[n].x2 = a->x2; out[n].y2 = a->y2; n++;
    }
    if (b->x1 > a->x1) {
        out[n].x1 = a->x1; out[n].y1 = my1; out[n].x2 = b->x1; out[n].y2 = my2; n++;
    }
    if (b->x2 < a->x2) {
        out[n].x1 = b->x2; out[n].y1 = my1; out[n].x2 = a->x2; out[n].y2 = my2; n++;
    }
    return n;
}

#define POLA_MAX 128

static void odswiez_pulpit_obszar(int x, int y, int w, int h)
{
    static struct kr a[POLA_MAX];
    static struct kr b[POLA_MAX];
    int x2 = x + w;
    int y2 = y + h;
    int na = 1;
    if (x < 0) x = 0;
    if (y < PASEK_GORNY_WYSOKOSC) y = PASEK_GORNY_WYSOKOSC;
    if (x2 > EKRAN_SZEROKOSC) x2 = EKRAN_SZEROKOSC;
    if (y2 > DOCK_PAS_Y) y2 = DOCK_PAS_Y;
    if (x2 <= x || y2 <= y) return;
    a[0].x1 = x; a[0].y1 = y; a[0].x2 = x2; a[0].y2 = y2;

    for (int i = 0; i < okno_liczba_okien(); i++) {
        struct okno *o = okno_pobierz_okno(i);
        struct kr ow;
        int nb = 0;
        if (!okno_widoczne(o)) continue;
        ow.x1 = o->x; ow.y1 = o->y; ow.x2 = o->x + o->szerokosc; ow.y2 = o->y + o->wysokosc;
        for (int j = 0; j < na; j++) {
            /* zostaw miejsce na 4 kawalki i na wszystkie jeszcze nieprzetworzone pola */
            if (nb + 4 + (na - j - 1) > POLA_MAX) {
                b[nb++] = a[j];
                continue;
            }
            nb += odejmij(&a[j], &ow, &b[nb]);
        }
        for (int j = 0; j < nb; j++) a[j] = b[j];
        na = nb;
        if (na == 0) return;
    }
    for (int j = 0; j < na; j++)
        odtworz_fragment_tla(a[j].x1, a[j].y1, a[j].x2 - a[j].x1, a[j].y2 - a[j].y1);
}

/* lista prostokatow do odswiezenia (scalana, gdy jest ich za duzo) */
#define PEND_MAX 80
struct pr {
    int x, y, w, h;
};
static struct pr pend[PEND_MAX];
static int pend_n;

static void pend_dodaj(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) return;
    if (pend_n >= PEND_MAX) {
        struct pr *p = &pend[PEND_MAX - 1];
        int x2 = p->x + p->w > x + w ? p->x + p->w : x + w;
        int y2 = p->y + p->h > y + h ? p->y + p->h : y + h;
        if (x < p->x) p->x = x;
        if (y < p->y) p->y = y;
        p->w = x2 - p->x;
        p->h = y2 - p->y;
        return;
    }
    pend[pend_n].x = x;
    pend[pend_n].y = y;
    pend[pend_n].w = w;
    pend[pend_n].h = h;
    pend_n++;
}

static void pend_dodaj_komorke(int x, int y)
{
    pend_dodaj(x - 2, y - 2, KOM_W + 4, KOM_H + 4);
}

/* zwraca 1, gdy ktorys odswiezany prostokat dotykal okna */
static int pend_flush(void)
{
    int dotyka = 0;
    if (pend_n > 6) {
        int x1 = pend[0].x, y1 = pend[0].y;
        int x2 = pend[0].x + pend[0].w, y2 = pend[0].y + pend[0].h;
        for (int i = 1; i < pend_n; i++) {
            if (pend[i].x < x1) x1 = pend[i].x;
            if (pend[i].y < y1) y1 = pend[i].y;
            if (pend[i].x + pend[i].w > x2) x2 = pend[i].x + pend[i].w;
            if (pend[i].y + pend[i].h > y2) y2 = pend[i].y + pend[i].h;
        }
        pend[0].x = x1; pend[0].y = y1; pend[0].w = x2 - x1; pend[0].h = y2 - y1;
        pend_n = 1;
    }
    for (int i = 0; i < pend_n; i++) {
        if (rect_dotyka_okien(pend[i].x, pend[i].y, pend[i].w, pend[i].h)) dotyka = 1;
        odswiez_pulpit_obszar(pend[i].x, pend[i].y, pend[i].w, pend[i].h);
    }
    pend_n = 0;
    return dotyka;
}

static void odswiez_caly_pulpit(void)
{
    odswiez_pulpit_obszar(0, PASEK_GORNY_WYSOKOSC, EKRAN_SZEROKOSC,
                          DOCK_PAS_Y - PASEK_GORNY_WYSOKOSC);
}

/* ====================================================================
 * Katalog domowy
 *
 * Pulpit i jego pliki (PULPIT, UKLAD.CFG) zawsze leza w katalogu domowym
 * zalogowanego uzytkownika. Najpierw wracamy na dysk systemowy (zmiana
 * napedu resetuje katalog), dopiero potem wchodzimy do domu.
 * ==================================================================== */
static int na_innym_dysku(void)
{
    return fs_is_floppy() || fs_is_cdrom() || fs_is_usb();
}

static void pulp_przejdz_do_domu(void)
{
    if (fs_has_live_image()) {
        if (!fs_is_live_ramdisk()) fs_set_device_live_ramdisk();
    } else {
        if (fs_is_floppy()) fs_set_device_floppy(0);
        if (fs_is_cdrom()) fs_set_device_cdrom(0);
        if (fs_is_usb()) fs_set_device_usb(0);
    }
    konta_wejdz_do_domu();
}

/* numer katalogu z innego dysku nie ma sensu na dysku systemowym */
static void przywroc_katalog(uint32_t katalog, int byl_inny_dysk)
{
    if (!byl_inny_dysk) fs_set_current_dir(katalog);
}

/* wchodzi do PULPIT w katalogu domowym; zwraca 1 przy sukcesie */
static int pulp_wejdz_na_pulpit(void)
{
    pulp_przejdz_do_domu();
    return cd("pulpit") == 0;
}

/* ====================================================================
 * Uklad zapisany w UKLAD.CFG
 * ==================================================================== */
int ikony_wczytaj_uklad(void)
{
    char buf[1024];
    int n;
    uint32_t stary_dir;
    int inny;

    saved_count = 0;
    if (!konta_czy_zalogowano()) return 0;

    stary_dir = fs_get_current_dir();
    inny = na_innym_dysku();
    pulp_przejdz_do_domu();
    n = read_file(PLIK_UKLAD, buf, sizeof(buf) - 1);
    przywroc_katalog(stary_dir, inny);
    if (n <= 0) return 0;
    if (n > (int)sizeof(buf) - 1) n = (int)sizeof(buf) - 1;
    buf[n] = 0;

    char *p = buf;
    while (*p && saved_count < PULPIT_MAX_ICONI) {
        while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
        if (!*p) break;

        /* format: "NAZWA x y folder"; nazwa moze zawierac spacje, wiec tniemy od konca */
        char *start = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        char *q = p;
        int spacje = 0;
        while (q > start && spacje < 3) {
            q--;
            if (*q == ' ') spacje++;
        }
        if (spacje < 3) continue;       /* uszkodzona linia */

        int dl = (int)(q - start);
        if (dl > 12) dl = 12;
        for (int j = 0; j < dl; j++) saved[saved_count].nazwa[j] = start[j];
        saved[saved_count].nazwa[dl] = 0;

        q++;
        saved[saved_count].x = parsuj_uint(&q);
        while (*q == ' ') q++;
        saved[saved_count].y = parsuj_uint(&q);
        while (*q == ' ') q++;
        saved[saved_count].jest_folder = (uint8_t)(parsuj_uint(&q) != 0 ? 1 : 0);
        saved_count++;
    }
    return saved_count > 0;
}

void ikony_zapisz_uklad(void)
{
    char buf[1024];
    int pos = 0;
    uint32_t stary_dir;
    int inny;

    if (!konta_czy_zalogowano()) return;

    for (int i = 0; i < liczba_ikon; i++) {
        int j = 0;
        if (pos > 960) break;
        while (ikony[i].nazwa[j]) {
            buf[pos++] = ikony[i].nazwa[j];
            j++;
        }
        buf[pos++] = ' ';
        zapisz_uint(buf, &pos, ikony[i].x);
        buf[pos++] = ' ';
        zapisz_uint(buf, &pos, ikony[i].y);
        buf[pos++] = ' ';
        buf[pos++] = ikony[i].jest_folder ? '1' : '0';
        buf[pos++] = '\n';
    }
    buf[pos] = 0;

    stary_dir = fs_get_current_dir();
    inny = na_innym_dysku();
    pulp_przejdz_do_domu();
    if (write_file(PLIK_UKLAD, buf, (uint32_t)pos) != 0) {
        if (create_file(PLIK_UKLAD, (uint32_t)pos) == 0)
            write_file(PLIK_UKLAD, buf, (uint32_t)pos);
    }
    przywroc_katalog(stary_dir, inny);
}

/* ====================================================================
 * Ladowanie ikon z katalogu "PULPIT" uzytkownika
 * ==================================================================== */
static uint32_t podpis_listy(int n)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < 13 && lista_fs[i].name[j]; j++)
            h = (h ^ (uint32_t)(uint8_t)lista_fs[i].name[j]) * 16777619u;
        h = (h ^ (lista_fs[i].is_directory ? 0x55u : 0xAAu)) * 16777619u;
    }
    return h;
}

/* podpis aktualnej zawartosci pulpitu - do wykrywania zmian */
static uint32_t pulpit_podpis(int *wpisy)
{
    uint32_t stary_dir = fs_get_current_dir();
    int inny = na_innym_dysku();
    int n;

    if (!konta_czy_zalogowano()) {
        *wpisy = 0;
        return 0;
    }

    if (!pulp_wejdz_na_pulpit()) {
        przywroc_katalog(stary_dir, inny);
        *wpisy = 0;
        return 0;
    }
    n = fs_list_current(lista_fs, PULPIT_MAX_WPISY);
    if (n < 0) n = 0;
    if (n > PULPIT_MAX_WPISY) n = PULPIT_MAX_WPISY;
    przywroc_katalog(stary_dir, inny);
    *wpisy = n;
    return podpis_listy(n);
}

/* biezacym katalogiem musi byc "pulpit" */
static int wczytaj_ikone_pliku(struct pulp_ikona *ik)
{
    static char buf[4096];
    char plik[20];
    int n = 0;
    int sz;

    while (ik->nazwa[n] && n < 12) {
        plik[n] = ik->nazwa[n];
        n++;
    }
    plik[n++] = '.';
    plik[n++] = 'I';
    plik[n++] = 'C';
    plik[n] = 0;
    sz = read_file(plik, buf, sizeof(buf));
    if (sz <= 0) {
        /* wariant bez rozszerzenia: GRA.ELF -> GRA.IC */
        n = 0;
        while (ik->nazwa[n] && ik->nazwa[n] != '.' && n < 12) {
            plik[n] = ik->nazwa[n];
            n++;
        }
        plik[n++] = '.';
        plik[n++] = 'I';
        plik[n++] = 'C';
        plik[n] = 0;
        sz = read_file(plik, buf, sizeof(buf));
    }
    if (sz <= 0) return 0;
    if (sz > (int)sizeof(buf)) sz = (int)sizeof(buf);

    for (int j = 0; j < 32; j++)
        for (int k = 0; k < 32; k++)
            ik->ikona_dane[j][k] = 0x00FF00FF;

    int px = 0, py = 0;
    for (int b = 0; b + 3 < sz && py < 32; b += 4) {
        uint32_t c = (uint32_t)(uint8_t)buf[b] |
                     ((uint32_t)(uint8_t)buf[b + 1] << 8) |
                     ((uint32_t)(uint8_t)buf[b + 2] << 16) |
                     ((uint32_t)(uint8_t)buf[b + 3] << 24);
        ik->ikona_dane[py][px] = c;
        px++;
        if (px >= 32) {
            px = 0;
            py++;
        }
    }
    return 1;
}

/* rozmieszcza ikony w siatce: najpierw wg zapisanego ukladu, reszta w pierwsze wolne pola */
static void uloz_na_siatce(void)
{
    uint8_t zajete[SIATKA_MAX_KOL * SIATKA_MAX_WIER];
    uint8_t ok[PULPIT_MAX_ICONI];
    int kolumn = siatka_kol();
    int wierszy = siatka_wier();

    for (int i = 0; i < SIATKA_MAX_KOL * SIATKA_MAX_WIER; i++) zajete[i] = 0;
    /* pola ikon systemowych sa zajete od poczatku */
    for (int i = 0; i < SYS_LICZBA; i++) zajmij_pole(zajete, sys_ikony[i].x, sys_ikony[i].y);

    for (int i = 0; i < liczba_ikon; i++) {
        ok[i] = 0;
        for (int s = 0; s < saved_count; s++) {
            if (!nazwy_rowne(ikony[i].nazwa, saved[s].nazwa)) continue;
            int k = kol_z_x(saved[s].x);
            int w = wier_z_y(saved[s].y);
            if (!zajete[w * SIATKA_MAX_KOL + k]) {
                zajete[w * SIATKA_MAX_KOL + k] = 1;
                ikony[i].x = x_z_kol(k);
                ikony[i].y = y_z_wier(w);
                ok[i] = 1;
            }
            break;
        }
    }
    for (int i = 0; i < liczba_ikon; i++) {
        if (ok[i]) continue;
        int znaleziono = 0;
        for (int k = 0; k < kolumn && !znaleziono; k++) {
            for (int w = 0; w < wierszy; w++) {
                if (zajete[w * SIATKA_MAX_KOL + k]) continue;
                zajete[w * SIATKA_MAX_KOL + k] = 1;
                ikony[i].x = x_z_kol(k);
                ikony[i].y = y_z_wier(w);
                znaleziono = 1;
                break;
            }
        }
        if (!znaleziono) {
            ikony[i].x = x_z_kol(kolumn - 1);
            ikony[i].y = y_z_wier(wierszy - 1);
        }
    }
}

/* przerywa interakcje i przywraca ikony na siatke (nie rysuje) */
static void anuluj_interakcje(void)
{
    if (tryb == T_PRZECIAGANIE) {
        for (int i = 0; i < liczba_ikon; i++) {
            if (!ikony[i].przeciagana) continue;
            ikony[i].x = ikony[i].px0;
            ikony[i].y = ikony[i].py0;
        }
    }
    if (tryb == T_SYS_PRZECIAGANIE && sys_press >= 0) {
        sys_ikony[sys_press].x = sys_px0;
        sys_ikony[sys_press].y = sys_py0;
    }
    tryb = T_BRAK;
    press_ikona = -1;
    sys_press = -1;
    ramka_aktywna = 0;
    for (int i = 0; i < liczba_ikon; i++) ikony[i].przeciagana = 0;
}

static void pulp_laduj_ikony(void)
{
    static char stare_nazwy[PULPIT_MAX_ICONI][13];
    static uint8_t stare_zazn[PULPIT_MAX_ICONI];
    int stare_n = liczba_ikon;
    uint32_t stary_dir = fs_get_current_dir();
    int inny = na_innym_dysku();    /* sprawdzic PRZED przejsciem na dysk systemowy */
    int n;

    for (int i = 0; i < stare_n; i++) {
        for (int j = 0; j < 13; j++) stare_nazwy[i][j] = ikony[i].nazwa[j];
        stare_zazn[i] = ikony[i].zaznaczona;
    }
    anuluj_interakcje();
    sys_ikony_init();
    ostatni_klik_ikona = -1;

    /* bez zalogowania nie ma pulpitu: brak ikon, zadnego tworzenia katalogow */
    if (!konta_czy_zalogowano()) {
        liczba_ikon = 0;
        ostatni_podpis = 0;
        ostatnie_wpisy = 0;
        return;
    }

    ikony_wczytaj_uklad();          /* czyta UKLAD.CFG z katalogu domowego */
    if (!pulp_wejdz_na_pulpit()) {
        create_dir("pulpit");
        if (cd("pulpit") != 0) {
            /* nie wolno pokazac katalogu domowego jako pulpitu */
            liczba_ikon = 0;
            ostatni_podpis = 0;
            ostatnie_wpisy = 0;
            przywroc_katalog(stary_dir, inny);
            return;
        }
    }
    n = fs_list_current(lista_fs, PULPIT_MAX_WPISY);
    if (n < 0) n = 0;
    if (n > PULPIT_MAX_WPISY) n = PULPIT_MAX_WPISY;
    ostatni_podpis = podpis_listy(n);
    ostatnie_wpisy = n;

    liczba_ikon = 0;
    for (int e = 0; e < n && liczba_ikon < PULPIT_MAX_ICONI; e++) {
        const char *nm = lista_fs[e].name;
        if (!nm[0] || nazwy_rowne(nm, ".") || nazwy_rowne(nm, "..")) continue;
        if (!lista_fs[e].is_directory && nazwa_konczy_sie_na(nm, ".IC")) continue;  /* pliki ikon */

        struct pulp_ikona *ik = &ikony[liczba_ikon];
        int j = 0;
        while (j < 12 && nm[j]) {
            ik->nazwa[j] = nm[j];
            j++;
        }
        ik->nazwa[j] = 0;
        ik->jest_folder = lista_fs[e].is_directory ? 1 : 0;
        ik->zaznaczona = 0;
        ik->przeciagana = 0;
        ik->ikona_ma_dane = 0;
        ustal_typ(ik);
        ustal_etykiete(ik);
        ik->ikona_ma_dane = (uint8_t)wczytaj_ikone_pliku(ik);
        for (int s = 0; s < stare_n; s++) {
            if (nazwy_rowne(ik->nazwa, stare_nazwy[s])) {
                ik->zaznaczona = stare_zazn[s];
                break;
            }
        }
        liczba_ikon++;
    }
    przywroc_katalog(stary_dir, inny);
    uloz_na_siatce();
}

/* ====================================================================
 * Zaznaczanie
 * ==================================================================== */

/* odznacza ikony systemowe (bez odswiezania - robi to wywolujacy) */
static void sys_odznacz(void)
{
    for (int i = 0; i < SYS_LICZBA; i++) {
        if (sys_ikony[i].zaznaczona) {
            sys_ikony[i].zaznaczona = 0;
            pend_dodaj_komorke(sys_ikony[i].x, sys_ikony[i].y);
        }
    }
}

static void ustaw_zaznaczenie_tylko(int idx)
{
    sys_odznacz();
    for (int i = 0; i < liczba_ikon; i++) {
        uint8_t nowa = (uint8_t)(i == idx);
        if (ikony[i].zaznaczona != nowa) {
            ikony[i].zaznaczona = nowa;
            pend_dodaj_komorke(ikony[i].x, ikony[i].y);
        }
    }
    pend_flush();
}

void pulp_zaznacz_wszystko(void)
{
    sys_odznacz();
    for (int i = 0; i < liczba_ikon; i++) {
        if (!ikony[i].zaznaczona) {
            ikony[i].zaznaczona = 1;
            pend_dodaj_komorke(ikony[i].x, ikony[i].y);
        }
    }
    pend_flush();
}

void pulp_odznacz_wszystko(void)
{
    ustaw_zaznaczenie_tylko(-1);
}

int pulp_liczba_zaznaczonych(void)
{
    int n = 0;
    for (int i = 0; i < liczba_ikon; i++)
        if (ikony[i].zaznaczona) n++;
    return n;
}

/* ====================================================================
 * Otwieranie
 * ==================================================================== */
static void otworz_ikone(int i)
{
    char nazwa[13];
    uint8_t typ;
    uint32_t stary_dir;
    int inny;
    if (i < 0 || i >= liczba_ikon) return;
    for (int j = 0; j < 13; j++) nazwa[j] = ikony[i].nazwa[j];
    typ = ikony[i].typ;

    stary_dir = fs_get_current_dir();
    inny = na_innym_dysku();
    if (!pulp_wejdz_na_pulpit()) {
        przywroc_katalog(stary_dir, inny);
        return;
    }
    if (typ == TYP_FOLDER) {
        if (cd(nazwa) == 0) eksplorator_plikow();
        przywroc_katalog(stary_dir, inny);
    } else if (typ == TYP_PROGRAM) {
        proces_zaladuj_elf(nazwa);
        przywroc_katalog(stary_dir, inny);
    } else if (typ == TYP_PACZKA) {
        zainstaluj_pakiet_tsi(nazwa);
        przywroc_katalog(stary_dir, inny);
        pulp_laduj_ikony();
        odswiez_caly_pulpit();
        if (okno_liczba_okien() > 0) okno_odrysuj_wszystkie();
    } else {
        notatnik_otworz_plik(nazwa);
        przywroc_katalog(stary_dir, inny);
    }
}

/* dwuklik na ikonie systemowej */
static void sys_otworz(int i)
{
    if (i == SYS_KOMPUTER) moj_komputer_otworz();
    /* Kosz: brak akcji po dwukliku, pliki przeciaga sie na niego z menedzera */
}

void pulp_otworz_zaznaczona(void)
{
    for (int i = 0; i < liczba_ikon; i++) {
        if (ikony[i].zaznaczona) {
            otworz_ikone(i);
            return;
        }
    }
    for (int i = 0; i < SYS_LICZBA; i++) {
        if (sys_ikony[i].zaznaczona) {
            sys_otworz(i);
            return;
        }
    }
}

/* ====================================================================
 * Publiczne API pulpitu
 * ==================================================================== */
void pulp_init(void)
{
    anuluj_interakcje();
    liczba_ikon = 0;
    sys_rozlozone = 0;
    sys_kosz_podswietlony = 0;
    sys_ostatni_klik = -1;
    for (int i = 0; i < SYS_LICZBA; i++) sys_ikony[i].zaznaczona = 0;
    pulp_laduj_ikony();
    odswiez_caly_pulpit();
}

void pulp_rysuj_ikony(void)
{
    odswiez_caly_pulpit();
}

void pulp_odswiez(void)
{
    int n = 0;
    uint32_t h;
    if (tryb != T_BRAK) return;          /* flaga zostaje - odswiezymy po interakcji */
    pulp_trzeba_odswiezyc = 0;
    h = pulpit_podpis(&n);
    if (h == ostatni_podpis && n == ostatnie_wpisy) return;   /* nic sie nie zmienilo */
    pulp_laduj_ikony();
    odswiez_caly_pulpit();
    if (okno_liczba_okien() > 0) okno_odrysuj_wszystkie();
}

uint8_t pulp_czy_trzeba_odswiezyc(void)
{
    return pulp_trzeba_odswiezyc;
}

void pulp_zglosz_zmiane(void)
{
    pulp_trzeba_odswiezyc = 1;
}

void pulp_przelicz_uklad(void)
{
    if (tryb != T_BRAK) return;
    pulp_laduj_ikony();
}

/* ====================================================================
 * Mysz
 * ==================================================================== */
int pulp_mouse_press(int x, int y)
{
    int s;

    /* zgubione zwolnienie przeciagania z eksploratora - sprzatamy bez upuszczania */
    if (eksplorator_przeciaganie_aktywne()) {
        eksplorator_zakoncz_przeciaganie(0, x, y);
        if (sys_kosz_podswietlony) {
            sys_kosz_podswietlony = 0;
            pend_dodaj_komorke(sys_ikony[SYS_KOSZ].x, sys_ikony[SYS_KOSZ].y);
            pend_flush();
        }
    }

    if (tryb != T_BRAK) {
        /* zgubione zwolnienie przycisku - sprzatamy po poprzedniej interakcji */
        anuluj_interakcje();
        odswiez_caly_pulpit();
    }
    if (y < PASEK_GORNY_WYSOKOSC) return 0;
    if (menu_start_czy_w_docku(x, y)) return 0;
    if (punkt_w_oknie(x, y)) return 0;

    press_x = x;
    press_y = y;

    /* ikony systemowe: Moj komputer, Kosz */
    s = sys_trafienie(x, y);
    if (s >= 0) {
        ustaw_zaznaczenie_tylko(-1);
        sys_ikony[s].zaznaczona = 1;
        pend_dodaj_komorke(sys_ikony[s].x, sys_ikony[s].y);
        pend_flush();
        sys_press = s;
        ostatni_klik_ikona = -1;
        tryb = T_SYS_CZEKA;
        return 1;
    }

    for (int i = liczba_ikon - 1; i >= 0; i--) {
        if (!w_ikonie(&ikony[i], x, y)) continue;
        press_ikona = i;
        sys_ostatni_klik = -1;
        tryb = T_IKONA_CZEKA;
        if (!ikony[i].zaznaczona) ustaw_zaznaczenie_tylko(i);
        return 1;
    }

    /* puste miejsce: czyscimy zaznaczenie, ewentualnie zacznie sie ramka */
    press_ikona = -1;
    tryb = T_PUSTE_CZEKA;
    ostatni_klik_ikona = -1;
    sys_ostatni_klik = -1;
    ustaw_zaznaczenie_tylko(-1);
    return 1;
}

/* przesuwa zaznaczone ikony o (mx - press_x, my - press_y) */
static void przeciaganie_ruch(int mx, int my)
{
    int dx = mx - press_x;
    int dy = my - press_y;
    int minx = 100000, maxx = -100000, miny = 100000, maxy = -100000;
    int zmiana = 0;

    for (int i = 0; i < liczba_ikon; i++) {
        if (!ikony[i].przeciagana) continue;
        if (ikony[i].px0 < minx) minx = ikony[i].px0;
        if (ikony[i].px0 + KOM_W > maxx) maxx = ikony[i].px0 + KOM_W;
        if (ikony[i].py0 < miny) miny = ikony[i].py0;
        if (ikony[i].py0 + KOM_H > maxy) maxy = ikony[i].py0 + KOM_H;
    }
    if (maxx < minx) return;
    if (dx < -minx) dx = -minx;
    if (dx > EKRAN_SZEROKOSC - maxx) dx = EKRAN_SZEROKOSC - maxx;
    if (dy < PASEK_GORNY_WYSOKOSC - miny) dy = PASEK_GORNY_WYSOKOSC - miny;
    if (dy > DOCK_PAS_Y - maxy) dy = DOCK_PAS_Y - maxy;

    for (int i = 0; i < liczba_ikon; i++) {
        if (!ikony[i].przeciagana) continue;
        if (ikony[i].x != ikony[i].px0 + dx || ikony[i].y != ikony[i].py0 + dy) zmiana = 1;
    }
    if (!zmiana) return;

    for (int i = 0; i < liczba_ikon; i++) {
        if (!ikony[i].przeciagana) continue;
        pend_dodaj_komorke(ikony[i].x, ikony[i].y);
        pend_dodaj_komorke(ikony[i].cel_x, ikony[i].cel_y);
        ikony[i].x = ikony[i].px0 + dx;
        ikony[i].y = ikony[i].py0 + dy;
    }

    /* wyznacz pola docelowe: najblizsze wolne pole siatki */
    {
        uint8_t zajete[SIATKA_MAX_KOL * SIATKA_MAX_WIER];
        for (int i = 0; i < SIATKA_MAX_KOL * SIATKA_MAX_WIER; i++) zajete[i] = 0;
        for (int i = 0; i < SYS_LICZBA; i++) zajmij_pole(zajete, sys_ikony[i].x, sys_ikony[i].y);
        for (int i = 0; i < liczba_ikon; i++) {
            if (ikony[i].przeciagana) continue;
            zajmij_pole(zajete, ikony[i].x, ikony[i].y);
        }
        for (int i = 0; i < liczba_ikon; i++) {
            if (!ikony[i].przeciagana) continue;
            int best = najblizsze_wolne(zajete, kol_z_x(ikony[i].x), wier_z_y(ikony[i].y));
            zajete[best] = 1;
            ikony[i].cel_x = x_z_kol(best % SIATKA_MAX_KOL);
            ikony[i].cel_y = y_z_wier(best / SIATKA_MAX_KOL);
        }
    }

    for (int i = 0; i < liczba_ikon; i++) {
        if (!ikony[i].przeciagana) continue;
        pend_dodaj_komorke(ikony[i].x, ikony[i].y);
        pend_dodaj_komorke(ikony[i].cel_x, ikony[i].cel_y);
    }
    pend_flush();
}

static void ramka_ruch(int mx, int my)
{
    int cx = mx;
    int cy = my;
    int sx = press_x;
    int sy = press_y;
    int nx, ny, nw, nh;
    int dol = DOCK_PAS_Y - 1;

    if (cx < 0) cx = 0;
    if (cx > EKRAN_SZEROKOSC - 1) cx = EKRAN_SZEROKOSC - 1;
    if (cy < PASEK_GORNY_WYSOKOSC) cy = PASEK_GORNY_WYSOKOSC;
    if (cy > dol) cy = dol;
    if (sx < 0) sx = 0;
    if (sx > EKRAN_SZEROKOSC - 1) sx = EKRAN_SZEROKOSC - 1;
    if (sy < PASEK_GORNY_WYSOKOSC) sy = PASEK_GORNY_WYSOKOSC;
    if (sy > dol) sy = dol;

    nx = sx < cx ? sx : cx;
    ny = sy < cy ? sy : cy;
    nw = pulp_abs(cx - sx) + 1;
    nh = pulp_abs(cy - sy) + 1;
    if (ramka_aktywna && nx == ramka_x && ny == ramka_y && nw == ramka_w && nh == ramka_h) return;

    if (ramka_aktywna) pend_dodaj(ramka_x, ramka_y, ramka_w, ramka_h);
    ramka_x = nx;
    ramka_y = ny;
    ramka_w = nw;
    ramka_h = nh;
    ramka_aktywna = 1;
    pend_dodaj(nx, ny, nw, nh);

    for (int i = 0; i < liczba_ikon; i++) {
        int ix = ikony[i].x + 4;
        int iy = ikony[i].y + 2;
        int iw = KOM_W - 8;
        int ih = KOM_H - 10;
        uint8_t trafiona = (uint8_t)(nx < ix + iw && nx + nw > ix && ny < iy + ih && ny + nh > iy);
        if (trafiona != ikony[i].zaznaczona) {
            ikony[i].zaznaczona = trafiona;
            pend_dodaj_komorke(ikony[i].x, ikony[i].y);
        }
    }
    pend_flush();
}

void pulp_mouse_ruch(int x, int y)
{
    /* podswietlenie kosza podczas przeciagania pliku z eksploratora */
    if (eksplorator_przeciaganie_aktywne()) {
        int nad = kosz_trafiony(x, y);
        if (nad != sys_kosz_podswietlony) {
            sys_kosz_podswietlony = nad;
            pend_dodaj_komorke(sys_ikony[SYS_KOSZ].x, sys_ikony[SYS_KOSZ].y);
            pend_flush();
        }
    }

    if (tryb == T_BRAK) return;

    if (tryb == T_IKONA_CZEKA) {
        if (pulp_abs(x - press_x) < PROG_PRZECIAGANIA && pulp_abs(y - press_y) < PROG_PRZECIAGANIA)
            return;
        for (int i = 0; i < liczba_ikon; i++) {
            ikony[i].przeciagana = ikony[i].zaznaczona;
            ikony[i].px0 = ikony[i].x;
            ikony[i].py0 = ikony[i].y;
            ikony[i].cel_x = ikony[i].x;
            ikony[i].cel_y = ikony[i].y;
        }
        ostatni_klik_ikona = -1;
        tryb = T_PRZECIAGANIE;
    }
    if (tryb == T_PRZECIAGANIE) {
        przeciaganie_ruch(x, y);
        return;
    }

    if (tryb == T_SYS_CZEKA) {
        if (pulp_abs(x - press_x) < PROG_PRZECIAGANIA && pulp_abs(y - press_y) < PROG_PRZECIAGANIA)
            return;
        sys_px0 = sys_ikony[sys_press].x;
        sys_py0 = sys_ikony[sys_press].y;
        sys_ostatni_klik = -1;
        tryb = T_SYS_PRZECIAGANIE;
    }
    if (tryb == T_SYS_PRZECIAGANIE) {
        int nx = sys_px0 + (x - press_x);
        int ny = sys_py0 + (y - press_y);
        if (nx < SIATKA_X0) nx = SIATKA_X0;
        if (ny < PASEK_GORNY_WYSOKOSC) ny = PASEK_GORNY_WYSOKOSC;
        if (nx + KOM_W > EKRAN_SZEROKOSC) nx = EKRAN_SZEROKOSC - KOM_W;
        if (ny + KOM_H > DOCK_PAS_Y) ny = DOCK_PAS_Y - KOM_H;
        if (sys_ikony[sys_press].x != nx || sys_ikony[sys_press].y != ny) {
            pend_dodaj_komorke(sys_ikony[sys_press].x, sys_ikony[sys_press].y);
            sys_ikony[sys_press].x = nx;
            sys_ikony[sys_press].y = ny;
            pend_dodaj_komorke(nx, ny);
            pend_flush();
        }
        return;
    }

    if (tryb == T_PUSTE_CZEKA) {
        if (pulp_abs(x - press_x) < PROG_PRZECIAGANIA && pulp_abs(y - press_y) < PROG_PRZECIAGANIA)
            return;
        tryb = T_RAMKA;
        ramka_aktywna = 0;
    }
    if (tryb == T_RAMKA) ramka_ruch(x, y);
}

void pulp_mouse_release(int x, int y)
{
    /* upuszczenie pliku z eksploratora: na koszu usuwa plik, gdziekolwiek indziej nic nie robi */
    if (eksplorator_przeciaganie_aktywne()) {
        int nad = kosz_trafiony(x, y);
        sys_kosz_podswietlony = 0;
        eksplorator_zakoncz_przeciaganie(nad, x, y);
        pend_dodaj_komorke(sys_ikony[SYS_KOSZ].x, sys_ikony[SYS_KOSZ].y);
        pend_flush();
        return;
    }

    if (tryb == T_PRZECIAGANIE) {
        int dotyka;
        for (int i = 0; i < liczba_ikon; i++) {
            if (!ikony[i].przeciagana) continue;
            pend_dodaj_komorke(ikony[i].x, ikony[i].y);
            pend_dodaj_komorke(ikony[i].cel_x, ikony[i].cel_y);
            ikony[i].x = ikony[i].cel_x;       /* przyciagniecie do siatki */
            ikony[i].y = ikony[i].cel_y;
            ikony[i].przeciagana = 0;
        }
        tryb = T_BRAK;
        press_ikona = -1;
        dotyka = pend_flush();
        if (dotyka && okno_liczba_okien() > 0) okno_odrysuj_wszystkie();
        ikony_zapisz_uklad();
        return;
    }

    if (tryb == T_SYS_PRZECIAGANIE) {
        int i = sys_press;
        tryb = T_BRAK;
        sys_press = -1;
        if (i < 0 || i >= SYS_LICZBA) return;
        pend_dodaj_komorke(sys_ikony[i].x, sys_ikony[i].y);
        sys_przyciagnij(i);
        pend_dodaj_komorke(sys_ikony[i].x, sys_ikony[i].y);
        if (pend_flush() && okno_liczba_okien() > 0) okno_odrysuj_wszystkie();
        return;
    }

    if (tryb == T_SYS_CZEKA) {
        int i = sys_press;
        tryb = T_BRAK;
        sys_press = -1;
        if (i < 0) return;
        if (sys_ostatni_klik == i) {
            int dt = czas_sekundy() - sys_klik_czas;
            if (dt < 0) dt += 86400;
            if (dt <= 1) {
                sys_ostatni_klik = -1;
                sys_otworz(i);
                return;
            }
        }
        sys_ostatni_klik = i;
        sys_klik_czas = czas_sekundy();
        return;
    }

    if (tryb == T_IKONA_CZEKA) {
        int i = press_ikona;
        int dwuklik = 0;
        tryb = T_BRAK;
        press_ikona = -1;
        if (i < 0 || i >= liczba_ikon) return;

        if (ostatni_klik_ikona == i) {
            int dt = czas_sekundy() - ostatni_klik_czas;
            if (dt < 0) dt += 86400;
            dwuklik = dt <= 1;
        }
        if (dwuklik) {
            ostatni_klik_ikona = -1;
            otworz_ikone(i);
            return;
        }
        if (pulp_liczba_zaznaczonych() > 1 || !ikony[i].zaznaczona) ustaw_zaznaczenie_tylko(i);
        ostatni_klik_ikona = i;
        ostatni_klik_czas = czas_sekundy();
        return;
    }

    if (tryb == T_RAMKA) {
        if (ramka_aktywna) {
            ramka_aktywna = 0;
            pend_dodaj(ramka_x, ramka_y, ramka_w, ramka_h);
            pend_flush();
        }
        tryb = T_BRAK;
        return;
    }

    if (tryb == T_PUSTE_CZEKA) tryb = T_BRAK;
}