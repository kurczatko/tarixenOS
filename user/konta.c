/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <graphics/rysowanie.h>
#include <graphics/czcionka.h>
#include <graphics/okno.h>
#include <graphics/pulpit.h>
#include <fs/system_plikow.h>
#include <kernel/security/tls_crypto.h>
#include <kernel/sys/zegar.h>
#include <kernel/sys/timer.h>
#include <kernel/sys/shutdown.h>
#include <user/konta.h>

/* ------------------------------------------------------------------ */
/*  Stale                                                              */
/* ------------------------------------------------------------------ */

#define KONTA_MAGIC          "TRXKONT1"
#define KONTA_MAGIC_DL       8
#define KONTA_NAGLOWEK       16
#define KONTA_REKORD         96
#define KONTA_ROZMIAR_PLIKU  (KONTA_NAGLOWEK + KONTA_MAKS_UZYTKOWNIKOW * KONTA_REKORD)

/* przesuniecia pol w rekordzie */
#define OFS_NAZWA   0
#define OFS_KATALOG 24
#define OFS_SOL     33
#define OFS_HASH    49
#define OFS_KOLOR   81
#define OFS_AKTYWNY 85
#define OFS_ADMIN   86

#define HASLO_MIN     4
#define HASLO_RUNDY   256
#define ZNAK_W        8
#define POLE_SZER     320
#define POLE_WYS      30
#define KARTY_MAX     4
#define KARTA_KROK    56
#define KARTA_H       50
#define FORMA_Y0      150
#define FORMA_KROK    70
#define ZARZ_W        460
#define ZARZ_H        460
#define ZARZ_WEW_X    8
#define ZARZ_WEW_Y    30
#define ZARZ_WEW_DOL  8
#define ZARZ_WIERSZE  6

#define KOL_TLO        0x001A1A2E
#define KOL_KARTA      0x002D2D44
#define KOL_KARTA_AKT  0x003B3B5C
#define KOL_POLE       0x002A2A3A
#define KOL_POLE_RAM   0x003A3A50
#define KOL_TEKST      0x00FFFFFF
#define KOL_DIM        0x00A0A0B0
#define KOL_PRZYCISK   0x003B82F6
#define KOL_WYLACZ     0x00DC2626
#define KOL_NIEAKT     0x00555566
#define KOL_BLAD       0x00FF6B6B
#define KOL_OK         0x0034C759

enum { LOG_WYBOR, LOG_HASLO, LOG_NOWE };
enum { ZARZ_LISTA, ZARZ_NOWE };
enum { FP_NAZWA, FP_HASLO, FP_POWT };
enum { FORMA_LOGOWANIE, FORMA_ZARZADZANIE };
enum { UT_OK = 0, UT_ZAJETA = -1, UT_LIMIT = -2, UT_DYSK = -3, UT_NAZWA = -4 };

static const uint32_t kolory_avatarow[16] = {
    0x00FF6B6B, 0x004ECDC4, 0x0045B7D1, 0x00FFA07A,
    0x0098D8C8, 0x00F06292, 0x00AED581, 0x007986CB,
    0x00FF8A80, 0x0064B5F6, 0x00BA68C8, 0x004DB6AC,
    0x00FFD54F, 0x00FF7043, 0x008D6E63, 0x0078909C
};

/* ------------------------------------------------------------------ */
/*  Stan                                                               */
/* ------------------------------------------------------------------ */

static struct okno okno_log;     /* ekran logowania (pelnoekranowy, modalny) */
static struct okno okno_zarz;    /* zarzadzanie kontami (zwykle okno) */

static struct konto_uzytkownika konta[KONTA_MAKS_UZYTKOWNIKOW];
static int liczba;
static uint8_t zalogowany;
static int zal_idx;
static uint32_t domowy_klaster;
static uint8_t domowy_ok;
static uint8_t dysk_bufor[KONTA_ROZMIAR_PLIKU];

static int tryb_log;
static int tryb_zarz;
static int wyb_log;
static int wyb_zarz;
static char haslo_buf[KONTA_MAX_HASLO];
static int haslo_len;
static char forma_txt[3][KONTA_MAX_HASLO];
static int forma_len[3];
static int forma_pole;
static char komunikat[64];
static uint8_t komunikat_blad;

/* wspolrzedne i rozmiar zawartosci ostatnio rysowanego okna (ekranowe) */
static int bx, by, bw, bh;

static uint32_t los_stan;

/* ------------------------------------------------------------------ */
/*  Pomocnicze                                                         */
/* ------------------------------------------------------------------ */

