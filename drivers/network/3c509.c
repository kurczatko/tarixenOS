/*
 * prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
 * prosze nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 */

#include <drivers/network/3c509.h>

/* ------------------------------------------------------------------ */
/* Rejestry i stale                                                    */
/* ------------------------------------------------------------------ */

#define EL3_DATA      0x00   /* port danych (wszystkie okna) */
#define EL3_CMD       0x0e   /* rejestr polecen (zapis) */
#define EL3_STATUS    0x0e   /* rejestr statusu (odczyt) */

#define EEPROM_READ   0x80   /* bit polecenia odczytu EEPROM */
#define EEPROM_BUSY   0x8000 /* bit zajetosci EEPROM w W0_EEPROM_CMD */

/* Polecenia rejestru EL3_CMD: bity 15-11 kod polecenia, 10-0 argument. */
#define CMD_TOTAL_RESET     ((uint16_t)(0 << 11))
#define CMD_SELECT_WINDOW   ((uint16_t)(1 << 11))
#define CMD_START_COAX      ((uint16_t)(2 << 11))
#define CMD_RX_DISABLE      ((uint16_t)(3 << 11))
#define CMD_RX_ENABLE       ((uint16_t)(4 << 11))
#define CMD_RX_RESET        ((uint16_t)(5 << 11))
#define CMD_RX_DISCARD      ((uint16_t)(8 << 11))
#define CMD_TX_ENABLE       ((uint16_t)(9 << 11))
#define CMD_TX_DISABLE      ((uint16_t)(10 << 11))
#define CMD_TX_RESET        ((uint16_t)(11 << 11))
#define CMD_ACK_INTR        ((uint16_t)(13 << 11))
#define CMD_SET_INTR_ENB    ((uint16_t)(14 << 11))
#define CMD_SET_STATUS_ENB  ((uint16_t)(15 << 11))
#define CMD_SET_RX_FILTER   ((uint16_t)(16 << 11))
#define CMD_STATS_ENABLE    ((uint16_t)(21 << 11))
#define CMD_STATS_DISABLE   ((uint16_t)(22 << 11))

/* Bity rejestru statusu (EL3_STATUS, wszystkie okna). */
#define ST_INT_LATCH    ((uint16_t)0x0001)
#define ST_ADAPTER_FAIL ((uint16_t)0x0002)
#define ST_TX_COMPLETE  ((uint16_t)0x0004)   /* w 3C509: blad nadawania */
#define ST_TX_AVAILABLE ((uint16_t)0x0008)
#define ST_RX_COMPLETE  ((uint16_t)0x0010)
#define ST_RX_EARLY     ((uint16_t)0x0020)
#define ST_INT_REQ      ((uint16_t)0x0040)
#define ST_STATS_FULL   ((uint16_t)0x0080)
#define ST_CMD_BUSY     ((uint16_t)0x1000)

/* Filtr odbioru (argument CMD_SET_RX_FILTER). */
#define RF_STATION   ((uint16_t)0x0001)
#define RF_MULTICAST ((uint16_t)0x0002)
#define RF_BROADCAST ((uint16_t)0x0004)
#define RF_PROM      ((uint16_t)0x0008)

/* Okno 1 - zestaw operacyjny (offsety od bazy I/O). */
#define W1_TX_FIFO       0x00
#define W1_RX_FIFO       0x00
#define W1_RX_STATUS     0x08
#define W1_TX_STATUS     0x0B
#define W1_TX_FREE       0x0C

/* Okno 0 - konfiguracja. */
#define W0_MFG_ID        0x00
#define W0_PRODUCT_ID    0x02
#define W0_CONF_CTRL     0x04   /* zapis 0x0001 = wlacz adapter */
#define W0_ADDR_CONF     0x06
#define W0_IRQ           0x08   /* IRQ w bitach 15-12 */
#define W0_EEPROM_CMD    0x0A
#define W0_EEPROM_DATA   0x0C

