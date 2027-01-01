/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <drivers/acpi/acpi_sleep.h>
#include <drivers/acpi/acpi.h>
#include <kernel/memory/paging.h>
#include <stdint.h>

extern "C" {
void odswiez_widok(void) __attribute__((weak));
}

/* ------------------------------------------------------------------ */
/* Stale ACPI / chipset / CPU                                          */
/* ------------------------------------------------------------------ */

#define PM1_STS_PWRBTN      (1U << 8)
#define PM1_STS_SLPBTN      (1U << 9)
#define PM1_STS_RTC         (1U << 10)
#define PM1_STS_PCIEXP_WAKE (1U << 14)
#define PM1_STS_WAK         (1U << 15)

#define PM1_EN_PWRBTN       (1U << 8)
#define PM1_EN_SLPBTN       (1U << 9)
#define PM1_EN_RTC          (1U << 10)

#define PM1_CNT_SCI_EN      (1U << 0)
#define PM1_CNT_SLP_TYP_SHIFT 10U
#define PM1_CNT_SLP_TYP_MASK  (7U << 10)
#define PM1_CNT_SLP_EN      (1U << 13)

#define FADT_FLAG_WBINVD            (1U << 0)
#define FADT_FLAG_PWR_BUTTON        (1U << 4)
#define FADT_FLAG_SLP_BUTTON        (1U << 5)
#define FADT_FLAG_HW_REDUCED        (1U << 20)
#define FADT_FLAG_LOW_POWER_S0      (1U << 21)

#define MSR_IA32_SYSENTER_CS  0x00000174U
#define MSR_IA32_SYSENTER_ESP 0x00000175U
#define MSR_IA32_SYSENTER_EIP 0x00000176U
#define MSR_IA32_PAT          0x00000277U
#define MSR_IA32_EFER         0xC0000080U

/* Rejestry statusu i komend ACPI Embedded Controller (EC) */
#define EC_DEFAULT_DATA_PORT  0x62U
#define EC_DEFAULT_CMD_PORT   0x66U
#define EC_STS_OBF            (1U << 0)
#define EC_STS_IBF            (1U << 1)
#define EC_STS_BURST          (1U << 4)
#define EC_STS_SCI_EVT        (1U << 5)
#define EC_CMD_READ           0x80U
#define EC_CMD_WRITE          0x81U
#define EC_CMD_QUERY          0x84U
#define EC_POLL_TIMEOUT       50000U

/* Domyslna czestotliwosc PIT*/
#define PIT_DEFAULT_HZ        100U
#define PIT_BASE_FREQ         1193180U

/* Limit iteracji oczekiwania na reakcje plyty glownej po zapisie SLP_EN */
#define S3_HW_WAIT_ITERS      8000000U
#define S1_WAK_WAIT_ITERS     20000000U

/* Offsety bloku danych w trampolinie pod 0x00001000 */
#define TRAMP_OFF_GDTR        0x40U   /* 6 B: limit16, base32 */
#define TRAMP_OFF_FARJMP      0x46U   /* 6 B: offset32, selector16 */
#define TRAMP_OFF_MAGIC       0x4CU   /* 4 B: "KW3S" */
#define TRAMP_OFF_DATA_SEL    0x50U   /* 2 B */
#define TRAMP_OFF_CR3         0x54U   /* 4 B */
#define TRAMP_OFF_CR4         0x58U   /* 4 B */
#define TRAMP_OFF_CR0         0x5CU   /* 4 B */
#define TRAMP_OFF_ESP         0x60U   /* 4 B */
#define TRAMP_OFF_RESUME_EIP  0x64U   /* 4 B */
#define TRAMP_OFF_PM32        0x68U
#define TRAMP_MAGIC           0x5333574BU

/* ------------------------------------------------------------------ */
/* Trampolina real-mode -> 32-bit protected mode   */
/* ------------------------------------------------------------------ */

static const uint8_t g_s3_trampoline_code[] = {
    /* 0x00 */ 0xfa, 0xfc, 0x8c, 0xc8, 0x8e, 0xd8, 0x8e, 0xc0, 0x8e, 0xd0, 0xbc, 0xf0, 0x0f, 0xe4, 0x92, 0xa8,
    /* 0x10 */ 0x02, 0x75, 0x06, 0x0c, 0x02, 0x24, 0xfe, 0xe6, 0x92, 0x66, 0x0f, 0x01, 0x16, 0x40, 0x00, 0x0f,
    /* 0x20 */ 0x20, 0xc0, 0x66, 0x83, 0xc8, 0x01, 0x0f, 0x22, 0xc0, 0x66, 0xff, 0x2e, 0x46, 0x00, 0x00, 0x00,
    /* 0x30 */ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    /* 0x40 */ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    /* 0x50 */ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    /* 0x60 */ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x66, 0xa1, 0x50, 0x10, 0x00, 0x00, 0x8e, 0xd8,
    /* 0x70 */ 0x8e, 0xc0, 0x8e, 0xe0, 0x8e, 0xe8, 0x8e, 0xd0, 0x8b, 0x25, 0x60, 0x10, 0x00, 0x00, 0xa1, 0x54,
    /* 0x80 */ 0x10, 0x00, 0x00, 0x85, 0xc0, 0x74, 0x03, 0x0f, 0x22, 0xd8, 0xa1, 0x58, 0x10, 0x00, 0x00, 0x85,
    /* 0x90 */ 0xc0, 0x74, 0x03, 0x0f, 0x22, 0xe0, 0xa1, 0x5c, 0x10, 0x00, 0x00, 0x0f, 0x22, 0xc0, 0xa1, 0x64,
    /* 0xa0 */ 0x10, 0x00, 0x00, 0xff, 0xe0
};

/* ------------------------------------------------------------------ */
/* Niskopoziomowe przejscie sprzetowe S3 i powrot     */
/* ------------------------------------------------------------------ */

extern "C" {
uint32_t acpi_sleep_saved_esp = 0;
int acpi_sleep_s3_switch(uint16_t pm1a_cnt, uint16_t pm1b_cnt,
                         uint16_t slp_a, uint16_t slp_b,
                         uint32_t wait_iters);
void acpi_sleep_resume_entry(void);
}

/*
 * Uklad stosu w acpi_sleep_s3_switch po 5x push (20 bajtow):
 *   20(%esp) = adres powrotu
 *   24(%esp) = pm1a_cnt
 *   28(%esp) = pm1b_cnt
 *   32(%esp) = slp_a (z wyzerowanym SLP_EN)
 *   36(%esp) = slp_b (z wyzerowanym SLP_EN)
 *   40(%esp) = wait_iters
 */
__asm__(
    ".text\n"
    ".globl acpi_sleep_s3_switch\n"
    ".type acpi_sleep_s3_switch, @function\n"
    "acpi_sleep_s3_switch:\n"
    "    pushl %ebx\n"
    "    pushl %esi\n"
    "    pushl %edi\n"
    "    pushl %ebp\n"
    "    pushfl\n"
    "    movl %esp, acpi_sleep_saved_esp\n"
    "    wbinvd\n"
    "    movw 24(%esp), %dx\n"
    "    movw 32(%esp), %ax\n"
    "    outw %ax, %dx\n"
    "    movw 28(%esp), %dx\n"
    "    testw %dx, %dx\n"
    "    jz 1f\n"
    "    movw 36(%esp), %ax\n"
    "    outw %ax, %dx\n"
    "1:\n"
    "    wbinvd\n"
    "    movw 24(%esp), %dx\n"
    "    movw 32(%esp), %ax\n"
    "    orw $0x2000, %ax\n"
    "    outw %ax, %dx\n"
    "    movw 28(%esp), %dx\n"
    "    testw %dx, %dx\n"
    "    jz 2f\n"
    "    movw 36(%esp), %ax\n"
    "    orw $0x2000, %ax\n"
    "    outw %ax, %dx\n"
    "2:\n"
    "    movl 40(%esp), %ecx\n"
    "3:\n"
    "    pause\n"
    "    decl %ecx\n"
    "    jnz 3b\n"
    "    popfl\n"
    "    popl %ebp\n"
    "    popl %edi\n"
    "    popl %esi\n"
    "    popl %ebx\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    ".size acpi_sleep_s3_switch, .-acpi_sleep_s3_switch\n"

    ".globl acpi_sleep_resume_entry\n"
    ".type acpi_sleep_resume_entry, @function\n"
    "acpi_sleep_resume_entry:\n"
    "    movl acpi_sleep_saved_esp, %esp\n"
    "    popfl\n"
    "    popl %ebp\n"
    "    popl %edi\n"
    "    popl %esi\n"
    "    popl %ebx\n"
    "    movl $1, %eax\n"
    "    ret\n"
    ".size acpi_sleep_resume_entry, .-acpi_sleep_resume_entry\n"
);

/* ------------------------------------------------------------------ */
/* Pomocnicze funkcje I/O, CPU, MSR, CMOS                              */
/* ------------------------------------------------------------------ */

static inline uint8_t s_inb(uint16_t port)
{
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void s_outb(uint16_t port, uint8_t v)
{
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}

static inline uint16_t s_inw(uint16_t port)
{
    uint16_t v;
    __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void s_outw(uint16_t port, uint16_t v)
{
    __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(port));
}

static inline void s_io_wait(void)
{
    s_outb(0x80, 0);
}

static inline void s_cli(void)
{
    __asm__ volatile("cli" ::: "memory");
}

static inline void s_sti(void)
{
    __asm__ volatile("sti" ::: "memory");
}

static inline void s_wbinvd(void)
{
    __asm__ volatile("wbinvd" ::: "memory");
}

static inline void s_pause(void)
{
    __asm__ volatile("pause" ::: "memory");
}

static inline void s_cpuid(uint32_t leaf, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0));
}

