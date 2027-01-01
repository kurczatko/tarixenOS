/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <graphics/eksplorator_plikow.h>
#include <graphics/okno.h>
#include <graphics/rysowanie.h>
#include <graphics/czcionka.h>
#include <fs/system_plikow.h>
#include <kernel/apps/installer.h>
#include <kernel/apps/notatnik.h>
#include <drivers/input/keyboard.h>
#include <tools/cc_os.h>
#include <drivers/storage/floppy.h>
#include <drivers/audio/mp3_dec.h>
#include <drivers/storage/plyty.h>
#include <drivers/usb/storage/storage.h>
#include <kernel/core/proces.h>
#include <kernel/loader/loader.h>
#include <kernel/sys/zegar.h>
#include <user/konta.h>

/* hak z pulpit.c: odswiezenie pulpitu po zmianie plikow */
void pulp_zglosz_zmiane(void);

/* z user/konta.c: wejscie do katalogu domowego zalogowanego uzytkownika */
int konta_wejdz_do_domu(void);

/* ------------------------------------------------------------------ */
/*  Stale layoutu (wszystko liczone wzgledem lewego-gornego rogu       */
/*  obszaru zawartosci okna)                                           */
/* ------------------------------------------------------------------ */

#define ORG_X      8
#define ORG_Y      30

#define CHAR_W     8      /* szerokosc znaku czcionki chicago (przyblizona) */

#define TB_H       28     /* pasek narzedzi */
#define BTN_Y      3
#define BTN_H      22
#define TAB_Y      31     /* zakladki napedow */
#define TAB_H      18
#define HDR_Y      52     /* naglowek kolumn */
#define HDR_H      16
#define LIST_Y     68     /* poczatek listy plikow */
#define ROW_H      18
#define FOOT_H     18     /* pasek statusu na dole */
#define SCROLL_W   14

#define DLG_W      220
#define DLG_H      76
#define DLG_Y      (LIST_Y + 10)

/* Paleta */
#define K_TLO          0x00FFFFFF
#define K_PASEK        0x00E2E8F0
#define K_ZEBRA        0x00F1F5F9
#define K_LINIA        0x00CBD5E1
#define K_PRZYCISK     0x00334155
#define K_PRZYCISK_OFF 0x0094A3B8
#define K_AKCENT       0x003B82F6
#define K_USUN         0x00DC2626
#define K_TEKST        0x000F172A
#define K_SZARY        0x0064748B
#define K_BIALY        0x00FFFFFF
#define K_FOLDER       0x00F59E0B
#define K_FOLDER_TAB   0x00D97706
#define K_PLIK_RAMKA   0x0094A3B8

/* ------------------------------------------------------------------ */
/*  Stan                                                               */
/* ------------------------------------------------------------------ */

struct okno pliki;
static int wybrany_element = -1;
static struct fs_entry_info lista_plikow[24];
static int liczba_plikow;
uint8_t tryb_tworz;                 /* 0 brak, 1 folder, 2 txt, 3 c */
static char nazwa_nowego[9];
static int dlugosc_nazwy;
static char status_plikow[32];
static int urzadzenie = 0;          /* 0 dysk, 1 dyskietka, 2 cd, 3 usb */
static int przewiniecie = 0;        /* indeks pierwszego widocznego wiersza */
static int tresc_w = 300;           /* rozmiar zawartosci z ostatniego rysowania */
static int tresc_h = 300;

/* przeciaganie pliku na kosz (pulpit) */
#define CZAS_BRAK (-100000)
static uint8_t drag_aktywne;
static int drag_sx;                 /* pozycja startowa na ekranie */
static int drag_sy;
static uint32_t drag_katalog;       /* katalog, z ktorego pochodzi plik */
static char drag_nazwa[13];

/* wykrywanie dwukliku w eksploratorze */
static int ostatni_klik_idx = -1;
static int ostatni_klik_t = CZAS_BRAK;

enum typ_pliku {
    TYP_INNY = 0, TYP_TXT, TYP_C, TYP_OBRAZ, TYP_TSI, TYP_ELF, TYP_AUDIO
};

struct przycisk {
    const char *etykieta;
    int szer;
};