/* Okno 2 - adres stacji (MAC). */
#define W2_ADDR_0        0x00

/* Okno 4 - diagnostyka / medium. */
#define W4_MEDIA         0x0A
#define MEDIA_TP         0x00C0   /* link beat + jabber guard dla 10baseT */

/* Okno 6 - statystyki (nieuzywane w trybie pollingu). */
#define W6_TX_COLLISIONS 0x04

/* Indeksy slow EEPROM. */
#define EEP_NODE0        0x00
#define EEP_NODE1        0x01
#define EEP_NODE2        0x02
#define EEP_MFG_ID       0x07
#define EEP_ADDR         0x08
#define EEP_IRQ          0x09

#define MFG_ID_3COM      0x6d50  /* sygnator producenta 3Com w EEPROM i w oknie 0 */

#define ID_PORT_FIRST    0x110
#define ID_PORT_LAST     0x1E0      /* wlacznie */
#define ID_PORT_STEP     0x10

#define PNP_ADDR_PORT    0x279      /* ISA PnP address port */
#define PNP_DATA_PORT    0xA79      /* ISA PnP write data port */
#define PNP_CONFIG_CTRL  0x02       /* rejestr Config Control */
#define PNP_WAIT_FOR_KEY 0x02

#define MAX_FRAME        1518
#define MIN_FRAME        60

/* ------------------------------------------------------------------ */
/* Stan sterownika                                                    */
/* ------------------------------------------------------------------ */

static uint16_t io_addr;
static uint16_t id_port;
static uint8_t device_mac[6];
static uint8_t ready;
static uint8_t irq_line;
static uint8_t if_port;     /* 0 = 10baseT, 1 = AUI, 3 = BNC */

static struct c509_stats {
    uint32_t tx_packets;
    uint32_t rx_packets;
    uint32_t tx_errors;
    uint32_t rx_errors;
    uint32_t tx_collisions;
    uint32_t tx_aborted_errors;
    uint32_t rx_crc_errors;
    uint32_t rx_frame_errors;
    uint32_t rx_over_errors;
    uint32_t rx_length_errors;
} stats;

static uint8_t tx_frame[MAX_FRAME + 8];

/* ------------------------------------------------------------------ */
/* Dostep do portow I/O. Kolejnosc argumentow: (port, wartosc).        */
/* ------------------------------------------------------------------ */

