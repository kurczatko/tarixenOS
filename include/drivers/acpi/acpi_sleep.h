/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#ifndef ACPI_SLEEP_H
#define ACPI_SLEEP_H

#include <include/printf/types.h>

/* Stany uspienia ACPI (Sx) */
#define ACPI_SLEEP_S0 0U
#define ACPI_SLEEP_S1 1U
#define ACPI_SLEEP_S2 2U
#define ACPI_SLEEP_S3 3U
#define ACPI_SLEEP_S4 4U
#define ACPI_SLEEP_S5 5U

/* Stan klapy laptopa (PNP0C0D / _LID / EC) */
#define ACPI_LID_UNKNOWN 0U
#define ACPI_LID_OPEN    1U
#define ACPI_LID_CLOSED  2U

/* Powod wybudzenia z glebokiego uspienia */
#define ACPI_WAKE_UNKNOWN    0U
#define ACPI_WAKE_LID        1U
#define ACPI_WAKE_POWER_BTN  2U
#define ACPI_WAKE_SLEEP_BTN  3U
#define ACPI_WAKE_RTC        4U
#define ACPI_WAKE_GPE        5U
#define ACPI_WAKE_TIMEOUT_NO_HW 6U

/* Kody bledow sterownika */
#define ACPI_SLEEP_OK                  0
#define ACPI_SLEEP_ERR_NO_ACPI        -1
#define ACPI_SLEEP_ERR_NO_FADT        -2
#define ACPI_SLEEP_ERR_HW_REDUCED     -3
#define ACPI_SLEEP_ERR_NO_PM1         -4
#define ACPI_SLEEP_ERR_NO_FACS        -5
#define ACPI_SLEEP_ERR_NO_DSDT        -6
#define ACPI_SLEEP_ERR_STATE_UNSUP    -7
#define ACPI_SLEEP_ERR_BAD_STATE      -8
#define ACPI_SLEEP_ERR_ALREADY_SLEEP  -9
#define ACPI_SLEEP_ERR_NOT_INIT       -10
#define ACPI_SLEEP_ERR_HW_IGNORED     -11
#define ACPI_SLEEP_ERR_LOW_MEM        -12
#define ACPI_SLEEP_ERR_EC_TIMEOUT     -13

/* Maksymalna liczba callbackow pre-suspend / post-resume */
#define ACPI_SLEEP_MAX_HOOKS 16U
#define ACPI_SLEEP_TRAMPOLINE_PHYS 0x00001000U

/* Struktura FACS*/
struct acpi_facs {
    char     signature[4];              /* "FACS" */
    uint32_t length;                    /* >= 64 */
    uint32_t hardware_signature;
    uint32_t firmware_waking_vector;    /* 32-bitowy adres fizyczny wektora budzenia */
    uint32_t global_lock;
    uint32_t flags;                     /* bit 0 = S4BIOS_F */
    uint64_t x_firmware_waking_vector;  /* 64-bitowy wektor (ACPI 2.0+) */
    uint8_t  version;
    uint8_t  reserved[3];
    uint32_t ospm_flags;
    uint8_t  reserved2[24];
} __attribute__((packed));

/* Struktura ECDT (Embedded Controller Boot Resources Table) */
struct acpi_ecdt_header {
    char     signature[4];              /* "ECDT" */
    uint32_t length;
    uint8_t  revision;
    uint8_t  checksum;
    char     oem_id[6];
    char     oem_table_id[8];
    uint32_t oem_revision;
    uint32_t creator_id;
    uint32_t creator_revision;
    uint8_t  ec_control[12];            /* GAS */
    uint8_t  ec_data[12];               /* GAS */
    uint32_t uid;
    uint8_t  gpe_bit;
    char     ec_id[1];
} __attribute__((packed));

/* Zapisany deskryptor GDTR/IDTR */
struct acpi_sleep_desc_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

