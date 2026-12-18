/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <stdint.h>
#include <graphics/ustawienia.h>
#include <graphics/okno.h>
#include <graphics/rysowanie.h>
#include <graphics/czcionka.h>
#include <fs/system_plikow.h>

/* tryb klasyczny (lata 90) - zmienna i funkcje sa w rysowanie.c */
extern int tryb_klasyczny;
extern void tryb_klasyczny_ustaw(int klasyczny);
extern void rysuj_przycisk_95(int x, int y, int w, int h, const char *tekst, int wcisniety);

/* rozmiar kursora - implementacja w rysowanie.c */
extern void kursor_ustaw_skale(int skala);
extern int kursor_pobierz_skale(void);

/*
 * Tryb VBE da sie ustawic tylko w trybie rzeczywistym (vesa.asm), wiec
 * aplikacja zapisuje wybrany preset w pamieci CMOS i restartuje komputer.
 *   CMOS 0x7D = 0xA5 (magic), 0x7E = numer presetu, 0x7F = ~numer presetu
 * Kolejnosc presetow musi byc taka sama jak preset_table w vesa.asm.
 */
#define CMOS_IDX_MAGIC  0x7D
#define CMOS_IDX_PRESET 0x7E
#define CMOS_IDX_CHECK  0x7F
#define CMOS_MAGIC      0xA5

#define PLIK_KURSOR_CFG "KURSOR.CFG"

#define OKNO_USTAW_W 300
#define OKNO_USTAW_H 480

/* uklad zawartosci okna (wspolrzedne wzgledem obszaru zawartosci,
 * obszar ma 450 px wysokosci: 480 - pasek tytulu) */
#define STYL_Y      20      /* pierwszy wiersz wyboru stylu */
#define STYL_KROK   22
#define LICZBA_STYLI 2

#define KURSOR_Y      70    /* naglowek sekcji rozmiaru kursora */
#define KURSOR_RAD_Y (KURSOR_Y + 18)
#define KURSOR_KROK_X 80    /* odstep miedzy opcjami w poziomie */
#define LICZBA_SKAL_KURSORA 3

#define ROZ_Y       116     /* naglowek sekcji rozdzielczosci */
#define LISTA_Y     (ROZ_Y + 34)
#define LISTA_KROK  22
#define LISTA_SZER  260
#define INFO_Y      (LISTA_Y + LICZBA_PRESETOW * LISTA_KROK + 6)
#define PRZYCISK_X  0
#define PRZYCISK_Y  (INFO_Y + 34)
#define PRZYCISK_W  190
#define PRZYCISK_H  28

/* przesuniecie obszaru zawartosci wzgledem okna (jak w okno.c) */
#define ZAWARTOSC_DX 8
#define ZAWARTOSC_DY 30

struct preset {
    int w;
    int h;
    const char *nazwa;
};

#define LICZBA_PRESETOW 9
static const struct preset presety[LICZBA_PRESETOW] = {
    {  640,  480, "640 x 480"   },
    {  800,  600, "800 x 600"   },
    { 1024,  768, "1024 x 768"  },
    { 1280,  720, "1280 x 720"  },
    { 1280, 1024, "1280 x 1024" },
    { 1366,  768, "1366 x 768"  },
    { 1600,  900, "1600 x 900"  },
    { 1680, 1050, "1680 x 1050" },
    { 1920, 1080, "1920 x 1080" }
};

static const char *const nazwy_stylow[LICZBA_STYLI] = {
    "Nowoczesny (domyslny)",
    "Klasyczny (lata 90)"
};

static const char *const nazwy_kursora[LICZBA_SKAL_KURSORA] = {
    "1x",
    "2x",
    "3x"
};

static struct okno okno_ust;
static int wybrany;       /* preset zaznaczony w oknie */
static int aktualny = -1; /* preset odpowiadajacy biezacej rozdzielczosci (-1 = nietypowa) */

/* ---------------- port I/O ---------------- */
static inline void ust_outb(uint16_t port, uint8_t v)
{
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}