static void c509_outb(uint16_t port, uint8_t value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static uint8_t c509_inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void c509_outw(uint16_t port, uint16_t value)
{
    __asm__ volatile("outw %0, %1" : : "a"(value), "Nd"(port));
}

static uint16_t c509_inw(uint16_t port)
{
    uint16_t value;
    __asm__ volatile("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

/* ------------------------------------------------------------------ */
/* Opoznienia i obsluga okien                                         */
/* ------------------------------------------------------------------ */

static void c509_delay(uint32_t n)
{
    uint32_t t;
    for (t = 0; t < n; t++) {
        c509_inb(0x84);   /* ~1 us na iteracje */
    }
}

static void c509_io_delay(void)
{
    c509_inb(0x84);
    c509_inb(0x84);
}

static void c509_eeprom_delay(void)
{
    c509_delay(2000);   /* karta potrzebuje >= 162 us */
}

static void c509_select_window(uint16_t window)
{
    c509_outw((uint16_t)(io_addr + EL3_CMD),
              (uint16_t)(CMD_SELECT_WINDOW | (window & 0x07U)));
    c509_io_delay();
}

/* Czeka az karta skonczy wykonywac polecenie (bit CMD_BUSY w statusie). */
static void c509_wait_cmd(void)
{
    uint32_t t;
    for (t = 0; t < 100000UL; t++) {
        if (!(c509_inw((uint16_t)(io_addr + EL3_STATUS)) & ST_CMD_BUSY)) {
            return;
        }
        c509_inb(0x84);
    }
}

/* ------------------------------------------------------------------ */
/* Selekcja ISA: sekwencja ID i odczyt EEPROM przez port ID.           */
/* ------------------------------------------------------------------ */

/* Znajduje port ID: zapis 0x00/0xFF i sprawdzenie bitu 0. Zakres
 * ograniczony tak, by nie dotknac portow IDE. */
static int id_port_discover(void)
{
    uint16_t port;
    for (port = ID_PORT_FIRST; port <= ID_PORT_LAST; port += ID_PORT_STEP) {
        c509_outb(port, 0x00);
        c509_outb(port, 0xff);
        c509_io_delay();
        if ((c509_inb(port) & 0x01) != 0) {
            id_port = port;
            return 1;
        }
    }
    return 0;
}

/* Sekwencja LRS 3Com: wprowadza karty w stan selekcji ID. */
static void c509_id_sequence(void)
{
    uint16_t lrs_state = 0xff;
    int i;

    c509_outb(id_port, 0x00);
    c509_outb(id_port, 0x00);
    for (i = 0; i < 255; i++) {
        c509_outb(id_port, (uint8_t)lrs_state);
        lrs_state <<= 1;
        if (lrs_state & 0x100) {
            lrs_state ^= 0xcf;
        }
    }
    c509_outb(id_port, 0xd0);   /* reset ID/tag */
    c509_io_delay();
}

/* Wychodzi ze stanu selekcji ID bez aktywowania karty. */
static void c509_id_reset(void)
{
    c509_outb(id_port, 0xd0);
    c509_io_delay();
}

/* Odczytuje slowo z EEPROM w trybie selekcji ID. */
static uint16_t id_read_eeprom(uint8_t index)
{
    int bit;
    uint16_t word = 0;

    c509_outb(id_port, (uint8_t)(EEPROM_READ + (index & 0x3fU)));
    c509_eeprom_delay();
    for (bit = 15; bit >= 0; bit--) {
        word = (uint16_t)((word << 1) | (c509_inb(id_port) & 0x01));
    }
    return word;
}

/* Odczytuje slowo z EEPROM karty aktywnej pod adresem io_addr (okno 0). */
static uint16_t read_eeprom(uint8_t index)
{
    uint32_t t;

    c509_select_window(0);
    c509_outw((uint16_t)(io_addr + W0_EEPROM_CMD),
              (uint16_t)(EEPROM_READ + (index & 0x3fU)));
    c509_eeprom_delay();
    for (t = 0; t < 100000UL; t++) {
        if (!(c509_inw((uint16_t)(io_addr + W0_EEPROM_CMD)) & EEPROM_BUSY)) {
            break;
        }
        c509_inb(0x84);
    }
    return c509_inw((uint16_t)(io_addr + W0_EEPROM_DATA));
}

/* ------------------------------------------------------------------ */
/* Lokalizacja karty.                                                  */
/* ------------------------------------------------------------------ */

static void store_mac(uint16_t w0, uint16_t w1, uint16_t w2)
{
    device_mac[0] = (uint8_t)(w0 >> 8);
    device_mac[1] = (uint8_t)(w0 & 0xFF);
    device_mac[2] = (uint8_t)(w1 >> 8);
    device_mac[3] = (uint8_t)(w1 & 0xFF);
    device_mac[4] = (uint8_t)(w2 >> 8);
    device_mac[5] = (uint8_t)(w2 & 0xFF);
}

/* Sondowanie standardowych adresow I/O. Dziala tylko gdy karta jest juz
 * aktywna (np. przez BIOS lub program konfiguracyjny). Pod adresem, na
 * ktorym odczyt statusu zwraca 0xFFFF, nic nie ma - wtedy nie piszemy. */
static int probe_standard_addresses(void)
{
    static const uint16_t addrs[] = {
        0x300, 0x320, 0x340, 0x360, 0x280, 0x2e0, 0x380, 0x3c0
    };
    uint32_t i;
    uint16_t saved_io = io_addr;

    for (i = 0; i < sizeof(addrs) / sizeof(addrs[0]); i++) {
        uint16_t a = addrs[i];

        if (c509_inw((uint16_t)(a + EL3_STATUS)) == 0xFFFF) {
            continue;
        }

        io_addr = a;
        c509_select_window(0);

        if (c509_inw((uint16_t)(a + W0_MFG_ID)) != MFG_ID_3COM) {
            continue;
        }

        store_mac(read_eeprom(EEP_NODE0),
                  read_eeprom(EEP_NODE1),
                  read_eeprom(EEP_NODE2));
        if_port = (uint8_t)(read_eeprom(EEP_ADDR) >> 14);
        irq_line = (uint8_t)(read_eeprom(EEP_IRQ) >> 12);
        if (irq_line == 0) {
            irq_line = 3;
        }
        return 1;
    }

    io_addr = saved_io;
    return 0;
}

/* Lokalizuje karte i aktywuje ja pod adresem z EEPROM. */
static int locate_card(void)
{
    uint16_t cfg, w0, w1, w2;
    uint16_t base_io;

    /* 3C509B w trybie PnP: przejscie do WaitForKey, inaczej karta nie
     * reaguje na sekwencje ID. UWAGA: zapis pod 0x279 jest zapisem
     * do ISA PnP; na niektorych plytach port ten wspoldzieli sie z LPT2. */
    c509_outb(PNP_ADDR_PORT, PNP_CONFIG_CTRL);
    c509_outb(PNP_DATA_PORT, PNP_WAIT_FOR_KEY);
    c509_io_delay();

    if (!id_port_discover()) {
        return probe_standard_addresses();
    }

    c509_id_sequence();

    if (id_read_eeprom(EEP_MFG_ID) != MFG_ID_3COM) {
        c509_id_reset();
        return probe_standard_addresses();
    }

    w0 = id_read_eeprom(EEP_NODE0);
    w1 = id_read_eeprom(EEP_NODE1);
    w2 = id_read_eeprom(EEP_NODE2);
    store_mac(w0, w1, w2);

    cfg = id_read_eeprom(EEP_ADDR);
    base_io = (uint16_t)(0x200 + ((cfg & 0x1F) << 4));
    io_addr = base_io;
    if_port = (uint8_t)(cfg >> 14);

    irq_line = (uint8_t)(id_read_eeprom(EEP_IRQ) >> 12);
    if (irq_line == 0) {
        irq_line = 3;
    }

    /* Aktywacja karty pod wybranym adresem bazowym I/O (0xE0 | (base_io >> 4)). */
    c509_outb(id_port, (uint8_t)(0xE0 | (base_io >> 4)));
    c509_io_delay();

    /* Potwierdzenie, ze karta odpowiada pod adresem io_addr. */
    c509_select_window(0);
    if (c509_inw((uint16_t)(io_addr + W0_MFG_ID)) != MFG_ID_3COM) {
        return probe_standard_addresses();
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Konfiguracja sprzetu po aktywacji.                                  */
/* ------------------------------------------------------------------ */

static int hardware_configure(void)
{
    uint16_t irq_reg;
    uint32_t i;

    /* Pelny reset ukladu - czysci stan po BIOS-ie lub poprzednim starcie. */
    c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_TOTAL_RESET);
    c509_delay(1000);
    c509_wait_cmd();

    c509_select_window(0);
    if (c509_inw((uint16_t)(io_addr + W0_MFG_ID)) != MFG_ID_3COM) {
        return 0;
    }

    /* Wlaczenie adaptera (wymagane). */
    c509_outw((uint16_t)(io_addr + W0_CONF_CTRL), 0x0001);

    /* IRQ w bitach 15-12 rejestru W0_IRQ; pozostale bity zachowane. */
    irq_reg = c509_inw((uint16_t)(io_addr + W0_IRQ));
    irq_reg = (uint16_t)((irq_reg & 0x0FFF) | ((uint16_t)(irq_line & 0x0F) << 12));
    c509_outw((uint16_t)(io_addr + W0_IRQ), irq_reg);

    /* Adres MAC w oknie 2 (zapis bajt po bajcie). */
    c509_select_window(2);
    for (i = 0; i < 6; i++) {
        c509_outb((uint16_t)(io_addr + W2_ADDR_0 + i), device_mac[i]);
    }

    /* Medium. BNC (3) wymaga StartCoax; 10baseT (0) wymaga link beat. */
    if ((if_port & 3) == 3) {
        c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_START_COAX);
        c509_delay(800);
    } else if ((if_port & 3) == 0) {
        c509_select_window(4);
        c509_outw((uint16_t)(io_addr + W4_MEDIA),
                  (uint16_t)(c509_inw((uint16_t)(io_addr + W4_MEDIA)) | MEDIA_TP));
    }

    /* Statystyki wylaczone - w pollingu nie czytamy okna 6. */
    c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_STATS_DISABLE);

    /* Okno 1 - zestaw operacyjny. */
    c509_select_window(1);

    c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_TX_RESET);
    c509_wait_cmd();
    c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_RX_RESET);
    c509_wait_cmd();

    /* Filtr: wlasny adres + broadcast. */
    c509_outw((uint16_t)(io_addr + EL3_CMD),
              (uint16_t)(CMD_SET_RX_FILTER | RF_STATION | RF_BROADCAST));

    /* Nadajnik i odbiornik. */
    c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_TX_ENABLE);
    c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_RX_ENABLE);

    /* Widoczne bity statusu. */
    c509_outw((uint16_t)(io_addr + EL3_CMD),
              (uint16_t)(CMD_SET_STATUS_ENB | 0x00FF));

    /* Potwierdzenie oczekujacych zdarzen. */
    c509_outw((uint16_t)(io_addr + EL3_CMD),
              (uint16_t)(CMD_ACK_INTR | ST_INT_LATCH | ST_TX_AVAILABLE | ST_RX_EARLY));

    /* Polling: brak przerwan. Flagi nadal widoczne w statusie. */
    c509_outw((uint16_t)(io_addr + EL3_CMD),
              (uint16_t)(CMD_SET_INTR_ENB | 0x0000));

    c509_wait_cmd();
    return 1;
}

