/*
 * prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
 * prosze nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 */

#include <graphics/okno.h>
#include <graphics/czcionka.h>
#include <graphics/rysowanie.h>
#include <kernel/security/panika.h>
#include <sounds/uwaga.h>

static struct okno okno_debug;
static uint8_t debug_otwarte = 0;

static void debug_rysuj_zawartosc(int x, int y, int szerokosc, int wysokosc)
{
    (void)szerokosc;
    (void)wysokosc;
    rysuj_tekst_chicago(x + 20, y + 24, "Czy chcesz rozpoczac panike jadra?", KOLOR_CZARNY);
    rysuj_przycisk_95(x + 40, y + 64, 80, 24, "TAK", 0);
    rysuj_przycisk_95(x + 160, y + 64, 80, 24, "NIE", 0);
}

static void debug_obsluz_klik(int x, int y)
{
    if (x >= 48 && x < 128 && y >= 94 && y < 118) {
        panika("DEBUG: uzytkownik wybral panike");
    }
    else if (x >= 168 && x < 248 && y >= 94 && y < 118) {
        okno_zamknij(&okno_debug);
        debug_otwarte = 0;
    }
}

void debug_dialog_otworz(void)
{
    uwaga_sound();
    if (debug_otwarte) return;
    okno_stworz(&okno_debug, (EKRAN_SZEROKOSC - 300) / 2, (EKRAN_WYSOKOSC - 150) / 2,
                300, 150, "DEBUG", debug_rysuj_zawartosc);
    okno_ustaw_obsluge_klikniecia(&okno_debug, debug_obsluz_klik);
    debug_otwarte = 1;
}
