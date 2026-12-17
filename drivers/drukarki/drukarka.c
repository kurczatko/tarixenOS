/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <drivers/drukarki/drukarka.h>
#include <stdint.h>


static inline uint8_t drk_inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void drk_outb(uint16_t port, uint8_t value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

/*dziwactwo prawdziwego sprzetu zmusza do czekania*/
static inline void drk_io_wait(void)
{
    __asm__ volatile ("outb %%al, $0x80" : : "a"(0));
}

/* =========================================================================
 * Definicje portu równoległego LPT1 (Centronics / IEEE 1284 tryb zgodności)
 * ========================================================================= */

#define DRK_LPT1_BASE         0x378U
#define DRK_LPT_DATA          0U      /* Rejestr danych (R/W) */
#define DRK_LPT_STATUS        1U      /* Rejestr statusu (R) */
#define DRK_LPT_CTRL          2U      /* Rejestr kontrolny (R/W) */

/* Bity rejestru statusu*/
#define DRK_ST_ERROR          0x08U   /* 0 = błąd drukarki, offline lub brak papieru */
#define DRK_ST_SELECT         0x10U   /* 1 = drukarka online / wybrana */
#define DRK_ST_PAPER_OUT      0x20U   /* 1 = brak papieru */
#define DRK_ST_READY          0x80U   /* 1 = gotowa (zanegowany sygnał BUSY) */

/* Bity rejestru kontrolnego (STROBE oraz SELECT IN są inwertowane sprzętowo) */
#define DRK_CTL_STROBE        0x01U   /* 1 -> niski impuls STROBE na złączu */
#define DRK_CTL_INIT          0x04U   /* 1 -> brak resetu (INIT) */
#define DRK_CTL_SELECT_IN     0x08U   /* 1 -> aktywny SELECT IN na złączu */
#define DRK_CTL_IDLE          (DRK_CTL_INIT | DRK_CTL_SELECT_IN)

/* Parametry formatowania i czasów */
#define DRK_COLUMNS           80U
#define DRK_LINES_PER_PAGE    60U
#define DRK_TAB_WIDTH         8U
#define DRK_READY_SPINS       500000U
#define DRK_STROBE_DELAY_US   2U

#define DRK_ASCII_LF          0x0AU
#define DRK_ASCII_FF          0x0CU
#define DRK_ASCII_CR          0x0DU
#define DRK_PCL_RESET_SEQ     "\033E"

static const char drk_pcl_setup[] =
    "\033E"       /* Reset PCL */
    "\033&l0O"    /* Orientacja pionowa (Portrait) */
    "\033&l6D"    /* 6 linii na cal */
    "\033&l60P"   /* Długość strony: 60 linii */
    "\033(s0P"    /* Stała szerokość znaków (Fixed spacing) */
    "\033(s10H"   /* 10 CPI */
    "\033(s12V"   /* Wysokość czcionki 12 pt */
    "\033(2N";    /* Zestaw znaków */

/* =========================================================================
 * Stan wewnętrzny sterownika
 * ========================================================================= */

typedef struct {
    uint16_t base;
    uint8_t ready;
    uint32_t col;
    uint32_t line;
    struct drk_stats stats;
} drk_state_t;

static drk_state_t drk = {
    .base = DRK_LPT1_BASE,
    .ready = 0,
    .col = 0,
    .line = 0,
    .stats = {0}
};

/* =========================================================================
 * Funkcje pomocnicze
 * ========================================================================= */

static void drk_delay_us(uint32_t us)
{
    while (us-- > 0U) {
        for (uint32_t i = 0U; i < 4U; i++) {
            drk_io_wait();
        }
    }
}

static void drk_zero_stats(void)
{
    uint8_t *p = (uint8_t *)&drk.stats;
    for (uint32_t i = 0U; i < sizeof(drk.stats); i++) {
        p[i] = 0U;
    }
}

static void drk_reset_cursor(void)
{
    drk.col = 0U;
    drk.line = 0U;
}

static inline uint8_t drk_read_status(void)
{
    return drk_inb((uint16_t)(drk.base + DRK_LPT_STATUS));
}

static inline void drk_write_data(uint8_t b)
{
    drk_outb((uint16_t)(drk.base + DRK_LPT_DATA), b);
}

static inline void drk_write_ctrl(uint8_t ctrl)
{
    drk_outb((uint16_t)(drk.base + DRK_LPT_CTRL), ctrl);
}
static drk_status_t drk_decode_status(uint8_t st)
{
    if (st & DRK_ST_PAPER_OUT) {
        return DRK_ERR_PAPER;
    }
    if (!(st & DRK_ST_SELECT)) {
        return DRK_ERR_OFFLINE;
    }
    if (!(st & DRK_ST_ERROR)) {
        return DRK_ERR_FAULT;
    }
    return DRK_OK;
}

static drk_status_t drk_wait_ready(void)
{
    for (uint32_t spins = 0U; spins < DRK_READY_SPINS; spins++) {
        uint8_t st = drk_read_status();

        drk_status_t err = drk_decode_status(st);
        if (err != DRK_OK) {
            drk.stats.errors++;
            return err;
        }

        if (st & DRK_ST_READY) {
            return DRK_OK;
        }
    }

    drk.stats.timeouts++;
    drk.stats.errors++;
    return DRK_ERR_TIMEOUT;
}

static void drk_pulse_strobe(void)
{
    drk_delay_us(DRK_STROBE_DELAY_US);
    drk_write_ctrl((uint8_t)(DRK_CTL_IDLE | DRK_CTL_STROBE));
    drk_delay_us(DRK_STROBE_DELAY_US);
    drk_write_ctrl(DRK_CTL_IDLE);
    drk_delay_us(DRK_STROBE_DELAY_US);
}

static drk_status_t drk_put_byte(uint8_t b)
{
    drk_status_t err = drk_wait_ready();
    if (err != DRK_OK) {
        return err;
    }

    drk_write_data(b);
    drk_pulse_strobe();

    drk.stats.bytes_sent++;
    return DRK_OK;
}

static drk_status_t drk_put_bytes(const uint8_t *data, uint32_t len)
{
    if (!data) {
        return DRK_ERR_PARAM;
    }

    for (uint32_t i = 0U; i < len; i++) {
        drk_status_t err = drk_put_byte(data[i]);
        if (err != DRK_OK) {
            return err;
        }
    }

    return DRK_OK;
}

static drk_status_t drk_put_string(const char *s)
{
    if (!s) {
        return DRK_ERR_PARAM;
    }

    uint32_t len = 0U;
    while (s[len] != '\0') {
        len++;
    }

    return drk_put_bytes((const uint8_t *)s, len);
}

static drk_status_t drk_form_feed(void)
{
    drk_status_t err = drk_put_byte(DRK_ASCII_FF);
    if (err != DRK_OK) {
        return err;
    }

    drk_reset_cursor();
    drk.stats.pages++;
    return DRK_OK;
}

static drk_status_t drk_newline(void)
{
    drk_status_t err = drk_put_byte(DRK_ASCII_CR);
    if (err != DRK_OK) {
        return err;
    }

    err = drk_put_byte(DRK_ASCII_LF);
    if (err != DRK_OK) {
        return err;
    }

    drk.col = 0U;
    drk.line++;

    if (drk.line >= DRK_LINES_PER_PAGE) {
        return drk_form_feed();
    }

    return DRK_OK;
}

static drk_status_t drk_emit_char(uint8_t c)
{
    if (drk.col >= DRK_COLUMNS) {
        drk_status_t err = drk_newline();
        if (err != DRK_OK) {
            return err;
        }
    }

    drk_status_t err = drk_put_byte(c);
    if (err != DRK_OK) {
        return err;
    }

    drk.col++;
    return DRK_OK;
}

static drk_status_t drk_emit_tab(void)
{
    uint32_t spaces = DRK_TAB_WIDTH - (drk.col % DRK_TAB_WIDTH);
    for (uint32_t i = 0U; i < spaces; i++) {
        drk_status_t err = drk_emit_char((uint8_t)' ');
        if (err != DRK_OK) {
            return err;
        }
    }
    return DRK_OK;
}

static drk_status_t drk_job_begin(void)
{
    drk_reset_cursor();
    return drk_put_string(drk_pcl_setup);
}

static drk_status_t drk_job_end(void)
{
    if (drk.line > 0U || drk.col > 0U) {
        drk_status_t err = drk_form_feed();
        if (err != DRK_OK) {
            return err;
        }
    }

    return drk_put_string(DRK_PCL_RESET_SEQ);
}

/* =========================================================================
 * Publiczne API sterownika
 * ========================================================================= */

int drk_init(void)
{
    if (drk.ready) {
        return 1;
    }

    /* Brak portu na magistrali często objawia się odczytem 0xFF ze statusu */
    if (drk_read_status() == 0xFFU) {
        return 0;
    }

    drk_write_ctrl(DRK_CTL_IDLE);
    drk_delay_us(DRK_STROBE_DELAY_US);

    drk_zero_stats();
    drk_reset_cursor();
    drk.ready = 1;

    return 1;
}

int drk_is_ready(void)
{
    return (int)drk.ready;
}

drk_status_t drk_status(void)
{
    if (!drk.ready) {
        return DRK_ERR_NOT_READY;
    }
    return drk_decode_status(drk_read_status());
}

drk_status_t drk_print_text(const char *text, uint32_t len)
{
    if (!drk.ready) {
        return DRK_ERR_NOT_READY;
    }
    if (!text) {
        return DRK_ERR_PARAM;
    }

    drk_status_t err = drk_job_begin();
    if (err != DRK_OK) {
        return err;
    }

    for (uint32_t i = 0U; i < len; i++) {
        uint8_t c = (uint8_t)text[i];

        if (c == (uint8_t)'\r') {
            continue;
        }
        if (c == (uint8_t)'\n') {
            err = drk_newline();
        } else if (c == (uint8_t)'\f') {
            err = drk_form_feed();
        } else if (c == (uint8_t)'\t') {
            err = drk_emit_tab();
        } else {
            err = drk_emit_char(c);
        }

        if (err != DRK_OK) {
            return err;
        }
    }

    return drk_job_end();
}

drk_status_t drk_print_raw(const uint8_t *data, uint32_t len)
{
    if (!drk.ready) {
        return DRK_ERR_NOT_READY;
    }
    if (!data) {
        return DRK_ERR_PARAM;
    }

    return drk_put_bytes(data, len);
}

void drk_stats_get(struct drk_stats *out)
{
    if (!out) {
        return;
    }
    *out = drk.stats;
}

void drk_stats_reset(void)
{
    drk_zero_stats();
}