static inline uint8_t ust_inb(uint16_t port)
{
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static uint32_t ust_przerwania_wylacz(void)
{
    uint32_t f;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(f) : : "memory");
    return f;
}

static void ust_przerwania_przywroc(uint32_t f)
{
    if (f & 0x200) __asm__ volatile("sti" : : : "memory");
}

static uint8_t ust_cmos_czytaj(uint8_t idx)
{
    uint32_t f = ust_przerwania_wylacz();
    ust_outb(0x70, idx);
    uint8_t v = ust_inb(0x71);
    ust_przerwania_przywroc(f);
    return v;
}

static void ust_cmos_pisz(uint8_t idx, uint8_t v)
{
    ust_outb(0x70, idx);
    ust_outb(0x71, v);
}

/* ---------------- rozmiar kursora ---------------- */
/* Zapis wyboru w KURSOR.CFG (jeden znak: numer skali + nowa linia). */
static void ust_kursor_zapisz(int skala)
{
    char buf[3];
    buf[0] = (char)('0' + skala);
    buf[1] = '\n';
    buf[2] = 0;

    fs_reset_directory();
    if (write_file(PLIK_KURSOR_CFG, buf, 2) != 0) {
        if (create_file(PLIK_KURSOR_CFG, 2) != 0 ||
            write_file(PLIK_KURSOR_CFG, buf, 2) != 0) {
            return;
        }
    }
}

/* Ustawia rozmiar kursora i zapisuje wybor. */
static void ust_kursor_ustaw(int skala)
{
    if (skala < 0 || skala >= LICZBA_SKAL_KURSORA) return;
    if (skala == kursor_pobierz_skale()) return;
    kursor_ustaw_skale(skala);
    ust_kursor_zapisz(skala);
}

/* Wczytuje zapisany rozmiar kursora. Wolane przy starcie systemu
 * (po tapeta_wczytaj()). Brak pliku oznacza skale 1x. */
void ustawienia_wczytaj_kursor(void)
{
    char buf[4];
    fs_reset_directory();
    int n = read_file(PLIK_KURSOR_CFG, buf, 3);
    if (n <= 0) return;
    int skala = buf[0] - '0';
    if (skala >= 0 && skala < LICZBA_SKAL_KURSORA) kursor_ustaw_skale(skala);
}

/* ---------------- logika ---------------- */
static int ust_preset_z_cmos(void)
{
    if (ust_cmos_czytaj(CMOS_IDX_MAGIC) != CMOS_MAGIC) return -1;
    uint8_t p = ust_cmos_czytaj(CMOS_IDX_PRESET);
    uint8_t c = ust_cmos_czytaj(CMOS_IDX_CHECK);
    if ((uint8_t)~c != p || p >= LICZBA_PRESETOW) return -1;
    return p;
}

static int ust_znajdz_preset(int w, int h)
{
    for (int i = 0; i < LICZBA_PRESETOW; i++)
        if (presety[i].w == w && presety[i].h == h) return i;
    return -1;
}

static void ust_restart(void)
{
    struct {
        uint16_t limit;
        uint32_t base;
    } __attribute__((packed)) pusta_idt = {0, 0};

    ust_przerwania_wylacz();
    for (int i = 0; i < 100000; i++) {
        if (!(ust_inb(0x64) & 2)) break;
    }
    ust_outb(0x64, 0xFE);                 /* reset przez kontroler klawiatury */
    for (volatile int i = 0; i < 1000000; i++) { }
    __asm__ volatile("lidt %0; int3" : : "m"(pusta_idt));   /* awaryjnie: triple fault */
    for (;;) __asm__ volatile("hlt");
}