/* ------------------------------------------------------------------ */
/* Interfejs sterownika.                                               */
/* ------------------------------------------------------------------ */

int c509_init(void)
{
    if (ready) {
        return 1;
    }
    if (!locate_card()) {
        return 0;
    }
    if (!hardware_configure()) {
        return 0;
    }
    ready = 1;
    return 1;
}

int c509_is_ready(void)
{
    return ready != 0;
}

int c509_get_mac(uint8_t mac[6])
{
    uint32_t i;
    if (!ready || !mac) {
        return 0;
    }
    for (i = 0; i < 6; i++) {
        mac[i] = device_mac[i];
    }
    return 1;
}

/* Wysyla ramke. Zwraca 1 przy sukcesie, 0 przy bledzie, -1 przy zlych
 * argumentach lub niegotowym sterowniku. */
int c509_send(const void *frame, uint16_t length)
{
    uint32_t t, i;
    uint32_t send_len, padded;
    uint16_t needed;
    const uint8_t *src = (const uint8_t *)frame;

    if (!ready || !frame || length == 0 || length > MAX_FRAME) {
        return -1;
    }

    send_len = length < MIN_FRAME ? MIN_FRAME : length;
    padded = (send_len + 3U) & ~3U;             /* granica 4 bajtow */
    needed = (uint16_t)(4 + padded);            /* naglowek + dane */

    c509_select_window(1);

    /* Czekaj na wolna karte i wolne miejsce w TX FIFO. */
    for (t = 0; t < 3000000UL; t++) {
        if (!(c509_inw((uint16_t)(io_addr + EL3_STATUS)) & ST_CMD_BUSY) &&
            c509_inw((uint16_t)(io_addr + W1_TX_FREE)) >= needed) {
            break;
        }
        __asm__ volatile("pause" ::: "memory");
    }
    if (t == 3000000UL) {
        stats.tx_errors++;
        return 0;
    }

    /* Kopia danych z dopelnieniem zerami do granicy 4 bajtow. */
    for (i = 0; i < length; i++) {
        tx_frame[i] = src[i];
    }
    for (; i < padded; i++) {
        tx_frame[i] = 0;
    }

    /* Naglowek: [dlugosc][0x0000], potem dane jako slowa 16-bit. */
    c509_outw((uint16_t)(io_addr + W1_TX_FIFO), (uint16_t)send_len);
    c509_outw((uint16_t)(io_addr + W1_TX_FIFO), 0x0000);
    for (i = 0; i < padded; i += 2) {
        uint16_t w = (uint16_t)(tx_frame[i] | ((uint16_t)tx_frame[i + 1] << 8));
        c509_outw((uint16_t)(io_addr + W1_TX_FIFO), w);
    }

    /* Bit TX_COMPLETE w 3C509 oznacza blad nadawania. Ustawiany jest
     * tylko gdy cos poszlo nie tak, wiec brak bitu = sukces. Sprawdzamy
     * stos statusow nadawania i czyscimy go. */
    if (c509_inw((uint16_t)(io_addr + EL3_STATUS)) & ST_TX_COMPLETE) {
        int failed = 0;
        uint32_t k;

        for (k = 0; k < 4; k++) {
            uint8_t txs = c509_inb((uint16_t)(io_addr + W1_TX_STATUS));
            if (txs == 0) {
                break;
            }

            if (txs & 0x38U) {          /* jabber / underrun / max kolizji */
                stats.tx_aborted_errors++;
                failed = 1;
            }
            if (txs & 0x30U) {          /* underrun / jabber wymagaja resetu TX */
                c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_TX_RESET);
                c509_wait_cmd();
            }
            if (txs & 0x3CU) {
                c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_TX_ENABLE);
            }
            c509_outb((uint16_t)(io_addr + W1_TX_STATUS), 0x00);   /* zdjecie ze stosu */
        }

        if (failed) {
            stats.tx_errors++;
            return 0;
        }
    }

    stats.tx_packets++;
    return 1;
}