/* Pelny zapisany kontekst CPU/chipsetu na czas przejscia przez S3 */
struct acpi_sleep_cpu_ctx {
    uint32_t cr0;
    uint32_t cr3;
    uint32_t cr4;
    uint32_t eflags;
    uint16_t cs;
    uint16_t ds;
    uint16_t es;
    uint16_t fs;
    uint16_t gs;
    uint16_t ss;
    uint16_t ldtr;
    uint16_t tr;
    struct acpi_sleep_desc_ptr gdtr;
    struct acpi_sleep_desc_ptr idtr;
    uint64_t efer;
    uint64_t pat;
    uint64_t sysenter_cs;
    uint64_t sysenter_esp;
    uint64_t sysenter_eip;
    uint8_t  has_efer;
    uint8_t  has_pat;
    uint8_t  has_sysenter;
    uint8_t  has_fxsr;
    uint8_t  pic_master_mask;
    uint8_t  pic_slave_mask;
    uint8_t  rtc_reg_b;
    uint8_t  reserved;
    uint8_t  fpu_state[512] __attribute__((aligned(16)));
};

/* Informacje sprzetowe o stanach uspienia i klapie odkryte z tabel ACPI */
struct acpi_sleep_hw_info {
    uint8_t  acpi_ok;
    uint8_t  hw_reduced;
    uint8_t  low_power_s0;
    uint8_t  has_fadt;
    uint8_t  has_facs;
    uint8_t  has_dsdt;
    uint8_t  has_ecdt;
    uint8_t  has_ec;
    uint8_t  has_lid_device;
    uint8_t  has_pwr_btn;
    uint8_t  has_slp_btn;
    uint8_t  s_supported[6];            /* czy \_S0..\_S5 znalezione */
    uint8_t  slp_typa[6];               /* wartosc SLP_TYPa dla S0..S5 */
    uint8_t  slp_typb[6];               /* wartosc SLP_TYPb dla S0..S5 */
    uint16_t sci_int;
    uint32_t smi_cmd;
    uint8_t  acpi_enable;
    uint16_t pm1a_evt;
    uint16_t pm1b_evt;
    uint16_t pm1a_cnt;
    uint16_t pm1b_cnt;
    uint16_t pm2_cnt;
    uint8_t  pm1_evt_len;
    uint8_t  pm1_cnt_len;
    uint16_t gpe0_blk;
    uint16_t gpe1_blk;
    uint8_t  gpe0_len;
    uint8_t  gpe1_len;
    uint8_t  gpe1_base;
    uint32_t facs_phys;
    uint32_t dsdt_phys;
    uint16_t ec_cmd_port;
    uint16_t ec_data_port;
    uint8_t  ec_gpe_bit;
    uint8_t  lid_gpe_valid;
    uint8_t  lid_gpe_bit;
    uint8_t  lid_ec_reg_valid;
    uint8_t  lid_ec_offset;
    uint8_t  lid_ec_mask;
    uint8_t  lid_active_low;            /* 1 = bit 0 oznacza klape zamknieta (ACPI _LID: 0=closed, 1=open) */
    uint8_t  lid_query_code_valid;
    uint8_t  lid_query_code;
    uint32_t wake_trampoline_phys;
    uint8_t  ssdt_count;
    uint8_t  pad[3];
};

/* Konfiguracja zachowania usypiania */
struct acpi_sleep_config {
    uint8_t  lid_sleep_enabled;         /* automatycznie uspij po zamknieciu klapy */
    uint8_t  preferred_state;           /* domyslnie ACPI_SLEEP_S3 */
    uint8_t  fallback_state;            /* fallback gdy brak S3 (domyslnie S1) */
    uint8_t  debounce_polls;            /* ile kolejnych probek potwierdza stan klapy */
    uint8_t  wake_on_lid;               /* wlacz GPE klapy jako zrodlo wybudzenia */
    uint8_t  wake_on_power_btn;         /* wlacz przycisk zasilania jako zrodlo wybudzenia */
    uint8_t  wake_on_sleep_btn;         /* wlacz przycisk sleep jako zrodlo wybudzenia */
    uint8_t  wake_on_rtc;               /* wlacz alarm RTC jako zrodlo wybudzenia */
    uint8_t  redraw_on_resume;          /* odswiez obraz po wybudzeniu */
    uint8_t  verbose_log;               /* loguj zdarzenia na port szeregowy */
    uint8_t  poll_sleep_btn;            /* reaguj na nacisniecie przycisku Sleep */
    uint8_t  reserved;
};

/* Statystyki przejsc Sx i zdarzen klapy */
struct acpi_sleep_stats {
    uint32_t suspend_count;
    uint32_t resume_count;
    uint32_t failed_count;
    uint32_t lid_close_count;
    uint32_t lid_open_count;
    uint32_t ec_events;
    uint32_t last_sleep_seconds;
    uint32_t last_wake_reason;
    uint32_t last_state;
    int32_t  last_error;
};

