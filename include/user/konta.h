/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#ifndef USER_KONTA_H
#define USER_KONTA_H

#include <stdint.h>

#define KONTA_MAKS_UZYTKOWNIKOW 16
#define KONTA_MAX_NAZWA         24     /* 23 znaki + NUL */
#define KONTA_MAX_HASLO         32     /* 31 znakow + NUL */
#define KONTA_KATALOG_MAX       9      /* nazwa katalogu 8.3 + NUL */
#define KONTA_PLIK_DANYCH       "KONTA.DAT"
#define KONTA_KATALOG_GLOWNY    "UZYTKOW"

struct konto_uzytkownika {
    char     nazwa[KONTA_MAX_NAZWA];
    char     katalog_domowy[KONTA_KATALOG_MAX];
    uint8_t  sol[16];
    uint8_t  hash_hasla[32];
    uint32_t kolor_tla;
    uint8_t  aktywny;
    uint8_t  admin;
};

/* Uruchamiane przy starcie: pokazuje ekran logowania (albo tworzenia
 * pierwszego konta, gdy nie ma zadnego aktywnego). Nie blokuje petli. */
void konta_start_systemu(void);

/* Dock "KONTA": okno zarzadzania uzytkownikami (tylko po zalogowaniu). */
void konta_zarzadzaj(void);

uint8_t     konta_czy_zalogowano(void);
const char *konta_pobierz_nazwa_uzytkownika(void);
const char *konta_pobierz_katalog_domowy(void);
uint8_t     konta_jest_administratorem(void);

/* Klaster katalogu domowego zalogowanego uzytkownika, 0 gdy brak. */
uint32_t    konta_klaster_domowy(void);

/* Ustawia biezacy katalog na katalog domowy zalogowanego uzytkownika.
 * Nie odczytuje dysku - uzywa klastra zapamietanego przy logowaniu.
 * Bez zalogowania ustawia katalog glowny woluminu. */
int konta_wejdz_do_domu(void);

#endif