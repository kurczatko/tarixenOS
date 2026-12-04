/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <drivers/baterie/bateria.h>
#include <graphics/rysowanie.h>
#include <graphics/czcionka.h>

/* Adres SMBus baterii inteligentnej (SBS). */
#define SBS_ADDR 0xB0

/* Komendy SBS (Smart Battery System). */
#define SBS_TEMPERATURA      0x08
#define SBS_NAPIECIE         0x09
#define SBS_PRAD             0x0A
#define SBS_STATUS           0x0D
#define SBS_CYKLE            0x0E
#define SBS_POZOSTALA        0x0F
#define SBS_PROJEKTOWA_POJ   0x10
#define SBS_PELNA            0x11
#define SBS_PROJEKTOWE_NAPIE 0x12
#define SBS_NUMER_SERYJNY    0x13
#define SBS_PRODUCENT        0x14
#define SBS_MODEL            0x15
#define SBS_CHEMIA           0x16
#define SBS_RSOC             0x17
#define SBS_CZAS_DO_PUSTEJ   0x18
#define SBS_CZAS_DO_PELNEJ   0x19

#define SBS_UNKNOWN_TIME 0xFFFF

/* Maski flag statusu SBS (BatteryStatus). */
#define BS_ERROR_MASK       0x8000
#define BS_OVER_TEMP        0x4000
#define BS_TERMINATE_CHARGE 0x2000
#define BS_FULLY_CHARGED    0x1000
#define BS_DISCHARGING      0x0800
#define BS_FULLY_DISCHARGED 0x0400
#define BS_TERMINATE_DISCH  0x0200
#define BS_INITIALIZED      0x0100

/* Wymiary i polozenie ikony baterii na pasku. */
#define BATERIA_IKONA_W 26
#define BATERIA_IKONA_H 16
#define BATERIA_IKONA_X 300
#define BATERIA_IKONA_Y 10

typedef int (*smb_read_word_fn)(uint8_t addr, uint8_t cmd, uint16_t *out);
typedef int (*smb_read_block_fn)(uint8_t addr, uint8_t cmd, uint8_t *buf, uint8_t max, uint8_t *len);

static smb_read_word_fn  smb_read_word_hook  = 0;
static smb_read_block_fn smb_read_block_hook = 0;

extern "C" void bateria_ustaw_smbus(smb_read_word_fn rw, smb_read_block_fn rb)
{
    smb_read_word_hook = rw;
    smb_read_block_hook = rb;
}

static int sbs_read_word(uint8_t cmd, uint16_t *out)
{
    if (!smb_read_word_hook || !out) return -1;
    return smb_read_word_hook(SBS_ADDR, cmd, out);
}

static int sbs_read_string(uint8_t cmd, char *bufor, uint8_t rozmiar)
{
    uint8_t buf[32];
    uint8_t len = 0;
    uint8_t i;

    if (!smb_read_block_hook || !bufor || rozmiar == 0) return -1;
    if (smb_read_block_hook(SBS_ADDR, cmd, buf, sizeof(buf), &len) != 0) {
        bufor[0] = 0;
        return -1;
    }
    if (len > rozmiar - 1) len = (uint8_t)(rozmiar - 1);
    for (i = 0; i < len; i++) bufor[i] = (char)buf[i];
    bufor[len] = 0;
    return 0;
}


static Bateria bateria_g;

Bateria *bateria_pobierz(void)
{
    return &bateria_g;
}

