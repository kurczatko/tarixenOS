/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/syscalls/random.h>

static uint64_t rng_state = 0xACE123456789ULL;
static int rdrand_supported = -1;
static int rdseed_supported = -1;

static int check_rdrand_support(void)
{
    uint32_t eax, ebx, ecx, edx;
    eax = 1;

    asm volatile (
        "cpuid" // sprawdza wsparcie do rdrand (kto kurwa wymyslil te zjebana nazwe)
        : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
        : "a"(eax)
    );

    return (ecx & (1 << 30)) != 0;
}

static int rdrand_word(uint32_t *value)
{
    if (rdrand_supported == -1) {
        rdrand_supported = check_rdrand_support();
    }
    if (!rdrand_supported) return 0;

    for (uint32_t attempt = 0; attempt < 10; attempt++) {
        uint8_t success;
        uint32_t result;
        asm volatile ("rdrand %0; setc %1" : "=r"(result), "=qm"(success) : : "cc");
        if (success) {
            *value = result;
            return 1;
        }
    }
    return 0;
}

static int rdseed_word(uint32_t *value)
{
    if (rdseed_supported == -1) {
        uint32_t eax, ebx, ecx, edx;
        eax = 0;
        asm volatile ("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(eax));
        if (eax < 7) {
            rdseed_supported = 0;
        } else {
            eax = 7;
            ecx = 0;
            asm volatile ("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(eax), "c"(ecx));
            rdseed_supported = (ebx & (1u << 18)) != 0;
        }
    }
    if (!rdseed_supported) return 0;

    for (uint32_t attempt = 0; attempt < 10; attempt++) {
        uint8_t success;
        uint32_t result;
        asm volatile ("rdseed %0; setc %1" : "=r"(result), "=qm"(success) : : "cc");
        if (success) {
            *value = result;
            return 1;
        }
    }
    return 0;
}

uint32_t get_hardware_random(void)
{
    uint32_t value = 0;
    (void)rdrand_word(&value);
    return value;
}

int random_secure_bytes(uint8_t *output, uint32_t length)
{
    if (!output && length) return -1;
    for (uint32_t i = 0; i < length;) {
        uint32_t value;
        if (!rdseed_word(&value) && !rdrand_word(&value)) return -1;
        for (uint32_t byte = 0; byte < 4 && i < length; byte++, i++)
            output[i] = (uint8_t)(value >> (byte * 8));
    }
    return 0;
}

uint64_t rdtsc(void)
{
    uint32_t lo, hi;
    asm volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static uint32_t xorshift32_next(void)
{
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return (uint32_t)x;
}

uint32_t random(void)
{
    uint32_t hw_rand;
    if (rdrand_word(&hw_rand)) {
        return hw_rand;
    }

    if (rng_state == 0xACE123456789ULL || rng_state == 0) {
        rng_state ^= rdtsc();
    }

    rng_state ^= rdtsc();

    return xorshift32_next();
}