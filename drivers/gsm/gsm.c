/*
 * prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
 * prosze nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 */

#include <drivers/gsm/gsm.h>
#include <include/printf/kprint.h>
#include <include/printf/types.h>
#include <lib/stddef.h>
#include <kernel/sys/timer.h>

#ifndef NULL
#define NULL ((void *)0)
#endif

/* ------------------------------------------------------------------ */
/* Konfiguracja                                                       */
/* ------------------------------------------------------------------ */

#define GSM_UART_BASE        0x3F8
#define GSM_UART_DIVISOR     12U      /* 12 = 9600 bps. Dla 115200 ustaw 1 */
#define GSM_MS_PER_TICK      1U

#define GSM_LINE_MAX         384      /* PDU SMS moze miec ~330 znakow hex */
#define GSM_DATA_MAX         512
#define GSM_RX_RING          512
#define GSM_QUEUE_LEN       16
#define GSM_PIN_MAX           8

#define GSM_MP_SLOTS          3       /* rownoczesnie skladanych SMS-ow */
#define GSM_MP_MAX_PARTS      6
#define GSM_MP_PART_UNITS   160       /* jednostek UCS2 w jednej czesci odbieranej */
#define GSM_MP_EXPIRE_MS   120000U

#define GSM_SMS_SINGLE_UNITS  70      /* 70 x UCS2 = 140 bajtow UD */
#define GSM_SMS_PART_UNITS    67      /* 67 x UCS2 + UDH 6 bajtow = 140 */
#define GSM_SMS_MAX_PARTS      4
#define GSM_SMS_TEXT_MAX    2048
#define GSM_PDU_MAX          200

#define GSM_TO_DEFAULT_MS   3000U
#define GSM_TO_PROMPT_MS    5000U
#define GSM_TO_NETWORK_MS  30000U

#define GSM_PERIOD_CLCC_MS   1000U
#define GSM_PERIOD_CREG_MS  10000U
#define GSM_PERIOD_CSQ_MS   30000U
#define GSM_PERIOD_CBC_MS   60000U
#define GSM_DIAL_PENDING_MS 60000U

/* Rodzaj komendy */
#define GSM_KIND_AT          0
#define GSM_KIND_SMS         1

/* Znaczniki komend (co zrobic z odpowiedzia danych) */
#define GSM_TAG_NONE         0
#define GSM_TAG_CREG_Q       1

/* Stan karty SIM */
#define SIM_UNKNOWN          0
#define SIM_READY            1
#define SIM_PIN              2
#define SIM_NONE             3

/* ------------------------------------------------------------------ */
/* Typy wewnetrzne                                                    */
/* ------------------------------------------------------------------ */

typedef void (*gsm_done_fn)(int ok, void *ctx);

typedef struct {
    uint8_t  used;
    uint8_t  kind;
    uint8_t  tag;
    uint8_t  retries;
    uint8_t  phase;           /* SMS: 0 = czekam na '>', 1 = PDU wyslane */
    uint8_t  counts_init;     /* komenda z sekwencji inicjalizacji */
    uint8_t  critical;        /* porazka = blad inicjalizacji */
    uint16_t tpdu_len;        /* SMS: dlugosc TPDU bez SCA (do AT+CMGS=) */
    uint32_t timeout_ms;
    uint32_t sent_at;
    gsm_done_fn done;
    void    *ctx;
    char     text[GSM_LINE_MAX];  /* linia AT, albo "00"+PDU dla SMS */
} gsm_cmd_t;

typedef struct {
    uint8_t  used;
    uint8_t  ref;
    uint8_t  total;
    uint8_t  mask;                      /* ktore czesci przyszly */
    uint32_t started;
    char     sender[GSM_NUMBER_LEN];
    uint8_t  nunits[GSM_MP_MAX_PARTS];
    uint16_t units[GSM_MP_MAX_PARTS][GSM_MP_PART_UNITS];
} gsm_mp_t;

typedef struct {
    gsm_state_t state;
    uint8_t     initialized;
    uint8_t     init_done;
    uint8_t     init_failed;
    uint8_t     init_pending;
    uint8_t     sim_status;
    uint8_t     registered;
    uint8_t     roaming;
    uint8_t     signal_percent;
    uint8_t     battery_percent;
    uint8_t     has_pin;
    uint8_t     clcc_queued;
    uint8_t     line_overflow;
    uint8_t     cmt_pending;
    uint8_t     mp_ref_seq;

    char pin[GSM_PIN_MAX + 1];
    char imei[GSM_IMEI_LEN];
    char imsi[GSM_IMEI_LEN];
    char own_number[GSM_NUMBER_LEN];
    char clip_number[GSM_NUMBER_LEN];

    gsm_cmd_t queue[GSM_QUEUE_LEN];
    uint8_t   q_head;
    uint8_t   q_count;
    gsm_cmd_t cur;

    char     line[GSM_LINE_MAX];
    uint16_t line_len;
    char     data[GSM_DATA_MAX];
    uint16_t data_len;

    uint8_t  rx[GSM_RX_RING];
    uint16_t rx_head, rx_tail, rx_count;
    uint32_t uart_errors, rx_drops;

    uint32_t next_clcc, next_creg, next_csq, next_cbc;

    gsm_call_state_cb on_call;
    gsm_sms_cb        on_sms;
    gsm_ussd_cb       on_ussd;
    gsm_net_cb        on_net;
    gsm_signal_cb    on_signal;

    gsm_call_t calls[GSM_MAX_CALLS];
    uint8_t    call_modem_id[GSM_MAX_CALLS];  /* id z +CLCC (0 = jeszcze nieznany) */
    uint8_t    call_dir[GSM_MAX_CALLS];       /* 0 = wychodzace, 1 = przychodzace */
    uint8_t    call_seen[GSM_MAX_CALLS];
    uint32_t   call_t0[GSM_MAX_CALLS];

    gsm_mp_t   mp[GSM_MP_SLOTS];
} gsm_ctx_t;

static gsm_ctx_t g;

/* ------------------------------------------------------------------ */
/* Wejscie/wyjscie portu                                              */
/* ------------------------------------------------------------------ */

static inline void gsm_outb(uint16_t port, uint8_t v)
{
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}