Bateria::Bateria(void)
{
    uint8_t i;

    dane.procent = 0;
    dane.pojemnosc_aktualna_mah = 0;
    dane.pojemnosc_projektowa_mah = 0;
    dane.pojemnosc_pelna_mah = 0;
    dane.napiecie_mv = 0;
    dane.prad_ma = 0;
    dane.temperatura_c = 0;
    dane.cykle_ladowania = 0;
    dane.zuzycie_procent = 0;
    dane.czas_do_pelnego_min = 0xFFFFFFFF;
    dane.czas_do_rozladowania_min = 0xFFFFFFFF;
    dane.stan = BATERIA_NIEZNANA;
    dane.producent[0] = 0;
    dane.model[0] = 0;
    dane.numer_seryjny[0] = 0;
    dane.chemia[0] = 0;
    dane.dostepna = 0;
    dane.ladowarka_podlaczone = 0;
    dane.inteligentna = 0;
    for (i = 0; i < 8; i++) dane.rezerwa[i] = 0;

    prog_krytyczny = 10;
    zmiana_stanu = 0;
    ec_dostepny = 0;
    smb_dostepny = 0;
    ec_adres_bazowy = 0;
    licznik_odswiezen = 0;
    stan_poprzedni = BATERIA_NIEZNANA;
    inicjalizowane = 0;
    ostatni_status = 0;
    ostatni_prad = 0;
}


int Bateria::sbs_pobierz_slowo(uint8_t polecenie, uint16_t *wartosc)
{
    return sbs_read_word(polecenie, wartosc);
}

int Bateria::sbs_pobierz_lancuch(uint8_t polecenie, char *bufor, uint8_t rozmiar)
{
    return sbs_read_string(polecenie, bufor, rozmiar);
}

int Bateria::detekuj_baterie(void)
{
    uint16_t v = 0;
    if (sbs_pobierz_slowo(SBS_PROJEKTOWA_POJ, &v) != 0) return -1;
    if (v == 0 || v == 0xFFFF) return -1;
    dane.pojemnosc_projektowa_mah = v;
    dane.inteligentna = 1;
    dane.dostepna = 1;
    return 0;
}

void Bateria::pobierz_identyfikatory(void)
{
    sbs_pobierz_lancuch(SBS_PRODUCENT, dane.producent, sizeof(dane.producent));
    sbs_pobierz_lancuch(SBS_MODEL, dane.model, sizeof(dane.model));
    sbs_pobierz_lancuch(SBS_CHEMIA, dane.chemia, sizeof(dane.chemia));
    {
        uint16_t sn = 0;
        if (sbs_pobierz_slowo(SBS_NUMER_SERYJNY, &sn) == 0) {
            static const char hx[] = "0123456789ABCDEF";
            dane.numer_seryjny[0] = hx[(sn >> 12) & 0xF];
            dane.numer_seryjny[1] = hx[(sn >> 8) & 0xF];
            dane.numer_seryjny[2] = hx[(sn >> 4) & 0xF];
            dane.numer_seryjny[3] = hx[sn & 0xF];
            dane.numer_seryjny[4] = 0;
        }
    }
}

void Bateria::aktualizuj_pomiar(void)
{
    uint16_t w = 0;

    if (!dane.inteligentna) return;

    if (sbs_pobierz_slowo(SBS_TEMPERATURA, &w) == 0) {
        int32_t dziesiate = (int32_t)w - 2732;
        dane.temperatura_c = dziesiate / 10;
    }
    if (sbs_pobierz_slowo(SBS_NAPIECIE, &w) == 0) {
        dane.napiecie_mv = w;
    }
    if (sbs_pobierz_slowo(SBS_PRAD, &w) == 0) {
        dane.prad_ma = (int32_t)(int16_t)w;
        ostatni_prad = dane.prad_ma;
    }
    if (sbs_pobierz_slowo(SBS_STATUS, &w) == 0) {
        ostatni_status = w;
    }
    if (sbs_pobierz_slowo(SBS_CYKLE, &w) == 0) {
        dane.cykle_ladowania = w;
    }

    if (sbs_pobierz_slowo(SBS_POZOSTALA, &w) == 0) dane.pojemnosc_aktualna_mah = w;
    if (sbs_pobierz_slowo(SBS_PELNA, &w) == 0)     dane.pojemnosc_pelna_mah = w;

    if (sbs_pobierz_slowo(SBS_RSOC, &w) == 0 && w <= 100) {
        dane.procent = (uint8_t)w;
    } else if (dane.pojemnosc_pelna_mah != 0) {
        dane.procent = (uint8_t)((uint32_t)dane.pojemnosc_aktualna_mah * 100 / dane.pojemnosc_pelna_mah);
    }

    if (dane.pojemnosc_projektowa_mah != 0 && dane.pojemnosc_pelna_mah != 0) {
        uint32_t zdrowie = (uint32_t)dane.pojemnosc_pelna_mah * 100U / dane.pojemnosc_projektowa_mah;
        dane.zuzycie_procent = (zdrowie >= 100) ? 0 : (uint8_t)(100U - zdrowie);
    }

    if (sbs_pobierz_slowo(SBS_NAPIECIE, &w) == 0) dane.napiecie_mv = w;
}