static void ust_zastosuj(void)
{
    if (wybrany < 0 || wybrany >= LICZBA_PRESETOW) return;
    if (wybrany == aktualny) return;      /* nic do zmiany */
    uint32_t f = ust_przerwania_wylacz();
    ust_cmos_pisz(CMOS_IDX_MAGIC, CMOS_MAGIC);
    ust_cmos_pisz(CMOS_IDX_PRESET, (uint8_t)wybrany);
    ust_cmos_pisz(CMOS_IDX_CHECK, (uint8_t)~wybrany);
    ust_przerwania_przywroc(f);
    ust_restart();
}

/* ---------------- rysowanie ---------------- */
static int ust_liczba_do_tekstu(char *buf, int pos, int v)
{
    char tmp[12];
    int t = 0;
    if (v <= 0) {
        buf[pos++] = '0';
        return pos;
    }
    while (v > 0) {
        tmp[t++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (t > 0) buf[pos++] = tmp[--t];
    return pos;
}

static void ust_radio(int x, int y, int zaznaczone)
{
    wypelnij_okrag(x, y, 6, 0x00334155);
    wypelnij_okrag(x, y, 5, 0x00FFFFFF);
    if (zaznaczone) wypelnij_okrag(x, y, 3, tryb_klasyczny ? 0x00000080 : 0x003B82F6);
}

static void ust_rysuj(int x, int y, int w, int h)
{
    (void)w;
    (void)h;
    char buf[48];
    int pos = 0;
    const char *pref = "Aktualna: ";

    /* ----- styl systemu ----- */
    rysuj_tekst_chicago(x, y, "STYL SYSTEMU", 0x00000000);
    for (int i = 0; i < LICZBA_STYLI; i++) {
        int ry = y + STYL_Y + i * STYL_KROK;
        int zazn = (i == (tryb_klasyczny ? 1 : 0));
        if (zazn)
            rysuj_prostokat_polprzezroczysty(x - 2, ry - 3, LISTA_SZER, STYL_KROK - 2, 0x003B82F6, 50);
        ust_radio(x + 8, ry + 5, zazn);
        rysuj_tekst_chicago(x + 24, ry, nazwy_stylow[i], 0x00000000);
    }

    /* ----- rozmiar kursora ----- */
    int aktualna_skala = kursor_pobierz_skale();
    rysuj_tekst_chicago(x, y + KURSOR_Y, "ROZMIAR KURSORA", 0x00000000);
    for (int i = 0; i < LICZBA_SKAL_KURSORA; i++) {
        int rx = x + i * KURSOR_KROK_X;
        int ry = y + KURSOR_RAD_Y;
        int zazn = (i == aktualna_skala);
        if (zazn)
            rysuj_prostokat_polprzezroczysty(rx - 2, ry - 3, KURSOR_KROK_X - 8, 20, 0x003B82F6, 50);
        ust_radio(rx + 8, ry + 5, zazn);
        rysuj_tekst_chicago(rx + 24, ry, nazwy_kursora[i], 0x00000000);
    }

    /* ----- rozdzielczosc ----- */
    rysuj_tekst_chicago(x, y + ROZ_Y, "ROZDZIELCZOSC EKRANU", 0x00000000);

    while (pref[pos]) { buf[pos] = pref[pos]; pos++; }
    pos = ust_liczba_do_tekstu(buf, pos, EKRAN_SZEROKOSC);
    buf[pos++] = ' ';
    buf[pos++] = 'x';
    buf[pos++] = ' ';
    pos = ust_liczba_do_tekstu(buf, pos, EKRAN_WYSOKOSC);
    buf[pos] = 0;
    rysuj_tekst_chicago(x, y + ROZ_Y + 16, buf, 0x00334155);

    for (int i = 0; i < LICZBA_PRESETOW; i++) {
        int ry = y + LISTA_Y + i * LISTA_KROK;
        if (i == wybrany)
            rysuj_prostokat_polprzezroczysty(x - 2, ry - 3, LISTA_SZER, LISTA_KROK - 2, 0x003B82F6, 50);
        ust_radio(x + 8, ry + 5, i == wybrany);
        rysuj_tekst_chicago(x + 24, ry, presety[i].nazwa, 0x00000000);
        if (i == aktualny)
            rysuj_tekst_chicago(x + 24 + 12 * 8, ry, "(aktualna)", 0x00334155);
    }

    rysuj_tekst_chicago(x, y + INFO_Y, "Zmiana wymaga restartu systemu.", 0x00000000);
    rysuj_tekst_chicago(x, y + INFO_Y + 14, "Gdy tryb nie jest obslugiwany,", 0x00334155);
    rysuj_tekst_chicago(x, y + INFO_Y + 26, "system wybierze inny.", 0x00334155);

    if (tryb_klasyczny) {
        rysuj_przycisk_95(x + PRZYCISK_X, y + PRZYCISK_Y + 8, PRZYCISK_W, PRZYCISK_H,
                          "Zastosuj i restart", 0);
    } else {
        uint32_t kolor = (wybrany == aktualny) ? 0x009CA3AF : 0x003B82F6;
        rysuj_prostokat(x + PRZYCISK_X, y + PRZYCISK_Y + 8, PRZYCISK_W, PRZYCISK_H, kolor);
        rysuj_tekst_chicago(x + PRZYCISK_X + 23, y + PRZYCISK_Y + 8 + 10, "ZASTOSUJ I RESTART", 0x00FFFFFF);
    }
}

static void ust_klik(int x, int y)
{
    int cx = x - ZAWARTOSC_DX;
    int cy = y - ZAWARTOSC_DY;

    if (cx >= 0 && cx < LISTA_SZER) {
        /* wybor stylu: zmiana od razu, bez restartu */
        for (int i = 0; i < LICZBA_STYLI; i++) {
            int ry = STYL_Y + i * STYL_KROK;
            if (cy >= ry - 3 && cy < ry - 3 + STYL_KROK - 2) {
                if (i != (tryb_klasyczny ? 1 : 0)) tryb_klasyczny_ustaw(i);
                return;
            }
        }

        /* wybor rozmiaru kursora: zmiana od razu, bez restartu */
        int kry = KURSOR_RAD_Y;
        if (cy >= kry - 3 && cy < kry - 3 + 20) {
            int i = cx / KURSOR_KROK_X;
            if (i >= 0 && i < LICZBA_SKAL_KURSORA) {
                ust_kursor_ustaw(i);
                okno_narysuj(&okno_ust);
            }
            return;
        }

        for (int i = 0; i < LICZBA_PRESETOW; i++) {
            int ry = LISTA_Y + i * LISTA_KROK;
            if (cy >= ry - 3 && cy < ry - 3 + LISTA_KROK - 2) {
                if (wybrany != i) {
                    wybrany = i;
                    okno_narysuj(&okno_ust);
                }
                return;
            }
        }
    }
    if (cx >= PRZYCISK_X && cx < PRZYCISK_X + PRZYCISK_W &&
        cy >= PRZYCISK_Y + 8 && cy < PRZYCISK_Y + 8 + PRZYCISK_H) {
        ust_zastosuj();
    }
}

void ustawienia_otworz(void)
{
    if (okno_ust.otwarte) {
        if (okno_ust.zminimalizowane) {
            okno_przywroc(&okno_ust);
        } else {
            okno_ustaw_aktywne(&okno_ust);
            okno_odrysuj_wszystkie();
        }
        return;
    }

    aktualny = ust_znajdz_preset(EKRAN_SZEROKOSC, EKRAN_WYSOKOSC);
    wybrany = aktualny;
    if (wybrany < 0) {
        wybrany = ust_preset_z_cmos();
        if (wybrany < 0) wybrany = LICZBA_PRESETOW - 1;
    }

    int x = (EKRAN_SZEROKOSC - OKNO_USTAW_W) / 2;
    int y = (EKRAN_WYSOKOSC - OKNO_USTAW_H) / 2;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    okno_stworz(&okno_ust, x, y, OKNO_USTAW_W, OKNO_USTAW_H, "USTAWIENIA", ust_rysuj);
    okno_ustaw_obsluge_klikniecia(&okno_ust, ust_klik);
}