static inline uint8_t gsm_inb(uint16_t port)
{
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static uint32_t gsm_now(void)
{
    return (uint32_t)timer_ticks_get() * GSM_MS_PER_TICK;
}

/* ------------------------------------------------------------------ */
/* Napisy                                                             */
/* ------------------------------------------------------------------ */

static int gsm_strlen(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static int gsm_streq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static int gsm_startswith(const char *s, const char *p)
{
    while (*p) {
        if (*s != *p) return 0;
        s++; p++;
    }
    return 1;
}

static void gsm_copy(char *dst, const char *src, int max)
{
    int i = 0;
    if (max <= 0) return;
    while (src[i] && i < max - 1) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void gsm_append(char *dst, const char *src, int max)
{
    int d = gsm_strlen(dst);
    int i = 0;
    while (src[i] && d + i < max - 1) { dst[d + i] = src[i]; i++; }
    dst[d + i] = '\0';
}

static int gsm_utoa(uint32_t v, char *out)
{
    char t[12];
    int n = 0, i;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    for (i = 0; i < n; i++) out[i] = t[n - 1 - i];
    out[n] = '\0';
    return n;
}

static int gsm_atoi(const char *s)
{
    int v = 0, any = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); any = 1; s++; }
    return any ? v : -1;
}

/*
 * Pole idx (0-based) linii w formacie "+PREFIX: a,"b c",d".
 * Pomija dwukropek, cudzyslowy usuwa, przecinki w cudzyslowie nie dziela.
 * Zwraca dlugosc pola albo -1 gdy pola nie ma.
 */
static int gsm_field(const char *s, int idx, char *out, int max)
{
    const char *p = s;
    const char *c;
    int f = 0, inq = 0, o = 0;

    c = s;
    while (*c && *c != ':') c++;
    if (*c == ':') p = c + 1;
    while (*p == ' ') p++;

    out[0] = '\0';
    for (; *p; p++) {
        if (*p == '"') { inq = !inq; continue; }
        if (!inq && *p == ',') {
            if (f == idx) break;
            f++;
            continue;
        }
        if (f == idx && !(o == 0 && *p == ' ') && o < max - 1)
            out[o++] = *p;
    }
    out[o] = '\0';
    if (f < idx) return -1;
    return o;
}

static int gsm_field_int(const char *s, int idx)
{
    char buf[24];
    if (gsm_field(s, idx, buf, sizeof buf) < 0) return -1;
    return gsm_atoi(buf);
}

static int gsm_valid_number(const char *s, int allow_star)
{
    int i = 0, n = 0;
    if (s[0] == '+') i++;
    for (; s[i]; i++, n++) {
        char c = s[i];
        if (c >= '0' && c <= '9') continue;
        if (allow_star && (c == '*' || c == '#')) continue;
        return 0;
    }
    return n > 0 && n <= GSM_NUMBER_LEN - 2;
}

static int gsm_hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int gsm_hex2bin(const char *h, uint8_t *out, int max)
{
    int n = 0;
    while (h[0] && h[1]) {
        int a = gsm_hexval(h[0]), b = gsm_hexval(h[1]);
        if (a < 0 || b < 0) return -1;
        if (n >= max) return -1;
        out[n++] = (uint8_t)((a << 4) | b);
        h += 2;
    }
    if (h[0]) return -1;
    return n;
}

static void gsm_bin2hex(const uint8_t *b, int n, char *out)
{
    static const char hx[] = "0123456789ABCDEF";
    int i;
    for (i = 0; i < n; i++) {
        out[2 * i]     = hx[b[i] >> 4];
        out[2 * i + 1] = hx[b[i] & 0x0F];
    }
    out[2 * n] = '\0';
}

/* ------------------------------------------------------------------ */
/* UTF-8 <-> UCS2 (jednostki BMP)                                     */
/* ------------------------------------------------------------------ */

/* Zwraca kolejny punkt kodowy UTF-8; 0 = koniec; bledy -> U+FFFD. */
static uint32_t gsm_utf8_next(const char **pp)
{
    const uint8_t *p = (const uint8_t *)*pp;
    uint32_t cp;
    int extra, k;
    uint8_t c = p[0];

    if (c == 0) return 0;
    if (c < 0x80)              { cp = c;        extra = 0; }
    else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
    else { *pp = (const char *)p + 1; return 0xFFFD; }

    for (k = 1; k <= extra; k++) {
        if (p[k] == 0) { *pp = (const char *)p + k; return 0xFFFD; }
        if ((p[k] & 0xC0) != 0x80) { *pp = (const char *)p + k; return 0xFFFD; }
        cp = (cp << 6) | (p[k] & 0x3F);
    }
    *pp = (const char *)p + 1 + extra;
    return cp;
}

static int gsm_put_utf8(uint32_t cp, char *out, int pos, int max)
{
    if (cp < 0x80) {
        if (pos + 1 < max) out[pos++] = (char)cp;
    } else if (cp < 0x800) {
        if (pos + 2 < max) {
            out[pos++] = (char)(0xC0 | (cp >> 6));
            out[pos++] = (char)(0x80 | (cp & 0x3F));
        }
    } else {
        if (pos + 3 < max) {
            out[pos++] = (char)(0xE0 | (cp >> 12));
            out[pos++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[pos++] = (char)(0x80 | (cp & 0x3F));
        }
    }
    return pos;
}

/* Zwraca liczbe jednostek, -1 gdy nie miesci sie w u[max]. */
static int gsm_utf8_to_units(const char *s, uint16_t *u, int max)
{
    const char *p = s;
    int n = 0;
    uint32_t cp;

    while ((cp = gsm_utf8_next(&p)) != 0) {
        if (cp > 0xFFFF) cp = '?';          /* UCS2 nie ma znakow spoza BMP */
        if (n >= max) return -1;
        u[n++] = (uint16_t)cp;
    }
    return n;
}

static int gsm_units_to_utf8(const uint16_t *u, int n, char *out, int max)
{
    int pos = 0, i;
    for (i = 0; i < n; i++) pos = gsm_put_utf8(u[i], out, pos, max);
    if (max > 0) out[pos] = '\0';
    return pos;
}

static uint16_t gsm_ucs2_unit(const uint8_t *p)
{
    uint16_t u = (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
    if (u >= 0xD800 && u <= 0xDFFF) return 0xFFFD;
    return u;
}

/* ------------------------------------------------------------------ */
/* GSM 03.38 - alfabet 7-bitowy (dekodowanie odbieranych SMS)         */
/* ------------------------------------------------------------------ */

static uint16_t gsm7_cp(uint8_t c)
{
    switch (c) {
    case 0x00: return 0x0040; case 0x01: return 0x00A3; case 0x02: return 0x0024; case 0x03: return 0x00A5;
    case 0x04: return 0x00E8; case 0x05: return 0x00E9; case 0x06: return 0x00F9; case 0x07: return 0x00EC;
    case 0x08: return 0x00F2; case 0x09: return 0x00C7; case 0x0A: return 0x000A; case 0x0B: return 0x00D8;
    case 0x0C: return 0x00F8; case 0x0D: return 0x000D; case 0x0E: return 0x00C5; case 0x0F: return 0x00E5;
    case 0x10: return 0x0394; case 0x11: return 0x005F; case 0x12: return 0x03A6; case 0x13: return 0x0393;
    case 0x14: return 0x039B; case 0x15: return 0x03A9; case 0x16: return 0x03A0; case 0x17: return 0x03A8;
    case 0x18: return 0x03A3; case 0x19: return 0x0398; case 0x1A: return 0x039E; case 0x1C: return 0x00C6;
    case 0x1D: return 0x00E6; case 0x1E: return 0x00DF; case 0x1F: return 0x00C9;
    case 0x24: return 0x00A4; case 0x40: return 0x00A1;
    case 0x5B: return 0x00C4; case 0x5C: return 0x00D6; case 0x5D: return 0x00D1;
    case 0x5E: return 0x00DC; case 0x5F: return 0x00A7; case 0x60: return 0x00BF;
    case 0x7B: return 0x00E4; case 0x7C: return 0x00F6; case 0x7D: return 0x00F1;
    case 0x7E: return 0x00FC; case 0x7F: return 0x00E0;
    default:   return c;                     /* ASCII */
    }
}

static uint16_t gsm7_ext_cp(uint8_t c)
{
    switch (c) {
    case 0x0A: return 0x000C;
    case 0x14: return 0x005E;
    case 0x28: return 0x007B;
    case 0x29: return 0x007D;
    case 0x2F: return 0x005C;
    case 0x3C: return 0x005B;
    case 0x3D: return 0x007E;
    case 0x3E: return 0x005D;
    case 0x40: return 0x007C;
    case 0x65: return 0x20AC;
    default:   return '?';
    }
}

static uint8_t gsm7_septet(const uint8_t *src, int avail, int s)
{
    int bi = (s * 7) >> 3, sh = (s * 7) & 7;
    uint16_t v;
    if (bi >= avail) return 0;
    v = (uint16_t)(src[bi] >> sh);
    if (sh > 1 && bi + 1 < avail) v |= (uint16_t)src[bi + 1] << (8 - sh);
    return (uint8_t)(v & 0x7F);
}

/* Rozpakowuje septety; pomija pierwsze 'skip' (naglowek UDH). */
static int gsm7_decode(const uint8_t *src, int avail, int septets, int skip,
                       uint16_t *out, int max)
{
    int s, n = 0;

    for (s = 0; s < septets; s++) {
        uint8_t v = gsm7_septet(src, avail, s);
        if (s < skip) continue;
        if (v == 0x1B) {
            if (s + 1 >= septets || s + 1 >= (avail * 8) / 7) break;
            if (n < max) out[n++] = gsm7_ext_cp(gsm7_septet(src, avail, s + 1));
            s++;
            continue;
        }
        if (n < max) out[n++] = gsm7_cp(v);
    }
    return n;
}

/* ------------------------------------------------------------------ */
/* PDU: adresy, TPDU                                                  */
/* ------------------------------------------------------------------ */

/* Dekoduje adres BCD (cyfry w polbajtach, mlodszy polbajt pierwszy). */
static void gsm_bcd_decode(const uint8_t *b, int digits, int toa, char *out, int max)
{
    int pos = 0, i;

    if (toa == 0x91 && pos < max - 1) out[pos++] = '+';
    for (i = 0; i < digits; i++) {
        uint8_t byte = b[i >> 1];
        uint8_t nib = (i & 1) ? (uint8_t)(byte >> 4) : (uint8_t)(byte & 0x0F);
        char c;
        if (nib <= 9)        c = (char)('0' + nib);
        else if (nib == 0xA) c = '*';
        else if (nib == 0xB) c = '#';
        else break;                           /* 0xF = koniec */
        if (pos < max - 1) out[pos++] = c;
    }
    out[pos] = '\0';
}

/* Koduje cyfry numeru (bez '+') do BCD. Zwraca liczbe cyfr. */
static int gsm_bcd_encode(const char *d, uint8_t *out)
{
    uint8_t digits[24];
    int n = 0, i;

    for (; *d; d++) {
        if (*d >= '0' && *d <= '9' && n < 24) digits[n++] = (uint8_t)(*d - '0');
    }
    for (i = 0; i < n; i += 2) {
        out[i / 2] = (uint8_t)(digits[i] | ((i + 1 < n) ? (digits[i + 1] << 4) : 0xF0));
    }
    return n;
}

/* Buduje TPDU SMS-SUBMIT. Zwraca dlugosc. */
static int gsm_build_tpdu(const char *number, uint8_t first,
                          const uint8_t *ud, int udl, uint8_t *tp)
{
    const char *d = number;
    uint8_t toa = 0x81;
    int i = 0, nd = 0, k;
    const char *q;

    if (*d == '+') { d++; toa = 0x91; }
    for (q = d; *q; q++) if (*q >= '0' && *q <= '9') nd++;

    tp[i++] = first;                    /* SMS-SUBMIT */
    tp[i++] = 0x00;                     /* MR */
    tp[i++] = (uint8_t)nd;              /* DA: liczba cyfr */
    tp[i++] = toa;
    gsm_bcd_encode(d, &tp[i]);
    i += (nd + 1) / 2;
    tp[i++] = 0x00;                     /* PID */
    tp[i++] = 0x08;                     /* DCS: UCS2 */
    tp[i++] = (uint8_t)udl;             /* UDL w oktetach */
    for (k = 0; k < udl; k++) tp[i++] = ud[k];
    return i;
}

/* ------------------------------------------------------------------ */
/* Odbior SMS (PDU) i skladanie wieloczesciowe                        */
/* ------------------------------------------------------------------ */

static void gsm_deliver_units(const char *sender, const uint16_t *units, int n)
{
    static char text[GSM_SMS_TEXT_MAX];

    gsm_units_to_utf8(units, n, text, sizeof text);
    kprint("[GSM] sms odebrany (%d znakow)\n", n);
    if (g.on_sms) g.on_sms(sender, text);
}

static void gsm_mp_store(const char *sender, uint16_t ref, uint8_t total, uint8_t seq,
                         const uint16_t *units, int n)
{
    int i, slot = -1, oldest = 0;
    uint32_t now = gsm_now();
    uint8_t bit;

    if (total == 0 || total > GSM_MP_MAX_PARTS || seq == 0 || seq > total) return;
    if (n > GSM_MP_PART_UNITS) return;

    for (i = 0; i < GSM_MP_SLOTS; i++) {
        if (g.mp[i].used && g.mp[i].ref == (uint8_t)ref && g.mp[i].total == total &&
            gsm_streq(g.mp[i].sender, sender)) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        for (i = 0; i < GSM_MP_SLOTS; i++) {
            if (!g.mp[i].used) { slot = i; break; }
        }
        if (slot < 0) {
            for (i = 1; i < GSM_MP_SLOTS; i++) {
                if (g.mp[i].started < g.mp[oldest].started) oldest = i;
            }
            slot = oldest;
        }
        g.mp[slot].used = 1;
        g.mp[slot].ref = (uint8_t)ref;
        g.mp[slot].total = total;
        g.mp[slot].mask = 0;
        g.mp[slot].started = now;
        gsm_copy(g.mp[slot].sender, sender, GSM_NUMBER_LEN);
    }

    bit = (uint8_t)(1U << (seq - 1));
    if (!(g.mp[slot].mask & bit)) {
        for (i = 0; i < n; i++) g.mp[slot].units[seq - 1][i] = units[i];
        g.mp[slot].nunits[seq - 1] = (uint8_t)n;
        g.mp[slot].mask |= bit;
    }

    if (g.mp[slot].mask == (uint8_t)((1U << total) - 1U)) {
        static uint16_t all[GSM_MP_MAX_PARTS * GSM_MP_PART_UNITS];
        int total_units = 0, p, k;

        for (p = 0; p < total; p++) {
            for (k = 0; k < g.mp[slot].nunits[p]; k++)
                all[total_units++] = g.mp[slot].units[p][k];
        }
        gsm_deliver_units(g.mp[slot].sender, all, total_units);
        g.mp[slot].used = 0;
    }
}

static void gsm_mp_expire(uint32_t now)
{
    int i;
    for (i = 0; i < GSM_MP_SLOTS; i++) {
        if (g.mp[i].used && now - g.mp[i].started > GSM_MP_EXPIRE_MS) {
            kprint("[GSM] niekompletny sms porzucony\n");
            g.mp[i].used = 0;
        }
    }
}

/* Parsuje linie PDU (+CMT w trybie PDU). */
static void gsm_sms_deliver_pdu(const char *hex)
{
    uint8_t b[GSM_PDU_MAX];
    char sender[GSM_NUMBER_LEN];
    uint16_t units[GSM_MP_PART_UNITS];
    int n, i = 0, smsc, first, oa_digits, toa, oa_bytes, pid, dcs, udl;
    int avail, udhi = 0, hdr = 0, alpha, nu = 0, k;
    int ref = -1, total = 1, seq = 1;
    const uint8_t *ud;

    n = gsm_hex2bin(hex, b, sizeof b);
    if (n <= 0) { kprint("[GSM] blad PDU\n"); return; }

    smsc = b[i++];
    i += smsc;
    if (i >= n) return;

    first = b[i++];
    if (first & 0x03) return;                  /* nie SMS-DELIVER */
    if (i >= n) return;

    oa_digits = b[i++];
    if (i >= n) return;
    toa = b[i++];
    oa_bytes = (oa_digits + 1) / 2;
    if (i + oa_bytes > n) return;
    gsm_bcd_decode(&b[i], oa_digits, toa, sender, sizeof sender);
    i += oa_bytes;

    if (i + 10 > n) return;                    /* PID, DCS, SCTS(7), UDL */
    pid = b[i++];
    dcs = b[i++];
    (void)pid;
    i += 7;
    udl = b[i++];
    ud = &b[i];
    avail = n - i;
    alpha = (dcs >> 2) & 0x03;
    udhi = (first & 0x40) != 0;

    if (udhi) {
        if (avail < 1) return;
        hdr = ud[0] + 1;
        if (hdr > avail) return;
        k = 1;
        while (k < hdr) {
            int iei = ud[k];
            int len = ud[k + 1];
            if (k + 2 + len > hdr) break;
            if (iei == 0x00 && len == 3) {
                ref = ud[k + 2];
                total = ud[k + 3];
                seq = ud[k + 4];
            } else if (iei == 0x08 && len == 4) {
                ref = (ud[k + 2] << 8) | ud[k + 3];
                total = ud[k + 4];
                seq = ud[k + 5];
            }
            k += 2 + len;
        }
    }

    if (alpha == 2) {                          /* UCS2 */
        int bytes = udl;
        int skip = udhi ? hdr : 0;
        if (bytes > avail) bytes = avail;
        if (skip > bytes) skip = bytes;
        for (k = skip; k + 1 < bytes && nu < GSM_MP_PART_UNITS; k += 2)
            units[nu++] = gsm_ucs2_unit(&ud[k]);
    } else {                                   /* GSM 7-bit (0) */
        int septets = udl;
        int skip = udhi ? ((hdr * 8 + 6) / 7) : 0;
        nu = gsm7_decode(ud, avail, septets, skip, units, GSM_MP_PART_UNITS);
    }

    if (udhi && ref >= 0 && total > 1 && total <= GSM_MP_MAX_PARTS)
        gsm_mp_store(sender, (uint16_t)ref, (uint8_t)total, (uint8_t)seq, units, nu);
    else
        gsm_deliver_units(sender, units, nu);
}

/* ------------------------------------------------------------------ */
/* UART                                                               */
/* ------------------------------------------------------------------ */

static void gsm_uart_init(void)
{
    gsm_outb(GSM_UART_BASE + 1, 0x00);                      /* bez przerwan */
    gsm_outb(GSM_UART_BASE + 3, 0x80);                      /* DLAB */
    gsm_outb(GSM_UART_BASE + 0, (uint8_t)(GSM_UART_DIVISOR & 0xFF));
    gsm_outb(GSM_UART_BASE + 1, (uint8_t)(GSM_UART_DIVISOR >> 8));
    gsm_outb(GSM_UART_BASE + 3, 0x03);                      /* 8N1 */
    gsm_outb(GSM_UART_BASE + 2, 0xC7);                      /* FIFO on, clear */
    gsm_outb(GSM_UART_BASE + 4, 0x0B);                      /* DTR, RTS, OUT2 */
}

static int gsm_uart_putc(uint8_t c)
{
    uint32_t t;
    for (t = 0; t < 200000U; t++) {
        if (gsm_inb(GSM_UART_BASE + 5) & 0x20) {
            gsm_outb(GSM_UART_BASE, c);
            return 1;
        }
    }
    g.uart_errors++;
    return 0;
}

static void gsm_uart_puts(const char *s)
{
    while (*s) gsm_uart_putc((uint8_t)*s++);
}

/* Przepompowuje bajty z UART do pierscienia RX. */
static void gsm_uart_pump(void)
{
    int k;
    for (k = 0; k < 256; k++) {
        uint8_t lsr = gsm_inb(GSM_UART_BASE + 5);
        if (lsr & 0x1E) g.uart_errors++;       /* OE, PE, FE, BI */
        if (!(lsr & 0x01)) break;
        if (g.rx_count < GSM_RX_RING) {
            g.rx[g.rx_head] = gsm_inb(GSM_UART_BASE);
            g.rx_head = (uint16_t)((g.rx_head + 1) % GSM_RX_RING);
            g.rx_count++;
        } else {
            (void)gsm_inb(GSM_UART_BASE);
            g.rx_drops++;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Kolejka komend                                                     */
/* ------------------------------------------------------------------ */

static gsm_cmd_t gsm_mk_at(const char *text, uint32_t to, uint8_t retries,
                           gsm_done_fn done, void *ctx)
{
    gsm_cmd_t c;
    uint8_t *p = (uint8_t *)&c;
    uint32_t i;

    for (i = 0; i < sizeof c; i++) p[i] = 0;
    gsm_copy(c.text, text, GSM_LINE_MAX);
    c.kind = GSM_KIND_AT;
    c.timeout_ms = to;
    c.retries = retries;
    c.done = done;
    c.ctx = ctx;
    return c;
}

/* front = 1 wstawia na poczatek kolejki (np. PIN przed reszta inicjalizacji). */
static int gsm_enqueue(const gsm_cmd_t *c, int front)
{
    uint8_t slot;

    if (g.q_count >= GSM_QUEUE_LEN) return 0;
    if (front) {
        g.q_head = (uint8_t)((g.q_head + GSM_QUEUE_LEN - 1) % GSM_QUEUE_LEN);
        slot = g.q_head;
    } else {
        slot = (uint8_t)((g.q_head + g.q_count) % GSM_QUEUE_LEN);
    }
    g.queue[slot] = *c;
    g.queue[slot].used = 1;
    g.q_count++;
    return 1;
}

static void gsm_init_finalize(void);

static void gsm_cmd_send_cmgs(void)
{
    char num[12];
    gsm_utoa(g.cur.tpdu_len, num);
    gsm_uart_puts("AT+CMGS=");
    gsm_uart_puts(num);
    gsm_uart_putc('\r');
}

static void gsm_cmd_start_next(uint32_t now)
{
    if (g.cur.used || g.q_count == 0) return;

    g.cur = g.queue[g.q_head];
    g.q_head = (uint8_t)((g.q_head + 1) % GSM_QUEUE_LEN);
    g.q_count--;

    g.cur.used = 1;
    g.cur.sent_at = now;
    g.data_len = 0;
    g.data[0] = '\0';

    if (g.cur.kind == GSM_KIND_SMS) {
        g.cur.phase = 0;
        g.cur.timeout_ms = GSM_TO_PROMPT_MS;
        gsm_cmd_send_cmgs();
    } else {
        gsm_uart_puts(g.cur.text);
        gsm_uart_putc('\r');
    }
}

static void gsm_cmd_finish(int ok)
{
    gsm_cmd_t c = g.cur;

    g.cur.used = 0;
    if (!ok && c.critical) g.init_failed = 1;
    if (c.done) c.done(ok, c.ctx);

    if (c.counts_init && g.init_pending) {
        g.init_pending--;
        if (g.init_pending == 0 && !g.init_done) gsm_init_finalize();
    }
}

static void gsm_sms_send_pdu(void)
{
    gsm_uart_puts(g.cur.text);
    gsm_uart_putc(0x1A);                       /* Ctrl-Z konczy tresc */
    g.cur.phase = 1;
    g.cur.sent_at = gsm_now();
    g.cur.timeout_ms = GSM_TO_NETWORK_MS;
    g.cur.retries = 0;
}

static void gsm_cmd_timeouts(uint32_t now)
{
    if (!g.cur.used) return;
    if (now - g.cur.sent_at < g.cur.timeout_ms) return;

    if (g.cur.kind == GSM_KIND_SMS && g.cur.phase == 1) {
        kprint("[GSM] timeout wysylania sms\n");
        gsm_cmd_finish(0);
        return;
    }
    if (g.cur.retries > 0) {
        g.cur.retries--;
        g.cur.sent_at = now;
        if (g.cur.kind == GSM_KIND_SMS) {
            gsm_cmd_send_cmgs();
        } else {
            gsm_uart_puts(g.cur.text);
            gsm_uart_putc('\r');
        }
    } else {
        kprint("[GSM] timeout komendy\n");
        gsm_cmd_finish(0);
    }
}

/* ------------------------------------------------------------------ */
/* Dane odpowiedzi (linie posrednie)                                  */
/* ------------------------------------------------------------------ */

static void gsm_data_append(const char *line)
{
    int n = gsm_strlen(line);
    if (g.data_len + n + 1 >= GSM_DATA_MAX) return;
    gsm_copy(&g.data[g.data_len], line, n + 1);
    g.data_len += (uint16_t)n;
    g.data[g.data_len++] = '\n';
    g.data[g.data_len] = '\0';
}

/* Szuka pierwszej linii z danym prefiksem. */
static int gsm_data_find(const char *prefix, char *out, int max)
{
    const char *s = g.data;

    while (*s) {
        int n = 0;
        while (*s && *s != '\n') {
            if (n < max - 1) out[n++] = *s;
            s++;
        }
        out[n] = '\0';
        if (*s == '\n') s++;
        if (gsm_startswith(out, prefix)) return 1;
    }
    out[0] = '\0';
    return 0;
}

/* Zwraca idx-ta linie danych. */
static int gsm_data_line(int idx, char *out, int max)
{
    const char *s = g.data;
    int i = 0;

    out[0] = '\0';
    while (*s) {
        int n = 0;
        while (*s && *s != '\n') {
            if (n < max - 1) out[n++] = *s;
            s++;
        }
        out[n] = '\0';
        if (*s == '\n') s++;
        if (i == idx) return 1;
        i++;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Stan sieci, sygnal, bateria                                        */
/* ------------------------------------------------------------------ */

static void gsm_net_set_stat(int stat)
{
    int reg = (stat == 1 || stat == 5);
    g.roaming = (stat == 5);
    if (reg != (int)g.registered) {
        g.registered = (uint8_t)reg;
        kprint("[GSM] rejestracja w sieci: %d\n", reg);
        if (g.on_net) g.on_net(reg);
    }
}

static void gsm_sig_set(int rssi)
{
    uint8_t pct;
    if (rssi < 0 || rssi == 99) pct = 0;
    else {
        if (rssi > 31) rssi = 31;
        pct = (uint8_t)((rssi * 100) / 31);
    }
    if (pct != g.signal_percent) {
        g.signal_percent = pct;
        if (g.on_signal) g.on_signal(pct);
    }
}

/* ------------------------------------------------------------------ */
/* Polaczenia                                                         */
/* ------------------------------------------------------------------ */

static void gsm_call_notify(int i)
{
    if (g.on_call) g.on_call(g.calls[i].call_id, g.calls[i].state, g.calls[i].number);
}

static void gsm_call_set_state(int i, gsm_call_state_t st)
{
    if (!g.calls[i].used) return;
    if (g.calls[i].state != st) {
        g.calls[i].state = st;
        gsm_call_notify(i);
    }
}

static void gsm_call_release(int i)
{
    if (!g.calls[i].used) return;
    g.calls[i].state = GSM_CALL_STATE_IDLE;
    gsm_call_notify(i);
    g.calls[i].used = 0;
    g.calls[i].call_id = 0;
    g.calls[i].number[0] = '\0';
    g.calls[i].duration_sec = 0;
    g.call_modem_id[i] = 0;
    g.call_seen[i] = 0;
}

static int gsm_call_any_active(void)
{
    int i;
    for (i = 0; i < GSM_MAX_CALLS; i++) if (g.calls[i].used) return 1;
    return 0;
}

static void gsm_request_clcc(void)
{
    gsm_cmd_t c;
    if (g.clcc_queued) return;
    c = gsm_mk_at("AT+CLCC", GSM_TO_DEFAULT_MS, 1, NULL, NULL);
    c.kind = GSM_KIND_AT;
    if (gsm_enqueue(&c, 0)) g.clcc_queued = 1;
}

static void gsm_clcc_apply(const char *line, uint32_t now)
{
    int id = gsm_field_int(line, 0);
    int dir = gsm_field_int(line, 1);
    int stat = gsm_field_int(line, 2);
    char num[GSM_NUMBER_LEN];
    gsm_call_state_t st;
    int i, slot = -1;

    if (id <= 0 || stat == 6) return;           /* 6 = zakonczone */
    gsm_field(line, 5, num, sizeof num);

    for (i = 0; i < GSM_MAX_CALLS; i++) {
        if (g.calls[i].used && g.call_modem_id[i] == id) { slot = i; break; }
    }
    if (slot < 0 && dir == 0) {
        /* ATD wyslane, modem dopiero teraz podaje id */
        for (i = 0; i < GSM_MAX_CALLS; i++) {
            if (g.calls[i].used && g.call_modem_id[i] == 0 &&
                g.calls[i].state == GSM_CALL_STATE_DIALING) {
                slot = i;
                g.call_modem_id[i] = (uint8_t)id;
                break;
            }
        }
    }
    if (slot < 0) {
        for (i = 0; i < GSM_MAX_CALLS; i++) {
            if (!g.calls[i].used) { slot = i; break; }
        }
        if (slot < 0) return;
        g.calls[slot].used = 1;
        g.calls[slot].call_id = (uint8_t)(slot + 1);
        g.calls[slot].state = GSM_CALL_STATE_IDLE;
        g.calls[slot].type = GSM_CALL_TYPE_VOICE;
        g.calls[slot].number[0] = '\0';
        g.calls[slot].duration_sec = 0;
        g.call_modem_id[slot] = (uint8_t)id;
        g.call_t0[slot] = now;
    }

    g.call_seen[slot] = 1;
    g.call_dir[slot] = (uint8_t)dir;
    if (num[0] && !g.calls[slot].number[0]) gsm_copy(g.calls[slot].number, num, GSM_NUMBER_LEN);

    switch (stat) {
    case 0: case 1: st = GSM_CALL_STATE_ACTIVE;   break;
    case 2: case 3: st = GSM_CALL_STATE_DIALING;  break;
    case 4: case 5: st = GSM_CALL_STATE_RINGING;  break;
    default:        st = GSM_CALL_STATE_ACTIVE;   break;
    }
    gsm_call_set_state(slot, st);
}

static void gsm_clcc_done(int ok, void *ctx)
{
    const char *s = g.data;
    char line[GSM_LINE_MAX];
    int i;
    uint32_t now = gsm_now();

    (void)ctx;
    g.clcc_queued = 0;
    if (!ok) return;

    for (i = 0; i < GSM_MAX_CALLS; i++) g.call_seen[i] = 0;

    while (*s) {
        int n = 0;
        while (*s && *s != '\n') {
            if (n < GSM_LINE_MAX - 1) line[n++] = *s;
            s++;
        }
        line[n] = '\0';
        if (*s == '\n') s++;
        if (gsm_startswith(line, "+CLCC:")) gsm_clcc_apply(line, now);
    }

    for (i = 0; i < GSM_MAX_CALLS; i++) {
        if (!g.calls[i].used || g.call_seen[i]) continue;
        if (g.call_modem_id[i] == 0 && g.calls[i].state == GSM_CALL_STATE_DIALING &&
            now - g.call_t0[i] < GSM_DIAL_PENDING_MS) continue;
        gsm_call_release(i);
    }
}

static void gsm_dial_done(int ok, void *ctx)
{
    int i = (int)(unsigned long)ctx;
    if (!ok) {
        kprint("[GSM] wybieranie nie powiodlo sie\n");
        gsm_call_release(i);
    }
    gsm_request_clcc();
}

static void gsm_answer_done(int ok, void *ctx)
{
    (void)ctx;
    if (!ok) kprint("[GSM] odebranie nie powiodlo sie\n");
    gsm_request_clcc();
}

static void gsm_hangup_done(int ok, void *ctx)
{
    (void)ctx;
    if (!ok) kprint("[GSM] rozlaczanie nie powiodlo sie\n");
    gsm_request_clcc();
}

/* ------------------------------------------------------------------ */
/* USSD                                                               */
/* ------------------------------------------------------------------ */

static void gsm_ussd_result(const char *line)
{
    char text[GSM_LINE_MAX];
    char dcs_buf[8];
    int dcs;

    gsm_field(line, 1, text, sizeof text);
    gsm_field(line, 2, dcs_buf, sizeof dcs_buf);
    dcs = gsm_atoi(dcs_buf);

    if (dcs == 72) {                           /* UCS2 zapisane hex */
        static uint8_t bin[GSM_LINE_MAX / 2];
        static uint16_t units[GSM_LINE_MAX / 4];
        static char out[GSM_SMS_TEXT_MAX];
        int nb = gsm_hex2bin(text, bin, sizeof bin);
        int nu = 0, k;
        if (nb < 0) nb = 0;
        for (k = 0; k + 1 < nb && nu < (int)(sizeof units / sizeof units[0]); k += 2)
            units[nu++] = gsm_ucs2_unit(&bin[k]);
        gsm_units_to_utf8(units, nu, out, sizeof out);
        if (g.on_ussd) g.on_ussd(out);
    } else {
        if (g.on_ussd) g.on_ussd(text);
    }
}

/* ------------------------------------------------------------------ */
/* Linie odpowiedzi                                                   */
/* ------------------------------------------------------------------ */

static int gsm_is_final_err(const char *l)
{
    return gsm_streq(l, "ERROR") ||
           gsm_startswith(l, "+CME ERROR") ||
           gsm_startswith(l, "+CMS ERROR") ||
           gsm_streq(l, "NO CARRIER") ||
           gsm_streq(l, "BUSY") ||
           gsm_streq(l, "NO ANSWER") ||
           gsm_streq(l, "NO DIALTONE");
}

static int gsm_is_unsolicited(const char *l, uint8_t tag)
{
    if (gsm_streq(l, "RING")) return 1;
    if (gsm_startswith(l, "+CLIP:")) return 1;
    if (gsm_startswith(l, "+CMT:")) return 1;
    if (gsm_startswith(l, "+CMTI:")) return 1;
    if (gsm_startswith(l, "+CUSD:")) return 1;
    if (gsm_startswith(l, "+CREG:") && tag != GSM_TAG_CREG_Q) return 1;
    return 0;
}

static void gsm_unsolicited(const char *l)
{
    if (gsm_streq(l, "RING")) {
        gsm_request_clcc();
    } else if (gsm_startswith(l, "+CLIP:")) {
        gsm_field(l, 0, g.clip_number, sizeof g.clip_number);
        gsm_request_clcc();
    } else if (gsm_startswith(l, "+CMT:")) {
        g.cmt_pending = 1;                     /* nastepna linia to PDU */
    } else if (gsm_startswith(l, "+CREG:")) {
        gsm_net_set_stat(gsm_field_int(l, 0));
    } else if (gsm_startswith(l, "+CUSD:")) {
        gsm_ussd_result(l);
    } else if (gsm_streq(l, "NO CARRIER") || gsm_streq(l, "BUSY") ||
               gsm_streq(l, "NO ANSWER")) {
        gsm_request_clcc();
    }
}

static void gsm_handle_line(void)
{
    char *l = g.line;

    if (g.cmt_pending) {
        g.cmt_pending = 0;
        gsm_sms_deliver_pdu(l);
        return;
    }

    if (g.cur.used) {
        if (gsm_streq(l, "OK")) { gsm_cmd_finish(1); return; }
        if (gsm_is_final_err(l)) {
            kprint("[GSM] blad: %s\n", l);
            gsm_cmd_finish(0);
            return;
        }
        if (!gsm_is_unsolicited(l, g.cur.tag)) {
            gsm_data_append(l);
            return;
        }
    }
    gsm_unsolicited(l);
}

/* Podaje jeden bajt z UART do parsera. */
static void gsm_feed(uint8_t b)
{
    if (g.cur.used && g.cur.kind == GSM_KIND_SMS && g.cur.phase == 0 &&
        g.line_len == 0 && b == '>') {
        gsm_sms_send_pdu();
        return;
    }
    if (b == '\r') return;
    if (b == '\n') {
        if (g.line_overflow) {
            g.line_overflow = 0;
            g.line_len = 0;
            return;
        }
        if (g.line_len > 0) {
            g.line[g.line_len] = '\0';
            gsm_handle_line();
        }
        g.line_len = 0;
        return;
    }
    if (g.line_len < GSM_LINE_MAX - 1) g.line[g.line_len++] = (char)b;
    else g.line_overflow = 1;
}

/* ------------------------------------------------------------------ */
/* Obsluga odpowiedzi na komendy inicjalizacji                        */
/* ------------------------------------------------------------------ */

static void gsm_cpin_done(int ok, void *ctx)
{
    char buf[48];
    (void)ctx;

    if (!ok || !gsm_data_find("+CPIN:", buf, sizeof buf)) {
        g.sim_status = SIM_NONE;
        return;
    }
    if (gsm_startswith(buf, "+CPIN: READY")) {
        g.sim_status = SIM_READY;
    } else if (gsm_startswith(buf, "+CPIN: SIM PIN") ||
               gsm_startswith(buf, "+CPIN: PIN")) {
        if (g.has_pin) {
            char cmd[32];
            gsm_copy(cmd, "AT+CPIN=\"", sizeof cmd);
            gsm_append(cmd, g.pin, sizeof cmd);
            gsm_append(cmd, "\"", sizeof cmd);
            gsm_cmd_t c = gsm_mk_at(cmd, GSM_TO_DEFAULT_MS, 0, NULL, NULL);
            c.counts_init = 1;
            c.critical = 1;
            g.init_pending++;
            if (!gsm_enqueue(&c, 1)) {
                g.init_pending--;
                g.init_failed = 1;
            }
            g.sim_status = SIM_PIN;
        } else {
            g.sim_status = SIM_PIN;
        }
    } else {
        g.sim_status = SIM_PIN;                /* PUK, PIN2 itp. - bez obslugi */
    }
}

static void gsm_pin_done(int ok, void *ctx)
{
    (void)ctx;
    if (ok) {
        g.sim_status = SIM_READY;
        if (g.init_done) g.state = GSM_STATE_READY;
        kprint("[GSM] PIN przyjety\n");
    } else {
        kprint("[GSM] PIN odrzucony\n");
    }
}

static void gsm_creg_done(int ok, void *ctx)
{
    char buf[32];
    (void)ctx;
    if (ok && gsm_data_find("+CREG:", buf, sizeof buf))
        gsm_net_set_stat(gsm_field_int(buf, 1));
}

static void gsm_csq_done(int ok, void *ctx)
{
    char buf[32];
    (void)ctx;
    if (ok && gsm_data_find("+CSQ:", buf, sizeof buf))
        gsm_sig_set(gsm_field_int(buf, 0));
}

static void gsm_cbc_done(int ok, void *ctx)
{
    char buf[32];
    int pct;
    (void)ctx;
    if (ok && gsm_data_find("+CBC:", buf, sizeof buf)) {
        pct = gsm_field_int(buf, 1);
        if (pct >= 0 && pct <= 100) g.battery_percent = (uint8_t)pct;
    }
}

static void gsm_gsn_done(int ok, void *ctx)
{
    char buf[GSM_IMEI_LEN];
    int i;
    (void)ctx;
    if (!ok || !gsm_data_line(0, buf, sizeof buf)) return;
    for (i = 0; buf[i]; i++) if (buf[i] < '0' || buf[i] > '9') return;
    gsm_copy(g.imei, buf, GSM_IMEI_LEN);
    kprint("[GSM] IMEI odczytany\n");
}

static void gsm_cimi_done(int ok, void *ctx)
{
    char buf[GSM_IMEI_LEN];
    int i;
    (void)ctx;
    if (!ok || !gsm_data_line(0, buf, sizeof buf)) return;
    for (i = 0; buf[i]; i++) if (buf[i] < '0' || buf[i] > '9') return;
    gsm_copy(g.imsi, buf, GSM_IMEI_LEN);
}

static void gsm_cnum_done(int ok, void *ctx)
{
    char buf[64];
    (void)ctx;
    if (ok && gsm_data_find("+CNUM:", buf, sizeof buf))
        gsm_field(buf, 1, g.own_number, sizeof g.own_number);
}

static void gsm_init_step_done(int ok, void *ctx)
{
    (void)ok;
    (void)ctx;
}

static void gsm_sms_done(int ok, void *ctx)
{
    kprint("[GSM] sms: czesc %d %s\n", (int)(unsigned long)ctx, ok ? "wyslana" : "BLAD");
}

static void gsm_queue_init(const char *text, uint32_t to, uint8_t retries,
                           uint8_t critical, uint8_t tag, gsm_done_fn done)
{
    gsm_cmd_t c = gsm_mk_at(text, to, retries, done, NULL);
    c.counts_init = 1;
    c.critical = critical;
    c.tag = tag;
    if (gsm_enqueue(&c, 0)) g.init_pending++;
    else g.init_failed = 1;
}

static void gsm_init_finalize(void)
{
    g.init_done = 1;
    if (g.sim_status == SIM_PIN)       g.state = GSM_STATE_NEED_PIN;
    else if (g.sim_status == SIM_NONE) g.state = GSM_STATE_NO_SIM;
    else if (g.init_failed)            g.state = GSM_STATE_ERROR;
    else                               g.state = GSM_STATE_READY;
    kprint("[GSM] inicjalizacja zakonczona\n");
}

/* ------------------------------------------------------------------ */
/* Cykliczne zadania i timeouty                                       */
/* ------------------------------------------------------------------ */

static void gsm_periodic(uint32_t now)
{
    int i, any = 0;

    if (g.state != GSM_STATE_READY || g.cur.used || g.q_count != 0) return;

    for (i = 0; i < GSM_MAX_CALLS; i++) if (g.calls[i].used) any = 1;

    if (any && now >= g.next_clcc) {
        g.next_clcc = now + GSM_PERIOD_CLCC_MS;
        gsm_request_clcc();
        return;
    }
    if (now >= g.next_creg) {
        gsm_cmd_t c = gsm_mk_at("AT+CREG?", GSM_TO_DEFAULT_MS, 1, gsm_creg_done, NULL);
        c.tag = GSM_TAG_CREG_Q;
        g.next_creg = now + GSM_PERIOD_CREG_MS;
        gsm_enqueue(&c, 0);
        return;
    }
    if (now >= g.next_csq) {
        g.next_csq = now + GSM_PERIOD_CSQ_MS;
        gsm_enqueue(&(gsm_cmd_t){0}, 0); /* placeholder usuniety nizej */
        g.q_count--;                     /* cofnij - zastapione ponizej */
        {
            gsm_cmd_t c = gsm_mk_at("AT+CSQ", GSM_TO_DEFAULT_MS, 1, gsm_csq_done, NULL);
            gsm_enqueue(&c, 0);
        }
        return;
    }
    if (now >= g.next_cbc) {
        gsm_cmd_t c;
        g.next_cbc = now + GSM_PERIOD_CBC_MS;
        c = gsm_mk_at("AT+CBC", GSM_TO_DEFAULT_MS, 1, gsm_cbc_done, NULL);
        gsm_enqueue(&c, 0);
    }
}

static void gsm_clcc_timer(uint32_t now)
{
    (void)now;
}

/* ------------------------------------------------------------------ */
/* API publiczne                                                      */
/* ------------------------------------------------------------------ */

void gsm_init(void)
{
    uint8_t *p = (uint8_t *)&g;
    uint32_t i;
    uint32_t now;

    for (i = 0; i < sizeof g; i++) p[i] = 0;

    g.state = GSM_STATE_INIT;
    gsm_uart_init();

    now = gsm_now();
    g.next_clcc = now;
    g.next_creg = now + GSM_PERIOD_CREG_MS;
    g.next_csq = now + GSM_PERIOD_CSQ_MS;
    g.next_cbc = now + GSM_PERIOD_CBC_MS;

    g.initialized = 1;

    gsm_queue_init("AT",          1000, 5, 1, GSM_TAG_NONE, gsm_init_step_done);
    gsm_queue_init("ATE0",        GSM_TO_DEFAULT_MS, 2, 1, GSM_TAG_NONE, gsm_init_step_done);
    gsm_queue_init("AT+CMEE=1",   GSM_TO_DEFAULT_MS, 2, 0, GSM_TAG_NONE, gsm_init_step_done);
    gsm_queue_init("AT+CSCS=\"GSM\"", GSM_TO_DEFAULT_MS, 2, 0, GSM_TAG_NONE, gsm_init_step_done);
    gsm_queue_init("AT+CMGF=0",   GSM_TO_DEFAULT_MS, 2, 1, GSM_TAG_NONE, gsm_init_step_done);
    gsm_queue_init("AT+CNMI=2,2,0,0,0", GSM_TO_DEFAULT_MS, 2, 1, GSM_TAG_NONE, gsm_init_step_done);
    gsm_queue_init("AT+CLIP=1",   GSM_TO_DEFAULT_MS, 2, 0, GSM_TAG_NONE, gsm_init_step_done);
    gsm_queue_init("AT+CREG=1",   GSM_TO_DEFAULT_MS, 2, 1, GSM_TAG_NONE, gsm_init_step_done);
    gsm_queue_init("AT+CPIN?",    GSM_TO_DEFAULT_MS, 2, 0, GSM_TAG_NONE, gsm_cpin_done);
    gsm_queue_init("AT+CREG?",    GSM_TO_DEFAULT_MS, 2, 0, GSM_TAG_CREG_Q, gsm_creg_done);
    gsm_queue_init("AT+CSQ",      GSM_TO_DEFAULT_MS, 2, 0, GSM_TAG_NONE, gsm_csq_done);
    gsm_queue_init("AT+CBC",      GSM_TO_DEFAULT_MS, 2, 0, GSM_TAG_NONE, gsm_cbc_done);
    gsm_queue_init("AT+GSN",      GSM_TO_DEFAULT_MS, 2, 0, GSM_TAG_NONE, gsm_gsn_done);
    gsm_queue_init("AT+CIMI",     GSM_TO_DEFAULT_MS, 2, 0, GSM_TAG_NONE, gsm_cimi_done);
    gsm_queue_init("AT+CNUM",     GSM_TO_DEFAULT_MS, 1, 0, GSM_TAG_NONE, gsm_cnum_done);

    kprint("[GSM] start inicjalizacji modemu\n");
}

void gsm_poll(void)
{
    uint32_t now;

    if (!g.initialized) return;

    gsm_uart_pump();
    while (g.rx_count > 0) {
        uint8_t b = g.rx[g.rx_tail];
        g.rx_tail = (uint16_t)((g.rx_tail + 1) % GSM_RX_RING);
        g.rx_count--;
        gsm_feed(b);
    }

    now = gsm_now();
    gsm_cmd_timeouts(now);
    gsm_cmd_start_next(now);
    gsm_periodic(now);
    gsm_mp_expire(now);
}

gsm_state_t gsm_get_state(void)
{
    return g.state;
}

void gsm_set_callbacks(gsm_call_state_cb on_call, gsm_sms_cb on_sms,
                       gsm_ussd_cb on_ussd, gsm_net_cb on_net,
                       gsm_signal_cb on_signal)
{
    g.on_call = on_call;
    g.on_sms = on_sms;
    g.on_ussd = on_ussd;
    g.on_net = on_net;
    g.on_signal = on_signal;
}

/* Podanie PIN-u. Jesli karta czeka na PIN, wysylany jest od razu. */
int gsm_set_pin(const char *pin)
{
    int i, n = gsm_strlen(pin);
    char cmd[32];

    if (n < 4 || n > GSM_PIN_MAX) return -1;
    for (i = 0; i < n; i++) if (pin[i] < '0' || pin[i] > '9') return -1;

    gsm_copy(g.pin, pin, sizeof g.pin);
    g.has_pin = 1;

    if (g.state == GSM_STATE_NEED_PIN) {
        gsm_copy(cmd, "AT+CPIN=\"", sizeof cmd);
        gsm_append(cmd, g.pin, sizeof cmd);
        gsm_append(cmd, "\"", sizeof cmd);
        {
            gsm_cmd_t c = gsm_mk_at(cmd, GSM_TO_DEFAULT_MS, 0, gsm_pin_done, NULL);
            if (!gsm_enqueue(&c, 1)) return -2;
        }
    }
    return 0;
}

int gsm_dial(const char *number)
{
    gsm_cmd_t c;
    char cmd[64];
    int i, slot = -1;

    if (!g.initialized || g.state != GSM_STATE_READY || !g.registered) {
        kprint("[GSM] modem niegotowy do dzwonienia\n");
        return -1;
    }
    if (!gsm_valid_number(number, 1)) {
        kprint("[GSM] niepoprawny numer\n");
        return -1;
    }
    for (i = 0; i < GSM_MAX_CALLS; i++) {
        if (!g.calls[i].used) { slot = i; break; }
    }
    if (slot < 0) return -1;
    if (g.q_count >= GSM_QUEUE_LEN) return -1;

    g.calls[slot].used = 1;
    g.calls[slot].call_id = (uint8_t)(slot + 1);
    g.calls[slot].type = GSM_CALL_TYPE_VOICE;
    g.calls[slot].duration_sec = 0;
    g.calls[slot].state = GSM_CALL_STATE_IDLE;
    gsm_copy(g.calls[slot].number, number, GSM_NUMBER_LEN);
    g.call_modem_id[slot] = 0;
    g.call_dir[slot] = 0;
    g.call_seen[slot] = 0;
    g.call_t0[slot] = gsm_now();
    gsm_call_set_state(slot, GSM_CALL_STATE_DIALING);

    /* ';' = polaczenie glosowe, modem odpowiada OK od razu */
    gsm_copy(cmd, "ATD", sizeof cmd);
    gsm_append(cmd, number, sizeof cmd);
    gsm_append(cmd, ";", sizeof cmd);
    c = gsm_mk_at(cmd, GSM_TO_DEFAULT_MS, 0, gsm_dial_done, (void *)(unsigned long)slot);
    if (!gsm_enqueue(&c, 0)) {
        gsm_call_release(slot);
        return -1;
    }
    return slot + 1;
}

int gsm_answer(uint8_t call_id)
{
    gsm_cmd_t c;
    int slot = (int)call_id - 1;

    if (!g.initialized || slot < 0 || slot >= GSM_MAX_CALLS) return -1;
    if (!g.calls[slot].used || g.calls[slot].state != GSM_CALL_STATE_RINGING) return -1;

    c = gsm_mk_at("ATA", GSM_TO_DEFAULT_MS, 0, gsm_answer_done, NULL);
    return gsm_enqueue(&c, 0) ? 0 : -1;
}

int gsm_hangup(uint8_t call_id)
{
    gsm_cmd_t c;
    int slot = (int)call_id - 1;

    if (!g.initialized || slot < 0 || slot >= GSM_MAX_CALLS) return -1;
    if (!g.calls[slot].used) return -1;

    gsm_call_set_state(slot, GSM_CALL_STATE_DISCONNECTING);
    c = gsm_mk_at("AT+CHUP", GSM_TO_DEFAULT_MS, 0, gsm_hangup_done, NULL);
    return gsm_enqueue(&c, 0) ? 0 : -1;
}

/*
 * Wysyla SMS (UTF-8). Dluzsze teksty dzielone sa na czesci z UDH.
 * Zwraca 0 gdy zakolejkowano, ujemne = blad (-1 stan, -2 numer, -3 za dlugi,
 * -4 pusty, -5 kolejka pelna).
 */
int gsm_send_sms(const char *number, const char *message)
{
    static uint16_t units[GSM_SMS_MAX_PARTS * GSM_SMS_PART_UNITS];
    uint8_t ud[6 + 2 * GSM_SMS_PART_UNITS];
    uint8_t tp[200];
    int n, parts, p, i;
    uint8_t ref;

    if (!g.initialized || g.state != GSM_STATE_READY || !g.registered) return -1;
    if (!gsm_valid_number(number, 0)) return -2;

    n = gsm_utf8_to_units(message, units, GSM_SMS_MAX_PARTS * GSM_SMS_PART_UNITS);
    if (n < 0) return -3;
    if (n == 0) return -4;

    if (n <= GSM_SMS_SINGLE_UNITS)
        parts = 1;
    else
        parts = (n + GSM_SMS_PART_UNITS - 1) / GSM_SMS_PART_UNITS;
    if (parts > GSM_SMS_MAX_PARTS) return -3;
    if (g.q_count + parts > GSM_QUEUE_LEN) return -5;

    ref = g.mp_ref_seq++;

    for (p = 0; p < parts; p++) {
        int start, cnt, k, udl, tplen;
        uint8_t first;
        gsm_cmd_t c;

        if (parts == 1) {
            start = 0;
            cnt = n;
            first = 0x01;                      /* SMS-SUBMIT, bez UDHI */
        } else {
            start = p * GSM_SMS_PART_UNITS;
            cnt = n - start;
            if (cnt > GSM_SMS_PART_UNITS) cnt = GSM_SMS_PART_UNITS;
            first = 0x41;                      /* SMS-SUBMIT + UDHI */
        }

        k = 0;
        if (parts > 1) {
            ud[k++] = 5;                       /* dlugosc UDH */
            ud[k++] = 0x00;                    /* IEI: concatenated, 8-bit ref */
            ud[k++] = 3;
            ud[k++] = ref;
            ud[k++] = (uint8_t)parts;
            ud[k++] = (uint8_t)(p + 1);
        }
        for (i = 0; i < cnt; i++) {
            ud[k++] = (uint8_t)(units[start + i] >> 8);
            ud[k++] = (uint8_t)(units[start + i] & 0xFF);
        }
        udl = k;

        tplen = gsm_build_tpdu(number, first, ud, udl, tp);

        c = gsm_mk_at("", GSM_TO_NETWORK_MS, 0, gsm_sms_done, (void *)(unsigned long)(p + 1));
        c.kind = GSM_KIND_SMS;
        c.tpdu_len = (uint16_t)tplen;
        c.text[0] = '0';                       /* SCA: domyslny z karty */
        c.text[1] = '0';
        gsm_bin2hex(tp, tplen, &c.text[2]);
        if (!gsm_enqueue(&c, 0)) return -5;
    }
    kprint("[GSM] sms zakolejkowany, czesci: %d\n", parts);
    return 0;
}

/* Wysyla kod USSD, np. "*100#". Wynik przychodzi przez callback on_ussd. */
int gsm_send_ussd(const char *code)
{
    gsm_cmd_t c;
    char cmd[64];

    if (!g.initialized || g.state != GSM_STATE_READY) return -1;
    if (!gsm_valid_number(code, 1)) return -2;

    gsm_copy(cmd, "AT+CUSD=1,\"", sizeof cmd);
    gsm_append(cmd, code, sizeof cmd);
    gsm_append(cmd, "\",15", sizeof cmd);
    c = gsm_mk_at(cmd, GSM_TO_NETWORK_MS, 0, NULL, NULL);
    return gsm_enqueue(&c, 0) ? 0 : -5;
}

int gsm_get_signal_strength(void)
{
    if (!g.initialized) return -1;
    return g.signal_percent;
}

int gsm_get_battery_percent(void)
{
    if (!g.initialized) return -1;
    return g.battery_percent;
}

int gsm_is_network_registered(void)
{
    return g.initialized ? g.registered : 0;
}

int gsm_is_sim_ready(void)
{
    return (g.initialized && g.sim_status == SIM_READY) ? 1 : 0;
}

const char *gsm_get_imei(void)
{
    return g.imei;
}

const char *gsm_get_imsi(void)
{
    return g.imsi;
}

const char *gsm_get_own_number(void)
{
    return g.own_number;
}

gsm_call_t *gsm_get_calls(void)
{
    return g.calls;
}

uint8_t gsm_get_active_call_count(void)
{
    uint8_t n = 0;
    int i;
    for (i = 0; i < GSM_MAX_CALLS; i++) if (g.calls[i].used) n++;
    return n;
}