enum stan_baterii Bateria::stan_z_statusu(uint16_t status)
{
    if (status & BS_ERROR_MASK) {
        return BATERIA_NIEZNANA;
    }
    if (status & (BS_OVER_TEMP | BS_TERMINATE_CHARGE)) return BATERIA_KRYTYCZNA;
    if (status & BS_FULLY_CHARGED)                     return BATERIA_PENA;
    if (status & BS_DISCHARGING) {
        if (status & (BS_FULLY_DISCHARGED | BS_TERMINATE_DISCH)) return BATERIA_KRYTYCZNA;
        return BATERIA_ROZLADOWYWUJE_SIE;
    }
    if (status & BS_INITIALIZED) {
        return (dane.prad_ma > 0) ? BATERIA_LADUJE_SIE : BATERIA_NIEZNANA;
    }
    return BATERIA_NIEZNANA;
}

void Bateria::aktualizuj_stan(void)
{
    if (!dane.dostepna) {
        dane.stan = BATERIA_BRAK_BATERII;
        return;
    }
    dane.stan = stan_z_statusu(ostatni_status);

    if (dane.stan == BATERIA_ROZLADOWYWUJE_SIE && dane.procent <= prog_krytyczny) {
        dane.stan = BATERIA_KRYTYCZNA;
    }
}

void Bateria::oblicz_czas_pracy(void)
{
    uint16_t w = 0;
    dane.czas_do_pelnego_min = 0xFFFFFFFF;
    dane.czas_do_rozladowania_min = 0xFFFFFFFF;
    if (!dane.inteligentna) return;

    if (sbs_pobierz_slowo(SBS_CZAS_DO_PUSTEJ, &w) == 0 && w != SBS_UNKNOWN_TIME) {
        dane.czas_do_rozladowania_min = w;
    }
    if (sbs_pobierz_slowo(SBS_CZAS_DO_PELNEJ, &w) == 0 && w != SBS_UNKNOWN_TIME) {
        dane.czas_do_pelnego_min = w;
    }
}

int Bateria::inicjalizuj(void)
{
    uint16_t w = 0;

    dane.dostepna = 0;
    dane.inteligentna = 0;
    inicjalizowane = 0;

    if (detekuj_baterie() != 0) {
        return -1;
    }

    if (sbs_pobierz_slowo(SBS_PROJEKTOWE_NAPIE, &w) == 0) {
        if (dane.napiecie_mv == 0) dane.napiecie_mv = w;
    }

    pobierz_identyfikatory();
    aktualizuj_pomiar();
    aktualizuj_stan();
    oblicz_czas_pracy();
    stan_poprzedni = dane.stan;
    inicjalizowane = 1;
    return 0;
}

void Bateria::odswiez(void)
{
    if (!inicjalizowane) return;

    aktualizuj_pomiar();
    aktualizuj_stan();
    oblicz_czas_pracy();

    if (zmiana_stanu && dane.stan != stan_poprzedni) {
        zmiana_stanu(dane.stan);
        stan_poprzedni = dane.stan;
    }
    licznik_odswiezen++;
}

