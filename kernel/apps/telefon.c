/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/


#include <kernel/apps/telefon.h>
#include <drivers/gsm/gsm.h>
#include <graphics/czcionka.h>
#include <graphics/okno.h>
#include <graphics/rysowanie.h>
#include <kernel/core/proces.h>

#define TEL_W 560
#define TEL_H 560
#define TEL_NUMBER_MAX 31
#define TEL_PIN_MAX 8
#define TEL_SMS_MAX 200
#define TEL_INBOX_COUNT 3
#define TEL_INBOX_TEXT 160

#define TEL_TEXT 0x001E293B
#define TEL_MUTED 0x0064748B
#define TEL_BLUE 0x003B82F6
#define TEL_GREEN 0x0016A34A
#define TEL_RED 0x00DC2626
#define TEL_WHITE 0x00FFFFFF
#define TEL_FIELD 0x00F1F5F9

enum telefon_pole {
    TEL_POLE_BRAK,
    TEL_POLE_NUMER,
    TEL_POLE_PIN,
    TEL_POLE_SMS
};

struct telefon_sms {
    char numer[GSM_NUMBER_LEN];
    char tresc[TEL_INBOX_TEXT];
};

static struct okno okno_telefon;
static enum telefon_pole aktywne_pole;
static char numer[TEL_NUMBER_MAX + 1];
static char pin[TEL_PIN_MAX + 1];
static char sms[TEL_SMS_MAX + 1];
static char status[80] = "Inicjalizacja modemu GSM";
static struct telefon_sms skrzynka[TEL_INBOX_COUNT];
static uint32_t skrzynka_n;

static int tel_len(const char *text);