static void rx_discard(void)
{
    c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_RX_DISCARD);
    c509_wait_cmd();
}

/* Odbiera jedna ramke. Zwraca dlugosc (>0), 0 gdy brak ramki / blad,
 * -1 przy zlych argumentach. */
int c509_receive(void *frame, uint16_t capacity)
{
    uint16_t rx_status;
    uint16_t pkt_len;
    uint32_t i;
    uint8_t *dst = (uint8_t *)frame;

    if (!ready || !frame || capacity == 0) {
        return -1;
    }

    c509_select_window(1);

    rx_status = c509_inw((uint16_t)(io_addr + W1_RX_STATUS));

    if (rx_status == 0x0000) {
        return 0;          /* FIFO puste */
    }
    if (rx_status & 0x8000U) {
        return 0;          /* niekompletny pakiet */
    }

    if (rx_status & 0x4000U) {                  /* blad w pakiecie */
        rx_discard();
        stats.rx_errors++;
        switch (rx_status & 0x3800U) {
        case 0x0000: stats.rx_over_errors++;   break;   /* overrun */
        case 0x0800: stats.rx_length_errors++; break;   /* oversize */
        case 0x1000: stats.rx_frame_errors++;  break;   /* dribble */
        case 0x1800: stats.rx_length_errors++; break;   /* runt */
        case 0x2000: stats.rx_frame_errors++;  break;   /* alignment */
        case 0x2800: stats.rx_crc_errors++;    break;   /* CRC */
        default: break;
        }
        return 0;
    }

    pkt_len = (uint16_t)(rx_status & 0x07FFU);
    if (pkt_len == 0 || pkt_len > MAX_FRAME || pkt_len > capacity) {
        rx_discard();
        stats.rx_errors++;
        return 0;
    }

    /* Odczyt danych jako slow. Przy nieparzystej dlugosci ostatni bajt
     * slowa jest odrzucany, ale slowo i tak trzeba wyjac z FIFO. */
    for (i = 0; i < pkt_len; i += 2) {
        uint16_t w = c509_inw((uint16_t)(io_addr + W1_RX_FIFO));
        dst[i] = (uint8_t)(w & 0xFF);
        if (i + 1 < pkt_len) {
            dst[i + 1] = (uint8_t)(w >> 8);
        }
    }

    rx_discard();
    stats.rx_packets++;
    return (int)pkt_len;
}

