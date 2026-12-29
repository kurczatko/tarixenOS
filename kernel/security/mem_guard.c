#include <stdint.h>
#include <kernel/security/mem_guard.h>
#include <kernel/security/panika.h>

#define MEM_GUARD_PANIC_MSG "wykryto uszkodzenie pamieci"

#define KERNEL_LOAD_BASE_ADDR   0x00100000U
#define FRAME_ALLOC_START_ADDR  0x00200000U
#define BSS_BASE_ADDR           0x01000000U
#define KERNEL_MAPPED_END_ADDR  0x02800000U
#define BOOT_STACK_TOP_ADDR     0x01000000U
#define BOOT_STACK_GUARD_ADDR   0x00FF0000U
#define BOOT_STACK_GUARD_WORDS  4U
#define GUARD_WORDS             8U

extern const uint8_t __kernel_text_start[];
extern const uint8_t __kernel_ro_end[];
extern const uint8_t __kernel_load_end[];
extern const uint32_t __bss_start[];
extern const uint32_t __bss_end[];
extern const uint8_t __stack_end[];

static const uint32_t guard_pattern[GUARD_WORDS] = {
    0xA55A1234U, 0xDEADBEEFU, 0xCAFEBABEU, 0x5AA54321U,
    0x13579BDFU, 0x2468ACE0U, 0x8BADF00DU, 0xFEEDFACEU
};

static volatile uint32_t data_guard[GUARD_WORDS] = {
    0xA55A1234U, 0xDEADBEEFU, 0xCAFEBABEU, 0x5AA54321U,
    0x13579BDFU, 0x2468ACE0U, 0x8BADF00DU, 0xFEEDFACEU
};

static volatile uint32_t bss_guard[GUARD_WORDS];
static uint32_t ro_checksum;
static uint8_t stack_guard_planted;
static uint8_t guard_initialized;

static uint32_t fnv1a_32(const uint8_t *data, uint32_t len)
{
    uint32_t hash = 0x811C9DC5U;
    for (uint32_t i = 0; i < len; i++) {
        hash ^= data[i];
        hash *= 0x01000193U;
    }
    return hash;
}

static int guard_matches(const volatile uint32_t *buf, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++) {
        if (buf[i] != guard_pattern[i]) {
            return 0;
        }
    }
    return 1;
}

static uint32_t read_esp(void)
{
    uint32_t esp;
    __asm__ __volatile__ ("movl %%esp, %0" : "=r"(esp));
    return esp;
}

void mem_guard_init(void)
{
    uint32_t text_start = (uint32_t)(uintptr_t)__kernel_text_start;
    uint32_t ro_end = (uint32_t)(uintptr_t)__kernel_ro_end;
    uint32_t load_end = (uint32_t)(uintptr_t)__kernel_load_end;
    uint32_t bss_start = (uint32_t)(uintptr_t)__bss_start;
    uint32_t bss_end = (uint32_t)(uintptr_t)__bss_end;
    uint32_t stack_end = (uint32_t)(uintptr_t)__stack_end;

    if (text_start != KERNEL_LOAD_BASE_ADDR ||
        ro_end < text_start || ro_end > load_end ||
        load_end > FRAME_ALLOC_START_ADDR ||
        load_end > bss_start ||
        bss_start < BSS_BASE_ADDR ||
        bss_end <= bss_start ||
        bss_end > KERNEL_MAPPED_END_ADDR ||
        stack_end < bss_end ||
        stack_end > KERNEL_MAPPED_END_ADDR) {
        panika(MEM_GUARD_PANIC_MSG);
    }

    for (const uint32_t *p = __bss_start; p < __bss_end; p++) {
        if (*p != 0U) {
            panika(MEM_GUARD_PANIC_MSG);
        }
    }

    if (!guard_matches(data_guard, GUARD_WORDS)) {
        panika(MEM_GUARD_PANIC_MSG);
    }

    for (uint32_t i = 0; i < GUARD_WORDS; i++) {
        bss_guard[i] = guard_pattern[i];
    }

    ro_checksum = fnv1a_32(__kernel_text_start, ro_end - text_start);

    uint32_t esp = read_esp();
    if (esp > BOOT_STACK_GUARD_ADDR + 64U && esp <= BOOT_STACK_TOP_ADDR) {
        volatile uint32_t *sg = (volatile uint32_t *)(uintptr_t)BOOT_STACK_GUARD_ADDR;
        for (uint32_t i = 0; i < BOOT_STACK_GUARD_WORDS; i++) {
            sg[i] = guard_pattern[i];
        }
        stack_guard_planted = 1;
    }

    guard_initialized = 1;
}

void mem_guard_check(void)
{
    if (!guard_initialized) {
        panika(MEM_GUARD_PANIC_MSG);
    }

    if (!guard_matches(data_guard, GUARD_WORDS) ||
        !guard_matches(bss_guard, GUARD_WORDS)) {
        panika(MEM_GUARD_PANIC_MSG);
    }

    if (stack_guard_planted) {
        const volatile uint32_t *sg = (const volatile uint32_t *)(uintptr_t)BOOT_STACK_GUARD_ADDR;
        if (!guard_matches(sg, BOOT_STACK_GUARD_WORDS)) {
            panika(MEM_GUARD_PANIC_MSG);
        }
    }

    uint32_t text_start = (uint32_t)(uintptr_t)__kernel_text_start;
    uint32_t ro_end = (uint32_t)(uintptr_t)__kernel_ro_end;
    if (fnv1a_32(__kernel_text_start, ro_end - text_start) != ro_checksum) {
        panika(MEM_GUARD_PANIC_MSG);
    }
}