static int k_dl(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static char k_wielka(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

static int k_rowne(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static int k_rowne_ci(const char *a, const char *b)
{
    while (*a && *b) {
        if (k_wielka(*a) != k_wielka(*b)) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static void k_kopiuj(char *d, const char *s, int max)
{
    int i = 0;
    while (s[i] && i < max - 1) {
        d[i] = s[i];
        i++;
    }
    d[i] = 0;
}

static int k_trafia(int lx, int ly, int x, int y, int w, int h)
{
    return lx >= x && lx < x + w && ly >= y && ly < y + h;
}

static int k_alnum(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

static int nazwa_znak_ok(char c)
{
    return k_alnum(c) || c == ' ' || c == '_' || c == '-';
}

static int nazwa_poprawna(const char *n)
{
    int i;
    if (n[0] == 0 || n[0] == ' ') return 0;
    for (i = 0; n[i]; i++)
        if (!nazwa_znak_ok(n[i])) return 0;
    return 1;
}

/* pseudolosowe bajty do soli (xorshift, ziarno z zegara i licznika ticków) */
static uint32_t los_nastepna(void)
{
    if (los_stan == 0) los_stan = 0x9E3779B9u;
    los_stan ^= los_stan << 13;
    los_stan ^= los_stan >> 17;
    los_stan ^= los_stan << 5;
    return los_stan;
}

static void los_ziarno(void)
{
    char c[9];
    uint32_t s = timer_ticks_get();
    int i;
    if (zegar_pobierz(c)) {
        for (i = 0; i < 8; i++) s = s * 31u + (uint8_t)c[i];
    }
    los_stan ^= s * 2654435761u + 0x1234567u;
    if (los_stan == 0) los_stan = 1;
}

static void haszuj(const uint8_t sol[16], const char *haslo, uint8_t wyj[32])
{
    struct sha256_context ctx;
    uint8_t tmp[32];
    int i;
    uint32_t dl = (uint32_t)k_dl(haslo);

    sha256_init(&ctx);
    sha256_update(&ctx, sol, 16);
    sha256_update(&ctx, (const uint8_t *)haslo, dl);
    sha256_final(&ctx, tmp);
    for (i = 1; i < HASLO_RUNDY; i++) {
        sha256_init(&ctx);
        sha256_update(&ctx, tmp, 32);
        sha256_update(&ctx, sol, 16);
        sha256_update(&ctx, (const uint8_t *)haslo, dl);
        sha256_final(&ctx, tmp);
    }
    for (i = 0; i < 32; i++) wyj[i] = tmp[i];
}

/* porownanie stalym czasem */
static int porownaj_hasz(const uint8_t *a, const uint8_t *b)
{
    uint8_t r = 0;
    int i;
    for (i = 0; i < 32; i++) r |= (uint8_t)(a[i] ^ b[i]);
    return r == 0;
}

static int ile_aktywnych(void)
{
    int i, n = 0;
    for (i = 0; i < liczba; i++)
        if (konta[i].aktywny) n++;
    return n;
}

static int aktywni(int *out, int max)
{
    int i, n = 0;
    for (i = 0; i < liczba && n < max; i++)
        if (konta[i].aktywny) out[n++] = i;
    return n;
}

static int pierwszy_aktywny(void)
{
    int i;
    for (i = 0; i < liczba; i++)
        if (konta[i].aktywny) return i;
    return -1;
}

static void ustaw_komunikat(const char *t, int blad)
{
    k_kopiuj(komunikat, t, sizeof(komunikat));
    komunikat_blad = (uint8_t)(blad ? 1 : 0);
}

static const char *komunikat_bledu(int r)
{
    switch (r) {
    case UT_ZAJETA: return "Ta nazwa jest juz zajeta";
    case UT_LIMIT:  return "Osiagnieto limit kont";
    case UT_NAZWA:  return "Nazwa zawiera niedozwolone znaki";
    default:        return "Blad zapisu na dysku";
    }
}

/* ------------------------------------------------------------------ */
/*  Zapis i odczyt KONTA.DAT (katalog glowny woluminu)                */
/* ------------------------------------------------------------------ */

static void zapisz_rekord(uint8_t *p, const struct konto_uzytkownika *u)
{
    int i;
    for (i = 0; i < KONTA_REKORD; i++) p[i] = 0;
    for (i = 0; i < KONTA_MAX_NAZWA; i++) p[OFS_NAZWA + i] = (uint8_t)u->nazwa[i];
    for (i = 0; i < KONTA_KATALOG_MAX; i++) p[OFS_KATALOG + i] = (uint8_t)u->katalog_domowy[i];
    for (i = 0; i < 16; i++) p[OFS_SOL + i] = u->sol[i];
    for (i = 0; i < 32; i++) p[OFS_HASH + i] = u->hash_hasla[i];
    p[OFS_KOLOR]     = (uint8_t)(u->kolor_tla & 0xFF);
    p[OFS_KOLOR + 1] = (uint8_t)((u->kolor_tla >> 8) & 0xFF);
    p[OFS_KOLOR + 2] = (uint8_t)((u->kolor_tla >> 16) & 0xFF);
    p[OFS_KOLOR + 3] = (uint8_t)((u->kolor_tla >> 24) & 0xFF);
    p[OFS_AKTYWNY] = u->aktywny;
    p[OFS_ADMIN] = u->admin;
}

static void odczytaj_rekord(const uint8_t *p, struct konto_uzytkownika *u)
{
    int i;
    for (i = 0; i < KONTA_MAX_NAZWA; i++) u->nazwa[i] = (char)p[OFS_NAZWA + i];
    u->nazwa[KONTA_MAX_NAZWA - 1] = 0;
    for (i = 0; i < KONTA_KATALOG_MAX; i++) u->katalog_domowy[i] = (char)p[OFS_KATALOG + i];
    u->katalog_domowy[KONTA_KATALOG_MAX - 1] = 0;
    for (i = 0; i < 16; i++) u->sol[i] = p[OFS_SOL + i];
    for (i = 0; i < 32; i++) u->hash_hasla[i] = p[OFS_HASH + i];
    u->kolor_tla = (uint32_t)p[OFS_KOLOR] | ((uint32_t)p[OFS_KOLOR + 1] << 8) |
                   ((uint32_t)p[OFS_KOLOR + 2] << 16) | ((uint32_t)p[OFS_KOLOR + 3] << 24);
    u->aktywny = p[OFS_AKTYWNY] ? 1 : 0;
    u->admin = p[OFS_ADMIN] ? 1 : 0;
}

static void wczytaj_dysk(void)
{
    int n, i, cnt;
    liczba = 0;
    fs_reset_directory();
    n = read_file(KONTA_PLIK_DANYCH, (char *)dysk_bufor, KONTA_ROZMIAR_PLIKU);
    if (n < KONTA_NAGLOWEK) return;
    for (i = 0; i < KONTA_MAGIC_DL; i++)
        if (dysk_bufor[i] != (uint8_t)KONTA_MAGIC[i]) return;
    cnt = dysk_bufor[8];
    if (cnt > KONTA_MAKS_UZYTKOWNIKOW) cnt = KONTA_MAKS_UZYTKOWNIKOW;
    for (i = 0; i < cnt; i++)
        odczytaj_rekord(dysk_bufor + KONTA_NAGLOWEK + i * KONTA_REKORD, &konta[i]);
    liczba = cnt;
}

/* Zapis zachowuje biezacy katalog (zarzadzanie kontami dziala w tle pulpitu). */
static int zapisz_dysk(void)
{
    uint32_t stary = fs_get_current_dir();
    int i;
    int ok;

    for (i = 0; i < KONTA_ROZMIAR_PLIKU; i++) dysk_bufor[i] = 0;
    for (i = 0; i < KONTA_MAGIC_DL; i++) dysk_bufor[i] = (uint8_t)KONTA_MAGIC[i];
    dysk_bufor[8] = (uint8_t)liczba;
    for (i = 0; i < liczba; i++)
        zapisz_rekord(dysk_bufor + KONTA_NAGLOWEK + i * KONTA_REKORD, &konta[i]);

    fs_reset_directory();
    ok = write_file(KONTA_PLIK_DANYCH, (const char *)dysk_bufor, KONTA_ROZMIAR_PLIKU) == 0;
    if (!ok) {
        create_file(KONTA_PLIK_DANYCH, KONTA_ROZMIAR_PLIKU);   /* -1 gdy juz istnieje */
        ok = write_file(KONTA_PLIK_DANYCH, (const char *)dysk_bufor, KONTA_ROZMIAR_PLIKU) == 0;
    }
    fs_set_current_dir(stary);
    return ok ? 0 : -1;
}

/* ------------------------------------------------------------------ */
/*  Katalogi domowe                                                    */
/* ------------------------------------------------------------------ */

/* Tworzy UZYTKOW/<kat>/{PULPIT,DOKUMENT} (istniejace katalogi sa pomijane).
 * Zwraca klaster katalogu domowego przez *klaster (jesli nie 0). */
static int utworz_katalogi(const char *kat, uint32_t *klaster)
{
    uint32_t stary = fs_get_current_dir();
    int ok = 0;

    fs_reset_directory();
    create_dir(KONTA_KATALOG_GLOWNY);
    if (cd(KONTA_KATALOG_GLOWNY) == 0) {
        create_dir(kat);
        if (cd(kat) == 0) {
            create_dir("PULPIT");
            if (cd("PULPIT") == 0) {
                if (create_file("README.TXT", 0) == 0) {
                    write_file("README.TXT", "witamy w systemie tarixenOS!", 28);
                }
                cd("..");
            }
            create_dir("DOKUMENT");
            if (klaster) *klaster = fs_get_current_dir();
            ok = 1;
        }
    }
    fs_set_current_dir(stary);
    return ok ? 0 : -1;
}

/* Nazwa katalogu w formacie 8.3: wielkie litery i cyfry z nazwy, unikalna
 * wobec istniejacych kont (przy kolizji dopisywany numer). */
static void zbuduj_katalog(const char *nazwa, char out[KONTA_KATALOG_MAX])
{
    char base[KONTA_KATALOG_MAX];
    int n = 0;
    int i, s, j;

    for (i = 0; nazwa[i] && n < 6; i++) {
        char c = k_wielka(nazwa[i]);
        if (k_alnum(c)) base[n++] = c;
    }
    if (n == 0) {
        base[0] = 'U'; base[1] = 'Z'; base[2] = 'Y'; base[3] = 'T';
        n = 4;
    }
    base[n] = 0;

    for (s = 0; s < 100; s++) {
        char cand[KONTA_KATALOG_MAX];
        char suf[3];
        int sl = 0;
        int bl = n;
        int zajety = 0;

        if (s > 0) {
            if (s >= 10) suf[sl++] = (char)('0' + s / 10);
            suf[sl++] = (char)('0' + s % 10);
        }
        if (bl > 8 - sl) bl = 8 - sl;
        for (j = 0; j < bl; j++) cand[j] = base[j];
        for (j = 0; j < sl; j++) cand[bl + j] = suf[j];
        cand[bl + sl] = 0;

        for (j = 0; j < liczba; j++)
            if (k_rowne(konta[j].katalog_domowy, cand)) zajety = 1;
        if (!zajety) {
            k_kopiuj(out, cand, KONTA_KATALOG_MAX);
            return;
        }
    }
    k_kopiuj(out, base, KONTA_KATALOG_MAX);
}

/* ------------------------------------------------------------------ */
/*  Tworzenie i logowanie                                              */
/* ------------------------------------------------------------------ */

static int konta_utworz(const char *nazwa, const char *haslo, int admin)
{
    struct konto_uzytkownika *u;
    uint8_t *p;
    int i;

    if (liczba >= KONTA_MAKS_UZYTKOWNIKOW) return UT_LIMIT;
    if (!nazwa_poprawna(nazwa)) return UT_NAZWA;
    for (i = 0; i < liczba; i++)
        if (k_rowne_ci(konta[i].nazwa, nazwa)) return UT_ZAJETA;

    u = &konta[liczba];
    p = (uint8_t *)u;
    for (i = 0; i < (int)sizeof(*u); i++) p[i] = 0;

    k_kopiuj(u->nazwa, nazwa, KONTA_MAX_NAZWA);
    zbuduj_katalog(nazwa, u->katalog_domowy);
    los_ziarno();
    for (i = 0; i < 16; i++) u->sol[i] = (uint8_t)los_nastepna();
    haszuj(u->sol, haslo, u->hash_hasla);
    u->kolor_tla = kolory_avatarow[liczba % 16];
    u->aktywny = 1;
    u->admin = admin ? 1 : 0;

    if (fs_is_cdrom()) {
        liczba++;
        return UT_OK;
    }

    if (utworz_katalogi(u->katalog_domowy, 0) != 0) return UT_DYSK;

    liczba++;
    if (zapisz_dysk() != 0) {
        liczba--;
        return UT_DYSK;
    }
    return UT_OK;
}

static int zaloguj(int idx, const char *haslo)
{
    uint8_t h[32];
    uint32_t klaster = 0;

    haszuj(konta[idx].sol, haslo, h);
    if (!porownaj_hasz(h, konta[idx].hash_hasla)) return 0;

    zalogowany = 1;
    zal_idx = idx;
    domowy_ok = utworz_katalogi(konta[idx].katalog_domowy, &klaster) == 0;
    domowy_klaster = klaster;
    fs_reset_directory();
    return 1;
}

/* ------------------------------------------------------------------ */
/*  API katalogu domowego                                              */
/* ------------------------------------------------------------------ */

int konta_wejdz_do_domu(void)
{
    if (zalogowany && domowy_ok) {
        fs_set_current_dir(domowy_klaster);
        return 0;
    }
    fs_reset_directory();
    return zalogowany ? -1 : 0;
}

uint8_t konta_czy_zalogowano(void)
{
    return zalogowany;
}

const char *konta_pobierz_nazwa_uzytkownika(void)
{
    return zalogowany ? konta[zal_idx].nazwa : 0;
}

const char *konta_pobierz_katalog_domowy(void)
{
    return zalogowany ? konta[zal_idx].katalog_domowy : 0;
}

uint8_t konta_jest_administratorem(void)
{
    return zalogowany && konta[zal_idx].admin;
}

uint32_t konta_klaster_domowy(void)
{
    return (zalogowany && domowy_ok) ? domowy_klaster : 0;
}

/* ------------------------------------------------------------------ */
/*  Rysowanie (wspolrzedne wzgledem zawartosci okna)                   */
/* ------------------------------------------------------------------ */

static void ustaw_baze(int x, int y, int w, int h)
{
    bx = x;
    by = y;
    bw = w;
    bh = h;
}

static void rys_prost(int x, int y, int w, int h, uint32_t c)
{
    rysuj_prostokat(bx + x, by + y, w, h, c);
}

static void rys_tekst_srodek(int y, const char *t, uint32_t kol)
{
    rysuj_tekst_chicago(bx + (bw - k_dl(t) * ZNAK_W) / 2, by + y, t, kol);
}

static void rys_przycisk(int x, int y, int w, int h, const char *t, uint32_t kol)
{
    rys_prost(x, y, w, h, kol);
    rysuj_tekst_chicago(bx + x + (w - k_dl(t) * ZNAK_W) / 2, by + y + (h - 8) / 2, t, KOL_TEKST);
}

static void rys_pole(int x, int y, const char *t, int len, int gwiazdki, int aktywne)
{
    int tx = x + 8;
    int ty = y + (POLE_WYS - 8) / 2;
    int i;

    rys_prost(x, y, POLE_SZER, POLE_WYS, aktywne ? KOL_POLE_RAM : KOL_POLE);
    for (i = 0; i < len && tx + i * ZNAK_W + ZNAK_W <= x + POLE_SZER - 8; i++)
        rysuj_znak_chicago(bx + tx + i * ZNAK_W, by + ty, gwiazdki ? '*' : t[i], KOL_TEKST);
    if (aktywne)
        rys_prost(tx + len * ZNAK_W, y + 6, 2, POLE_WYS - 12, KOL_TEKST);
}

static void rys_formularz(void)
{
    static const char *etykiety[3] = { "Nazwa uzytkownika", "Haslo (min. 4 znaki)", "Powtorz haslo" };
    int cx = (bw - POLE_SZER) / 2;
    int p;

    rys_tekst_srodek(90, "NOWE KONTO", KOL_TEKST);
    for (p = 0; p < 3; p++) {
        int fy = FORMA_Y0 + p * FORMA_KROK;
        rysuj_tekst_chicago(bx + cx, by + fy - 18, etykiety[p], KOL_DIM);
        rys_pole(cx, fy, forma_txt[p], forma_len[p], p > 0, p == forma_pole);
    }
    rys_przycisk(bw / 2 - 160, 350, 150, 36, "UTWORZ", KOL_PRZYCISK);
    rys_przycisk(bw / 2 + 10, 350, 150, 36, "ANULUJ", ile_aktywnych() ? KOL_PRZYCISK : KOL_NIEAKT);
    if (komunikat[0])
        rysuj_tekst_chicago(bx + cx, by + 410, komunikat, komunikat_blad ? KOL_BLAD : KOL_OK);
}

static void rys_log(int x, int y, int w, int h)
{
    int idx[KONTA_MAKS_UZYTKOWNIKOW];
    int n, widoczne, cx, i;

    ustaw_baze(x, y, w, h);
    rys_prost(0, 0, w, h, KOL_TLO);
    rys_tekst_srodek(50, "TARIXENOS", KOL_TEKST);

    if (tryb_log == LOG_NOWE) {
        rys_formularz();
        return;
    }

    n = aktywni(idx, KONTA_MAKS_UZYTKOWNIKOW);
    rys_tekst_srodek(80, n ? "WYBIERZ KONTO" : "BRAK KONT", KOL_DIM);
    widoczne = n < KARTY_MAX ? n : KARTY_MAX;
    cx = (w - POLE_SZER) / 2;

    for (i = 0; i < widoczne; i++) {
        struct konto_uzytkownika *u = &konta[idx[i]];
        int cy = 120 + i * KARTA_KROK;
        uint8_t akt = (idx[i] == wyb_log);
        char ini[2];

        ini[0] = k_wielka(u->nazwa[0]);
        ini[1] = 0;
        rys_prost(cx, cy, POLE_SZER, KARTA_H, akt ? KOL_KARTA_AKT : KOL_KARTA);
        wypelnij_okrag(bx + cx + 30, by + cy + 25, 18, u->kolor_tla);
        rysuj_tekst_chicago(bx + cx + 26, by + cy + 21, ini, KOL_TEKST);
        rysuj_tekst_chicago(bx + cx + 64, by + cy + 21, u->nazwa, akt ? KOL_TEKST : KOL_DIM);
    }

    if (tryb_log == LOG_HASLO) {
        rysuj_tekst_chicago(bx + cx, by + 362, "Podaj haslo i nacisnij ENTER", KOL_DIM);
        rys_pole(cx, 390, haslo_buf, haslo_len, 1, 1);
        rysuj_tekst_chicago(bx + cx, by + 430, "ESC = wstecz", KOL_DIM);
    } else {
        rysuj_tekst_chicago(bx + cx, by + 362, "Kliknij konto, aby sie zalogowac", KOL_DIM);
    }

    if (komunikat[0])
        rysuj_tekst_chicago(bx + cx, by + 460, komunikat, komunikat_blad ? KOL_BLAD : KOL_OK);

    rys_przycisk(w / 2 - 190, h - 90, 180, 36, "DODAJ KONTO", KOL_PRZYCISK);
    rys_przycisk(w / 2 + 10, h - 90, 180, 36, "WYLACZ", KOL_WYLACZ);
}

static void rys_zarz(int x, int y, int w, int h)
{
    int idx[KONTA_MAKS_UZYTKOWNIKOW];
    int n, i;
    int admin = konta_jest_administratorem();

    ustaw_baze(x, y, w, h);
    rys_prost(0, 0, w, h, KOL_TLO);

    if (tryb_zarz == ZARZ_NOWE) {
        rys_formularz();
        return;
    }

    rys_tekst_srodek(20, "UZYTKOWNICY", KOL_TEKST);
    n = aktywni(idx, KONTA_MAKS_UZYTKOWNIKOW);
    for (i = 0; i < n && i < ZARZ_WIERSZE; i++) {
        struct konto_uzytkownika *u = &konta[idx[i]];
        int ry = 50 + i * 44;
        uint8_t akt = (idx[i] == wyb_zarz);

        rys_prost(14, ry, w - 28, 38, akt ? KOL_KARTA_AKT : KOL_KARTA);
        wypelnij_okrag(bx + 30, by + ry + 19, 12, u->kolor_tla);
        rysuj_tekst_chicago(bx + 52, by + ry + 6, u->nazwa, KOL_TEKST);
        rysuj_tekst_chicago(bx + 52, by + ry + 20, u->katalog_domowy, KOL_DIM);
        if (u->admin)
            rysuj_tekst_chicago(bx + w - 90, by + ry + 15, "ADMIN", KOL_OK);
    }

    rys_przycisk(14, h - 50, 120, 32, "DODAJ", admin ? KOL_PRZYCISK : KOL_NIEAKT);
    rys_przycisk(144, h - 50, 120, 32, "USUN", admin ? KOL_WYLACZ : KOL_NIEAKT);
    rys_przycisk(w - 134, h - 50, 120, 32, "ZAMKNIJ", KOL_PRZYCISK);
    if (komunikat[0])
        rysuj_tekst_chicago(bx + 14, by + h - 80, komunikat, komunikat_blad ? KOL_BLAD : KOL_OK);
}

/* ------------------------------------------------------------------ */
/*  Odswiezanie                                                        */
/* ------------------------------------------------------------------ */

static void odswiez_log(void)
{
    rys_log(okno_log.x, okno_log.y, okno_log.szerokosc, okno_log.wysokosc);
    odswiez_fragment_widoku(okno_log.x, okno_log.y, okno_log.szerokosc, okno_log.wysokosc);
}

static void odswiez_zarz(void)
{
    if (okno_zarz.otwarte) okno_narysuj(&okno_zarz);
}

static void odswiez_forme(int zrodlo)
{
    if (zrodlo == FORMA_LOGOWANIE) odswiez_log();
    else odswiez_zarz();
}

/* Odswieza tylko jedno pole formularza (bez calego okna). */
static void forma_odswiez_pole(int p)
{
    int cx = (bw - POLE_SZER) / 2;
    int fy = FORMA_Y0 + p * FORMA_KROK;
    rys_pole(cx, fy, forma_txt[p], forma_len[p], p > 0, p == forma_pole);
    odswiez_fragment_widoku(bx + cx, by + fy, POLE_SZER, POLE_WYS);
}

static void rys_pole_hasla_logowania(void)
{
    int cx = (bw - POLE_SZER) / 2;
    rys_pole(cx, 390, haslo_buf, haslo_len, 1, 1);
    odswiez_fragment_widoku(bx + cx, by + 390, POLE_SZER, POLE_WYS);
}

/* ------------------------------------------------------------------ */
/*  Formularz nowego konta                                             */
/* ------------------------------------------------------------------ */

static void forma_wyczysc(void)
{
    int p;
    for (p = 0; p < 3; p++) {
        forma_txt[p][0] = 0;
        forma_len[p] = 0;
    }
    forma_pole = FP_NAZWA;
}

static void forma_anuluj(int zrodlo)
{
    /* pierwsze konto musi zostac utworzone */
    if (ile_aktywnych() == 0) return;
    forma_wyczysc();
    komunikat[0] = 0;
    komunikat_blad = 0;
    if (zrodlo == FORMA_LOGOWANIE) {
        tryb_log = LOG_WYBOR;
        odswiez_log();
    } else {
        tryb_zarz = ZARZ_LISTA;
        odswiez_zarz();
    }
}

static void forma_zatwierdz(int zrodlo)
{
    int r;
    int pierwsze = (ile_aktywnych() == 0);

    if (forma_len[FP_NAZWA] == 0) {
        ustaw_komunikat("Podaj nazwe uzytkownika", 1);
        odswiez_forme(zrodlo);
        return;
    }
    if (forma_len[FP_HASLO] < HASLO_MIN) {
        ustaw_komunikat("Haslo: minimum 4 znaki", 1);
        odswiez_forme(zrodlo);
        return;
    }
    if (!k_rowne(forma_txt[FP_HASLO], forma_txt[FP_POWT])) {
        ustaw_komunikat("Hasla sa rozne", 1);
        odswiez_forme(zrodlo);
        return;
    }

    r = konta_utworz(forma_txt[FP_NAZWA], forma_txt[FP_HASLO], pierwsze);
    if (r != UT_OK) {
        ustaw_komunikat(komunikat_bledu(r), 1);
        odswiez_forme(zrodlo);
        return;
    }

    forma_wyczysc();
    if (zrodlo == FORMA_LOGOWANIE) {
        tryb_log = LOG_WYBOR;
        wyb_log = liczba - 1;
        ustaw_komunikat("Konto utworzone - wybierz je", 0);
    } else {
        tryb_zarz = ZARZ_LISTA;
        ustaw_komunikat("Konto utworzone", 0);
    }
    odswiez_forme(zrodlo);
}

static void forma_znak(char znak, int zrodlo)
{
    int p = forma_pole;
    int maks = (p == FP_NAZWA) ? KONTA_MAX_NAZWA - 1 : KONTA_MAX_HASLO - 1;

    if (znak == 27) {
        forma_anuluj(zrodlo);
        return;
    }
    if (znak == '\t') {
        forma_pole = (p + 1) % 3;
        odswiez_forme(zrodlo);
        return;
    }
    if (znak == '\n' || znak == '\r') {
        if (p < FP_POWT) {
            forma_pole = p + 1;
            odswiez_forme(zrodlo);
        } else {
            forma_zatwierdz(zrodlo);
        }
        return;
    }
    if (znak == '\b') {
        if (forma_len[p] > 0) {
            forma_len[p]--;
            forma_txt[p][forma_len[p]] = 0;
            forma_odswiez_pole(p);
        }
        return;
    }
    if (znak < 32 || znak > 126) return;
    if (p == FP_NAZWA && !nazwa_znak_ok(znak)) return;
    if (forma_len[p] >= maks) return;

    forma_txt[p][forma_len[p]++] = znak;
    forma_txt[p][forma_len[p]] = 0;
    forma_odswiez_pole(p);
}

static void forma_klik(int lx, int ly, int zrodlo)
{
    int cx = (bw - POLE_SZER) / 2;
    int p;

    for (p = 0; p < 3; p++) {
        if (k_trafia(lx, ly, cx, FORMA_Y0 + p * FORMA_KROK, POLE_SZER, POLE_WYS)) {
            forma_pole = p;
            odswiez_forme(zrodlo);
            return;
        }
    }
    if (k_trafia(lx, ly, bw / 2 - 160, 350, 150, 36)) {
        forma_zatwierdz(zrodlo);
        return;
    }
    if (k_trafia(lx, ly, bw / 2 + 10, 350, 150, 36)) {
        forma_anuluj(zrodlo);
        return;
    }
}

/* ------------------------------------------------------------------ */
/*  Ekran logowania                                                    */
/* ------------------------------------------------------------------ */

static void po_zalogowaniu(void)
{
    /* pulpit wczyta ikony z katalogu domowego, potem zamykamy ekran logowania */
    pulp_init();
    okno_zamknij(&okno_log);
}

static void log_probuj(void)
{
    if (wyb_log < 0 || !konta[wyb_log].aktywny) return;
    if (zaloguj(wyb_log, haslo_buf)) {
        po_zalogowaniu();
        return;
    }
    haslo_len = 0;
    haslo_buf[0] = 0;
    ustaw_komunikat("Nieprawidlowe haslo", 1);
    odswiez_log();
}

static void log_klik(int mx, int my)
{
    int n, widoczne, cx, i;
    int idx[KONTA_MAKS_UZYTKOWNIKOW];
    int w, h;

    ustaw_baze(okno_log.x, okno_log.y, okno_log.szerokosc, okno_log.wysokosc);
    w = bw;
    h = bh;

    if (tryb_log == LOG_NOWE) {
        forma_klik(mx, my, FORMA_LOGOWANIE);
        return;
    }

    if (k_trafia(mx, my, w / 2 - 190, h - 90, 180, 36)) {
        forma_wyczysc();
        komunikat[0] = 0;
        tryb_log = LOG_NOWE;
        odswiez_log();
        return;
    }
    if (k_trafia(mx, my, w / 2 + 10, h - 90, 180, 36)) {
        okno_zamknij(&okno_log);
        shutdown();
        return;
    }

    n = aktywni(idx, KONTA_MAKS_UZYTKOWNIKOW);
    widoczne = n < KARTY_MAX ? n : KARTY_MAX;
    cx = (w - POLE_SZER) / 2;

    for (i = 0; i < widoczne; i++) {
        if (k_trafia(mx, my, cx, 120 + i * KARTA_KROK, POLE_SZER, KARTA_H)) {
            wyb_log = idx[i];
            tryb_log = LOG_HASLO;
            haslo_len = 0;
            haslo_buf[0] = 0;
            komunikat[0] = 0;
            odswiez_log();
            return;
        }
    }
}

static int log_znak(struct okno *o, char znak, uint8_t ctrl)
{
    (void)o;
    (void)ctrl;

    ustaw_baze(okno_log.x, okno_log.y, okno_log.szerokosc, okno_log.wysokosc);

    if (tryb_log == LOG_NOWE) {
        forma_znak(znak, FORMA_LOGOWANIE);
        return 1;
    }

    if (tryb_log == LOG_HASLO) {
        if (znak == '\b') {
            if (haslo_len > 0) {
                haslo_len--;
                haslo_buf[haslo_len] = 0;
            }
            rys_pole_hasla_logowania();
            return 1;
        }
        if (znak == '\n' || znak == '\r') {
            log_probuj();
            return 1;
        }
        if (znak == 27) {
            tryb_log = LOG_WYBOR;
            haslo_len = 0;
            haslo_buf[0] = 0;
            odswiez_log();
            return 1;
        }
        if (znak >= 32 && znak <= 126 && haslo_len < KONTA_MAX_HASLO - 1) {
            haslo_buf[haslo_len++] = znak;
            haslo_buf[haslo_len] = 0;
            rys_pole_hasla_logowania();
        }
        return 1;
    }

    /* LOG_WYBOR: Enter na zaznaczonym koncie przechodzi do hasla */
    if ((znak == '\n' || znak == '\r') && wyb_log >= 0) {
        tryb_log = LOG_HASLO;
        haslo_len = 0;
        haslo_buf[0] = 0;
        odswiez_log();
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/*  Zarzadzanie kontami (dock: KONTA)                                  */
/* ------------------------------------------------------------------ */

static void zarz_klik(int mx, int my)
{
    int lx, ly, n, i, w, h;
    int idx[KONTA_MAKS_UZYTKOWNIKOW];
    int admin = konta_jest_administratorem();

    /* wspolrzedne wzgledem zawartosci okna (bez ramki i paska tytulu) */
    lx = mx - ZARZ_WEW_X;
    ly = my - ZARZ_WEW_Y;
    w = okno_zarz.szerokosc - 2 * ZARZ_WEW_X;
    h = okno_zarz.wysokosc - ZARZ_WEW_Y - ZARZ_WEW_DOL;
    ustaw_baze(okno_zarz.x + ZARZ_WEW_X, okno_zarz.y + ZARZ_WEW_Y, w, h);

    if (tryb_zarz == ZARZ_NOWE) {
        forma_klik(lx, ly, FORMA_ZARZADZANIE);
        return;
    }

    if (k_trafia(lx, ly, 14, h - 50, 120, 32)) {
        if (admin) {
            tryb_zarz = ZARZ_NOWE;
            forma_wyczysc();
            komunikat[0] = 0;
            odswiez_zarz();
        }
        return;
    }
    if (k_trafia(lx, ly, 144, h - 50, 120, 32)) {
        if (admin && wyb_zarz >= 0 && wyb_zarz != zal_idx &&
            konta[wyb_zarz].aktywny && !konta[wyb_zarz].admin) {
            konta[wyb_zarz].aktywny = 0;
            zapisz_dysk();
            wyb_zarz = zal_idx;
            ustaw_komunikat("Konto zostalo usuniete", 0);
            odswiez_zarz();
        } else {
            ustaw_komunikat("Nie mozna usunac tego konta", 1);
            odswiez_zarz();
        }
        return;
    }
    if (k_trafia(lx, ly, w - 134, h - 50, 120, 32)) {
        okno_zamknij(&okno_zarz);
        return;
    }

    n = aktywni(idx, KONTA_MAKS_UZYTKOWNIKOW);
    for (i = 0; i < n && i < ZARZ_WIERSZE; i++) {
        if (k_trafia(lx, ly, 14, 50 + i * 44, w - 28, 38)) {
            wyb_zarz = idx[i];
            odswiez_zarz();
            return;
        }
    }
}

static int zarz_znak(struct okno *o, char znak, uint8_t ctrl)
{
    (void)o;
    (void)ctrl;
    if (tryb_zarz == ZARZ_NOWE) {
        ustaw_baze(okno_zarz.x + ZARZ_WEW_X, okno_zarz.y + ZARZ_WEW_Y,
                   okno_zarz.szerokosc - 2 * ZARZ_WEW_X,
                   okno_zarz.wysokosc - ZARZ_WEW_Y - ZARZ_WEW_DOL);
        forma_znak(znak, FORMA_ZARZADZANIE);
        return 1;
    }
    if (znak == 27) okno_zamknij(&okno_zarz);
    return 1;
}

/* ------------------------------------------------------------------ */
/*  Punkty wejscia                                                     */
/* ------------------------------------------------------------------ */

void konta_start_systemu(void)
{
    zalogowany = 0;
    domowy_ok = 0;
    domowy_klaster = 0;
    zal_idx = -1;
    wczytaj_dysk();

    wyb_log = pierwszy_aktywny();
    wyb_zarz = -1;
    tryb_log = LOG_WYBOR;
    tryb_zarz = ZARZ_LISTA;
    haslo_len = 0;
    haslo_buf[0] = 0;
    forma_wyczysc();
    komunikat[0] = 0;
    komunikat_blad = 0;

    if (wyb_log < 0) {
        tryb_log = LOG_NOWE;
        ustaw_komunikat("Utworz konto administratora", 0);
    }

    okno_stworz_pelnoekranowy(&okno_log, "Logowanie", rys_log);
    okno_ustaw_obsluge_klikniecia(&okno_log, log_klik);
    okno_ustaw_pole_tekstowe_znak(&okno_log, log_znak);
}

void konta_zarzadzaj(void)
{
    if (!zalogowany) return;

    if (okno_zarz.otwarte) {
        if (okno_zarz.zminimalizowane) okno_przywroc(&okno_zarz);
        else {
            okno_ustaw_aktywne(&okno_zarz);
            okno_narysuj(&okno_zarz);
        }
        return;
    }

    tryb_zarz = ZARZ_LISTA;
    wyb_zarz = zal_idx;
    komunikat[0] = 0;
    komunikat_blad = 0;
    okno_stworz(&okno_zarz, (EKRAN_SZEROKOSC - ZARZ_W) / 2, 120, ZARZ_W, ZARZ_H,
                "Uzytkownicy", rys_zarz);
    okno_ustaw_obsluge_klikniecia(&okno_zarz, zarz_klik);
    okno_ustaw_pole_tekstowe_znak(&okno_zarz, zarz_znak);
}