void c509_shutdown(void)
{
    if (!ready) {
        return;
    }
    c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_STATS_DISABLE);
    c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_RX_DISABLE);
    c509_outw((uint16_t)(io_addr + EL3_CMD), CMD_TX_DISABLE);
    c509_outw((uint16_t)(io_addr + EL3_CMD),
              (uint16_t)(CMD_SET_INTR_ENB | 0x0000));
    c509_wait_cmd();
    ready = 0;
}

/* Test petli zwrotnej. Wysyla ramke i czeka na identyczna ramke w
 * odbiorze. Karta nie odbiera wlasnych ramek, wiec test przejdzie tylko,
 * gdy ktos w sieci odesle identyczna ramke. Do diagnostyki lepiej sprawdzic
 * zwrot c509_send() i licznik rx_packets. Zwraca 1 przy dopasowaniu. */
int c509_loopback_test(void)
{
    uint8_t test_frame[64];
    uint8_t rx_frame[256];
    uint32_t i;

    if (!ready) {
        return 0;
    }
    for (i = 0; i < 64; i++) {
        test_frame[i] = (uint8_t)i;
    }

    if (c509_send(test_frame, 64) <= 0) {
        return 0;
    }

    for (i = 0; i < 2000000UL; i++) {
        int len = c509_receive(rx_frame, sizeof(rx_frame));
        if (len >= 64) {
            uint32_t j;
            int match = 1;
            for (j = 0; j < 64; j++) {
                if (rx_frame[j] != test_frame[j]) {
                    match = 0;
                    break;
                }
            }
            if (match) {
                return 1;
            }
        }
        __asm__ volatile("pause" ::: "memory");
    }
    return 0;
}

void c509_stats_reset(void)
{
    uint8_t *p = (uint8_t *)&stats;
    uint32_t i;
    for (i = 0; i < sizeof(stats); i++) {
        p[i] = 0;
    }
}

int c509_stats_get(uint32_t *tx_packets, uint32_t *rx_packets,
                   uint32_t *tx_errors, uint32_t *rx_errors)
{
    if (!ready || !tx_packets || !rx_packets || !tx_errors || !rx_errors) {
        return 0;
    }
    *tx_packets = stats.tx_packets;
    *rx_packets = stats.rx_packets;
    *tx_errors  = stats.tx_errors;
    *rx_errors  = stats.rx_errors;
    return 1;
}

/* UWAGA: 3C509 nie ma filtra mieszajacego. Ta funkcja tylko wlacza odbior
 * wszystkich ramek multicast. Argument addr jest ignorowany - zachowany
 * dla zgodnosci z naglowkiem. */
int c509_set_multicast(const uint8_t *addr)
{
    (void)addr;
    if (!ready) {
        return 0;
    }
    c509_outw((uint16_t)(io_addr + EL3_CMD),
              (uint16_t)(CMD_SET_RX_FILTER | RF_STATION | RF_MULTICAST | RF_BROADCAST));
    return 1;
}