static inline uint64_t s_rdmsr(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static inline void s_wrmsr(uint32_t msr, uint64_t v)
{
    __asm__ volatile("wrmsr" : : "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32)));
}

static inline uint32_t s_read_cr0(void)
{
    uint32_t v;
    __asm__ volatile("mov %%cr0, %0" : "=r"(v));
    return v;
}

static inline uint32_t s_read_cr3(void)
{
    uint32_t v;
    __asm__ volatile("mov %%cr3, %0" : "=r"(v));
    return v;
}

static inline uint32_t s_read_cr4(void)
{
    uint32_t v;
    __asm__ volatile("mov %%cr4, %0" : "=r"(v));
    return v;
}

static inline uint32_t s_read_eflags(void)
{
    uint32_t v;
    __asm__ volatile("pushfl; popl %0" : "=r"(v));
    return v;
}

static void s_memset(void *dst, uint8_t val, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    for (uint32_t i = 0; i < n; i++) d[i] = val;
}

static void s_memcpy(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < n; i++) d[i] = s[i];
}

static uint16_t s_rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t s_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t s_rd64(const uint8_t *p)
{
    return (uint64_t)s_rd32(p) | ((uint64_t)s_rd32(p + 4) << 32);
}

static void s_serial_puts(const char *s)
{
    if (!s) return;
    while (*s) {
        uint32_t t;
        for (t = 0; t < 10000U; t++) {
            if (s_inb(0x3FD) & 0x20U) break;
        }
        s_outb(0x3F8, (uint8_t)*s++);
    }
}

static uint8_t s_cmos_read(uint8_t reg)
{
    s_outb(0x70, reg);
    s_io_wait();
    return s_inb(0x71);
}

static void s_cmos_write(uint8_t reg, uint8_t val)
{
    s_outb(0x70, reg);
    s_io_wait();
    s_outb(0x71, val);
}

static uint8_t s_bcd_to_bin(uint8_t v, uint8_t reg_b)
{
    if (reg_b & 0x04U) return v;
    return (uint8_t)((v & 0x0FU) + ((v >> 4) * 10U));
}

/* Zwraca sekunde RTC (0..59) lub 0xFF gdy niedostepne */
static uint8_t s_rtc_seconds(void)
{
    uint8_t reg_b;
    uint32_t tries;
    for (tries = 0; tries < 1000U; tries++) {
        if (!(s_cmos_read(0x0A) & 0x80U)) break;
    }
    reg_b = s_cmos_read(0x0B);
    return s_bcd_to_bin(s_cmos_read(0x00), reg_b);
}

/* ------------------------------------------------------------------ */
/* Kontekst CPU i globalna instancja                                   */
/* ------------------------------------------------------------------ */

static struct acpi_sleep_cpu_ctx g_cpu_ctx __attribute__((aligned(16)));
static AcpiSleep g_acpi_sleep;

AcpiSleep *acpi_sleep_pobierz(void)
{
    return &g_acpi_sleep;
}

static void s_save_cpu_ctx(struct acpi_sleep_cpu_ctx *ctx)
{
    uint32_t max_std = 0, max_ext = 0, a = 0, b = 0, c = 0, d = 0;

    s_memset(ctx, 0, sizeof(*ctx));
    ctx->cr0 = s_read_cr0();
    ctx->cr3 = s_read_cr3();
    ctx->cr4 = s_read_cr4();
    ctx->eflags = s_read_eflags();

    __asm__ volatile("movw %%cs, %0" : "=r"(ctx->cs));
    __asm__ volatile("movw %%ds, %0" : "=r"(ctx->ds));
    __asm__ volatile("movw %%es, %0" : "=r"(ctx->es));
    __asm__ volatile("movw %%fs, %0" : "=r"(ctx->fs));
    __asm__ volatile("movw %%gs, %0" : "=r"(ctx->gs));
    __asm__ volatile("movw %%ss, %0" : "=r"(ctx->ss));
    __asm__ volatile("sldt %0" : "=m"(ctx->ldtr));
    __asm__ volatile("str %0"  : "=m"(ctx->tr));
    __asm__ volatile("sgdt %0" : "=m"(ctx->gdtr));
    __asm__ volatile("sidt %0" : "=m"(ctx->idtr));

    /* Sprawdzenie dostepnosci MSR i SSE (FXSR) przez CPUID */
    s_cpuid(0, &max_std, &b, &c, &d);
    if (max_std >= 1) {
        s_cpuid(1, &a, &b, &c, &d);
        if (d & (1U << 24)) ctx->has_fxsr = 1;
        if (d & (1U << 5)) {
            if (d & (1U << 11)) {
                ctx->has_sysenter = 1;
                ctx->sysenter_cs = s_rdmsr(MSR_IA32_SYSENTER_CS);
                ctx->sysenter_esp = s_rdmsr(MSR_IA32_SYSENTER_ESP);
                ctx->sysenter_eip = s_rdmsr(MSR_IA32_SYSENTER_EIP);
            }
            if (d & (1U << 16)) {
                ctx->has_pat = 1;
                ctx->pat = s_rdmsr(MSR_IA32_PAT);
            }
        }
    }

    s_cpuid(0x80000000U, &max_ext, &b, &c, &d);
    if (max_ext >= 0x80000001U) {
        s_cpuid(0x80000001U, &a, &b, &c, &d);
        /* IA32_EFER istnieje gdy CPU obsluguje LM (bit 29) lub NX (bit 20) */
        if (d & ((1U << 29) | (1U << 20))) {
            ctx->has_efer = 1;
            ctx->efer = s_rdmsr(MSR_IA32_EFER);
        }
    }

    /* Zapis stanu FPU / SSE */
    if (ctx->has_fxsr) {
        __asm__ volatile("fxsave %0" : "=m"(ctx->fpu_state));
    } else {
        __asm__ volatile("fnsave %0" : "=m"(ctx->fpu_state));
    }

    /* Zapis masek PIC 8259 i rejestru B RTC */
    ctx->pic_master_mask = s_inb(0x21);
    ctx->pic_slave_mask = s_inb(0xA1);
    ctx->rtc_reg_b = s_cmos_read(0x0B);
}

static void s_restore_tss_clear_busy(const struct acpi_sleep_desc_ptr *gdtr, uint16_t tr_sel)
{
    uint16_t idx = (uint16_t)(tr_sel & ~7U);
    if (idx == 0 || (uint32_t)idx + 7U > gdtr->limit) return;
    /* W GDT bit 1 bajtu access (0x02) oznacza zajety TSS -> przed LTR trzeba go wyczyscic,
     * w przeciwnym razie procesor wygeneruje #GP. */
    uint8_t *desc = (uint8_t *)(uintptr_t)(gdtr->base + idx);
    desc[5] &= (uint8_t)~0x02U;
    __asm__ volatile("ltr %0" : : "r"(tr_sel));
}

static void s_restore_pic_and_pit(uint8_t master_mask, uint8_t slave_mask)
{
    /* Reinicjalizacja 8259 PIC (remap IRQ 0..7 -> 0x20..0x27, IRQ 8..15 -> 0x28..0x2F) */
    s_outb(0x20, 0x11); s_io_wait();
    s_outb(0xA0, 0x11); s_io_wait();
    s_outb(0x21, 0x20); s_io_wait();
    s_outb(0xA1, 0x28); s_io_wait();
    s_outb(0x21, 0x04); s_io_wait();
    s_outb(0xA1, 0x02); s_io_wait();
    s_outb(0x21, 0x01); s_io_wait();
    s_outb(0xA1, 0x01); s_io_wait();
    s_outb(0x21, master_mask); s_io_wait();
    s_outb(0xA1, slave_mask);  s_io_wait();

    /* Reinicjalizacja 8254 PIT kanal 0 na 100 Hz */
    uint16_t divisor = (uint16_t)(PIT_BASE_FREQ / PIT_DEFAULT_HZ);
    s_outb(0x43, 0x36); s_io_wait();
    s_outb(0x40, (uint8_t)(divisor & 0xFFU)); s_io_wait();
    s_outb(0x40, (uint8_t)((divisor >> 8) & 0xFFU)); s_io_wait();
}

static void s_restore_cpu_ctx(const struct acpi_sleep_cpu_ctx *ctx)
{
    /* Upewnij sie, ze bramka A20 jest wlaczona */
    uint8_t a20 = s_inb(0x92);
    if (!(a20 & 0x02U)) {
        s_outb(0x92, (uint8_t)((a20 | 0x02U) & ~0x01U));
    }

    __asm__ volatile("lgdt %0" : : "m"(ctx->gdtr));
    __asm__ volatile("lidt %0" : : "m"(ctx->idtr));
    __asm__ volatile("lldt %0" : : "r"(ctx->ldtr));
    s_restore_tss_clear_busy(&ctx->gdtr, ctx->tr);

    __asm__ volatile(
        "movw %0, %%ds\n\t"
        "movw %1, %%es\n\t"
        "movw %2, %%fs\n\t"
        "movw %3, %%gs\n\t"
        :
        : "r"(ctx->ds), "r"(ctx->es), "r"(ctx->fs), "r"(ctx->gs)
        : "memory"
    );

    if (ctx->has_efer)     s_wrmsr(MSR_IA32_EFER, ctx->efer);
    if (ctx->has_pat)      s_wrmsr(MSR_IA32_PAT, ctx->pat);
    if (ctx->has_sysenter) {
        s_wrmsr(MSR_IA32_SYSENTER_CS, ctx->sysenter_cs);
        s_wrmsr(MSR_IA32_SYSENTER_ESP, ctx->sysenter_esp);
        s_wrmsr(MSR_IA32_SYSENTER_EIP, ctx->sysenter_eip);
    }

    if (ctx->has_fxsr) {
        __asm__ volatile("fxrstor %0" : : "m"(ctx->fpu_state));
    } else {
        __asm__ volatile("frstor %0" : : "m"(ctx->fpu_state));
    }

    s_restore_pic_and_pit(ctx->pic_master_mask, ctx->pic_slave_mask);
    s_cmos_write(0x0B, ctx->rtc_reg_b);
    (void)s_cmos_read(0x0C); /* skasuj zalegla flage przerwania RTC */
}

/* ------------------------------------------------------------------ */
/* Walidacja tabel ACPI i parsowanie GAS                               */
/* ------------------------------------------------------------------ */

static uint8_t s_checksum(const uint8_t *p, uint32_t len)
{
    uint8_t sum = 0;
    for (uint32_t i = 0; i < len; i++) sum = (uint8_t)(sum + p[i]);
    return sum;
}

static int s_sig_eq(const uint8_t *p, const char *sig)
{
    return p[0] == (uint8_t)sig[0] && p[1] == (uint8_t)sig[1] &&
           p[2] == (uint8_t)sig[2] && p[3] == (uint8_t)sig[3];
}

static const uint8_t *s_map_phys(uint64_t addr)
{
    if (addr == 0 || addr > 0xFFFFFFFFULL) return 0;
    if (paging_map_identity_range((uint32_t)addr, 64U) != 0) return 0;
    return (const uint8_t *)(uintptr_t)addr;
}

static int s_valid_sdt(const uint8_t *t, const char *sig)
{
    if (!t) return 0;
    if (sig && !s_sig_eq(t, sig)) return 0;
    uint32_t len = s_rd32(t + 4);
    if (len < 36 || len > 0x1000000U) return 0;
    if (paging_map_identity_range((uint32_t)(uintptr_t)t, len) != 0) return 0;
    return s_checksum(t, len) == 0;
}

static const uint8_t *s_find_rsdp_in(uint32_t start, uint32_t length)
{
    static const char sig[8] = { 'R', 'S', 'D', ' ', 'P', 'T', 'R', ' ' };
    for (uint32_t off = 0; off + 20 <= length; off += 16) {
        const uint8_t *p = (const uint8_t *)(uintptr_t)(start + off);
        int ok = 1;
        for (int j = 0; j < 8; j++) {
            if (p[j] != (uint8_t)sig[j]) { ok = 0; break; }
        }
        if (ok && s_checksum(p, 20) == 0) return p;
    }
    return 0;
}

static uint16_t s_gas_io_port(const uint8_t *gas)
{
    if (!gas || gas[0] != 1U) return 0; /* space_id 1 = System I/O */
    uint64_t a = s_rd64(gas + 4);
    if (a == 0 || a >= 0x10000ULL) return 0;
    return (uint16_t)a;
}

/* ------------------------------------------------------------------ */
/* Dekoder pomocniczy AML (PkgLength, Integer, EISA ID, _Sx, _PRW, EC) */
/* ------------------------------------------------------------------ */

static int s_aml_pkg_length(const uint8_t *p, const uint8_t *end,
                            uint32_t *pkg_len_out, uint32_t *hdr_len_out)
{
    if (p >= end) return 0;
    uint8_t lead = *p;
    uint32_t follow = (uint32_t)(lead >> 6);
    if (p + 1 + follow > end) return 0;

    if (follow == 0) {
        *pkg_len_out = (uint32_t)(lead & 0x3FU);
        *hdr_len_out = 1U;
        return 1;
    }
    uint32_t len = (uint32_t)(lead & 0x0FU);
    for (uint32_t i = 0; i < follow; i++) {
        len |= (uint32_t)p[1 + i] << (4U + i * 8U);
    }
    *pkg_len_out = len;
    *hdr_len_out = 1U + follow;
    return 1;
}

static int s_aml_read_int(const uint8_t *p, const uint8_t *end,
                          uint32_t *val_out, uint32_t *consumed_out)
{
    if (p >= end) return 0;
    uint8_t op = *p;
    if (op == 0x00U) { *val_out = 0U; *consumed_out = 1U; return 1; } /* ZeroOp */
    if (op == 0x01U) { *val_out = 1U; *consumed_out = 1U; return 1; } /* OneOp */
    if (op == 0x0AU && p + 2 <= end) { *val_out = p[1]; *consumed_out = 2U; return 1; }
    if (op == 0x0BU && p + 3 <= end) { *val_out = s_rd16(p + 1); *consumed_out = 3U; return 1; }
    if (op == 0x0CU && p + 5 <= end) { *val_out = s_rd32(p + 1); *consumed_out = 5U; return 1; }
    if (op == 0xFFU) { *val_out = 0xFFFFFFFFU; *consumed_out = 1U; return 1; } /* OnesOp */
    return 0;
}

/* Skanuje pakiety \_S0_..\_S5_ w DSDT/SSDT */
static void s_aml_scan_sx(const uint8_t *tbl, struct acpi_sleep_hw_info *hw)
{
    uint32_t len = s_rd32(tbl + 4);
    const uint8_t *end = tbl + len;

    for (uint32_t i = 36; i + 8 < len; i++) {
        const uint8_t *p = tbl + i;
        if (p[0] != '_' || p[1] != 'S' || p[2] < '0' || p[2] > '5' || p[3] != '_') continue;
        if (!((i >= 1 && p[-1] == 0x08U) || (i >= 2 && p[-1] == '\\' && p[-2] == 0x08U))) continue;

        uint8_t state = (uint8_t)(p[2] - '0');
        const uint8_t *q = p + 4;
        if (q >= end || *q != 0x12U) continue; /* PackageOp */
        q++;

        uint32_t pkg_len = 0, hdr_len = 0;
        if (!s_aml_pkg_length(q, end, &pkg_len, &hdr_len)) continue;
        q += hdr_len;
        if (q >= end) continue;
        uint8_t num_elem = *q++;
        if (num_elem < 2) continue;

        uint32_t ta = 0, tb = 0, c1 = 0, c2 = 0;
        if (!s_aml_read_int(q, end, &ta, &c1)) continue;
        q += c1;
        if (!s_aml_read_int(q, end, &tb, &c2)) continue;

        hw->slp_typa[state] = (uint8_t)(ta & 7U);
        hw->slp_typb[state] = (uint8_t)(tb & 7U);
        hw->s_supported[state] = 1U;
    }
}

/* Skanuje zakres urzadzenia AML w poszukiwaniu _PRW (bit GPE wybudzania) */
static void s_aml_scan_prw_in_range(const uint8_t *start, const uint8_t *end,
                                    uint8_t *gpe_valid, uint8_t *gpe_bit)
{
    for (const uint8_t *p = start; p + 8 < end; p++) {
        if (p[0] == '_' && p[1] == 'P' && p[2] == 'R' && p[3] == 'W' &&
            p > start && p[-1] == 0x08U) {
            const uint8_t *q = p + 4;
            if (q >= end || *q != 0x12U) continue; /* PackageOp */
            q++;
            uint32_t pkg_len = 0, hdr_len = 0;
            if (!s_aml_pkg_length(q, end, &pkg_len, &hdr_len)) continue;
            q += hdr_len;
            if (q >= end || *q < 2) continue;
            q++; /* NumElements */
            uint32_t bit = 0, c = 0;
            if (s_aml_read_int(q, end, &bit, &c) && bit < 128U) {
                *gpe_valid = 1U;
                *gpe_bit = (uint8_t)bit;
                return;
            }
        }
    }
}

/* Sprawdza czy w poblizu EISA ID (PNP0C0D / PNP0C09 / ...) lezy DeviceOp i zwraca jego zakres */
static int s_aml_find_eisa_device_scope(const uint8_t *tbl, uint32_t tbl_len,
                                        uint32_t eisa_off,
                                        const uint8_t **scope_start,
                                        const uint8_t **scope_end)
{
    const uint8_t *end = tbl + tbl_len;
    uint32_t back_limit = (eisa_off > 192U) ? (eisa_off - 192U) : 36U;

    for (uint32_t j = eisa_off; j >= back_limit + 2; j--) {
        if (tbl[j - 2] == 0x5BU && tbl[j - 1] == 0x82U) { /* ExtOpPrefix + DeviceOp */
            const uint8_t *pkg = tbl + j;
            uint32_t pkg_len = 0, hdr_len = 0;
            if (s_aml_pkg_length(pkg, end, &pkg_len, &hdr_len) && pkg_len >= hdr_len + 4) {
                const uint8_t *dend = pkg + pkg_len;
                if (dend > end) dend = end;
                if (dend > tbl + eisa_off) {
                    *scope_start = pkg + hdr_len;
                    *scope_end = dend;
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* Skanuje DSDT/SSDT pod katem: PNP0C0D (klapa), PNP0C09 (EC), PNP0C0C (Power Btn), PNP0C0E (Sleep Btn) */
static void s_aml_scan_devices(const uint8_t *tbl, struct acpi_sleep_hw_info *hw)
{
    uint32_t len = s_rd32(tbl + 4);
    for (uint32_t i = 36; i + 5 <= len; i++) {
        /* EISA ID w AML: DWordPrefix(0x0C) + 4 bajty:
         *   PNP0C0D (LID)          = 0C 41 D0 0C 0D
         *   PNP0C09 (EC)           = 0C 41 D0 0C 09
         *   PNP0C0C (Power Button) = 0C 41 D0 0C 0C
         *   PNP0C0E (Sleep Button) = 0C 41 D0 0C 0E */
        if (tbl[i] != 0x0CU || tbl[i + 1] != 0x41U || tbl[i + 2] != 0xD0U || tbl[i + 3] != 0x0CU) {
            continue;
        }
        uint8_t prod = tbl[i + 4];
        const uint8_t *sc_start = 0, *sc_end = 0;

        if (prod == 0x0DU) { /* PNP0C0D - Laptop Lid Device */
            hw->has_lid_device = 1U;
            hw->lid_active_low = 1U; /* ACPI _LID: 0 = zamknieta, 1 = otwarta */
            if (s_aml_find_eisa_device_scope(tbl, len, i, &sc_start, &sc_end)) {
                s_aml_scan_prw_in_range(sc_start, sc_end, &hw->lid_gpe_valid, &hw->lid_gpe_bit);
            }
        } else if (prod == 0x09U) { /* PNP0C09 - Embedded Controller */
            hw->has_ec = 1U;
            if (!hw->ec_cmd_port || !hw->ec_data_port) {
                hw->ec_data_port = (uint16_t)EC_DEFAULT_DATA_PORT;
                hw->ec_cmd_port = (uint16_t)EC_DEFAULT_CMD_PORT;
            }
            if (s_aml_find_eisa_device_scope(tbl, len, i, &sc_start, &sc_end)) {
                uint8_t gpe_ok = 0, gpe_bit = 0;
                s_aml_scan_prw_in_range(sc_start, sc_end, &gpe_ok, &gpe_bit);
                if (gpe_ok && !hw->ec_gpe_bit) hw->ec_gpe_bit = gpe_bit;
            }
        } else if (prod == 0x0CU) {
            hw->has_pwr_btn = 1U;
        } else if (prod == 0x0EU) {
            hw->has_slp_btn = 1U;
        }
    }

    /* Heurystyka dla metod _Qxx w EC (np. _Q0E / _Q1E / _Q2A), ktore notyfikują LID (0x80) */
    for (uint32_t i = 36; i + 24 < len; i++) {
        if (tbl[i] == 0x14U) { /* MethodOp */
            uint32_t pkg_len = 0, hdr_len = 0;
            if (!s_aml_pkg_length(tbl + i + 1, tbl + len, &pkg_len, &hdr_len)) continue;
            const uint8_t *nm = tbl + i + 1 + hdr_len;
            if (nm + 5 > tbl + len) continue;
            if (nm[0] == '_' && nm[1] == 'Q') {
                uint8_t hi = nm[2], lo = nm[3];
                uint8_t hv = (hi >= '0' && hi <= '9') ? (uint8_t)(hi - '0') :
                             (hi >= 'A' && hi <= 'F') ? (uint8_t)(hi - 'A' + 10) : 0xFFU;
                uint8_t lv = (lo >= '0' && lo <= '9') ? (uint8_t)(lo - '0') :
                             (lo >= 'A' && lo <= 'F') ? (uint8_t)(lo - 'A' + 10) : 0xFFU;
                if (hv == 0xFFU || lv == 0xFFU) continue;
                uint32_t mend = i + 1 + pkg_len;
                if (mend > len) mend = len;
                /* Szukaj Notify(LID*, 0x80) lub Notify(\_SB.LID*, 0x80) w ciele metody _Qxx */
                for (uint32_t k = (uint32_t)(nm - tbl) + 5; k + 5 <= mend; k++) {
                    if (tbl[k] != 0x86U || hw->lid_query_code_valid) continue;
                    uint32_t lim = (k + 20U <= mend) ? (k + 20U) : mend;
                    for (uint32_t m = k + 1; m + 3 <= lim; m++) {
                        if (tbl[m] == 'L' && tbl[m + 1] == 'I' && tbl[m + 2] == 'D') {
                            hw->lid_query_code_valid = 1U;
                            hw->lid_query_code = (uint8_t)((hv << 4) | lv);
                            break;
                        }
                    }
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* Protokol ACPI Embedded Controller (EC) z timeoutami                 */
/* ------------------------------------------------------------------ */

static int s_ec_wait_ibf_clear(uint16_t cmd_port)
{
    for (uint32_t i = 0; i < EC_POLL_TIMEOUT; i++) {
        if (!(s_inb(cmd_port) & EC_STS_IBF)) return 0;
        s_pause();
    }
    return ACPI_SLEEP_ERR_EC_TIMEOUT;
}

static int s_ec_wait_obf_set(uint16_t cmd_port)
{
    for (uint32_t i = 0; i < EC_POLL_TIMEOUT; i++) {
        if (s_inb(cmd_port) & EC_STS_OBF) return 0;
        s_pause();
    }
    return ACPI_SLEEP_ERR_EC_TIMEOUT;
}

static int s_ec_read_reg(uint16_t cmd_port, uint16_t data_port, uint8_t reg, uint8_t *out)
{
    if (!cmd_port || !data_port || !out) return ACPI_SLEEP_ERR_EC_TIMEOUT;
    if (s_ec_wait_ibf_clear(cmd_port) != 0) return ACPI_SLEEP_ERR_EC_TIMEOUT;
    s_outb(cmd_port, EC_CMD_READ);
    if (s_ec_wait_ibf_clear(cmd_port) != 0) return ACPI_SLEEP_ERR_EC_TIMEOUT;
    s_outb(data_port, reg);
    if (s_ec_wait_obf_set(cmd_port) != 0) return ACPI_SLEEP_ERR_EC_TIMEOUT;
    *out = s_inb(data_port);
    return 0;
}

static int s_ec_query(uint16_t cmd_port, uint16_t data_port, uint8_t *evt_out)
{
    if (!cmd_port || !data_port || !evt_out) return ACPI_SLEEP_ERR_EC_TIMEOUT;
    if (!(s_inb(cmd_port) & EC_STS_SCI_EVT)) return 1; /* brak zdarzenia */
    if (s_ec_wait_ibf_clear(cmd_port) != 0) return ACPI_SLEEP_ERR_EC_TIMEOUT;
    s_outb(cmd_port, EC_CMD_QUERY);
    if (s_ec_wait_obf_set(cmd_port) != 0) return ACPI_SLEEP_ERR_EC_TIMEOUT;
    *evt_out = s_inb(data_port);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Implementacja klasy AcpiSleep                                       */
/* ------------------------------------------------------------------ */

AcpiSleep::AcpiSleep(void)
{
    inicjalizowane = 0;
    w_uspieniu = 0;
    stan_klapy_aktualny = ACPI_LID_UNKNOWN;
    stan_klapy_kandydat = ACPI_LID_UNKNOWN;
    licznik_debounce = 0;
    klapa_override = 0;
    ostatnia_sekunda_uspienia = 0;
    ec_zablokowany = 0;
    licznik_poll = 0;
    liczba_hookow = 0;
    pm1a_en_zapisane = 0;
    pm1b_en_zapisane = 0;

    s_memset(hooki, 0, sizeof(hooki));
    s_memset(&hw, 0, sizeof(hw));
    s_memset(&stats, 0, sizeof(stats));
    s_memset(gpe0_en_zapisane, 0, sizeof(gpe0_en_zapisane));
    s_memset(gpe1_en_zapisane, 0, sizeof(gpe1_en_zapisane));

    cfg.lid_sleep_enabled = 1U;
    cfg.preferred_state = ACPI_SLEEP_S3;
    cfg.fallback_state = ACPI_SLEEP_S1;
    cfg.debounce_polls = 3U;
    cfg.wake_on_lid = 1U;
    cfg.wake_on_power_btn = 1U;
    cfg.wake_on_sleep_btn = 1U;
    cfg.wake_on_rtc = 0U;
    cfg.redraw_on_resume = 1U;
    cfg.verbose_log = 1U;
    cfg.poll_sleep_btn = 1U;
    cfg.reserved = 0U;
}

void AcpiSleep::loguj(const char *msg) const
{
    if (!cfg.verbose_log || !msg) return;
    s_serial_puts("[acpi_sleep] ");
    s_serial_puts(msg);
    s_serial_puts("\n");
}

void AcpiSleep::skanuj_aml(const uint8_t *tbl, uint8_t is_dsdt)
{
    if (!tbl) return;
    if (is_dsdt && !s_valid_sdt(tbl, "DSDT")) return;
    if (!is_dsdt && !s_valid_sdt(tbl, "SSDT")) return;
    s_aml_scan_sx(tbl, &hw);
    s_aml_scan_devices(tbl, &hw);
}

int AcpiSleep::wykryj_sprzet(void)
{
    const uint8_t *rsdp = 0;
    const uint8_t *root = 0;
    uint8_t is_xsdt = 0;
    const uint8_t *fadt = 0;
    uint64_t xsdt_addr = 0;
    uint32_t rsdt_addr = 0;

    s_memset(&hw, 0, sizeof(hw));

    /* 1. RSDP: EBDA (1 KB), potem 0xE0000..0xFFFFF */
    {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
        uint32_t ebda = (uint32_t)s_rd16((const uint8_t *)(uintptr_t)0x40E) << 4;
#pragma GCC diagnostic pop
        if (ebda >= 0x80000U && ebda < 0xA0000U) {
            rsdp = s_find_rsdp_in(ebda, 1024U);
        }
    }
    if (!rsdp) rsdp = s_find_rsdp_in(0x000E0000U, 0x20000U);
    if (!rsdp) return ACPI_SLEEP_ERR_NO_ACPI;

    rsdt_addr = s_rd32(rsdp + 16);
    if (rsdp[15] >= 2U) {
        uint32_t rlen = s_rd32(rsdp + 20);
        if (rlen >= 36U && rlen <= 64U && s_checksum(rsdp, rlen) == 0) {
            xsdt_addr = s_rd64(rsdp + 24);
        }
    }

    if (xsdt_addr) {
        const uint8_t *t = s_map_phys(xsdt_addr);
        if (s_valid_sdt(t, "XSDT")) {
            root = t;
            is_xsdt = 1U;
        }
    }
    if (!root && rsdt_addr) {
        const uint8_t *t = s_map_phys(rsdt_addr);
        if (s_valid_sdt(t, "RSDT")) {
            root = t;
            is_xsdt = 0U;
        }
    }
    if (!root) return ACPI_SLEEP_ERR_NO_ACPI;
    hw.acpi_ok = 1U;

    /* 2. Przeszukaj XSDT/RSDT pod katem FACP (FADT), ECDT oraz SSDT */
    uint32_t rlen = s_rd32(root + 4);
    uint32_t esz = is_xsdt ? 8U : 4U;
    uint32_t n = (rlen - 36U) / esz;

    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *ent = root + 36 + i * esz;
        uint64_t addr = is_xsdt ? s_rd64(ent) : (uint64_t)s_rd32(ent);
        const uint8_t *t = s_map_phys(addr);
        if (!t) continue;
        if (!fadt && s_valid_sdt(t, "FACP")) {
            fadt = t;
        } else if (!hw.has_ecdt && s_valid_sdt(t, "ECDT")) {
            uint32_t elen = s_rd32(t + 4);
            if (elen >= 65U) {
                uint16_t cmd_p = s_gas_io_port(t + 36);
                uint16_t data_p = s_gas_io_port(t + 48);
                if (cmd_p && data_p) {
                    hw.has_ecdt = 1U;
                    hw.has_ec = 1U;
                    hw.ec_cmd_port = cmd_p;
                    hw.ec_data_port = data_p;
                    hw.ec_gpe_bit = t[64];
                }
            }
        }
    }

    if (!fadt) return ACPI_SLEEP_ERR_NO_FADT;
    uint32_t flen = s_rd32(fadt + 4);
    if (flen < 116U) return ACPI_SLEEP_ERR_NO_FADT;
    hw.has_fadt = 1U;

    uint32_t flags = s_rd32(fadt + 112);
    hw.hw_reduced = (flags & FADT_FLAG_HW_REDUCED) ? 1U : 0U;
    hw.low_power_s0 = (flags & FADT_FLAG_LOW_POWER_S0) ? 1U : 0U;
    hw.sci_int = s_rd16(fadt + 46);
    hw.smi_cmd = s_rd32(fadt + 48);
    hw.acpi_enable = fadt[52];

    hw.pm1a_evt = (uint16_t)s_rd32(fadt + 56);
    hw.pm1b_evt = (uint16_t)s_rd32(fadt + 60);
    hw.pm1a_cnt = (uint16_t)s_rd32(fadt + 64);
    hw.pm1b_cnt = (uint16_t)s_rd32(fadt + 68);
    hw.pm2_cnt  = (uint16_t)s_rd32(fadt + 72);
    hw.gpe0_blk = (uint16_t)s_rd32(fadt + 80);
    hw.gpe1_blk = (uint16_t)s_rd32(fadt + 84);
    hw.pm1_evt_len = fadt[88];
    hw.pm1_cnt_len = fadt[89];
    hw.gpe0_len = fadt[92];
    hw.gpe1_len = fadt[93];
    hw.gpe1_base = fadt[94];

    /* ACPI 2.0+: uzupelnij porty z GAS (X_*) gdy 32-bitowe sa puste */
    if (flen >= 196U) {
        if (!hw.pm1a_evt) hw.pm1a_evt = s_gas_io_port(fadt + 148);
        if (!hw.pm1b_evt) hw.pm1b_evt = s_gas_io_port(fadt + 160);
        if (!hw.pm1a_cnt) hw.pm1a_cnt = s_gas_io_port(fadt + 172);
        if (!hw.pm1b_cnt) hw.pm1b_cnt = s_gas_io_port(fadt + 184);
    }
    if (flen >= 232U) {
        if (!hw.gpe0_blk) hw.gpe0_blk = s_gas_io_port(fadt + 220);
    }
    if (flen >= 244U) {
        if (!hw.gpe1_blk) hw.gpe1_blk = s_gas_io_port(fadt + 232);
    }

    if (hw.gpe0_len > 32U) hw.gpe0_len = 32U;
    if (hw.gpe1_len > 32U) hw.gpe1_len = 32U;

    /* 3. FACS (wymagany dla S3 - zawiera firmware_waking_vector) */
    uint64_t facs_addr = s_rd32(fadt + 36);
    if (flen >= 140U) {
        uint64_t x_facs = s_rd64(fadt + 132);
        if (x_facs) facs_addr = x_facs;
    }
    const uint8_t *facs = s_map_phys(facs_addr);
    if (facs && s_sig_eq(facs, "FACS") && s_rd32(facs + 4) >= 64U) {
        hw.has_facs = 1U;
        hw.facs_phys = (uint32_t)facs_addr;
    }

    /* 4. DSDT + wszystkie SSDT (pakiety \_Sx oraz urzadzenia PNP0C0D/PNP0C09) */
    uint64_t dsdt_addr = s_rd32(fadt + 40);
    if (flen >= 148U) {
        uint64_t x_dsdt = s_rd64(fadt + 140);
        if (x_dsdt) dsdt_addr = x_dsdt;
    }
    const uint8_t *dsdt = s_map_phys(dsdt_addr);
    if (dsdt && s_valid_sdt(dsdt, "DSDT")) {
        hw.has_dsdt = 1U;
        hw.dsdt_phys = (uint32_t)dsdt_addr;
        skanuj_aml(dsdt, 1U);
    }
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *ent = root + 36 + i * esz;
        uint64_t addr = is_xsdt ? s_rd64(ent) : (uint64_t)s_rd32(ent);
        const uint8_t *t = s_map_phys(addr);
        if (t && s_valid_sdt(t, "SSDT")) {
            hw.ssdt_count++;
            skanuj_aml(t, 0U);
        }
    }

    if (hw.hw_reduced) return ACPI_SLEEP_ERR_HW_REDUCED;
    if (!hw.pm1a_cnt) return ACPI_SLEEP_ERR_NO_PM1;

    hw.wake_trampoline_phys = ACPI_SLEEP_TRAMPOLINE_PHYS;
    return ACPI_SLEEP_OK;
}

int AcpiSleep::inicjalizuj(void)
{
    /* UwU */
    inicjalizowane = 0;
    w_uspieniu = 0;
    stan_klapy_aktualny = ACPI_LID_OPEN;
    stan_klapy_kandydat = ACPI_LID_OPEN;
    licznik_debounce = 0;
    klapa_override = 0;
    ostatnia_sekunda_uspienia = 0;
    ec_zablokowany = 0;
    licznik_poll = 0;
    pm1a_en_zapisane = 0;
    pm1b_en_zapisane = 0;
    s_memset(&stats, 0, sizeof(stats));
    s_memset(gpe0_en_zapisane, 0, sizeof(gpe0_en_zapisane));
    s_memset(gpe1_en_zapisane, 0, sizeof(gpe1_en_zapisane));

    if (cfg.debounce_polls == 0) {
        cfg.lid_sleep_enabled = 1U;
        cfg.preferred_state = ACPI_SLEEP_S3;
        cfg.fallback_state = ACPI_SLEEP_S1;
        cfg.debounce_polls = 3U;
        cfg.wake_on_lid = 1U;
        cfg.wake_on_power_btn = 1U;
        cfg.wake_on_sleep_btn = 1U;
        cfg.wake_on_rtc = 0U;
        cfg.redraw_on_resume = 1U;
        cfg.verbose_log = 1U;
        cfg.poll_sleep_btn = 1U;
        cfg.reserved = 0U;
    }

    /* Upewnij sie, ze bazowy sterownik ACPI (i SCI) zostal zainicjalizowany */
    if (!acpi_czy_dostepny()) {
        (void)acpi_init();
    }

    int rc = wykryj_sprzet();
    stats.last_error = rc;
    if (rc != ACPI_SLEEP_OK) {
        loguj("nie wykryto sprzetowego wsparcia ACPI sleep");
        return rc;
    }

    /* Wlacz tryb ACPI/SCI jesli firmware jeszcze tego nie zrobil */
    if (!(s_inw(hw.pm1a_cnt) & PM1_CNT_SCI_EN) && hw.smi_cmd && hw.acpi_enable) {
        s_outb((uint16_t)hw.smi_cmd, hw.acpi_enable);
        for (uint32_t i = 0; i < 2000000U; i++) {
            if (s_inw(hw.pm1a_cnt) & PM1_CNT_SCI_EN) break;
            s_io_wait();
        }
    }

    inicjalizowane = 1U;
    if (hw.s_supported[ACPI_SLEEP_S3] && hw.has_facs) {
        loguj("zainicjalizowano S3 Suspend-to-RAM (FACS + trampolina gotowe)");
    } else if (hw.s_supported[ACPI_SLEEP_S1]) {
        loguj("brak S3/FACS - dostepny fallback ACPI S1");
    } else {
        loguj("zainicjalizowano sterownik ACPI (brak _S3/_S1 w AML)");
    }

    if (hw.has_lid_device) {
        loguj("wykryto urzadzenie klapy laptopa (PNP0C0D)");
    }
    return 1; /* > 0 oznacza wykrycie sprzetu w driver_manager */
}

void AcpiSleep::wylacz(void)
{
    if (!inicjalizowane) return;
    wyczysc_wektor_budzenia();
    inicjalizowane = 0;
    w_uspieniu = 0;
    loguj("wylaczono sterownik ACPI sleep");
}

void AcpiSleep::ustaw_wektor_budzenia(void)
{
    if (!hw.has_facs || !hw.facs_phys) return;

    uint8_t *tramp = (uint8_t *)(uintptr_t)ACPI_SLEEP_TRAMPOLINE_PHYS;
    s_memset(tramp, 0, 256U);
    s_memcpy(tramp, g_s3_trampoline_code, sizeof(g_s3_trampoline_code));

    /* Zapisz GDTR (6 B) pod offset 0x40 */
    s_memcpy(tramp + TRAMP_OFF_GDTR, &g_cpu_ctx.gdtr, 6U);

    /* Far jump target (6 B) pod offset 0x46: offset32 = phys + pm32, sel16 = saved CS */
    uint32_t pm32_phys = ACPI_SLEEP_TRAMPOLINE_PHYS + TRAMP_OFF_PM32;
    s_memcpy(tramp + TRAMP_OFF_FARJMP, &pm32_phys, 4U);
    s_memcpy(tramp + TRAMP_OFF_FARJMP + 4U, &g_cpu_ctx.cs, 2U);

    uint32_t magic = TRAMP_MAGIC;
    s_memcpy(tramp + TRAMP_OFF_MAGIC, &magic, 4U);

    /* Selektor danych oraz CR3/CR4/CR0 i tymczasowy stos dla pm32_entry */
    s_memcpy(tramp + TRAMP_OFF_DATA_SEL, &g_cpu_ctx.ds, 2U);
    s_memcpy(tramp + TRAMP_OFF_CR3, &g_cpu_ctx.cr3, 4U);
    s_memcpy(tramp + TRAMP_OFF_CR4, &g_cpu_ctx.cr4, 4U);
    s_memcpy(tramp + TRAMP_OFF_CR0, &g_cpu_ctx.cr0, 4U);

    uint32_t tmp_esp = ACPI_SLEEP_TRAMPOLINE_PHYS + 0x0FF0U;
    s_memcpy(tramp + TRAMP_OFF_ESP, &tmp_esp, 4U);

    uint32_t resume_eip = (uint32_t)(uintptr_t)&acpi_sleep_resume_entry;
    s_memcpy(tramp + TRAMP_OFF_RESUME_EIP, &resume_eip, 4U);

    /* Wpisz 32-bitowy adres trampoliny do FACS.firmware_waking_vector */
    struct acpi_facs *facs = (struct acpi_facs *)(uintptr_t)hw.facs_phys;
    facs->firmware_waking_vector = ACPI_SLEEP_TRAMPOLINE_PHYS;
    if (facs->version >= 1U) {
        facs->x_firmware_waking_vector = 0ULL;
    }

    s_wbinvd();
}

void AcpiSleep::wyczysc_wektor_budzenia(void)
{
    if (!hw.has_facs || !hw.facs_phys) return;
    struct acpi_facs *facs = (struct acpi_facs *)(uintptr_t)hw.facs_phys;
    facs->firmware_waking_vector = 0U;
    if (facs->version >= 1U) {
        facs->x_firmware_waking_vector = 0ULL;
    }
}

void AcpiSleep::zapisz_i_ustaw_zrodla_budzenia(void)
{
    uint16_t pm1_en = 0U;
    if (cfg.wake_on_power_btn) pm1_en |= PM1_EN_PWRBTN;
    if (cfg.wake_on_sleep_btn) pm1_en |= PM1_EN_SLPBTN;
    if (cfg.wake_on_rtc)       pm1_en |= PM1_EN_RTC;

    if (hw.pm1_evt_len >= 4U) {
        uint16_t half = (uint16_t)(hw.pm1_evt_len / 2U);
        if (hw.pm1a_evt) {
            pm1a_en_zapisane = s_inw((uint16_t)(hw.pm1a_evt + half));
            s_outw(hw.pm1a_evt, 0xFFFFU); /* wyczysc wszystkie flagi W1C (lacznie z WAK_STS) */
            s_outw((uint16_t)(hw.pm1a_evt + half), pm1_en);
        }
        if (hw.pm1b_evt) {
            pm1b_en_zapisane = s_inw((uint16_t)(hw.pm1b_evt + half));
            s_outw(hw.pm1b_evt, 0xFFFFU);
            s_outw((uint16_t)(hw.pm1b_evt + half), pm1_en);
        }
    }

    /* Zapisz, wyczysc i skonfiguruj GPE0/GPE1 - wlacz bit klapy (i EC) do wybudzania */
    if (hw.gpe0_blk && hw.gpe0_len >= 2U) {
        uint8_t half = (uint8_t)(hw.gpe0_len / 2U);
        for (uint8_t i = 0; i < half && i < sizeof(gpe0_en_zapisane); i++) {
            gpe0_en_zapisane[i] = s_inb((uint16_t)(hw.gpe0_blk + half + i));
            s_outb((uint16_t)(hw.gpe0_blk + i), 0xFFU);           /* wyczysc STS */
            s_outb((uint16_t)(hw.gpe0_blk + half + i), 0x00U);    /* wycisz pozostale */
        }
        if (cfg.wake_on_lid && hw.lid_gpe_valid && (hw.lid_gpe_bit / 8U) < half) {
            uint8_t bi = (uint8_t)(hw.lid_gpe_bit / 8U);
            uint8_t bm = (uint8_t)(1U << (hw.lid_gpe_bit & 7U));
            s_outb((uint16_t)(hw.gpe0_blk + half + bi),
                   (uint8_t)(s_inb((uint16_t)(hw.gpe0_blk + half + bi)) | bm));
        }
        if (cfg.wake_on_lid && hw.has_ec && (hw.ec_gpe_bit / 8U) < half) {
            uint8_t bi = (uint8_t)(hw.ec_gpe_bit / 8U);
            uint8_t bm = (uint8_t)(1U << (hw.ec_gpe_bit & 7U));
            s_outb((uint16_t)(hw.gpe0_blk + half + bi),
                   (uint8_t)(s_inb((uint16_t)(hw.gpe0_blk + half + bi)) | bm));
        }
    }

    if (hw.gpe1_blk && hw.gpe1_len >= 2U) {
        uint8_t half = (uint8_t)(hw.gpe1_len / 2U);
        for (uint8_t i = 0; i < half && i < sizeof(gpe1_en_zapisane); i++) {
            gpe1_en_zapisane[i] = s_inb((uint16_t)(hw.gpe1_blk + half + i));
            s_outb((uint16_t)(hw.gpe1_blk + i), 0xFFU);
            s_outb((uint16_t)(hw.gpe1_blk + half + i), 0x00U);
        }
        if (cfg.wake_on_lid && hw.lid_gpe_valid && hw.lid_gpe_bit >= hw.gpe1_base) {
            uint8_t rel = (uint8_t)(hw.lid_gpe_bit - hw.gpe1_base);
            if ((rel / 8U) < half) {
                uint8_t bi = (uint8_t)(rel / 8U);
                uint8_t bm = (uint8_t)(1U << (rel & 7U));
                s_outb((uint16_t)(hw.gpe1_blk + half + bi),
                       (uint8_t)(s_inb((uint16_t)(hw.gpe1_blk + half + bi)) | bm));
            }
        }
    }
}

uint32_t AcpiSleep::wykryj_powod_budzenia(void)
{
    uint16_t sts = 0U;
    if (hw.pm1a_evt) sts |= s_inw(hw.pm1a_evt);
    if (hw.pm1b_evt) sts |= s_inw(hw.pm1b_evt);

    if (hw.lid_gpe_valid && hw.gpe0_blk && hw.gpe0_len >= 2U) {
        uint8_t half = (uint8_t)(hw.gpe0_len / 2U);
        uint8_t bi = (uint8_t)(hw.lid_gpe_bit / 8U);
        uint8_t bm = (uint8_t)(1U << (hw.lid_gpe_bit & 7U));
        if (bi < half && (s_inb((uint16_t)(hw.gpe0_blk + bi)) & bm)) {
            return ACPI_WAKE_LID;
        }
    }
    if (sts & PM1_STS_PWRBTN) return ACPI_WAKE_POWER_BTN;
    if (sts & PM1_STS_SLPBTN) return ACPI_WAKE_SLEEP_BTN;
    if (sts & PM1_STS_RTC)    return ACPI_WAKE_RTC;
    if (hw.has_ec && (s_inb(hw.ec_cmd_port) & EC_STS_SCI_EVT)) {
        return ACPI_WAKE_LID;
    }
    return ACPI_WAKE_UNKNOWN;
}

void AcpiSleep::przywroc_zrodla_budzenia(void)
{
    if (hw.pm1_evt_len >= 4U) {
        uint16_t half = (uint16_t)(hw.pm1_evt_len / 2U);
        if (hw.pm1a_evt) {
            s_outw(hw.pm1a_evt, 0xFFFFU);
            s_outw((uint16_t)(hw.pm1a_evt + half), pm1a_en_zapisane);
        }
        if (hw.pm1b_evt) {
            s_outw(hw.pm1b_evt, 0xFFFFU);
            s_outw((uint16_t)(hw.pm1b_evt + half), pm1b_en_zapisane);
        }
    }

    if (hw.gpe0_blk && hw.gpe0_len >= 2U) {
        uint8_t half = (uint8_t)(hw.gpe0_len / 2U);
        for (uint8_t i = 0; i < half && i < sizeof(gpe0_en_zapisane); i++) {
            s_outb((uint16_t)(hw.gpe0_blk + i), 0xFFU);
            s_outb((uint16_t)(hw.gpe0_blk + half + i), gpe0_en_zapisane[i]);
        }
    }
    if (hw.gpe1_blk && hw.gpe1_len >= 2U) {
        uint8_t half = (uint8_t)(hw.gpe1_len / 2U);
        for (uint8_t i = 0; i < half && i < sizeof(gpe1_en_zapisane); i++) {
            s_outb((uint16_t)(hw.gpe1_blk + i), 0xFFU);
            s_outb((uint16_t)(hw.gpe1_blk + half + i), gpe1_en_zapisane[i]);
        }
    }
}

void AcpiSleep::wywolaj_hooki(uint8_t stan, uint8_t wybudzanie)
{
    if (!wybudzanie) {
        for (uint32_t i = 0; i < liczba_hookow; i++) {
            if (hooki[i]) hooki[i](stan, 0U);
        }
    } else {
        /* Przy wybudzaniu odtwarzamy w odwrotnej kolejnosci */
        for (uint32_t i = liczba_hookow; i > 0; i--) {
            if (hooki[i - 1U]) hooki[i - 1U](stan, 1U);
        }
    }
}

void AcpiSleep::zapisz_stan_platformy(void)
{
    s_save_cpu_ctx(&g_cpu_ctx);
}

void AcpiSleep::przywroc_stan_platformy(void)
{
    s_restore_cpu_ctx(&g_cpu_ctx);

    /* Upewnij sie, ze SCI jest nadal aktywne po wybudzeniu */
    if (!(s_inw(hw.pm1a_cnt) & PM1_CNT_SCI_EN) && hw.smi_cmd && hw.acpi_enable) {
        s_outb((uint16_t)hw.smi_cmd, hw.acpi_enable);
        for (uint32_t i = 0; i < 500000U; i++) {
            if (s_inw(hw.pm1a_cnt) & PM1_CNT_SCI_EN) break;
            s_io_wait();
        }
    }
}

int AcpiSleep::uspij(uint8_t stan)
{
    if (!inicjalizowane) return ACPI_SLEEP_ERR_NOT_INIT;
    if (w_uspieniu)      return ACPI_SLEEP_ERR_ALREADY_SLEEP;
    if (stan < ACPI_SLEEP_S1 || stan > ACPI_SLEEP_S4) {
        return ACPI_SLEEP_ERR_BAD_STATE;
    }

    if (!hw.s_supported[stan]) {
        /* Jesli poproszono o S3 a platforma ma tylko S1, sprobuj fallback */
        if (stan == ACPI_SLEEP_S3 && cfg.fallback_state == ACPI_SLEEP_S1 &&
            hw.s_supported[ACPI_SLEEP_S1]) {
            stan = ACPI_SLEEP_S1;
        } else {
            stats.failed_count++;
            stats.last_error = ACPI_SLEEP_ERR_STATE_UNSUP;
            return ACPI_SLEEP_ERR_STATE_UNSUP;
        }
    }
    if (stan == ACPI_SLEEP_S3 && !hw.has_facs) {
        if (cfg.fallback_state == ACPI_SLEEP_S1 && hw.s_supported[ACPI_SLEEP_S1]) {
            stan = ACPI_SLEEP_S1;
        } else {
            stats.failed_count++;
            stats.last_error = ACPI_SLEEP_ERR_NO_FACS;
            return ACPI_SLEEP_ERR_NO_FACS;
        }
    }

    w_uspieniu = 1U;
    stats.suspend_count++;
    stats.last_state = stan;
    ostatnia_sekunda_uspienia = s_rtc_seconds();

    loguj((stan == ACPI_SLEEP_S3) ? "wchodze w glebokie uspienie ACPI S3" :
          (stan == ACPI_SLEEP_S1) ? "wchodze w uspienie ACPI S1" :
                                    "wchodze w stan uspienia ACPI Sx");

    /* 1. Powiadom podsystemy przed uspieniem */
    wywolaj_hooki(stan, 0U);

    s_cli();

    /* 2. Zapisz kontekst CPU i przygotuj zrodla wybudzenia */
    zapisz_stan_platformy();
    zapisz_i_ustaw_zrodla_budzenia();

    uint16_t slp_a = (uint16_t)((s_inw(hw.pm1a_cnt) & (uint16_t)~(PM1_CNT_SLP_TYP_MASK | PM1_CNT_SLP_EN)) |
                                ((uint16_t)hw.slp_typa[stan] << PM1_CNT_SLP_TYP_SHIFT));
    uint16_t slp_b = 0U;
    if (hw.pm1b_cnt) {
        slp_b = (uint16_t)((s_inw(hw.pm1b_cnt) & (uint16_t)~(PM1_CNT_SLP_TYP_MASK | PM1_CNT_SLP_EN)) |
                           ((uint16_t)hw.slp_typb[stan] << PM1_CNT_SLP_TYP_SHIFT));
    }

    int woke = 0;

    if (stan == ACPI_SLEEP_S3 || stan == ACPI_SLEEP_S4) {
        /* 3. Zainstaluj trampoline i wektor budzenia FACS */
        ustaw_wektor_budzenia();

        /* 4. Przejdz sprzetowo w S3/S4 przez PM1a/PM1b_CNT (WBINVD + SLP_TYP + SLP_EN) */
        woke = acpi_sleep_s3_switch(hw.pm1a_cnt, hw.pm1b_cnt, slp_a, slp_b, S3_HW_WAIT_ITERS);
    } else {
        /* S1 / S2: CPU zachowuje kontekst, plyta glowna zatrzymuje zegary do czasu WAK_STS */
        s_wbinvd();
        s_outw(hw.pm1a_cnt, slp_a);
        if (hw.pm1b_cnt) s_outw(hw.pm1b_cnt, slp_b);
        s_outw(hw.pm1a_cnt, (uint16_t)(slp_a | PM1_CNT_SLP_EN));
        if (hw.pm1b_cnt) s_outw(hw.pm1b_cnt, (uint16_t)(slp_b | PM1_CNT_SLP_EN));

        for (uint32_t i = 0; i < S1_WAK_WAIT_ITERS; i++) {
            uint16_t sts = 0U;
            if (hw.pm1a_evt) sts |= s_inw(hw.pm1a_evt);
            if (hw.pm1b_evt) sts |= s_inw(hw.pm1b_evt);
            if (sts & PM1_STS_WAK) {
                woke = 1;
                break;
            }
            s_pause();
        }
    }

    /* 5. Wybudzenie: odczytaj przyczyne zanim skasujemy flagi STS */
    uint32_t reason = woke ? wykryj_powod_budzenia() : ACPI_WAKE_TIMEOUT_NO_HW;

    wyczysc_wektor_budzenia();
    przywroc_stan_platformy();
    przywroc_zrodla_budzenia();

    uint8_t wake_sec = s_rtc_seconds();
    int diff = (int)wake_sec - (int)ostatnia_sekunda_uspienia;
    if (diff < 0) diff += 60;
    stats.last_sleep_seconds = (uint32_t)diff;
    stats.last_wake_reason = reason;

    w_uspieniu = 0U;

    s_sti();

    /* 6. Przywroc podsystemy i odswiez ekran */
    wywolaj_hooki(stan, 1U);
    if (cfg.redraw_on_resume && odswiez_widok) {
        odswiez_widok();
    }

    if (!woke) {
        stats.failed_count++;
        stats.last_error = ACPI_SLEEP_ERR_HW_IGNORED;
        loguj("plyta glowna nie potwierdzila wejscia w stan uspienia");
        return ACPI_SLEEP_ERR_HW_IGNORED;
    }

    stats.resume_count++;
    stats.last_error = ACPI_SLEEP_OK;
    if (stan_klapy_aktualny == ACPI_LID_CLOSED) {
        stan_klapy_aktualny = ACPI_LID_OPEN;
        stan_klapy_kandydat = ACPI_LID_OPEN;
        licznik_debounce = 0;
        stats.lid_open_count++;
    }
    loguj("system wybudzony blyskawicznie z uspienia ACPI");
    return ACPI_SLEEP_OK;
}

int AcpiSleep::uspij_s3(void)
{
    return uspij(ACPI_SLEEP_S3);
}

int AcpiSleep::uspij_do_klapy(void)
{
    return uspij(cfg.preferred_state);
}

uint8_t AcpiSleep::odczytaj_sprzet_klapy(void)
{
    /* 1. Zdarzenie z Embedded Controller (SCI_EVT + QR_EC 0x84) */
    if (hw.has_ec && !ec_zablokowany) {
        uint8_t evt = 0;
        int qr = s_ec_query(hw.ec_cmd_port, hw.ec_data_port, &evt);
        if (qr == 0) {
            stats.ec_events++;
            if (hw.lid_query_code_valid && evt == hw.lid_query_code) {
                if (hw.lid_ec_reg_valid) {
                    uint8_t regv = 0;
                    if (s_ec_read_reg(hw.ec_cmd_port, hw.ec_data_port, hw.lid_ec_offset, &regv) == 0) {
                        uint8_t bit = (regv & hw.lid_ec_mask) ? 1U : 0U;
                        uint8_t closed = hw.lid_active_low ? (uint8_t)(!bit) : bit;
                        return closed ? ACPI_LID_CLOSED : ACPI_LID_OPEN;
                    }
                }
                /* Zdarzenie klapy bez rejestru: przelacz stan */
                return (stan_klapy_aktualny == ACPI_LID_CLOSED) ? ACPI_LID_OPEN : ACPI_LID_CLOSED;
            }
        } else if (qr == ACPI_SLEEP_ERR_EC_TIMEOUT) {
            /* Nie blokuj petli glownej, jesli EC nie odpowiada */
            ec_zablokowany = 1U;
        }
    }

    /* 2. Bezposredni odczyt GPE0/GPE1 dla klapy (bez SCI handlera) */
    if (hw.lid_gpe_valid && hw.gpe0_blk && hw.gpe0_len >= 2U) {
        uint8_t half = (uint8_t)(hw.gpe0_len / 2U);
        uint8_t bi = (uint8_t)(hw.lid_gpe_bit / 8U);
        uint8_t bm = (uint8_t)(1U << (hw.lid_gpe_bit & 7U));
        if (bi < half && (s_inb((uint16_t)(hw.gpe0_blk + bi)) & bm)) {
            s_outb((uint16_t)(hw.gpe0_blk + bi), bm); /* skasuj W1C */
            return (stan_klapy_aktualny == ACPI_LID_CLOSED) ? ACPI_LID_OPEN : ACPI_LID_CLOSED;
        }
    }

    return stan_klapy_kandydat;
}

void AcpiSleep::przetworz_zmiane_klapy(uint8_t nowy_stan)
{
    if (nowy_stan == ACPI_LID_UNKNOWN) return;

    if (nowy_stan != stan_klapy_kandydat) {
        stan_klapy_kandydat = nowy_stan;
        licznik_debounce = 1U;
    } else if (licznik_debounce < 255U) {
        licznik_debounce++;
    }

    uint8_t prog = cfg.debounce_polls ? cfg.debounce_polls : 1U;
    if (licznik_debounce < prog) return;
    if (nowy_stan == stan_klapy_aktualny) return;

    uint8_t poprzedni = stan_klapy_aktualny;
    stan_klapy_aktualny = nowy_stan;

    if (nowy_stan == ACPI_LID_CLOSED) {
        stats.lid_close_count++;
        loguj("wykryto zamkniecie klapy laptopa");
        if (poprzedni == ACPI_LID_OPEN && cfg.lid_sleep_enabled) {
            (void)uspij_do_klapy();
        }
    } else if (nowy_stan == ACPI_LID_OPEN) {
        stats.lid_open_count++;
        loguj("wykryto otwarcie klapy laptopa");
    }
}

void AcpiSleep::poll(void)
{
    if (!inicjalizowane || w_uspieniu) return;
    licznik_poll++;

    /* Obsluga przycisku Sleep (PM1_STS.SLPBTN_STS) jako recznego wyzwalacza S3 */
    if (cfg.poll_sleep_btn && hw.pm1a_evt) {
        uint16_t sts = s_inw(hw.pm1a_evt);
        if (sts & PM1_STS_SLPBTN) {
            s_outw(hw.pm1a_evt, PM1_STS_SLPBTN);
            loguj("nacisnieto przycisk Sleep - przechodze w S3");
            (void)uspij_do_klapy();
            return;
        }
    }

    /* Jesli stan klapy byl podany przez zewnetrzne powiadomienie (np. sterownik EC/platformy) */
    if (klapa_override) {
        klapa_override = 0U;
        przetworz_zmiane_klapy(stan_klapy_kandydat);
        return;
    }

    /* Sprawdzaj sprzet klapy tylko co kilka przebiegow petli glownej */
    if ((licznik_poll & 7U) != 0U) return;

    uint8_t odczyt = odczytaj_sprzet_klapy();
    if (odczyt != stan_klapy_aktualny) {
        przetworz_zmiane_klapy(odczyt);
    }
}

uint8_t AcpiSleep::czy_gotowy(void) const
{
    return inicjalizowane;
}

uint8_t AcpiSleep::czy_s3_dostepny(void) const
{
    return (inicjalizowane && hw.has_facs && hw.s_supported[ACPI_SLEEP_S3]) ? 1U : 0U;
}

uint8_t AcpiSleep::czy_klapa_wykryta(void) const
{
    return (inicjalizowane && (hw.has_lid_device || hw.lid_gpe_valid || hw.lid_query_code_valid)) ? 1U : 0U;
}

uint8_t AcpiSleep::stan_klapy(void) const
{
    return stan_klapy_aktualny;
}

int AcpiSleep::ustaw_konfig(const struct acpi_sleep_config *nowa)
{
    if (!nowa) return ACPI_SLEEP_ERR_BAD_STATE;
    cfg = *nowa;
    if (cfg.debounce_polls == 0) cfg.debounce_polls = 1U;
    return ACPI_SLEEP_OK;
}

void AcpiSleep::pobierz_konfig(struct acpi_sleep_config *out) const
{
    if (!out) return;
    *out = cfg;
}

void AcpiSleep::pobierz_info(struct acpi_sleep_info *out) const
{
    if (!out) return;
    out->initialized = inicjalizowane;
    out->sleeping = w_uspieniu;
    out->lid_state = stan_klapy_aktualny;
    out->lid_override = klapa_override;
    out->hw = hw;
    out->cfg = cfg;
    out->stats = stats;
}

int AcpiSleep::zarejestruj_hook(acpi_sleep_hook_fn fn)
{
    if (!fn) return ACPI_SLEEP_ERR_BAD_STATE;
    for (uint32_t i = 0; i < liczba_hookow; i++) {
        if (hooki[i] == fn) return ACPI_SLEEP_OK;
    }
    if (liczba_hookow >= ACPI_SLEEP_MAX_HOOKS) return ACPI_SLEEP_ERR_BAD_STATE;
    hooki[liczba_hookow++] = fn;
    return ACPI_SLEEP_OK;
}

int AcpiSleep::wyrejestruj_hook(acpi_sleep_hook_fn fn)
{
    if (!fn) return ACPI_SLEEP_ERR_BAD_STATE;
    for (uint32_t i = 0; i < liczba_hookow; i++) {
        if (hooki[i] == fn) {
            for (uint32_t j = i + 1; j < liczba_hookow; j++) {
                hooki[j - 1] = hooki[j];
            }
            liczba_hookow--;
            hooki[liczba_hookow] = 0;
            return ACPI_SLEEP_OK;
        }
    }
    return ACPI_SLEEP_ERR_BAD_STATE;
}

void AcpiSleep::powiadom_klape(uint8_t zamknieta)
{
    uint8_t s = zamknieta ? ACPI_LID_CLOSED : ACPI_LID_OPEN;
    stan_klapy_kandydat = s;
    licznik_debounce = cfg.debounce_polls ? cfg.debounce_polls : 1U;
    klapa_override = 1U;
    if (inicjalizowane && !w_uspieniu) {
        klapa_override = 0U;
        przetworz_zmiane_klapy(s);
    }
}

void AcpiSleep::wyczysc_override_klapy(void)
{
    klapa_override = 0U;
}

/* ------------------------------------------------------------------ */
/* API C                                                               */
/* ------------------------------------------------------------------ */

extern "C" {

int acpi_sleep_init(void)
{
    return g_acpi_sleep.inicjalizuj();
}

void acpi_sleep_shutdown(void)
{
    g_acpi_sleep.wylacz();
}

void acpi_sleep_poll(void)
{
    g_acpi_sleep.poll();
}

uint8_t acpi_sleep_can_s3(void)
{
    return g_acpi_sleep.czy_s3_dostepny();
}

uint8_t acpi_sleep_has_lid(void)
{
    return g_acpi_sleep.czy_klapa_wykryta();
}

uint8_t acpi_sleep_lid_state(void)
{
    return g_acpi_sleep.stan_klapy();
}

uint8_t acpi_sleep_lid_closed(void)
{
    return (g_acpi_sleep.stan_klapy() == ACPI_LID_CLOSED) ? 1U : 0U;
}

int acpi_sleep_suspend(uint8_t state)
{
    return g_acpi_sleep.uspij(state);
}

int acpi_sleep_suspend_s3(void)
{
    return g_acpi_sleep.uspij_s3();
}

int acpi_sleep_set_config(const struct acpi_sleep_config *cfg)
{
    return g_acpi_sleep.ustaw_konfig(cfg);
}

void acpi_sleep_get_config(struct acpi_sleep_config *out)
{
    g_acpi_sleep.pobierz_konfig(out);
}

void acpi_sleep_get_info(struct acpi_sleep_info *out)
{
    g_acpi_sleep.pobierz_info(out);
}

int acpi_sleep_register_hook(acpi_sleep_hook_fn fn)
{
    return g_acpi_sleep.zarejestruj_hook(fn);
}

int acpi_sleep_unregister_hook(acpi_sleep_hook_fn fn)
{
    return g_acpi_sleep.wyrejestruj_hook(fn);
}

void acpi_sleep_notify_lid(uint8_t closed)
{
    g_acpi_sleep.powiadom_klape(closed);
}

void acpi_sleep_clear_lid_override(void)
{
    g_acpi_sleep.wyczysc_override_klapy();
}

}