uint8_t Bateria::czy_dostepna(void) { return dane.dostepna; }

void Bateria::pobierz_info(struct bateria_info *info)
{
    if (info) *info = dane;
}

uint8_t Bateria::pobierz_procent(void)          { return dane.procent; }
uint32_t Bateria::pobierz_pojemnosc_mah(void)   { return dane.pojemnosc_aktualna_mah; }
uint32_t Bateria::pobierz_napiecie_mv(void)     { return dane.napiecie_mv; }
int32_t  Bateria::pobierz_prad_ma(void)         { return dane.prad_ma; }
int32_t  Bateria::pobierz_temperature_c(void)   { return dane.temperatura_c; }
enum stan_baterii Bateria::pobierz_stan(void)   { return dane.stan; }
uint16_t Bateria::pobierz_cykle(void)           { return dane.cykle_ladowania; }
uint8_t  Bateria::pobierz_zuzycie(void)         { return dane.zuzycie_procent; }
uint32_t Bateria::pobierz_czas_do_pelnego_min(void)       { return dane.czas_do_pelnego_min; }
uint32_t Bateria::pobierz_czas_do_rozladowania_min(void)  { return dane.czas_do_rozladowania_min; }

uint8_t Bateria::czy_ladowarka_podlaczone(void)
{
    return (dane.prad_ma > 0) ? 1 : 0;
}

void Bateria::ustaw_prog_krytyczny(uint8_t procent) { prog_krytyczny = procent; }
uint8_t Bateria::pobierz_prog_krytyczny(void)       { return prog_krytyczny; }
uint8_t Bateria::czy_krytyczny(void)                { return dane.procent <= prog_krytyczny; }

void Bateria::zarejestruj_callback(void (*funkcja)(enum stan_baterii)) { zmiana_stanu = funkcja; }
void Bateria::usun_callback(void)                                      { zmiana_stanu = 0; }
extern "C" {

int bateria_init(void)                    { return bateria_g.inicjalizuj(); }
void bateria_odswiez(void)                { bateria_g.odswiez(); }
uint8_t bateria_czy_dostepna(void)        { return bateria_g.czy_dostepna(); }
void bateria_pobierz_info(struct bateria_info *info) { bateria_g.pobierz_info(info); }
uint8_t bateria_pobierz_procent(void)     { return bateria_g.pobierz_procent(); }
uint32_t bateria_pobierz_pojemnosc_mah(void) { return bateria_g.pobierz_pojemnosc_mah(); }
uint32_t bateria_pobierz_napiecie_mv(void)   { return bateria_g.pobierz_napiecie_mv(); }
int32_t  bateria_pobierz_prad_ma(void)       { return bateria_g.pobierz_prad_ma(); }
int32_t  bateria_pobierz_temperature_c(void) { return bateria_g.pobierz_temperature_c(); }
enum stan_baterii bateria_pobierz_stan(void) { return bateria_g.pobierz_stan(); }
uint16_t bateria_pobierz_cykle(void)         { return bateria_g.pobierz_cykle(); }
uint8_t  bateria_pobierz_zuzycie(void)       { return bateria_g.pobierz_zuzycie(); }
uint32_t bateria_pobierz_czas_do_pelnego_min(void)      { return bateria_g.pobierz_czas_do_pelnego_min(); }
uint32_t bateria_pobierz_czas_do_rozladowania_min(void) { return bateria_g.pobierz_czas_do_rozladowania_min(); }
uint8_t  bateria_czy_ladowarka_podlaczone(void) { return bateria_g.czy_ladowarka_podlaczone(); }
void     bateria_ustaw_prog_krytyczny(uint8_t p) { bateria_g.ustaw_prog_krytyczny(p); }
uint8_t  bateria_pobierz_prog_krytyczny(void)   { return bateria_g.pobierz_prog_krytyczny(); }
uint8_t  bateria_czy_krytyczny(void)            { return bateria_g.czy_krytyczny(); }
void bateria_zarejestruj_callback(void (*f)(enum stan_baterii)) { bateria_g.zarejestruj_callback(f); }
void bateria_usun_callback(void)                                { bateria_g.usun_callback(); }
void bateria_poll(void)                                         { bateria_odswiez(); }

}