/* Pelna informacja diagnostyczna */
struct acpi_sleep_info {
    uint8_t  initialized;
    uint8_t  sleeping;
    uint8_t  lid_state;
    uint8_t  lid_override;
    struct acpi_sleep_hw_info hw;
    struct acpi_sleep_config  cfg;
    struct acpi_sleep_stats   stats;
};

/* Typ callbacka wywolywanego przed uspieniem / po wybudzeniu */
typedef void (*acpi_sleep_hook_fn)(uint8_t state, uint8_t resuming);

#ifdef __cplusplus

class AcpiSleep {
public:
    AcpiSleep(void);
    int inicjalizuj(void);
    void wylacz(void);
    void poll(void);

    uint8_t czy_gotowy(void) const;
    uint8_t czy_s3_dostepny(void) const;
    uint8_t czy_klapa_wykryta(void) const;
    uint8_t stan_klapy(void) const;

    int uspij(uint8_t stan);
    int uspij_s3(void);
    int uspij_do_klapy(void);

    int ustaw_konfig(const struct acpi_sleep_config *cfg);
    void pobierz_konfig(struct acpi_sleep_config *out) const;
    void pobierz_info(struct acpi_sleep_info *out) const;

    int zarejestruj_hook(acpi_sleep_hook_fn fn);
    int wyrejestruj_hook(acpi_sleep_hook_fn fn);

    void powiadom_klape(uint8_t zamknieta);
    void wyczysc_override_klapy(void);

private:
    uint8_t inicjalizowane;
    uint8_t w_uspieniu;
    uint8_t stan_klapy_aktualny;
    uint8_t stan_klapy_kandydat;
    uint8_t licznik_debounce;
    uint8_t klapa_override;
    uint8_t ostatnia_sekunda_uspienia;
    uint8_t ec_zablokowany;
    uint32_t licznik_poll;
    uint32_t liczba_hookow;
    acpi_sleep_hook_fn hooki[ACPI_SLEEP_MAX_HOOKS];

    struct acpi_sleep_hw_info hw;
    struct acpi_sleep_config  cfg;
    struct acpi_sleep_stats   stats;

    uint8_t gpe0_en_zapisane[16];
    uint8_t gpe1_en_zapisane[16];
    uint16_t pm1a_en_zapisane;
    uint16_t pm1b_en_zapisane;

    int wykryj_sprzet(void);
    void skanuj_aml(const uint8_t *tbl, uint8_t is_dsdt);
    void wywolaj_hooki(uint8_t stan, uint8_t wybudzanie);
    void ustaw_wektor_budzenia(void);
    void wyczysc_wektor_budzenia(void);
    void zapisz_i_ustaw_zrodla_budzenia(void);
    void przywroc_zrodla_budzenia(void);
    uint32_t wykryj_powod_budzenia(void);
    uint8_t odczytaj_sprzet_klapy(void);
    void przetworz_zmiane_klapy(uint8_t nowy_stan);
    void zapisz_stan_platformy(void);
    void przywroc_stan_platformy(void);
    void loguj(const char *msg) const;
};

AcpiSleep *acpi_sleep_pobierz(void);

#endif

#ifdef __cplusplus
extern "C" {
#endif

int acpi_sleep_init(void);
void acpi_sleep_shutdown(void);
void acpi_sleep_poll(void);

uint8_t acpi_sleep_can_s3(void);
uint8_t acpi_sleep_has_lid(void);
uint8_t acpi_sleep_lid_state(void);
uint8_t acpi_sleep_lid_closed(void);

int acpi_sleep_suspend(uint8_t state);
int acpi_sleep_suspend_s3(void);

int acpi_sleep_set_config(const struct acpi_sleep_config *cfg);
void acpi_sleep_get_config(struct acpi_sleep_config *out);
void acpi_sleep_get_info(struct acpi_sleep_info *out);

int acpi_sleep_register_hook(acpi_sleep_hook_fn fn);
int acpi_sleep_unregister_hook(acpi_sleep_hook_fn fn);

void acpi_sleep_notify_lid(uint8_t closed);
void acpi_sleep_clear_lid_override(void);

#ifdef __cplusplus
}
#endif

#endif
