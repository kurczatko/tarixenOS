/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <drivers/acpi/acpi.h>
#include <kernel/memory/paging.h>
#include <stdint.h>

/* Przyblizony zegar magistrali do przeliczenia ilorazu CPU na MHz (Intel Sandy Bridge+) */
#ifndef ACPI_BUS_MHZ
#define ACPI_BUS_MHZ 100U
#endif

/* ------------------------------------------------------------------ */
/* Instrukcje procesora i porty                                        */
/* ------------------------------------------------------------------ */

static inline uint8_t inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outb(uint16_t port, uint8_t value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint16_t inw(uint16_t port)
{
    uint16_t value;
    __asm__ volatile("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outw(uint16_t port, uint16_t value)
{
    __asm__ volatile("outw %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint32_t inl(uint16_t port)
{
    uint32_t value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outl(uint16_t port, uint32_t value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

static inline void hlt(void)
{
    __asm__ volatile("hlt" ::: "memory");
}

static inline void cli(void)
{
    __asm__ volatile("cli" ::: "memory");
}

static inline void sti(void)
{
    __asm__ volatile("sti" ::: "memory");
}


static inline void sti_hlt(void)
{
    __asm__ volatile("sti\n\thlt" ::: "memory");
}

static inline void wbinvd(void)
{
    __asm__ volatile("wbinvd" ::: "memory");
}

static inline void cpuid(uint32_t leaf, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0));
}

static inline uint64_t rdmsr(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static inline void wrmsr(uint32_t msr, uint64_t v)
{
    __asm__ volatile("wrmsr" : : "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32)));
}

static void io_opoznienie(void)
{
    outb(0x80, 0);
}

/* ------------------------------------------------------------------ */
/* Odczyt little-endian z surowych tabel                               */
/* ------------------------------------------------------------------ */

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const uint8_t *p)
{
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

/* ------------------------------------------------------------------ */
/* Stan sterownika                                                     */
/* ------------------------------------------------------------------ */

#define MSR_PLATFORM_INFO   0x0CE
#define MSR_PERF_STATUS     0x198
#define MSR_PERF_CTL        0x199
#define MSR_CLOCK_MOD       0x19A
#define MSR_THERM_STATUS    0x19C
#define MSR_MISC_ENABLE     0x1A0
#define MSR_TEMP_TARGET     0x1A2

#define FADT_FLAG_RESET_REG_SUP   (1U << 10)
#define FADT_FLAG_HW_REDUCED      (1U << 20)

static Acpi acpi_g;

static const uint8_t *g_root = 0;        /* RSDT lub XSDT */
static uint8_t  g_root_xsdt = 0;
static const uint8_t *g_dsdt = 0;

static uint32_t g_smi_cmd = 0;
static uint8_t  g_acpi_enable = 0;
static uint8_t  g_acpi_disable = 0;
static uint8_t  g_pm1_evt_len = 0;

static uint8_t  g_reset_ok = 0;
static uint8_t  g_reset_space = 0;
static uint64_t g_reset_addr = 0;
static uint8_t  g_reset_val = 0;

static uint8_t  g_cpu_intel = 0;
static uint8_t  g_cpu_dts = 0;
static uint8_t  g_cpu_clockmod = 0;
static uint8_t  g_clockmod_aktywny = 0;
static uint32_t g_tjmax = 100;
static uint32_t g_ratio_max = 0;
static uint32_t g_ratio_min = 0;

Acpi *acpi_pobierz(void)
{
    return &acpi_g;
}

static void acpi_zeruj_dane(struct acpi_platform_info *d)
{
    d->available = 0;
    d->pm1_available = 0;
    d->pm1a_cnt = 0;
    d->pm1b_cnt = 0;
    d->pm1a_evt = 0;
    d->pm1b_evt = 0;
    d->c1_available = 0;
    d->c2_available = 0;
    d->c3_available = 0;
    d->c2_latency = 0;
    d->c3_latency = 0;
    d->pstate_available = 0;
    d->cpu_current_freq_mhz = 0;
    d->cpu_max_freq_mhz = 0;
    d->cpu_min_freq_mhz = 0;
    d->thermal_available = 0;
    d->cpu_temperature_c = 0;
    d->fan_available = 0;
    d->fan_running = 0;
    d->fan_rpm = 0;
    d->throttling_available = 0;
    d->throttling_active = 0;
}

/* ------------------------------------------------------------------ */
/* Dostep do tabel ACPI                                                */
/* ------------------------------------------------------------------ */

/* Mapowanie 1:1. RSDP20/XSDT/FADT maja adresy 64-bitowe - na 32-bitowym
   kernelu adres > 4 GB nie jest osiagalny, wiec zwracamy 0 zamiast
   cichego obcinania. */
static const uint8_t *acpi_map_fizyczny(uint64_t addr, uint32_t rozmiar)
{
    if (addr == 0) return 0;
    if (addr > (uint64_t)(uintptr_t)~(uintptr_t)0) return 0;
    if (paging_map_identity_range((uint32_t)addr, rozmiar) != 0) return 0;
    return (const uint8_t *)(uintptr_t)addr;
}

static uint8_t acpi_sprawdz_sume_kontrolna(const uint8_t *dane, uint32_t dlugosc)
{
    uint32_t i;
    uint8_t suma = 0;
    for (i = 0; i < dlugosc; i++) {
        suma += dane[i];
    }
    return suma;
}

/* Naglowek SDT: sygnatura[4] @0, dlugosc @4, rewizja @8, suma @9 */
static int acpi_waliduj_sdt(const uint8_t *t, const char *sygnatura)
{
    uint32_t len;
    if (!t) return 0;
    if (sygnatura) {
        for (int i = 0; i < 4; i++) {
            if (t[i] != (uint8_t)sygnatura[i]) return 0;
        }
    }
    len = rd32(t + 4);
    if (len < 36 || len > 0x1000000U) return 0;
    if (paging_map_identity_range((uint32_t)(uintptr_t)t, len) != 0) return 0;
    return acpi_sprawdz_sume_kontrolna(t, len) == 0;
}

/* Przeszukuje wpisy RSDT (32-bit) lub XSDT (64-bit). */
static const uint8_t *acpi_znajdz_tabele(const char *sygnatura)
{
    uint32_t len, esz, n, i;

    if (!g_root) return 0;
    len = rd32(g_root + 4);
    esz = g_root_xsdt ? 8U : 4U;
    n = (len - 36U) / esz;

    for (i = 0; i < n; i++) {
        const uint8_t *wpis = g_root + 36 + i * esz;
        uint64_t addr = g_root_xsdt ? rd64(wpis) : (uint64_t)rd32(wpis);
        const uint8_t *t = acpi_map_fizyczny(addr, 36);
        if (t && acpi_waliduj_sdt(t, sygnatura)) {
            return t;
        }
    }
    return 0;
}

/* Szukanie RSDP na granicach 16 bajtow */
static const uint8_t *acpi_rsdp_szukaj(uint32_t start, uint32_t dlugosc)
{
    static const char sig[8] = { 'R','S','D',' ','P','T','R',' ' };
    uint32_t off;

    for (off = 0; off + 20 <= dlugosc; off += 16) {
        const uint8_t *p = (const uint8_t *)(uintptr_t)(start + off);
        int ok = 1;
        for (int j = 0; j < 8; j++) {
            if (p[j] != (uint8_t)sig[j]) { ok = 0; break; }
        }
        if (ok && acpi_sprawdz_sume_kontrolna(p, 20) == 0) {
            return p;
        }
    }
    return 0;
}

/* GAS (Generic Address Structure) -> port I/O 16-bit albo 0 */
static uint32_t acpi_gas_io(const uint8_t *gas)
{
    uint64_t a;
    if (gas[0] != 1) return 0;          /* 1 = System I/O */
    a = rd64(gas + 4);
    return (a != 0 && a < 0x10000ULL) ? (uint32_t)a : 0;
}

/*
 * Wartosci SLP_TYPa/SLP_TYPb dla stanu Sx pochodza z obiektu \_Sx w DSDT (AML).
 * Bez interpretera AML czytamy je heurystycznie: NameOp(0x08) "_Sx_" PackageOp(0x12)
 * pkglen numelem [0x0A] typa [0x0A] typb.
 */
static int acpi_znajdz_sx(uint8_t stan, uint8_t *typa, uint8_t *typb)
{
    uint32_t len, i;
    const uint8_t *end;
    uint8_t nazwa[4];

    if (!g_dsdt || stan > 5) return 0;
    len = rd32(g_dsdt + 4);
    end = g_dsdt + len;

    nazwa[0] = '_';
    nazwa[1] = 'S';
    nazwa[2] = (uint8_t)('0' + stan);
    nazwa[3] = '_';

    for (i = 36; i + 4 < len; i++) {
        const uint8_t *p = g_dsdt + i;
        const uint8_t *q;

        if (p[0] != nazwa[0] || p[1] != nazwa[1] || p[2] != nazwa[2] || p[3] != nazwa[3]) continue;
        if (!((i >= 1 && p[-1] == 0x08) || (i >= 2 && p[-1] == '\\' && p[-2] == 0x08))) continue;

        q = p + 4;
        if (q + 8 >= end) continue;
        if (*q != 0x12) continue;             /* PackageOp */
        q++;
        q += (*q >> 6) + 1;                   /* PkgLength */
        q++;                                  /* NumElements */
        if (q + 4 >= end) continue;

        if (*q == 0x0A) q++;                  /* BytePrefix (0x00/0x01 = Zero/One Op bez prefiksu) */
        *typa = (uint8_t)(*q & 7);
        q++;
        if (*q == 0x0A) q++;
        *typb = (uint8_t)(*q & 7);
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Wykrywanie mozliwosci CPU (tylko Intel, z bramkami CPUID)           */
/* ------------------------------------------------------------------ */

static void acpi_cpu_wykryj(struct acpi_platform_info *d)
{
    uint32_t maxleaf, a, b, c, dd;
    uint32_t fam, model;

    g_cpu_intel = g_cpu_dts = g_cpu_clockmod = 0;
    g_ratio_max = g_ratio_min = 0;

    cpuid(0, &maxleaf, &b, &c, &dd);
    if (!(b == 0x756E6547U && dd == 0x49656E69U && c == 0x6C65746EU)) {
        return;                              /* nie Intel - nie dotykamy MSR */
    }
    g_cpu_intel = 1;

    cpuid(1, &a, &b, &c, &dd);
    if (!(dd & (1U << 5))) return;           /* brak MSR */

    fam = (a >> 8) & 0xF;
    model = (a >> 4) & 0xF;
    if (fam == 6 || fam == 0xF) model |= ((a >> 16) & 0xF) << 4;

    /* termometr cyfrowy */
    if (maxleaf >= 6) {
        uint32_t a6, b6, c6, d6;
        cpuid(6, &a6, &b6, &c6, &d6);
        g_cpu_dts = (a6 & 1) ? 1 : 0;
    }
    if (g_cpu_dts) {
        g_tjmax = 100;
        if (fam == 6 && (model == 0x1A || model == 0x1E || model == 0x1F ||
                         model == 0x25 || model == 0x2C || model >= 0x2A)) {
            uint32_t tj = (uint32_t)((rdmsr(MSR_TEMP_TARGET) >> 16) & 0xFF);
            if (tj >= 70 && tj <= 125) g_tjmax = tj;
        }
        d->thermal_available = 1;
    }

    /* modulacja zegara (throttling) */
    if (dd & (1U << 22)) {
        g_cpu_clockmod = 1;
        d->throttling_available = 1;
    }

    /* EIST: P-stany przez IA32_PERF_CTL - tylko Sandy Bridge+ (rejestr 0xCE) */
    if ((c & (1U << 7)) && fam == 6 && model >= 0x2A) {
        if (rdmsr(MSR_MISC_ENABLE) & (1ULL << 16)) {
            uint64_t pi = rdmsr(MSR_PLATFORM_INFO);
            uint32_t rmax = (uint32_t)((pi >> 8) & 0xFF);
            uint32_t rmin = (uint32_t)((pi >> 40) & 0xFF);
            if (rmax && rmin && rmin <= rmax) {
                g_ratio_max = rmax;
                g_ratio_min = rmin;
                d->pstate_available = 1;
                d->cpu_max_freq_mhz = rmax * ACPI_BUS_MHZ;
                d->cpu_min_freq_mhz = rmin * ACPI_BUS_MHZ;
                d->cpu_current_freq_mhz = (uint32_t)(((rdmsr(MSR_PERF_STATUS) >> 8) & 0xFF) * ACPI_BUS_MHZ);
            }
        }
    }
}

static void acpi_ustaw_iloraz(uint32_t ratio)
{
    uint64_t v;
    if (ratio < g_ratio_min) ratio = g_ratio_min;
    if (ratio > g_ratio_max) ratio = g_ratio_max;
    v = rdmsr(MSR_PERF_CTL);
    v = (v & ~0xFFFFULL) | ((uint64_t)ratio << 8);
    wrmsr(MSR_PERF_CTL, v);
}

/* ------------------------------------------------------------------ */
/* Klasa Acpi                                                          */
/* ------------------------------------------------------------------ */

Acpi::Acpi(void)
{
    inicjalizowane = 0;
    sci_wlaczony = 0;
    acpi_zeruj_dane(&dane);
}

int Acpi::inicjalizuj(void)
{
    const uint8_t *rsdp = 0;
    const uint8_t *fadt = 0;
    uint64_t xsdt = 0;
    uint32_t rsdt = 0;
    uint32_t flen, flags;
    uint32_t pm1a_evt, pm1b_evt, pm1a_cnt, pm1b_cnt;
    uint16_t lat2, lat3;
    uint64_t dsdt_addr;

    /* Nie polegamy na tym, ze konstruktory globalne sie wykonaly */
    inicjalizowane = 0;
    sci_wlaczony = 0;
    acpi_zeruj_dane(&dane);
    g_root = 0;
    g_root_xsdt = 0;
    g_dsdt = 0;
    g_reset_ok = 0;

    /* 1. RSDP: najpierw EBDA (1 KB), potem 0xE0000-0xFFFFF */
    {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
        uint32_t ebda = (uint32_t)rd16((const uint8_t *)(uintptr_t)0x40E) << 4;
#pragma GCC diagnostic pop
        if (ebda >= 0x80000U && ebda < 0xA0000U) {
            rsdp = acpi_rsdp_szukaj(ebda, 1024);
        }
    }
    if (!rsdp) {
        rsdp = acpi_rsdp_szukaj(0x000E0000U, 0x20000U);
    }
    if (!rsdp) {
        return -1;
    }

    rsdt = rd32(rsdp + 16);
    if (rsdp[15] >= 2) {
        uint32_t rlen = rd32(rsdp + 20);
        if (rlen >= 36 && rlen <= 64 && acpi_sprawdz_sume_kontrolna(rsdp, rlen) == 0) {
            xsdt = rd64(rsdp + 24);
        }
    }

    /* 2. XSDT (preferowany), w razie czego RSDT - z walidacja sygnatury i sumy */
    if (xsdt) {
        const uint8_t *t = acpi_map_fizyczny(xsdt, 36);
        if (t && acpi_waliduj_sdt(t, "XSDT")) {
            g_root = t;
            g_root_xsdt = 1;
        }
    }
    if (!g_root && rsdt) {
        const uint8_t *t = acpi_map_fizyczny(rsdt, 36);
        if (t && acpi_waliduj_sdt(t, "RSDT")) {
            g_root = t;
            g_root_xsdt = 0;
        }
    }
    if (!g_root) {
        return -1;
    }

    /* 3. FADT ("FACP") */
    fadt = acpi_znajdz_tabele("FACP");
    if (!fadt) {
        return -1;
    }
    flen = rd32(fadt + 4);
    if (flen < 116) {
        return -1;
    }
    flags = rd32(fadt + 112);

    dane.available = 1;
    dane.pm1_available = 0;

    g_smi_cmd = rd32(fadt + 48);
    g_acpi_enable = fadt[52];
    g_acpi_disable = fadt[53];
    g_pm1_evt_len = fadt[88];

    pm1a_evt = rd32(fadt + 56);
    pm1b_evt = rd32(fadt + 60);
    pm1a_cnt = rd32(fadt + 64);
    pm1b_cnt = rd32(fadt + 68);

    /* ACPI 2.0+: gdy bloki 32-bitowe sa puste, uzyj GAS (X_PM1x_*) */
    if (flen >= 196) {
        if (!pm1a_evt) pm1a_evt = acpi_gas_io(fadt + 148);
        if (!pm1b_evt) pm1b_evt = acpi_gas_io(fadt + 160);
        if (!pm1a_cnt) pm1a_cnt = acpi_gas_io(fadt + 172);
        if (!pm1b_cnt) pm1b_cnt = acpi_gas_io(fadt + 184);
    }

    if (!(flags & FADT_FLAG_HW_REDUCED) && pm1a_cnt != 0) {
        dane.pm1a_cnt = pm1a_cnt;
        dane.pm1a_evt = pm1a_evt;
        dane.pm1b_cnt = pm1b_cnt;
        dane.pm1b_evt = pm1b_evt;
        dane.pm1_available = 1;
    }

    /* C-stany: P_LVL2_LAT/P_LVL3_LAT; wartosc > 100 us (C2) / > 1000 us (C3) = brak wsparcia */
    lat2 = rd16(fadt + 96);
    lat3 = rd16(fadt + 98);
    dane.c1_available = 1;                         /* hlt jest zawsze dostepny na x86 */
    dane.c2_available = (lat2 > 0 && lat2 <= 100) ? 1 : 0;
    dane.c3_available = (lat3 > 0 && lat3 <= 1000) ? 1 : 0;
    dane.c2_latency = lat2;
    dane.c3_latency = lat3;

    /* RESET_REG */
    if (flen >= 129 && (flags & FADT_FLAG_RESET_REG_SUP)) {
        g_reset_space = fadt[116];
        g_reset_addr = rd64(fadt + 120);
        g_reset_val = fadt[128];
        g_reset_ok = 1;
    }

    /* DSDT (potrzebny do \_S5 itd.) */
    dsdt_addr = rd32(fadt + 40);
    if (flen >= 148) {
        uint64_t x = rd64(fadt + 140);
        if (x) dsdt_addr = x;
    }
    {
        const uint8_t *t = acpi_map_fizyczny(dsdt_addr, 36);
        if (t && acpi_waliduj_sdt(t, "DSDT")) g_dsdt = t;
    }

    acpi_cpu_wykryj(&dane);

    wlacz_sci();
    inicjalizowane = 1;
    odswiez();
    return 0;
}

void Acpi::odswiez(void)
{
    if (!inicjalizowane) {
        return;
    }

    if (g_cpu_dts) {
        uint64_t ts = rdmsr(MSR_THERM_STATUS);
        int active = (int)(ts & 1);
        if (ts & (1ULL << 31)) {                   /* odczyt wazny */
            int t = (int)g_tjmax - (int)((ts >> 16) & 0x7F);
            if (t < 0) t = 0;
            dane.cpu_temperature_c = t;
        }
        dane.throttling_active = (active || g_clockmod_aktywny) ? 1 : 0;
    } else {
        dane.throttling_active = g_clockmod_aktywny ? 1 : 0;
    }

    if (dane.pstate_available) {
        uint32_t r = (uint32_t)((rdmsr(MSR_PERF_STATUS) >> 8) & 0xFF);
        if (r) dane.cpu_current_freq_mhz = r * ACPI_BUS_MHZ;
    }
}

uint8_t Acpi::czy_dostepny(void)
{
    return dane.available;
}

struct acpi_platform_info *Acpi::pobierz_info(void)
{
    return &dane;
}

void Acpi::wlacz_sci(void)
{
    uint16_t cnt;
    uint32_t i;

    if (!dane.available || !dane.pm1_available) {
        return;
    }
    cnt = (uint16_t)dane.pm1a_cnt;

    if (!(inw(cnt) & 0x0001U)) {
        if (g_smi_cmd != 0 && g_acpi_enable != 0) {
            outb((uint16_t)g_smi_cmd, g_acpi_enable);
            for (i = 0; i < 3000000U; i++) {            /* do ~3 s */
                if (inw(cnt) & 0x0001U) break;
                io_opoznienie();
            }
        }
    }
    if (!(inw(cnt) & 0x0001U)) {
        sci_wlaczony = 0;
        return;
    }

    if (g_pm1_evt_len >= 4) {
        uint16_t half = (uint16_t)(g_pm1_evt_len / 2);
        if (dane.pm1a_evt) {
            outw((uint16_t)(dane.pm1a_evt + half), 0x0000);
            outw((uint16_t)dane.pm1a_evt, 0xFFFF);
        }
        if (dane.pm1b_evt) {
            outw((uint16_t)(dane.pm1b_evt + half), 0x0000);
            outw((uint16_t)dane.pm1b_evt, 0xFFFF);
        }
    }
    sci_wlaczony = 1;
}

void Acpi::wylacz_sci(void)
{
    uint16_t cnt;
    uint32_t i;

    if (!dane.available || !dane.pm1_available) {
        return;
    }
    cnt = (uint16_t)dane.pm1a_cnt;

    if (g_smi_cmd != 0 && g_acpi_disable != 0) {
        outb((uint16_t)g_smi_cmd, g_acpi_disable);
        for (i = 0; i < 3000000U; i++) {
            if (!(inw(cnt) & 0x0001U)) break;
            io_opoznienie();
        }
    }
    sci_wlaczony = (inw(cnt) & 0x0001U) ? 1 : 0;
}

uint16_t Acpi::czytaj_pm1a_cnt(void)
{
    if (!dane.available || !dane.pm1_available) {
        return 0;
    }
    return inw((uint16_t)dane.pm1a_cnt);
}

void Acpi::zapisz_pm1a_cnt(uint16_t wartosc)
{
    if (!dane.available || !dane.pm1_available) {
        return;
    }
    outw((uint16_t)dane.pm1a_cnt, wartosc);
}
void Acpi::wejdz_w_sleep(uint8_t stan)
{
    uint8_t typa = 0, typb = 0;
    uint16_t cnta, cntb, va, vb, ta, tb;
    uint32_t i;

    if (!dane.available || !dane.pm1_available) {
        return;
    }
    if (stan < 1 || stan > 5) {
        return;
    }
    if (!acpi_znajdz_sx(stan, &typa, &typb)) {
        return;                                  /* brak \_Sx w DSDT */
    }

    cnta = (uint16_t)dane.pm1a_cnt;
    cntb = (uint16_t)dane.pm1b_cnt;

    cli();
    if (stan >= 2 && stan <= 4) {
        wbinvd();
    }

    va = (uint16_t)(inw(cnta) & (uint16_t)~((7U << 10) | (1U << 13)));
    ta = (uint16_t)(va | ((uint16_t)typa << 10));
    outw(cnta, ta);
    if (cntb) {
        vb = (uint16_t)(inw(cntb) & (uint16_t)~((7U << 10) | (1U << 13)));
        tb = (uint16_t)(vb | ((uint16_t)typb << 10));
        outw(cntb, tb);
    } else {
        tb = 0;
    }

    outw(cnta, (uint16_t)(ta | (1U << 13)));     /* SLP_EN */
    if (cntb) outw(cntb, (uint16_t)(tb | (1U << 13)));

    if (stan == 1 && dane.pm1a_evt) {
        /* S1: czekaj na WAK_STS (bit 15 PM1_STS) */
        for (i = 0; i < 3000000U; i++) {
            if (inw((uint16_t)dane.pm1a_evt) & 0x8000U) break;
            io_opoznienie();
        }
        outw((uint16_t)dane.pm1a_evt, 0x8000U);
    } else {
        for (i = 0; i < 2000000U; i++) {         /* ~2 s na reakcje sprzetu */
            io_opoznienie();
        }
    }

    if (stan != 5) {
        sti();
    }
}

void Acpi::zamknij(void)
{
    wejdz_w_sleep(5U);

    /* 2. porty wylaczania popularnych emulatorow (QEMU, Bochs, VirtualBox) -
          tylko gdy sprzet nie zareagowal na S5 */
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);
    outw(0x4004, 0x3400);

    cli();
    for (;;) {
        hlt();
    }
}

void Acpi::zrestartuj(void)
{
    uint32_t i;

    cli();

    /* 1. RESET_REG z FADT (prawidlowa metoda ACPI) */
    if (g_reset_ok) {
        if (g_reset_space == 1) {                       /* port I/O */
            outb((uint16_t)g_reset_addr, g_reset_val);
        } else if (g_reset_space == 0) {                /* pamiec */
            volatile uint8_t *m = (volatile uint8_t *)(uintptr_t)g_reset_addr;
            *m = g_reset_val;
        } else if (g_reset_space == 2) {                /* PCI config: bus 0 */
            uint32_t dev = (uint32_t)((g_reset_addr >> 32) & 0xFFFF);
            uint32_t fn  = (uint32_t)((g_reset_addr >> 16) & 0xFFFF);
            uint32_t off = (uint32_t)(g_reset_addr & 0xFFFF);
            outl(0xCF8, 0x80000000U | (dev << 11) | (fn << 8) | (off & 0xFC));
            outb((uint16_t)(0xCFC + (off & 3)), g_reset_val);
        }
        for (i = 0; i < 100000U; i++) io_opoznienie();
    }

    /* 2. rejestr resetu chipsetu 0xCF9 (8-bitowy!): SYS_RST, potem RST_CPU */
    outb(0xCF9, 0x02);
    io_opoznienie();
    outb(0xCF9, 0x06);
    for (i = 0; i < 100000U; i++) io_opoznienie();

    /* 3. kontroler klawiatury 8042: impuls resetu (0xFE) */
    for (i = 0; i < 100000U; i++) {
        if (!(inb(0x64) & 0x02)) break;
    }
    outb(0x64, 0xFE);
    for (i = 0; i < 100000U; i++) io_opoznienie();

    /* 4. ostatecznosc: potrojny blad (pusta IDT + przerwanie) */
    {
        struct __attribute__((packed)) {
            uint16_t limit;
            uintptr_t base;
        } idt0 = { 0, 0 };
        __asm__ volatile("lidt %0\n\tint3" : : "m"(idt0));
    }
    for (;;) {
        hlt();
    }
}

/*
 * C1 = hlt. Wejscie w C2/C3 wymaga portu P_LVL2/P_LVL3 z P_BLK (obiekt Processor
 * w DSDT, czyli AML) - tego tu nie ma, wiec C2/C3 realizujemy jako C1.
 */
int Acpi::cpu_wejdz_w_cstate(int stan)
{
    if (!dane.available) {
        return -1;
    }
    if (stan == 1) {
        sti_hlt();
        return 0;
    }
    if ((stan == 2 && dane.c2_available) || (stan == 3 && dane.c3_available)) {
        sti_hlt();
        return 0;
    }
    return -1;
}

/* pstate 0 = maksymalna wydajnosc, kazdy kolejny = o jeden iloraz zegara nizej */
int Acpi::cpu_ustaw_pstate(uint8_t pstate)
{
    uint32_t ratio;

    if (!dane.available || !dane.pstate_available) {
        return -1;
    }
    if (pstate > g_ratio_max - g_ratio_min) {
        ratio = g_ratio_min;
    } else {
        ratio = g_ratio_max - pstate;
    }
    acpi_ustaw_iloraz(ratio);
    dane.cpu_current_freq_mhz = ratio * ACPI_BUS_MHZ;
    return 0;
}

uint32_t Acpi::cpu_pobierz_czestotliwosc_mhz(void)
{
    if (dane.pstate_available) {
        uint32_t r = (uint32_t)((rdmsr(MSR_PERF_STATUS) >> 8) & 0xFF);
        if (r) dane.cpu_current_freq_mhz = r * ACPI_BUS_MHZ;
    }
    return dane.cpu_current_freq_mhz;
}

int Acpi::cpu_ogranicz(uint8_t procent)
{
    if (!dane.available) {
        return -1;
    }
    if (procent > 100) {
        procent = 100;
    }
    if (procent == 0) {
        procent = 10;
    }

    if (dane.pstate_available) {
        uint32_t ratio = g_ratio_max * (uint32_t)procent / 100U;
        if (ratio < g_ratio_min) ratio = g_ratio_min;
        acpi_ustaw_iloraz(ratio);
        dane.cpu_current_freq_mhz = ratio * ACPI_BUS_MHZ;
        return 0;
    }

    if (g_cpu_clockmod) {
        uint64_t v = rdmsr(MSR_CLOCK_MOD) & ~0x1FULL;
        uint32_t duty = ((uint32_t)procent * 8U + 50U) / 100U;     /* kroki po 12.5% */
        if (duty >= 8) {
            g_clockmod_aktywny = 0;
        } else {
            if (duty == 0) duty = 1;
            v |= (1ULL << 4) | ((uint64_t)duty << 1);
            g_clockmod_aktywny = 1;
        }
        wrmsr(MSR_CLOCK_MOD, v);
        dane.throttling_active = g_clockmod_aktywny;
        return 0;
    }

    return -1;                                   /* brak mozliwosci sprzetowych */
}

int Acpi::wiatrak_pobierz_stan(void)
{
    if (!dane.available || !dane.fan_available) {
        return -1;
    }
    return dane.fan_running ? 1 : 0;
}

int Acpi::wiatrak_ustaw_stan(uint8_t wlaczony)
{
    if (!dane.available || !dane.fan_available) {
        return -1;
    }
    dane.fan_running = wlaczony ? 1 : 0;
    return 0;
}

uint32_t Acpi::wiatrak_pobierz_obroty(void)
{
    if (!dane.available || !dane.fan_available) {
        return 0;
    }
    return dane.fan_rpm;
}

/* ------------------------------------------------------------------ */
/* Funkcje C (API)                                                     */
/* ------------------------------------------------------------------ */

int acpi_init(void)
{
    return acpi_g.inicjalizuj();
}

void acpi_odswiez(void)
{
    acpi_g.odswiez();
}

uint8_t acpi_czy_dostepny(void)
{
    return acpi_g.czy_dostepny();
}

struct acpi_platform_info *acpi_info(void)
{
    return acpi_g.pobierz_info();
}

void acpi_wlacz_sci(void)
{
    acpi_g.wlacz_sci();
}

void acpi_wylacz_sci(void)
{
    acpi_g.wylacz_sci();
}

uint16_t acpi_czytaj_pm1a_cnt(void)
{
    return acpi_g.czytaj_pm1a_cnt();
}

void acpi_zapisz_pm1a_cnt(uint16_t wartosc)
{
    acpi_g.zapisz_pm1a_cnt(wartosc);
}

void acpi_wejdz_w_sleep(uint8_t stan)
{
    acpi_g.wejdz_w_sleep(stan);
}

void acpi_zamknij(void)
{
    acpi_g.zamknij();
}

void acpi_zrestartuj(void)
{
    acpi_g.zrestartuj();
}

int acpi_cpu_wejdz_w_cstate(int stan)
{
    return acpi_g.cpu_wejdz_w_cstate(stan);
}

int acpi_cpu_ustaw_pstate(uint8_t pstate)
{
    return acpi_g.cpu_ustaw_pstate(pstate);
}

uint32_t acpi_cpu_pobierz_czestotliwosc_mhz(void)
{
    return acpi_g.cpu_pobierz_czestotliwosc_mhz();
}

int acpi_cpu_ogranicz(uint8_t procent)
{
    return acpi_g.cpu_ogranicz(procent);
}

int acpi_wiatrak_pobierz_stan(void)
{
    return acpi_g.wiatrak_pobierz_stan();
}

int acpi_wiatrak_ustaw_stan(uint8_t wlaczony)
{
    return acpi_g.wiatrak_ustaw_stan(wlaczony);
}

uint32_t acpi_wiatrak_pobierz_obroty(void)
{
    return acpi_g.wiatrak_pobierz_obroty();
}