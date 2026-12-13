/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <drivers/drukarki/drukarka.h>
#include <stdint.h>

/*I/O portow*/

static inline uint8_t drk_inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void drk_outb(uint16_t port, uint8_t value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

/*port rownolegly LPT1 (Centronics / IEEE 1284 w trybie zgodnosci)*/

#define DRK_LPT1_BASE       0x378U
#define DRK_LPT_DATA        0U   /*offset rejestru danych*/
#define DRK_LPT_STATUS      1U   /*offset rejestru statusu (tylko odczyt)*/
#define DRK_LPT_CTRL        2U   /*offset rejestru kontrolnego*/

/*bity statusu (wartosci rejestru; ERROR, BUSY sa aktywne niskim poziomem na zlaczu)*/
#define DRK_ST_ERROR        0x08U   /*0 = blad drukarki, offline lub brak papieru*/
#define DRK_ST_SELECT       0x10U   /*1 = drukarka wybrana, online*/
#define DRK_ST_PAPER_OUT    0x20U   /*1 = brak papieru*/
#define DRK_ST_READY        0x80U   /*1 = gotowa (BUSY jest zanegowany)*/

/*bity kontrolne (STROBE i SELECT IN sa odwrocone sprzetowo, INIT nie)*/
#define DRK_CTL_STROBE      0x01U   /*1 = impuls zapisu danych na zlaczu*/
#define DRK_CTL_INIT        0x04U   /*1 = brak resetu drukarki*/
#define DRK_CTL_SELECT_IN   0x08U   /*1 = SELECT IN aktywne na zlaczu*/
#define DRK_CTL_IDLE        (DRK_CTL_INIT | DRK_CTL_SELECT_IN)

/*parametry wydruku*/
#define DRK_COLUMNS         80U
#define DRK_LINES_PER_PAGE  60U
#define DRK_TAB_WIDTH       8U
#define DRK_READY_SPINS     500000U
#define DRK_STROBE_DELAY_US 2U

static const char drk_pcl_setup[] =
    "\033E"
    "\033&l0O"
    "\033&l6D"
    "\033&l60P"
    "\033(s0P"
    "\033(s10H"
    "\033(s12V"
    "\033(2N";

#define DRK_PCL_RESET_SEQ   "\033E"

/*stan sterownika*/

static uint16_t drk_base = DRK_LPT1_BASE;
static uint8_t drk_ready = 0;
static uint32_t drk_col = 0;
static uint32_t drk_line = 0;
static struct drk_stats drk_stats_data;

/*pomocnicze*/

static void drk_delay_us(uint32_t us)
{
    for (volatile uint32_t i = 0; i < us; i++) {
        for (volatile uint32_t j = 0; j < 48U; j++);
    }
}

static void drk_zero_stats(void)
{
    uint8_t *p = (uint8_t *)&drk_stats_data;
    for (uint32_t i = 0; i < sizeof(drk_stats_data); i++) p[i] = 0;
}

static uint8_t drk_read_status(void)
{
    return drk_inb((uint16_t)(drk_base + DRK_LPT_STATUS));
}

/*zamiana bitow statusu na kod bledu
  kolejnosc: papier, offline, blad ogolny
  (brak papieru ustawia tez ERROR, wiec papier musi byc sprawdzony pierwszy)*/

static drk_status_t drk_decode_status(uint8_t st)
{
    if (st & DRK_ST_PAPER_OUT) return DRK_ERR_PAPER;
    if (!(st & DRK_ST_SELECT)) return DRK_ERR_OFFLINE;
    if (!(st & DRK_ST_ERROR))  return DRK_ERR_FAULT;
    return DRK_OK;
}

/*wysylanie jednego bajtu: w pętli sprawdza bledy (BUSY bywa wysoki takze
  przy braku papieru), czeka na gotowosc, pulsuje STROBE*/

static drk_status_t drk_put_byte(uint8_t b)
{
    uint32_t spins = 0;

    for (;;) {
        uint8_t st = drk_read_status();

        drk_status_t err = drk_decode_status(st);
        if (err != DRK_OK) {
            drk_stats_data.errors++;
            return err;
        }

        if (st & DRK_ST_READY) break;

        if (++spins >= DRK_READY_SPINS) {
            drk_stats_data.timeouts++;
            drk_stats_data.errors++;
            return DRK_ERR_TIMEOUT;
        }
    }

    drk_outb((uint16_t)(drk_base + DRK_LPT_DATA), b);
    drk_delay_us(DRK_STROBE_DELAY_US);

    /*STROBE aktywny (bit 0 = 1 daje niski poziom na zlaczu)*/
    drk_outb((uint16_t)(drk_base + DRK_LPT_CTRL), (uint8_t)(DRK_CTL_IDLE | DRK_CTL_STROBE));
    drk_delay_us(DRK_STROBE_DELAY_US);
    drk_outb((uint16_t)(drk_base + DRK_LPT_CTRL), DRK_CTL_IDLE);

    drk_stats_data.bytes_sent++;
    return DRK_OK;
}

/*wysylanie ciagu bajtow bez zadnej interpretacji*/

static drk_status_t drk_put_bytes(const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++) {
        drk_status_t err = drk_put_byte(data[i]);
        if (err != DRK_OK) return err;
    }
    return DRK_OK;
}