static const struct przycisk przyciski[] = {
    { "<",       24 },   /* 0: folder wyzej */
    { "+FOLDER", 72 },   /* 1 */
    { "+TXT",    48 },   /* 2 */
    { "+C",      32 },   /* 3 */
    { "USUN",    48 },   /* 4 */
};
#define LICZBA_PRZYCISKOW 5

static const char *nazwy_zakladek[4] = { "DYSK", "DYSKIETKA", "CD-ROM", "USB" };

/* ------------------------------------------------------------------ */
/*  Pomocnicze                                                         */
/* ------------------------------------------------------------------ */

static int dlugosc_tekstu(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

/* Porownanie konca nazwy z rozszerzeniem, bez wzgledu na wielkosc liter. */
static int ma_rozszerzenie(const char *nazwa, const char *rozszerzenie)
{
    int dlugosc = 0;
    int rozszerzenie_dlugosc = 0;
    while (nazwa[dlugosc]) dlugosc++;
    while (rozszerzenie[rozszerzenie_dlugosc]) rozszerzenie_dlugosc++;
    if (dlugosc < rozszerzenie_dlugosc) return 0;
    for (int i = 0; i < rozszerzenie_dlugosc; i++) {
        char znak = nazwa[dlugosc - rozszerzenie_dlugosc + i];
        char oczekiwany = rozszerzenie[i];
        if (znak >= 'a' && znak <= 'z') znak -= 'a' - 'A';
        if (oczekiwany >= 'a' && oczekiwany <= 'z') oczekiwany -= 'a' - 'A';
        if (znak != oczekiwany) return 0;
    }
    return 1;
}

/* Pliki obrazow, ktore mozna ustawic jako tapete (dekoder img_decode). */
static int jest_obrazem(const char *nazwa)
{
    return ma_rozszerzenie(nazwa, ".BMP") || ma_rozszerzenie(nazwa, ".PNG") ||
           ma_rozszerzenie(nazwa, ".JPG") || ma_rozszerzenie(nazwa, ".JPEG") ||
           ma_rozszerzenie(nazwa, ".GIF");
}

static enum typ_pliku rozpoznaj_typ(const char *nazwa)
{
    if (ma_rozszerzenie(nazwa, ".C")) return TYP_C;
    if (ma_rozszerzenie(nazwa, ".TXT")) return TYP_TXT;
    if (jest_obrazem(nazwa)) return TYP_OBRAZ;
    if (ma_rozszerzenie(nazwa, ".TSI")) return TYP_TSI;
    if (ma_rozszerzenie(nazwa, ".ELF")) return TYP_ELF;
    if (ma_rozszerzenie(nazwa, ".MP3")) return TYP_AUDIO;
    return TYP_INNY;
}

static const char *etykieta_typu(enum typ_pliku t)
{
    switch (t) {
    case TYP_TXT:   return "TEKST";
    case TYP_C:     return "KOD C";
    case TYP_OBRAZ: return "OBRAZ";
    case TYP_TSI:   return "PACZKA";
    case TYP_ELF:   return "PROGRAM";
    case TYP_AUDIO: return "MP3 AUDIO";
    default:        return "PLIK";
    }
}

static unsigned int kolor_typu(enum typ_pliku t)
{
    switch (t) {
    case TYP_TXT:   return 0x003B82F6;
    case TYP_C:     return 0x0016A34A;
    case TYP_OBRAZ: return 0x009333EA;
    case TYP_TSI:   return 0x00F97316;
    case TYP_ELF:   return 0x00475569;
    case TYP_AUDIO: return 0x000EA5E9;
    default:        return 0x0094A3B8;
    }
}

/* Zapisuje tekst statusu w status_plikow (obciete do rozmiaru bufora). */
static void ustaw_status(const char *tekst)
{
    int j = 0;
    while (tekst[j] && j < (int)sizeof(status_plikow) - 1) {
        status_plikow[j] = tekst[j];
        j++;
    }
    status_plikow[j] = 0;
}

/* Buduje nazwe "nazwa.ext" z bufora nazwy nowego pliku. */
static void zbuduj_nazwe(char *out, const char *ext)
{
    int i;
    for (i = 0; i < dlugosc_nazwy; i++) out[i] = nazwa_nowego[i];
    out[i++] = '.';
    for (int k = 0; ext[k]; k++) out[i++] = ext[k];
    out[i] = 0;
}

static void dopisz(char *buf, int *poz, int max, const char *s)
{
    while (*s && *poz < max - 1) buf[(*poz)++] = *s++;
    buf[*poz] = 0;
}

static void dopisz_liczbe(char *buf, int *poz, int max, int n)
{
    char tmp[12];
    int d = 0;
    if (n < 0) n = 0;
    if (n == 0) tmp[d++] = '0';
    while (n > 0 && d < 11) { tmp[d++] = (char)('0' + n % 10); n /= 10; }
    while (d > 0 && *poz < max - 1) buf[(*poz)++] = tmp[--d];
    buf[*poz] = 0;
}

static void ustaw_status_bledu_elf(int blad)
{
    char tekst[32];
    int poz = 0;
    dopisz(tekst, &poz, (int)sizeof(tekst), "ELF BLAD ");
    if (blad < 0) {
        dopisz(tekst, &poz, (int)sizeof(tekst), "-");
        blad = -blad;
    }
    dopisz_liczbe(tekst, &poz, (int)sizeof(tekst), blad);
    ustaw_status(tekst);
}

static int ekspl_sekundy(void)
{
    char c[9];
    int gg, mm, ss;

    if (!zegar_pobierz(c)) return CZAS_BRAK;
    if (c[2] != ':' || c[5] != ':') return CZAS_BRAK;
    if (c[0] < '0' || c[0] > '9' || c[1] < '0' || c[1] > '9') return CZAS_BRAK;
    if (c[3] < '0' || c[3] > '9' || c[4] < '0' || c[4] > '9') return CZAS_BRAK;
    if (c[6] < '0' || c[6] > '9' || c[7] < '0' || c[7] > '9') return CZAS_BRAK;

    gg = (c[0] - '0') * 10 + (c[1] - '0');
    mm = (c[3] - '0') * 10 + (c[4] - '0');
    ss = (c[6] - '0') * 10 + (c[7] - '0');
    return gg * 3600 + mm * 60 + ss;
}

static int czy_dwuklik(int idx, int teraz)
{
    int dt;

    if (idx != ostatni_klik_idx) return 0;
    if (teraz == CZAS_BRAK || ostatni_klik_t == CZAS_BRAK) return 1;

    dt = teraz - ostatni_klik_t;
    if (dt < 0) dt += 86400;            /* przejscie przez polnoc */
    return dt <= 2;
}

static void zapomnij_ostatni_klik(void)
{
    ostatni_klik_idx = -1;
    ostatni_klik_t = CZAS_BRAK;
}

static int widoczne_wiersze(void)
{
    int r = (tresc_h - LIST_Y - FOOT_H) / ROW_H;
    return r < 1 ? 1 : r;
}

static void ogranicz_przewiniecie(void)
{
    int max_przew = liczba_plikow - widoczne_wiersze();
    if (max_przew < 0) max_przew = 0;
    if (przewiniecie > max_przew) przewiniecie = max_przew;
    if (przewiniecie < 0) przewiniecie = 0;
}

static void pokaz_wybrany(void)
{
    int w = widoczne_wiersze();
    if (wybrany_element < 0) return;
    if (wybrany_element < przewiniecie) przewiniecie = wybrany_element;
    if (wybrany_element >= przewiniecie + w) przewiniecie = wybrany_element - w + 1;
    ogranicz_przewiniecie();
}

/* Zakladki napedow: dysk jest zawsze, reszta gdy podlaczona. */
static int zbierz_zakladki(int ids[4])
{
    int n = 0;
    ids[n++] = 0;
    if (floppy_present() || urzadzenie == 1) ids[n++] = 1;
    if (plyty_present() || urzadzenie == 2) ids[n++] = 2;
    if (usb_storage_present() || urzadzenie == 3) ids[n++] = 3;
    return n;
}

static int zakladka_szer(int id)
{
    return dlugosc_tekstu(nazwy_zakladek[id]) * CHAR_W + 16;
}

static int zakladka_x(const int *ids, int k)
{
    int x = 6;
    for (int j = 0; j < k; j++) x += zakladka_szer(ids[j]) + 4;
    return x;
}

static int przycisk_x(int i)
{
    int x = 6;
    for (int k = 0; k < i; k++) x += przyciski[k].szer + 4;
    if (i == 4) x += 8;   /* odstep przed USUN */
    return x;
}

static void ustaw_urzadzenie(int dev)
{
    urzadzenie = dev;
    if (dev == 0 && fs_has_live_image()) {
        if (fs_set_device_live_ramdisk() != 0) ustaw_status("BLAD: LIVE RAM");
    } else {
        fs_set_device_floppy(dev == 1);
        fs_set_device_cdrom(dev == 2);
        fs_set_device_usb(dev == 3);
    }
    fs_reset_directory();
    wybrany_element = -1;
    przewiniecie = 0;
    zapomnij_ostatni_klik();
}

/* ------------------------------------------------------------------ */
/*  Przeciaganie na kosz                                               */
/* ------------------------------------------------------------------ */

/* Czy trwa przeciaganie pliku z tego okna (pulpit pyta przy ruchu i zwolnieniu). */
int eksplorator_przeciaganie_aktywne(void)
{
    return drag_aktywne;
}

/* Wywolywane przez pulpit przy zwolnieniu przycisku (nad_koszem = 1, gdy kursor
 * byl nad koszem). Usuwa plik tylko wtedy, gdy przeciagniecie bylo wyrazne
 * (co najmniej kilka pikseli) i katalog nie zmienil sie w miedzyczasie. */
void eksplorator_zakoncz_przeciaganie(int nad_koszem, int x, int y)
{
    int dx;
    int dy;
    if (!drag_aktywne) return;
    drag_aktywne = 0;
    if (!nad_koszem) return;

    dx = x - drag_sx;
    if (dx < 0) dx = -dx;
    dy = y - drag_sy;
    if (dy < 0) dy = -dy;
    if (dx + dy < 6) return;

    if (fs_get_current_dir() != drag_katalog) {
        ustaw_status("BLAD: ZLE MIEJSCE");
    } else if (delete_file(drag_nazwa) == 0) {
        ustaw_status("USUNIETO");
        wybrany_element = -1;
    } else {
        ustaw_status("NIE MOZNA USUNAC");
    }
    ogranicz_przewiniecie();
    pulp_zglosz_zmiane();
    okno_narysuj(&pliki);
}

/* Zapamietuje plik, ktory zaczeto przeciagac (wiersz idx, wspolrzedne ekranu). */
static void drag_start(int idx, int px, int py)
{
    int i = 0;
    drag_aktywne = 1;
    drag_sx = pliki.x + px;
    drag_sy = pliki.y + py;
    drag_katalog = fs_get_current_dir();
    while (i < 12 && lista_plikow[idx].name[i]) {
        drag_nazwa[i] = lista_plikow[idx].name[i];
        i++;
    }
    drag_nazwa[i] = 0;
}

/* ------------------------------------------------------------------ */
/*  Rysowanie                                                          */
/* ------------------------------------------------------------------ */

static void rysuj_przycisk(int x, int y, int w, int h, const char *tekst,
                           unsigned int tlo, unsigned int kolor_tekstu)
{
    int tx = x + (w - dlugosc_tekstu(tekst) * CHAR_W) / 2;
    int ty = y + (h - 8) / 2;
    rysuj_prostokat(x, y, w, h, tlo);
    rysuj_tekst_chicago(tx, ty, tekst, kolor_tekstu);
}

static void rysuj_ikone(int x, int y, int katalog, enum typ_pliku t)
{
    if (katalog) {
        rysuj_prostokat(x, y + 2, 6, 4, K_FOLDER_TAB);
        rysuj_prostokat(x, y + 5, 14, 9, K_FOLDER);
        rysuj_prostokat(x, y + 5, 14, 1, 0x00FCD34D);
        return;
    }
    rysuj_prostokat(x + 2, y, 10, 14, K_PLIK_RAMKA);
    rysuj_prostokat(x + 3, y + 1, 8, 12, K_BIALY);
    rysuj_prostokat(x + 4, y + 3, 6, 1, K_LINIA);
    rysuj_prostokat(x + 4, y + 5, 4, 1, K_LINIA);
    rysuj_prostokat(x + 3, y + 8, 8, 5, kolor_typu(t));
}

static void rysuj_dialog_nazwy(int x, int y, int szerokosc)
{
    const char *tytul = "NOWY FOLDER";
    const char *ext = "";
    int dx = x + (szerokosc - DLG_W) / 2;
    int dy = y + DLG_Y;

    if (tryb_tworz == 2) { tytul = "NOWY PLIK TXT"; ext = ".TXT"; }
    else if (tryb_tworz == 3) { tytul = "NOWY PLIK C"; ext = ".C"; }

    rysuj_prostokat(dx + 3, dy + 3, DLG_W, DLG_H, K_PRZYCISK_OFF);   /* cien */
    rysuj_prostokat(dx, dy, DLG_W, DLG_H, K_PRZYCISK);                /* ramka */
    rysuj_prostokat(dx, dy, DLG_W, 18, K_AKCENT);
    rysuj_tekst_chicago(dx + 8, dy + 5, tytul, K_BIALY);
    rysuj_prostokat(dx + 1, dy + 18, DLG_W - 2, DLG_H - 19, K_TLO);

    rysuj_tekst_chicago(dx + 8, dy + 26, "NAZWA:", K_SZARY);
    rysuj_tekst_chicago(dx + DLG_W - 8 - dlugosc_tekstu(ext) * CHAR_W, dy + 26, ext, K_SZARY);

    rysuj_prostokat(dx + 8, dy + 38, DLG_W - 16, 16, K_AKCENT);
    rysuj_prostokat(dx + 9, dy + 39, DLG_W - 18, 14, K_BIALY);
    rysuj_tekst_chicago(dx + 12, dy + 43, nazwa_nowego, K_TEKST);
    rysuj_prostokat(dx + 12 + dlugosc_nazwy * CHAR_W, dy + 42, 2, 10, K_AKCENT);   /* kursor */

    rysuj_tekst_chicago(dx + 8, dy + 60, "ENTER=OK  ESC=ANULUJ", K_SZARY);
}

static void rysuj_zawartosc_plikow(int x, int y, int szerokosc, int wysokosc)
{
    int ids[4];
    int n_zakl;
    int wiersze;
    int lista_szer;
    char stopka[40];
    int sp = 0;

    tresc_w = szerokosc;
    tresc_h = wysokosc;
    liczba_plikow = fs_list_current(lista_plikow, 24);
    ogranicz_przewiniecie();
    wiersze = widoczne_wiersze();
    lista_szer = szerokosc - SCROLL_W;

    /* tlo */
    rysuj_prostokat(x, y, szerokosc, wysokosc, K_TLO);

    /* pasek narzedzi */
    rysuj_prostokat(x, y, szerokosc, TB_H, K_PASEK);
    rysuj_prostokat(x, y + TB_H, szerokosc, 1, K_LINIA);
    for (int i = 0; i < LICZBA_PRZYCISKOW; i++) {
        unsigned int tlo = K_PRZYCISK;
        if (i >= 1 && i <= 3) tlo = K_AKCENT;
        if (i == 4) tlo = (wybrany_element >= 0 && wybrany_element < liczba_plikow)
                              ? K_USUN : K_PRZYCISK_OFF;
        rysuj_przycisk(x + przycisk_x(i), y + BTN_Y, przyciski[i].szer, BTN_H,
                       przyciski[i].etykieta, tlo, K_BIALY);
    }

    /* zakladki napedow */
    n_zakl = zbierz_zakladki(ids);
    for (int k = 0; k < n_zakl; k++) {
        int aktywna = (ids[k] == urzadzenie);
        rysuj_przycisk(x + zakladka_x(ids, k), y + TAB_Y, zakladka_szer(ids[k]), TAB_H,
                       nazwy_zakladek[ids[k]],
                       aktywna ? K_PRZYCISK : K_PASEK,
                       aktywna ? K_BIALY : K_TEKST);
    }
    rysuj_prostokat(x, y + TAB_Y + TAB_H, szerokosc, 2, K_PRZYCISK);

    /* naglowek kolumn */
    rysuj_prostokat(x, y + HDR_Y, szerokosc, HDR_H, K_PASEK);
    rysuj_tekst_chicago(x + 28, y + HDR_Y + 4, "NAZWA", K_SZARY);
    rysuj_tekst_chicago(x + lista_szer - 7 * CHAR_W - 6, y + HDR_Y + 4, "TYP", K_SZARY);

    /* lista plikow */
    for (int r = 0; r < wiersze; r++) {
        int i = przewiniecie + r;
        int ry = y + LIST_Y + r * ROW_H;
        int wybrany;
        int katalog;
        enum typ_pliku t;
        const char *typ_txt;
        const char *nazwa;

        if (i >= liczba_plikow) break;
        wybrany = (i == wybrany_element);
        nazwa = lista_plikow[i].name;
        katalog = lista_plikow[i].is_directory ? 1 : 0;
        t = katalog ? TYP_INNY : rozpoznaj_typ(nazwa);
        typ_txt = katalog ? "FOLDER" : etykieta_typu(t);

        if (wybrany) rysuj_prostokat(x, ry, lista_szer, ROW_H, K_AKCENT);
        else if (i & 1) rysuj_prostokat(x, ry, lista_szer, ROW_H, K_ZEBRA);

        rysuj_ikone(x + 7, ry + 2, katalog, t);
        rysuj_tekst_chicago(x + 28, ry + 5, nazwa, wybrany ? K_BIALY : K_TEKST);
        rysuj_tekst_chicago(x + lista_szer - 7 * CHAR_W - 6, ry + 5, typ_txt,
                            wybrany ? K_BIALY : K_SZARY);
    }

    if (liczba_plikow == 0) {
        const char *pusty = "FOLDER JEST PUSTY";
        int tx = x + (lista_szer - dlugosc_tekstu(pusty) * CHAR_W) / 2;
        rysuj_tekst_chicago(tx, y + LIST_Y + 30, pusty, K_SZARY);
    }

    /* pasek przewijania */
    {
        int sx = x + szerokosc - SCROLL_W;
        int sy = y + LIST_Y;
        int sh = wiersze * ROW_H;
        int tor = sh - 2 * SCROLL_W;
        rysuj_prostokat(sx, sy, SCROLL_W, sh, K_ZEBRA);
        rysuj_prostokat(sx, sy, SCROLL_W, SCROLL_W, K_PRZYCISK);
        rysuj_tekst_chicago(sx + 3, sy + 3, "^", K_BIALY);
        rysuj_prostokat(sx, sy + sh - SCROLL_W, SCROLL_W, SCROLL_W, K_PRZYCISK);
        rysuj_tekst_chicago(sx + 3, sy + sh - SCROLL_W + 3, "v", K_BIALY);
        if (liczba_plikow > wiersze && tor > 8) {
            int uchwyt = tor * wiersze / liczba_plikow;
            int poz;
            if (uchwyt < 8) uchwyt = 8;
            poz = (tor - uchwyt) * przewiniecie / (liczba_plikow - wiersze);
            rysuj_prostokat(sx + 2, sy + SCROLL_W + poz, SCROLL_W - 4, uchwyt, K_PRZYCISK_OFF);
        }
    }

    /* pasek statusu */
    rysuj_prostokat(x, y + wysokosc - FOOT_H, szerokosc, 1, K_LINIA);
    rysuj_prostokat(x, y + wysokosc - FOOT_H + 1, szerokosc, FOOT_H - 1, K_PASEK);
    stopka[0] = 0;
    if (status_plikow[0]) {
        dopisz(stopka, &sp, (int)sizeof(stopka), status_plikow);
    } else {
        dopisz_liczbe(stopka, &sp, (int)sizeof(stopka), liczba_plikow);
        dopisz(stopka, &sp, (int)sizeof(stopka), " ELEM.");
        if (wybrany_element >= 0 && wybrany_element < liczba_plikow) {
            dopisz(stopka, &sp, (int)sizeof(stopka), " | ");
            dopisz(stopka, &sp, (int)sizeof(stopka), lista_plikow[wybrany_element].name);
        }
    }
    rysuj_tekst_chicago(x + 6, y + wysokosc - FOOT_H + 6, stopka, K_SZARY);

    /* okienko tworzenia (na wierzchu) */
    if (tryb_tworz) rysuj_dialog_nazwy(x, y, szerokosc);
}

/* ------------------------------------------------------------------ */
/*  Akcje                                                              */
/* ------------------------------------------------------------------ */

/* Otwiera element od razu (Enter lub dwuklik). */
static void otworz_element(int idx)
{
    const char *nazwa;
    if (idx < 0 || idx >= liczba_plikow) return;
    nazwa = lista_plikow[idx].name;

    if (lista_plikow[idx].is_directory) {
        if (cd(nazwa) == 0) {
            wybrany_element = -1;
            przewiniecie = 0;
        } else {
            ustaw_status("BLAD: NIE MOZNA OTWORZYC");
        }
    } else if (ma_rozszerzenie(nazwa, ".C")) {
        kompiluj_i_uruchom(nazwa);
    } else if (ma_rozszerzenie(nazwa, ".TXT")) {
        notatnik_otworz_plik(nazwa);
    } else if (jest_obrazem(nazwa)) {
        /* dwuklik na obrazie = ustaw jako tapete (dekoder z img_decode) */
        tapeta_ustaw_bmp(nazwa);
    } else if (ma_rozszerzenie(nazwa, ".TSI")) {
        zainstaluj_pakiet_tsi(nazwa);
    } else if (ma_rozszerzenie(nazwa, ".ELF")) {
        int wynik = proces_zaladuj_elf(nazwa);
        if (wynik < 0) ustaw_status_bledu_elf(wynik);
    } else if (ma_rozszerzenie(nazwa, ".MP3")) {
        int wynik = mp3_play_file(nazwa);
        if (wynik == MP3_OK) ustaw_status("MP3: odtworzono");
        else if (wynik == MP3_E_UNSUPPORTED) ustaw_status("MP3: NIEOBSLUGIWANE DANE AUDIO");
        else if (wynik == MP3_E_AUDIO_DEVICE) ustaw_status("MP3: BRAK INTEL HDA");
        else ustaw_status("MP3: BLAD STRUMIENIA");
    }
}

static void usun_wybrany(void)
{
    if (wybrany_element >= 0 && wybrany_element < liczba_plikow) {
        delete_file(lista_plikow[wybrany_element].name);
        wybrany_element = -1;
        ustaw_status("USUNIETO");
    }
}

static void anuluj_tworzenie(void)
{
    tryb_tworz = 0;
    dlugosc_nazwy = 0;
    nazwa_nowego[0] = 0;
}

static void obsluz_klik_plikow(int px, int py)
{
    int x = px - ORG_X;
    int y = py - ORG_Y;
    int lista_szer = tresc_w - SCROLL_W;
    int wiersze = widoczne_wiersze();

    /* okienko tworzenia: klik poza nim anuluje */
    if (tryb_tworz) {
        int dx = (tresc_w - DLG_W) / 2;
        if (x < dx || x >= dx + DLG_W || y < DLG_Y || y >= DLG_Y + DLG_H) {
            anuluj_tworzenie();
            okno_narysuj(&pliki);
        }
        return;
    }

    status_plikow[0] = 0;

    if (y >= BTN_Y && y < BTN_Y + BTN_H) {
        /* pasek narzedzi */
        for (int i = 0; i < LICZBA_PRZYCISKOW; i++) {
            int bx = przycisk_x(i);
            if (x < bx || x >= bx + przyciski[i].szer) continue;
            if (i == 0) {
                fs_parent_directory();
                wybrany_element = -1;
                przewiniecie = 0;
                zapomnij_ostatni_klik();
            } else if (i >= 1 && i <= 3) {
                tryb_tworz = (uint8_t)i;
                nazwa_nowego[0] = 0;
                dlugosc_nazwy = 0;
            } else {
                usun_wybrany();
            }
            break;
        }
    } else if (y >= TAB_Y && y < TAB_Y + TAB_H) {
        /* zakladki napedow */
        int ids[4];
        int n = zbierz_zakladki(ids);
        for (int k = 0; k < n; k++) {
            int tx = zakladka_x(ids, k);
            if (x >= tx && x < tx + zakladka_szer(ids[k])) {
                if (ids[k] != urzadzenie) ustaw_urzadzenie(ids[k]);
                break;
            }
        }
    } else if (y >= LIST_Y && y < LIST_Y + wiersze * ROW_H) {
        if (x >= lista_szer) {
            /* pasek przewijania */
            int koniec = LIST_Y + wiersze * ROW_H;
            if (y < LIST_Y + SCROLL_W) przewiniecie--;
            else if (y >= koniec - SCROLL_W) przewiniecie++;
            else if (y < LIST_Y + (koniec - LIST_Y) / 2) przewiniecie -= wiersze;
            else przewiniecie += wiersze;
            ogranicz_przewiniecie();
        } else {
            int idx = przewiniecie + (y - LIST_Y) / ROW_H;
            if (idx >= 0 && idx < liczba_plikow) {
                const char *nazwa = lista_plikow[idx].name;
                int teraz = ekspl_sekundy();
                int dwuklik = czy_dwuklik(idx, teraz);

                ostatni_klik_idx = idx;
                ostatni_klik_t = teraz;
                wybrany_element = idx;

                if (dwuklik) {
                    /* dwuklik otwiera element, bez przeciagania */
                    zapomnij_ostatni_klik();
                    drag_aktywne = 0;
                    otworz_element(idx);
                } else {
                    /* pojedynczy klik: zaznaczenie i mozliwosc przeciagniecia na kosz */
                    drag_start(idx, px, py);
                    /* pierwszy klik na .C od razu pokazuje kod w notatniku */
                    if (!lista_plikow[idx].is_directory && ma_rozszerzenie(nazwa, ".C"))
                        notatnik_otworz_plik(nazwa);
                }
            } else {
                wybrany_element = -1;
            }
        }
    }
    okno_narysuj(&pliki);
}

void eksplorator_plikow(void)
{
    /* najpierw ustawienie urzadzenia (mount_fs zeruje biezacy katalog),
     * dopiero potem wejscie do katalogu domowego zalogowanego uzytkownika */
    status_plikow[0] = 0;
    if (fs_has_live_image()) {
        if (fs_set_device_live_ramdisk() != 0) ustaw_status("BLAD: LIVE RAM");
    } else {
        fs_set_device_floppy(0);
        fs_set_device_cdrom(0);
        fs_set_device_usb(0);
    }
    urzadzenie = 0;
    przewiniecie = 0;
    wybrany_element = -1;
    tryb_tworz = 0;
    drag_aktywne = 0;
    zapomnij_ostatni_klik();

    konta_wejdz_do_domu();

    okno_stworz(&pliki, 300, 300, 340, 320, "Pliki", rysuj_zawartosc_plikow);
    proces_rejestruj_okno("PLIKI", &pliki);
    okno_ustaw_obsluge_klikniecia(&pliki, obsluz_klik_plikow);
}

void eksplorator_plikow_obsluz_klawiature_znak(char znak)
{
    if (!okno_czy_aktywne(&pliki)) return;
    if (tryb_tworz) {
        if (znak == 27) {                       /* ESC */
            anuluj_tworzenie();
        } else if (znak == '\b') {
            if (dlugosc_nazwy > 0) nazwa_nowego[--dlugosc_nazwy] = 0;
        } else if (znak == '\n' || znak == '\r') {
            if (dlugosc_nazwy > 0) {
                if (tryb_tworz == 1) {
                    ustaw_status(create_dir(nazwa_nowego) == 0 ? "OK" : "BLAD");
                } else if (tryb_tworz == 2) {
                    char nazwa_pliku[13];
                    zbuduj_nazwe(nazwa_pliku, "TXT");
                    ustaw_status(create_file(nazwa_pliku, 0) == 0 ? "OK" : "BLAD");
                } else if (tryb_tworz == 3) {
                    char nazwa_pliku[13];
                    zbuduj_nazwe(nazwa_pliku, "C");
                    ustaw_status(create_file(nazwa_pliku, 0) == 0 ? "OK" : "BLAD");
                }
            }
            anuluj_tworzenie();
        } else {
            if (znak >= 'A' && znak <= 'Z') znak += 'a' - 'A';
            if (((znak >= 'a' && znak <= 'z') || (znak >= '0' && znak <= '9')) && dlugosc_nazwy < 8) {
                nazwa_nowego[dlugosc_nazwy++] = znak;
                nazwa_nowego[dlugosc_nazwy] = 0;
            }
        }
    } else if (znak == 'd') {
        status_plikow[0] = 0;
        usun_wybrany();
    } else if (znak == 'w') {                   /* wybor w gore */
        if (liczba_plikow > 0) {
            wybrany_element = (wybrany_element <= 0) ? 0 : wybrany_element - 1;
            pokaz_wybrany();
        }
    } else if (znak == 's') {                   /* wybor w dol */
        if (liczba_plikow > 0) {
            if (wybrany_element < liczba_plikow - 1) wybrany_element++;
            pokaz_wybrany();
        }
    } else if (znak == '\n' || znak == '\r') {  /* otworz wybrany */
        otworz_element(wybrany_element);
    } else if (znak == '\b') {                  /* folder wyzej */
        fs_parent_directory();
        wybrany_element = -1;
        przewiniecie = 0;
        zapomnij_ostatni_klik();
    }
    okno_narysuj(&pliki);
}