static void bateria_ui_liczba_na_tekst(uint32_t v, char *bufor, uint8_t rozmiar)
{
    char tmp[12];
    uint8_t i = 0;
    uint8_t j = 0;
    if (rozmiar == 0) return;
    if (v == 0) { bufor[0] = '0'; bufor[1] = 0; return; }
    while (v > 0 && i < sizeof(tmp) - 1) { tmp[i++] = (char)('0' + (v % 10)); v /= 10; }
    while (i > 0 && j + 1 < rozmiar) bufor[j++] = tmp[--i];
    bufor[j] = 0;
}

static void bateria_ui_draw_icon(int x, int y, uint8_t procent, uint8_t ladowarka,
                                 enum stan_baterii stan)
{
    uint32_t kolor;
    uint8_t wypelnienie;
    uint8_t i;

    if (stan == BATERIA_KRYTYCZNA || procent < 15) kolor = 0x00FF0000;
    else if (procent < 40)                         kolor = 0x00FFFF00;
    else                                           kolor = 0x0000FF00;
    if (ladowarka) kolor = 0x000000FF;

    rysuj_prostokat(x, y, BATERIA_IKONA_W, BATERIA_IKONA_H, 0x003A4B5C);
    rysuj_prostokat(x + 8, y, 8, 4, 0x003A4B5C);
    rysuj_prostokat(x + 2, y + 4, 20, 16, 0x00000000);

    wypelnienie = (uint8_t)((uint16_t)procent * 16 / 100);
    if (wypelnienie > 16) wypelnienie = 16;
    for (i = 0; i < wypelnienie; i++) {
        rysuj_prostokat(x + 4, y + 6 + (16 - wypelnienie) + i, 16, 1, kolor);
    }

    if (ladowarka) {
        rysuj_piksel(x + 10, y + 2, 0x00FFFFFF);
        rysuj_piksel(x + 14, y + 2, 0x00FFFFFF);
        rysuj_piksel(x + 12, y + 3, 0x00FFFFFF);
    }

    rysuj_prostokat(x, y, BATERIA_IKONA_W, 1, 0x00FFFFFF);
    rysuj_prostokat(x, y, 1, BATERIA_IKONA_H, 0x00FFFFFF);
    rysuj_prostokat(x + BATERIA_IKONA_W - 1, y, 1, BATERIA_IKONA_H, 0x00FFFFFF);
    rysuj_prostokat(x, y + BATERIA_IKONA_H - 1, BATERIA_IKONA_W, 1, 0x00FFFFFF);
}

extern "C" void bateria_ui_rysuj_pasek(void)
{
    char liczba[12];
    char tekst[16];
    uint8_t n = 0;
    uint8_t k = 0;

    if (!bateria_czy_dostepna()) return;

    bateria_ui_draw_icon(BATERIA_IKONA_X, BATERIA_IKONA_Y,
                         bateria_pobierz_procent(),
                         bateria_czy_ladowarka_podlaczone(),
                         bateria_pobierz_stan());

    bateria_ui_liczba_na_tekst(bateria_pobierz_procent(), liczba, sizeof(liczba));
    while (liczba[k] && n < sizeof(tekst) - 2) tekst[n++] = liczba[k++];
    tekst[n++] = '%';
    tekst[n] = 0;

    rysuj_tekst_chicago(BATERIA_IKONA_X - 30, BATERIA_IKONA_Y + 2, tekst, 0x00FFFFFF);
}