static drk_status_t drk_put_string(const char *s)
{
    uint32_t n = 0;
    while (s[n] != '\0') n++;
    return drk_put_bytes((const uint8_t *)s, n);
}

/*wysuniecie strony (FF) i licznik stron*/

static drk_status_t drk_form_feed(void)
{
    drk_status_t err = drk_put_byte(0x0CU);
    if (err != DRK_OK) return err;
    drk_line = 0;
    drk_col = 0;
    drk_stats_data.pages++;
    return DRK_OK;
}

/*nowy wiersz: CR LF, a po ostatnim wierszu strony nowa strona*/

static drk_status_t drk_newline(void)
{
    drk_status_t err = drk_put_byte(0x0DU);
    if (err != DRK_OK) return err;
    err = drk_put_byte(0x0AU);
    if (err != DRK_OK) return err;

    drk_col = 0;
    drk_line++;
    if (drk_line >= DRK_LINES_PER_PAGE) return drk_form_feed();
    return DRK_OK;
}

/*pojedynczy znak z zawijaniem wiersza*/

static drk_status_t drk_emit_char(uint8_t c)
{
    if (drk_col >= DRK_COLUMNS) {
        drk_status_t err = drk_newline();
        if (err != DRK_OK) return err;
    }
    drk_status_t err = drk_put_byte(c);
    if (err != DRK_OK) return err;
    drk_col++;
    return DRK_OK;
}

/*poczatek zadania: reset i ustawienia PCL*/

static drk_status_t drk_job_begin(void)
{
    drk_col = 0;
    drk_line = 0;
    return drk_put_string(drk_pcl_setup);
}

/*koniec zadania: wysuniecie ostatniej strony i reset drukarki*/

static drk_status_t drk_job_end(void)
{
    drk_status_t err = DRK_OK;
    if (drk_line > 0 || drk_col > 0) {
        err = drk_form_feed();
        if (err != DRK_OK) return err;
    }
    return drk_put_string(DRK_PCL_RESET_SEQ);
}

/*publiczne API*/

int drk_init(void)
{
    if (drk_ready) return 1;

    /*wartosc 0xFF oznacza, ze na magistrali nic nie odpowiada (brak portu)*/
    if (drk_read_status() == 0xFFU) return 0;

    drk_outb((uint16_t)(drk_base + DRK_LPT_CTRL), DRK_CTL_IDLE);

    drk_zero_stats();
    drk_col = 0;
    drk_line = 0;
    drk_ready = 1;
    return 1;
}

int drk_is_ready(void)
{
    return drk_ready;
}

drk_status_t drk_status(void)
{
    if (!drk_ready) return DRK_ERR_NOT_READY;
    return drk_decode_status(drk_read_status());
}

drk_status_t drk_print_text(const char *text, uint32_t len)
{
    if (!drk_ready || !text) return DRK_ERR_PARAM;

    drk_status_t err = drk_job_begin();
    if (err != DRK_OK) return err;

    for (uint32_t i = 0; i < len; i++) {
        uint8_t c = (uint8_t)text[i];

        if (c == '\r') {
            continue;
        } else if (c == '\n') {
            err = drk_newline();
        } else if (c == '\f') {
            err = drk_form_feed();
        } else if (c == '\t') {
            uint32_t n = DRK_TAB_WIDTH - (drk_col % DRK_TAB_WIDTH);
            for (uint32_t k = 0; k < n && err == DRK_OK; k++) {
                err = drk_emit_char(' ');
            }
        } else {
            err = drk_emit_char(c);
        }

        if (err != DRK_OK) return err;
    }

    return drk_job_end();
}

drk_status_t drk_print_raw(const uint8_t *data, uint32_t len)
{
    if (!drk_ready || !data) return DRK_ERR_PARAM;
    return drk_put_bytes(data, len);
}

void drk_stats_get(struct drk_stats *out)
{
    if (!out) return;
    *out = drk_stats_data;
}

void drk_stats_reset(void)
{
    drk_zero_stats();
}