static void tel_copy(char *dst, const char *src, uint32_t max)
{
    uint32_t i = 0;
    if (!max) return;
    while (src && src[i] && i + 1 < max) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static void tel_append(char *dst, const char *src, uint32_t max)
{
    uint32_t i = 0;
    while (i + 1 < max && dst[i]) i++;
    uint32_t j = 0;
    while (i + 1 < max && src && src[j]) dst[i++] = src[j++];
    if (max) dst[i] = 0;
}

static void tel_status(const char *text)
{
    tel_copy(status, text, sizeof(status));
    if (okno_telefon.otwarte) okno_narysuj(&okno_telefon);
}

static const char *tel_state_name(gsm_state_t state)
{
    switch (state) {
    case GSM_STATE_INIT: return "INICJALIZACJA";
    case GSM_STATE_READY: return "GOTOWY";
    case GSM_STATE_NEED_PIN: return "WYMAGA PIN";
    case GSM_STATE_NO_SIM: return "BRAK SIM";
    case GSM_STATE_ERROR: return "BLAD MODEMU";
    default: return "NIEURUCHOMIONY";
    }
}

static void tel_call_changed(uint8_t call_id, gsm_call_state_t state, const char *number_value)
{
    (void)call_id;
    switch (state) {
    case GSM_CALL_STATE_DIALING:
        tel_status("Wybieranie numeru...");
        break;
    case GSM_CALL_STATE_RINGING: {
        char text[80] = "Polaczenie przychodzace: ";
        tel_append(text, number_value, sizeof(text));
        tel_status(text);
        break;
    }
    case GSM_CALL_STATE_ACTIVE:
        tel_status("Polaczenie aktywne");
        break;
    case GSM_CALL_STATE_DISCONNECTING:
        tel_status("Rozlaczanie...");
        break;
    case GSM_CALL_STATE_IDLE:
        tel_status("Polaczenie zakonczone");
        break;
    default:
        break;
    }
}

static void tel_sms_received(const char *number_value, const char *message)
{
    for (uint32_t i = TEL_INBOX_COUNT - 1; i > 0; i--) skrzynka[i] = skrzynka[i - 1];
    tel_copy(skrzynka[0].numer, number_value, sizeof(skrzynka[0].numer));
    tel_copy(skrzynka[0].tresc, message, sizeof(skrzynka[0].tresc));
    if (skrzynka_n < TEL_INBOX_COUNT) skrzynka_n++;
    tel_status("Odebrano nowy SMS");
}

static void tel_network_changed(uint8_t registered)
{
    if (registered) tel_status("Zarejestrowano w sieci komorkowej");
    else tel_status("Brak rejestracji w sieci");
}

static void tel_select_field(enum telefon_pole field)
{
    char *buffer;
    int capacity;
    int length;
    if (!okno_telefon.otwarte) return;

    aktywne_pole = field;
    if (field == TEL_POLE_NUMER) {
        buffer = numer; capacity = TEL_NUMBER_MAX; length = tel_len(numer);
    } else if (field == TEL_POLE_PIN) {
        buffer = pin; capacity = TEL_PIN_MAX; length = tel_len(pin);
    } else {
        buffer = sms; capacity = TEL_SMS_MAX; length = tel_len(sms);
    }
    okno_ustaw_bufor_tekstu(&okno_telefon, buffer, length, capacity);
    if (!okno_telefon.w_polu_tekstowym) okno_wejdz_do_pola_tekstowego(&okno_telefon);
    okno_ustaw_kursor(&okno_telefon, length);
    okno_narysuj(&okno_telefon);
}

static int tel_len(const char *text)
{
    int n = 0;
    while (text[n]) n++;
    return n;
}

static void tel_pole_blit(int x, int y, const char *label, const char *value,
                          enum telefon_pole field, uint32_t width)
{
    const int base_x = 8;
    const int base_y = 30;
    rysuj_tekst_chicago(x + base_x, y + base_y - 17, label, TEL_MUTED);
    rysuj_prostokat(x + base_x + 2, y + base_y, width, 30, TEL_FIELD);
    rysuj_prostokat(x + base_x + 2, y + base_y, width, 1, TEL_BLUE);
    rysuj_tekst_chicago(x + base_x + 10, y + base_y + 8, value, TEL_TEXT);
    if (aktywne_pole == field && okno_telefon.w_polu_tekstowym && kursor_tekstowy_widoczny()) {
        int cursor_x = x + base_x + 10 + tel_len(value) * 8;
        if ((uint32_t)cursor_x < x + base_x + width - 2U)
            kursor_tekstowy_rysuj(cursor_x, y + base_y + 7);
    }
}

static void tel_button(int x, int y, const char *label, uint32_t color, int width)
{
    rysuj_prostokat(x, y, width, 32, color);
    rysuj_tekst_chicago(x + 10, y + 9, label, TEL_WHITE);
}

static const char *tel_call_state(gsm_call_state_t state)
{
    switch (state) {
    case GSM_CALL_STATE_DIALING: return "wybieranie";
    case GSM_CALL_STATE_RINGING: return "dzwoni";
    case GSM_CALL_STATE_ACTIVE: return "rozmowa";
    case GSM_CALL_STATE_HELD: return "wstrzymana";
    case GSM_CALL_STATE_DISCONNECTING: return "rozlaczanie";
    default: return "oczekuje";
    }
}

static void telefon_rysuj(int x, int y, int width, int height)
{
    (void)height;
    char line[112];
    gsm_state_t state = gsm_get_state();
    int signal = gsm_get_signal_strength();
    int battery = gsm_get_battery_percent();
    rysuj_tekst_chicago(x + 10, y + 7, "MODEM:", TEL_MUTED);
    rysuj_tekst_chicago(x + 68, y + 7, tel_state_name(state), state == GSM_STATE_READY ? TEL_GREEN : TEL_RED);
    rysuj_tekst_chicago(x + 250, y + 7, gsm_is_network_registered() ? "SIEC: OK" : "SIEC: BRAK", TEL_TEXT);

    line[0] = 0;
    tel_append(line, "STATUS: ", sizeof(line));
    tel_append(line, status, sizeof(line));
    rysuj_tekst_chicago(x + 10, y + 25, line, TEL_TEXT);

    tel_pole_blit(x, y + 40, "NUMER TELEFONU", numer, TEL_POLE_NUMER, width - 36);
    tel_button(x + 10, y + 80, "DZWON", TEL_GREEN, 110);
    tel_button(x + 130, y + 80, "ODBIERZ", TEL_BLUE, 110);
    tel_button(x + 250, y + 80, "ROZLACZ", TEL_RED, 110);

    tel_pole_blit(x, y + 138, "PIN KARTY SIM", pin, TEL_POLE_PIN, 330);
    tel_button(x + 354, y + 138, "USTAW PIN", TEL_BLUE, 126);

    tel_pole_blit(x, y + 210, "TRESC SMS", sms, TEL_POLE_SMS, width - 36);
    tel_button(x + 10, y + 282, "WYSYLIJ SMS", TEL_GREEN, 150);

    rysuj_tekst_chicago(x + 10, y + 326, "OSTATNIE WIADOMOSCI", TEL_TEXT);
    for (uint32_t i = 0; i < skrzynka_n; i++) {
        int row_y = y + 348 + (int)i * 40;
        line[0] = 0;
        tel_append(line, skrzynka[i].numer, sizeof(line));
        tel_append(line, ": ", sizeof(line));
        tel_append(line, skrzynka[i].tresc, sizeof(line));
        rysuj_prostokat(x + 8, row_y - 3, width - 20, 1, 0x00CBD5E1);
        rysuj_tekst_chicago(x + 10, row_y + 3, line, TEL_TEXT);
    }

    line[0] = 0;
    if (signal >= 0 && signal <= 100) {
        tel_append(line, "ZASIEG ", sizeof(line));
        int n = tel_len(line);
        if (signal >= 100) { line[n++] = '1'; line[n++] = '0'; line[n++] = '0'; }
        else if (signal >= 10) { line[n++] = (char)('0' + signal / 10); line[n++] = (char)('0' + signal % 10); }
        else line[n++] = (char)('0' + signal);
        line[n++] = '%'; line[n] = 0;
        tel_append(line, "  |  ", sizeof(line));
    }
    if (battery >= 0 && battery <= 100) {
        tel_append(line, "BATERIA ", sizeof(line));
        int n = tel_len(line);
        if (battery >= 100) { line[n++] = '1'; line[n++] = '0'; line[n++] = '0'; }
        else if (battery >= 10) { line[n++] = (char)('0' + battery / 10); line[n++] = (char)('0' + battery % 10); }
        else line[n++] = (char)('0' + battery);
        line[n++] = '%'; line[n] = 0;
        rysuj_tekst_chicago(x + 10, y + 470, line, TEL_MUTED);
    }

    gsm_call_t *calls = gsm_get_calls();
    for (uint32_t i = 0; i < GSM_MAX_CALLS; i++) {
        if (!calls[i].used) continue;
        line[0] = 0;
        tel_append(line, "ROZMOWA: ", sizeof(line));
        tel_append(line, calls[i].number, sizeof(line));
        tel_append(line, " (", sizeof(line));
        tel_append(line, tel_call_state(calls[i].state), sizeof(line));
        tel_append(line, ")", sizeof(line));
        rysuj_tekst_chicago(x + 10, y + 490, line, TEL_BLUE);
        break;
    }
}

static void tel_focus_off(void)
{
    aktywne_pole = TEL_POLE_BRAK;
    if (okno_telefon.w_polu_tekstowym) okno_wyjdz_z_pola_tekstowego(&okno_telefon);
}

static void tel_dial(void)
{
    int result = gsm_dial(numer);
    tel_status(result > 0 ? "Rozpoczeto wybieranie" : "Nie mozna zadzwonic: sprawdz SIM i siec");
}

static void tel_answer(void)
{
    gsm_call_t *calls = gsm_get_calls();
    for (uint32_t i = 0; i < GSM_MAX_CALLS; i++) {
        if (calls[i].used && calls[i].state == GSM_CALL_STATE_RINGING) {
            tel_status(gsm_answer(calls[i].call_id) == 0 ? "Odbieranie polaczenia" : "Blad odbierania");
            return;
        }
    }
    tel_status("Brak polaczenia przychodzacego");
}

static void tel_hangup(void)
{
    gsm_call_t *calls = gsm_get_calls();
    for (uint32_t i = 0; i < GSM_MAX_CALLS; i++) {
        if (calls[i].used) {
            tel_status(gsm_hangup(calls[i].call_id) == 0 ? "Rozlaczanie polaczenia" : "Blad rozlaczania");
            return;
        }
    }
    tel_status("Brak aktywnego polaczenia");
}

static void tel_set_pin(void)
{
    tel_status(gsm_set_pin(pin) == 0 ? "Wyslano PIN do modemu" : "Nie mozna ustawic PIN-u");
}

static void tel_send_sms(void)
{
    int result = gsm_send_sms(numer, sms);
    if (result == 0) {
        sms[0] = 0;
        tel_focus_off();
        tel_status("SMS dodany do kolejki wysylania");
    } else if (result == -1) tel_status("SMS: modem lub siec nie sa gotowe");
    else if (result == -2) tel_status("SMS: niepoprawny numer");
    else if (result == -3) tel_status("SMS: wiadomosc jest za dluga");
    else if (result == -4) tel_status("SMS: wpisz tresc wiadomosci");
    else tel_status("SMS: kolejka modemu jest pelna");
}

static int tel_character(struct okno *window, char ch, uint8_t ctrl)
{
    (void)ctrl;
    char *buffer = 0;
    int limit = 0;
    if (aktywne_pole == TEL_POLE_NUMER) { buffer = numer; limit = TEL_NUMBER_MAX; }
    else if (aktywne_pole == TEL_POLE_PIN) { buffer = pin; limit = TEL_PIN_MAX; }
    else if (aktywne_pole == TEL_POLE_SMS) { buffer = sms; limit = TEL_SMS_MAX; }
    if (!buffer) return 1;

    if (ch == '\n' || ch == '\r') {
        if (aktywne_pole == TEL_POLE_NUMER) tel_dial();
        else if (aktywne_pole == TEL_POLE_PIN) tel_set_pin();
        else tel_send_sms();
        return 1;
    }

    int length = tel_len(buffer);
    if (ch == '\b') {
        if (length > 0) buffer[length - 1] = 0;
    } else if (length < limit && ch >= 32 && ch <= 126) {
        int accepted = 0;
        if (aktywne_pole == TEL_POLE_NUMER)
            accepted = (ch >= '0' && ch <= '9') || ch == '+' || ch == '*' || ch == '#';
        else if (aktywne_pole == TEL_POLE_PIN)
            accepted = ch >= '0' && ch <= '9';
        else
            accepted = 1;
        if (accepted) { buffer[length++] = ch; buffer[length] = 0; }
    }

    window->tekst_dlugosc = length;
    window->kursor_pozycja = length;
    okno_narysuj(window);
    return 1;
}

static void telefon_klik(int x, int y)
{
    if (x >= 18 && x < 524 && y >= 70 && y < 102) {
        tel_select_field(TEL_POLE_NUMER);
        return;
    }
    if (x >= 18 && x < 358 && y >= 168 && y < 200) {
        tel_select_field(TEL_POLE_PIN);
        return;
    }
    if (x >= 18 && x < 524 && y >= 240 && y < 300) {
        tel_select_field(TEL_POLE_SMS);
        return;
    }

    tel_focus_off();
    if (y >= 110 && y < 142) {
        if (x >= 10 && x < 120) tel_dial();
        else if (x >= 130 && x < 240) tel_answer();
        else if (x >= 250 && x < 360) tel_hangup();
    } else if (x >= 362 && x < 510 && y >= 168 && y < 202) {
        tel_set_pin();
    } else if (x >= 10 && x < 170 && y >= 312 && y < 346) {
        tel_send_sms();
    }
}

void telefon_init(void)
{
    gsm_set_callbacks(tel_call_changed, tel_sms_received, 0, tel_network_changed, 0);
}

void telefon_otworz(void)
{
    if (okno_telefon.otwarte) {
        okno_ustaw_aktywne(&okno_telefon);
        okno_odrysuj_wszystkie();
        return;
    }

    telefon_init();
    int x = (EKRAN_SZEROKOSC - TEL_W) / 2;
    int y = (EKRAN_WYSOKOSC - TEL_H) / 2;
    okno_stworz(&okno_telefon, x, y, TEL_W, TEL_H, "TELEFON", telefon_rysuj);
    proces_rejestruj_okno("TELEFON", &okno_telefon);
    okno_ustaw_obsluge_klikniecia(&okno_telefon, telefon_klik);
    okno_ustaw_pole_tekstowe_znak(&okno_telefon, tel_character);
    tel_status("Telefon gotowy");
    tel_select_field(TEL_POLE_NUMER);
}
